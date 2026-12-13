#!/usr/bin/env python3
"""Repair the legacy duplicated Vita stack probe in Egg of Time runtime/thread.c.

This is deliberately strict: it only repairs the exact legacy layout identified
in the 2026-12-13 review. It does not alter Minicoro stack sizing or allocation.
"""
from pathlib import Path
import argparse
import re
import sys

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--root", type=Path, default=Path.cwd(),
                    help="Egg of Time checkout root (default: current directory)")
parser.add_argument("--check", action="store_true",
                    help="validate the legacy layout without writing")
args = parser.parse_args()

path = args.root.resolve() / "runtime/thread.c"
if not path.is_file():
    sys.exit(f"Runtime source not found: {path}")

src = path.read_text()

# The inspected legacy patch inserted this include group twice.
include = ("#ifdef __vita__\n#include <stdint.h>\n"
           "#include <psp2/kernel/threadmgr.h>\n#endif\n")
if src.count(include) == 2:
    src = src.replace(include + include, include, 1)
elif src.count(include) != 1:
    sys.exit(f"Unexpected Vita include count: {src.count(include)}")

# Replace the entire old probe helper region, which was duplicated verbatim.
marker = "#ifdef __vita__\n/* Query both execution stacks"
start = src.find(marker)
if start < 0:
    sys.exit("Legacy stack probe helper block not found")
cpu_marker = "CPU *rt_cur_cpu;"
end = src.find(cpu_marker, start)
if end < 0:
    sys.exit("CPU *rt_cur_cpu anchor not found after legacy probe")
old_region = src[start:end]
if old_region.count("static volatile int vita_stack_probe_id[2];") != 2:
    sys.exit("Expected exactly two legacy helper copies; refusing to guess")

probe = r'''#ifdef __vita__
/* Capture the native and Minicoro SPs, but log only after returning to native SP. */
static volatile int vita_stack_probe_id[2];
static volatile int vita_stack_probe_free[2];
static volatile int vita_stack_probe_rc[2];
static volatile uintptr_t vita_stack_probe_sp[2];
static int vita_stack_probe_native_done;
static int vita_stack_probe_coroutine_done;
static int vita_stack_probe_reported;

/* Read the architectural ARM stack pointer at the call site. */
static inline uintptr_t vita_read_sp(void) {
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
src = src[:start] + probe + src[end:]

# Collapse the duplicated coroutine probe call.
call = ("#ifdef __vita__\n"
        "    vita_stack_probe(1); /* heap-backed Minicoro stack; no logging/syscall output here */\n"
        "#endif\n")
if src.count(call) == 2:
    src = src.replace(call + call, call, 1)
elif src.count(call) != 1:
    sys.exit(f"Unexpected coroutine probe call count: {src.count(call)}")

# Remove the older entry logger: it logs from the coroutine stack and duplicates
# information now captured by the SP probe.
entry_log = ("#ifdef __vita__\n"
             "    volatile unsigned char stack_probe;\n"
             "    rt_log(\"VITA_DIAG entry co=%p sp=%p stack=%p size=%u\", (void *)co, (void *)&stack_probe, (void *)co->stack_base, (unsigned)co->stack_size);\n"
             "#endif\n")
if entry_log in src:
    src = src.replace(entry_log, "", 1)

old_report = ("#ifdef __vita__\n"
              "        vita_stack_probe_report(); /* back on the registered native stack */\n"
              "#endif\n")
new_report = ("#ifdef __vita__\n"
              "        if (vita_stack_probe_coroutine_done && !vita_stack_probe_reported) {\n"
              "            vita_stack_probe_report(); /* back on the registered native stack */\n"
              "            vita_stack_probe_reported = 1;\n"
              "        }\n"
              "#endif\n")
if src.count(old_report) == 1:
    src = src.replace(old_report, new_report, 1)
elif new_report not in src:
    sys.exit("Expected unconditional report call not found")

if args.check:
    print("Legacy duplicated probe layout recognized; repair is safe. No files modified.")
else:
    path.write_text(src)
    print("Repaired duplicate Vita probe blocks; switched to architectural ARM SP; report is one-shot.")
