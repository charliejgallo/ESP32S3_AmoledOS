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
    volatile bool quit;         /* destroy: stop everything                 */
    volatile bool interrupt;    /* a request came: drop the stock's board   */
    volatile bool running;
    volatile uint32_t produced[SD_GEN_SLOTS];   /* worker */
    volatile uint32_t taken[SD_GEN_SLOTS];      /* UI     */
    sd_packed_t slot[SD_GEN_SLOTS];
    volatile uint32_t daily_ymd;                /* worker: the daily held   */
    sd_packed_t daily;
    /* the board asked for */
    volatile uint32_t req_seq;                  /* UI     */
    volatile uint32_t done_seq;                 /* worker */
    volatile int      req_mode, req_level;      /* UI, before req_seq      */
    volatile uint32_t req_daily;
    volatile uint32_t cancel_seq;               /* UI: the screen gave up  */
    volatile uint32_t serving;                  /* worker: the seq it makes, 0 stock */
    volatile bool     gen_stop;                 /* worker: what the engine polls */
    sd_packed_t req_out;
    uint32_t seed;
    bool loaded;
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

/* ---- the file ------------------------------------------------------------- */

#define POOL_MAGIC 0x32505344u          /* "DSP2" */

static void pool_path(char *out, size_t n)
{
    char dir[240];
    sd_save_dir(dir, sizeof dir);
    snprintf(out, n, "%.240s/reserva.bin", dir);
}

/* Called by the worker before it makes anything: the UI sees an empty
 * stock until then. */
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
        barrier();
        for (int i = 0; i < SD_GEN_SLOTS; i++)
            if (have[i] && GN.slot[i].n) GN.produced[i] = GN.taken[i] + 1;
        if (GN.daily.n) GN.daily_ymd = ymd;
    }
    fclose(f);
}

static void pool_save(void)
{
    char p[300], tmp[310];
    pool_path(p, sizeof p);
    snprintf(tmp, sizeof tmp, "%s.tmp", p);
    FILE *f = fopen(tmp, "wb");
    if (!f) return;
    uint32_t h[2] = { POOL_MAGIC, sizeof GN.slot };
    uint8_t have[SD_GEN_SLOTS];
    for (int i = 0; i < SD_GEN_SLOTS; i++) have[i] = GN.produced[i] != GN.taken[i];
    uint32_t ymd = GN.daily_ymd;
    bool ok = fwrite(h, 4, 2, f) == 2 && fwrite(GN.slot, sizeof GN.slot, 1, f) == 1 &&
              fwrite(have, sizeof have, 1, f) == 1 && fwrite(&ymd, 4, 1, f) == 1 &&
              fwrite(&GN.daily, sizeof GN.daily, 1, f) == 1;
    fclose(f);
    if (ok) {
        remove(p);
        rename(tmp, p);
    } else {
        remove(tmp);
    }
}

/* ---- the worker -------------------------------------------------------------- */

/* Every poll of the engine comes through here, so this is also where the
 * one stop flag the engine sees is worked out: quitting, or the request
 * being made was replaced or given up, or (making stock) a request came.
 * The UI's hints run the same engine and land here too; for them it only
 * means a millisecond's sleep now and then. */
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
        aos_hal_log(SD_TAG, "board mode %d level %d (got %d) in %u ms, %d tries", mode, level, p->level,
                    (unsigned)((uint32_t)aos_hal_uptime_ms() - t0), p->tries);
    }
    free(p);
    return ok && !*stop && !GN.quit;
}

static bool quitting(void)
{
    if (aos_hal_worker_should_stop()) GN.quit = true;
    return GN.quit;
}

static void worker(void *arg)
{
    (void)arg;
    sd_core_yield = yield_hook;
    GN.last_yield = aos_hal_uptime_ms();
    if (!GN.loaded) {
        pool_load();
        GN.loaded = true;
    }
    while (!quitting()) {
        /* what the screen is waiting for comes first */
        uint32_t seq = GN.req_seq;
        if (seq != GN.done_seq && seq != GN.cancel_seq) {
            barrier();
            int rm = GN.req_mode, rl = GN.req_level;
            uint32_t rd = GN.req_daily;
            sd_packed_t *out = (sd_packed_t *)malloc(sizeof(sd_packed_t));
            if (!out) {
                aos_hal_worker_sleep(50);
                continue;
            }
            GN.serving = seq;
            bool ok = make(rm, rl, rd, out);
            GN.serving = 0;
            if (ok && GN.req_seq == seq) {
                GN.req_out = *out;
                barrier();
                GN.done_seq = seq;
            }
            if (ok && rd && rd != GN.daily_ymd) {
                GN.daily = *out;
                barrier();
                GN.daily_ymd = rd;
                pool_save();
            }
            free(out);
            continue;
        }
        GN.interrupt = false;
        barrier();
        if (GN.req_seq != GN.done_seq && GN.req_seq != GN.cancel_seq) continue;

        /* today's challenge, ahead of time */
        uint32_t ymd;
        int wday;
        if (sd_today(&ymd, &wday) && ymd != GN.daily_ymd) {
            int m, l;
            sd_daily_pick(ymd, wday, &m, &l);
            sd_packed_t *out = (sd_packed_t *)malloc(sizeof(sd_packed_t));
            if (out && make(m, l, ymd, out)) {
                GN.daily_ymd = 0;
                barrier();
                GN.daily = *out;
                barrier();
                GN.daily_ymd = ymd;
                pool_save();
            }
            free(out);
            continue;
        }

        /* the stock */
        int empty = -1;
        for (int k = 0; k < SD_GEN_SLOTS; k++) {
            int i = FILL_ORDER[k];
            if (GN.produced[i] == GN.taken[i]) {
                empty = i;
                break;
            }
        }
        if (empty < 0) {
            aos_hal_worker_sleep(150);
            continue;
        }
        int mode = 0, level = empty;
        while (mode < SD_M_DAILY && level >= SD_MODE_LEVELS[mode]) level -= SD_MODE_LEVELS[mode++];
        sd_packed_t *out = (sd_packed_t *)malloc(sizeof(sd_packed_t));
        if (!out) {
            aos_hal_worker_sleep(50);
            continue;
        }
        if (make(mode, level, 0, out)) {
            GN.slot[empty] = *out;
            barrier();
            GN.produced[empty]++;
            pool_save();
        }
        free(out);
    }
    sd_core_yield = NULL;
    GN.running = false;
}

void sd_gen_start(void)
{
    if (GN.running) return;
    if (!GN.seed) GN.seed = (uint32_t)aos_hal_uptime_ms() * 2654435761u + 1u;
    GN.quit = false;
    GN.running = true;
    if (!aos_hal_worker_start_on("sd_gen", worker, NULL, 16 * 1024, 0, 1)) {
        GN.running = false;
        aos_hal_log(SD_TAG, "no generator worker");
    }
}

void sd_gen_stop(void)
{
    GN.quit = true;
    aos_hal_worker_stop();
    GN.running = false;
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
