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

/* Pictures: memory the decoder reaches, physically in one piece: the video memory SDL leaves (patches/sdl-vitagxm.patch;
 * it took all of it, and the first try on the console ended here), or the main memory games have for it. */
static struct { SceUID id; void *at; } blocks[16];
static void *frame_get(void *u, uint32_t align, uint32_t size) {
    (void)u;
    static const struct { const char *what; SceKernelMemBlockType type; uint32_t unit; int aligned; } ways[] = {
        {"video memory", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, 256u << 10, 0},
        {"video memory, aligned", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, 256u << 10, 1},
        {"main memory", SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW, 1u << 20, 0},
        {"main memory, aligned", SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW, 1u << 20, 1},
    };
    int i = 0;
    while (i < 16 && blocks[i].at) i++;
    for (int t = 0; i < 16 && t < 4; t++) {
        uint32_t unit = ways[t].unit, bytes = (size + unit - 1) & ~(unit - 1);
        SceKernelAllocMemBlockOpt opt = {.size = sizeof opt, .attr = SCE_KERNEL_ALLOC_MEMBLOCK_ATTR_HAS_ALIGNMENT, .alignment = SDL_max(align, unit)};
        SceUID id = sceKernelAllocMemBlock("movie", ways[t].type, bytes, ways[t].aligned ? &opt : NULL);
        void *p = NULL;
        if (id >= 0) sceKernelGetMemBlockBase(id, &p);
        if (id < 0 || (align && ((uintptr_t)p & (align - 1)))) {
            rt_log("movie: %u bytes for pictures, aligned to %u, not in %s (%08x, %08x)", (unsigned)size, (unsigned)align, ways[t].what, (unsigned)id, (unsigned)(uintptr_t)p);
            if (id >= 0) sceKernelFreeMemBlock(id);
            continue;
        }
        int e = sceGxmMapMemory(p, bytes, SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE);
        rt_log("movie: %u bytes for pictures in %s (%08x)", (unsigned)size, ways[t].what, (unsigned)e);
        blocks[i].id = id, blocks[i].at = p;
        return p;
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
    SceKernelFreeMemorySizeInfo room = {.size = sizeof room};
    sceKernelGetFreeMemorySize(&room);
    rt_log("movie: free memory: %d KB, of video %d, in one piece %d", room.size_user >> 10, room.size_cdram >> 10, room.size_phycont >> 10);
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
