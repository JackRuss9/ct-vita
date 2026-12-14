# Progress log

## 2026-12-13 — European ROM extraction and recompilation

### Verified environment and inputs
- Upstream base: Egg of Time, commit `fa378d7` (2026-12-13).
- ROM region: Europe, game code YQUP.
- Expected and previously verified ROM SHA-1: `a6c69d789a6f2e31b27fba950423bea3c2f30a37`.
- ROM extraction with `dsd` v0.12.1 completed successfully into the local `extract/` directory.
- The standalone SDL3/GXM smoke-test VPK was already run successfully on the target PS Vita.

### Recompiler result
Command executed:

```bash
python3 -I tools/recomp/recomp.py "$PWD" "$PWD/build-vita/gen" --extract "$PWD/extract" --no-comments
```

Reported output:

```text
functions=9021 entry_copies=8 insns=563208 unimpl=1073 linear_fallback=8 files=50 time=2.8s
  unimpl  923 m_ov008_whole_any
  unimpl  150 m_mobiclip_itcm_any
```

- Recompilation completed successfully (exit status 0; chained `&&` commands ran).
- 9,021 functions processed.
- 563,208 instructions processed.
- 50 generated C source files.
- Generated output directory size: 49 MiB.
- 8 entry copies and 8 linear fallbacks reported.
- 1,073 instructions/functions are reported under `unimpl`, grouped in the output as 923 for `m_ov008_whole_any` and 150 for `m_mobiclip_itcm_any`.

### Interpretation / caveats
- This confirms successful code generation, not a successful Vita compile or playable game.
- The two reported unimplemented groups appear associated with overlay 008 and Mobiclip ITCM from their labels. Their runtime impact has not yet been established; do not assume they are harmless or fatal without tracing their call paths and testing.
- The generated directory is local build output and must remain uncommitted.

### Next investigation
1. Inspect the complete generated output inventory, including headers and any generated CMake/source-list files.
2. Inspect the upstream build/runtime interface and determine whether generated C files can be statically linked into the Vita executable.
3. Identify the exact purpose and call paths of the two unimplemented groups before deciding whether they block boot/gameplay.
4. Proceed to the first real game build, reusing the already validated SDL3/GXM setup rather than repeating the standalone graphics test.

## 2026-12-13 — Generated source inventory

The successful recompilation produced these key artifacts:
- `dispatch.c` (~491 KB): generated dispatch implementation.
- `funcs.h` (~299 KB): generated function declarations/header.
- `sources.cmake` (~1.3 KB): generated source-list/build integration file.
- `itcm_00.c` and `mobiclip_itcm_00.c`.
- Main executable code split across `main_00.c` through `main_11.c`.
- Overlay code split across `ov000_00.c` through `ov018_00.c`, including `ov008_whole_00.c`.
- Total generated directory size: 49 MiB.

This confirms the expected generated dispatch/header/source-list artifacts and split C translation units exist. It does not establish the correct Vita link strategy; inspect `sources.cmake` and the upstream CMake/runtime loader before selecting static linking or a dynamic module. Generated files remain local and uncommitted.


## 2026-12-13 — First Vita CMake configure and platform dependency correction

- Installed Capstone 5.0.9 in the existing Python virtual environment at `~/vita-profiling/.venv`.
- CMake configuration succeeded when explicitly passed `-DPython3_EXECUTABLE="$HOME/vita-profiling/.venv/bin/python"`; the recompiler ran and regenerated 50 source files (9,021 functions, 563,208 instructions).
- First cross-compile reached the build stage but failed in `third_party/rl_achievements/rl_achievements.c` because that desktop RecompLauncher bridge includes POSIX `sys/un.h`, which is not provided by VitaSDK.
- Important distinction: `EGG_RETROACHIEVEMENTS=OFF` disables the online rcheevos integration, but upstream CMake still unconditionally creates and links the separate RecompLauncher event bridge (`rl_achievements`). It is not the same feature.
- Vita adaptation now skips building/linking that desktop-only bridge and compiles Egg of Time's own local achievements without RecompLauncher notifications on Vita. This preserves the game's local achievement system while removing the unsupported Unix-domain-socket dependency.
- This is a source-level correction, not yet build-verified. Next step: rerun the adaptation script, configure with the venv Python path, and compile again. No Vita VPK has been produced yet.


## 2026-12-13 — Vita ROM path diagnostic

- The latest device logs show that the game is attempting to open the bare relative path `ct.nds`, not `ux0:/data/ct/ct.nds`: `rom: cannot open 'ct.nds': Couldn't open ct.nds: No such file or directory`.
- This indicates that the Vita launch path is supplying a relative ROM argument (argv[1]); the existing default-ROM data-directory logic is therefore bypassed.
- Updated `tools/prepare_vita.py` to resolve relative Vita ROM arguments against the writable data directory, while preserving absolute paths. On the Vita build this should resolve `ct.nds` to `ux0:/data/ct/ct.nds`.
- The game runtime's own `eggoftime.log` is configured to use the Vita data directory `ux0:/data/ct/`. The separate `SDL_Log.txt` appears to come from SDL's platform logging output; its destination is not configured by Egg of Time's `open_log()` and has not yet been changed.
- This is a source/script change only. A new VPK still needs to be built and tested on the Vita; successful ROM loading is not yet verified.


## 2026-12-13 — ROM path retry and SDL duplicate log

- New Vita log confirms `argv=(null)`, data directory `ux0:data/ct/`, and resolved default ROM `ux0:data/ct/ct.nds`. The previous explanation that the launcher passed a bare `ct.nds` argument was incorrect.
- The reported `cannot open 'ct.nds'` came from the desktop-style fallback attempt using the bare default name after the resolved-path attempt failed. The Vita build now avoids that misleading relative fallback.
- Updated the ROM loader to try both Vita path spellings: `ux0:data/ct/ct.nds` and `ux0:/data/ct/ct.nds`, logging the alternate attempt and whichever spelling succeeds. This specifically tests the distinction raised by FileZilla's `/ux0:/data/ct` display.
- Confirmed in SDL3 `src/SDL_log.c` that `SDL_PLATFORM_VITA` writes its default log output to `ux0:/data/SDL_Log.txt`. Egg of Time's own logger also writes `eggoftime.log`. The Vita adaptation now skips forwarding each message to SDL's default logger while retaining the application's `eggoftime.log`.
- These are code/script changes only; the next clean Vita build must verify both path spellings and confirm that no new `SDL_Log.txt` is created.


## 2026-12-14 — Boot-stage instrumentation build and fifth diagnostic dump

- Ran `tools/patch_vita_boot_stage_markers.py --check` from the Egg of Time checkout; all eight expected anchors in `runtime/boot.c` were found exactly once.
- Applied the helper. It inserted the exported volatile `vita_boot_diag_stage` marker with values 1–8 across the ARM9 boot sequence. The patch adds no logging, syscalls, stack changes, or scheduler changes.
- Built successfully with `cmake --build build-vita -j$(nproc)` and copied the matching executable to `Downloads/eggoftime.elf`. The ELF is 32-bit ARM EABI5, statically linked, and not stripped.
- The global marker address is `0x82c63a64`, but the matching dump does not capture that address range. No marker value was recovered, so the boot stage remains unknown.
- The latest device log again confirms opening and fully reading the 134,217,728-byte ROM and initializing the gamepad. It ends after `VITA_DIAG create slot=0 co=0x8e6dbb38 stack=0x8e6dc050 size=8388608`; no stack-probe or yield-error line appears.
- New dump: `psp2core-1797193507-0x000514377d-eboot.bin.psp2dmp`. Matching ELF: `Downloads/eggoftime.elf`.
- Dump reports ARM9 PC `0xe0009684` (`SceLibKernel@1+0x6304`), LR `0xe000dcd7` (`SceLibKernel@1+0xa956`), SP `0x8eedbf00`, stop reason `0x10006 / STACK_OVERFLOW`. The SP is 0x150 below the top of the 8 MiB Minicoro stack and outside the native 4 MiB SDL stack. This does not indicate ordinary exhaustion of the Minicoro stack; the exact kernel cause is unresolved.
- Read 256 bytes from `mco_coro` at `0x8e6dbb38`. Cross-checked the structure layout against upstream Minicoro at `power-pudu/egg-of-time@fa378d7`; `user_data` is at offset `0x10` and contains `0x8e6d99c0`, expected to be the `RtThread *` supplied by `desc.user_data = t`.
- The next pending check is to read 256 bytes at `0x8e6d99c0` from the same dump, then map the bytes against the already-inspected local `RtThread` definition. Do not assume the target memory is captured until the parser confirms it.
- Preserve the existing ROM path/read changes and all prior diagnostics. Do not change Minicoro assembly or stack allocation without further evidence.
