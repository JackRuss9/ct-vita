# Chrono Trigger DS for PS Vita

A native port of *Chrono Trigger* (Nintendo DS) to the PS Vita. It builds [Egg of Time](https://github.com/power-pudu/egg-of-time),
the static recompilation of the game for PC, over SDL3 for the Vita. There is no emulator in it.
Building needs vitaShaRK (its `include/` and `lib/`, in `VITASHARK_DIR`); drawing with the GPU needs `ur0:/data/libshacccg.suprx` on the console.

**In progress.** It plays on the console: the opening movie, the field, the world map and battles. What changed in each version, and how it was checked, is in [NOTES.md](NOTES.md).

**No game data is included, and no program either:** the program holds the game's code translated from the ROM, so everyone
builds their own from their own dump. The ROM has to be the European one (`YQUP`, SHA-1
`a6c69d789a6f2e31b27fba950423bea3c2f30a37`).

## Building

Linux or WSL with [VitaSDK](https://vitasdk.org), CMake 3.25, Ninja, curl and Python 3 with `capstone`:

```sh
scripts/build.sh path/to/ct.nds   # work/build-vita/ct.vpk
```

## Installing

1. Install the VPK with VitaShell.
2. Copy the ROM to `ux0:data/ct/` (any name ending in `.nds`).
3. Recommended: [CapUnlocker](https://github.com/GrapheneCt/CapUnlocker/releases), which opens the fourth core.

Saves (`.sav`), save states, settings (`eggoftime.ini`, `controls.ini`, `vita.ini`) and the log (`ct.log`) are kept in the same folder.

## Optional files

They come from your own copies; none is included here. Folders are in `ux0:data/ct/`.

| File | What it does |
|---|---|
| `mods/cutscenes/<name>.mp4` | A movie to play instead of the game's (`op_ds`, `m1_ds` ... `m7_ds`, `enosp1_ds`, `enosp2_ds`), with the console's own decoder: H.264 and AAC, 960x544 at best. [`tools/hd_movies.py`](tools/hd_movies.py) makes them, enlarged, from your ROM; [`tools/steam_movies.py`](tools/steam_movies.py), from the Steam version's |
| `resources/resources.bin` | From the Steam version (`steamapps/common/Chrono Trigger`): its translations, Spanish among them, in System Settings > Language. The one [egg-of-time-vita](https://github.com/HctrRB/egg-of-time-vita)'s tool trims should do too |
| `resources/001.dat` ... `008.dat`, `007-en.dat` | From the Steam version, beside `resources.bin`: its movies as they are, 1080p (not tried on the console) |

## Controls

The buttons are where the DS has them: Circle A, Cross B, Triangle X, Square Y. Select, on the title menu or with the game paused, opens the
System Settings, where they can be changed.

## Repository

| | |
|---|---|
| `vita/` | the Vita layer and its CMake project |
| `patches/` | changes to Egg of Time |
| `scripts/build.sh` | from the ROM to the VPK |
| `NOTES.md` | how it works, measurements, what is next |
| `docs/first-attempt`, `tools/first-attempt` | the investigation of 13-14 December. Its crash is explained in the notes |

The Vita layer is under the MIT licence, as [Egg of Time](https://github.com/power-pudu/egg-of-time/blob/main/LICENSE.md). *Chrono Trigger* is
a trademark of Square Enix; this is a fan project with no relation to Square Enix or Nintendo.
