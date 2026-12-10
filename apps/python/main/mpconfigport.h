/*
 * PYTHON - MicroPython's configuration for the app.
 *
 * Read twice: by tools/gen_upy.sh, when MicroPython's embed port turns its
 * sources into main/upy/ (the qstrs and the module list come out of it),
 * and by the build of python.so. A change here that adds or removes a
 * module or a feature needs gen_upy.sh again.
 *
 * P4OS's configuration (apps/python there) with what the ESP32-S3 changes:
 *
 *   - Floats are single precision. The S3's FPU has no doubles: every
 *     double operation is a call into libgcc that the firmware does not
 *     lend (docs/APP-GUIDE.md), and slow besides. MicroPython's own ESP32
 *     port does the same. The maths is MicroPython's float libm, inside the
 *     .so (lib/libm), so the module asks the firmware for no maths at all.
 *   - Files are FILE*, not descriptors: the firmware lends fopen() and its
 *     family, not open()/read(). mod_card.c has a file type of its own.
 *   - No network, no frozen modules (P4OS carries requests and mip): the
 *     watch's TCP is for workers and has no TLS, and that is a branch of
 *     its own.
 *
 * The level is "extra features": long integers of any size, complex
 * numbers, f-strings, sets, slices with steps, the usual builtins. The code
 * runs from PSRAM through the MMU, so size is not what decides.
 */
#pragma once

#include <port/mpconfigport_common.h>

/* the HAL is the app's: the embed port's has no interrupt character */
#undef MICROPY_MPHALPORT_H
#define MICROPY_MPHALPORT_H                 "py_hal.h"

#define MICROPY_CONFIG_ROM_LEVEL            (MICROPY_CONFIG_ROM_LEVEL_EXTRA_FEATURES)

#define MICROPY_ENABLE_COMPILER             (1)
#define MICROPY_ENABLE_GC                   (1)
/* the heap grows in areas, in PSRAM, as a program needs them, and gives
 * back the ones that empty (py_rt.c says how far) */
#define MICROPY_GC_SPLIT_HEAP               (1)
#define MICROPY_GC_SPLIT_HEAP_AUTO          (1)
#define MP_PLAT_ALLOC_HEAP(size)            py_heap_alloc(size)
#define MP_PLAT_FREE_HEAP(ptr)              py_heap_free(ptr)
#ifndef __ASSEMBLER__
#include <stddef.h>
void *py_heap_alloc(size_t n);
void py_heap_free(void *p);
#endif
#define MICROPY_PY_GC                       (1)
/* the C stack is checked against a limit the app sets: the worker's stack
 * is internal RAM and small (py_rt.c), and a deep expression is a
 * RuntimeError, never an overflow */
#define MICROPY_STACK_CHECK                 (1)
/* registers for the GC by setjmp; on the watch py_embed.c also spills the
 * Xtensa register windows before it scans */
#define MICROPY_GCREGS_SETJMP               (1)
/* exceptions by setjmp/longjmp, which the firmware lends (Lua uses them):
 * MicroPython's Xtensa assembly is for the call0 ABI, not the S3's
 * windowed one. MicroPython's ESP32 port does the same. */
#define MICROPY_NLR_SETJMP                  (1)

/* speed: the bytecode loop dispatches by computed goto, and attribute
 * lookups are cached */
#define MICROPY_OPT_COMPUTED_GOTO           (1)
#define MICROPY_OPT_MAP_LOOKUP_CACHE_SIZE   (256)

/* a long program hands the core back now and then (py_vm_hook(), py_rt.c):
 * the worker runs on core 0 at priority 3, above app_main, which holds the
 * LVGL lock while it ticks (docs/APP-GUIDE.md: the Cameras app froze the UI
 * that way). As MicroPython's ESP32 port hooks its own. */
#define MICROPY_VM_HOOK_COUNT               (64)
#define MICROPY_VM_HOOK_INIT                static unsigned int vm_hook_divisor = MICROPY_VM_HOOK_COUNT;
#define MICROPY_VM_HOOK_POLL                if (--vm_hook_divisor == 0) { \
        vm_hook_divisor = MICROPY_VM_HOOK_COUNT; \
        py_vm_hook(); \
}
#define MICROPY_VM_HOOK_LOOP                MICROPY_VM_HOOK_POLL
#define MICROPY_VM_HOOK_RETURN              MICROPY_VM_HOOK_POLL
#ifndef __ASSEMBLER__
void py_vm_hook(void);
#endif

/* numbers */
#define MICROPY_LONGINT_IMPL                (MICROPY_LONGINT_IMPL_MPZ)
#define MICROPY_FLOAT_IMPL                  (MICROPY_FLOAT_IMPL_FLOAT)
#define MICROPY_PY_BUILTINS_COMPLEX         (1)
#define MICROPY_PY_CMATH                    (1)
#define MICROPY_PY_MATH_SPECIAL_FUNCTIONS   (1)
#define MICROPY_PY_MATH_FACTORIAL           (1)
#define MICROPY_PY_MATH_ISCLOSE             (1)
/* "approx" formatting: "exact" needs a wider float than the one in use */
#define MICROPY_FLOAT_FORMAT_IMPL           (MICROPY_FLOAT_FORMAT_IMPL_APPROX)
/* struct's 'e' (half float) by MicroPython's own code, not _Float16 */
#define MICROPY_FLOAT_USE_NATIVE_FLT16      (0)

/* errors that say where: file, line, and the source line */
#define MICROPY_ENABLE_SOURCE_LINE          (1)
#define MICROPY_ERROR_REPORTING             (MICROPY_ERROR_REPORTING_DETAILED)
#define MICROPY_CPYTHON_COMPAT              (1)
#define MICROPY_KBD_EXCEPTION               (1)     /* the console's Stop */
#define MICROPY_ENABLE_SCHEDULER            (1)
/* objects can have a __del__: a file left open closes when collected */
#define MICROPY_ENABLE_FINALISER            (1)

/* the REPL's help: what "1 +" needs to continue on the next line */
#define MICROPY_REPL_EVENT_DRIVEN           (0)
#define MICROPY_HELPER_REPL                 (1)
#define MICROPY_REPL_AUTO_INDENT            (1)

/* input(): MicroPython's own reads a serial port; the app's asks the
 * console (mod_sys.c) */
#define MICROPY_PY_BUILTINS_INPUT           (0)

/* modules (extmod's are copied by gen_upy.sh) */
#define MICROPY_PY_SYS                      (1)
#define MICROPY_PY_SYS_PLATFORM             "amoledos"
/* sys.stdin/stdout/stderr are the console's (mod_sys.c) */
#define MICROPY_PY_SYS_STDFILES             (1)
#define MICROPY_PY_SYS_STDIO_BUFFER         (0)
#define MICROPY_PY_IO                       (1)
#define MICROPY_PY_RANDOM                   (1)
#define MICROPY_PY_RANDOM_EXTRA_FUNCS       (1)
#define MICROPY_PY_RANDOM_SEED_INIT_FUNC    (py_random_seed())
#define MICROPY_PY_JSON                     (1)
#define MICROPY_PY_RE                       (1)
#define MICROPY_PY_HEAPQ                    (1)
#define MICROPY_PY_TIME                     (1)
/* the clock is the system's, set by the network (py_time.h) */
#define MICROPY_PY_TIME_GMTIME_LOCALTIME_MKTIME (1)
#define MICROPY_PY_TIME_TIME_TIME_NS        (1)
#define MICROPY_PY_TIME_INCLUDEFILE         "py_time.h"
#define MICROPY_EPOCH_IS_1970               (1)
#define MICROPY_PY_BINASCII                 (1)
#define MICROPY_PY_HASHLIB                  (0)
#define MICROPY_PY_DEFLATE                  (0)
#define MICROPY_PY_SELECT                   (0)
#define MICROPY_PY_PLATFORM                 (0)
#define MICROPY_PY_MACHINE                  (0)
#define MICROPY_PY_THREAD                   (0)
#define MICROPY_PY_ASYNCIO                  (0)
#define MICROPY_PY_UCTYPES                  (0)
#define MICROPY_PY_FRAMEBUF                 (1)     /* aos.fb, and for anyone */
#define MICROPY_PY_BTREE                    (0)
#define MICROPY_PY_ONEWIRE                  (0)
#define MICROPY_PY_WEBSOCKET                (0)
#define MICROPY_PY_WEBREPL                  (0)
#define MICROPY_PY_SOCKET                   (0)
#define MICROPY_PY_SSL                      (0)
#define MICROPY_PY_NETWORK                  (0)
#define MICROPY_PY_BLUETOOTH                (0)
#define MICROPY_PY_LWIP                     (0)
#define MICROPY_PY_CRYPTOLIB                (0)
#define MICROPY_PY_OPENAMP                  (0)

/* files: the card is mounted at "/" (mod_card.c, a filesystem of the
 * app's own over the firmware's stdio, with a current directory that starts
 * at /python); open(), os and import go through it as on any MicroPython
 * board */
#define MICROPY_VFS                         (1)
#define MICROPY_VFS_POSIX                   (0)
#define MICROPY_PY_VFS                      (0)     /* its module includes FatFs headers */
#define MICROPY_READER_VFS                  (1)
#define MICROPY_PY_OS                       (1)
#define MICROPY_PY_OS_STATVFS               (0)
#define MICROPY_PY_OS_UNAME                 (1)
#define MICROPY_PY_OS_URANDOM               (1)
#define MICROPY_PY_OS_SEP                   (1)
/* precompiled modules (.mpy, from mpy-cross): bytecode only, native code
 * needs memory the firmware can execute from */
#define MICROPY_PERSISTENT_CODE_LOAD        (1)

/* the port's builtins (mod_sys.c): input() asks the app's console, and
 * help() speaks the interface's language (MicroPython's own help text is a
 * fixed array, so its help is off and the port's takes the name) */
#define MICROPY_PY_BUILTINS_HELP            (0)
#define MICROPY_PORT_BUILTINS \
    { MP_ROM_QSTR(MP_QSTR_input), MP_ROM_PTR(&py_input_obj) }, \
    { MP_ROM_QSTR(MP_QSTR_help), MP_ROM_PTR(&py_help_obj) },
#ifndef __ASSEMBLER__
extern const struct _mp_obj_fun_builtin_var_t py_input_obj;
extern const struct _mp_obj_fun_builtin_var_t py_help_obj;
#endif

/* the random seed (py_rt.c) */
#ifndef __ASSEMBLER__
unsigned int py_random_seed(void);
#endif

/* what MicroPython's core asks of a port */
#define MICROPY_ALLOC_PATH_MAX              (256)
#define MP_SSIZE_MAX                        (0x7fffffff)
#define MICROPY_HW_BOARD_NAME               "AmoledOS"
#define MICROPY_HW_MCU_NAME                 "ESP32-S3"
