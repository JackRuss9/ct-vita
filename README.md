# Chrono Trigger DS — PS Vita

Native PS Vita port effort based on [Egg of Time](https://github.com/power-pudu/egg-of-time), a static recompilation project for the Nintendo DS version of Chrono Trigger.

This repository is the project log and will hold Vita-specific source changes, build configuration, technical findings, and reproducible instructions. The original game ROM, extracted game data, and generated game code are intentionally kept out of this public repository.

## Target

- Console: PS Vita OLED
- Firmware: 3.65 HENkaku Ensō
- Storage: 512 GB microSD via SD2Vita
- Toolchain: VitaSDK in WSL2 / Ubuntu
- Base project: Egg of Time
- ROM region: Europe (YQUP)
- Expected ROM SHA-1: `a6c69d789a6f2e31b27fba950423bea3c2f30a37`

The ROM and extracted data are supplied locally by the user. Do not commit the ROM, extracted assets, or generated game code.

## Current status

### Completed
- Cloned Egg of Time into the local working directory.
- Confirmed the VitaSDK toolchain is installed and its CMake toolchain file is present.
- Built and ran a minimal SDL3/GXM test VPK on the Vita. The red test rectangle was displayed successfully; this validates the basic SDL3 Vita build and VPK installation path.
- Obtained the required `dsd` v0.12.1 Linux binary.
- Extracted the European Chrono Trigger DS ROM successfully with:
  `dsd rom extract --rom rom/CT.nds --output-path extract`.

### In progress
- Run Egg of Time's Python recompilation step against the extracted European ROM.
- Inspect the generated build inputs and determine how to link the generated game code into a native Vita executable.
- Adapt Egg of Time's SDL/runtime integration for Vita (GXM renderer, memory/stack constraints, filesystem/save paths, and single-screen presentation).
- Produce and test the first Chrono Trigger VPK.

## Local workspace

Expected working tree:

```text
~/vita-projects/chrono-trigger-vita/
├── rom/          # User-provided ROM; do not commit
├── extract/      # dsd extraction output; do not commit
├── tools/dsd/    # Local dsd binary; do not commit
└── build-vita/   # Generated sources and Vita build output; do not commit
```

The upstream Egg of Time checkout is currently at commit `fa378d7` (2026-12-13), on `main`.

## Important technical notes

- SDL3's native PS Vita renderer is GXM. The minimal SDL3/GXM test has already succeeded, so another standalone graphics smoke test is not a project milestone.
- Egg of Time uses SDL_Renderer APIs. Compatibility of the complete renderer/runtime with SDL3's Vita GXM backend still needs to be verified in the actual game build.
- Egg of Time's desktop shader path attempts an OpenGL renderer; the Vita build should use the native GXM renderer instead.
- The upstream runtime creates the ARM9 game thread with a 64 MiB stack on desktop. This is likely unsuitable for Vita and must be investigated before choosing a replacement.
- The Android runtime/build path is not assumed to be directly reusable on Vita.

## Working rules

- Keep ROMs, extracted assets, and generated game code out of this public repository.
- Record verified results separately from hypotheses and pending work.
- Prefer reproducible one-line build commands and documented test results.
- Keep Vita-specific changes isolated and documented so upstream Egg of Time can be updated safely.
