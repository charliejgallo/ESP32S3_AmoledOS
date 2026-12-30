/*
 * AmoledOS - Arduboy: the machine, in the app's worker on core 0.
 *
 * The worker loads the game and runs the machine a sixtieth of a second at
 * a time; it never touches LVGL or the SPI. After each step the display's
 * RAM (1 KB, one bit a pixel; a few of them when the game drew more than
 * once) is copied into one of three slots, and LVGL's task, on the other
 * core, makes the picture of the newest (ab_pad.c): the machine's core is
 * the one that runs out of time.
 *
 *   FREE -> WRITING (worker) -> READY -> SHOWN (app) -> FREE
 *
 * Pacing, as the Game Boy's: with the sound on the speaker's ring is the
 * clock (a step runs whenever fewer than AUDIO_TARGET samples wait), with
 * it off the millisecond clock is. A machine that cannot keep up runs slow:
 * nothing of an Arduboy's step can be skipped.
 *
 * Sound: the machine makes 31250 samples a second, a rate the watch's codec
 * has no setting for. They are averaged down to 16000 (125 to 64), softened
 * (games play square waves for a piezo) and freed of their constant part.
 *
 * Memory. The machine (3.3 KB, read and written by every emulated
 * instruction) and a copy of the interpreter's loop (6.5 KB of code) go in
 * internal RAM when there is room to spare, else both stay in PSRAM; the
 * rest, about 130 KB, is always PSRAM.
 */
#include "ab_app.h"

#include "aos_hal.h"
#include "aos_i18n.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef AOS_SIM
#include "esp_heap_caps.h"
#endif

#define WORKER_STACK    (10 * 1024)
#define BREATH_MS       100         /* without a sleep, at most              */
#define BREATH_REST     3           /* and then this long                    */
#define FLUSH_MS        10000       /* the saves, if the game wrote them     */
#define SLOTS           3
/* internal RAM the watch keeps, whatever this app would like of it */
#define INTERNAL_KEEP   (40 * 1024)

/* the speaker's ring, in samples at 16 kHz: a step makes 267, and the task
 * that feeds the codec takes 320 at a time */
#define AUDIO_TARGET    960

enum { SLOT_FREE = 0, SLOT_WRITING, SLOT_READY, SLOT_SHOWN };

static ab_screen_t      *s_slot[SLOTS];
static volatile int      s_slot_state[SLOTS];
static volatile uint32_t s_slot_seq[SLOTS];
static uint32_t          s_screen_seq;
static int               s_shown = -1;          /* the app's side */

static volatile int      s_state = AB_RUN_IDLE;
static const char *volatile s_error = "";
static volatile uint8_t  s_buttons;
static volatile bool     s_paused, s_sound;
static volatile int      s_cmds;
static volatile uint32_t s_result_seq;
static volatile int      s_result_cmd;
static volatile bool     s_result_ok;
static volatile uint32_t s_steps, s_busy_ms, s_underruns, s_mcycles, s_msleep;

/* what ab_run_start() was given, kept for the worker (PSRAM) */
enum { P_GAME, P_EEP, P_FXS, P_ST0, P_ST1, P_N };
static char             *s_path[P_N];
static bool              s_pkg, s_fast;

/* the machine, the worker's */
static ab_mach_t        *s_m;
static ab_cold_t        *s_cold;
static uint8_t          *s_flash;
static uint32_t         *s_dec;
static uint32_t         *s_code;            /* the loop's copy, or NULL */
static int16_t          *s_pcm;
static ab_image_t        s_im;

static bool cas(volatile int *p, int from, int to)
{
    int expected = from;
    return __atomic_compare_exchange_n(p, &expected, to, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}

/* ---- the slots ------------------------------------------------------------- */

ab_screen_t *ab_run_screen(void)
{
    int best = -1;
    uint32_t bs = 0;
    for (int i = 0; i < SLOTS; i++) {
        if (s_slot_state[i] == SLOT_READY && (best < 0 || s_slot_seq[i] > bs)) {
            best = i;
            bs = s_slot_seq[i];
        }
    }
    if (best < 0 || !cas(&s_slot_state[best], SLOT_READY, SLOT_SHOWN)) return NULL;
    s_shown = best;
    return s_slot[best];
}

void ab_run_screen_done(void)
{
    if (s_shown >= 0) __atomic_store_n(&s_slot_state[s_shown], SLOT_FREE, __ATOMIC_RELEASE);
    s_shown = -1;
}

/* The app holds one slot at most, so one of the other two can always be had:
 * a display nobody took yet is replaced, the oldest first. */
static void publish(void)
{
    int got = -1;
    for (int i = 0; i < SLOTS && got < 0; i++)
        if (cas(&s_slot_state[i], SLOT_FREE, SLOT_WRITING)) got = i;
    if (got < 0) {
        int old = -1;
        for (int i = 0; i < SLOTS; i++)
            if (s_slot_state[i] == SLOT_READY && (old < 0 || s_slot_seq[i] < s_slot_seq[old])) old = i;
        if (old >= 0 && cas(&s_slot_state[old], SLOT_READY, SLOT_WRITING)) got = old;
    }
    if (got < 0) return;                    /* taken just now: the next step's will do */
    ab_display_grab(s_m, s_slot[got]);
    s_slot_seq[got] = ++s_screen_seq;
    __atomic_store_n(&s_slot_state[got], SLOT_READY, __ATOMIC_RELEASE);
}

/* ---- the sound ------------------------------------------------------------- */

static struct { int32_t acc, left, lp, dc_x, dc_y; } s_snd;

#ifdef AOS_SIM
/* ARDUBOY_WAV=<file>: what goes to the speaker, raw 16 kHz mono, to measure
 * it without listening */
static void tap(const int16_t *pcm, int n)
{
    static FILE *f;
    static bool tried;
    if (!tried) {
        tried = true;
        const char *w = getenv("ARDUBOY_WAV");
        if (w && *w) f = fopen(w, "wb");
    }
    if (f) fwrite(pcm, sizeof(int16_t), (size_t)n, f);
}
#else
static void tap(const int16_t *pcm, int n) { (void)pcm; (void)n; }
#endif

/* An output sample is 125 parts long and each input 64: the average of what
 * falls in it. In place: there is always more read than written. */
static void sound_out(void)
{
    int n = ab_audio_take(s_m, s_pcm, AB_AUDIO_MAX), k = 0;
    if (!s_sound) return;
    for (int i = 0; i < n; i++) {
        int32_t x = s_pcm[i];
        if (s_snd.left > 64) {
            s_snd.acc += x * 64;
            s_snd.left -= 64;
            continue;
        }
        int32_t v = (s_snd.acc + x * s_snd.left) / 125;
        int32_t rest = 64 - s_snd.left;
        s_snd.acc = x * rest;
        s_snd.left = 125 - rest;
        s_snd.lp += ((v - s_snd.lp) * 3) >> 2;
        int32_t y = s_snd.lp - s_snd.dc_x + ((s_snd.dc_y * 253) >> 8);
        s_snd.dc_x = s_snd.lp;
        s_snd.dc_y = y;
        /* half of it: a pin that toggles is a square as loud as there is */
        y >>= 1;
        s_pcm[k++] = (int16_t)(y > 32767 ? 32767 : y < -32767 ? -32767 : y);
    }
    aos_hal_spk_write(s_pcm, k);
    tap(s_pcm, k);
}

/* ---- the files ---------------------------------------------------------------- */

static bool flush(void)
{
    bool ok = true;
    if (s_m->eeprom_dirty) {
        s_m->eeprom_dirty = false;
        if (!ab_file_write(s_path[P_EEP], s_cold->eeprom, AB_EEPROM_BYTES)) {
            s_m->eeprom_dirty = true;
            ok = false;
        }
    }
    if (s_m->fx_dirty && s_im.fx && s_im.fx_len > s_im.fx_save_off) {
        s_m->fx_dirty = false;
        if (!ab_file_write(s_path[P_FXS], s_im.fx + s_im.fx_save_off, s_im.fx_len - s_im.fx_save_off)) {
            s_m->fx_dirty = true;
            ok = false;
        }
    }
    if (!ok) aos_hal_log(AB_TAG, "the game's save could NOT be written");
    return ok;
}

static bool state_save(const char *path)
{
    size_t n = ab_state_size();
    uint8_t *b = ab_psram(n);
    if (!b) return false;
    ab_state_save(s_m, b);
    bool ok = ab_file_write(path, b, n);
    free(b);
    return ok;
}

static bool state_load(const char *path)
{
    size_t n = 0;
    uint8_t *b = ab_file_read(path, &n);
    bool ok = b && ab_state_load(s_m, b, n);
    free(b);
    return ok;
}

static void save_all(void)
{
    flush();
    bool ok = state_save(s_path[P_ST0]);
    aos_hal_log(AB_TAG, "where the game was: %s", ok ? "saved" : "NOT saved");
}

/* ---- the worker ------------------------------------------------------------------ */

static void machine_free(void)
{
    ab_image_free(&s_im);
    free(s_m);
    free(s_cold);
    free(s_flash);
    free(s_dec);
    free(s_pcm);
#ifndef AOS_SIM
    heap_caps_free(s_code);
#endif
    s_m = NULL;
    s_cold = NULL;
    s_flash = NULL;
    s_dec = NULL;
    s_pcm = NULL;
    s_code = NULL;
}

#ifndef AOS_SIM
static bool internal_spare(size_t n)
{
    uint32_t internal = 0, psram = 0;
    aos_hal_heap_info(&internal, &psram);
    return internal >= n + INTERNAL_KEEP;
}
#endif

/* The interpreter's loop, copied to internal RAM: run from PSRAM it shares
 * the 16 KB instruction cache with LVGL and everything else both cores do.
 * tools/check_exec.sh is what says that it may be copied. */
static void code_copy(void)
{
#ifndef AOS_SIM
    size_t n = 0;
    const uint32_t *from = (const uint32_t *)ab_exec_code(&n);
    if (!s_fast || !from || !n || n > 12 * 1024 || ((uintptr_t)from & 3) || !internal_spare(n)) return;
    s_code = heap_caps_malloc(n, MALLOC_CAP_EXEC | MALLOC_CAP_32BIT);
    if (!s_code) return;
    /* this memory takes whole words only */
    volatile uint32_t *to = s_code;
    bool same = true;
    for (size_t i = 0; i < n / 4; i++) to[i] = from[i];
    for (size_t i = 0; i < n / 4; i++) same = same && to[i] == from[i];
    if (!same) {
        heap_caps_free(s_code);
        s_code = NULL;
        return;
    }
    __asm__ volatile ("memw\n\tisync" ::: "memory");
    ab_use_code(s_m, s_code);
#endif
}

static bool load(void)
{
    const char *where = "PSRAM";
#ifndef AOS_SIM
    if (internal_spare(sizeof *s_m)) {
        s_m = heap_caps_malloc(sizeof *s_m, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        if (s_m) where = "internal RAM";
    }
#endif
    if (!s_m) s_m = ab_psram(sizeof *s_m);
    s_cold = ab_psram(sizeof *s_cold);
    s_flash = ab_psram(AB_FLASH_BYTES);
    s_dec = ab_psram(AB_DEC_BYTES);
    s_pcm = ab_psram(AB_AUDIO_MAX * sizeof *s_pcm);
    if (!s_m || !s_cold || !s_flash || !s_dec || !s_pcm) {
        s_error = N_("No hay memoria");
        return false;
    }
    ab_init(s_m, s_cold, s_flash, s_dec);

    const char *err = "";
    if (!ab_image_load(s_path[P_GAME], s_pkg, s_path[P_FXS], &s_im, &err)) {
        s_error = err;
        return false;
    }
    char why[96] = "";
    if (!ab_load_hex(s_m, s_im.hex, s_im.hex_len, why, sizeof why)) {
        aos_hal_log(AB_TAG, "%s: %s", s_path[P_GAME], why);
        s_error = N_("El archivo .hex está dañado");
        return false;
    }
    free(s_im.hex);
    s_im.hex = NULL;
    if (s_im.fx) ab_set_fx(s_m, s_im.fx, s_im.fx_len);
    size_t n = 0;
    uint8_t *e = ab_file_read(s_path[P_EEP], &n);
    if (e && n == AB_EEPROM_BYTES) memcpy(s_cold->eeprom, e, n);
    aos_hal_log(AB_TAG, "EEPROM: %s", e ? "the saved one" : "new");
    free(e);
    ab_reset(s_m);
    code_copy();
    aos_hal_log(AB_TAG, "machine (%u B) in %s, interpreter in %s, FX data %u KB",
                (unsigned)sizeof *s_m, where, s_code ? "internal RAM" : "PSRAM", (unsigned)(s_im.fx_len / 1024));
    if (state_load(s_path[P_ST0])) aos_hal_log(AB_TAG, "back where it was left");
    return true;
}

static void finish(int cmd, bool ok)
{
    s_result_cmd = cmd;
    s_result_ok = ok;
    __atomic_add_fetch(&s_result_seq, 1, __ATOMIC_RELEASE);
}

/* The commands asked since the last step, in the order of their bits; true
 * to quit. */
static bool run_commands(void)
{
    int cmds = __atomic_exchange_n(&s_cmds, 0, __ATOMIC_ACQ_REL);
    if (!cmds) return false;
    if (cmds & AB_CMD_FLUSH) finish(AB_CMD_FLUSH, flush());
    if (cmds & AB_CMD_SAVE_STATE) finish(AB_CMD_SAVE_STATE, state_save(s_path[P_ST1]));
    if (cmds & AB_CMD_LOAD_STATE) {
        flush();                                /* a state does not bring the EEPROM */
        finish(AB_CMD_LOAD_STATE, state_load(s_path[P_ST1]));
    }
    if (cmds & AB_CMD_RESET) {
        bool dirty = s_m->eeprom_dirty, fx = s_m->fx_dirty;
        ab_reset(s_m);
        s_m->eeprom_dirty = dirty;
        s_m->fx_dirty = fx;
        finish(AB_CMD_RESET, true);
    }
    if (cmds & AB_CMD_QUIT) {
        save_all();
        finish(AB_CMD_QUIT, true);
        return true;
    }
    return false;
}

static void worker(void *arg)
{
    (void)arg;
    uint32_t t = (uint32_t)aos_hal_uptime_ms();
    if (!load()) {
        machine_free();
        s_state = AB_RUN_ERROR;
        return;
    }
    aos_hal_log(AB_TAG, "ready in %u ms", (unsigned)((uint32_t)aos_hal_uptime_ms() - t));
    memset(&s_snd, 0, sizeof s_snd);
    s_snd.left = 125;
    s_state = AB_RUN_RUNNING;

    uint64_t next = aos_hal_uptime_ms() * 1000ull;
    uint32_t last_flush = (uint32_t)aos_hal_uptime_ms(), rested = last_flush, frac = 0;
    uint64_t cyc = s_m->cycle, slept = s_m->sleep_cycles;
    bool quit = false, primed = false;

    while (!aos_hal_worker_should_stop()) {
        if (run_commands()) {
            quit = true;
            break;
        }
        uint32_t ms = (uint32_t)aos_hal_uptime_ms();
        if (s_paused) {
            aos_hal_worker_sleep(10);
            rested = ms;
            next = aos_hal_uptime_ms() * 1000ull;
            primed = false;
            continue;
        }
        if (s_sound && aos_hal_spk_is_open()) {
            int q = aos_hal_spk_queued();
            if (q > AUDIO_TARGET) {
                primed = true;
                aos_hal_worker_sleep(2);
                rested = ms;
                continue;
            }
            if (q == 0 && primed) s_underruns++;
            next = aos_hal_uptime_ms() * 1000ull;
        } else {
            uint64_t now = aos_hal_uptime_ms() * 1000ull;
            if (now + 1000 <= next) {
                aos_hal_worker_sleep((uint32_t)((next - now) / 1000));
                rested = ms;
                continue;
            }
            if (now > next + 8 * 16667ull) next = now;      /* too far behind to catch up */
            next += 16667;
        }
        /* a game that takes the whole core: its idle task is watched, and it
         * is the last in line (Game Boy's gb_run.c) */
        if (ms - rested >= BREATH_MS) {
            aos_hal_worker_sleep(BREATH_REST);
            rested = ms = (uint32_t)aos_hal_uptime_ms();
        }

        uint32_t t0 = (uint32_t)aos_hal_uptime_ms();
        ab_set_buttons(s_m, s_buttons);
        ab_run(s_m, AB_CLOCK / AB_STEP_HZ);
        publish();
        sound_out();
        s_busy_ms += (uint32_t)aos_hal_uptime_ms() - t0;
        s_steps++;

        /* in units of 1024 cycles (the clock goes back to 0 with a reset) */
        if (s_m->cycle >= cyc && s_m->sleep_cycles >= slept) {
            frac += (uint32_t)(s_m->cycle - cyc) & 1023;
            s_mcycles += (uint32_t)((s_m->cycle - cyc) >> 10) + (frac >> 10);
            frac &= 1023;
            s_msleep += (uint32_t)((s_m->sleep_cycles - slept) >> 10);
        }
        cyc = s_m->cycle;
        slept = s_m->sleep_cycles;

        if (ms - last_flush >= FLUSH_MS) {
            last_flush = ms;
            flush();
        }
    }

    if (!quit) save_all();          /* stopped from outside: the app is closing */
    machine_free();
    s_state = AB_RUN_DONE;
}

/* ---- the app's side ----------------------------------------------------------------- */

static void slots_free(void)
{
    for (int i = 0; i < SLOTS; i++) {
        free(s_slot[i]);
        s_slot[i] = NULL;
        s_slot_state[i] = SLOT_FREE;
    }
    s_shown = -1;
}

static bool keep(int i, const char *s)
{
    size_t n = strlen(s) + 1;
    s_path[i] = ab_psram(n);
    if (s_path[i]) memcpy(s_path[i], s, n);
    return s_path[i] != NULL;
}

bool ab_run_start(const ab_start_t *r)
{
    ab_run_stop();
    s_error = "";
    s_buttons = 0;
    s_paused = false;
    s_sound = r->sound;
    s_cmds = 0;
    s_steps = s_busy_ms = s_underruns = s_mcycles = s_msleep = 0;
    s_pkg = r->pkg;
    s_fast = r->fast_code;
    s_screen_seq = 0;
    bool ok = keep(P_GAME, r->path) && keep(P_EEP, r->eep) && keep(P_FXS, r->fxs) && keep(P_ST0, r->st0) &&
              keep(P_ST1, r->st1);
    for (int i = 0; i < SLOTS && ok; i++) {
        s_slot[i] = ab_psram(sizeof *s_slot[i]);
        s_slot_state[i] = SLOT_FREE;
        s_slot_seq[i] = 0;
        ok = s_slot[i] != NULL;
    }
    s_state = AB_RUN_LOADING;
    /* core 0, below LVGL's priority: aos_hal.h's rule for a worker that is
     * busy nearly all the time */
    if (!ok || !aos_hal_worker_start_on("arduboy", worker, NULL, WORKER_STACK, 0, 3)) {
        s_error = N_("No hay memoria");
        s_state = AB_RUN_ERROR;
        return false;
    }
    return true;
}

void ab_run_stop(void)
{
    aos_hal_worker_stop();
    slots_free();
    for (int i = 0; i < P_N; i++) {
        free(s_path[i]);
        s_path[i] = NULL;
    }
    if (s_state != AB_RUN_ERROR) s_state = AB_RUN_IDLE;
}

ab_run_state_t ab_run_state(void) { return (ab_run_state_t)s_state; }
const char *ab_run_error(void) { return s_error; }
void ab_run_buttons(uint8_t bits) { s_buttons = bits; }
void ab_run_pause(bool on) { s_paused = on; }
void ab_run_sound(bool on) { s_sound = on; }
void ab_run_command(int cmd) { __atomic_or_fetch(&s_cmds, cmd, __ATOMIC_ACQ_REL); }

void ab_run_result(uint32_t *seq, int *cmd, bool *ok)
{
    *seq = __atomic_load_n(&s_result_seq, __ATOMIC_ACQUIRE);
    *cmd = s_result_cmd;
    *ok = s_result_ok;
}

void ab_run_stats(ab_stats_t *s)
{
    s->steps = s_steps;
    s->busy_ms = s_busy_ms;
    s->underruns = s_underruns;
    s->mcycles = s_mcycles;
    s->msleep = s_msleep;
}
