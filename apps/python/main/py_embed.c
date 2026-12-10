/*
 * PYTHON - what the embed port's embed_util.c did, the app's way:
 * starting and stopping the runtime, the garbage collector's scan of the
 * stack, and the jump nobody catches.
 *
 * The collector is why this file exists. It looks for live objects in the
 * worker's C stack, and on the S3 part of that stack is not in memory yet:
 * the Xtensa windowed ABI keeps the last few frames in the register file and
 * writes them out only when the windows overflow. setjmp() saves the current
 * window, not the ones before it. So before scanning, the collector calls
 * itself a few levels deep, enough to rotate all 64 registers through and
 * force every caller's window onto the stack (MicroPython's ESP32 port does
 * the same in its gccollect.c). Without it, an object referenced only from a
 * register of a caller is freed under it.
 */
#include "py/compile.h"
#include "py/gc.h"
#include "py/runtime.h"
#include "py/stackctrl.h"
#include "shared/runtime/gchelper.h"

#include "aos_hal.h"

void py_embed_init(void *heap, size_t heap_size, void *stack_top)
{
    mp_stack_set_top(stack_top);
    gc_init(heap, (uint8_t *)heap + heap_size);
    mp_init();
}

void py_embed_deinit(void)
{
    mp_deinit();
}

#if defined(__XTENSA__)
/* 64 address registers, windows of 4: eight nested calls of call8 frames
 * take every one of them around */
#define SPILL_LEVELS 8

static void __attribute__((noinline)) collect_deep(int level)
{
    if (level < SPILL_LEVELS) {
        collect_deep(level + 1);
    } else {
        gc_helper_collect_regs_and_stack();
    }
    /* not a tail call: -Os would turn the recursion into a loop, and a
     * loop rotates no windows */
    __asm__ volatile("" ::: "memory");
}
#endif

void gc_collect(void)
{
    gc_collect_start();
    #if defined(__XTENSA__)
    collect_deep(0);
    #else
    gc_helper_collect_regs_and_stack();
    #endif
    gc_collect_end();
}

/* An exception raised outside every handler: py_rt.c wraps all it runs, so
 * this is a bug. The worker cannot return from here; it waits to be
 * stopped, and the watch carries on. */
void nlr_jump_fail(void *val)
{
    (void)val;
    aos_hal_log("python", "an exception escaped every handler");
    for (;;) {
        aos_hal_worker_sleep(1000);
    }
}
