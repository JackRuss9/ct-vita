#!/usr/bin/env python3
"""Add volatile boot-stage markers to locate the first failing part of rt_boot()."""
from pathlib import Path
import argparse
import sys

p = argparse.ArgumentParser(description=__doc__)
p.add_argument("--root", type=Path, default=Path.cwd(), help="Egg of Time checkout (default: current directory)")
p.add_argument("--check", action="store_true", help="Validate all anchors without changing files")
a = p.parse_args()
f = a.root.resolve() / "runtime/boot.c"
if not f.is_file():
    sys.exit(f"Runtime source not found: {f}")
s = f.read_text()

replacements = [
    ("RtRom rt_rom;\n",
     "RtRom rt_rom;\n\n/* Vita crash localization: last completed rt_boot() stage. */\nvolatile uint32_t vita_boot_diag_stage;\n"),
    ("void rt_boot(CPU *cpu) {\n",
     "void rt_boot(CPU *cpu) {\n    vita_boot_diag_stage = 1; /* entered rt_boot */\n"),
    ("    cheevos_reset(); /* powered on again: achievements watch the new run */\n",
     "    cheevos_reset(); /* powered on again: achievements watch the new run */\n    vita_boot_diag_stage = 2;\n"),
    ("    for (uint32_t i = 0; i < arm9_size; i++) rt_w8(arm9_addr + i, rt_rom.data[arm9_off + i]);\n",
     "    for (uint32_t i = 0; i < arm9_size; i++) rt_w8(arm9_addr + i, rt_rom.data[arm9_off + i]);\n    vita_boot_diag_stage = 3; /* firmware copies complete */\n"),
    ("    rt_write_console_mac();\n",
     "    rt_write_console_mac();\n    vita_boot_diag_stage = 4; /* firmware settings and MAC complete */\n"),
    ("    R[13] = 0x02FFFC80u; /* temporary stack; crt0 sets its own */\n",
     "    R[13] = 0x02FFFC80u; /* temporary stack; crt0 sets its own */\n    vita_boot_diag_stage = 5; /* hardware and CPU reset complete */\n"),
    ("    rt_log(\"boot: ARM9 0x%x bytes at 0x%08x, entry 0x%08x\", arm9_size, arm9_addr, arm9_entry);\n",
     "    rt_log(\"boot: ARM9 0x%x bytes at 0x%08x, entry 0x%08x\", arm9_size, arm9_addr, arm9_entry);\n    vita_boot_diag_stage = 6; /* boot log returned */\n"),
    ("    RT_CALL_ADDR(arm9_entry, 0);\n",
     "    vita_boot_diag_stage = 7; /* immediately before recompiled ARM9 entry */\n    RT_CALL_ADDR(arm9_entry, 0);\n    vita_boot_diag_stage = 8; /* ARM9 entry unexpectedly returned */\n"),
]
for old, new in replacements:
    n = s.count(old)
    if n != 1:
        sys.exit(f"Expected exactly one patch anchor, found {n}: {old[:100]!r}. No changes made.")

if "vita_boot_diag_stage" in s:
    sys.exit("Boot-stage diagnostics already present; refusing to duplicate them.")

if a.check:
    print("All 8 boot-stage patch anchors found exactly once. No files modified.")
else:
    for old, new in replacements:
        s = s.replace(old, new, 1)
    f.write_text(s)
    print("Inserted Vita boot-stage markers 1-8 in runtime/boot.c.")
    print("No logging, syscalls, stack changes, or scheduler changes were added.")
