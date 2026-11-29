/*
 * SOLITARIO - the app
 *
 * Four solitaires that fit the watch with cards you can read: TriPeaks,
 * Golf, FreeCell and Pyramid, ported from P4OS's solitario (its rules, its
 * solver and its solved deals) and drawn again for 368 x 448. The files are
 * listed in sl_app.h; this one has the app's life, the frame, the touch, the
 * flow of a hand and what is kept.
 *
 * Touch: a card that can be picked up rises (and grows) under the finger;
 * dragged, it follows it and the places it may land are ringed; let go
 * anywhere else and it springs back. A tap sends it to its best place, and a
 * second tap on the same card within 0.4 s sends it home. In Pyramid a tap
 * pairs a card at once when there is only one card it can go with, and
 * otherwise holds it up until the second one is tapped.
 */
#include "aos_app.h"
#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_ui.h"

#include "sl_app.h"
#include "sl_seeds.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#define DRAG_START   9          /* px before a press becomes a drag         */
#define DOUBLE_MS    420
#define SEARCH_MS    1500       /* how long to look for a fresh solved deal */
#define DEAL_BUDGET  40000      /* states the solver may visit per deal     */
#define HINT_BUDGET  15000
#define SAVE_MS      15000

#define DATA_MAGIC   0x534C4431u     /* "SLD1" */
#define SAVE_MAGIC   0x534C4731u     /* "SLG1" */

static bool s_no_save;          /* development switches: keep prefs alone  */

/* --- small things --------------------------------------------------------------------- */

void sl_beep(sl_app_t *a, int kind)
{
    if (!a->set.sound) {
        return;
    }
    switch (kind) {
    case 0: aos_hal_beep(2600, 6); break;           /* a card down          */
    case 1: aos_hal_beep(1568, 25); break;          /* home                 */
    case 2:                                          /* won                  */
        aos_hal_beep(1047, 80);
        aos_hal_beep(1319, 80);
        aos_hal_beep(1568, 80);
        aos_hal_beep(2093, 200);
        break;
    default: aos_hal_beep(330, 50); break;           /* no                   */
    }
}

static uint32_t new_seed(sl_app_t *a)
{
    uint32_t s = (uint32_t)aos_hal_uptime_ms() * 2654435761u ^ (++a->seq * 0x9E3779B9u);
    sl_rand(&s);
    return s ? s : 1;
}

static sl_opts_t opts_now(const sl_app_t *a)
{
    sl_opts_t o = { a->set.scoring, a->set.limited != 0 };
    return o;
}

/* --- what is kept ------------------------------------------------------------------------ */

static int pref(const char *k, int def)
{
    int32_t v;
    return aos_hal_pref_get_i32(k, &v) ? (int)v : def;
}

static void set_load(sl_set_t *s)
{
    s->mode = (uint8_t)pref("sol_mode", SL_M_TRIPEAKS);
    s->scoring = (uint8_t)pref("sol_score", SL_SC_STANDARD);
    s->limited = (uint8_t)pref("sol_limit", 1);
    s->solvable = (uint8_t)pref("sol_solv", 1);
    s->sound = (uint8_t)pref("sol_sound", 1);
    if (s->mode >= SL_NMODES) s->mode = SL_M_TRIPEAKS;
    if (s->scoring >= SL_NSCORING) s->scoring = SL_SC_STANDARD;
}

void sl_set_save(const sl_set_t *s)
{
    if (s_no_save) {
        return;
    }
    aos_hal_pref_set_i32("sol_mode", s->mode);
    aos_hal_pref_set_i32("sol_score", s->scoring);
    aos_hal_pref_set_i32("sol_limit", s->limited);
    aos_hal_pref_set_i32("sol_solv", s->solvable);
    aos_hal_pref_set_i32("sol_sound", s->sound);
}

static void path(char *out, size_t n, const char *name)
{
    snprintf(out, n, "%s/%s", aos_hal_path_data(), name);
}

static void data_load(sl_app_t *a)
{
    memset(&a->data, 0, sizeof a->data);
    char p[160];
    path(p, sizeof p, "solitario.dat");
    FILE *f = fopen(p, "rb");
    if (!f) {
        return;
    }
    uint32_t hdr[2] = { 0 };
    if (fread(hdr, sizeof hdr, 1, f) == 1 && hdr[0] == DATA_MAGIC && hdr[1] == sizeof(sl_data_t)) {
        sl_data_t d;
        if (fread(&d, sizeof d, 1, f) == 1) {
            a->data = d;
        }
    }
    fclose(f);
}

static void data_save(sl_app_t *a)
{
    if (s_no_save) {
        return;
    }
    char p[160], t[168];
    mkdir(aos_hal_path_data(), 0777);
    path(p, sizeof p, "solitario.dat");
    snprintf(t, sizeof t, "%s.tmp", p);
    FILE *f = fopen(t, "wb");
    if (!f) {
        return;
    }
    uint32_t hdr[2] = { DATA_MAGIC, sizeof(sl_data_t) };
    bool ok = fwrite(hdr, sizeof hdr, 1, f) == 1 && fwrite(&a->data, sizeof a->data, 1, f) == 1;
    fclose(f);
    if (ok) {
        remove(p);
        rename(t, p);
    }
}

/* The hand in progress: which game, which deal, and every move, which
 * replayed give back the hand and its undo. */
typedef struct {
    uint32_t magic;
    uint8_t  mode, scoring, limited, daily;
    uint32_t seed, day, elapsed;
    uint8_t  started, used_help, pad[2];
    uint32_t nmoves;
} save_hdr_t;

static void hand_forget(void)
{
    if (s_no_save) {
        return;
    }
    char p[160];
    path(p, sizeof p, "solitario_mano.dat");
    remove(p);
}

static void hand_save(sl_app_t *a)
{
    a->dirty_save = false;
    a->save_ms = 0;
    if (s_no_save) {
        return;
    }
    if (a->finished || !a->started || sl_won(&a->g)) {
        hand_forget();
        return;
    }
    char p[160];
    mkdir(aos_hal_path_data(), 0777);
    path(p, sizeof p, "solitario_mano.dat");
    FILE *f = fopen(p, "wb");
    if (!f) {
        return;
    }
    save_hdr_t h = { SAVE_MAGIC, a->g.mode, a->g.scoring, a->g.passes_max >= 0, a->daily,
                     a->g.seed, a->daily_day, a->elapsed_ms, a->started, a->used_help, { 0, 0 },
                     a->g.nrecs };
    bool ok = fwrite(&h, sizeof h, 1, f) == 1;
    for (uint32_t i = 0; ok && i < a->g.nrecs; i++) {
        ok = fwrite(&a->g.recs[i].mv, sizeof(sl_move_t), 1, f) == 1;
    }
    fclose(f);
}

static bool hand_load(sl_app_t *a)
{
    char p[160];
    path(p, sizeof p, "solitario_mano.dat");
    FILE *f = fopen(p, "rb");
    if (!f) {
        return false;
    }
    save_hdr_t h;
    bool ok = fread(&h, sizeof h, 1, f) == 1 && h.magic == SAVE_MAGIC && h.mode < SL_NMODES &&
              h.nmoves < 5000;
    if (ok) {
        sl_opts_t o = { h.scoring, h.limited != 0 };
        sl_new(&a->g, h.mode, h.seed, &o);
        for (uint32_t i = 0; ok && i < h.nmoves; i++) {
            sl_move_t m;
            ok = fread(&m, sizeof m, 1, f) == 1 && sl_legal(&a->g, &m);
            if (ok) sl_apply(&a->g, &m);
        }
        a->daily = h.daily != 0;
        a->daily_day = h.day;
        a->elapsed_ms = h.elapsed;
        a->started = h.started != 0;
        a->used_help = h.used_help != 0;
        a->finished = false;
    }
    fclose(f);
    if (!ok) {
        remove(p);
    }
    return ok;
}

/* --- statistics ----------------------------------------------------------------------- */

static void count_won(sl_app_t *a)
{
    sl_game_t *g = &a->g;
    sl_stat_t *s = &a->data.st[g->mode];
    uint32_t secs = a->elapsed_ms / 1000;
    s->played++;
    s->won++;
    s->streak++;
    if (s->streak > s->best_streak) s->best_streak = s->streak;
    if (!s->best_time || secs < s->best_time) s->best_time = secs;
    s->total_time += secs;
    if (g->scoring != SL_SC_NONE) {
        if (!s->has_score || g->score > s->best_score) s->best_score = g->score;
        s->has_score = 1;
    }
    if (a->daily) {
        a->data.daily_won = a->daily_day;
    }
    a->finished = true;
    data_save(a);
    hand_forget();
}

/* A hand left unfinished (another dealt over it): it counts as lost. */
static void count_lost(sl_app_t *a)
{
    if (!a->started || a->finished) {
        return;
    }
    sl_stat_t *s = &a->data.st[a->g.mode];
    s->played++;
    s->streak = 0;
    s->total_time += a->elapsed_ms / 1000;
    a->finished = true;
    data_save(a);
}

/* --- the day's hand ----------------------------------------------------------------------- */

uint32_t sl_today(void)
{
    if (!aos_hal_time_is_valid()) {
        return 0;
    }
    struct tm t;
    aos_hal_time_now(&t);
    return (uint32_t)((t.tm_year + 1900) * 10000 + (t.tm_mon + 1) * 100 + t.tm_mday);
}

/* days since 2000, from yyyymmdd */
static uint32_t day_number(uint32_t day)
{
    int y = (int)(day / 10000), m = (int)(day / 100 % 100), d = (int)(day % 100);
    if (m < 3) {
        y--;
        m += 12;
    }
    return (uint32_t)(365 * y + y / 4 - y / 100 + y / 400 + (153 * (m - 3) + 2) / 5 + d - 730426);
}

/* The same deal for everyone that day: a walk through the solved table. */
static uint32_t daily_seed(uint32_t day, int mode)
{
    uint32_t n = sl_seed_n[mode];
    uint32_t k = day_number(day) * 2654435761u;
    return sl_seed_tab[mode][(k >> 7) % n];
}

/* --- the flow of a hand ------------------------------------------------------------------------ */

static void clear_hint(sl_app_t *a)
{
    a->hint_ms = 0;
    sl_view_rings(a, -1, -1, -1, -1, 0);
}

static void deal(sl_app_t *a, int mode, uint32_t seed)
{
    sl_opts_t o = opts_now(a);
    sl_new(&a->g, mode, seed, &o);
    a->elapsed_ms = 0;
    a->started = false;
    a->finished = false;
    a->used_help = false;
    a->autoplay = false;
    a->winning = false;
    a->sel_pile = -1;
    a->last_tap_card = -1;
    a->hint_ms = 0;
    a->dirty_save = false;
    a->stuck_seen = false;
    sl_view_set_mode(a);
    sl_view_deal(a);
    sl_beep(a, 0);
    sl_ui_refresh(a);
    hand_forget();
    aos_hal_log(SL_TAG, "dealt %s, seed 0x%08x", sl_mode_name[mode], (unsigned)seed);
}

static void search_start(sl_app_t *a)
{
    a->deal_seed = new_seed(a);
    sl_game_t *probe = (sl_game_t *)malloc(sizeof(sl_game_t));      /* PSRAM: 2.5 KB */
    if (!probe) {
        return;
    }
    memset(probe, 0, sizeof *probe);
    sl_opts_t o = opts_now(a);
    sl_new(probe, a->deal_mode, a->deal_seed, &o);
    sl_solver_start(a->solver, probe, DEAL_BUDGET);
    sl_free(probe);
    free(probe);
}

void sl_new_hand(sl_app_t *a, int mode, bool daily)
{
    if (a->dealing) {
        return;
    }
    sl_ui_panel(a, SL_PANEL_NONE);
    count_lost(a);
    a->winning = false;
    if (mode != a->set.mode) {
        a->set.mode = (uint8_t)mode;
        sl_set_save(&a->set);
    }
    a->daily = false;
    a->daily_day = 0;
    if (daily) {
        uint32_t day = sl_today();
        if (!day) {
            sl_ui_toast(a, _("El reloj no tiene la fecha."), 2000);
            day = 20260101;
        }
        deal(a, mode, daily_seed(day, mode));
        a->daily = true;
        a->daily_day = day;
        sl_ui_refresh(a);
        return;
    }
    if (a->set.solvable && a->solver) {
        /* look for a deal with a solution while the old cards gather */
        a->dealing = true;
        a->deal_mode = mode;
        a->deal_t = 0;
        a->deal_tries = 0;
        search_start(a);
        if (mode == a->g.mode) {
            sl_view_gather(a);
        }
        sl_ui_toast(a, _("Barajando..."), 30000);
        sl_ui_refresh(a);
        return;
    }
    deal(a, mode, new_seed(a));
}

static void deal_step(sl_app_t *a, int dt)
{
    a->deal_t += (uint32_t)dt;
    uint64_t t0 = aos_hal_uptime_ms();
    sl_solve_res_t r = SL_SOLVE_RUNNING;
    while (r == SL_SOLVE_RUNNING && aos_hal_uptime_ms() - t0 < 12) {
        r = sl_solver_run(a->solver, 300);
    }
    if (r == SL_SOLVE_RUNNING) {
        return;
    }
    if (r == SL_SOLVE_SOLVED) {
        if (a->v.busy && a->deal_t < 2000) {
            return;                     /* let the cards finish gathering */
        }
        a->dealing = false;
        sl_ui_toast(a, "", 0);
        aos_hal_log(SL_TAG, "a deal with a solution after %d tries, %u ms", a->deal_tries + 1,
                    (unsigned)a->deal_t);
        deal(a, a->deal_mode, a->deal_seed);
        return;
    }
    a->deal_tries++;
    if (a->deal_t > SEARCH_MS) {
        /* no time to look further: one the bench already solved */
        a->dealing = false;
        sl_ui_toast(a, "", 0);
        uint32_t n = sl_seed_n[a->deal_mode];
        uint32_t seed = sl_seed_tab[a->deal_mode][new_seed(a) % n];
        aos_hal_log(SL_TAG, "a deal from the table after %d tries", a->deal_tries);
        deal(a, a->deal_mode, seed);
        return;
    }
    search_start(a);
}

void sl_restart_hand(sl_app_t *a)
{
    if (a->dealing) {
        return;
    }
    sl_ui_panel(a, SL_PANEL_NONE);
    count_lost(a);
    bool daily = a->daily;
    uint32_t day = a->daily_day;
    deal(a, a->g.mode, a->g.seed);
    a->daily = daily;
    a->daily_day = day;
    sl_ui_refresh(a);
}

static bool input_blocked(const sl_app_t *a)
{
    return a->panel != SL_PANEL_NONE || a->dealing || a->autoplay || a->closing || a->winning;
}

/* A move of the player's (or the finish's): played, and the cards fly. */
static void play(sl_app_t *a, const sl_move_t *m)
{
    sl_game_t *g = &a->g;
    int to_type = m->kind == SL_MV_MOVE ? g->ptype[m->to] : -1;
    sl_apply(g, m);
    a->sel_pile = -1;
    a->started = true;
    a->dirty_save = true;
    if (a->hint_ms) {
        clear_hint(a);
    }
    int stagger = m->kind == SL_MV_REDEAL ? 14 : 45;
    sl_view_sync(a, m->kind == SL_MV_REDEAL ? 200 : 250, stagger);
    /* a card going home rings when it lands (sl_view_tick); the rest
     * click as they leave */
    if (m->kind == SL_MV_DRAW || m->kind == SL_MV_REDEAL || to_type == SL_P_TABLEAU || to_type == SL_P_CELL) {
        sl_beep(a, 0);
    }
    a->stuck_seen = false;
    sl_ui_refresh(a);
}

void sl_do_undo(sl_app_t *a)
{
    if (input_blocked(a) || a->finished) {
        return;
    }
    if (!sl_undo(&a->g)) {
        return;
    }
    a->sel_pile = -1;
    a->used_help = true;
    a->dirty_save = true;
    a->stuck_seen = false;
    clear_hint(a);
    sl_view_sync(a, 230, 30);
    sl_ui_refresh(a);
}

static void show_hint(sl_app_t *a, const sl_move_t *m)
{
    sl_game_t *g = &a->g;
    int from = m->from, idx = -1, to = -1, to2 = -1;
    if (m->kind == SL_MV_MOVE) {
        idx = g->pn[from] - m->n;
        to = m->to;
    } else if (m->kind == SL_MV_PAIR) {
        to = m->to == 255 ? -1 : m->to;
    } else {
        from = g->stock;                /* the deck: tap it */
    }
    sl_view_rings(a, from, idx, to, to2, 0);
    a->hint_ms = 4000;
}

void sl_do_hint(sl_app_t *a)
{
    if (input_blocked(a) || a->finished || a->hinting) {
        return;
    }
    a->used_help = true;
    if (a->solver) {
        sl_solver_start(a->solver, &a->g, HINT_BUDGET);
        a->hinting = true;
        sl_ui_refresh(a);
        return;
    }
    sl_move_t m;
    if (sl_hint_quick(&a->g, &m)) {
        show_hint(a, &m);
    }
}

static void hint_step(sl_app_t *a)
{
    uint64_t t0 = aos_hal_uptime_ms();
    sl_solve_res_t r = SL_SOLVE_RUNNING;
    while (r == SL_SOLVE_RUNNING && aos_hal_uptime_ms() - t0 < 10) {
        r = sl_solver_run(a->solver, 300);
    }
    if (r == SL_SOLVE_RUNNING) {
        return;
    }
    a->hinting = false;
    sl_move_t m;
    const sl_move_t *pth;
    bool ok;
    if (r == SL_SOLVE_SOLVED && sl_solver_path(a->solver, &pth) > 0) {
        m = pth[0];
        ok = true;
    } else {
        ok = sl_hint_quick(&a->g, &m);
    }
    sl_ui_refresh(a);
    if (!ok) {
        sl_ui_toast(a, _("No hay jugadas."), 1800);
        return;
    }
    if (r == SL_SOLVE_FAILED) {
        sl_ui_toast(a, _("Esta mano ya no tiene solución."), 2200);
    }
    show_hint(a, &m);
}

/* --- the end of a hand ------------------------------------------------------------------- */

static void win_start(sl_app_t *a)
{
    sl_game_t *g = &a->g;
    a->winning = true;
    a->bnc_n = 0;
    a->bnc_next = 0;
    a->bnc_wait = 400;
    for (int i = 0; i < 4; i++) {
        a->bnc[i].card = -1;
    }
    /* what flies: the home piles, the top card first */
    if (g->mode == SL_M_FREECELL) {
        for (int k = 12; k >= 0; k--) {
            for (int f = 0; f < g->nfound; f++) {
                int p = g->found0 + f;
                if (g->pn[p] > k) a->bnc_order[a->bnc_n++] = (int8_t)g->pc[p][k];
            }
        }
    } else {
        int p = g->mode == SL_M_PYRAMID ? g->discard : g->waste;
        for (int i = g->pn[p] - 1; i >= 0 && a->bnc_n < SL_MAXCARDS; i--) {
            a->bnc_order[a->bnc_n++] = (int8_t)g->pc[p][i];
        }
    }
    sl_beep(a, 2);
    sl_ui_refresh(a);
}

static void win_stop(sl_app_t *a)
{
    a->winning = false;
    sl_ui_panel(a, SL_PANEL_WON);
}

static void win_step(sl_app_t *a, int dt)
{
    sl_view_t *v = &a->v;
    float ft = (float)dt / 1000.f;
    bool any = false;
    for (int i = 0; i < 4; i++) {
        sl_bounce_t *b = &a->bnc[i];
        if (b->card < 0) {
            continue;
        }
        any = true;
        b->vy += 1500.f * ft;
        b->x += b->vx * ft;
        b->y += b->vy * ft;
        float floor_y = (float)(362 - v->z.h);     /* on the buttons' row */
        if (b->y > floor_y) {
            b->y = floor_y;
            b->vy = -b->vy * 0.72f;
        }
        if (b->x < (float)-v->z.w - 8 || b->x > (float)SL_SCREEN_W + 8) {
            b->card = -1;
            continue;
        }
        sl_view_bounce_stamp(a, b->card, (int)b->x, (int)b->y);
    }
    a->bnc_wait -= dt;
    if (a->bnc_wait <= 0 && a->bnc_next < a->bnc_n) {
        for (int i = 0; i < 4; i++) {
            if (a->bnc[i].card >= 0) {
                continue;
            }
            int c = a->bnc_order[a->bnc_next++];
            sl_cv_t *cv = &v->c[c];
            sl_bounce_t *b = &a->bnc[i];
            b->card = (int8_t)c;
            b->x = cv->x;
            b->y = cv->y;
            uint32_t r = new_seed(a);
            b->vx = (float)((int)(r % 220) + 90) * ((r >> 9) & 1 ? 1.f : -1.f);
            b->vy = -(float)((int)((r >> 12) % 380) + 120);
            cv->gone = true;
            sl_view_repaint_all(a);     /* the card below shows */
            sl_view_flush(a);
            any = true;
            break;
        }
        a->bnc_wait = 260;
    }
    if (!any && a->bnc_next >= a->bnc_n) {
        win_stop(a);
    }
}

/* After the cards of a move have landed: won, finishing, or stuck. */
static void check_end(sl_app_t *a)
{
    sl_game_t *g = &a->g;
    if (a->finished || a->dealing || a->winning || !a->started) {
        return;
    }
    if (sl_won(g)) {
        a->autoplay = false;
        count_won(a);
        win_start(a);
        return;
    }
    if (!a->autoplay && sl_can_autocomplete(g)) {
        a->autoplay = true;
        a->auto_wait = 120;
        return;
    }
    if (sl_stuck(g) && a->panel == SL_PANEL_NONE && !a->stuck_seen) {
        a->stuck_seen = true;           /* once: "Mirar" closes it for good */
        sl_beep(a, 3);
        sl_ui_panel(a, SL_PANEL_STUCK);
    }
}

/* --- touch ------------------------------------------------------------------------------ */

static void touch_point(sl_app_t *a, int *x, int *y)
{
    lv_point_t p;
    lv_indev_t *in = lv_indev_active();
    if (!in) {
        *x = a->px;
        *y = a->py;
        return;
    }
    lv_indev_get_point(in, &p);
    lv_area_t c;
    lv_obj_get_coords(a->root, &c);
    *x = p.x - c.x1;
    *y = p.y - c.y1;
}

static void pyramid_tap(sl_app_t *a, int p, int idx)
{
    sl_game_t *g = &a->g;
    sl_move_t m;
    if (idx < 0 || !sl_can_pick(g, p, idx)) {
        sl_view_shake(a, p, idx);
        sl_beep(a, 3);
        a->sel_pile = -1;
        sl_view_sync(a, 160, 0);
        return;
    }
    int c = g->pc[p][idx];
    if (g->rank[c] == 12) {
        if (sl_drop_move(g, p, idx, g->discard, &m)) play(a, &m);
        return;
    }
    if (a->sel_pile >= 0 && a->sel_pile != p) {
        int si = g->pn[a->sel_pile] - 1;
        if (si >= 0 && sl_drop_move(g, a->sel_pile, si, p, &m)) {
            play(a, &m);
            return;
        }
    }
    if (a->sel_pile == p) {
        a->sel_pile = -1;               /* tapped again: put it down */
        sl_view_sync(a, 160, 0);
        return;
    }
    int n = 0;
    sl_move_t one = { 0 };
    for (int q = 0; q < g->npiles; q++) {
        if (sl_drop_move(g, p, idx, q, &m)) {
            one = m;
            n++;
        }
    }
    if (n == 1) {
        play(a, &one);
        return;
    }
    /* none, or a choice: hold it up and wait for the second card */
    a->sel_pile = p;
    sl_view_sync(a, 160, 0);
    sl_view_lift(a, p, idx, true);
    if (!n) {
        sl_beep(a, 3);
    }
}

static void tap(sl_app_t *a, int p, int idx)
{
    sl_game_t *g = &a->g;
    sl_move_t m;
    if (p == g->stock) {
        a->sel_pile = -1;
        if (sl_stock_move(g, &m)) {
            play(a, &m);
        } else {
            sl_view_sync(a, 160, 0);
            sl_beep(a, 3);
        }
        return;
    }
    if (g->mode == SL_M_PYRAMID) {
        pyramid_tap(a, p, idx);
        return;
    }
    if (idx < 0) {
        sl_view_sync(a, 160, 0);
        return;
    }
    int c = g->pc[p][idx];
    uint64_t now = aos_hal_uptime_ms();
    bool twice = c == a->last_tap_card && now - a->last_tap_ms < DOUBLE_MS;
    a->last_tap_card = c;
    a->last_tap_ms = now;
    if ((twice && sl_tap_move(g, p, idx, true, &m)) || sl_tap_move(g, p, idx, false, &m)) {
        play(a, &m);
        return;
    }
    sl_view_sync(a, 160, 0);
    sl_view_shake(a, p, idx);
    sl_beep(a, 3);
}

static void press_cb(lv_event_t *e)
{
    sl_app_t *a = (sl_app_t *)lv_event_get_user_data(e);
    if (!a || a->closing) {
        return;
    }
    lv_event_code_t code = lv_event_get_code(e);
    int x, y;
    touch_point(a, &x, &y);
    a->px = x;
    a->py = y;
    sl_game_t *g = &a->g;

    if (code == LV_EVENT_PRESSED) {
        if (a->winning) {
            win_stop(a);
            return;
        }
        if (input_blocked(a)) {
            return;
        }
        a->pressed = true;
        a->dragging = false;
        a->lifted = false;
        a->press_x = x;
        a->press_y = y;
        a->pick_pile = -1;
        a->pick_idx = -1;
        int p, i;
        if (!sl_view_hit(a, x, y, &p, &i)) {
            return;
        }
        a->pick_pile = p;
        a->pick_idx = i;
        if (i >= 0 && sl_can_pick(g, p, i)) {
            int c = g->pc[p][i];
            a->grab_dx = x - (int)a->v.c[c].x;
            a->grab_dy = y - (int)a->v.c[c].y;
            if (!a->v.c[c].lift) {
                sl_view_lift(a, p, i, true);
            }
            a->lifted = true;
        }
        return;
    }
    if (!a->pressed) {
        return;
    }
    if (code == LV_EVENT_PRESSING) {
        if (!a->lifted) {
            return;
        }
        int dx = x - a->press_x, dy = y - a->press_y;
        if (!a->dragging && dx * dx + dy * dy > DRAG_START * DRAG_START) {
            a->dragging = true;
            uint32_t t = 0;
            for (int q = 0; q < g->npiles; q++) {
                if (sl_drop_move(g, a->pick_pile, a->pick_idx, q, NULL)) {
                    t |= 1u << q;
                }
            }
            if (a->hint_ms) {
                a->hint_ms = 0;
            }
            sl_view_rings(a, -1, -1, -1, -1, t);
        }
        if (a->dragging) {
            sl_view_drag(a, x - a->grab_dx, y - a->grab_dy - 4);
        }
        return;
    }
    /* released, or lost */
    a->pressed = false;
    if (a->dragging) {
        a->dragging = false;
        int to = code == LV_EVENT_RELEASED ? sl_view_drop_pile(a, x, y) : -1;
        sl_view_rings(a, -1, -1, -1, -1, 0);
        sl_move_t m;
        if (to >= 0 && sl_drop_move(g, a->pick_pile, a->pick_idx, to, &m)) {
            play(a, &m);
        } else {
            a->sel_pile = -1;
            sl_view_sync(a, 220, 0);    /* back where it was */
            sl_beep(a, 3);
        }
        return;
    }
    if (code != LV_EVENT_RELEASED || a->pick_pile < 0) {
        sl_view_sync(a, 160, 0);
        return;
    }
    tap(a, a->pick_pile, a->pick_idx);
}

/* --- the frame ------------------------------------------------------------------------------- */

static void frame(lv_timer_t *timer)
{
    sl_app_t *a = (sl_app_t *)lv_timer_get_user_data(timer);
    if (a->closing) {
        return;
    }
    if (a->want_exit) {
        a->want_exit = false;
        a->leaving = true;
        hand_save(a);
        /* aos_ui_back() destroys the app: after this 'a' no longer exists */
        aos_ui_back();
        return;
    }
    uint64_t now = aos_hal_uptime_ms();
    int dt = (int)(uint32_t)(now - a->prev_ms);
    a->prev_ms = now;
    if (dt < 0 || dt > 100) {
        dt = FRAME_MS;
    }

    if (a->started && !a->finished && a->panel == SL_PANEL_NONE && !a->dealing) {
        a->elapsed_ms += (uint32_t)dt;
    }
    if (a->dealing) {
        deal_step(a, dt);
    } else if (a->hinting) {
        hint_step(a);
    }
    if (a->winning) {
        win_step(a, dt);
    }

    sl_view_tick(a, dt);
    if (a->v.landed_home) {
        sl_beep(a, 1);
    }
    sl_ui_tick(a, dt);

    if (a->hint_ms > 0) {
        a->hint_ms -= dt;
        if (a->hint_ms <= 0) {
            clear_hint(a);
        }
    }

    if (a->autoplay && !a->dealing) {
        a->auto_wait -= dt;
        if (a->auto_wait <= 0) {
            sl_move_t m;
            if (sl_auto_step(&a->g, &m)) {
                play(a, &m);
                a->auto_wait = 90;
            } else {
                a->autoplay = false;
            }
        }
    }
    if (!a->v.busy && !a->pressed) {
        check_end(a);
    }

    /* the hand is written now and then, and on the way out */
    if (a->dirty_save) {
        a->save_ms += (uint32_t)dt;
        if (a->save_ms > SAVE_MS) {
            hand_save(a);
        }
    }

    static uint32_t ui_ms;
    ui_ms += (uint32_t)dt;
    if (ui_ms >= 250) {
        ui_ms = 0;
        sl_ui_refresh(a);
    }
}

/* --- back ------------------------------------------------------------------------------- */

static bool app_back(aos_app_t *self, void *inst)
{
    (void)self;
    sl_app_t *a = (sl_app_t *)inst;
    /* 'leaving': Exit goes through aos_ui_back(), which asks us first */
    if (!a || a->leaving) {
        return false;
    }
    if (a->panel == SL_PANEL_MENU) {
        hand_save(a);
        return false;                   /* from the menu, back leaves */
    }
    if (a->winning) {
        win_stop(a);
        return true;
    }
    sl_ui_panel(a, SL_PANEL_MENU);
    return true;
}

/* --- life ------------------------------------------------------------------------------- */

static void *solitario_create(aos_app_t *self, lv_obj_t *root)
{
    (void)self;
    sl_app_t *a = (sl_app_t *)malloc(sizeof(sl_app_t));     /* ~15 KB: PSRAM */
    if (!a) {
        return NULL;
    }
    memset(a, 0, sizeof *a);
    uint32_t heap_int = 0, heap_psram = 0;
    aos_hal_heap_info(&heap_int, &heap_psram);
    aos_hal_log(SL_TAG, "opening | internal %u B, psram %u B", (unsigned)heap_int, (unsigned)heap_psram);
    uint64_t t0 = aos_hal_uptime_ms();

    a->root = root;
    a->prev_ms = aos_hal_uptime_ms();
    a->sel_pile = -1;
    a->last_tap_card = -1;
    a->pick_pile = -1;
    a->seq = (uint32_t)aos_hal_uptime_ms();

#ifdef AOS_SIM_BUILTIN
    for (const char *const *k = (const char *const[]){ "SL_MODE", "SL_SEED", "SL_PLAY", "SL_WIN",
                                                       "SL_PANEL", "SL_HINT", "SL_SEL", NULL };
         *k; k++) {
        const char *env = getenv(*k);
        if (env && env[0]) {
            s_no_save = true;           /* prefs.txt is the same for every session */
        }
    }
#endif

    set_load(&a->set);
    data_load(a);

    lv_obj_set_style_bg_color(root, lv_color_hex(0x0A3520), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_GESTURE_BUBBLE);

    if (!sl_view_init(a)) {
        aos_hal_log(SL_TAG, "out of memory for the table");
        sl_view_free(a);
        free(a);
        return NULL;
    }
    a->solver = sl_solver_new(16, 600);         /* 512 KB of table: PSRAM */

    /* the touch: a transparent layer over the table, under the buttons */
    a->touch = lv_obj_create(root);
    lv_obj_remove_style_all(a->touch);
    lv_obj_set_size(a->touch, SL_SCREEN_W, SL_SCREEN_H);
    lv_obj_set_pos(a->touch, 0, 0);
    lv_obj_remove_flag(a->touch, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(a->touch, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(a->touch, press_cb, LV_EVENT_PRESSED, a);
    lv_obj_add_event_cb(a->touch, press_cb, LV_EVENT_PRESSING, a);
    lv_obj_add_event_cb(a->touch, press_cb, LV_EVENT_RELEASED, a);
    lv_obj_add_event_cb(a->touch, press_cb, LV_EVENT_PRESS_LOST, a);

    sl_ui_build(a);

    /* the hand that was left, or a new one */
    bool back = hand_load(a);
    if (back) {
        a->set.mode = a->g.mode;
        sl_view_set_mode(a);
        sl_view_snap(a);
    } else {
        uint32_t n = sl_seed_n[a->set.mode];
        uint32_t seed = a->set.solvable ? sl_seed_tab[a->set.mode][new_seed(a) % n] : new_seed(a);
        deal(a, a->set.mode, seed);
    }

#ifdef AOS_SIM_BUILTIN
    /* Development switches. On the board getenv() always returns NULL.
     *
     *   SL_MODE=2         a new hand of that game (0 TriPeaks, 1 Golf,
     *                     2 FreeCell, 3 Pyramid)
     *   SL_SEED=42        with this deal (else the first of the table)
     *   SL_PLAY=20        play that many moves of the solution
     *   SL_WIN=1          play the whole solution: the ending
     *   SL_PANEL=menu     menu stats rules won stuck
     *   SL_HINT=1         ask for a hint
     *   SL_SEL=1          Pyramid: hold up the first free card with a choice
     *
     * Any of them keeps the app from writing preferences or its files. */
    {
        const char *env;
        int mode = -1;
        if ((env = getenv("SL_MODE")) && env[0]) {
            mode = atoi(env) % SL_NMODES;
        }
        if (mode >= 0 || ((env = getenv("SL_SEED")) && env[0])) {
            if (mode < 0) mode = a->set.mode;
            a->set.mode = (uint8_t)mode;
            uint32_t seed = sl_seed_tab[mode][0];
            if ((env = getenv("SL_SEED")) && env[0]) {
                seed = (uint32_t)strtoul(env, NULL, 0);
            }
            deal(a, mode, seed);
        }
        int play_n = -1;
        if ((env = getenv("SL_PLAY")) && env[0]) {
            play_n = atoi(env);
        }
        if ((env = getenv("SL_WIN")) && env[0]) {
            play_n = 100000;
        }
        if (play_n >= 0) {
            sl_solver_t *big = sl_solver_new(20, 1200);
            sl_solve_res_t r = big ? sl_solve(big, &a->g, 2000000) : SL_SOLVE_FAILED;
            const sl_move_t *pth = NULL;
            int n = r == SL_SOLVE_SOLVED ? sl_solver_path(big, &pth) : 0;
            int k = play_n < n ? play_n : n;
            bool all = k == n && n > 0;
            for (int i = 0; i < (all ? n - 1 : k); i++) {
                sl_apply(&a->g, &pth[i]);
            }
            a->started = k > 0;
            sl_view_snap(a);
            if (all) {
                sl_move_t last = pth[n - 1];
                play(a, &last);         /* the last one played: the end is seen */
            }
            aos_hal_log(SL_TAG, "played %d of %d moves of the solution", k, n);
            sl_solver_free(big);
        }
        if ((env = getenv("SL_HINT")) && env[0]) {
            sl_do_hint(a);
        }
        if ((env = getenv("SL_SEL")) && env[0] && a->g.mode == SL_M_PYRAMID) {
            for (int i = a->g.nslot - 1; i >= 0; i--) {
                int p = a->g.slot0 + i;
                if (a->g.pn[p] && sl_slot_free(&a->g, p) && a->g.rank[sl_top(&a->g, p)] != 12) {
                    a->sel_pile = p;
                    sl_view_lift(a, p, 0, true);
                    break;
                }
            }
        }
        if ((env = getenv("SL_PANEL")) && env[0]) {
            if (!strcmp(env, "menu")) sl_ui_panel(a, SL_PANEL_MENU);
            else if (!strcmp(env, "stats")) { a->stats_mode = a->set.mode; sl_ui_panel(a, SL_PANEL_STATS); }
            else if (!strcmp(env, "rules")) sl_ui_panel(a, SL_PANEL_RULES);
            else if (!strcmp(env, "won")) sl_ui_panel(a, SL_PANEL_WON);
            else if (!strcmp(env, "stuck")) sl_ui_panel(a, SL_PANEL_STUCK);
        }
    }
#endif

    sl_ui_refresh(a);
    a->timer = lv_timer_create(frame, FRAME_MS, a);

    aos_hal_heap_info(&heap_int, &heap_psram);
    aos_hal_log(SL_TAG, "ready in %u ms | internal %u B, psram %u B | %s%s",
                (unsigned)(aos_hal_uptime_ms() - t0), (unsigned)heap_int, (unsigned)heap_psram,
                sl_mode_name[a->g.mode], back ? ", the hand left open" : "");
    return a;
}

static void solitario_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    sl_app_t *a = (sl_app_t *)inst;
    if (!a) {
        return;
    }
    if (a->timer) {
        lv_timer_delete(a->timer);
    }
    /* The objects go HERE and not with the runtime: it calls destroy() and
     * only then deletes the root, so an event from a finger still down would
     * reach a callback with the context freed. */
    a->closing = true;
    if (!a->leaving) {
        hand_save(a);
    }
    if (a->root) {
        lv_obj_clean(a->root);
    }
    sl_view_free(a);
    sl_solver_free(a->solver);
    sl_free(&a->g);
    aos_hal_log(SL_TAG, "closing");
    free(a);
}

/* The launcher icon: three cards fanned without turning anything (a turned
 * shape is a layer the launcher redraws on every scroll frame), the front one
 * an ace of hearts. Percent coordinates. */
static const uint8_t SOLITARIO_ICON[] = {
    AIC_HEADER,
    /* the two behind: a blue back and a white card, stepped */
    AIC_RECT(AIC_CENTER, -16, -8, 36, 50, 5, AIC_C_LIT(0x2A5CB0), 255),
    AIC_BORDER(3, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, -2, -2, 36, 50, 5, AIC_C_TEXT, 255),
    AIC_BORDER(2, AIC_C_LIT(0x8E877C), 255),
    /* the ace in front */
    AIC_RECT(AIC_CENTER, 12, 6, 36, 50, 5, AIC_C_TEXT, 255),
    AIC_BORDER(2, AIC_C_LIT(0x8E877C), 255),
    AIC_INTO,
    /* the heart: two lobes and a point made of stacked bars */
    AIC_RECT(AIC_CENTER, -5, -4, 12, 12, AIC_CIRCLE, AIC_C_LIT(0xD0142C), 255),
    AIC_RECT(AIC_CENTER, 5, -4, 12, 12, AIC_CIRCLE, AIC_C_LIT(0xD0142C), 255),
    AIC_RECT(AIC_CENTER, 0, 1, 20, 5, 2, AIC_C_LIT(0xD0142C), 255),
    AIC_RECT(AIC_CENTER, 0, 4, 15, 4, 2, AIC_C_LIT(0xD0142C), 255),
    AIC_RECT(AIC_CENTER, 0, 7, 9, 4, 2, AIC_C_LIT(0xD0142C), 255),
    AIC_RECT(AIC_CENTER, 0, 10, 4, 3, 1, AIC_C_LIT(0xD0142C), 255),
    AIC_OUT,
    AIC_END
};

static bool solitario_init(aos_app_t *app)
{
    app->desc.id       = "demo.solitario";
    app->desc.name     = "Solitario";
    app->desc.icon     = LV_SYMBOL_SHUFFLE;     /* the fallback, if ever refused */
    app->desc.icon_vec = AOS_ICON_NONE;
    aos_icon_set_ops(app, SOLITARIO_ICON, sizeof SOLITARIO_ICON);
    app->desc.color_a  = 0x1E7646;              /* the felt: dark enough for white */
    app->desc.color_b  = 0x0A3520;
    app->desc.order    = 148;                   /* among the games, after Blackjack */
    /* a drag of a card must not become the back gesture */
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN | AOS_APP_FLAG_NO_SWIPE |
                         AOS_APP_FLAG_LONG_DRAG;

    app->create  = solitario_create;
    app->destroy = solitario_destroy;
    app->back    = app_back;
    return true;
}

AOS_APP_ENTRY(solitario_init);
