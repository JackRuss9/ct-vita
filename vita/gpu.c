/* The top screen's picture drawn by the Vita's GPU: runtime/gpu_lines.h describes it (a GpuSet), and this draws it into
 * one of SDL's target textures with the shaders of runtime/gpu_shader.h, in Cg. They are compiled the first time with
 * libshacccg.suprx and kept in ux0:data/ct/shaders/. Anything that fails leaves the CPU's drawing as it was, and says so in the
 * log. SDL's renderer owns the GXM context; it is lent by the two functions of patches/sdl-vitagxm.patch. */
#include <SDL3/SDL.h>
#include <psp2/appmgr.h>
#include <psp2/gxm.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vitashark.h>

#include "gpu_set.h"
#include "gpu_shader.h"
#include "rt.h"
#include "vita.h"

void VITA_GXM_ForeignBegin(SDL_Renderer *renderer, SceGxmContext **context, SceGxmShaderPatcher **patcher);
void VITA_GXM_ForeignEnd(SDL_Renderer *renderer);
const Uint32 *VITA_GXM_ForeignPixels(SDL_Renderer *renderer, SDL_Texture *texture, int *stride);
void VITA_GXM_ForeignPatcher(SDL_Renderer *renderer, SceGxmShaderPatcher **patcher);

enum { MAX_QUADS = 1500, V_BYTES = MAX_QUADS * 4 * (int)sizeof(GpuVert) };

#define CG_HEAD "#define vec2 float2\n#define vec3 float3\n#define vec4 float4\n#define mix lerp\n#define fract frac\n#define texture2D tex2D\n"
#define CG_PASSED(io) io "float4 l01 : TEXCOORD0, " io "float4 l23 : TEXCOORD1, " io "float2 p : TEXCOORD2"
static const char *vertex_cg =
    CG_HEAD "void main(float2 a_at, float2 a_p, float4 a_l01, float4 a_l23, out float4 gl_Position : POSITION, " CG_PASSED("out ") ") {\n"
    GPU_VERTEX_BODY "    gl_Position = float4(a_at, 0.5, 1.0);\n}\n";
static const char *compose_cg = /* after LAYERS and BLEND */
    CG_HEAD "uniform sampler2D bgs : TEXUNIT0;\nuniform sampler2D pal : TEXUNIT1;\nuniform sampler2D objs : TEXUNIT2;\nuniform sampler2D curve : TEXUNIT3;\n"
    "uniform float4 u[10];\n" GPU_SHADER_BODY
    "float4 main(" CG_PASSED("") ") : COLOR { return compose(l01, l23, p); }\n";
static const char *pixels_cg = /* the CPU's pieces: 8 bits a channel, through the same curve */
    "uniform sampler2D cpu : TEXUNIT0;\nuniform sampler2D curve : TEXUNIT1;\n"
    "float at(float c) { return tex2D(curve, float2(c * (255.0 / 256.0) + 0.5 / 256.0, 0.25)).r; }\n"
    "float4 main(float2 p : TEXCOORD2) : COLOR {\n"
    "  float3 c = tex2D(cpu, p).rgb;\n  return float4(at(c.r), at(c.g), at(c.b), 1.0);\n}\n";

enum { PROGRAMS = 2 + GPU_KINDS }; /* the corners, the CPU's pixels, and a kind each */
static SceGxmProgram *programs[PROGRAMS];

/* ---- compiling ---- */

/* The console's compiler can end in "fatal internal error", and is of no use after an error of any kind: even closing it
 * brings the program down (its release faults). So each way of compiling a program is noted before it is tried, in gpu-try.txt; if it fails the
 * program starts itself again and goes on to the next. What compiles is kept. */
static const struct { const char *what; int simple; shark_opt opt; int fastmath, fastint; } ways[] = {
    {"O1", 0, SHARK_OPT_SAFE, 0, 0}, {"O3 and fast", 0, SHARK_OPT_FAST, 1, 1}, {"O1 without extensions", 1, SHARK_OPT_SAFE, 0, 0}, {"O0", 1, SHARK_OPT_SLOW, 0, 0},
};
enum { WAYS = (int)SDL_arraysize(ways) };
#define SHADER_DIR VITA_DATA_DIR "shaders/"
#define TRY_FILE SHADER_DIR "gpu-try.txt"

static int fatal;                          /* the compiler said so */
static size_t taken, taken_most, refused;  /* the compiler's memory */

static void *shark_takes(size_t n) {
    size_t *p = malloc(n + 16);
    if (!p) return refused = n, NULL;
    *p = n, taken += n;
    if (taken > taken_most) taken_most = taken;
    return (char *)p + 16;
}
static void shark_gives(void *p) {
    if (!p) return;
    size_t *q = (size_t *)((char *)p - 16);
    taken -= *q;
    free(q);
}

static void shark_says(const char *msg, shark_log_level level, int line) {
    if (msg && strstr(msg, "fatal")) fatal = 1;
    if (msg) rt_log("gpu: shader line %d (%d): %s", line, (int)level, msg);
}

static uint32_t text_hash(const char *s) {
    uint32_t h = 2166136261u;
    for (; *s; s++) h = (h ^ (uint8_t)*s) * 16777619u;
    return h;
}

static int compiled; /* 1 done, -1 failed, 2 failed: start again for the next way */

/* They have a folder of their own, ux0:data/ct/shaders/; up to 00.17 they lay beside the game, and are moved there. Only
 * files named as these are, gpu-<number>-<8 hex digits>.gxp. */
static uint32_t kept_hash[PROGRAMS];
static int shader_name(const char *name, int *i, unsigned *hash) {
    int end = 0;
    return sscanf(name, "gpu-%d-%8x.gxp%n", i, hash, &end) == 2 && end && !name[end];
}
static void shader_folder(void) {
    int n = 0, moved = 0, i;
    unsigned hash;
    SDL_CreateDirectory(VITA_DATA_DIR "shaders");
    char **names = SDL_GlobDirectory(VITA_DATA_DIR, "gpu-*.gxp", 0, &n);
    for (int k = 0; names && k < n; k++) {
        if (!shader_name(names[k], &i, &hash)) continue;
        char from[160], to[160];
        SDL_snprintf(from, sizeof from, VITA_DATA_DIR "%s", names[k]), SDL_snprintf(to, sizeof to, SHADER_DIR "%s", names[k]);
        moved += SDL_RenamePath(from, to);
    }
    SDL_free(names);
    if (moved) rt_log("gpu: %d shaders moved to " SHADER_DIR, moved);
    static const char *const notes[] = {VITA_DATA_DIR "gpu.try", VITA_DATA_DIR "gpu-try.txt"}; /* where the attempts were noted */
    for (int k = 0; k < 2; k++) if (SDL_GetPathInfo(notes[k], NULL)) SDL_RemovePath(notes[k]);
}
/* Once the present ones are all there: those of earlier versions go. */
static void old_programs(void) {
    int n = 0, gone = 0, i;
    unsigned hash;
    char **names = SDL_GlobDirectory(SHADER_DIR, "gpu-*.gxp", 0, &n);
    for (int k = 0; names && k < n; k++) {
        if (!shader_name(names[k], &i, &hash) || (i >= 0 && i < PROGRAMS && kept_hash[i] == hash)) continue;
        char path[160];
        SDL_snprintf(path, sizeof path, SHADER_DIR "%s", names[k]);
        gone += SDL_RemovePath(path);
    }
    SDL_free(names);
    if (gone) rt_log("gpu: %d shaders of earlier versions removed", gone);
}

static int compile_all(SceSize argn, void *arg) {
    (void)argn, (void)arg;
    int started = 0, failed = 0;
    shader_folder();
    compiled = 1;
    for (int i = 0; i < PROGRAMS && compiled == 1; i++) {
        static char text[16384];
        int kind = i - 2;
        if (i < 2) SDL_strlcpy(text, i ? pixels_cg : vertex_cg, sizeof text);
        else SDL_snprintf(text, sizeof text, "#define LAYERS %d\n#define BLEND %d\n%s", kind % 4 + 1, kind / 4, compose_cg);
        unsigned hash = (unsigned)text_hash(text), tried_hash = 0, way = 0;
        char path[128], note[64];
        kept_hash[i] = hash;
        SDL_snprintf(path, sizeof path, SHADER_DIR "gpu-%d-%08x.gxp", i, hash);
        size_t size = 0;
        void *kept = SDL_LoadFile(path, &size);
        if (kept && size > 64 && !memcmp(kept, "GXP", 4)) {
            programs[i] = kept;
            continue;
        }
        SDL_free(kept);
        char *tried = SDL_LoadFile(TRY_FILE, NULL);
        if (tried && (sscanf(tried, "%x %u", &tried_hash, &way) != 2 || tried_hash != hash)) way = 0;
        SDL_free(tried);
        if (way) rt_log("gpu: shader %d failed %u of %d ways before", i, way, (int)WAYS);
        if (way >= WAYS) {
            rt_log("gpu: no way compiles it: the CPU draws (delete " TRY_FILE " to try again)");
            compiled = -1;
            break;
        }
        if (!started) {
            started = 1;
            shark_set_allocators(shark_takes, shark_gives);
            int e = ways[way].simple ? shark_init_simple(NULL) : shark_init(NULL);
            if (e < 0) e = ways[way].simple ? shark_init_simple("ur0:data/external/libshacccg.suprx") : shark_init("ur0:data/external/libshacccg.suprx");
            if (e < 0) {
                rt_log("gpu: no libshacccg.suprx in ur0:data/ (%08x): the CPU draws", (unsigned)e);
                compiled = -1;
                break;
            }
            shark_install_log_cb(shark_says);
            shark_set_warnings_level(SHARK_WARN_SILENT);
        }
        SDL_snprintf(note, sizeof note, "%08x %u\n", hash, way + 1);
        int noted = SDL_SaveFile(TRY_FILE, note, strlen(note));
        vita_log_flush();
        uint32_t bytes = (uint32_t)strlen(text); /* in: the text's length; out: the program's */
        Uint64 t = SDL_GetTicks();
        SceGxmProgram *p = shark_compile_shader_extended(text, &bytes, i ? SHARK_FRAGMENT_SHADER : SHARK_VERTEX_SHADER, ways[way].opt, ways[way].fastmath, 0, ways[way].fastint);
        unsigned ms = (unsigned)(SDL_GetTicks() - t);
        if (!p || !bytes) {
            rt_log("gpu: shader %d not compiled (%s, %u ms, %u KB taken, %u bytes refused)", i, ways[way].what, ms, (unsigned)(taken_most >> 10), (unsigned)refused);
            compiled = noted && way + 1 < WAYS ? 2 : -1;
            failed = 1;
            break;
        }
        programs[i] = SDL_malloc((bytes + 15) & ~15u);
        memcpy(programs[i], p, bytes);
        shark_clear_output();
        SDL_RemovePath(TRY_FILE);
        rt_log("gpu: shader %d compiled (%s, %u ms, %u KB taken), %u bytes", i, ways[way].what, ms, (unsigned)(taken_most >> 10), (unsigned)bytes);
        SDL_SaveFile(path, programs[i], bytes);
    }
    if (compiled == 1) old_programs();
    vita_log_flush();
    if (started && !fatal && !failed) shark_end(); /* after an error too, its release brings the program down */
    return sceKernelExitThread(0);
}

/* Before the window: nothing else runs yet, so starting again is clean. */
void vita_gpu_shaders(void) {
    if (!vita_opt.gpu) return;
    SceUID t = sceKernelCreateThread("gpu shaders", compile_all, 0x10000100, 4 << 20, 0, 0, NULL); /* the compiler needs a deep stack */
    if (t < 0 || sceKernelStartThread(t, 0, NULL) < 0) {
        rt_log("gpu: no thread for the shaders (%08x)", (unsigned)t);
        return;
    }
    sceKernelWaitThreadEnd(t, NULL, NULL), sceKernelDeleteThread(t);
    if (compiled != 2) return;
    rt_log("gpu: starting again to compile it another way");
    vita_log_flush();
    int e = sceAppMgrLoadExec("app0:eboot.bin", NULL, NULL);
    rt_log("gpu: could not start again (%08x): the CPU draws", (unsigned)e);
}

/* ---- memory the GPU sees ---- */

static void *gpu_memory(size_t bytes) {
    bytes = (bytes + 0xFFF) & ~(size_t)0xFFF;
    SceUID id = sceKernelAllocMemBlock("ct gpu", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, bytes, NULL);
    void *p = NULL;
    if (id < 0 || sceKernelGetMemBlockBase(id, &p) < 0) return rt_log("gpu: no memory for %u bytes (%08x)", (unsigned)bytes, (unsigned)id), NULL;
    int e = sceGxmMapMemory(p, bytes, SCE_GXM_MEMORY_ATTRIB_READ);
    if (e < 0) return rt_log("gpu: memory not mapped (%08x)", (unsigned)e), NULL;
    memset(p, 0, bytes);
    return p;
}

/* ---- drawing ---- */

static SceGxmVertexProgram *vertex_program;
static SceGxmFragmentProgram *compose_programs[GPU_KINDS], *pixels_program;
static GpuVert *verts[GPU_SETS];
static uint16_t *indices;
static const SceGxmProgramParameter *uniforms[GPU_KINDS];
static SceGxmTexture bgs_tex[GPU_SETS], pal_tex[GPU_SETS], objs_tex[GPU_SETS], cpu_tex[GPU_SETS], curve_tex[GPU_SETS];

static int texture(SceGxmTexture *t, const void *data, SceGxmTextureFormat format, unsigned w, unsigned h, SceGxmTextureAddrMode out) {
    int e = sceGxmTextureInitLinear(t, data, format, w, h, 0);
    if (e < 0) return rt_log("gpu: texture %ux%u (%08x)", w, h, (unsigned)e), 0;
    sceGxmTextureSetMinFilter(t, SCE_GXM_TEXTURE_FILTER_POINT), sceGxmTextureSetMagFilter(t, SCE_GXM_TEXTURE_FILTER_POINT);
    sceGxmTextureSetUAddrMode(t, out), sceGxmTextureSetVAddrMode(t, out);
    return 1;
}

int vita_gpu_start(SDL_Renderer *ren) {
    if (!vita_opt.gpu || !ren) return 0;
    const char *name = SDL_GetRendererName(ren);
    if (!name || !strstr(name, "gxm")) return rt_log("gpu: SDL draws with %s, not GXM", name ? name : "?"), 0;
    if (compiled != 1) return 0;
    SceGxmShaderPatcher *patcher;
    VITA_GXM_ForeignPatcher(ren, &patcher);
    SceGxmShaderPatcherId id[PROGRAMS];
    int e = 0;
    for (int i = 0; i < PROGRAMS && e >= 0; i++) e = sceGxmShaderPatcherRegisterProgram(patcher, programs[i], &id[i]);
    if (e < 0) return rt_log("gpu: programs not registered (%08x)", (unsigned)e), 0;
    static const struct { const char *name; int offset, n; SceGxmAttributeFormat format; } in[] = {
        {"a_at", offsetof(GpuVert, at), 2, SCE_GXM_ATTRIBUTE_FORMAT_F32}, {"a_p", offsetof(GpuVert, x), 2, SCE_GXM_ATTRIBUTE_FORMAT_S16},
        {"a_l01", offsetof(GpuVert, l[0]), 4, SCE_GXM_ATTRIBUTE_FORMAT_S16}, {"a_l23", offsetof(GpuVert, l[2]), 4, SCE_GXM_ATTRIBUTE_FORMAT_S16},
    };
    SceGxmVertexAttribute at[4];
    for (int i = 0; i < 4; i++) {
        const SceGxmProgramParameter *p = sceGxmProgramFindParameterByName(programs[0], in[i].name);
        if (!p) return rt_log("gpu: the vertex shader has no %s", in[i].name), 0;
        at[i] = (SceGxmVertexAttribute){.streamIndex = 0, .offset = (uint16_t)in[i].offset, .format = in[i].format, .componentCount = (uint8_t)in[i].n,
                                        .regIndex = (uint16_t)sceGxmProgramParameterGetResourceIndex(p)};
    }
    SceGxmVertexStream stream = {.stride = sizeof(GpuVert), .indexSource = SCE_GXM_INDEX_SOURCE_INDEX_16BIT};
    e = sceGxmShaderPatcherCreateVertexProgram(patcher, id[0], at, 4, &stream, 1, &vertex_program);
    if (e < 0) return rt_log("gpu: vertex program (%08x)", (unsigned)e), 0;
    for (int i = 1; i < PROGRAMS && e >= 0; i++)
        e = sceGxmShaderPatcherCreateFragmentProgram(patcher, id[i], SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_MULTISAMPLE_NONE, NULL, programs[0],
                                                     i == 1 ? &pixels_program : &compose_programs[i - 2]);
    if (e < 0) return rt_log("gpu: fragment program (%08x)", (unsigned)e), 0;
    for (int i = 0; i < GPU_KINDS; i++) if (!(uniforms[i] = sceGxmProgramFindParameterByName(programs[i + 2], "u"))) return rt_log("gpu: shader %d has no u", i + 2), 0;
    indices = gpu_memory(MAX_QUADS * 6 * 2);
    if (!indices) return 0;
    for (int i = 0; i < MAX_QUADS; i++) {
        const uint16_t c[6] = {0, 1, 2, 2, 1, 3};
        for (int k = 0; k < 6; k++) indices[i * 6 + k] = (uint16_t)(i * 4 + c[k]);
    }
    for (int i = 0; i < GPU_SETS; i++) if (!(verts[i] = gpu_memory(V_BYTES))) return 0;
    if (!gpu_open(gpu_memory)) return 0;
    rt_log("gpu: the top screen's layers are its own from now on");
    return 1;
}

static int sets_known[GPU_SETS];

static void save(const char *path, const uint32_t *px, int w, int stride) {
    SDL_Surface *p = SDL_CreateSurfaceFrom(w, 192, SDL_PIXELFORMAT_XBGR8888, (void *)(uintptr_t)px, stride * 4);
    if (p) SDL_SaveBMP(p, path), SDL_DestroySurface(p);
}

/* The picture just drawn against the CPU's (video.c's gpu_reference). Too different: both are kept to be looked at, and
 * the CPU draws from now on. */
static void check(SDL_Renderer *ren, const GpuSet *s, const uint8_t *curve) {
    static uint32_t got[GPU_W * 192];
    int stride;
    const uint32_t *px = VITA_GXM_ForeignPixels(ren, SDL_GetRenderTarget(ren), &stride);
    if (!px) return;
    for (int y = 0; y < 192; y++) memcpy(&got[y * GPU_W], &px[y * stride], (size_t)s->w * 4);
    if (gpu_compare(s, got, GPU_W, curve)) return;
    video_gpu_wrong();
    save(VITA_DATA_DIR "gpu-got.bmp", got, s->w, GPU_W), save(VITA_DATA_DIR "gpu-want.bmp", s->want, s->w, GPU_W);
    rt_log("gpu: the CPU draws from now on; " VITA_DATA_DIR "gpu-got.bmp and gpu-want.bmp show why");
}

/* Into the target texture set in ren, w x h pixels. curve: 256 bytes, the Color setting's. */
void vita_gpu_draw(SDL_Renderer *ren, GpuSet *s, int w, int h, const uint8_t *curve) {
    int i = s->index;
    if (!sets_known[i]) {
        sets_known[i] = 1;
        const SceGxmTextureAddrMode clamp = SCE_GXM_TEXTURE_ADDR_CLAMP, round = SCE_GXM_TEXTURE_ADDR_REPEAT;
        texture(&bgs_tex[i], s->bgs, SCE_GXM_TEXTURE_FORMAT_U8_RRRR, GPU_BGS_W, GPU_BGS_H, round); /* not U8_R111: the byte is the alpha there */
        texture(&pal_tex[i], s->pal, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, 256, 2, clamp);
        texture(&objs_tex[i], s->objs, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, GPU_W, 192, clamp);
        texture(&cpu_tex[i], s->cpu, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, GPU_W, 192, clamp);
        texture(&curve_tex[i], s->curve, SCE_GXM_TEXTURE_FORMAT_U8_RRRR, 256, 2, clamp);
    }
    Uint64 t0 = SDL_GetTicksNS();
    gpu_textures(s, curve);
    GpuVert *v = verts[i];
    static const GpuQuad *of[MAX_QUADS];
    int quads = 0, rects = 0, from[GPU_KINDS + 1];
    for (int kind = 0; kind < GPU_KINDS; kind++) { /* a program after another */
        from[kind] = quads;
        for (int b = 0; b < GPU_LISTS; b++)
            for (int k = 0; k < s->n[b] && quads < MAX_QUADS; k++) if (s->quad[b][k].kind == kind) of[quads] = &s->quad[b][k], gpu_verts(of[quads], v + quads * 4, 2.0f / w, -2.0f / h), quads++;
    }
    from[GPU_KINDS] = quads;
    for (int b = 0; b < GPU_LISTS; b++)
        for (int k = 0; k < s->rects[b] && quads + rects < MAX_QUADS; k++) {
            GpuQuad q = {.x0 = s->rect[b][k].x0, .x1 = s->rect[b][k].x1, .y0 = s->rect[b][k].y0, .y1 = s->rect[b][k].y1};
            gpu_verts(&q, v + (quads + rects++) * 4, 2.0f / w, -2.0f / h);
        }
    static unsigned drawn, draws, failed, tiles; /* log */
    static Uint64 ns, slow_ns;
    SceGxmContext *c;
    SceGxmShaderPatcher *patcher;
    VITA_GXM_ForeignBegin(ren, &c, &patcher);
    sceGxmSetViewport(c, w / 2.0f, w / 2.0f, h / 2.0f, -h / 2.0f, 0.5f, 0.5f);
    sceGxmSetRegionClip(c, SCE_GXM_REGION_CLIP_NONE, 0, 0, 0, 0);
    sceGxmSetFrontStencilFunc(c, SCE_GXM_STENCIL_FUNC_ALWAYS, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, 0xFF, 0xFF);
    sceGxmSetVertexProgram(c, vertex_program);
    sceGxmSetVertexStream(c, 0, v);
    sceGxmSetFragmentTexture(c, 0, &bgs_tex[i]), sceGxmSetFragmentTexture(c, 1, &pal_tex[i]);
    sceGxmSetFragmentTexture(c, 2, &objs_tex[i]), sceGxmSetFragmentTexture(c, 3, &curve_tex[i]);
    for (int kind = 0; kind < GPU_KINDS; kind++) {
        if (from[kind + 1] > from[kind]) sceGxmSetFragmentProgram(c, compose_programs[kind]);
        for (int a = from[kind], b; a < from[kind + 1]; a = b) {
            for (b = a + 1; b < from[kind + 1] && gpu_alike(of[a], of[b]); b++) {}
            float u[GPU_UNIFORMS][4];
            void *buffer = NULL;
            gpu_uniforms(of[a], u);
            if (sceGxmReserveFragmentDefaultUniformBuffer(c, &buffer) < 0) { failed++; continue; }
            sceGxmSetUniformDataF(buffer, uniforms[kind], 0, GPU_UNIFORMS * 4, &u[0][0]);
            sceGxmDraw(c, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, indices + a * 6, (unsigned)(b - a) * 6);
            draws++;
        }
    }
    if (rects) {
        sceGxmSetFragmentProgram(c, pixels_program);
        sceGxmSetFragmentTexture(c, 0, &cpu_tex[i]), sceGxmSetFragmentTexture(c, 1, &curve_tex[i]);
        sceGxmDraw(c, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, indices + quads * 6, (unsigned)rects * 6);
    }
    VITA_GXM_ForeignEnd(ren);
    Uint64 t1 = SDL_GetTicksNS();
    tiles += s->drawn, ns += t1 - t0;
    if (vita_opt.profile && drawn % 60 == 30) { /* now and then: how long the GPU takes, waited for */
        int stride;
        VITA_GXM_ForeignPixels(ren, SDL_GetRenderTarget(ren), &stride);
        slow_ns = SDL_GetTicksNS() - t1;
    }
    if (++drawn == 300) {
        if (vita_opt.profile) rt_log("gpu: a picture is %.1f ms to hand over, %u drawings, %u tiles renewed; the last waited for, %.1f ms; %u refused", (double)ns / 300e6, draws / 300, tiles / 300, (double)slow_ns / 1e6, failed);
        drawn = draws = failed = tiles = 0, ns = 0;
    }
    if (s->want) check(ren, s, curve);
}
