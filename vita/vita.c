/* PS Vita layer: memory and stack sizes, cores, the game threads' stacks, ROM and log files, options. */
#include <psp2/appmgr.h>
#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dispatch.h"
#include "rt.h"
#include "vita.h"

/* The ROM is kept in memory (128 MB). ATTRIBUTE2=12 in param.sfo gives the program the memory for it. */
unsigned int _newlib_heap_size_user = 192u << 20;
unsigned int sceUserMainThreadStackSize = 2u << 20;
unsigned int _sceUserMainThreadStackSize = 2u << 20;

VitaOptions vita_opt = {.beside = 1, .fast_halt = 1, .fast_mix = 1, .frame_draw = 1, .game_rate = 50, .gpu = 1, .gpu_box = 1, .keep_sound = 1, .log_fps = 5, .movies = 1, .profile = 1, .reuse = 1, .rhythm = 1, .sound = 1, .threads = 3};
static int core3; /* CapUnlocker gives the program the fourth core */

/* ---- options ---- */

static const struct { const char *key; int *value; int lo, hi; const char *what; } options[] = {
    {"beside", &vita_opt.beside, 0, 1, "draw the field, map and battles beside the game, on cores 1 and 3"},
    {"check", &vita_opt.check, 0, 1, "draw every line twice and compare with the reference (very slow, for tests)"},
    {"fast_halt", &vita_opt.fast_halt, 0, 1, "do not wait for the clock inside a frame"},
    {"fast_mix", &vita_opt.fast_mix, 0, 1, "mix the layers' pixels eight at a time (NEON)"},
    {"frame_draw", &vita_opt.frame_draw, 0, 1, "draw a whole frame at once, each screen on its core"},
    {"game_rate", &vita_opt.game_rate, 5, 100, "the console's clock while the game's code runs, percent of real time"},
    {"gpu", &vita_opt.gpu, 0, 1, "the GPU puts the top screen's layers together (needs libshacccg.suprx; the first start compiles its shaders)"},
    {"gpu_box", &vita_opt.gpu_box, 0, 1, "the lines of a text box too (with gpu)"},
    {"keep_sound", &vita_opt.keep_sound, 0, 1, "the sound goes on at its pace while the game is late"},
    {"log_fps", &vita_opt.log_fps, 0, 60, "seconds between performance lines in ct.log, 0 none"},
    {"movies", &vita_opt.movies, 0, 1, "mods/cutscenes/<name>.mp4, or the Steam copy's, in place of the game's movies"},
    {"profile", &vita_opt.profile, 0, 1, "time the renderer's parts too"},
    {"reuse", &vita_opt.reuse, 0, 1, "the bottom screen is not drawn again while nothing on it changes"},
    {"rhythm", &vita_opt.rhythm, 0, 1, "pictures at an even rhythm: every frame, or exactly one of every two"},
    {"sound", &vita_opt.sound, 0, 1, "the sound is mixed on core 1, not by the game's thread"},
    {"threads", &vita_opt.threads, 1, 4, "threads that draw"},
};

static void options_load(void) {
    char text[4096];
    int n = 0, missing = 0;
    SceUID f = sceIoOpen(VITA_DATA_DIR "vita.ini", SCE_O_RDONLY, 0);
    if (f >= 0) {
        n = sceIoRead(f, text, sizeof text - 1);
        sceIoClose(f);
    }
    text[n > 0 ? n : 0] = 0;
    for (size_t i = 0; i < sizeof options / sizeof *options; i++) {
        size_t len = strlen(options[i].key);
        int seen = 0;
        for (char *p = text; (p = strstr(p, options[i].key)); p += len) {
            if ((p != text && p[-1] != '\n') || p[len] != '=') continue;
            int v = atoi(p + len + 1);
            *options[i].value = v < options[i].lo ? options[i].lo : v > options[i].hi ? options[i].hi : v;
            seen = 1;
        }
        missing += !seen;
    }
    if (!missing) return; /* else written again, with the options an earlier version did not have */
    f = sceIoOpen(VITA_DATA_DIR "vita.ini", SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    if (f < 0) return;
    for (size_t i = 0; i < sizeof options / sizeof *options; i++) {
        n = snprintf(text, sizeof text, "# %s\n%s=%d\n", options[i].what, options[i].key, *options[i].value);
        sceIoWrite(f, text, (SceSize)n);
    }
    sceIoClose(f);
}

/* ---- start, threads ---- */

void vita_start(void) {
    scePowerSetArmClockFrequency(444);
    scePowerSetBusClockFrequency(222);
    scePowerSetGpuClockFrequency(222);
    scePowerSetGpuXbarClockFrequency(166);
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir(VITA_DATA_DIR, 0777);
    sceIoMkdir(VITA_DATA_DIR "mods", 0777);
    sceIoMkdir(VITA_DATA_DIR "resources", 0777); /* the Steam copy's files */
    sceIoMkdir(VITA_DATA_DIR "mods/cutscenes", 0777);
    sceIoMkdir(VITA_DATA_DIR "mods/music", 0777);
    sceIoMkdir(VITA_DATA_DIR "mods/sounds", 0777);
    options_load();
    /* Without CapUnlocker the fourth core cannot be asked for. */
    SceUID self = sceKernelGetThreadId();
    int mask = sceKernelGetThreadCpuAffinityMask(self);
    core3 = sceKernelChangeThreadCpuAffinityMask(self, SCE_KERNEL_CPU_MASK_USER_0 << 3) >= 0;
    sceKernelChangeThreadCpuAffinityMask(self, mask > 0 ? mask : SCE_KERNEL_CPU_MASK_USER_2);
    vita_thread_setup("display");
}

void vita_thread_setup(const char *what) {
    static const struct { const char *what; int core, priority; } layout[] = {
        {"game", 0, 100}, {"side", 1, 110}, {"strip 2", 3, 120}, {"sound", 1, 95}, {"keeper", 1, 92}, {"movie sound", 2, 64}, {"draw 1", 1, 105}, {"draw 2", 3, 105}, {"strip 3", 2, 170}, {"display", 2, 110}, {"steam music", 2, 115}, {"steam effects", 2, 180}, {"ticker", 2, 80}, {"audio", 2, 70},
    };
    for (size_t i = 0; i < sizeof layout / sizeof *layout; i++) {
        if (strcmp(layout[i].what, what)) continue;
        int core = layout[i].core == 3 && !core3 ? 2 : layout[i].core;
        int priority = layout[i].core == 3 && !core3 ? 170 : layout[i].priority;
        int a = sceKernelChangeThreadCpuAffinityMask(SCE_KERNEL_THREAD_ID_SELF, SCE_KERNEL_CPU_MASK_USER_0 << core);
        int b = sceKernelChangeThreadPriority(SCE_KERNEL_THREAD_ID_SELF, priority);
        if (strncmp(what, "steam", 5)) rt_log("thread %s: core %d (%08x) priority %d (%08x)", what, core, (unsigned)a, priority, (unsigned)b);
        return;
    }
}

int *vita_worker(void) {
    static struct { SceUID id; int worker; } known[8];
    static int zero;
    SceUID id = sceKernelGetThreadId();
    /* Few threads ask: the game's and the renderer's. Each writes its own entry once, before it draws. */
    for (int i = 0; i < 8; i++) {
        if (known[i].id == id) return &known[i].worker;
        if (!known[i].id && __sync_bool_compare_and_swap(&known[i].id, 0, id)) return &known[i].worker;
    }
    return &zero;
}

void vita_memory_log(const char *when) {
    struct mallinfo m = mallinfo();
    SceKernelFreeMemorySizeInfo left;
    memset(&left, 0, sizeof left);
    left.size = sizeof left;
    sceKernelGetFreeMemorySize(&left);
    rt_log("memory %s: %u MB in use of %u MB taken, of %u; left for the program: %u MB, video %u, contiguous %u", when, (unsigned)m.uordblks >> 20, (unsigned)m.arena >> 20,
           _newlib_heap_size_user >> 20, (unsigned)left.size_user >> 20, (unsigned)left.size_cdram >> 20, (unsigned)left.size_phycont >> 20);
}

int vita_strip_threads(void) { return vita_opt.threads; }

void vita_sleep_ns(uint64_t ns) {
    if (ns >= 1000) sceKernelDelayThread((SceUInt)(ns / 1000));
}

/* ---- the game threads' stacks ---- */

enum { BIG = 3 << 20, SMALL = 384 << 10, SMALLS = 20, DISPATCHER = 1 << 20 };
static uint8_t *stacks;
static uint8_t used[SMALLS + 1];

void vita_stacks_init(void) {
    SceKernelThreadInfo info;
    memset(&info, 0, sizeof info);
    info.size = sizeof info;
    int r = sceKernelGetThreadInfo(SCE_KERNEL_THREAD_ID_SELF, &info);
    uintptr_t here = (uintptr_t)&info, low = (uintptr_t)info.stack, size = (uintptr_t)info.stackSize;
    if (here < low && low - size <= here) low -= size; /* the stack's top given */
    uintptr_t first = (low + 0x4000 + 63) & ~(uintptr_t)63, end = first + BIG + (uintptr_t)SMALL * SMALLS;
    rt_log("game thread stack: %08x + %u KB, sp %08x (%08x)", (unsigned)low, (unsigned)(size >> 10), (unsigned)here, (unsigned)r);
    if (r < 0 || here < low || here > low + size || end + DISPATCHER / 2 > here)
        rt_fatal(NULL, "no room for the game threads in the stack (%08x + %x, sp %08x)", (unsigned)low, (unsigned)size, (unsigned)here);
    stacks = (uint8_t *)first;
}

/* The first is the game's main thread, which nests deepest (the movies' decoder). */
size_t vita_stack_size(void) { return (used[0] ? SMALL : BIG) - 8192; }

void *vita_stack_alloc(size_t size, void *unused) {
    (void)unused;
    for (int i = 0; i <= SMALLS; i++) {
        size_t room = i ? SMALL : BIG;
        if (used[i] || size > room) continue;
        used[i] = 1;
        uint8_t *p = i ? stacks + BIG + (size_t)SMALL * (size_t)(i - 1) : stacks;
        memset(p, 0, 2048); /* minicoro's own block comes first */
        return p;
    }
    return NULL;
}

void vita_stack_free(void *p, size_t size, void *unused) {
    (void)size, (void)unused;
    size_t at = (size_t)((uint8_t *)p - stacks);
    used[at < BIG ? 0 : 1 + (at - BIG) / SMALL] = 0;
}

/* ---- files ---- */

int vita_find_rom(char *out, size_t n) {
    SceUID d = sceIoDopen(VITA_DATA_DIR);
    int found = 0;
    if (d < 0) return 0;
    SceIoDirent e;
    for (memset(&e, 0, sizeof e); sceIoDread(d, &e) > 0; memset(&e, 0, sizeof e)) {
        size_t len = strlen(e.d_name);
        if (SCE_S_ISDIR(e.d_stat.st_mode) || len < 5 || strcasecmp(e.d_name + len - 4, ".nds")) continue;
        /* With several, ct.nds. */
        if (!found || !strcasecmp(e.d_name, "ct.nds")) snprintf(out, n, VITA_DATA_DIR "%s", e.d_name);
        found++;
    }
    sceIoDclose(d);
    return found;
}

/* The Japanese game is another program than the European and the American. A package made from both kinds of ROM has one
 * in eboot.bin and the other in other.bin, the same but for the game's code: whichever starts first goes to the ROM's. */
void vita_right_program(void) {
    extern const RtGame egg_game;
    char path[300], code[4] = {0};
    if (!vita_find_rom(path, sizeof path)) return;
    SceUID f = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (f < 0) return;
    sceIoLseek(f, 0x0C, SCE_SEEK_SET);
    int got = sceIoRead(f, code, 4);
    sceIoClose(f);
    if (got != 4 || memcmp(code, "YQU", 3) || (code[3] == 'J') == (egg_game.game_code[3] == 'J')) return;
    const char *to = strcmp(ct_program_file, "eboot.bin") ? "app0:eboot.bin" : "app0:other.bin";
    SceIoStat st;
    if (sceIoGetstat(to, &st) < 0) return; /* rt_game_load says what is wrong */
    rt_log("rom: %.4s: going on in %s", code, to);
    vita_log_flush();
    int e = sceAppMgrLoadExec(to, NULL, NULL);
    rt_log("rom: could not (%08x)", (unsigned)e);
}

/* rom: a DS ROM, of which only the part in use is read (its header's word at 0x80, and the download play signature after
 * it): the rest, to a size the chips are made in, is 0xFF, as what lies past the end is for the game (card.c). */
void *vita_read_file(const char *path, size_t *size, int rom) {
    SceUID f = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (f < 0) {
        rt_log("cannot open %s (%08x)", path, (unsigned)f);
        return NULL;
    }
    SceOff len = sceIoLseek(f, 0, SCE_SEEK_END);
    sceIoLseek(f, 0, SCE_SEEK_SET);
    if (rom && len > 0x200) {
        uint32_t used_part = 0;
        sceIoLseek(f, 0x80, SCE_SEEK_SET);
        if (sceIoRead(f, &used_part, 4) == 4 && used_part > 0x8000 && (SceOff)used_part + 0x88 < len) len = (SceOff)((used_part + 0x88 + 0x1FF) & ~0x1FFu);
        sceIoLseek(f, 0, SCE_SEEK_SET);
    }
    uint8_t *data = len > 0 ? memalign(64, (size_t)len) : NULL;
    uint64_t t0 = sceKernelGetProcessTimeWide();
    size_t at = 0;
    while (data && at < (size_t)len) {
        size_t want = (size_t)len - at < (1u << 20) ? (size_t)len - at : 1u << 20;
        int got = sceIoRead(f, data + at, (SceSize)want);
        if (got <= 0) break;
        at += (size_t)got;
    }
    sceIoClose(f);
    rt_log("read %s: %u of %u bytes in %u ms", path, (unsigned)at, (unsigned)len,
           (unsigned)((sceKernelGetProcessTimeWide() - t0) / 1000));
    if (!data || at != (size_t)len) {
        free(data);
        return NULL;
    }
    *size = at;
    return data;
}

/* The kernel does not rename over a file that is there; the runtime writes its files as .tmp and renames them (--wrap). */
int __real_rename(const char *from, const char *to);
int __wrap_rename(const char *from, const char *to) {
    SceIoStat st;
    int r = __real_rename(from, to);
    if (r >= 0 || sceIoGetstat(from, &st) < 0 || sceIoGetstat(to, &st) < 0 || SCE_S_ISDIR(st.st_mode)) return r;
    sceIoRemove(to);
    return __real_rename(from, to);
}

/* ---- log: kept in memory and written once a second (vita_log_flush), as each write to the card takes milliseconds ---- */

static SceUID log_file = -1, log_lock = -1;
static char log_text[64 << 10];
static size_t log_len;
static int log_direct = 1; /* until the game runs: every line at once */

void vita_log_open(const char *path) {
    if (log_lock < 0) log_lock = sceKernelCreateMutex("ct log", 0, 0, NULL);
    log_file = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
}

static void log_write(void) {
    if (log_file >= 0 && log_len) sceIoWrite(log_file, log_text, (SceSize)log_len);
    log_len = 0;
}

void vita_log(const char *line) {
    size_t n = strlen(line);
    sceKernelLockMutex(log_lock, 1, NULL);
    if (log_len + n > sizeof log_text) log_write();
    if (n <= sizeof log_text) memcpy(log_text + log_len, line, n), log_len += n;
    if (log_direct) log_write();
    sceKernelUnlockMutex(log_lock, 1);
}

void vita_log_flush(void) {
    log_direct = 0;
    sceKernelLockMutex(log_lock, 1, NULL);
    log_write();
    sceKernelUnlockMutex(log_lock, 1);
}
