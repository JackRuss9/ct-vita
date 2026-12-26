#!/bin/sh
# FFmpeg for the Vita, sound alone (LGPL 2.1): what the Steam version's music and the music mods need.
#   ffmpeg.sh <FFmpeg's source, 7.1> <build folder> <where it is installed>
# Its options are written as ints into fields that are enums, which this compiler makes a byte long if let.
set -e
SRC=$(cd "$1" && pwd) TO=$3
# Tables for transforms of 262,144 points and more, 16 MB that no sound needs.
sed -i -E '/262144|524288|1048576|2097152/d' "$SRC/libavutil/tx_template.c"
# HCA's window goes to vector_fmul_window, whose NEON version needs it at a multiple of 16; nothing says so in 7.1.
sed -i 's/^static const float window\[128\] =/static const DECLARE_ALIGNED(32, float, window)[128] =/' "$SRC/libavcodec/hca_data.h"
grep -q 'DECLARE_ALIGNED(32, float, window)' "$SRC/libavcodec/hca_data.h"
grep -q 'mem_internal.h' "$SRC/libavcodec/hca_data.h" || sed -i '0,/^#include/s//#include "libavutil\/mem_internal.h"\n#include/' "$SRC/libavcodec/hca_data.h"
mkdir -p "$2" "$TO" && cd "$2"
"$SRC/configure" --prefix="$TO" --enable-cross-compile --cross-prefix=arm-vita-eabi- --target-os=none --arch=armv7-a --cpu=cortex-a9 \
  --extra-cflags="-mfloat-abi=hard -mfpu=neon -Wl,-q -D_GNU_SOURCE -fno-short-enums" --extra-ldflags="-Wl,-q" --disable-shared --enable-static --disable-runtime-cpudetect \
  --disable-everything --disable-programs --disable-doc --disable-network --disable-debug --disable-pthreads --disable-autodetect --disable-iconv \
  --disable-avdevice --disable-avfilter --disable-swscale --disable-postproc --enable-swresample --enable-small \
  --enable-protocol=file \
  --enable-demuxer=hca,ogg,flac,mp3,wav,mov,aac,pcm_s16le --enable-parser=vorbis,opus,flac,mpegaudio,aac \
  --enable-decoder=hca,vorbis,opus,flac,mp3float,aac,pcm_s16le,pcm_s24le,pcm_s32le,pcm_f32le,pcm_u8,adpcm_ms,adpcm_ima_wav
make -j"$(nproc)" install
