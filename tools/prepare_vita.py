#!/usr/bin/env python3
"""Apply the first native PS Vita build adaptation to a clean Egg of Time checkout."""
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]
def edit(path, old, new, label):
    p = ROOT / path
    s = p.read_text()
    if new in s:
        print(f"already applied: {label}")
        return
    if old not in s:
        raise SystemExit(f"Cannot safely patch {path}: expected text not found ({label})")
    p.write_text(s.replace(old, new, 1))
    print(f"patched: {label}")

edit("runtime/game_build.c",
'''#define DEFAULT_ROM "rom/CT.nds"''',
'''#ifdef __vita__
#define DEFAULT_ROM "ct.nds"
#else
#define DEFAULT_ROM "rom/CT.nds"
#endif''',
"Vita ROM path (ux0:/data/ct/ct.nds)")

# Vita launchers may pass a bare filename (e.g. ct.nds) as argv[1]. Resolve
# relative ROM arguments against the writable data directory, just like the default.
edit("runtime/game_build.c",
'''    if (rom_arg) snprintf(rom, sizeof rom, "%s", rom_arg);''',
'''    if (rom_arg) {
#ifdef __vita__
        if (strchr(rom_arg, ':') == NULL && rom_arg[0] != '/')
            data_path(rom, sizeof rom, rom_arg);
        else
            snprintf(rom, sizeof rom, "%s", rom_arg);
#else
        snprintf(rom, sizeof rom, "%s", rom_arg);
#endif
    }''',
"resolve relative Vita ROM arguments inside ux0:/data/ct")

edit("runtime/game_build.c",
'''    int ok = rt_load_rom(rom) || (!rom_arg && rt_load_rom(DEFAULT_ROM));''',
'''    rt_log("rom: argv='%s' data_dir='%s' resolved='%s'",
           rom_arg ? rom_arg : "(null)", rt_data_dir(), rom);
#ifdef __vita__
    int ok = rt_load_rom(rom);
#else
    int ok = rt_load_rom(rom) || (!rom_arg && rt_load_rom(DEFAULT_ROM));
#endif''',
"diagnose Vita ROM argument and avoid bare relative fallback")

# Keep exactly one Vita directory branch. Earlier revisions could insert
# duplicate branches because path normalisation changed the patch anchor.
main_c = ROOT / "runtime/main.c"
main_text = main_c.read_text()
vita_native = """#elif defined(__vita__)
static void find_dirs(void) {
    /* Keep ROM, saves, states and log beside the user's ROM on SD2Vita. */
    snprintf(install_dir, sizeof install_dir, "%s", "ux0:data/ct/");
    snprintf(data_dir, sizeof data_dir, "%s", "ux0:data/ct/");
}
"""
vita_slash = vita_native.replace("ux0:data/ct/", "ux0:/data/ct/")
main_text = main_text.replace(vita_native, "").replace(vita_slash, "")
anchor = "#else\nstatic void find_dirs(void) {\n    const char *base = SDL_GetBasePath();"
if anchor not in main_text:
    raise SystemExit("Cannot safely normalise Vita find_dirs branch")
main_text = main_text.replace(anchor, vita_native + anchor, 1)
main_c.write_text(main_text)
print("normalised: exactly one Vita writable data directory branch")

import re
boot_c = ROOT / "runtime/boot.c"
boot_text = boot_c.read_text()
boot_new_prefix = '''int rt_load_rom(const char *path) {
    SDL_IOStream *f = SDL_IOFromFile(path, "rb");
#ifdef __vita__
    /* Try both Vita path spellings: ux0:data/... and ux0:/data/.... */
    if (!f && strncmp(path, "ux0:/", 5) == 0) {
        char vita_path[1024];
        snprintf(vita_path, sizeof vita_path, "ux0:%s", path + 5);
        rt_log("rom: retrying '%s'", vita_path);
        f = SDL_IOFromFile(vita_path, "rb");
        if (f) rt_log("rom: opened '%s'", vita_path);
    } else if (!f && strncmp(path, "ux0:", 4) == 0) {
        char vita_path[1024];
        snprintf(vita_path, sizeof vita_path, "ux0:/%s", path + 4);
        rt_log("rom: retrying '%s'", vita_path);
        f = SDL_IOFromFile(vita_path, "rb");
        if (f) rt_log("rom: opened '%s'", vita_path);
    }
#endif
    if (!f) {
        rt_log("rom: cannot open '%s': %s", path, SDL_GetError());
        return 0;
    }
'''
boot_pattern = r'int rt_load_rom\(const char \*path\) \{\n.*?(?=    Sint64 size = SDL_GetIOSize\(f\);)'
if boot_new_prefix in boot_text:
    print("already applied: Vita ROM path fallback and diagnostics")
else:
    boot_text, count = re.subn(boot_pattern, boot_new_prefix, boot_text, count=1, flags=re.S)
    if count != 1:
        raise SystemExit("Cannot safely patch runtime/boot.c: could not locate rt_load_rom opening block")
    boot_c.write_text(boot_text)
    print("patched: replace rt_load_rom opening block; path retries now run before failure return")

boot_c = ROOT / "runtime/boot.c"
boot_text = boot_c.read_text()
size_log = '''#ifdef __vita__
    rt_log("rom: opened '%s'; SDL_GetIOSize=%lld", path, (long long)size);
#endif'''
if size_log in boot_text:
    print("already applied: Vita ROM open and file size diagnostics")
else:
    size_pattern = r'    Sint64 size = SDL_GetIOSize\\(f\\);\\n    if \\(size < 0x200\\) \\{.*?\\n    \\}'
    size_replacement = '''    Sint64 size = SDL_GetIOSize(f);
#ifdef __vita__
    rt_log("rom: opened '%s'; SDL_GetIOSize=%lld", path, (long long)size);
#endif
    if (size < 0x200) {
#ifdef __vita__
        rt_log("rom: rejected '%s': file size %lld is below 512 bytes", path, (long long)size);
#endif
        SDL_CloseIO(f);
        return 0;
    }'''
    boot_text, count = re.subn(size_pattern, size_replacement, boot_text, count=1, flags=re.S)
    if count != 1:
        raise SystemExit("Cannot safely patch runtime/boot.c: could not locate ROM size check")
    boot_c.write_text(boot_text)
    print("patched: Vita ROM open and file size diagnostics")

boot_text = boot_c.read_text()
if "size_t total = 0;" in boot_text and "rom: read stalled" in boot_text:
    print("already applied: chunked ROM reads with diagnostics")
else:
    read_diag_pattern = r'    size_t got = rt_rom\\.data \\? SDL_ReadIO\\(f, rt_rom\\.data, \\(size_t\\)size\\) : 0;.*?    rt_log\\("rom: read complete: %zu bytes from \'%s\'", got, path\\);\\n#endif'
    read_plain_pattern = r'    size_t got = rt_rom\\.data \\? SDL_ReadIO\\(f, rt_rom\\.data, \\(size_t\\)size\\) : 0;\\n    SDL_CloseIO\\(f\\);\\n    if \\(got != \\(size_t\\)size\\) return 0;'
    read_replacement = '''    if (!rt_rom.data) {
#ifdef __vita__
        rt_log("rom: allocation failed for %llu bytes", (unsigned long long)size);
#endif
        SDL_CloseIO(f);
        rt_rom.size = 0;
        return 0;
    }
    size_t total = 0;
    while (total < (size_t)size) {
        size_t remaining = (size_t)size - total;
        size_t chunk = remaining > 65536 ? 65536 : remaining;
        size_t got = SDL_ReadIO(f, rt_rom.data + total, chunk);
        if (got == 0) {
#ifdef __vita__
            rt_log("rom: read stalled at %llu/%llu bytes; SDL status=%d error='%s'",
                   (unsigned long long)total, (unsigned long long)size,
                   (int)SDL_GetIOStatus(f), SDL_GetError());
#endif
            SDL_CloseIO(f);
            free(rt_rom.data);
            rt_rom.data = NULL;
            rt_rom.size = 0;
            return 0;
        }
        total += got;
    }
    SDL_CloseIO(f);
#ifdef __vita__
    rt_log("rom: read complete: %llu bytes from '%s'", (unsigned long long)total, path);
#endif'''
    boot_text, count = re.subn(read_diag_pattern, read_replacement, boot_text, count=1, flags=re.S)
    if count != 1:
        boot_text, count = re.subn(read_plain_pattern, read_replacement, boot_text, count=1)
    if count != 1:
        raise SystemExit("Cannot safely patch runtime/boot.c: could not locate complete ROM read block")
    boot_c.write_text(boot_text)
    print("patched: chunked ROM reads with SDL status diagnostics")


edit("runtime/main.c",
'''    default_log_output(default_log_userdata, category, priority, message);''',
'''#ifndef __vita__
    default_log_output(default_log_userdata, category, priority, message);
#endif''',
"prevent SDL's Vita default logger from creating duplicate SDL_Log.txt")

edit("runtime/main.c",
'''    SDL_SetNumberProperty(props, SDL_PROP_THREAD_CREATE_STACKSIZE_NUMBER, 64 << 20);''',
'''#ifdef __vita__
    /* 64 MiB cannot fit in Vita user memory; 4 MiB is an initial measured-test value. */
    SDL_SetNumberProperty(props, SDL_PROP_THREAD_CREATE_STACKSIZE_NUMBER, 4 << 20);
#else
    SDL_SetNumberProperty(props, SDL_PROP_THREAD_CREATE_STACKSIZE_NUMBER, 64 << 20);
#endif''',
"Vita game-thread stack")

edit("runtime/rt_dispatch.c",
'''#include "rt.h"

const RtGame *rt_game;''',
'''#include "rt.h"

#ifdef __vita__
/* Vita statically links the ROM-specific generated game code. */
extern const RtGame egg_game;
#endif

const RtGame *rt_game;''',
"static game symbol declaration")

edit("runtime/rt_dispatch.c",
'''int rt_game_load(const char *path, const char **error) {
#ifdef __ANDROID__''',
'''int rt_game_load(const char *path, const char **error) {
#ifdef __vita__
    (void)path;
    const RtGame *g = &egg_game;
#elif defined(__ANDROID__)''',
"static game loader")

edit("runtime/rt_dispatch.c",
'''#else
    SDL_SharedObject *lib = SDL_LoadObject(path);
    if (!lib) {
        *error = SDL_GetError();
        return 0;
    }
    const RtGame *g = (const RtGame *)(void *)SDL_LoadFunction(lib, RT_GAME_SYMBOL);
#define UNLOAD(lib) SDL_UnloadObject(lib)
#endif
    if (!g || g->api_version != RT_API_VERSION) {''',
'''#elif !defined(__vita__)
    SDL_SharedObject *lib = SDL_LoadObject(path);
    if (!lib) {
        *error = SDL_GetError();
        return 0;
    }
    const RtGame *g = (const RtGame *)(void *)SDL_LoadFunction(lib, RT_GAME_SYMBOL);
#define UNLOAD(lib) SDL_UnloadObject(lib)
#endif
    if (!g || g->api_version != RT_API_VERSION) {''',
"loader platform branches")

edit("runtime/rt_dispatch.c",
'''        *error = g ? "the game library was built for another version of the runtime" : "not a game library";
        UNLOAD(lib);
        return 0;
    }
    if (strcmp(g->game_code, rt_rom.code) != 0) {
        *error = "the game library was built from another version of the game than this ROM";
        UNLOAD(lib);
        return 0;
    }
#undef UNLOAD''',
'''        *error = g ? "the game library was built for another version of the runtime" : "not a game library";
#ifndef __vita__
        UNLOAD(lib);
#endif
        return 0;
    }
    if (strcmp(g->game_code, rt_rom.code) != 0) {
        *error = "the game library was built from another version of the game than this ROM";
#ifndef __vita__
        UNLOAD(lib);
#endif
        return 0;
    }
#ifndef __vita__
#undef UNLOAD
#endif''',
"static loader cleanup")

edit("CMakeLists.txt",
'''project(EggOfTime C)

set(CMAKE_C_STANDARD 11)''',
'''project(EggOfTime C)

# Native PS Vita build: SDL3 must be the VitaSDK GXM build from VITASDK/portlibs.
if(VITA)
    set(EGG_VITA ON)
    include("$ENV{VITASDK}/share/vita.cmake")
    find_package(SDL3 CONFIG REQUIRED)
else()
    set(EGG_VITA OFF)
endif()

set(CMAKE_C_STANDARD 11)''',
"Vita toolchain setup")

edit("CMakeLists.txt",
'''add_library(eggoftime_game MODULE ${GEN_SOURCES})
set_target_properties(eggoftime_game PROPERTIES PREFIX "" OUTPUT_NAME "eggoftime_game"
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/game LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/game)
target_include_directories(eggoftime_game PRIVATE ${CMAKE_SOURCE_DIR}/runtime ${GEN_DIR})
target_compile_definitions(eggoftime_game PRIVATE RT_GAME_LIB)
# Generated code: huge functions with many labels; keep optimisation moderate so builds stay fast.
target_compile_options(eggoftime_game PRIVATE -O1 -w -fwrapv)
target_link_libraries(eggoftime_game PRIVATE eggoftime)''',
'''if(EGG_VITA)
    # Vita: statically link the ROM-specific recompilation.
    target_sources(eggoftime PRIVATE ${GEN_SOURCES})
    target_compile_definitions(eggoftime PRIVATE __vita__)
    target_include_directories(eggoftime PRIVATE ${CMAKE_SOURCE_DIR}/runtime ${GEN_DIR})
    target_compile_options(eggoftime PRIVATE -O1 -w -fwrapv)
else()
    add_library(eggoftime_game MODULE ${GEN_SOURCES})
    set_target_properties(eggoftime_game PROPERTIES PREFIX "" OUTPUT_NAME "eggoftime_game"
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/game LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/game)
    target_include_directories(eggoftime_game PRIVATE ${CMAKE_SOURCE_DIR}/runtime ${GEN_DIR})
    target_compile_definitions(eggoftime_game PRIVATE RT_GAME_LIB)
    # Generated code: huge functions with many labels; keep optimisation moderate so builds stay fast.
    target_compile_options(eggoftime_game PRIVATE -O1 -w -fwrapv)
    target_link_libraries(eggoftime_game PRIVATE eggoftime)
endif()''',
"static Vita game target")

p = ROOT / "CMakeLists.txt"
s = p.read_text()
# vita_create_self expects the target's output basename, not CMake's desktop title.
# Repair a literal backslash-n left by an earlier script revision.
s = s.replace('OUTPUT_NAME "eggoftime")' + chr(92) + 'n    vita_create_self',
              'OUTPUT_NAME "eggoftime")' + chr(10) + '    vita_create_self')
if 'set_target_properties(eggoftime PROPERTIES OUTPUT_NAME "eggoftime")' not in s:
    anchor = "    vita_create_self(eggoftime.self eggoftime)"
    if anchor not in s:
        raise SystemExit("ERROR: cannot locate vita_create_self() to fix ELF output name")
    s = s.replace(anchor, '    set_target_properties(eggoftime PROPERTIES OUTPUT_NAME "eggoftime")' + chr(10) + anchor, 1)
    p.write_text(s)
    print("added: Vita ELF output name expected by vita_create_self")
else:
    p.write_text(s)
    print("repaired/verified: Vita ELF output name")
if "vita_create_vpk(" not in s:
    s += '''

if(EGG_VITA)
    set(VITA_APP_NAME "Chrono Trigger")
    set(VITA_TITLEID "CTTR00001")
    set(VITA_VERSION "01.00")
    vita_create_self(eggoftime.self eggoftime)
    vita_create_vpk(eggoftime.vpk ${VITA_TITLEID} eggoftime.self
        VERSION ${VITA_VERSION}
        NAME ${VITA_APP_NAME}
        FILE sce_sys sce_sys)
endif()
'''
    p.write_text(s)
    print("added: Vita SELF/VPK packaging")
else:
    print("already applied: Vita SELF/VPK packaging")
# Reuse the already-tested sample's LiveArea metadata as a temporary packaging placeholder.
import shutil
sce_src = Path.home() / "vita-projects/vitasdk-samples/sdl3/redrectangle/sce_sys"
sce_dst = ROOT / "sce_sys"
if not sce_dst.exists():
    if not sce_src.is_dir():
        raise SystemExit(f"Missing Vita LiveArea metadata: {sce_src}")
    shutil.copytree(sce_src, sce_dst)
    print("copied: sample sce_sys metadata (placeholder icon/title assets)")
print("Vita source adaptation applied; ROM and extracted assets remain local.")

# RecompLauncher integration is desktop-only: its Unix-domain socket dependency
# (sys/un.h) is unavailable in VitaSDK. Keep Egg of Time's own local achievements enabled.
edit("CMakeLists.txt",
"""add_library(rl_achievements STATIC third_party/rl_achievements/rl_achievements.c
    third_party/rl_achievements/cjson/cJSON.c)
target_include_directories(rl_achievements PUBLIC third_party/rl_achievements
    PRIVATE third_party/rl_achievements/events_only third_party/rl_achievements/cjson)
target_compile_options(rl_achievements PRIVATE -w)
set_target_properties(rl_achievements PROPERTIES C_EXTENSIONS ON)""",
"""if(NOT EGG_VITA)
    add_library(rl_achievements STATIC third_party/rl_achievements/rl_achievements.c
        third_party/rl_achievements/cjson/cJSON.c)
    target_include_directories(rl_achievements PUBLIC third_party/rl_achievements
        PRIVATE third_party/rl_achievements/events_only third_party/rl_achievements/cjson)
    target_compile_options(rl_achievements PRIVATE -w)
    set_target_properties(rl_achievements PROPERTIES C_EXTENSIONS ON)
endif()""",
"disable RecompLauncher library on Vita")

edit("CMakeLists.txt",
"""target_link_libraries(eggoftime PRIVATE rl_achievements)""",
"""if(NOT EGG_VITA)
    target_link_libraries(eggoftime PRIVATE rl_achievements)
endif()""",
"skip RecompLauncher link on Vita")

edit("runtime/local_achievements.c",
"""#include "rl_achievements.h" """.rstrip(),
"""#ifndef __vita__
#include "rl_achievements.h"
#endif""",
"guard RecompLauncher header")

edit("runtime/local_achievements.c",
"""    rl_ach_set_info("egg-of-time", EGG_VERSION);
    if (rl_ach_init("", NULL, NULL)) rt_log("local achievements: started by RecompLauncher, events go to it");""",
"""#ifndef __vita__
    rl_ach_set_info("egg-of-time", EGG_VERSION);
    if (rl_ach_init("", NULL, NULL)) rt_log("local achievements: started by RecompLauncher, events go to it");
#endif""",
"guard RecompLauncher initialization")

edit("runtime/local_achievements.c",
"""static void launcher_frame(void) {
    static int casual;
    rl_ach_frame();
    if (!rl_ach_connected()) return;
    if (!casual && cheats_on()) casual = 1, rl_ach_casual("cheats");
    for (int i = 0; i < LA_COUNT; i++) {
        if (rl_sent[i] || !set[i].done()) rl_held[i] = 0;
        else if (++rl_held[i] >= HOLD_FRAMES) {
            rl_sent[i] = 1;
            rl_ach_event(set[i].id);
            rt_log("local achievements: event %s sent to RecompLauncher", set[i].id);
        }
    }
}""",
"""#ifndef __vita__
static void launcher_frame(void) {
    static int casual;
    rl_ach_frame();
    if (!rl_ach_connected()) return;
    if (!casual && cheats_on()) casual = 1, rl_ach_casual("cheats");
    for (int i = 0; i < LA_COUNT; i++) {
        if (rl_sent[i] || !set[i].done()) rl_held[i] = 0;
        else if (++rl_held[i] >= HOLD_FRAMES) {
            rl_sent[i] = 1;
            rl_ach_event(set[i].id);
            rt_log("local achievements: event %s sent to RecompLauncher", set[i].id);
        }
    }
}
#else
static void launcher_frame(void) {}
#endif""",
"disable launcher event bridge on Vita")

edit("runtime/local_achievements.c",
"""void la_state_loaded(void) {
    rl_ach_save_loaded();
    rl_ach_casual("save_state");
}""",
"""void la_state_loaded(void) {
#ifndef __vita__
    rl_ach_save_loaded();
    rl_ach_casual("save_state");
#endif
}""",
"guard launcher save-state notifications")

edit("runtime/local_achievements.c",
"""    if (rl_ach_quiet_toasts()) b.count = 0; /* the launcher shows its own */""",
"""#ifndef __vita__
    if (rl_ach_quiet_toasts()) b.count = 0; /* the launcher shows its own */
#endif""",
"guard launcher toast query")
