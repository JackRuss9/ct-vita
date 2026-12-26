# Chrono Trigger DS for PS Vita

A native port of *Chrono Trigger* (Nintendo DS) to the PS Vita. It builds [Egg of Time](https://github.com/power-pudu/egg-of-time),
the static recompilation of the game for PC, over SDL3 for the Vita. There is no emulator in it.

It plays the opening, the field, the world map and battles at 60 pictures a second most of the time; it has not been played through to the
end yet. What changed in each version, and how it was checked, is in [NOTES.md](NOTES.md).

- The picture fills the Vita's screen, as in Egg of Time: wide, one screen, the layers put together by the GPU.
- The sound goes on at its pace while the game loads.
- With files of your own copy of the Steam version: its translations (Spanish, German, Italian...), music, sounds, movies and wider rooms.
- HD movies, save states, cheats and the rest of Egg of Time's settings, in System Settings.

**No game data is included, and no program either.** The program holds the game's code translated from the ROM, so there is no VPK to
download: everyone builds their own from their own dump. Please do not share yours.

## ROMs

| Game | Code | SHA-1 | |
|---|---|---|---|
| Europe | `YQUP` | `a6c69d789a6f2e31b27fba950423bea3c2f30a37` | the one it is played with |
| USA | `YQUE` | `11f9e8204e484eab42181b210c9f214584be75bf` | the same program as the European: a VPK made from either plays both |
| Japan | `YQUJ` | `afc91a3f1f6c1bd02845b76416239e4dabfae19f` | another program: a VPK made from it, or from it and one of the others to play all three |

## Building

On Linux, or on Windows with WSL (Ubuntu). Once, the tools:

```sh
sudo apt install git curl python3 python3-capstone cmake ninja-build make patch xz-utils bzip2
git clone https://github.com/vitasdk/vdpm && cd vdpm
export VITASDK=$HOME/vitasdk PATH=$HOME/vitasdk/bin:$PATH
./bootstrap-vitasdk.sh && ./install-all.sh && cd ..
```

Then the port, which brings Egg of Time, SDL and FFmpeg by itself and takes from ten minutes to an hour:

```sh
git clone https://github.com/JackRuss9/ct-vita && cd ct-vita
scripts/build.sh path/to/rom.nds                # work/ct-vita-YQUP.vpk
scripts/build.sh path/to/rom.nds japanese.nds   # work/ct-vita-YQUP-YQUJ.vpk, which plays all three
```

## Installing

1. Install the VPK with VitaShell.
2. Copy the ROM to `ux0:data/ct/` (any name ending in `.nds`).
3. The console needs the shader compiler, `ur0:data/libshacccg.suprx` ([ShaRKF00D](https://github.com/Rinnegatamante/ShaRKF00D) gets it). Without it the processor
   does all the drawing, and it is slower. The first start compiles the shaders and may start again by itself.
4. Recommended: [CapUnlocker](https://github.com/GrapheneCt/CapUnlocker/releases), which opens the fourth core.

Saves (`.sav`), save states, settings (`eggoftime.ini`, `controls.ini`, `vita.ini`) and the log (`ct.log`) are kept in the same folder.

## Optional files

They come from your own copies; none is included here. Folders are in `ux0:data/ct/`.

| File | What it does |
|---|---|
| `mods/cutscenes/<name>.mp4` | A movie to play instead of the game's (`op_ds`, `m1_ds` ... `m7_ds`, `enosp1_ds`, `enosp2_ds`), with the console's own decoder: H.264 and AAC, 960x544 at best. [`tools/hd_movies.py`](tools/hd_movies.py) makes them, enlarged, from your ROM |
| `resources/resources.bin` | From the Steam version (`steamapps/common/Chrono Trigger`): its translations, music, sounds and wider rooms |
| `resources/001.mp4` ... `008.mp4`, `007-en.mp4` | The Steam version's movies at the screen's size, made by the tool below |
| `resources/001.dat` ... `008.dat`, `007-en.dat` | The Steam version's movies as they are, 1080p, beside `resources.bin`. Not tried on the console: better the ones above |
| `resources/font.ttf` | For the Steam version's Korean and Chinese: a font with their letters. The European languages need none |
| `mods/music/BGM_xx.ogg`, `mods/sounds/SE_xxx.ogg` | Music and sounds of your own (OGG, Opus, FLAC, MP3, WAV, M4A), named as Egg of Time does. They come before the Steam version's |

**The easy way to the Steam version's files**: `ct-steam-files-windows.zip`, in the [releases](https://github.com/JackRuss9/ct-vita/releases). Extract it, open
`ct-steam-files.exe` and copy the `resources` folder it makes to `ux0:data/ct/`. It finds your Steam copy, makes the movies 960x544 and leaves out of
`resources.bin` what the port does not use (300 MB of 416). On Linux and macOS, with Go and FFmpeg: `cd tools/steam && go build && ./ct-steam-files`.

Everything in `resources/` is used as soon as it is there, but for the language, chosen in System Settings > Language. Each part can be turned off
in System Settings > Steam version. The first time, the console measures the 417 sounds to play them as loud as the game's: until it is
done, for a minute or more, the game's own are heard. It keeps the result in `resources/levels.dat`.

## Controls

The buttons are where the DS has them: Circle A, Cross B, Triangle X, Square Y. Select, on the title menu or with the game paused, opens the
System Settings, where they can be changed.

## Repository

| | |
|---|---|
| `vita/` | the Vita layer and its CMake project |
| `patches/` | changes to Egg of Time |
| `scripts/` | from the ROM to the VPK; FFmpeg for the Vita |
| `tools/` | the movies |
| `NOTES.md` | how it works, measurements, what is next |
| `docs/first-attempt`, `tools/first-attempt` | the investigation of 13-14 December. Its crash is explained in the notes |

The Vita layer is under the [MIT licence](LICENSE), as [Egg of Time](https://github.com/power-pudu/egg-of-time/blob/main/LICENSE.md). It is linked with SDL (zlib licence), vitaShaRK and
FFmpeg, sound alone, under the LGPL 2.1 (`scripts/ffmpeg.sh` builds it, from source). *Chrono Trigger* is
a trademark of Square Enix; this is a fan project with no relation to Square Enix or Nintendo.
