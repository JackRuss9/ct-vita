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

The core dump reports the ARM9 thread SP as `0x8efdae70`. This address lies inside the coroutine stack range `[0x8e7dc050, 0x8efdc050)`, `0x11e0` (4,576 bytes) below its upper boundary. Therefore, the captured SP being outside the native SDL thread stack is expected while execution is on the Minicoro stack; it does not by itself prove that the coroutine stack has overflowed.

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


### Follow-up: Vita kernel thread-stack bounds and Minicoro (2026-12-13)

The previous stack-distance statement is corrected: the captured ARM9 SP `0x8efdae70` is `0x11e0` (4,576 bytes), not ~74 KiB, below the coroutine stack's upper boundary `0x8efdc050`. It remains inside the 8 MiB Minicoro range.

Source inspection of upstream Egg of Time `runtime/thread.c` and `runtime/third_party/minicoro.h` confirms:
- `THREAD_STACK_SIZE` is 8 MiB.
- Minicoro's ARM EABI context switch explicitly replaces `sp` with the coroutine's initial stack pointer and later saves/restores that SP.
- Minicoro's default allocator places the coroutine object, context, storage, and its 8 MiB stack together in one heap allocation. It has custom allocation callbacks (`mco_desc.alloc_cb/dealloc_cb`) which can be overridden.
- The first coroutine's `coro_entry()` diagnostic calls `rt_log()` immediately after switching onto that heap-backed stack. The crash PC resolves to the `sceIoWrite` import stub; LR's `_write_r` resolution is not unwind-verified. This makes the first log write on the coroutine stack a strong candidate trigger, but does not prove that the kernel rejected the custom stack.

SDL3's Vita thread backend (`src/thread/vita/SDL_systhread.c`) creates threads with `sceKernelCreateThread` and accepts stack sizes up to `0x2000000` (32 MiB). It exposes the current Vita thread ID through `SDL_GetCurrentThreadID()`. VitaSDK exposes `sceKernelGetThreadInfo` and `SceKernelThreadInfo.stack/stackSize` for querying the registered thread stack. The public documentation describes these fields but does not document whether the stack pointer is the low or high endpoint; runtime validation against a local stack probe is required.

Working hypothesis: the Vita kernel/coredump stack-overflow classification may be caused by running syscalls while SP is on a heap-backed Minicoro stack outside the native SDL thread's registered stack range. This would explain why the first `sceIoWrite` reached from `coro_entry()` is implicated even though the SP is within Minicoro's own 8 MiB allocation. This is not yet established by public SDK documentation; treat it as a testable hypothesis, not a confirmed kernel rule.

Proposed experiment (not yet applied or built): allocate Minicoro coroutine blocks from the lower portion of the `arm9` SDL/Vita thread's own registered stack, leaving a separate upper reserve for the scheduler's native call stack. SDL's documented Vita backend permits a 32 MiB thread stack. With 8 MiB coroutine stacks, this requires a bounded per-thread stack pool (for example, up to three coroutine blocks plus a 4 MiB scheduler reserve). Use `sceKernelGetThreadInfo` to obtain the stack range, validate the current native SP is inside it, and only then hand out aligned blocks via Minicoro's custom allocator. This avoids putting the coroutine SP outside the kernel-managed thread stack range without changing Minicoro's ARM context-switch assembly.

Important constraints:
- A single 8 MiB coroutine cannot simply be placed in the existing 4 MiB SDL stack.
- Multiple emulated DS threads require separate coroutine stack regions; a single 8 MiB block is not a complete solution.
- The proposed pool capacity must be checked against actual Chrono Trigger thread creation. If more than three simultaneous coroutine slots are required, the pool design/stack sizes need adjustment.
- Do not interpret the 32 MiB SDL limit as evidence that 32 MiB is necessarily available in the process budget. A Vita build and runtime allocation test are required.

References inspected:
- VitaSDK user thread-manager API: `sceKernelGetThreadInfo`, `SceKernelThreadInfo.stack` and `stackSize`.
- SDL3 Vita thread backend: `src/thread/vita/SDL_systhread.c` (32 MiB maximum; kernel thread creation).
- Upstream Egg of Time `runtime/thread.c` and `runtime/third_party/minicoro.h` (ARM EABI stack switch and allocator callbacks).


### Experimental patch prepared (not yet run locally)

Added `tools/patch_vita_coroutine_stack.py` in the ct-vita repository (latest patch commit `efc13a4326d7b35c0b2a285d7e759e35bc3a7340`). It applies a bounded experimental allocator in `runtime/thread.c`: query the current Vita thread's registered stack with `sceKernelGetThreadInfo`, validate the current native SP against the reported range, and allocate up to three 8 MiB Minicoro blocks from the lower portion of that native stack while reserving 4 MiB at the top for the dispatcher. It also raises the SDL `arm9` thread stack request from 4 MiB to 32 MiB, the maximum accepted by SDL's Vita backend.

This is an experiment to test the registered-stack hypothesis, not a confirmed final architecture. The patch has not been compiled or run in this environment. It will fail coroutine creation explicitly if the Vita stack query is invalid, the reported stack range does not contain the native SP, the stack budget is insufficient, or the game requests more than three coroutine slots. Inspect the local diff and compile before installing the VPK.


### Qualification: coroutine logging did execute successfully (2026-12-13)

The captured `eggoftime.log` includes the `VITA_DIAG entry` message emitted from inside `coro_entry()`. Since the Vita log callback explicitly calls `fflush()` for each line, at least one log write/flush completed while SP was on the Minicoro stack. Therefore, a blanket rule that Vita rejects every syscall made from a heap-backed coroutine stack is not supported and is weakened by the observed log. The `sceIoWrite` PC may correspond to a later write or a different call site; the fallback LR remains unverified.

The coredump format also has a `STACK_INFO` note containing per-thread peak and current stack-use counters. The next high-value check is to extract those values for `arm9` from the existing second dump. That will help distinguish actual native-thread stack exhaustion from the parser's stop-reason label and the coroutine's independent stack bounds before committing to the 32 MiB/native-stack allocator experiment.


### Second dump: registered native stack vs captured SP (2026-12-13)

The user ran `psp2-core-parse stack --json` on the second dump. It reports:
- `arm9` native registered stack: `[0x92901000, 0x92d01000)`, exactly 4 MiB.
- Captured SP: `0x8efdae70`, which is outside that native range by `0x3926190` bytes below its lower boundary.
- The SP remains inside the Minicoro allocation `[0x8e7dc050, 0x8efdc050)`, only `0x11e0` bytes below the Minicoro stack's upper boundary.
- The 256-byte memory capture at SP includes the already-written `VITA_DIAG entry` log text, corroborating that the coroutine had entered and executed its first diagnostic log.

This strongly establishes that the crash snapshot's SP was on Minicoro's alternate stack, not the Vita-registered `arm9` stack. It does not by itself prove why the kernel assigned stop reason `0x10006`, but it makes a registered-stack bounds issue a materially stronger explanation than ordinary exhaustion of the 8 MiB Minicoro stack. The coredump's `STACK_INFO` usage counters are not included in this parser output, so no peak/current usage conclusion can be drawn from this command.

The experiment script `tools/patch_vita_coroutine_stack.py` now supports `--check`, which validates every expected source anchor without modifying local files. Latest revision: `ce704ff180fa581ee85e3b7b27b84229df66fd69`. Only after the check succeeds should the patch be applied. It requests a 32 MiB native `arm9` stack and places up to three complete Minicoro allocation blocks (each including coroutine metadata and its 8 MiB stack) in the lower part, preserving 4 MiB at the top for the native dispatcher. This remains an experimental workaround and must be validated on device.


### STACK_INFO extracted from the second dump (2026-12-13)

The user extracted the complete `STACK_INFO` note using `psp2-core-parse notes ... STACK_INFO --json`. The note is complete (format version 4, five records, no trailing bytes). The parser's compatible decoder in `TibixDev/vita-crashdump` identifies each 16-byte record as: unknown 32-bit word, thread ID, peak stack use, current stack use.

The record matching `arm9` is index 4:
- Thread UID: `1073807837` = `0x400101dd`.
- Peak stack use: `5124` bytes.
- Current stack use: `0` bytes.
- The raw producer words are `0x1404` and `0x0`.

This is a low recorded peak relative to the 4 MiB registered SDL stack, and the reported current use is zero. It does **not** show the native SDL stack approaching exhaustion. Combined with the captured SP being inside the 8 MiB Minicoro stack but outside the registered SDL stack, the evidence now weighs strongly against ordinary exhaustion of the native 4 MiB stack.

Caution: these counters describe the producer's per-thread stack accounting; the note does not document how the kernel accounts for a user-space context switch to Minicoro's heap-backed stack. In particular, a zero current-use counter in this crash record must not be interpreted as proof that no stack was in use. The exact kernel reason for stop code `0x10006` is still not established. The leading hypothesis remains that the Vita's stack-overflow detection/accounting is incompatible with the active alternate Minicoro stack, but this needs a controlled runtime test.

**Correction to the previous section:** the STACK_INFO counters are now available; the earlier statement that they could not be extracted is superseded by this section. No source patch or VPK change has been made.


### Follow-up: SDL stack request reconciled with the dump (2026-12-13)

The user's local diff of `runtime/main.c` confirms that the Vita build explicitly requests a 4 MiB SDL `arm9` stack (`4 << 20`), with the 64 MiB request retained only for non-Vita builds. The second dump reports the same 4 MiB native stack range, `[0x92901000, 0x92d01000)`. Therefore, the 4 MiB dump range is consistent with the local source and is not evidence of SDL ignoring a 64 MiB request. The upstream 64 MiB setting must not be used to reason about this local Vita build.

The installed VitaSDK SDL package is version 3.4.16 and links statically from `/usr/local/vitasdk/arm-vita-eabi/lib/libSDL3.a`. Inspection of SDL 3.4.16's generic thread creation code and Vita backend shows that the stack-size property is propagated and the Vita backend clamps requests to a maximum of 32 MiB. In this build the request is already 4 MiB, so the clamp is not relevant to the observed value.

The `vita-crashdump` parser source confirms the `STACK_INFO` note format: a header with a count at offset 4, followed by 16-byte entries containing an unknown 32-bit field, thread ID, peak stack use, and current stack use. The relevant thread ID in the dump is `0x400101dd` (`arm9`). The local `psp2-core-parse stack --json` output does not expose these counters.

The original second dump is not currently attached in the active conversation files, so the counters cannot be extracted from the data available here. Do not infer peak/current stack usage from the parser's stack-range output. Next required input: the original `psp2core-1797186161-0x00015138c3-eboot.bin.psp2dmp` file, or an extraction of its `STACK_INFO` note for thread `0x400101dd`.

No source patch or VPK change has been made as part of this investigation.


### Interpretation correction and Minicoro allocator review (2026-12-13)

The ARM EABI Minicoro context setup was inspected directly. On Vita, `_mco_makectx()` initializes the coroutine SP to `stack_base + stack_size`; the ARM stack grows downward. Therefore, the captured SP being only `0x11e0` below the coroutine stack's upper boundary means approximately 4.6 KiB of stack has been consumed from its initial top, **not** that the coroutine is nearly out of stack. The `STACK_INFO` peak value of 5,124 bytes is consistent in scale with that shallow stack use. This further rules against an 8 MiB Minicoro stack exhaustion at the captured point.

The Minicoro ARM EABI switch assembly explicitly saves the outgoing SP and loads the incoming SP (`str sp` / `ldr sp`). The stack is a manually switched user-space stack; the Vita kernel thread remains the same SDL-created thread.

Review of `tools/patch_vita_coroutine_stack.py` found an important capacity limitation: it reserves only three coroutine allocation slots, whereas `runtime/thread.c` supports up to 64 simultaneously allocated emulated game threads (`MAX_THREADS = 64`). If the game creates a fourth live emulated thread, the experimental allocator will fail with "coroutine stack pool exhausted". The current patch also places slot 0 at the aligned low end of the reported native stack without an explicit low-end guard reserve; this must be reviewed before relying on it, because the SDK documentation does not specify whether the returned stack range includes any kernel guard/sentinel area.

Consequently, the existing three-slot/32 MiB experiment is not yet a generally valid solution for the runtime. It may still serve as a narrowly scoped diagnostic test during early boot, but it must not be presented as a complete implementation. A production solution needs either (a) a measured, defensible per-coroutine stack size and capacity that fits the real maximum concurrent thread count, or (b) a different stack-switching architecture that keeps the active SP within the native thread's registered range without reserving a full 8 MiB block for every emulated thread.

The VitaSDK user API documents `sceKernelGetThreadInfo` fields `stack` and `stackSize`, and `sceKernelGetThreadStackFreeSize`, but does not document the precise stack-end convention or whether the reported range can safely be repurposed for independent coroutine stacks. The SDL 3.4.16 Vita backend passes the requested stack size to `sceKernelCreateThread` and clamps it to 32 MiB maximum. Neither source proves that arbitrary portions of the native stack can safely be used as coroutine storage.

No code patch or VPK has been produced from this review.


### Next diagnostic: compare Vita stack accounting on native and Minicoro SP (2026-12-13)

A new local patch helper, `tools/patch_vita_stack_query.py`, has been added. It modifies only `runtime/thread.c` and is intended to be run from the Chrono Trigger/Egg of Time checkout:

```sh
python3 ../ct-vita/tools/patch_vita_stack_query.py --check
python3 ../ct-vita/tools/patch_vita_stack_query.py
```

The diagnostic calls `sceKernelGetThreadStackFreeSize(sceKernelGetThreadId())` twice on the same SDL/Vita thread:
1. Before the first `mco_resume()`, while SP is on the registered native SDL stack.
2. At the start of `coro_entry()`, after Minicoro has switched SP to its heap-backed coroutine stack.

It records the thread ID, returned free-size/error value, and a local SP probe for each stage. It deliberately does not log from the coroutine stage. The two results are printed only after `mco_resume()` returns to the native stack, avoiding a diagnostic log write from the alternate stack. If the coroutine-side query itself triggers the failure, the resulting core dump should capture that failure point.

Interpretation:
- Same thread ID is expected; Minicoro changes SP, not the underlying Vita kernel thread.
- A sensible native result and a coroutine result that is an error, anomalous, or associated with a different stack accounting value would support an interaction between the kernel stack-accounting API and the alternate SP.
- Similar plausible values would weaken that hypothesis, but would not by themselves prove all syscalls are safe from the coroutine stack.
- If the game crashes before the first coroutine yield, the post-resume log will not be emitted; inspect the new core dump and the probe globals in the matching ELF if necessary.

This is a diagnostic only: it does not change stack sizes, allocation strategy, scheduling, or logging behavior. It has been committed to the documentation/experimentation repository, but has **not** been applied to the user's local checkout, compiled, or tested on the Vita.

**Chronology correction:** the earlier paragraph above saying the original dump was unavailable and requesting its STACK_INFO note is superseded by the later extracted-note section. The verified ARM9 record is peak 5,124 bytes and current 0 bytes; do not treat the earlier request as still outstanding. Likewise, the later Minicoro SP analysis supersedes any suggestion that the captured SP was close to exhausting the 8 MiB coroutine stack.



### Static review of native-vs-coroutine stack probe (2026-12-13)

Reviewed the committed helper `tools/patch_vita_stack_query.py` (blob `bcf12821a341d3527e7b7847b207dfe343895f0d`) against its documented intent.

Confirmed from the helper itself:
- It changes only `runtime/thread.c`.
- It samples the native stack once, immediately before the first `mco_resume()`.
- It samples again at the start of `coro_entry()`, after Minicoro has switched SP.
- It defers `rt_log()` until control has returned from `mco_resume()` to the native stack.
- It records the thread UID, return value from `sceKernelGetThreadStackFreeSize()`, and a local stack-marker address. A negative return is copied into the separate error field.

Review limitations and cautions:
- This helper is a probe, not a fix. It does not modify stack allocation or Minicoro context switching.
- The coroutine-side call to `sceKernelGetThreadStackFreeSize()` is intentionally the risky operation under investigation. If it faults or terminates the thread, the deferred report will not execute; the core dump must be inspected instead.
- The report function runs after every `mco_resume()` once the native sample has been taken. This can produce repeated lines, and the coroutine sample is the most recently recorded entry sample, not a per-resume history.
- The helper records a local marker address as an SP proxy, not the architectural SP register itself. Compiler frame layout can place the marker some bytes away from SP. The addresses are useful for distinguishing the two stack regions, but should not be described as exact SP values.
- The helper assumes a 32-bit Vita target when formatting addresses through `%08x` and casting to `unsigned`; that matches ARMv7 Vita, but the code is platform-specific by design.
- No compile, link, VPK, or hardware execution has been performed by this review. The helper is not confirmed applied to the user's local Egg of Time checkout.

Interpretation discipline:
- If both calls return normally, that weakens the hypothesis that this specific stack-free query itself fails on Minicoro's stack. It does not prove arbitrary Vita syscalls or libc calls are safe from alternate stacks.
- If the coroutine call returns a negative error while the native call succeeds, that is evidence of stack-accounting dependence, not automatically proof of the original crash cause.
- If the process crashes during the coroutine-side query, correlate the crash PC and captured SP with the matching ELF and Minicoro stack bounds before drawing conclusions.

Next source-level improvement, if the first run is inconclusive: capture the actual ARM SP with a small ARM inline-assembly helper (rather than a C local marker), while keeping the syscall result and logging deferred to the native stack. Do not combine that change with stack-size or allocator changes in the same experiment.



### Probe revision: capture the architectural ARM SP (2026-12-13)

Updated `tools/patch_vita_stack_query.py` in commit `156abbcdf8d35d0ea0eb47eb8164f16714816e65`.

The generated Vita diagnostic now captures the ARM `sp` register directly with GCC inline assembly:

```c
uintptr_t sp;
__asm__ volatile("mov %0, sp" : "=r"(sp));
```

This replaces the previous address-of-local-variable proxy. The sample is taken in the probe function before the kernel stack-free query, so the recorded address corresponds to the actual active stack pointer at the measurement point (including the probe function's own frame).

The report is also limited to one emission: after the first `mco_resume()` that successfully reaches `coro_entry()` and returns to the native scheduler stack. This avoids repeating the same two samples on every subsequent coroutine resume.

Static review only:
- The inline assembly is specifically for the 32-bit ARM Vita target; it is not portable C.
- It captures SP at the point of the inline assembly, not at the instant of entering `coro_entry()` or inside the kernel syscall.
- The kernel query remains the operation under test. If it crashes, the deferred log will not be emitted; inspect the matching core dump and, if retained in the dump, the probe globals.
- No local source tree, compiler, linker, VPK, or PS Vita hardware was available to validate this revision. It has not been compiled or run.

The next device run should apply the helper only after its `--check` passes, inspect the generated diff, build/install the VPK, and capture the complete log plus any new core dump. Do not combine this measurement-only revision with the experimental native-stack allocator or a stack-size change.



### Patch-anchor verification against the pinned upstream runtime (2026-12-13)

Fetched the upstream `runtime/thread.c` at the project's documented base revision `power-pudu/egg-of-time@fa378d7`. Its Git blob is `df582e2533a83597a08a3901a67f21d3e1fd44b8`.

All four exact anchors used by `tools/patch_vita_stack_query.py` occur exactly once in that file:
- `#include <stdlib.h>`
- `CPU *rt_cur_cpu;`
- The opening of `coro_entry()`
- The scheduler sequence immediately before `mco_resume(cur->co)`

This confirms that the patch helper's expected insertion points match the pinned upstream source, with no ambiguous duplicate anchors. It is a source-level compatibility check only; it does not execute the helper against the user's local checkout and does not replace running `--check` there.

The upstream implementation also confirms the runtime creates one Minicoro coroutine per emulated DS thread, with `MAX_THREADS = 64` and an 8 MiB requested coroutine stack. Therefore, the earlier three-slot native-stack allocator experiment remains unsuitable as a complete solution and is not part of this probe revision.



### Patch-helper path correction (2026-12-13)

A static review caught a path bug in the first version of `tools/patch_vita_stack_query.py`: it derived the target checkout root from the helper's own location. Since this repository is a documentation/patch-helper repository and does not contain `runtime/thread.c`, that default would look for the runtime in the wrong directory.

Fixed in commit `6671faf45b3967715c2a49dd3e0e903286b2be28`:
- The helper now defaults to the current working directory as the Egg of Time checkout root.
- It accepts an explicit `--root /path/to/chrono-trigger-vita`.
- It exits with a clear error if `runtime/thread.c` is absent.
- The intended invocation from the local checkout root is unchanged:

```sh
python3 ../ct-vita/tools/patch_vita_stack_query.py --check
```

Only after this check succeeds should the user run the same command without `--check`. The previous helper revision should not be used. This path correction has been reviewed statically but not executed against the user's local filesystem.



### Local diff review: legacy probe helper mismatch (2026-12-13)

The user's local diff after running `python3 tools/patch_vita_stack_query.py` does **not** match the reviewed helper revision documented above. It shows duplicate Vita SDK includes, duplicate probe storage/helper definitions, a duplicate coroutine probe call, an older address-of-local marker instead of architectural ARM SP capture, a coroutine-entry log, and an unconditional report after every `mco_resume()`.

**Do not build this local diff.** The duplicate static definitions are expected to cause compilation errors, and the diagnostic does not match the intended one-shot probe.

A strict repair helper has been added as `tools/repair_legacy_vita_stack_probe.py` (commit `9d23d038782eb5f3bec47f792e09f355a31c0cbc`). It recognizes only the exact duplicated legacy layout observed in the user's diff and refuses unexpected layouts. It collapses duplicate includes and coroutine calls, replaces the duplicate helper blocks with one probe that reads ARM `sp` directly inside the probe function, removes the coroutine-entry logger, and gates reporting to one emission after a successful coroutine sample.

The helper supports `--check`; run that first from the Egg of Time checkout root. Only if it recognizes the exact legacy layout should it be run without `--check`. This is a source repair only; it has not been compiled or run on device. Existing `create` and `yield-error` diagnostics are retained.


### Third diagnostic run: stack query terminates on alternate SP (2026-12-13)

The repaired probe was compiled and run on the PS Vita. The log ends with:

```text
VITA_DIAG create slot=0 co=0x8e6dbb38 stack=0x8e6dc050 size=8388608
```

No `VITA_DIAG stack-probe` report was emitted, and no `yield-error` line was emitted. The new complete core dump reports:
- Stop reason: `STACK_OVERFLOW` (`0x10006`) on `arm9`.
- PC: `SceLibKernel@1+0x6304`, runtime address `0xe0009684`.
- LR: `SceLibKernel@1+0xa956`, runtime address `0xe000dcd7`.
- Captured SP: `0x8eedbf00`.
- The first coroutine allocation was `stack_base=0x8e6dc050`, `stack_size=0x800000`; its upper boundary is `0x8eedc050`.
- Thus the captured SP is exactly `0x150` (336 bytes) below the initial Minicoro stack top, consistent with execution in the coroutine's initial frame and nowhere near exhausting its 8 MiB allocation.
- The kernel-registered `arm9` stack in this dump is `[0x92801000, 0x92c01000)` (4 MiB); the captured SP is outside it, as expected after Minicoro's user-space context switch.

The absence of the deferred report means the coroutine-side probe did not complete and return to the native scheduler. The crash PC is inside SceLibKernel, while the probe performs `sceKernelGetThreadId()` followed by `sceKernelGetThreadStackFreeSize()`. This strongly localizes the failure to one of those kernel calls (or their immediate entry path) while the active SP is on the heap-backed Minicoro stack. It does **not yet identify which of the two calls** is responsible; the kernel address must be resolved against the dump's captured library/NID table.

This is the strongest evidence so far for a kernel interaction with the alternate SP, rather than ordinary exhaustion of either the 8 MiB Minicoro stack or the registered 4 MiB native stack. It is not proof that all syscalls fail on alternate stacks: an earlier build successfully emitted and flushed a coroutine-entry log. The result is specific to the current probe path and should be reconciled with that earlier observation.

Next discriminating step:
1. Resolve `0xe0009684` and `0xe000dcd7` through the new dump's library address lookup to identify the exact SceLibKernel export/import context.
2. If the address resolves to `sceKernelGetThreadStackFreeSize`, remove only that call from the coroutine-side sample while retaining the direct SP capture and thread-ID query; if it resolves to `sceKernelGetThreadId`, isolate the other call instead.
3. Keep the report deferred to the native stack. Do not change stack sizes or allocator strategy in this experiment.

New dump: `psp2core-1797191949-0x0001d13c19-eboot.bin.psp2dmp`. Matching runtime ELF: `eggoftime.elf` from the same build. The local dump/ELF binaries were not available to this documentation environment; facts above are transcribed from the user's complete parser output.


The suggested `psp2-core-parse libraries --address` lookup was attempted for both addresses and returned `No matching libraries or entries`. Therefore the current dump's library export/NID index does not identify these internal SceLibKernel PCs; do not infer either call from the offsets alone. The next test disables both kernel queries only while running on the Minicoro stack, while retaining the native-stack query and direct SP capture. If that run reaches the deferred report, re-enable exactly one coroutine-side query per build to distinguish `sceKernelGetThreadId` from `sceKernelGetThreadStackFreeSize`.


Fourth diagnostic run (2026-12-13): both kernel queries were disabled on the coroutine stack, while the native-stack sample remained. The result is effectively identical to the prior run: only the coroutine creation line appears; the coroutine completion flag/report is never reached; the producer again classifies a stack overflow at SceLibKernel@1+0x6304 with LR SceLibKernel@1+0xa956 and SP 0x8eedbf00. The Minicoro stack still begins at 0x8e6dc050 and ends at 0x8eedc050, so SP is 0x150 below its top. This rules out the two explicit probe queries as the cause (assuming this VPK was built from the shown patched source). It does not prove that the stack is exhausted: the captured SP is near the initial top, and the fault is classified by the producer. Next investigate the Minicoro ARM context handoff / first-entry trampoline and verify the actual built ELF contains the new isolation code. Do not increase stack size or redesign allocation yet.


### Static audit after ARM/Thumb and object-code inspection (2026-12-13)

The user inspected the actual Vita object build-vita/CMakeFiles/eggoftime.dir/runtime/thread.c.obj.

Confirmed:
- ELF attributes identify ARMv7-A, Thumb-2, VFPv3/NEON, and Tag_ABI_VFP_args: VFP registers (hard-float PCS).
- Effective target flags in flags.make are -O3 ... -O1; the later -O1 wins. No explicit -mfloat-abi override appears in the target flags; the VitaSDK default is hard-float.
- _mco_switch and _mco_wrap_main are ARM-state assembly. _mco_main and coro_entry are Thumb functions (their ELF symbol values have bit 0 set).
- The emitted switch saves/restores d8-d15, r4-r11, LR, and SP with offsets consistent with the hard-float _mco_ctxbuf layout.
- _mco_wrap_main moves r4 to r0, r5 to ip, r6 to lr, then uses bx ip; _mco_main is Thumb and its symbol value is odd. _mco_main calls the coroutine callback with blx, also correctly supporting Thumb interworking.
- Relocations for _mco_main, _mco_wrap_main, and coro_entry are consistent with their symbol states. No obvious ARM/Thumb pointer error or context-structure offset mismatch was found.
- The object contains the expected diagnostic symbols and _mco_switch/_mco_wrap_main.

This is a static consistency check, not proof that the linked runtime's initial context is correct. The user's find build-vita -type f -name '*.elf' returned no ELF files; the object file alone is not the final linked executable.

### Reframing the failure location: boot callback, not necessarily Minicoro entry (2026-12-13)

The current isolation run disables both explicit kernel-query calls in the coroutine probe, yet the same SceLibKernel PC/LR/SP failure occurs. The probe's coro_entry() executes before the call to boot_fn(&t->cpu), and its disassembly shows the probe stores followed by t->started = 1 before entering the boot callback.

Upstream runtime/boot.c shows the boot callback sequence:
1. Read the ARM9 header fields from the already-loaded ROM.
2. Reset achievements.
3. Copy the cartridge header and ARM9 image into emulated RAM.
4. Write emulated firmware settings and console MAC.
5. Reset hardware/video/widescreen/IPC/card/scheduler/CPU state.
6. Set the emulated ARM9 temporary stack.
7. Emit the first normal boot log with rt_log("boot: ARM9 ...").
8. Enter the recompiled ARM9 code.

Consequently, the repeated crash does not establish that the failure occurs inside _mco_switch, _mco_wrap_main, or even the first instructions of coro_entry. The current evidence is also compatible with a failure later in rt_boot, especially during a Vita file-I/O operation reached by the boot log, or while entering the recompiled ARM9 image. The earlier successful VITA_DIAG entry log proves at least one coroutine-side log write/flush completed in that older build, so a blanket rejection of all I/O from the alternate stack is not supported.

To distinguish these cases, tools/patch_vita_boot_stage_markers.py (commit fe7e7acfcb44ebaca9666d249d0b4e5187a1e18b) inserts a single exported volatile marker vita_boot_diag_stage into runtime/boot.c. Values 1-8 mark entry, achievement reset completion, firmware copy completion, settings/MAC completion, hardware reset completion, boot-log return, immediately before recompiled ARM9 entry, and unexpected return from that entry. It adds no logging, syscalls, stack changes, or scheduler changes.

The next device run should apply this helper only after --check passes, rebuild, and inspect the crash dump's captured value of vita_boot_diag_stage using the matching ELF. This will identify the last completed boot stage without adding calls on the alternate stack. Do not change Minicoro or stack allocation based on the current evidence.


### Fifth diagnostic run: boot-stage markers and captured coroutine object (2026-12-14)

The user applied `tools/patch_vita_boot_stage_markers.py` from the Egg of Time checkout after its `--check` reported all eight patch anchors exactly once. The helper inserted the eight markers into `runtime/boot.c`; it adds no logging, syscalls, stack changes, or scheduler changes. The user then rebuilt successfully with:

```sh
cmake --build build-vita -j$(nproc)
cp -v build-vita/eggoftime /mnt/c/Users/Mikel/Downloads/eggoftime.elf
```

The copied executable was confirmed to be a 32-bit ARM EABI5 statically linked ELF. The new global diagnostic variable `vita_boot_diag_stage` was found at ELF address `0x82c63a64`. However, reading four bytes at that address from the new dump failed because that address range is not included in the captured memory segments. The module mapping includes the address, but the dump does not capture that particular BSS/data range. Therefore **no boot-stage value has yet been recovered**; do not infer which boot stage was reached from the global's existence or address.

Latest runtime log:

```text
layout: top
rom: argv='(null)' data_dir='ux0:data/ct/' resolved='ux0:data/ct/ct.nds'
rom: argv='(null)' data_dir='ux0:data/ct/' resolved='ux0:data/ct/ct.nds'
rom: opened 'ux0:data/ct/ct.nds'; SDL_GetIOSize=134217728
rom: read complete: 134217728 bytes from 'ux0:data/ct/ct.nds'
gamepad: PSVita Controller (1 gamepads, 1 joysticks)
VITA_DIAG create slot=0 co=0x8e6dbb38 stack=0x8e6dc050 size=8388608
```

No `VITA_DIAG stack-probe` or `VITA_DIAG yield-error` line appeared. This confirms ROM loading and gamepad initialization again, followed by coroutine creation; it does not identify whether execution entered or completed `rt_boot()`.

New dump:
`psp2core-1797193507-0x000514377d-eboot.bin.psp2dmp`

Matching ELF:
`/mnt/c/Users/Mikel/Downloads/eggoftime.elf` (copied from the successful build above).

The dump reports:
- ARM9 thread UID: `0x400101dd`.
- PC: `SceLibKernel@1+0x6304`, runtime address `0xe0009684`.
- LR: `SceLibKernel@1+0xa956`, runtime address `0xe000dcd7`.
- SP: `0x8eedbf00`.
- Stop reason: `0x10006`, reported as `STACK_OVERFLOW`.
- Coroutine stack: `[0x8e6dc050, 0x8eedc050)`, 8 MiB.
- Captured SP is `0x150` (336 bytes) below the coroutine stack's initial upper boundary. This is consistent with a shallow initial coroutine frame, not exhaustion of the 8 MiB stack.
- Native registered ARM9 stack: `[0x92801000, 0x92c01000)`; captured SP is on the Minicoro alternate stack, outside the registered native stack.

The previous dump's STACK_INFO record for this thread showed peak native stack use 5,124 bytes and current use 0. That record also did not support ordinary exhaustion of the registered 4 MiB SDL stack. The kernel's precise reason for stop code `0x10006` remains unknown.

#### Newly recovered `mco_coro` structure

The user read 256 bytes from the coroutine object at `0x8e6dbb38` using `psp2-core-parse memory`. The read succeeded. The raw bytes begin:

```text
80bb6d8e02000000b598058100000000c0996d8e30058000000000005d97058150c06d8e0000800050bc6d8e...
```

The exact structure definition was fetched from upstream `power-pudu/egg-of-time/runtime/third_party/minicoro.h` at pinned revision `fa378d7`. On this 32-bit ARM target, the relevant offsets are:
- `context`: +0x00
- `state`: +0x04
- `func`: +0x08
- `prev_co`: +0x0c
- `user_data`: +0x10
- `coro_size`: +0x14
- `allocator_data`: +0x18
- `dealloc_cb`: +0x1c
- `stack_base`: +0x20
- `stack_size`: +0x24
- `storage`: +0x28

This confirms that `mco_coro->user_data` is the pointer `0x8e6d99c0`. It is the expected `RtThread *` because `thread_new()` sets `desc.user_data = t` before `mco_create()`. The `mco_coro` object itself is captured, and its user-data pointer has been identified, but **the pointed-to `RtThread` bytes have not yet been read**. Do not claim that its full structure is captured until that memory range is checked.

Next exact command for the user, from `~/vita-projects/chrono-trigger-vita/psp2_core_parse`:

```sh
./psp2-core-parse memory "/mnt/c/Users/Mikel/Downloads/psp2core-1797193507-0x000514377d-eboot.bin.psp2dmp" 0x8e6d99c0 256 --json
```

If that range is captured, use the local `runtime/thread.c` definition of `RtThread` to interpret it and identify the embedded `CPU` address. If it is not captured, retain the pointer discovery as a verified result and choose a different recoverable diagnostic location; do not write into arbitrary coroutine stack memory or alter Minicoro's structure without a reason.

#### Current boot-stage marker meanings

The inserted `volatile uint32_t vita_boot_diag_stage` values in `runtime/boot.c` are:
1. Entered `rt_boot()`.
2. `cheevos_reset()` completed.
3. Firmware header and ARM9 image copies completed.
4. Firmware settings and MAC writes completed.
5. Hardware/CPU reset sequence completed.
6. First boot `rt_log()` returned.
7. Immediately before calling recompiled `arm9_entry`.
8. `arm9_entry` returned unexpectedly.

The marker variable is currently not recoverable from this dump because its address is in an uncaptured memory range. The next step is to use the captured `RtThread`/coroutine object (if available) to place an equivalent diagnostic in a captured allocation, or otherwise select a dump-readable memory location. Do not change Minicoro context switching or stack allocation based only on the current evidence.

#### Important retained local changes

The local working tree includes earlier Vita ROM-loader changes in `runtime/boot.c` / related runtime code, including Vita path fallback and chunked 64 KiB reads with size/read diagnostics. These predate the boot-stage marker helper and must be preserved. The helper's marker changes were applied on top of them. The latest build succeeded; no new VPK install/run beyond the reported dump is established by this note.
