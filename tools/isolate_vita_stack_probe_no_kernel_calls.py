#!/usr/bin/env python3
"""Disable kernel stack-query APIs only on the Minicoro SP for one isolation run."""
from pathlib import Path
import argparse
import sys

p = argparse.ArgumentParser(description=__doc__)
p.add_argument("--root", type=Path, default=Path.cwd())
p.add_argument("--check", action="store_true")
a = p.parse_args()
f = a.root.resolve() / "runtime/thread.c"
if not f.is_file():
    sys.exit(f"Runtime source not found: {f}")
s = f.read_text()
old = """    SceUID id = sceKernelGetThreadId();
    int free_size = sceKernelGetThreadStackFreeSize(id);
"""
new = """    SceUID id = -1;
    int free_size = -1;
    /* Isolation run: kernel queries are intentionally native-stack-only. */
    if (index == 0) {
        id = sceKernelGetThreadId();
        free_size = sceKernelGetThreadStackFreeSize(id);
    }
"""
if s.count(old) != 1:
    sys.exit(f"Expected one exact kernel-query pair; found {s.count(old)}. No changes made.")
if a.check:
    print("Exact probe found; safe to disable coroutine-side kernel queries. No files modified.")
else:
    f.write_text(s.replace(old, new, 1))
    print("Disabled both kernel queries on the Minicoro stack; native-stack sample retained.")
