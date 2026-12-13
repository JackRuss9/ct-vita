# Vita crash investigation: ARM9 stack overflow

Last updated: 2026-12-13

## Current runtime state

The current Chrono Trigger DS Vita build successfully:
- Opens `ux0:/data/ct/ct.nds`.
- Reads the complete 134,217,728-byte ROM.
- Initializes the Vita gamepad.

The application then exits. The second diagnostic core dump reports `STACK_OVERFLOW` for the `arm9` thread.

## Coroutine stack evidence

The runtime uses a Minicoro coroutine for the ARM9 game thread, with an 8 MiB stack.

Diagnostic log from the tested build:
```
VITA_DIAG create slot=0 co=0x8e7dbb38 stack=0x8e7dc050 size=8388608
VITA_DIAG entry co=0x8e7dbb38 sp=0x8efdc02f stack=0x8e7dc050 size=8388608
```

The core dump reports the ARM9 thread SP as `0x8efdae70`. This address lies inside the coroutine stack range `[0x8e7dc050, 0x8efdc050)`, approximately 74 KiB below its upper boundary. Therefore, the captured SP being outside the native SDL thread stack is expected while execution is on the Minicoro stack; it does not by itself prove that the coroutine stack has overflowed.

No `VITA_DIAG yield-error` message was present in the captured log. The Minicoro yield result therefore has not yet identified the failure.

## Crash address and symbol resolution

For the second dump, the runtime module mapping is:
- Runtime module base: `0x8107d000`
- ELF link base: `0x81000000`
- Captured runtime PC: `0x822aa678`
- Module-relative offset: `0x122d678`
- Corresponding ELF virtual address: `0x8222d678`

The address conversion is:
```
ELF VA = runtime PC - runtime module base + ELF link base
       = 0x822aa678 - 0x8107d000 + 0x81000000
       = 0x8222d678
```

Resolving `0x8222d678` against the matching `build-vita/eggoftime` ELF identifies the Vita import stub `sceIoWrite`. The disassembly places it in `.vitalink.fstubs.SceIofilemgr`; it is an import stub, not the implementation body of the system call.

The core parser's backtrace output for the second dump and matching ELF is:
```
ARM EHABI: stopped; verified transitions=0; stop=cantunwind
#0  captured-registers eggoftime@1+0x122d678  sceIoWrite
Qualified fallback (not unwind-verified):
#0  pc         eggoftime@1+0x122d678  sceIoWrite
#1  lr         eggoftime@1+0x1221680  _write_r
Qualification: PC is architectural; LR and stack-scan entries are not unwind-verified.
```

Important qualification: the PC is architectural evidence, but the LR-to-`_write_r` association is explicitly not unwind-verified. The unwinder stopped with `cantunwind` and verified zero transitions. We must not treat this as a proven caller chain or as proof that file writing caused the stack overflow.

## Logging and stdio investigation

The local source search (2026-12-13) found:
- `rt_log()` is defined in `runtime/main.c` and calls `SDL_LogMessageV(...)`.
- SDL logging output is overridden by `log_output()` in the same file.
- `log_output()` formats a line with `snprintf()` and writes it to `log_file` using `fputs()` (one call per line).
- Other stdio writes exist in `runtime/main.c`, including `fwrite()` when dumping RAM/ITCM, but those are separate paths.
- The executable symbol table contains `_write_r`, `fprintf`, `__sfvwrite_r`, `_fwrite_r`, and `fwrite`.

This makes the logging-to-file path a plausible route to the observed `sceIoWrite` import, because stdio output can ultimately reach Newlib's `_write_r` and the Vita file-I/O stub. It is only a hypothesis at this stage: the backtrace is not unwind-verified, and the available evidence does not yet identify which particular write call was active.

## Next investigation

1. Inspect the initialization and lifetime of `log_file`, including whether the custom SDL log callback can run from the ARM9 coroutine or another thread.
2. Determine whether the crash occurs during a log write, and identify the message/call site if possible.
3. If necessary, add narrowly scoped diagnostics around the custom `log_output()` file write (before/after `fputs`, with a recursion-safe mechanism) rather than increasing stack sizes speculatively.
4. Keep the existing Minicoro stack diagnostics until the cause is established.


### Follow-up: log file lifecycle and flush behavior (2026-12-13)

Inspection of `runtime/main.c` (lines 145–191) confirms:
- `log_file` is a static `FILE *`.
- `open_log()` opens `<data_dir>/eggoftime.log` in write mode (`fopen(path, "w")`).
- If opening succeeds, the code saves SDL's previous log callback (if not already saved) and installs the custom `log_output()` callback.
- On Vita, `log_output()` does not forward to the previous callback; it formats the message into a 4096-byte local buffer, calls `fputs(line, log_file)`, and then calls `fflush(log_file)` for every message.
- `rt_set_data_dir()` restores the previous SDL callback, closes the old log file if open, and opens a new one.

This confirms that every SDL log message after callback installation causes a stdio write followed by an explicit flush. It strengthens the logging path as a candidate for reaching `_write_r` / `sceIoWrite`, but does not establish that the ARM9 coroutine was the caller or that this path caused the crash. The next step is to trace the startup sequence and identify which logging calls can execute on the ARM9 thread before adding instrumentation.

## Build and dump identity

The ELF at `build-vita/eggoftime` was verified to have the same SHA-256 as the copied `Downloads/eggoftime.elf` used for the second diagnostic build. Use the second dump (`psp2core-1797186161-0x00015138c3-eboot.bin.psp2dmp`) with that ELF for continued analysis. Do not substitute the older dump or the unrelated `ct_ref/eggoftime.elf` without verifying the binary identity.
