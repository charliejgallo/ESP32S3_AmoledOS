/*
 * PYTHON - MicroPython on the app's worker.
 *
 * From P4OS's p4py_rt.c, onto what the watch's HAL gives an app: one worker
 * task (aos_hal_worker_start_on) and no mutex. The worker boots the
 * interpreter and waits for work, one job at a time: the source, its name
 * (for the tracebacks) and the mode. What it prints goes into a ring the
 * interface empties every frame. The interpreter's state lives only on the
 * worker: nothing else touches the heap or the objects.
 *
 * Where it runs, and why:
 *   - Core 0 at priority 3 (docs/APP-GUIDE.md, the Cameras app): below
 *     LVGL's 4, so the LVGL lock's holder is lifted above it, and every
 *     50 ms a millisecond off the core (py_vm_hook) so app_main and the
 *     idle task get theirs. A `while True: pass` costs 2 % of its speed and
 *     the watch keeps answering.
 *   - The stack is the worker's, in internal RAM (the HAL decides), so it
 *     is small: 20 KB, with MicroPython's own check 4 KB before the end. A
 *     deep expression is a RuntimeError, never an overflow.
 *   - The heap is PSRAM (heap_caps_malloc), starts at what py_start() is
 *     given and grows in areas up to HEAP_MAX while PSRAM_KEEP stays free.
 *
 * The two sides share words written by one side only, with acquire and
 * release; the output is a ring with one writer (the worker) and one reader
 * (the LVGL task).
 *
 * What MicroPython's embed port asks of the program is here too: the
 * console (mp_hal_stdout_*), the clock (time's ticks_ms...), the random
 * numbers, and where import looks: the card, mounted at "/" when the
 * interpreter starts (mod_card.c).
 */
#include "py_rt.h"

#include "py/builtin.h"
#include "py/compile.h"
#include "py/gc.h"
#include "py/lexer.h"
#include "py/mperrno.h"
#include "py/mphal.h"
#include "py/repl.h"
#include "py/runtime.h"
#include "py/stackctrl.h"

#include "aos_hal.h"
#include "py_mem.h"

#ifdef AOS_SIM
#include <stdlib.h>
#define big_alloc(n)    malloc(n)
#define big_free(p)     free(p)
#else
#include "esp_heap_caps.h"
#define big_alloc(n)    heap_caps_malloc((n), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define big_free(p)     heap_caps_free(p)
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define STACK_BYTES   (20u * 1024)
#define STACK_SPARE   (4u * 1024)           /* below the check: what runs after it */
#define OUT_BYTES     (32u * 1024)          /* printed and not yet shown (a power of two) */
#define WORKER_CORE   0
#define WORKER_PRIO   3
#define YIELD_EVERY_MS 50

void py_embed_init(void *heap, size_t heap_size, void *stack_top);    /* py_embed.c */
void py_embed_deinit(void);
bool py_card_mount(void);                                              /* mod_card.c */
bool py_card_take_written(void);

typedef enum { ST_OFF, ST_BOOTING, ST_IDLE, ST_BUSY, ST_DONE } state_t;

static int      s_state = ST_OFF;           /* written by both, atomically */
static void    *s_heap;
static size_t   s_heap_bytes;
static uint32_t s_boot_ms, s_last_ms;
static bool     s_last_err, s_exited;
static int      s_cancel;                   /* stop it, and keep stopping it */
static int      s_job;                      /* the LVGL task sets it, the worker clears it */
static char    *s_src, s_name[64];
static py_mode_t s_mode;
static size_t   s_mem_used, s_mem_free;

static int ld(const int *p)       { return __atomic_load_n(p, __ATOMIC_ACQUIRE); }
static void st(int *p, int v)     { __atomic_store_n(p, v, __ATOMIC_RELEASE); }

/* --- the console's ring ------------------------------------------------------------ */

static char    *s_out;                      /* OUT_BYTES, PSRAM */
static uint32_t s_out_head;                 /* written by the worker: bytes put   */
static uint32_t s_out_tail;                 /* written by the LVGL task: bytes taken */

static void out_add(const char *s, size_t n)
{
    if (!s_out) return;
    while (n > 0) {
        uint32_t head = s_out_head;
        uint32_t tail = __atomic_load_n(&s_out_tail, __ATOMIC_ACQUIRE);
        uint32_t room = OUT_BYTES - (head - tail);
        if (room == 0) {
            /* nobody is reading fast enough: wait for the console, as a
             * terminal does, unless the program is being stopped */
            if (ld(&s_cancel) || aos_hal_worker_should_stop()) return;
            aos_hal_worker_sleep(2);
            continue;
        }
        size_t k = n < room ? n : room;
        for (size_t i = 0; i < k; i++) s_out[(head + i) & (OUT_BYTES - 1)] = s[i];
        __atomic_store_n(&s_out_head, head + (uint32_t)k, __ATOMIC_RELEASE);
        s += k;
        n -= k;
    }
}

void mp_hal_stdout_tx_strn_cooked(const char *str, size_t len)
{
    out_add(str, len);
}

mp_uint_t mp_hal_stdout_tx_strn(const char *str, size_t len)
{
    out_add(str, len);
    return len;
}

void mp_hal_stdout_tx_str(const char *str)
{
    out_add(str, strlen(str));
}

size_t py_take_output(char *out, size_t n)
{
    if (!s_out || n < 2) return 0;
    uint32_t tail = s_out_tail;
    uint32_t head = __atomic_load_n(&s_out_head, __ATOMIC_ACQUIRE);
    size_t k = head - tail;
    if (k > n - 1) k = n - 1;
    for (size_t i = 0; i < k; i++) out[i] = s_out[(tail + i) & (OUT_BYTES - 1)];
    __atomic_store_n(&s_out_tail, tail + (uint32_t)k, __ATOMIC_RELEASE);
    out[k] = 0;
    return k;
}

/* --- the clock and the seed ------------------------------------------------------- */

mp_uint_t mp_hal_ticks_ms(void)
{
    return (mp_uint_t)aos_hal_uptime_ms();
}

static uint64_t now_us(void)
{
    #ifdef AOS_SIM
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
    #else
    /* the IDF's clock() is esp_timer's microseconds since boot */
    return (uint64_t)clock() * (1000000u / CLOCKS_PER_SEC);
    #endif
}

mp_uint_t mp_hal_ticks_us(void)  { return (mp_uint_t)now_us(); }
mp_uint_t mp_hal_ticks_cpu(void) { return (mp_uint_t)now_us(); }

uint64_t mp_hal_time_ns(void)
{
    return (uint64_t)time(NULL) * 1000000000ull;
}

/* time.sleep(): in slices, so Stop is heard during a long sleep */
void mp_hal_delay_ms(mp_uint_t ms)
{
    uint32_t end = (uint32_t)aos_hal_uptime_ms() + ms;
    for (;;) {
        mp_handle_pending(true);
        uint32_t now = (uint32_t)aos_hal_uptime_ms();
        if ((int32_t)(end - now) <= 0) break;
        uint32_t step = end - now;
        aos_hal_worker_sleep(step > 20 ? 20 : step);
    }
}

void mp_hal_delay_us(mp_uint_t us)
{
    if (us >= 1000) {
        mp_hal_delay_ms(us / 1000);
        return;
    }
    uint64_t end = now_us() + us;
    while (now_us() < end) {}
}

/* every 64 jumps or returns of the bytecode (mpconfigport.h) */
void py_vm_hook(void)
{
    static uint32_t last;
    /* raised again and again while the app is leaving: a script that
     * catches KeyboardInterrupt in its loop does not get to go round */
    if ((ld(&s_cancel) || aos_hal_worker_should_stop()) &&
        MP_STATE_THREAD(mp_pending_exception) == MP_OBJ_NULL) {
        mp_sched_keyboard_interrupt();
    }
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (now - last >= YIELD_EVERY_MS) {
        aos_hal_worker_sleep(1);
        last = (uint32_t)aos_hal_uptime_ms();
    }
}

/* mod_aos.c, while it waits for the view: a millisecond, Stop heard */
void py_wait_slice(void)
{
    if ((ld(&s_cancel) || aos_hal_worker_should_stop()) &&
        MP_STATE_THREAD(mp_pending_exception) == MP_OBJ_NULL) {
        mp_sched_keyboard_interrupt();
    }
    aos_hal_worker_sleep(1);
}

/* splitmix64 over a seed from the clocks: os.urandom() and random's seed.
 * Not for keys: the firmware lends the app no hardware generator. */
static uint64_t s_rng;

static uint64_t rng_next(void)
{
    if (!s_rng) s_rng = now_us() ^ ((uint64_t)time(NULL) << 20) ^ (uint64_t)(uintptr_t)&s_rng;
    uint64_t z = (s_rng += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

void mp_hal_get_random(size_t n, void *buf)
{
    uint8_t *b = buf;
    while (n > 0) {
        uint64_t r = rng_next();
        for (int i = 0; i < 8 && n > 0; i++, n--) {
            *b++ = (uint8_t)r;
            r >>= 8;
        }
    }
}

unsigned int py_random_seed(void)
{
    return (unsigned int)rng_next();
}

/* --- input() --------------------------------------------------------------------- */

static int   s_want_input;                  /* the worker sets it, then waits      */
static int   s_input_ready;                 /* the LVGL task sets it with s_input  */
static char *s_input;

bool py_wants_input(void)
{
    return ld(&s_want_input) && !ld(&s_input_ready);
}

void py_give_input(const char *line)
{
    if (!ld(&s_want_input) || ld(&s_input_ready)) return;
    size_t n = strlen(line);
    char *c = ps_malloc(n + 1);         /* freed by mod_sys.c with free(): the IDF's free takes any heap */
    if (!c) return;
    memcpy(c, line, n + 1);
    s_input = c;
    st(&s_input_ready, 1);
}

/* mod_sys.c's input(): on the worker */
char *py_input_wait(void)
{
    st(&s_input_ready, 0);
    st(&s_want_input, 1);
    while (!ld(&s_input_ready)) {
        nlr_buf_t nlr;
        if (nlr_push(&nlr) == 0) {
            py_wait_slice();
            mp_handle_pending(true);           /* Stop raises here */
            nlr_pop();
        } else {
            st(&s_want_input, 0);
            nlr_jump(nlr.ret_val);
        }
        aos_hal_worker_sleep(20);
    }
    char *line = s_input;
    s_input = NULL;
    st(&s_want_input, 0);
    st(&s_input_ready, 0);
    return line;
}

/* --- the heap ---------------------------------------------------------------------- */

/* MicroPython's heap starts at what py_start() is given and grows in more
 * areas when a program needs them (MICROPY_GC_SPLIT_HEAP_AUTO), up to
 * HEAP_MAX in all and never leaving the system less than PSRAM_KEEP; an area
 * that empties is given back. The watch has 8 MB of PSRAM and the system
 * holds some of it (a watchface's buffers, Bluetooth, the Store). */
#define HEAP_MAX      (4u * 1024 * 1024)
#define PSRAM_KEEP    (1536u * 1024)
#define GROWN_MAX     16

static struct { void *p; size_t n; } s_grown[GROWN_MAX];
static size_t s_heap_total;

size_t gc_get_max_new_split(void)
{
    uint32_t free_int = 0, free_psram = 0;
    aos_hal_heap_info(&free_int, &free_psram);
    if (free_psram <= PSRAM_KEEP || s_heap_total >= HEAP_MAX) return 0;
    size_t can = free_psram - PSRAM_KEEP;
    if (can > HEAP_MAX - s_heap_total) can = HEAP_MAX - s_heap_total;
    /* what is free is not one block: the largest that can be had, tried */
    while (can >= 64 * 1024) {
        void *t = big_alloc(can);
        if (t) {
            big_free(t);
            return can;
        }
        can = can / 4 * 3;
    }
    return 0;
}

void *py_heap_alloc(size_t n)
{
    for (int i = 0; i < GROWN_MAX; i++) {
        if (s_grown[i].p) continue;
        void *p = big_alloc(n);
        if (!p) return NULL;
        s_grown[i].p = p;
        s_grown[i].n = n;
        s_heap_total += n;
        return p;
    }
    return NULL;
}

void py_heap_free(void *p)
{
    for (int i = 0; i < GROWN_MAX; i++) {
        if (s_grown[i].p != p) continue;
        s_heap_total -= s_grown[i].n;
        s_grown[i].p = NULL;
        break;
    }
    big_free(p);
}

static void heap_free_grown(void)
{
    for (int i = 0; i < GROWN_MAX; i++) {
        if (s_grown[i].p) big_free(s_grown[i].p);
        s_grown[i].p = NULL;
    }
    s_heap_total = 0;
}

/* --- the worker ---------------------------------------------------------------------- */

static void mem_note(void)
{
    gc_info_t info;
    gc_info(&info);
    s_mem_used = info.used;
    s_mem_free = info.free;
}

static void run_one(void)
{
    nlr_buf_t nlr;
    s_exited = false;
    uint32_t t0 = (uint32_t)aos_hal_uptime_ms();
    bool err = false;
    if (nlr_push(&nlr) == 0) {
        qstr name = qstr_from_str(s_name[0] ? s_name : "<stdin>");
        mp_lexer_t *lex = mp_lexer_new_from_str_len(name, s_src, strlen(s_src), 0);
        mp_parse_tree_t tree = mp_parse(lex, s_mode == PY_SINGLE ? MP_PARSE_SINGLE_INPUT : MP_PARSE_FILE_INPUT);
        mp_obj_t fun = mp_compile(&tree, name, s_mode == PY_SINGLE);
        mp_call_function_0(fun);
        if (s_mode == PY_APP) {
            /* called from here and not appended to the source: a traceback
             * then names only the script's own lines */
            mp_obj_t aos = mp_import_name(MP_QSTR_aos, mp_const_none, MP_OBJ_NEW_SMALL_INT(0));
            mp_call_function_0(mp_load_attr(aos, MP_QSTR__loop));
        }
        nlr_pop();
    } else if (mp_obj_is_subclass_fast(MP_OBJ_FROM_PTR(((mp_obj_base_t *)nlr.ret_val)->type),
                                       MP_OBJ_FROM_PTR(&mp_type_SystemExit))) {
        /* sys.exit(): an ending, not an error; an app closes on it */
        s_exited = true;
    } else {
        /* the console paints between these bytes red (py_term.c) */
        out_add("\x01", 1);
        mp_obj_print_exception(&mp_plat_print, (mp_obj_t)nlr.ret_val);
        out_add("\x02", 1);
        err = true;
    }
    /* open('f', 'w').write(...) leaves the file to the collector, and the
     * card's FAT commits what was written only when the file closes: a file
     * opened to write and no longer referenced is closed now, not at some
     * later collection */
    if (py_card_take_written()) {
        if (nlr_push(&nlr) == 0) {
            gc_collect();
            nlr_pop();
        }
    }
    /* a Stop that came after the code ended is not for the next run */
    MP_STATE_THREAD(mp_pending_exception) = MP_OBJ_NULL;
    s_last_ms = (uint32_t)aos_hal_uptime_ms() - t0;
    s_last_err = err;
    mem_note();
}

static void py_main(void *arg)
{
    (void)arg;
    uint32_t t0 = (uint32_t)aos_hal_uptime_ms();
    int top;
    py_embed_init(s_heap, s_heap_bytes, &top);
    /* the stack's limit, with room for what runs after the check */
    mp_stack_set_limit(STACK_BYTES - STACK_SPARE);
    nlr_buf_t nlr;
    if (nlr_push(&nlr) == 0) {
        if (!py_card_mount()) aos_hal_log("python", "no card: no files, no imports");
        nlr_pop();
    } else {
        mp_obj_print_exception(&mp_plat_print, (mp_obj_t)nlr.ret_val);
    }
    mem_note();
    s_boot_ms = (uint32_t)aos_hal_uptime_ms() - t0;
    aos_hal_log("python", "MicroPython up in %u ms, %u KB heap", (unsigned)s_boot_ms,
                (unsigned)(s_heap_bytes / 1024));
    st(&s_state, ST_IDLE);
    while (!aos_hal_worker_should_stop()) {
        if (!ld(&s_job)) {
            aos_hal_worker_sleep(10);
            continue;
        }
        st(&s_state, ST_BUSY);
        run_one();
        ps_free(s_src);
        s_src = NULL;
        st(&s_state, ST_IDLE);
        st(&s_job, 0);
    }
    py_embed_deinit();
    st(&s_state, ST_DONE);
}

bool py_start(size_t heap_bytes)
{
    /* One interpreter for every app of python.so: the loader gives all of
     * them one copy of the module, statics and all. The app that starts one
     * takes it from whichever had it. */
    if (ld(&s_state) != ST_OFF && !py_stop()) return false;
    s_out = big_alloc(OUT_BYTES);
    s_heap = big_alloc(heap_bytes);
    if (!s_out || !s_heap) {
        if (s_out) big_free(s_out);
        if (s_heap) big_free(s_heap);
        s_out = s_heap = NULL;
        return false;
    }
    s_out_head = s_out_tail = 0;
    s_heap_bytes = heap_bytes;
    s_heap_total = heap_bytes;
    s_mem_used = s_mem_free = 0;
    st(&s_cancel, 0);
    st(&s_job, 0);
    st(&s_want_input, 0);
    st(&s_input_ready, 0);
    st(&s_state, ST_BOOTING);
    if (!aos_hal_worker_start_on("python", py_main, NULL, STACK_BYTES, WORKER_CORE, WORKER_PRIO)) {
        st(&s_state, ST_OFF);
        big_free(s_out);
        big_free(s_heap);
        s_out = s_heap = NULL;
        return false;
    }
    return true;
}

bool py_started(void)        { return ld(&s_state) != ST_OFF; }
bool py_ready(void)          { return ld(&s_state) == ST_IDLE && !ld(&s_job); }
bool py_busy(void)
{
    int s = ld(&s_state);
    return ld(&s_job) || s == ST_BUSY || s == ST_BOOTING;
}
uint32_t py_boot_ms(void)    { return s_boot_ms; }
uint32_t py_last_ms(void)    { return s_last_ms; }
bool py_last_error(void)     { return s_last_err; }
bool py_exited(void)         { return s_exited; }

bool py_run(const char *src, const char *name, py_mode_t mode)
{
    if (!py_ready()) return false;
    size_t n = strlen(src);
    s_src = ps_malloc(n + 1);
    if (!s_src) return false;
    memcpy(s_src, src, n + 1);
    snprintf(s_name, sizeof s_name, "%s", name ? name : "");
    s_mode = mode;
    st(&s_job, 1);
    return true;
}

void py_interrupt(void)
{
    if (ld(&s_state) == ST_BUSY) {
        /* raised at the next bytecode the script runs (the scheduler) */
        mp_sched_keyboard_interrupt();
    }
}

void py_mem(size_t *used, size_t *free_, size_t *total)
{
    *used = s_mem_used;
    *free_ = s_mem_free;
    *total = s_heap_total;
}

bool py_stop(void)
{
    if (ld(&s_state) == ST_OFF) return true;
    st(&s_cancel, 1);
    py_interrupt();
    /* asks the worker to return and waits for it (3 s at most) */
    aos_hal_worker_stop();
    bool ok = ld(&s_state) == ST_DONE;
    if (ok) {
        big_free(s_heap);
        big_free(s_out);
        heap_free_grown();
        ps_free(s_src);
        ps_free(s_input);
    } else {
        aos_hal_log("python", "the interpreter did not stop: its memory is left");
    }
    s_heap = s_out = NULL;
    s_src = s_input = NULL;
    st(&s_cancel, 0);
    st(&s_job, 0);
    st(&s_state, ST_OFF);
    return ok;
}
