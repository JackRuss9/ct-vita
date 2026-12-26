#!/usr/bin/env bash
# The tool for Windows, with an FFmpeg of its own: tools/steam/windows.sh <folder to work in> <out.zip>
# Needs go, git, make, nasm, zip and x86_64-w64-mingw32-gcc (Ubuntu: golang-go gcc-mingw-w64-x86-64 nasm zip).
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"; mkdir -p "$1"; WORK="$(cd "$1" && pwd)"; OUT="$(realpath -m "$2")"
FFMPEG_COMMIT=b08d7969c550a804a59511c7b83f2dd8cc0499b8 # n7.1
X264_COMMIT=31e19f92f00c7003fa115047ce50978bc98c3a0d
cd "$WORK"
fetch() { [ -d "$3" ] && return; rm -rf "$3.part"; git init -q "$3.part"; git -C "$3.part" fetch -q --depth 1 "$1" "$2"; git -C "$3.part" checkout -q FETCH_HEAD; mv "$3.part" "$3"; }
fetch https://github.com/mirror/x264 "$X264_COMMIT" x264
fetch https://github.com/FFmpeg/FFmpeg.git "$FFMPEG_COMMIT" ffmpeg
if [ ! -f prefix/lib/libx264.a ]; then
  (cd x264 && ./configure --host=x86_64-w64-mingw32 --cross-prefix=x86_64-w64-mingw32- --prefix="$WORK/prefix" --enable-static --disable-cli --disable-opencl --bit-depth=8 && make -j"$(nproc)" install) > x264.log 2>&1
fi
if [ ! -f ffmpeg-build/ffmpeg.exe ]; then
  mkdir -p ffmpeg-build && (cd ffmpeg-build && PKG_CONFIG_LIBDIR="$WORK/prefix/lib/pkgconfig" ../ffmpeg/configure --enable-cross-compile --cross-prefix=x86_64-w64-mingw32- --target-os=mingw32 --arch=x86_64 \
    --pkg-config=pkg-config --pkg-config-flags=--static --enable-gpl --enable-libx264 --extra-ldflags=-static --disable-everything --disable-doc --disable-debug --disable-network \
    --disable-autodetect --enable-w32threads --disable-avdevice --disable-ffplay --disable-ffprobe --enable-protocol=file,pipe --enable-demuxer=mov --enable-muxer=mp4 \
    --enable-decoder=h264,aac --enable-parser=h264,aac --enable-encoder=libx264,aac --enable-filter=scale,pad,setsar,format,aresample,aformat,null,anull --enable-bsf=h264_mp4toannexb,extract_extradata,aac_adtstoasc \
    && make -j"$(nproc)" ffmpeg.exe) > ffmpeg.log 2>&1
fi
rm -rf ct-steam-files && mkdir ct-steam-files
(cd "$HERE" && CGO_ENABLED=0 GOOS=windows GOARCH=amd64 go build -trimpath -ldflags="-s -w" -o "$WORK/ct-steam-files/ct-steam-files.exe" .)
cp ffmpeg-build/ffmpeg.exe ct-steam-files/ && x86_64-w64-mingw32-strip ct-steam-files/ffmpeg.exe
cp ffmpeg/COPYING.GPLv2 ct-steam-files/ffmpeg-LICENSE.txt
sed 's/$/\r/' "$HERE/README.txt" > ct-steam-files/README.txt
rm -f "$OUT" && zip -q -r "$OUT" ct-steam-files && ls -la "$OUT"
