#!/usr/bin/env bash
# From a ROM to ct.vpk. Everything goes to work/, which is not in git.
#   scripts/build.sh path/to/ct.nds
# Needs VITASDK, cmake 3.25+, ninja, curl and python3 with capstone.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"; WORK="${WORK:-$ROOT/work}"
ROM="$(realpath "${1:?usage: scripts/build.sh path/to/ct.nds}")"
: "${VITASDK:?set VITASDK}"; export PATH="$VITASDK/bin:$PATH"
EGG_COMMIT=fa13b7b36de32922f51ed89dcbaac2f67669fa91
SDL=SDL3-3.4.18; SDL_SHA=9c75cf16330322c217dedd2e0609f1124f1b54b8633e763467b4684d0f4334a3
echo "a6c69d789a6f2e31b27fba950423bea3c2f30a37  $ROM" | sha1sum -c - || { echo "Not the European ROM (YQUP)" >&2; exit 1; }
mkdir -p "$WORK"; cd "$WORK"

if [ ! -d egg ]; then
  git init -q egg
  git -C egg fetch -q --depth 1 https://github.com/power-pudu/egg-of-time "$EGG_COMMIT"
  git -C egg checkout -q FETCH_HEAD
  git -C egg apply "$ROOT/patches/egg-of-time.patch"
fi
if [ ! -d sdl-prefix ]; then
  curl -sSfLO "https://github.com/libsdl-org/SDL/releases/download/release-${SDL#SDL3-}/$SDL.tar.gz"
  echo "$SDL_SHA  $SDL.tar.gz" | sha256sum -c -
  tar xzf "$SDL.tar.gz"
  patch -d "$SDL" -p1 < "$ROOT/patches/sdl-vitagxm.patch" # the GXM context lent to vita/gpu.c
  cmake -S "$SDL" -B sdl-build -G Ninja -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake" -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="$WORK/sdl-prefix" -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST_LIBRARY=OFF
  cmake --build sdl-build && cmake --install sdl-build
fi
if [ ! -d gen ]; then
  curl -sSfLo dsd https://github.com/AetiasHax/ds-decomp/releases/download/v0.12.1/dsd-linux-x86_64 && chmod +x dsd
  ./dsd rom extract --rom "$ROM" --output-path extract
  python3 -I egg/tools/recomp/recomp.py "$WORK/egg" "$WORK/gen" --extract "$WORK/extract"
fi
cmake -S "$ROOT/vita" -B build-vita -G Ninja -DCMAKE_BUILD_TYPE=Release -DSDL3_DIR="$WORK/sdl-prefix/lib/cmake/SDL3" -DVITASHARK_DIR="${VITASHARK_DIR:?vitaShaRK: a folder with its include/ and lib/, SceShaccCgExt too}" \
  -DEGG_DIR="$WORK/egg" -DEGG_GEN="$WORK/gen"
cmake --build build-vita
echo "$WORK/build-vita/ct.vpk"
