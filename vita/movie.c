/* The Vita's own video player (SceAvPlayer: the H.264 decoder is hardware) for the runtime's movie_hw.c. */
#include <psp2/audioout.h>
#include <psp2/avplayer.h>
#include <psp2/gxm.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/sysmodule.h>
#include <malloc.h>
#include <stdlib.h>
#include <string.h>

#include "movie_hw.h"
#include "rt.h"
#include "vita.h"

static SceAvPlayerHandle player;
static int is_open, first_logged;
static SDL_Thread *sound;
static volatile int sound_stop, volume = SCE_AUDIO_OUT_MAX_VOL;

static void *mem_get(void *u, uint32_t align, uint32_t size) {
    (void)u;
    void *p = memalign(align < 16 ? 16 : align, size);
    if (!p) rt_log("movie: no memory for %u bytes", (unsigned)size);
    return p;
}
static void mem_free(void *u, void *p) { (void)u, free(p); }

/* Pictures: memory the decoder reaches, physically in one piece; from the budget games have for it, or video memory. */
static struct { SceUID id; void *at; } blocks[16];
static void *frame_get(void *u, uint32_t align, uint32_t size) {
    (void)u;
    static const SceKernelMemBlockType types[] = {SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW, SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW};
    for (int i = 0; i < 16; i++) {
        if (blocks[i].at) continue;
        for (int t = 0; t < 2; t++) {
            uint32_t unit = SDL_max(align, t ? 256u << 10 : 1u << 20);
            SceKernelAllocMemBlockOpt opt = {.size = sizeof opt, .attr = SCE_KERNEL_ALLOC_MEMBLOCK_ATTR_HAS_ALIGNMENT, .alignment = unit};
            SceUID id = sceKernelAllocMemBlock("movie", types[t], (size + unit - 1) & ~(unit - 1), &opt);
            if (id < 0) {
                rt_log("movie: %u bytes for pictures refused (%08x)", (unsigned)size, (unsigned)id);
                continue;
            }
            void *p = NULL;
            sceKernelGetMemBlockBase(id, &p);
            sceGxmMapMemory(p, (size + unit - 1) & ~(unit - 1), SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE);
            blocks[i].id = id, blocks[i].at = p;
            return p;
        }
        break;
    }
    return NULL;
}
static void frame_free(void *u, void *p) {
    (void)u;
    for (int i = 0; i < 16; i++) {
        if (!p || blocks[i].at != p) continue;
        sceGxmUnmapMemory(p);
        sceKernelFreeMemBlock(blocks[i].id);
        blocks[i].at = NULL;
    }
}

/* A Steam movie, unmasked as it is read. */
static SDL_IOStream *masked;
static int masked_open(void *u, const char *name) { (void)u, (void)name; return 0; }
static int masked_close(void *u) { (void)u; return 0; }
static int masked_read(void *u, uint8_t *to, uint64_t at, uint32_t n) {
    (void)u;
    if (!masked || SDL_SeekIO(masked, (Sint64)at, SDL_IO_SEEK_SET) < 0) return -1;
    size_t got = SDL_ReadIO(masked, to, n);
    for (size_t i = 0; i < got; i++) to[i] ^= (uint8_t)(0xFF - ((at + i) & 0xFF));
    return (int)got;
}
static uint64_t masked_size(void *u) {
    (void)u;
    Sint64 n = masked ? SDL_GetIOSize(masked) : 0;
    return n > 0 ? (uint64_t)n : 0;
}

/* The sound: from the player straight to an output port of its own, whose pace is the movie's clock. */
static int SDLCALL sound_main(void *arg) {
    (void)arg;
    vita_thread_setup("movie sound");
    int port = -1, rate = 0, pieces = 0, waits = 0, set = -1, grain = 0;
    while (!sound_stop) {
        SceAvPlayerFrameInfo f;
        memset(&f, 0, sizeof f);
        if (!sceAvPlayerGetAudioData(player, &f)) {
            waits += pieces > 0;
            sceKernelDelayThread(1000);
            continue;
        }
        int channels = f.details.audio.channelCount == 1 ? 1 : 2, n = (int)(f.details.audio.size / (unsigned)(channels * 2));
        if (port >= 0 && ((int)f.details.audio.sampleRate != rate || n != grain)) sceAudioOutReleasePort(port), port = -1;
        if (port < 0) {
            rate = (int)f.details.audio.sampleRate, grain = n, set = -1;
            port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_BGM, grain, rate, channels == 1 ? SCE_AUDIO_OUT_MODE_MONO : SCE_AUDIO_OUT_MODE_STEREO);
            rt_log("movie: sound %d Hz, %d channels, %d samples a piece (port %08x)", rate, channels, grain, (unsigned)port);
            if (port < 0) break;
        }
        if (set != volume) {
            int v[2] = {set = volume, volume};
            sceAudioOutSetVolume(port, SCE_AUDIO_VOLUME_FLAG_L_CH | SCE_AUDIO_VOLUME_FLAG_R_CH, v);
        }
        sceAudioOutOutput(port, f.pData);
        pieces++;
    }
    if (port >= 0) sceAudioOutOutput(port, NULL), sceAudioOutReleasePort(port);
    rt_log("movie: %d pieces of sound, waited for it %d ms", pieces, waits);
    return 0;
}

int hw_movie_open(const char *path, SDL_IOStream *steam) {
    static int loaded;
    if (!loaded) {
        int r = sceSysmoduleLoadModule(SCE_SYSMODULE_AVPLAYER);
        if (r < 0) rt_log("movie: no video player (%08x)", (unsigned)r);
        loaded = r < 0 ? -1 : 1;
    }
    if (loaded < 0) {
        if (steam) SDL_CloseIO(steam);
        return 0;
    }
    masked = steam;
    SceAvPlayerInitData d;
    memset(&d, 0, sizeof d);
    d.memoryReplacement = (SceAvPlayerMemReplacement){NULL, mem_get, mem_free, frame_get, frame_free};
    if (steam) d.fileReplacement = (SceAvPlayerFileReplacement){NULL, masked_open, masked_close, masked_read, masked_size};
    d.basePriority = 0xA0;
    d.numOutputVideoFrameBuffers = 3;
    d.autoStart = SCE_TRUE;
    player = sceAvPlayerInit(&d);
    int r = player ? sceAvPlayerAddSource(player, path) : -1;
    rt_log("movie: playing %s (%08x, %08x)", path, (unsigned)player, (unsigned)r);
    is_open = 1, first_logged = 0;
    if (r < 0) {
        hw_movie_close();
        return 0;
    }
    sound_stop = 0;
    sound = SDL_CreateThread(sound_main, "movie sound", NULL);
    return 1;
}

int hw_movie_active(void) { return is_open && sceAvPlayerIsActive(player); }
double hw_movie_time(void) { return is_open ? (double)sceAvPlayerCurrentTime(player) / 1000 : 0; }
void hw_movie_volume(float v) { volume = (int)(SDL_clamp(v, 0.0f, 1.0f) * SCE_AUDIO_OUT_MAX_VOL); }

int hw_movie_frame(HwFrame *out) {
    SceAvPlayerFrameInfo f;
    memset(&f, 0, sizeof f);
    if (!is_open || !sceAvPlayerIsActive(player) || !sceAvPlayerGetVideoData(player, &f) || !f.pData) return 0;
    int w = (int)f.details.video.width, h = (int)f.details.video.height, pitch = (w + 15) & ~15;
    if (!first_logged) first_logged = 1, rt_log("movie: pictures %dx%d", w, h);
    if (w < 16 || h < 16 || w > 1920 || h > 1088) return 0;
    *out = (HwFrame){f.pData, f.pData + pitch * ((h + 15) & ~15), w & ~1, h & ~1, pitch};
    return 1;
}

void hw_movie_close(void) {
    if (!is_open) return;
    sound_stop = 1;
    if (sound) SDL_WaitThread(sound, NULL), sound = NULL;
    if (player) sceAvPlayerStop(player), sceAvPlayerClose(player);
    player = 0, is_open = 0;
    if (masked) SDL_CloseIO(masked), masked = NULL;
}
