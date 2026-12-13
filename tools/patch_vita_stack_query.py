#!/usr/bin/env python3
"""Add non-logging Vita native-vs-Minicoro stack accounting probes to runtime/thread.c."""
from pathlib import Path
import argparse

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--check", action="store_true", help="validate patch anchors without writing")
parser.add_argument(
    "--root",
    type=Path,
    default=Path.cwd(),
    help="Egg of Time checkout root (default: current working directory)",
)
args = parser.parse_args()

ROOT = args.root.resolve()
path = ROOT / "runtime/thread.c"
if not path.is_file():
    raise SystemExit(
        f"Runtime source not found: {path}\n"
        "Run this helper from the Egg of Time checkout root or pass --root."
    )
src = path.read_text()

def replace_once(old, new, label):
    global src
    count = src.count(old)
    if count == 0:
        if new in src:
            print(f"already applied: {label}")
            return
        raise SystemExit(f"Cannot safely patch: anchor not found ({label})")
    if count != 1:
        raise SystemExit(f"Cannot safely patch: anchor occurs {count} times ({label})")
    src = src.replace(old, new, 1)
    print(f"patched: {label}")

replace_once(
    "#include <stdlib.h>\n",
    "#include <stdlib.h>\n#ifdef __vita__\n#include <stdint.h>\n#include <psp2/kernel/threadmgr.h>\n#endif\n",
    "Vita thread-manager include",
)

probe = r'''
#ifdef __vita__
/* Query both execution stacks without logging from the coroutine stack. Results
 * are emitted only after mco_resume() has returned to the native SDL stack. */
static volatile int vita_stack_probe_id[2];
static volatile int vita_stack_probe_free[2];
static volatile int vita_stack_probe_rc[2];
static volatile uintptr_t vita_stack_probe_sp[2];
static int vita_stack_probe_native_done;
static int vita_stack_probe_coroutine_done;
static int vita_stack_probe_reported;

/* Read the architectural ARM stack pointer at this exact point. */
static uintptr_t vita_read_sp(void) {
    uintptr_t sp;
    __asm__ volatile("mov %0, sp" : "=r"(sp));
    return sp;
}

static void vita_stack_probe(int index) {
    uintptr_t sp = vita_read_sp();
    SceUID id = sceKernelGetThreadId();
    int free_size = sceKernelGetThreadStackFreeSize(id);
    vita_stack_probe_id[index] = id;
    vita_stack_probe_free[index] = free_size;
    vita_stack_probe_rc[index] = free_size < 0 ? free_size : 0;
    vita_stack_probe_sp[index] = sp;
    if (index == 1) vita_stack_probe_coroutine_done = 1;
}

static void vita_stack_probe_report(void) {
    rt_log("VITA_DIAG stack-probe native id=%08x free=%d rc=%d sp=%08x; coroutine id=%08x free=%d rc=%d sp=%08x",
           (unsigned)vita_stack_probe_id[0], (int)vita_stack_probe_free[0], (int)vita_stack_probe_rc[0],
           (unsigned)vita_stack_probe_sp[0], (unsigned)vita_stack_probe_id[1],
           (int)vita_stack_probe_free[1], (int)vita_stack_probe_rc[1],
           (unsigned)vita_stack_probe_sp[1]);
}
#endif

'''
replace_once(
    "CPU *rt_cur_cpu;\n",
    probe + "CPU *rt_cur_cpu;\n",
    "stack probe storage and helpers",
)
replace_once(
    "static void coro_entry(mco_coro *co) {\n    RtThread *t = mco_get_user_data(co);\n",
    "static void coro_entry(mco_coro *co) {\n    RtThread *t = mco_get_user_data(co);\n#ifdef __vita__\n    vita_stack_probe(1); /* heap-backed Minicoro stack; no logging/syscall output here */\n#endif\n",
    "probe from inside the coroutine",
)
replace_once(
    "        rt_cur_cpu = &cur->cpu;\n        if (prev && prev->dead) thread_free(prev);\n        mco_resume(cur->co);\n",
    "        rt_cur_cpu = &cur->cpu;\n        if (prev && prev->dead) thread_free(prev);\n#ifdef __vita__\n        if (!vita_stack_probe_native_done) {\n            vita_stack_probe(0); /* registered SDL thread stack, before switching SP */\n            vita_stack_probe_native_done = 1;\n        }\n#endif\n        mco_resume(cur->co);\n#ifdef __vita__\n        if (vita_stack_probe_coroutine_done && !vita_stack_probe_reported) {\n            vita_stack_probe_report(); /* report once, after returning to native SP */\n            vita_stack_probe_reported = 1;\n        }\n#endif\n",
    "probe native stack and report after coroutine yields",
)

if args.check:
    print("All patch anchors matched. No files were modified.")
else:
    path.write_text(src)
    print("Stack accounting probes applied. Review diff before building.")
