#!/usr/bin/env bash
# From your ROM to a VPK. Everything goes to work/ (or $WORK), which is not in git.
#   scripts/build.sh path/to/rom.nds [another.nds]
# The European or the American ROM: a VPK that plays both. The Japanese: one for that game. One of each: a VPK that plays
# all three.
# Needs VITASDK, cmake 3.25+, ninja, git, curl and python3 with capstone.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"; WORK="${WORK:-$ROOT/work}"
[ $# -ge 1 ] && [ $# -le 2 ] || { echo "usage: scripts/build.sh path/to/rom.nds [another.nds]" >&2; exit 1; }
: "${VITASDK:?set VITASDK to where VitaSDK is}"; export VITASDK PATH="$VITASDK/bin:$PATH"
for tool in cmake ninja git curl python3 patch make arm-vita-eabi-gcc; do command -v $tool > /dev/null || { echo "$tool is missing" >&2; exit 1; }; done
python3 -c "import capstone" 2> /dev/null || { echo "python3's capstone is missing (python3-capstone, or pip install capstone)" >&2; exit 1; }

EGG_COMMIT=fa13b7b36de32922f51ed89dcbaac2f67669fa91
SDL=SDL3-3.4.18; SDL_SHA=9c75cf16330322c217dedd2e0609f1124f1b54b8633e763467b4684d0f4334a3
FFMPEG_COMMIT=b08d7969c550a804a59511c7b83f2dd8cc0499b8 # n7.1

ROMS=() REGIONS=()
for rom in "$@"; do
  case "$(sha1sum < "$rom" | cut -d' ' -f1)" in
    a6c69d789a6f2e31b27fba950423bea3c2f30a37) region=YQUP name=European ;;
    11f9e8204e484eab42181b210c9f214584be75bf) region=YQUE name=American ;;
    afc91a3f1f6c1bd02845b76416239e4dabfae19f) region=YQUJ name=Japanese ;;
    *) echo "$rom is not an unmodified dump of Chrono Trigger for the DS (European, American or Japanese)" >&2; exit 1 ;;
  esac
  echo "== The $name ROM ($region)"
  ROMS+=("$(realpath "$rom")") REGIONS+=("$region")
done
if [ $# = 2 ]; then
  case "${REGIONS[*]}" in
    "YQUJ YQUJ") echo "Both are the Japanese ROM" >&2; exit 1 ;;
    *YQUJ*) ;;
    *) echo "One of them is enough: the European and the American game are the same program" >&2; exit 1 ;;
  esac
fi
mkdir -p "$WORK"; cd "$WORK"

fetch() { # url commit folder: moved into place whole, so an interrupted run starts it again
  [ -d "$3" ] && return
  rm -rf "$3.part"; git init -q "$3.part"
  git -C "$3.part" fetch -q --depth 1 "$1" "$2"
  git -C "$3.part" checkout -q FETCH_HEAD
  [ -z "${4:-}" ] || git -C "$3.part" apply "$4"
  mv "$3.part" "$3"
}
# The patched source is made again when the patch is another.
if [ -f egg.patch ] && ! cmp -s egg.patch "$ROOT/patches/egg-of-time.patch"; then rm -rf egg; fi
echo "== Egg of Time"
fetch https://github.com/power-pudu/egg-of-time "$EGG_COMMIT" egg "$ROOT/patches/egg-of-time.patch"
cp "$ROOT/patches/egg-of-time.patch" egg.patch

if [ ! -d prefix/lib/cmake/SDL3 ]; then
  echo "== SDL"
  curl -sSfLO "https://github.com/libsdl-org/SDL/releases/download/release-${SDL#SDL3-}/$SDL.tar.gz"
  echo "$SDL_SHA  $SDL.tar.gz" | sha256sum -c -
  rm -rf "$SDL"; tar xzf "$SDL.tar.gz"
  patch -s -d "$SDL" -p1 < "$ROOT/patches/sdl-vitagxm.patch"
  cmake -S "$SDL" -B sdl-build -G Ninja -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake" -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="$WORK/prefix" -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST_LIBRARY=OFF > sdl.log
  cmake --build sdl-build >> sdl.log && cmake --install sdl-build >> sdl.log
fi
if [ ! -f prefix/lib/libswresample.a ] || ! cmp -s ffmpeg.sh "$ROOT/scripts/ffmpeg.sh"; then
  echo "== FFmpeg (sound only)"
  fetch https://github.com/FFmpeg/FFmpeg.git "$FFMPEG_COMMIT" ffmpeg
  rm -rf ffmpeg-build
  sh "$ROOT/scripts/ffmpeg.sh" ffmpeg ffmpeg-build "$WORK/prefix" > ffmpeg.log 2>&1 || { tail -20 ffmpeg.log >&2; exit 1; }
  cp "$ROOT/scripts/ffmpeg.sh" ffmpeg.sh
fi
if [ -z "${VITASHARK_DIR:-}" ]; then # the shader compiler's library (VitaSDK's own package of it is too old)
  VITASHARK_DIR="$WORK/shark"
  if [ ! -f shark/lib/libvitashark.a ]; then
    echo "== vitaShaRK"
    mkdir -p shark
    curl -sSfL https://github.com/vitasdk/packages/releases/download/master/taihen.tar.xz | tar xJ -C shark
    fetch https://github.com/bythos14/SceShaccCgExt d3c83efceedeca3be863d0c1f19bb145daf1685f shacccgext
    cmake -S shacccgext -B shacccgext-build -G Ninja -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake" -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_C_FLAGS="-std=gnu17 -I$WORK/shark/include" -DCMAKE_CXX_FLAGS="-I$WORK/shark/include" -DCMAKE_INSTALL_PREFIX="$WORK/shark" > shark.log
    cmake --build shacccgext-build >> shark.log || { tail -20 shark.log >&2; exit 1; }
    find shacccgext-build -name libSceShaccCgExt.a -exec cp {} shark/lib/ \;
    cp shacccgext/include/shacccg_ext.h shark/include/
    fetch https://github.com/Rinnegatamante/vitaShaRK df24065e65098b2d1ac533760109ad4367573f28 vitashark
    make -C vitashark CC="arm-vita-eabi-gcc -I$WORK/shark/include" libvitashark.a >> shark.log
    cp vitashark/source/vitashark.h shark/include/ && cp vitashark/libvitashark.a shark/lib/
  fi
fi
for i in "${!ROMS[@]}"; do
  region="${REGIONS[$i]}"
  [ ! -f "gen-$region/sources.cmake" ] || continue
  echo "== The game's code, from the ROM ($region)"
  [ -x dsd ] || { curl -sSfLo dsd.part https://github.com/AetiasHax/ds-decomp/releases/download/v0.12.1/dsd-linux-x86_64 && chmod +x dsd.part && mv dsd.part dsd; }
  rm -rf "extract-$region" "gen-$region"
  ./dsd rom extract --rom "${ROMS[$i]}" --output-path "extract-$region"
  python3 -I egg/tools/recomp/recomp.py "$WORK/egg" "$WORK/gen-$region" --extract "$WORK/extract-$region"
done
NAME="$(IFS=-; echo "${REGIONS[*]}")" OTHER=""
[ $# = 1 ] || OTHER="$WORK/gen-${REGIONS[1]}"
echo "== The port (the game's code is large: from ten minutes to an hour)"
build() { # vita-elf-create fails when the code happens to end too near the data ("segment 1 overlaps"): moved then
  for gap in 0 2048 4096 8192; do
    cmake -DVITA_GAP=$gap "build-$NAME" > cmake.log
    if cmake --build "build-$NAME" 2>&1 | tee build.log; then return 0; fi
    grep -q "segment 1 overlaps" build.log || return 1
  done
  return 1
}
cmake -S "$ROOT/vita" -B "build-$NAME" -G Ninja -DCMAKE_BUILD_TYPE=Release -DSDL3_DIR="$WORK/prefix/lib/cmake/SDL3" -DFFMPEG_DIR="$WORK/prefix" \
  -DVITASHARK_DIR="$VITASHARK_DIR" -DEGG_DIR="$WORK/egg" -DEGG_GEN="$WORK/gen-${REGIONS[0]}" -DEGG_GEN_OTHER="$OTHER" > cmake.log
build
cp "build-$NAME/ct.vpk" "ct-vita-$NAME.vpk"
echo "== Done: $WORK/ct-vita-$NAME.vpk (it holds the game's code: for yourself, not to be shared)"
