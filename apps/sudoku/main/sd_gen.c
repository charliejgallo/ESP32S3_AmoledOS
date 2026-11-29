/*
 * SUDOKU - the generator's worker and its stock.
 *
 * A Master board can take the generator seconds on the watch (it throws
 * away a hundred before one needs a long chain), and nobody wants to wait
 * that long after tapping "Maestro". So the app's one worker keeps a board
 * of every mode and level ready, saved in reserva.bin: starting a game takes
 * one, and the worker makes the next while the game is played. Only when
 * the stock is empty (the first run, or two games of the same kind in a row
 * before the worker caught up) does the screen wait.
 *
 * The daily challenge is not stocked but made from the date, so every watch
 * gets the same one; today's is made ahead as soon as there is a clock.
 *
 * INTERNAL RAM. The HAL creates a worker's stack in internal RAM, and an app
 * cannot choose otherwise; the first version asked for 16 KB and held it
 * for as long as the app was open, which the watch showed as 17 KB less
 * free heap with Sudoku in its menu. Now:
 *   - the worker exists only while there is a board to make: with the stock
 *     full (the usual state) it has returned and its stack is freed. The UI's
 *     timer (sd_gen_pump) starts it when a slot empties or a board is asked
 *     for, and collects it once it has returned;
 *   - it only computes: reserva.bin is read and written, and the log
 *     written, from the UI's side, so the stack carries no filesystem;
 *   - the engine's brute force is no longer recursive (sd_core.c) and every
 *     buffer the engine uses is malloc'ed (PSRAM). The deepest path measured
 *     with -fstack-usage (generate, fill_in, grade, step, chains) is about
 *     2 KB, so the stack is 6 KB.
 * The stock and the board asked for are this module's statics, which the
 * loader puts in PSRAM with the rest of .data/.bss (aos_dynapp's wrapper of
 * esp_elf_malloc).
 *
 * The HAL lends no mutex, and none is needed: every field below has one
 * writer. A slot is full when produced[i] != taken[i]; the worker writes
 * its board only while it is empty and then bumps produced, the UI copies
 * it only while it is full and then bumps taken. A request is a sequence
 * number the UI bumps (req_seq) and the worker answers (done_seq), with
 * req_out written only for a sequence the UI is waiting on.
 *
 * Worker on core 0 at priority 1, beside app_main and never above it: the
 * generator may run flat out for seconds, and a busy worker above app_main
 * on core 0 froze the Cameras app (APP-API). The engine yields a
 * millisecond every 20 (sd_core_yield) so the idle task feeds the watchdog.
 */
#include "sd_app.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WORKER_STACK (6 * 1024)

const uint8_t SD_MODE_LEVELS[SD_MODES] = { 5, 2, 4, 3, 1 };

static int slot_of(int mode, int level)
{
    int base = 0;
    for (int m = 0; m < mode && m < SD_M_DAILY; m++) base += SD_MODE_LEVELS[m];
    return base + level;
}

/* The order the stock is filled in on the first run: what is most likely
 * to be played first. */
static const uint8_t FILL_ORDER[SD_GEN_SLOTS] = {
    0, 1, 5, 2, 7, 11, 8, 3, 6, 12, 9, 13, 4, 10,
};

static struct {
    volatile bool quit;         /* UI: destroy, stop everything             */
    volatile bool interrupt;    /* UI: a request came, drop the stock's board */
    volatile bool running;      /* worker: false once it has returned       */
    bool          started;      /* UI: a worker was started, not collected  */
    bool          loaded;       /* UI: reserva.bin read                     */
    bool          taken_dirty;  /* UI: a board was taken, the file must know */
    volatile uint32_t produced[SD_GEN_SLOTS];   /* worker */
    volatile uint32_t taken[SD_GEN_SLOTS];      /* UI     */
    sd_packed_t slot[SD_GEN_SLOTS];
    volatile uint32_t daily_ymd;                /* worker: the daily held   */
    sd_packed_t daily;
    volatile uint32_t today, today_wday;        /* UI: the date, 0 no clock */
    /* the board asked for */
    volatile uint32_t req_seq;                  /* UI     */
    volatile uint32_t done_seq;                 /* worker */
    volatile int      req_mode, req_level;      /* UI, before req_seq      */
    volatile uint32_t req_daily;
    volatile uint32_t cancel_seq;               /* UI: the screen gave up  */
    volatile uint32_t serving;                  /* worker: the seq it makes, 0 stock */
    volatile bool     gen_stop;                 /* worker: what the engine polls */
    sd_packed_t req_out;
    /* a board made: the UI logs it and writes the file */
    volatile uint32_t made;                     /* worker */
    uint32_t          seen;                     /* UI     */
    volatile int      log_mode, log_level, log_got, log_tries;  /* worker */
    volatile uint32_t log_ms;
    uint32_t seed;
    uint64_t last_yield;
} GN;

sd_variant_t sd_mode_variant(int mode)
{
    switch (mode) {
    case SD_M_MINI: return SD_V_MINI;
    case SD_M_KILLER: return SD_V_KILLER;
    case SD_M_DIAG: return SD_V_DIAG;
    default: return SD_V_CLASSIC;
    }
}

/* Monday easy, the weekend harder, the variants along the week (wday 0 is
 * Sunday). */
void sd_daily_pick(uint32_t ymd, int wday, int *mode, int *level)
{
    (void)ymd;
    static const uint8_t M[7] = { SD_M_KILLER, SD_M_CLASSIC, SD_M_CLASSIC, SD_M_DIAG, SD_M_CLASSIC, SD_M_KILLER,
                                  SD_M_CLASSIC };
    static const uint8_t L[7] = { SD_L_MEDIUM, SD_L_EASY, SD_L_MEDIUM, SD_L_MEDIUM, SD_L_HARD, SD_L_EASY,
                                  SD_L_EXPERT };
    if (wday < 0 || wday > 6) wday = 0;
    *mode = M[wday];
    *level = L[wday];
}

static void barrier(void)
{
    __sync_synchronize();
}

/* ---- the file, from the UI's side ------------------------------------------ */

#define POOL_MAGIC 0x32505344u          /* "DSP2" */

static void pool_path(char *out, size_t n)
{
    char dir[240];
    sd_save_dir(dir, sizeof dir);
    snprintf(out, n, "%.240s/reserva.bin", dir);
}

/* Before the first worker starts: it sees the stock only once this is done. */
static void pool_load(void)
{
    char p[300];
    pool_path(p, sizeof p);
    FILE *f = fopen(p, "rb");
    if (!f) return;
    uint32_t h[2];
    uint8_t have[SD_GEN_SLOTS];
    uint32_t ymd = 0;
    if (fread(h, 4, 2, f) == 2 && h[0] == POOL_MAGIC && h[1] == sizeof GN.slot &&
        fread(GN.slot, sizeof GN.slot, 1, f) == 1 && fread(have, sizeof have, 1, f) == 1 &&
        fread(&ymd, 4, 1, f) == 1 && fread(&GN.daily, sizeof GN.daily, 1, f) == 1) {
        for (int i = 0; i < SD_GEN_SLOTS; i++)
            if (have[i] && GN.slot[i].n) GN.produced[i] = GN.taken[i] + 1;
        if (GN.daily.n) GN.daily_ymd = ymd;
    }
    fclose(f);
}

/* The full slots only, which the worker does not touch. The daily is copied
 * between two reads of its date, which the worker clears while it writes. */
static void pool_save(void)
{
    static const sd_packed_t none;
    char p[300], tmp[310];
    pool_path(p, sizeof p);
    snprintf(tmp, sizeof tmp, "%s.tmp", p);
    sd_packed_t *daily = (sd_packed_t *)malloc(sizeof(sd_packed_t));
    if (!daily) return;
    uint32_t ymd = GN.daily_ymd;
    barrier();
    *daily = GN.daily;
    barrier();
    if (GN.daily_ymd != ymd) ymd = 0;
    uint8_t have[SD_GEN_SLOTS];
    for (int i = 0; i < SD_GEN_SLOTS; i++) have[i] = GN.produced[i] != GN.taken[i];
    barrier();
    FILE *f = fopen(tmp, "wb");
    if (!f) {
        free(daily);
        return;
    }
    uint32_t h[2] = { POOL_MAGIC, sizeof GN.slot };
    bool ok = fwrite(h, 4, 2, f) == 2;
    for (int i = 0; ok && i < SD_GEN_SLOTS; i++)
        ok = fwrite(have[i] ? &GN.slot[i] : &none, sizeof none, 1, f) == 1;
    ok = ok && fwrite(have, sizeof have, 1, f) == 1 && fwrite(&ymd, 4, 1, f) == 1 &&
         fwrite(daily, sizeof *daily, 1, f) == 1;
    fclose(f);
    free(daily);
    if (ok) {
        remove(p);
        rename(tmp, p);
    } else {
        remove(tmp);
    }
}

/* ---- the worker ------------------------------------------------------------- */

/* Every poll of the engine comes through here, so this is also where the
 * one stop flag the engine sees is worked out: quitting, or the request
 * being made was replaced or given up, or (making stock) a request came.
 * The UI's hints run the same engine and land here too while a worker is
 * alive; for them it only means a millisecond's sleep now and then. */
static void yield_hook(void)
{
    if (aos_hal_worker_should_stop()) GN.quit = true;
    uint32_t sv = GN.serving;
    GN.gen_stop = GN.quit || (sv ? (GN.req_seq != sv || GN.cancel_seq == sv) : GN.interrupt);
    uint64_t now = aos_hal_uptime_ms();
    if (now - GN.last_yield >= 20) {
        aos_hal_worker_sleep(1);
        GN.last_yield = aos_hal_uptime_ms();
    }
}

static bool make(int mode, int level, uint32_t daily, sd_packed_t *out)
{
    volatile bool *stop = &GN.gen_stop;
    yield_hook();
    /* SD_SLOW=ms: the simulator makes boards in milliseconds; this makes
     * each one take that long, to see the waiting screen */
    const char *slow = getenv("SD_SLOW");
    for (int t = slow ? atoi(slow) : 0; t > 0 && !*stop; t -= 50) {
        aos_hal_worker_sleep(50);
        yield_hook();
    }
    sd_puzzle_t *p = (sd_puzzle_t *)malloc(sizeof(sd_puzzle_t));
    if (!p) return false;
    uint32_t seed = daily ? daily * 7919u + 17u : (GN.seed += 0x9E3779B9u) ^ (uint32_t)aos_hal_uptime_ms();
    uint32_t t0 = (uint32_t)aos_hal_uptime_ms();
    bool ok = sd_generate(sd_mode_variant(mode), level, seed, p, stop);
    if (ok) {
        sd_pack(p, out);
        /* the UI logs it: the log's formatting is stack this worker spares */
        GN.log_mode = mode;
        GN.log_level = level;
        GN.log_got = p->level;
        GN.log_tries = p->tries;
        GN.log_ms = (uint32_t)aos_hal_uptime_ms() - t0;
    }
    free(p);
    return ok && !*stop && !GN.quit;
}

static bool request_pending(void)
{
    return GN.req_seq != GN.done_seq && GN.req_seq != GN.cancel_seq;
}

static int empty_slot(void)
{
    for (int k = 0; k < SD_GEN_SLOTS; k++) {
        int i = FILL_ORDER[k];
        if (GN.produced[i] == GN.taken[i]) return i;
    }
    return -1;
}

static bool daily_pending(void)
{
    return GN.today && GN.today != GN.daily_ymd;
}

static void worker(void *arg)
{
    (void)arg;
    sd_core_yield = yield_hook;
    GN.last_yield = aos_hal_uptime_ms();
    sd_packed_t *out = (sd_packed_t *)malloc(sizeof(sd_packed_t));
    while (out && !GN.quit && !aos_hal_worker_should_stop()) {
        /* what the screen is waiting for comes first */
        uint32_t seq = GN.req_seq;
        if (seq != GN.done_seq && seq != GN.cancel_seq) {
            barrier();
            int rm = GN.req_mode, rl = GN.req_level;
            uint32_t rd = GN.req_daily;
            GN.serving = seq;
            bool ok = make(rm, rl, rd, out);
            GN.serving = 0;
            if (ok && GN.req_seq == seq) {
                GN.req_out = *out;
                barrier();
                GN.done_seq = seq;
            }
            if (ok && rd && rd != GN.daily_ymd) {
                GN.daily_ymd = 0;
                barrier();
                GN.daily = *out;
                barrier();
                GN.daily_ymd = rd;
            }
            if (ok) GN.made++;
            continue;
        }
        GN.interrupt = false;
        barrier();
        if (request_pending()) continue;

        /* today's challenge, ahead of time */
        if (daily_pending()) {
            uint32_t ymd = GN.today;
            int m, l;
            sd_daily_pick(ymd, (int)GN.today_wday, &m, &l);
            if (make(m, l, ymd, out)) {
                GN.daily_ymd = 0;
                barrier();
                GN.daily = *out;
                barrier();
                GN.daily_ymd = ymd;
                GN.made++;
            }
            continue;
        }

        /* the stock; with nothing left to make, the worker is done */
        int empty = empty_slot();
        if (empty < 0) break;
        int mode = 0, level = empty;
        while (mode < SD_M_DAILY && level >= SD_MODE_LEVELS[mode]) level -= SD_MODE_LEVELS[mode++];
        if (make(mode, level, 0, out)) {
            GN.slot[empty] = *out;
            barrier();
            GN.produced[empty]++;
            GN.made++;
        }
    }
    free(out);
    sd_core_yield = NULL;
    barrier();
    GN.running = false;
}

/* ---- the UI's side ------------------------------------------------------------ */

/* From the UI's timer: writes down what the worker made, collects a worker
 * that has returned, and starts one when there is something to make. */
void sd_gen_pump(void)
{
    if (!GN.loaded) {
        pool_load();
        GN.loaded = true;
    }
    uint32_t ymd;
    int wday;
    if (sd_today(&ymd, &wday)) {
        GN.today_wday = (uint32_t)wday;
        barrier();
        GN.today = ymd;
    }
    uint32_t made = GN.made;
    if (made != GN.seen || GN.taken_dirty) {
        if (made != GN.seen)
            aos_hal_log(SD_TAG, "board mode %d level %d (got %d) in %u ms, %d tries", GN.log_mode, GN.log_level,
                        GN.log_got, (unsigned)GN.log_ms, GN.log_tries);
        GN.seen = made;
        GN.taken_dirty = false;
        pool_save();
    }
    if (GN.started && !GN.running) {
        aos_hal_worker_stop();          /* it has returned: this only collects it */
        GN.started = false;
    }
    if (GN.started || GN.quit) return;
    if (!request_pending() && empty_slot() < 0 && !daily_pending()) return;
    if (!GN.seed) GN.seed = (uint32_t)aos_hal_uptime_ms() * 2654435761u + 1u;
    GN.running = true;
    GN.started = true;
    barrier();
    if (!aos_hal_worker_start_on("sd_gen", worker, NULL, WORKER_STACK, 0, 1)) {
        GN.running = false;
        GN.started = false;
        aos_hal_log(SD_TAG, "no generator worker");
    }
}

void sd_gen_start(void)
{
    GN.quit = false;
    sd_gen_pump();
}

void sd_gen_stop(void)
{
    GN.quit = true;
    if (GN.started) aos_hal_worker_stop();
    GN.started = false;
    GN.running = false;
    if (GN.made != GN.seen || GN.taken_dirty) {
        GN.seen = GN.made;
        GN.taken_dirty = false;
        pool_save();
    }
}

bool sd_gen_take(int mode, int level, uint32_t daily, sd_packed_t *out)
{
    if (daily) {
        if (GN.daily_ymd == daily) {
            barrier();
            *out = GN.daily;
            barrier();
            if (GN.daily_ymd == daily) return true;
        }
    } else if (mode < SD_M_DAILY && level < SD_MODE_LEVELS[mode]) {
        int s = slot_of(mode, level);
        if (GN.produced[s] != GN.taken[s]) {
            barrier();
            *out = GN.slot[s];
            barrier();
            GN.taken[s] = GN.produced[s];
            GN.taken_dirty = true;
            return true;
        }
    }
    GN.req_mode = mode;
    GN.req_level = level;
    GN.req_daily = daily;
    barrier();
    GN.req_seq++;
    GN.interrupt = true;
    return false;
}

bool sd_gen_poll(sd_packed_t *out)
{
    if (GN.req_seq != GN.done_seq) return false;
    barrier();
    *out = GN.req_out;
    return true;
}

void sd_gen_cancel(void)
{
    GN.cancel_seq = GN.req_seq;
}

int sd_gen_stocked(void)
{
    int k = 0;
    for (int i = 0; i < SD_GEN_SLOTS; i++)
        if (GN.produced[i] != GN.taken[i]) k++;
    return k;
}
