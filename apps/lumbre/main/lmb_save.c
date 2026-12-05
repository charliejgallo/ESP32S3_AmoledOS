/*
 * LUMBRE - what is kept: ONE file, <data>/lumbre.sav, and no preferences
 *
 * The watch's NVS is nearly full, so nothing here goes to aos_hal_pref_*
 * (P4OS kept the camp in seven "lmb_*" keys). The file is:
 *
 *     header   magic "LUMB", version, sizeof(camp), sizeof(lmb_game_t)
 *     camp     embers to spend, heroes, upgrades, records, the daily best,
 *              the sound
 *     flag     1 if a run follows
 *     run      the whole lmb_game_t, as it is
 *
 * The camp is written at the front without touching the run behind it,
 * and the run behind the camp; both open the file "r+b" so neither has to
 * read the other first. The run is written when a floor begins and when
 * the app closes or hides; the flag goes to 0 when the run ends (death is
 * for good). A file of another version is ignored, as if there were none.
 */
#include "lmb.h"

#include "aos_hal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAGIC 0x424D554Cu   /* "LUMB" */

typedef struct {
    uint16_t shards;
    uint8_t unlocked, perk_hp, perk_em, perk_bag, best_depth, wins;
    uint16_t runs;
    uint8_t sound, pad;
    uint32_t daily_date, daily_best;
    uint32_t spare[6];
} camp_t;

#define OFF_CAMP 16
#define OFF_FLAG (OFF_CAMP + (long)sizeof(camp_t))
#define OFF_RUN  (OFF_FLAG + 4)

static bool s_no_save;      /* a development switch is on: nothing is written */

static void path_of(char *p, size_t n)
{
    const char *d = aos_hal_path_data();
    snprintf(p, n, "%.120s/lumbre.sav", d ? d : ".");
}

static void header(uint32_t h[4])
{
    h[0] = MAGIC;
    h[1] = LMB_SAVE_VER;
    h[2] = (uint32_t)sizeof(camp_t);
    h[3] = (uint32_t)sizeof(lmb_game_t);
}

/* The file open for writing in place, made fresh (with an empty camp and
 * no run) if it is missing or of another version. */
static FILE *open_rw(void)
{
    char path[160];
    path_of(path, sizeof path);
    FILE *f = fopen(path, "r+b");
    uint32_t want[4], h[4] = { 0 };
    header(want);
    if (f && (fread(h, sizeof h, 1, f) != 1 || memcmp(h, want, sizeof h) != 0)) {
        fclose(f);
        f = NULL;
    }
    if (f) return f;
    f = fopen(path, "w+b");
    if (!f) return NULL;
    camp_t c;
    memset(&c, 0, sizeof c);
    uint32_t flag = 0;
    fwrite(want, sizeof want, 1, f);
    fwrite(&c, sizeof c, 1, f);
    fwrite(&flag, sizeof flag, 1, f);
    fflush(f);
    return f;
}

static bool read_head(FILE *f)
{
    uint32_t want[4], h[4] = { 0 };
    header(want);
    return fread(h, sizeof h, 1, f) == 1 && memcmp(h, want, sizeof h) == 0;
}

bool lmb_save_run(lmb_app_t *a)
{
    if (s_no_save || !a->g || a->g->state || a->screen != SCR_GAME) return false;
    FILE *f = open_rw();
    if (!f) return false;
    uint32_t flag = 1;
    bool ok = fseek(f, OFF_RUN, SEEK_SET) == 0 && fwrite(a->g, sizeof(lmb_game_t), 1, f) == 1;
    if (ok) ok = fseek(f, OFF_FLAG, SEEK_SET) == 0 && fwrite(&flag, sizeof flag, 1, f) == 1;
    fclose(f);
    if (ok) a->have_run = true;
    return ok;
}

bool lmb_load_run(lmb_app_t *a)
{
    char path[160];
    path_of(path, sizeof path);
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    uint32_t flag = 0;
    bool ok = read_head(f) && fseek(f, OFF_FLAG, SEEK_SET) == 0 && fread(&flag, sizeof flag, 1, f) == 1 && flag == 1;
    if (ok) ok = fread(a->g, sizeof(lmb_game_t), 1, f) == 1;
    fclose(f);
    if (!ok) {
        a->have_run = false;
        return false;
    }
    lmb_game_t *g = a->g;
    g->ne = lmb_clampi(g->ne, 1, LMB_MAXENT);
    g->nfi = lmb_clampi(g->nfi, 0, LMB_MAXFI);
    g->w = (uint8_t)lmb_clampi(g->w, 1, LMB_MW);
    g->h = (uint8_t)lmb_clampi(g->h, 1, LMB_MH);
    g->cls = (uint8_t)(g->cls % CL_N);
    g->theme = (uint8_t)(g->theme % TH_N);
    return true;
}

void lmb_delete_run(void)
{
    if (s_no_save) return;
    FILE *f = open_rw();
    if (!f) return;
    uint32_t flag = 0;
    if (fseek(f, OFF_FLAG, SEEK_SET) == 0) fwrite(&flag, sizeof flag, 1, f);
    fclose(f);
}

void lmb_meta_load(lmb_app_t *a)
{
#ifdef AOS_SIM_BUILTIN
    /* the switches that fake a run or the camp must not leave it written */
    static const char *const DEV[] = { "LMB_CLASS", "LMB_DAILY", "LMB_SHARDS", "LMB_UNLOCK", "LMB_BOT", "LMB_DEPTH" };
    for (unsigned i = 0; i < sizeof DEV / sizeof DEV[0]; i++)
        if (getenv(DEV[i]) && getenv(DEV[i])[0]) s_no_save = true;
#endif
    a->shards = 0;
    a->unlocked = (1 << CL_GUARD) | (1 << CL_WITCH);
    a->perk_hp = a->perk_em = a->perk_bag = 0;
    a->best_depth = a->wins = 0;
    a->runs = 0;
    a->daily_date = a->daily_best = 0;
    a->sound = true;
    a->have_run = false;
    char path[160];
    path_of(path, sizeof path);
    FILE *f = fopen(path, "rb");
    if (!f) return;
    camp_t c;
    uint32_t flag = 0;
    if (read_head(f) && fread(&c, sizeof c, 1, f) == 1) {
        a->shards = (uint16_t)lmb_clampi(c.shards, 0, 60000);
        a->unlocked = (uint8_t)((c.unlocked & 0x0F) | (1 << CL_GUARD) | (1 << CL_WITCH));
        a->perk_hp = (uint8_t)lmb_clampi(c.perk_hp, 0, 3);
        a->perk_em = (uint8_t)lmb_clampi(c.perk_em, 0, 3);
        a->perk_bag = (uint8_t)lmb_clampi(c.perk_bag, 0, 3);
        a->best_depth = (uint8_t)lmb_clampi(c.best_depth, 0, LMB_FLOORS);
        a->wins = c.wins;
        a->runs = c.runs;
        a->daily_date = c.daily_date;
        a->daily_best = c.daily_best;
        a->sound = c.sound != 2;          /* 0 (a fresh file) and 1 are on */
        if (fread(&flag, sizeof flag, 1, f) == 1) a->have_run = flag == 1;
    }
    fclose(f);
}

void lmb_meta_save(lmb_app_t *a)
{
    if (s_no_save) return;
    FILE *f = open_rw();
    if (!f) return;
    camp_t c;
    memset(&c, 0, sizeof c);
    c.shards = a->shards;
    c.unlocked = a->unlocked;
    c.perk_hp = a->perk_hp;
    c.perk_em = a->perk_em;
    c.perk_bag = a->perk_bag;
    c.best_depth = a->best_depth;
    c.wins = a->wins;
    c.runs = a->runs;
    c.sound = a->sound ? 1 : 2;
    c.daily_date = a->daily_date;
    c.daily_best = a->daily_best;
    if (fseek(f, OFF_CAMP, SEEK_SET) == 0) fwrite(&c, sizeof c, 1, f);
    fclose(f);
}
