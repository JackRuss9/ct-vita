# Chrono Trigger DS for PS Vita: Egg of Time's runtime (patched, EGG_DIR), the game code recompiled from the player's
# ROM (EGG_GEN, tools/recomp/recomp.py) and SDL3, in one program.
cmake_minimum_required(VERSION 3.25)
if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE PATH "toolchain")
endif()
project(ct_vita C)
include("${VITASDK}/share/vita.cmake" REQUIRED)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_EXTENSIONS ON)

set(CT_VERSION 01.00)
set(EGG_DIR "" CACHE PATH "Egg of Time, patched")
set(VITASHARK_DIR "" CACHE PATH "vitaShaRK's include/ and lib/")
set(FFMPEG_DIR "" CACHE PATH "FFmpeg's include/ and lib/ (scripts/ffmpeg.sh)")
set(EGG_GEN "" CACHE PATH "Generated game code (gen/)")
set(EGG_GEN_OTHER "" CACHE PATH "Another ROM's, for a package that plays both: the Japanese beside the European or American")
set(VITA_GAP 0 CACHE STRING "bytes between the code and the data; another when vita-elf-create says that they overlap")
find_package(SDL3 CONFIG REQUIRED)

file(GLOB RUNTIME CONFIGURE_DEPENDS "${EGG_DIR}/runtime/*.c")
# Desktop and phone parts: building the game library, Discord, the movies' player, online achievements.
list(FILTER RUNTIME EXCLUDE REGEX "/(discord_presence|elf_load|rom_extract|recomp_project|recomp_translate|recomp_gen|movie|media_stubs|cheevos)\\.c$")

# The runtime once, and a program with it for each kind of ROM: a DS game's code is some 20 MB here, of memory too.
add_library(runtime OBJECT ${RUNTIME} vita.c gpu.c movie.c discord_stub.c)
set(FLAGS -mcpu=cortex-a9 -mfpu=neon -fwrapv -fno-strict-aliasing -fno-optimize-sibling-calls)
set(DEFINES EGG_SINGLE_SCREEN=1 EGG_VERSION="vita-00.03" CT_VERSION="00.03") # the game code's: fixed, or a new version compiles it all again
target_include_directories(runtime PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" stubs "${EGG_DIR}/runtime")
target_compile_definitions(runtime PRIVATE ${DEFINES})
target_compile_options(runtime PRIVATE ${FLAGS})
target_link_libraries(runtime PRIVATE SDL3::SDL3-static)

function(ct_program target gen self)
  file(GLOB GAME CONFIGURE_DEPENDS "${gen}/*.c")
  add_executable(${target} ${GAME} program.c $<TARGET_OBJECTS:runtime>)
  target_include_directories(${target} PRIVATE "${EGG_DIR}/runtime" "${gen}")
  target_compile_definitions(${target} PRIVATE ${DEFINES} CT_PROGRAM="${self}")
  target_compile_options(${target} PRIVATE ${FLAGS})
  set_source_files_properties(${GAME} PROPERTIES COMPILE_OPTIONS "-O2;-w")
  # Whole modules in one function that calls itself a thousand deep (the movies' decoder): at -O2 each call's frame takes
  # 2.5 KB of stack, at -O1 56 bytes.
  set(DEEP ${GAME})
  list(FILTER DEEP INCLUDE REGEX "/(mobiclip_itcm_00|ov008_whole_00)\\.c$")
  set_source_files_properties(${DEEP} PROPERTIES COMPILE_OPTIONS "-O1;-w")
  target_link_directories(${target} PRIVATE ${FFMPEG_DIR}/lib ${VITASHARK_DIR}/lib)
  target_link_options(${target} PRIVATE -Wl,-q -Wl,-z,nocopyreloc -Wl,--wrap=rename -Wl,--no-enum-size-warning)
  target_link_libraries(${target} PRIVATE SDL3::SDL3-static avformat avcodec swresample avutil m
    vitashark SceShaccCgExt SceShaccCg_stub_weak taihen_stub SceKernelDmacMgr_stub SceKernelModulemgr_stub
    SceAppMgr_stub SceAvPlayer_stub SceAudio_stub SceSysmodule_stub SceGxm_stub ScePower_stub SceKernelThreadMgr_stub SceSysmem_stub SceIofilemgr_stub SceProcessmgr_stub)
  vita_create_self(${self} ${target} UNSAFE)
endfunction()
set_source_files_properties(program.c PROPERTIES COMPILE_DEFINITIONS VITA_GAP=${VITA_GAP})

set_source_files_properties("${EGG_DIR}/runtime/main.c" PROPERTIES COMPILE_DEFINITIONS "CT_RELEASE=\"${CT_VERSION}\"")
set_source_files_properties(${RUNTIME} vita.c gpu.c movie.c discord_stub.c PROPERTIES COMPILE_OPTIONS "-O2;-Wall;-Wno-unused-function")
set_source_files_properties(gpu.c PROPERTIES COMPILE_OPTIONS "-O2;-Wall;-I${VITASHARK_DIR}/include")
set_source_files_properties("${EGG_DIR}/runtime/video.c" PROPERTIES COMPILE_OPTIONS "-O3;-Wall;-Wno-unused-function")
# FFmpeg (scripts/ffmpeg.sh) is compiled with enums as ints, and so must be what reads its structures.
set_source_files_properties("${EGG_DIR}/runtime/music.c" "${EGG_DIR}/runtime/sound_mod.c" PROPERTIES COMPILE_OPTIONS "-O2;-Wall;-Wno-unused-function;-fno-short-enums;-I${FFMPEG_DIR}/include")

set(VITA_MKSFOEX_FLAGS "${VITA_MKSFOEX_FLAGS} -d ATTRIBUTE2=12")
ct_program(ct "${EGG_GEN}" eboot.bin)
set(files)
if(EGG_GEN_OTHER)
  ct_program(ct_other "${EGG_GEN_OTHER}" other.bin)
  list(APPEND files FILE "${CMAKE_CURRENT_BINARY_DIR}/other.bin" other.bin)
endif()
foreach(f icon0.png livearea/contents/bg.png livearea/contents/startup.png livearea/contents/template.xml)
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/sce_sys/${f}")
    list(APPEND files FILE "${CMAKE_CURRENT_SOURCE_DIR}/sce_sys/${f}" "sce_sys/${f}")
  endif()
endforeach()
vita_create_vpk(ct.vpk CTTR00001 eboot.bin VERSION ${CT_VERSION} NAME "Chrono Trigger"
  ${files} FILE "${EGG_DIR}/LICENSE.md" egg-of-time-LICENSE.md)
if(EGG_GEN_OTHER)
  add_dependencies(ct.vpk-vpk other.bin-self)
endif()
