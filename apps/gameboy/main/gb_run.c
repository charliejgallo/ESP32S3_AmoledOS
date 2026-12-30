/*
 * AmoledOS - Game Boy: the console, in the app's worker on core 0.
 *
 * The worker loads the game, then runs it a frame at a time, never touching
 * LVGL or the SPI. gnuboy draws each picture it is asked for straight into
 * one of three 160x144 slots; LVGL's task, on the other core, doubles the
 * newest into its own 320x288 buffer and blits that to the panel (gb_pad.c),
 * so the doubling (184 KB written a frame) is not on the emulator's core:
 *
 *   FREE -> WRITING (worker) -> READY -> SHOWN (app, doubling) -> FREE
 *
 * A READY frame the app has not taken yet is simply replaced by a newer
 * one, so the console never waits for the screen.
 *
 * Pacing. With the sound on, the speaker's ring is the clock: a frame runs
 * whenever fewer than AUDIO_TARGET samples wait, so emulation and sound
 * never drift (gnuboy plays at 16009 Hz for the ring's 16000: 0.06 %, a
 * frame every 28 s that the ring's level takes up). With the sound off, the
 * millisecond clock sets each frame's deadline. Either way a frame that
 * runs late is not drawn (up to MAX_SKIP in a row), so the game keeps its
 * speed when the watch cannot draw sixty pictures a second.
 */
#include "gb_app.h"
#include "core/gbx.h"

#include "aos_hal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef AOS_SIM
#include "esp_heap_caps.h"
#endif

#define N_(s) s                     /* Spanish keys, through _() in gameboy.c */
#define WORKER_STACK    (10 * 1024)
#define MAX_SKIP        3           /* frames not drawn in a row, at most   */
#define BREATH_MS       100         /* without a sleep, at most             */
#define BREATH_REST     3           /* and then this long                   */
#define FLUSH_MS        30000       /* the battery save, if it changed      */

/* The speaker's ring, in samples at 16 kHz: a frame makes 268. The task
 * that feeds the codec takes 320 at a time (20 ms), so below LOW the next
 * block may find the ring short. */
#define AUDIO_TARGET    960         /* 60 ms of latency                     */
#define AUDIO_LOW       400

enum { SLOT_FREE = 0, SLOT_WRITING, SLOT_READY, SLOT_SHOWN };

static uint16_t        *s_slot[GA_SLOTS];
static volatile int     s_slot_state[GA_SLOTS];
static volatile uint32_t s_slot_seq[GA_SLOTS];
static uint32_t         s_frame_seq;
static int              s_shown = -1;          /* the app's side */

static volatile int     s_state = GR_IDLE;
static char             s_error[96];
static char             s_desc[64];
static volatile int     s_kind;

static volatile int     s_pad;
static volatile bool    s_paused;
static volatile bool    s_sound;
static volatile int     s_palette;
static volatile int     s_cmds;

static volatile uint32_t s_result_seq;
static volatile int     s_result_cmd;
static volatile bool    s_result_ok;

static volatile uint32_t s_emulated, s_drawn, s_busy_ms, s_underruns;

/* What gr_start() was given, kept for the worker (PSRAM). */
static char            *s_rom, *s_sav, *s_auto, *s_quick;
static bool             s_resume;

static bool cas(volatile int *p, int from, int to)
{
    int expected = from;
    return __atomic_compare_exchange_n(p, &expected, to, false,
                                       __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}

static char *keep(const char *s)
{
    if (!s) return NULL;
    size_t n = strlen(s) + 1;
#ifdef AOS_SIM
    char *d = malloc(n);
#else
    char *d = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#endif
    if (d) memcpy(d, s, n);
    return d;
}

static void forget(char **s)
{
    free(*s);
    *s = NULL;
}

static bool file_exists(const char *path)
{
    FILE *f = path ? fopen(path, "rb") : NULL;
    if (f) fclose(f);
    return f != NULL;
}

/* ---- the slots, the app's side ------------------------------------------ */

const uint16_t *gr_frame_take(void)
{
    int best = -1;
    uint32_t bs = 0;
    for (int i = 0; i < GA_SLOTS; i++) {
        if (s_slot_state[i] == SLOT_READY && (best < 0 || s_slot_seq[i] > bs)) {
            best = i;
            bs = s_slot_seq[i];
        }
    }
    if (best < 0 || !cas(&s_slot_state[best], SLOT_READY, SLOT_SHOWN)) return NULL;
    /* an older one still waiting is given up: shown on the next turn, the
     * picture would step back in time */
    for (int i = 0; i < GA_SLOTS; i++) {
        if (i != best && s_slot_seq[i] < bs) cas(&s_slot_state[i], SLOT_READY, SLOT_FREE);
    }
    s_shown = best;
    return s_slot[best];
}

void gr_frame_done(void)
{
    if (s_shown >= 0) __atomic_store_n(&s_slot_state[s_shown], SLOT_FREE, __ATOMIC_RELEASE);
    s_shown = -1;
}

/* ---- the slots, the worker's side ---------------------------------------- */

static int grab_slot(void)
{
    for (;;) {
        for (int i = 0; i < GA_SLOTS; i++) {
            if (cas(&s_slot_state[i], SLOT_FREE, SLOT_WRITING)) return i;
        }
        /* no free slot: a frame nobody took yet is replaced by this one */
        for (int i = 0; i < GA_SLOTS; i++) {
            if (cas(&s_slot_state[i], SLOT_READY, SLOT_WRITING)) return i;
        }
        if (aos_hal_worker_should_stop()) return -1;
        aos_hal_worker_sleep(1);
    }
}

static void slots_free(void)
{
    for (int i = 0; i < GA_SLOTS; i++) {
        free(s_slot[i]);
        s_slot[i] = NULL;
        s_slot_state[i] = SLOT_FREE;
    }
    s_shown = -1;
}

static bool slots_alloc(void)
{
    for (int i = 0; i < GA_SLOTS; i++) {
        size_t n = (size_t)GBX_W * GBX_H * sizeof(uint16_t);
#ifdef AOS_SIM
        s_slot[i] = malloc(n);
#else
        s_slot[i] = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#endif
        if (!s_slot[i]) {
            slots_free();
            return false;
        }
        memset(s_slot[i], 0, n);
        s_slot_state[i] = SLOT_FREE;
        s_slot_seq[i] = 0;
    }
    s_frame_seq = 0;
    s_shown = -1;
    return true;
}

/* ---- the host gnuboy talks to -------------------------------------------- */

static void host_log(const char *line)
{
    aos_hal_log("gameboy", "%s", line);
}

#ifdef AOS_SIM
/* GAMEBOY_WAV=<file>: what goes to the speaker, raw 16 kHz mono, to measure
 * it without listening (the simulator's own tap records after its mute). */
static FILE *s_wav;
static bool  s_wav_tried;
#endif

static void write_tap(const int16_t *mono, int n)
{
#ifdef AOS_SIM
    if (!s_wav_tried) {
        s_wav_tried = true;
        const char *w = getenv("GAMEBOY_WAV");
        if (w && *w) s_wav = fopen(w, "wb");
    }
    if (s_wav) fwrite(mono, sizeof(int16_t), (size_t)n, s_wav);
#else
    (void)mono;
    (void)n;
#endif
}

/* gnuboy's mix peaks near 5000 in most games (four channels at full
 * volume reach 20160): twice that, clipped, for the watch's small speaker. */
#define AUDIO_GAIN_SHIFT 1

static void host_audio(const int16_t *in, int n)
{
    if (!s_sound) return;
    static int16_t mono[512];
    while (n > 0) {
        int k = n > 512 ? 512 : n;
        for (int i = 0; i < k; i++) {
            int v = in[i] * (1 << AUDIO_GAIN_SHIFT);
            mono[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        }
        aos_hal_spk_write(mono, k);
        write_tap(mono, k);
        in += k;
        n -= k;
    }
}


static const gbx_host_t s_host = { host_log, host_audio };

/* ---- the worker ----------------------------------------------------------- */

static void finish(int cmd, bool ok)
{
    s_result_cmd = cmd;
    s_result_ok = ok;
    __atomic_add_fetch(&s_result_seq, 1, __ATOMIC_RELEASE);
}

static void save_all(void)
{
    gbx_sram_flush();
    if (s_auto) {
        bool ok = gbx_state_save(s_auto);
        aos_hal_log("gameboy", "state for next time %s", ok ? "saved" : "NOT saved");
    }
}

/* The commands asked since the last frame, in the order of their bits. */
static bool run_commands(void)
{
    int cmds = __atomic_exchange_n(&s_cmds, 0, __ATOMIC_ACQ_REL);
    if (!cmds) return false;
    if (cmds & GR_CMD_FLUSH) finish(GR_CMD_FLUSH, gbx_sram_flush());
    if (cmds & GR_CMD_SAVE_STATE) finish(GR_CMD_SAVE_STATE, gbx_state_save(s_quick));
    if (cmds & GR_CMD_LOAD_STATE) {
        finish(GR_CMD_LOAD_STATE, file_exists(s_quick) && gbx_state_load(s_quick));
    }
    if (cmds & GR_CMD_RESET) {
        gbx_reset();
        finish(GR_CMD_RESET, true);
    }
    if (cmds & GR_CMD_PALETTE) {
        gbx_set_palette(s_palette);
        finish(GR_CMD_PALETTE, true);
    }
    if (cmds & GR_CMD_QUIT) {
        save_all();
        finish(GR_CMD_QUIT, true);
        return true;
    }
    return false;
}

static inline uint64_t now_us(void)
{
    return aos_hal_uptime_ms() * 1000ull;
}

static void worker(void *arg)
{
    (void)arg;
    char err[96] = "";
#ifdef AOS_SIM
    bool big_endian = false;            /* the canvas takes LVGL's order */
#else
    bool big_endian = true;             /* the panel is big-endian */
#endif
    if (!gbx_load(&s_host, s_rom, s_sav, s_palette, big_endian, err, sizeof err)) {
        snprintf(s_error, sizeof s_error, "%s", err[0] ? err : N_("No se pudo cargar el juego"));
        gbx_unload();
        s_state = GR_ERROR;
        return;
    }
    snprintf(s_desc, sizeof s_desc, "%s", gbx_describe());
    s_kind = gbx_kind();
    if (s_resume && file_exists(s_auto)) {
        bool ok = gbx_state_load(s_auto);
        aos_hal_log("gameboy", "back where it was left: %s", ok ? "yes" : "no, from the start");
    }
    s_state = GR_RUNNING;

#ifdef AOS_SIM
    /* GAMEBOY_SLOW=<ms>: a drawn frame costs that much more, to see the
     * frame skip at work as on a slower watch */
    const char *slow_env = getenv("GAMEBOY_SLOW");
    uint32_t slow = slow_env && *slow_env ? (uint32_t)atoi(slow_env) : 0;
#endif
    uint64_t next = now_us();
    uint32_t last_flush = (uint32_t)aos_hal_uptime_ms(), last_sleep = last_flush;
    int skipped = 0;
    bool quit = false;

    while (!aos_hal_worker_should_stop() && !quit) {
        if (run_commands()) {
            quit = true;
            break;
        }
        if (s_paused) {
            aos_hal_worker_sleep(10);
            last_sleep = (uint32_t)aos_hal_uptime_ms();
            next = now_us();
            continue;
        }

        bool late;
        if (s_sound && aos_hal_spk_is_open()) {
            int q = aos_hal_spk_queued();
            if (q > AUDIO_TARGET) {
                aos_hal_worker_sleep(2);
                last_sleep = (uint32_t)aos_hal_uptime_ms();
                continue;
            }
            late = q < AUDIO_LOW;
            if (q == 0) s_underruns++;
            next = now_us();
        } else {
            uint64_t now = now_us();
            if (now + 1000 <= next) {
                aos_hal_worker_sleep((uint32_t)((next - now) / 1000));
                last_sleep = (uint32_t)aos_hal_uptime_ms();
                continue;
            }
            late = now > next + GBX_FRAME_US;
            if (now > next + 8 * GBX_FRAME_US) next = now;      /* too far behind to catch up */
            next += GBX_FRAME_US;
        }

        bool draw = !late || skipped >= MAX_SKIP;
        int slot = draw ? grab_slot() : -1;
        if (draw && slot < 0) break;                /* asked to stop */
        uint32_t t0 = (uint32_t)aos_hal_uptime_ms();
        if (slot >= 0) gbx_set_target(s_slot[slot]);
        bool drew = gbx_run(s_pad, draw);
        gbx_set_target(NULL);                       /* nothing else writes the slot */
#ifdef AOS_SIM
        if (draw && slow) aos_hal_worker_sleep(slow);
#endif
        if (slot >= 0) {
            if (drew) {
                s_slot_seq[slot] = ++s_frame_seq;
                __atomic_store_n(&s_slot_state[slot], SLOT_READY, __ATOMIC_RELEASE);
                s_drawn++;
            } else {
                /* the screen was off: the picture on the panel stays */
                __atomic_store_n(&s_slot_state[slot], SLOT_FREE, __ATOMIC_RELEASE);
            }
            skipped = 0;
        } else {
            skipped++;
        }
        s_emulated++;
        s_busy_ms += (uint32_t)aos_hal_uptime_ms() - t0;

        uint32_t ms = (uint32_t)aos_hal_uptime_ms();
        /* A game that takes the whole core never sleeps above, and the core's
         * idle task is watched: 5 s without it and the watch restarts. It is
         * the last in line: 1 ms a second went to the main task's work and the
         * watch still restarted (µCity, 2026-12-29). The time comes out of the
         * pictures drawn, not of the game's speed. */
        if (ms - last_sleep >= BREATH_MS) {
            aos_hal_worker_sleep(BREATH_REST);
            last_sleep = (uint32_t)aos_hal_uptime_ms();
        }
        if (ms - last_flush >= FLUSH_MS) {
            last_flush = ms;
            gbx_sram_flush();
        }
    }

    if (!quit) save_all();      /* stopped from outside: the app is closing */
    gbx_unload();
    s_state = GR_DONE;
}

/* ---- the app's side -------------------------------------------------------- */

bool gr_start(const gr_start_t *req, const char *quick_state)
{
    gr_stop();
    s_error[0] = '\0';
    s_desc[0] = '\0';
    s_pad = 0;
    s_paused = false;
    s_sound = req->sound;
    s_palette = req->palette;
    s_cmds = 0;
    s_emulated = s_drawn = s_busy_ms = s_underruns = 0;
    s_resume = req->resume;
    s_rom = keep(req->rom);
    s_sav = keep(req->sav);
    s_auto = keep(req->auto_state);
    s_quick = keep(quick_state);
    if (!s_rom || !slots_alloc()) {
        snprintf(s_error, sizeof s_error, "%s", N_("No hay memoria"));
        s_state = GR_ERROR;
        return false;
    }
    s_state = GR_LOADING;
    /* core 0, below LVGL's priority 4 (the worker is busy nearly all the
     * time: aos_hal.h's rule for core 0), as Doom's engine */
    if (!aos_hal_worker_start_on("gameboy", worker, NULL, WORKER_STACK, 0, 3)) {
        snprintf(s_error, sizeof s_error, "%s", N_("No hay memoria"));
        s_state = GR_ERROR;
        return false;
    }
    return true;
}

void gr_stop(void)
{
    aos_hal_worker_stop();
    slots_free();
    forget(&s_rom);
    forget(&s_sav);
    forget(&s_auto);
    forget(&s_quick);
    if (s_state != GR_ERROR) s_state = GR_IDLE;
}

gr_state_t gr_state(void)
{
    return (gr_state_t)s_state;
}

const char *gr_error(void)
{
    return s_error;
}

const char *gr_describe(void)
{
    return s_desc;
}

int gr_kind(void)
{
    return s_kind;
}

void gr_pad(int bits)
{
    s_pad = bits;
}

void gr_pause(bool on)
{
    s_paused = on;
}

void gr_sound(bool on)
{
    s_sound = on;
}

void gr_set_palette(int palette)
{
    s_palette = palette;
}

void gr_command(int cmd)
{
    __atomic_or_fetch(&s_cmds, cmd, __ATOMIC_ACQ_REL);
}

void gr_result(uint32_t *seq, int *cmd, bool *ok)
{
    *seq = __atomic_load_n(&s_result_seq, __ATOMIC_ACQUIRE);
    *cmd = s_result_cmd;
    *ok = s_result_ok;
}

void gr_counters(uint32_t *emulated, uint32_t *drawn, uint32_t *busy_ms, uint32_t *underruns)
{
    *emulated = s_emulated;
    *drawn = s_drawn;
    *busy_ms = s_busy_ms;
    *underruns = s_underruns;
}
