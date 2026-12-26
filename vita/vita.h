/* PS Vita layer of the port (vita.c). */
#pragma once
#include <stddef.h>
#include <stdint.h>

#define VITA_DATA_DIR "ux0:data/ct/"

/* Cores: the game on 0, the renderer's side thread on 1, the display and the strip helper on 2 (3 with CapUnlocker). */
void vita_start(void);                         /* clocks; first thing in main */
void vita_thread_setup(const char *what);      /* the calling thread's core and priority, by what it does */
int *vita_worker(void);                        /* the calling thread's renderer number (strips.c) */
int vita_strip_threads(void);                  /* threads the renderer may use, the game's included */
void vita_sleep_ns(uint64_t ns);

int vita_find_rom(char *out, size_t n);        /* the .nds in the data folder; 0 if none */
void *vita_read_file(const char *path, size_t *size, int rom);
void vita_right_program(void); /* starts the package's other program if the ROM is that one's */
extern const char ct_program_file[];
void vita_memory_log(const char *when);

/* The kernel refuses system calls made with the stack pointer outside the calling thread's own stack (it ends the
 * program as a stack overflow), so the game threads' coroutines live inside the stack of the thread that runs them. */
#define VITA_GAME_STACK (12u << 20)
void vita_stacks_init(void);                   /* from the game thread */
void *vita_stack_alloc(size_t size, void *unused);
void vita_stack_free(void *p, size_t size, void *unused);
size_t vita_stack_size(void);                  /* what the next coroutine may ask for */

struct SDL_Renderer;
struct GpuSet;
void vita_gpu_shaders(void); /* compiles what is missing; may start the program again */
int vita_gpu_start(struct SDL_Renderer *ren); /* 0: the CPU goes on drawing */
void vita_gpu_draw(struct SDL_Renderer *ren, struct GpuSet *s, int w, int h, const uint8_t *curve);

void vita_log_open(const char *path);
void vita_log(const char *line);
void vita_log_flush(void);

/* Settings of the port (vita.ini in the data folder, written with the defaults on the first start). */
typedef struct VitaOptions {
    int beside;     /* the field's frames drawn by two threads while the game goes on (video.c, bands_start) */
    int check;      /* every line drawn twice, by the reference renderer too, and compared (very slow) */
    int fast_halt;  /* emulated time runs ahead while the game waits, up to the VBlank */
    int fast_mix;   /* the usual lines' pixels eight at a time (mix_fast.h) */
    int frame_draw; /* a frame's lines drawn together at its end, each screen on its core (video_flush) */
    int game_rate;  /* emulated time while the game's code runs, percent of real time */
    int gpu;        /* the top screen's layers put together by the GPU (gpu.c) */
    int gpu_box;    /* a text box's lines too */
    int keep_sound; /* the sound goes on by itself while the game is late (snd.c) */
    int log_fps;    /* seconds between performance lines in the log; 0 none */
    int movies;     /* MP4 files in place of the game's movies (movie.c) */
    int profile;    /* the renderer's parts timed as well */
    int reuse;      /* the bottom screen not drawn again while it is the same */
    int rhythm;     /* pictures at an even rhythm: every frame, or one of every two */
    int sound;      /* the sound mixed by a thread of its own (spu.c) */
    int threads;    /* renderer threads, 1-4 */
} VitaOptions;
extern VitaOptions vita_opt;
