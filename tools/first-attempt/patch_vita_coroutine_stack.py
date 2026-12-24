#!/usr/bin/env python3
"""Experimental Vita fix: place Minicoro stacks inside the registered SDL/Vita thread stack."""
from pathlib import Path
import argparse

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--check", action="store_true", help="validate all patch anchors without writing files")
args = parser.parse_args()

ROOT = Path(__file__).resolve().parents[1]
thread_path = ROOT / "runtime/thread.c"
main_path = ROOT / "runtime/main.c"
thread = thread_path.read_text()
main = main_path.read_text()

def replace_once(source, old, new, label):
    count = source.count(old)
    if count == 0:
        if new in source:
            print(f"already applied: {label}")
            return source
        raise SystemExit(f"Cannot safely patch: anchor not found ({label})")
    if count != 1:
        raise SystemExit(f"Cannot safely patch: anchor occurs {count} times ({label})")
    print(f"patched: {label}")
    return source.replace(old, new, 1)

thread = replace_once(
    thread,
    "#include <stdlib.h>\n",
    "#include <stdlib.h>\n#ifdef __vita__\n#include <stdint.h>\n#include <psp2/kernel/threadmgr.h>\n#endif\n",
    "Vita thread-manager includes",
)

thread = replace_once(
    thread,
    "typedef struct RtThread {\n    mco_coro *co;\n",
    "typedef struct RtThread {\n    mco_coro *co;\n    int slot; /* Stable coroutine-stack slot within the native Vita thread stack. */\n",
    "coroutine slot field",
)

allocator = r'''
#ifdef __vita__
/* Vita's kernel tracks the native thread stack. Minicoro normally switches SP to a
 * heap allocation, which may be rejected by Vita when entering syscalls. Reserve
 * the lower part of the native arm9 stack for coroutine blocks and keep the upper
 * part for rt_threads_run()/mco_resume()'s dispatcher stack. */
#define VITA_CORO_STACK_SLOTS 3
#define VITA_HOST_STACK_RESERVE (4u << 20)
#define VITA_STACK_ALIGN 4096u
static uintptr_t vita_stack_low, vita_stack_high;
static size_t vita_coro_stride;
static int vita_stack_ready;

static void *vita_coro_alloc(size_t size, void *userdata) {
    RtThread *t = userdata;
    if (!vita_stack_ready) {
        SceKernelThreadInfo info;
        memset(&info, 0, sizeof info);
        info.size = sizeof info;
        int rc = sceKernelGetThreadInfo(sceKernelGetThreadId(), &info);
        volatile unsigned char native_probe;
        uintptr_t sp = (uintptr_t)&native_probe;
        uintptr_t p = (uintptr_t)info.stack;
        size_t n = info.stackSize > 0 ? (size_t)info.stackSize : 0;
        if (rc < 0 || !n) {
            rt_log("VITA_DIAG native stack query failed rc=%d stack=%p size=%d", rc, info.stack, info.stackSize);
            return NULL;
        }
        if (sp >= p && sp - p < n) {
            vita_stack_low = p;
            vita_stack_high = p + n;
        } else if (sp < p && p - sp <= n) {
            vita_stack_low = p - n;
            vita_stack_high = p;
        } else {
            rt_log("VITA_DIAG native SP %p is outside reported stack=%p size=%u", (void *)sp, info.stack, (unsigned)n);
            return NULL;
        }
        vita_stack_low = (vita_stack_low + VITA_STACK_ALIGN - 1) & ~(uintptr_t)(VITA_STACK_ALIGN - 1);
        if (vita_stack_low >= vita_stack_high) {
            rt_log("VITA_DIAG invalid native stack range [%p,%p)", (void *)vita_stack_low, (void *)vita_stack_high);
            return NULL;
        }
        vita_stack_ready = 1;
        rt_log("VITA_DIAG native stack id=%d range=[%p,%p) size=%u probe=%p",
               sceKernelGetThreadId(), (void *)vita_stack_low, (void *)vita_stack_high,
               (unsigned)n, (void *)sp);
    }

    if (t->slot < 0 || t->slot >= VITA_CORO_STACK_SLOTS) {
        rt_log("VITA_DIAG coroutine stack pool exhausted slot=%d", t->slot);
        return NULL;
    }
    size_t stride = (size + VITA_STACK_ALIGN - 1) & ~(size_t)(VITA_STACK_ALIGN - 1);
    if (!vita_coro_stride) vita_coro_stride = stride;
    if (stride > vita_coro_stride) return NULL;
    uintptr_t base = vita_stack_low + (uintptr_t)t->slot * vita_coro_stride;
    uintptr_t limit = base + size;
    if (limit < base || limit > vita_stack_high || vita_stack_high - limit < VITA_HOST_STACK_RESERVE) {
        rt_log("VITA_DIAG coroutine slot=%d does not fit native stack (need=%u)", t->slot, (unsigned)size);
        return NULL;
    }
    return (void *)base;
}

static void vita_coro_free(void *ptr, size_t size, void *userdata) {
    /* The stack blocks belong to the native Vita thread and are reused by slot. */
    (void)ptr;
    (void)size;
    (void)userdata;
}
#endif

'''
thread = replace_once(
    thread,
    "} RtThread;\n\nCPU *rt_cur_cpu;",
    "} RtThread;\n\n" + allocator + "\nCPU *rt_cur_cpu;",
    "native Vita stack-backed Minicoro allocator",
)

thread = replace_once(
    thread,
    '''    RtThread *t = calloc(1, sizeof *t);
    mco_desc desc = mco_desc_init(coro_entry, THREAD_STACK_SIZE);
    desc.user_data = t;
    if (!t || mco_create(&t->co, &desc) != MCO_SUCCESS) rt_fatal(rt_cur_cpu, "cannot create coroutine");''',
    '''    RtThread *t = calloc(1, sizeof *t);
    if (!t) rt_fatal(rt_cur_cpu, "cannot allocate game thread");
    t->slot = slot;
    mco_desc desc = mco_desc_init(coro_entry, THREAD_STACK_SIZE);
#ifdef __vita__
    desc.alloc_cb = vita_coro_alloc;
    desc.dealloc_cb = vita_coro_free;
    desc.allocator_data = t;
#endif
    desc.user_data = t;
    if (mco_create(&t->co, &desc) != MCO_SUCCESS) rt_fatal(rt_cur_cpu, "cannot create coroutine");''',
    "use native-stack-backed Minicoro allocation",
)

main = replace_once(
    main,
    "/* 64 MiB cannot fit in Vita user memory; 4 MiB is an initial measured-test value. */\n    SDL_SetNumberProperty(props, SDL_PROP_THREAD_CREATE_STACKSIZE_NUMBER, 4 << 20);",
    "/* SDL's Vita backend permits up to 32 MiB; reserve space for coroutine stacks plus dispatcher. */\n    SDL_SetNumberProperty(props, SDL_PROP_THREAD_CREATE_STACKSIZE_NUMBER, 32 << 20);",
    "increase native arm9 thread stack to 32 MiB",
)

if args.check:
    print("All patch anchors matched. No files were modified.")
    raise SystemExit(0)

thread_path.write_text(thread)
main_path.write_text(main)
print("Vita coroutine stack experiment applied. Review diff before building.")
