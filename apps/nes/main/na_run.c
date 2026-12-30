/*
 * AmoledOS - NES: the console in the worker, on core 0.
 *
 * The loop runs one NES frame at a time against a clock of its own (the
 * frame's length comes from the sound: 266 samples at 16 kHz is 16.6 ms),
 * and with the sound on the speaker's queue nudges that clock an eighth
 * of a frame earlier or later, so picture and sound never drift apart
 * (P4OS's em_run.c does the same).
 *
 * Drawing is what gets skipped when the watch cannot keep up. A frame is
 * drawn only when there is a free slot for it (the LVGL side has taken the
 * last one) and the loop is not late; otherwise the PPU keeps its timing
 * and paints nothing. At least every fourth frame is drawn, late or not.
 *
 * The drawn frame goes straight from nofrendo's 8-bit buffer to the
 * panel's RGB565 in one pass: 256 x 224 to 368 x 280, nearest neighbour,
 * repeated rows copied. Slots as in Doom's port/dg_video.c:
 *
 *   FREE -> WRITING (worker) -> READY -> SHOWN (app, blitting) -> FREE
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

#include "na_port.h"
#include "core/nes_core.h"

#include "aos_hal.h"

#ifndef N_
#define N_(s) s         /* marks a key that LVGL's side translates */
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WORKER_STACK    (12 * 1024)
#define MAX_SKIP        3           /* frames in a row left undrawn */
#define BREATH_MS       100         /* without a sleep, at most */
#define BREATH_REST     3           /* and then this long */
#define SRAM_EVERY_MS   30000       /* battery save, if the game changed it */
#define SPK_LOW         (NA_RATE * 50 / 1000)    /* 50 ms queued: hurry */
#define SPK_HIGH        (NA_RATE * 120 / 1000)   /* 120 ms: slow down */

enum { SLOT_FREE = 0, SLOT_WRITING, SLOT_READY, SLOT_SHOWN };

static uint16_t          *s_slot[NA_SLOTS];
static volatile int       s_slot_state[NA_SLOTS];
static volatile uint32_t  s_slot_seq[NA_SLOTS];
static uint32_t           s_seq;
static int                s_prev_shown = -1;     /* app side */

static uint16_t           s_xmap[NA_W];
static uint8_t            s_ymap[NA_H];
static volatile bool      s_small;              /* the size asked for */
static bool               s_map_small;          /* the size the maps are for */
static bool               s_slot_small[NA_SLOTS];
static int                s_map_rows = -1;       /* the visible rows the maps are for */

static volatile int       s_state = NA_IDLE;
static volatile uint8_t   s_pad;
static volatile bool      s_paused;
static volatile bool      s_sound;
static volatile bool      s_sound_quiet = true;
static volatile int       s_cmd = NA_CMD_NONE;
static volatile int       s_cmd_result = -1;

static volatile uint32_t  s_emulated, s_drawn, s_busy_ms;

static char               s_err[64];
static int                s_err_mapper;
static char               s_info[96];
static char              *s_rom, *s_save, *s_statep;
static bool               s_swap;

static bool cas(volatile int *p, int from, int to)
{
    int expected = from;
    return __atomic_compare_exchange_n(p, &expected, to, false,
                                       __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}

static char *dup_str(const char *s)
{
    if (!s) return NULL;
    size_t n = strlen(s) + 1;
    char *d = malloc(n);
    if (d) memcpy(d, s, n);
    return d;
}

static uint32_t now_ms(void)
{
    return (uint32_t)aos_hal_uptime_ms();
}

/* ---- the app's side ------------------------------------------------------ */

na_state_t na_state(void)       { return (na_state_t)s_state; }
const char *na_error(void)      { return s_err; }
int na_error_mapper(void)       { return s_err_mapper; }
const char *na_info(void)       { return s_info; }
void na_pad(uint8_t bits)       { s_pad = bits; }
void na_pause(bool on)          { s_paused = on; }
bool na_sound_quiet(void)       { return s_sound_quiet; }

void na_sound(bool on)
{
    if (on) s_sound_quiet = false;
    s_sound = on;
}

bool na_command(na_cmd_t cmd)
{
    if (s_cmd != NA_CMD_NONE) return false;
    s_cmd_result = -1;
    __atomic_store_n(&s_cmd, (int)cmd, __ATOMIC_RELEASE);
    return true;
}

int na_command_result(void)
{
    int r = s_cmd_result;
    if (r >= 0 && s_cmd == NA_CMD_NONE) s_cmd_result = -1;
    return r;
}

void na_counters(uint32_t *emulated, uint32_t *drawn, uint32_t *busy_ms)
{
    *emulated = s_emulated;
    *drawn = s_drawn;
    *busy_ms = s_busy_ms;
}

void na_view(bool small)
{
    s_small = small;
}

const uint16_t *na_frame_take(bool *small)
{
    int best = -1;
    uint32_t bs = 0;
    for (int i = 0; i < NA_SLOTS; i++) {
        if (s_slot_state[i] == SLOT_READY && (best < 0 || s_slot_seq[i] > bs)) {
            best = i;
            bs = s_slot_seq[i];
        }
    }
    if (best < 0 || !cas(&s_slot_state[best], SLOT_READY, SLOT_SHOWN)) return NULL;
    /* an older one still waiting is given up: shown on the next turn, the
     * picture would step back in time */
    for (int i = 0; i < NA_SLOTS; i++) {
        if (i != best && s_slot_seq[i] < bs) cas(&s_slot_state[i], SLOT_READY, SLOT_FREE);
    }
    s_prev_shown = best;
    *small = s_slot_small[best];
    return s_slot[best];
}

void na_frame_blitted(void)
{
    /* the frame before stays SHOWN until the new one is queued: until then
     * its own transfer may still be reading it (Doom's order) */
    for (int i = 0; i < NA_SLOTS; i++) {
        if (i != s_prev_shown && s_slot_state[i] == SLOT_SHOWN) {
            __atomic_store_n(&s_slot_state[i], SLOT_FREE, __ATOMIC_RELEASE);
        }
    }
}

/* ---- the picture --------------------------------------------------------- */

static void build_maps(int rows, bool small)
{
    int w = small ? NA_SMALL_W : NA_W, h = small ? NA_SMALL_H : NA_H;
    for (int x = 0; x < w; x++) s_xmap[x] = (uint16_t)(x * NCORE_W / w);
    for (int y = 0; y < h; y++) s_ymap[y] = (uint8_t)(y * rows / h);
    s_map_rows = rows;
    s_map_small = small;
}

/* A free slot, or -1. With 'force', a frame the app has not taken yet is
 * given up for this newer one. */
static int grab_slot(bool force)
{
    for (int i = 0; i < NA_SLOTS; i++) {
        if (cas(&s_slot_state[i], SLOT_FREE, SLOT_WRITING)) return i;
    }
    if (force) {
        for (int i = 0; i < NA_SLOTS; i++) {
            if (cas(&s_slot_state[i], SLOT_READY, SLOT_WRITING)) return i;
        }
    }
    return -1;
}

static void scale_into(int slot)
{
    int crop = ncore_overscan();
    int rows = NCORE_H - 2 * crop;
    bool small = s_small;
    if (rows != s_map_rows || small != s_map_small) build_maps(rows, small);
    s_slot_small[slot] = small;
    const int w = small ? NA_SMALL_W : NA_W, h = small ? NA_SMALL_H : NA_H;

    const uint8_t *frame = ncore_frame() + crop * NCORE_PITCH;
    const uint16_t *pal = ncore_palette();
    uint16_t *out = s_slot[slot];
    const uint8_t *prev_src = NULL;
    const uint16_t *prev_out = NULL;

    for (int y = 0; y < h; y++, out += w) {
        const uint8_t *src = frame + s_ymap[y] * NCORE_PITCH;
        if (src == prev_src) {
            memcpy(out, prev_out, (size_t)w * 2);
            continue;
        }
        /* two screen pixels per store: rows are 736 or 584 bytes, so aligned */
        const uint16_t *xm = s_xmap;
        for (int x = 0; x < w; x += 2) {
            uint32_t a = pal[src[xm[x]]];
            uint32_t b = pal[src[xm[x + 1]]];
            *(uint32_t *)(out + x) = a | (b << 16);
        }
        prev_src = src;
        prev_out = out;
    }
}

/* ---- the worker ---------------------------------------------------------- */

static void do_command(void)
{
    int cmd = s_cmd;
    if (cmd == NA_CMD_NONE) return;
    bool ok = false;
    if (cmd == NA_CMD_SAVE) {
        ok = ncore_state_save(s_statep);
        aos_hal_log("nes", "quick save %s: %s", s_statep, ok ? "ok" : "FAILED");
    } else if (cmd == NA_CMD_LOAD) {
        ok = ncore_state_load(s_statep);
        aos_hal_log("nes", "quick load %s: %s", s_statep, ok ? "ok" : "FAILED");
    } else if (cmd == NA_CMD_RESET) {
        ncore_reset();
        ok = true;
    }
    s_cmd_result = ok ? 1 : 0;
    __atomic_store_n(&s_cmd, NA_CMD_NONE, __ATOMIC_RELEASE);
}

static void worker(void *arg)
{
    (void)arg;
    char err[64] = "";
    if (!ncore_load(s_rom, s_save, NA_RATE, err, sizeof err)) {
        snprintf(s_err, sizeof s_err, "%s", err);
        s_err_mapper = ncore_error_mapper();
        aos_hal_log("nes", "load failed: %s", err);
        ncore_unload();
        s_state = NA_ERROR;
        return;
    }
    ncore_palette_swap(s_swap);
    snprintf(s_info, sizeof s_info, "%s", ncore_info());
    aos_hal_log("nes", "%s", s_info);
    s_state = NA_RUNNING;

    const uint32_t period = ncore_frame_us();
    /* The clock in microseconds, from the millisecond uptime: enough for a
     * frame of 16.6 ms, since only the long run matters. */
    uint64_t next = (uint64_t)aos_hal_uptime_ms() * 1000u;
    uint32_t last_sram = now_ms(), last_yield = last_sram;
    int skipped = 0;

    while (!aos_hal_worker_should_stop()) {
        do_command();

        if (!s_sound) s_sound_quiet = true;

        if (s_paused) {
            aos_hal_worker_sleep(10);
            next = (uint64_t)aos_hal_uptime_ms() * 1000u;
            continue;
        }

        uint32_t t0 = now_ms();
        uint64_t now = (uint64_t)t0 * 1000u;
        bool late = now > next + period;
        bool draw = false;
        int slot = -1;
        if (!late || skipped >= MAX_SKIP) {
            slot = grab_slot(skipped >= MAX_SKIP);
            draw = slot >= 0;
        }

        ncore_run(s_pad, draw);
        s_emulated++;

        if (draw) {
            scale_into(slot);
            s_slot_seq[slot] = ++s_seq;
            __atomic_store_n(&s_slot_state[slot], SLOT_READY, __ATOMIC_RELEASE);
            s_drawn++;
            skipped = 0;
        } else {
            skipped++;
        }

        if (s_sound) {
            int n = 0;
            const int16_t *pcm = ncore_audio(&n);
            if (pcm && n > 0) aos_hal_spk_write(pcm, n);
            int q = aos_hal_spk_queued();
            if (q < SPK_LOW) next -= period / 8;
            else if (q > SPK_HIGH) next += period / 8;
        }
        next += period;

        uint32_t t1 = now_ms();
        s_busy_ms += t1 - t0;
        now = (uint64_t)t1 * 1000u;
        if (next > now + 1500) {
            aos_hal_worker_sleep((uint32_t)((next - now) / 1000u));
            last_yield = t1;
        } else if (now > next + 250000u) {
            next = now;             /* far behind: stop trying to catch up */
        }

        /* core 0 also runs its idle task, which the task watchdog watches:
         * a loop that never blocks starves it, and so does a rest too short,
         * which goes to the tasks ahead of it (Game Boy's gb_run.c) */
        if (t1 - last_yield >= BREATH_MS) {
            aos_hal_worker_sleep(BREATH_REST);
            last_yield = now_ms();
        }
        if (t1 - last_sram > SRAM_EVERY_MS) {
            ncore_sram_flush();
            last_sram = t1;
        }
    }

    s_sound_quiet = true;
    ncore_sram_flush();
    ncore_unload();
    s_state = NA_DONE;
}

static void free_paths(void)
{
    free(s_rom);
    free(s_save);
    free(s_statep);
    s_rom = s_save = s_statep = NULL;
}

static void free_slots(void)
{
    for (int i = 0; i < NA_SLOTS; i++) {
        free(s_slot[i]);
        s_slot[i] = NULL;
        s_slot_state[i] = SLOT_FREE;
    }
}

bool na_start(const char *rom, const char *save, const char *state, bool swap)
{
    na_stop();
    s_err[0] = '\0';
    s_info[0] = '\0';
    s_swap = swap;
    s_pad = 0;
    s_paused = false;
    s_cmd = NA_CMD_NONE;
    s_cmd_result = -1;
    s_emulated = s_drawn = s_busy_ms = 0;
    s_seq = 0;
    s_prev_shown = -1;
    s_map_rows = -1;

    s_rom = dup_str(rom);
    s_save = dup_str(save);
    s_statep = dup_str(state);
    bool ok = s_rom && s_save && s_statep;
    for (int i = 0; ok && i < NA_SLOTS; i++) {
        /* 206 KB each: PSRAM, as any malloc() this size. Kept from one
         * game to the next (na_release() frees them). */
        if (!s_slot[i]) s_slot[i] = malloc((size_t)NA_W * NA_H * 2);
        if (!s_slot[i]) ok = false;
        else memset(s_slot[i], 0, (size_t)NA_W * NA_H * 2);
        s_slot_state[i] = SLOT_FREE;
    }
    if (!ok) {
        free_paths();
        snprintf(s_err, sizeof s_err, "%s", N_("No hay memoria"));
        s_state = NA_ERROR;
        return false;
    }

    s_state = NA_LOADING;
    /* core 0, beside WiFi, so the emulation overlaps LVGL's blit on core
     * 1; priority 5 as Doom's engine */
    if (!aos_hal_worker_start_on("nes", worker, NULL, WORKER_STACK, 0, 5)) {
        free_paths();
        snprintf(s_err, sizeof s_err, "%s", N_("No hay memoria"));
        s_state = NA_ERROR;
        return false;
    }
    return true;
}

void na_stop(void)
{
    if (aos_hal_worker_running()) aos_hal_worker_stop();
    free_paths();
    for (int i = 0; i < NA_SLOTS; i++) s_slot_state[i] = SLOT_FREE;
    s_prev_shown = -1;
    s_state = NA_IDLE;
}

void na_release(void)
{
    na_stop();
    free_slots();
}
