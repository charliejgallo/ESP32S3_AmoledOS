/*
 * MATE EN DOS - chess puzzles on the wrist.
 *
 * The puzzles come from the Lichess puzzle database (CC0), a few thousand
 * picked by tools/mk_pack.py into mate.pak on the card: mate in one, two
 * and three in rising difficulty, tactics chosen by the player's score, and
 * one a day. The watch plays the opponent's move that sets the puzzle, then
 * the player's; a right move gets the defence from the database, a wrong
 * one is shown in red and taken back. Any move that mates wins, as on
 * Lichess. A hint lights the piece to move, a second one its square; the
 * pause can show the solution, played out move by move.
 *
 * The screen (full screen). Above 38 px: Pista, what is being played, and
 * the pause. The board fills 8..360 x 38..390, the part the touch reaches
 * (AOS_TOUCH_Y_MAX); under it two lines that are only read: what to do,
 * and the puzzle's numbers or its solution in algebraic notation.
 *
 * The rules are mate_chess.c (no LVGL), the pack mate_pack.c, the board on
 * the screen mate_view.c. One 30 ms timer runs the board, the watch's
 * moves and the sound.
 */
#include "aos_app.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include "mate_chess.h"
#include "mate_pack.h"
#include "mate_view.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define TAG         "mate"
#define FRAME_MS    30
#define BOARD_X     8
#define BOARD_Y     38
#define MOVE_MS     260         /* a piece slides this long */
#define OPEN_MS     800         /* the puzzle is looked at this long before the opponent moves */
#define REPLY_MS    450         /* after the player's move, the defence */
#define BAD_MS      1000        /* a wrong move stays this long */
#define SOL_MS      1100        /* the solution: a move every */

#define C_PANEL     0x1C1C1E
#define C_BTN       0x2C2C2E
#define C_GREEN     0x30A14E
#define C_GOOD      0x3DDC84
#define C_BADTXT    0xFF6B5E
#define C_HINTTXT   0x6FB2FF
#define C_GOLD      0xFFD60A
#define C_DIM       0x8E8E93

enum { SCR_MENU = 0, SCR_GAME };
enum { PH_IDLE = 0, PH_INTRO, PH_PLAYER, PH_PROMO, PH_REPLY, PH_BAD, PH_SOLUTION, PH_DONE };
enum { ACT_RESUME = 1, ACT_SOLUTION, ACT_SKIP, ACT_SOUND, ACT_MENU, ACT_NEXT };

#define RECENT 24

/* -------------------------------------------------------------------------- */
/* State                                                                       */

typedef struct {
    /* the pack */
    mate_pack_t pk;
    bool        have_pack;

    /* records */
    int32_t next[3], solved[3];         /* mate in 1..3: the next puzzle, how many solved */
    int32_t elo, tac_n, tac_ok;         /* tactics: the score, played, solved */
    int32_t day_last, day_sol, streak, streak_best;
    bool    sound;

    /* the puzzle */
    int           mode;                 /* = the pack's set */
    int           idx;
    mate_puzzle_t z;
    mate_pos_t    pos;                  /* the position as it really is */
    int           ply;                  /* next move of z.moves to be played */
    int           phase;
    uint32_t      at;                   /* when the next thing happens */
    bool          failed, hinted, saw_solution, rated;
    int           hint;                 /* 0, 1 piece, 2 piece and square */
    int           elo_delta;
    mate_move_t   legal[MATE_MAX_MOVES];
    int           nlegal;
    int           sel;
    int           promo_from, promo_to;
    int8_t        keep_from, keep_to;   /* the last real move, to come back to after a wrong one */
    int           recent[RECENT];
    int           nrecent;
    char          line[128];            /* the solution so far, in algebraic notation */
    char          letters[8];
    int           today;

    mate_view_t   v;

    /* the interface */
    lv_obj_t *root, *menu, *game;
    lv_obj_t *m_day, *m_day_sub, *m_tile[4], *m_tile_sub[4], *m_bar[4], *m_foot, *m_foot2, *m_nopack;
    lv_obj_t *canvas, *title, *b_hint, *b_pause, *st1, *st2;
    lv_obj_t *end, *end_next, *end_next_l, *end_menu;
    lv_obj_t *pause, *p_sol, *p_skip, *p_sound_l;
    lv_obj_t *promo, *promo_img[4];
    lv_timer_t *timer;
    int       scr;
    bool      end_hidden;
    bool      closing;
    bool      pending_back;
    uint32_t  rng;

    /* the sound: a little queue of beeps */
    struct { uint16_t f, ms, gap; } snd[10];
    int      snd_n;
    uint32_t snd_at;

    /* development (simulator) */
    bool dev;
    int  dev_auto;              /* plays the solution by itself; 2: a wrong move first */
    int  dev_hint;
    bool dev_sol;
} mate_t;

static mate_t *s_m;
#define S (*s_m)

static uint32_t now_ms(void) { return (uint32_t)aos_hal_uptime_ms(); }

static uint32_t rnd(void)
{
    S.rng ^= S.rng << 13;
    S.rng ^= S.rng >> 17;
    S.rng ^= S.rng << 5;
    return S.rng;
}

static bool dev_env(const char *k, int *out)
{
    const char *e = getenv(k);
    if (!e || !e[0]) return false;
    *out = atoi(e);
    return true;
}

/* -------------------------------------------------------------------------- */
/* Sound                                                                       */

static void snd_note(uint16_t f, uint16_t ms, uint16_t gap)
{
    if (!S.sound || S.snd_n >= (int)(sizeof S.snd / sizeof S.snd[0])) return;
    S.snd[S.snd_n].f = f;
    S.snd[S.snd_n].ms = ms;
    S.snd[S.snd_n].gap = gap;
    S.snd_n++;
}

static void snd_tick(uint32_t now)
{
    if (!S.snd_n || (int32_t)(now - S.snd_at) < 0) return;
    aos_hal_beep(S.snd[0].f, S.snd[0].ms);
    S.snd_at = now + S.snd[0].ms + S.snd[0].gap;
    S.snd_n--;
    memmove(&S.snd[0], &S.snd[1], (size_t)S.snd_n * sizeof S.snd[0]);
}

static void snd_win(void)
{
    static const uint16_t N[] = { 659, 784, 880, 1047, 1319 };
    S.snd_n = 0;
    for (int i = 0; i < 4; i++) snd_note(N[i], 70, 20);
    snd_note(N[4], 180, 0);
}

/* -------------------------------------------------------------------------- */
/* Dates and records                                                           */

static int days_from_civil(int y, int m, int d)
{
    y -= m <= 2;
    int era = (y >= 0 ? y : y - 399) / 400;
    int yoe = y - era * 400;
    int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

static int today(void)
{
    struct tm t;
    aos_hal_time_now(&t);
    return days_from_civil(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday);
}

static int32_t pref_i(const char *k, int32_t def, int32_t lo, int32_t hi)
{
    int32_t v;
    if (!aos_hal_pref_get_i32(k, &v) || v < lo || v > hi) return def;
    return v;
}

static void prefs_load(void)
{
    char k[24];
    for (int i = 0; i < 3; i++) {
        snprintf(k, sizeof k, "mate_n%d", i + 1);
        S.next[i] = pref_i(k, 0, 0, 100000);
        snprintf(k, sizeof k, "mate_s%d", i + 1);
        S.solved[i] = pref_i(k, 0, 0, 100000);
    }
    S.elo = pref_i("mate_elo", 1200, 100, 3500);
    S.tac_n = pref_i("mate_tn", 0, 0, 1000000);
    S.tac_ok = pref_i("mate_tok", 0, 0, 1000000);
    S.day_last = pref_i("mate_dlast", -100000, -100000, 1000000);
    S.day_sol = pref_i("mate_dsol", -100000, -100000, 1000000);
    S.streak = pref_i("mate_strk", 0, 0, 100000);
    S.streak_best = pref_i("mate_sbest", 0, 0, 100000);
    S.sound = pref_i("mate_snd", 1, 0, 1) != 0;
}

static void pref_put(const char *k, int32_t v)
{
    if (!S.dev) aos_hal_pref_set_i32(k, v);
}

static void prefs_save_level(int i)
{
    char k[24];
    snprintf(k, sizeof k, "mate_n%d", i + 1);
    pref_put(k, S.next[i]);
    snprintf(k, sizeof k, "mate_s%d", i + 1);
    pref_put(k, S.solved[i]);
}

/* the streak as it stands today: gone if the last day solved is older than yesterday */
static int streak_now(void)
{
    return S.day_last >= S.today - 1 ? S.streak : 0;
}

/* -------------------------------------------------------------------------- */
/* LVGL helpers                                                                */

static lv_obj_t *box_obj(lv_obj_t *parent, int x, int y, int w, int h, uint32_t bg, int opa, int radius)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(o, (lv_opa_t)opa, 0);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static lv_obj_t *text_obj(lv_obj_t *parent, const char *t, const lv_font_t *font, uint32_t col)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, t);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

static lv_obj_t *text_box(lv_obj_t *parent, const char *t, const lv_font_t *font, uint32_t col, int x, int y, int w)
{
    lv_obj_t *l = text_obj(parent, t, font, col);
    lv_obj_set_pos(l, x, y);
    lv_obj_set_width(l, w);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    return l;
}

static lv_obj_t *button(lv_obj_t *parent, const char *t, int x, int y, int w, int h, uint32_t bg, lv_event_cb_t cb,
                        intptr_t ud, lv_obj_t **label_out)
{
    lv_obj_t *b = box_obj(parent, x, y, w, h, bg, 255, h / 2 > 18 ? 18 : h / 2);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(b, LV_OPA_60, LV_STATE_PRESSED);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, (void *)ud);
    lv_obj_t *l = text_obj(b, t, aos_font_body, 0xFFFFFF);
    lv_obj_set_width(l, w - 12);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_center(l);
    if (label_out) *label_out = l;
    return b;
}

static void show(lv_obj_t *o, bool on)
{
    if (!o) return;
    if (on) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static void set_text(lv_obj_t *l, const char *t, uint32_t col)
{
    lv_label_set_text(l, t);
    lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
}

/* -------------------------------------------------------------------------- */
/* Text of the puzzle                                                          */

static const char *const THEME_NAME[MATE_THEMES] = {
    NULL, N_("horquilla"), N_("clavada"), N_("enfilada"), N_("sacrificio"), N_("ataque descubierto"),
    N_("coronación"), N_("final"), N_("mate del pasillo"), N_("mate de la coz"), N_("desviación"),
    N_("atracción"), N_("pieza colgada"), N_("jaque doble"), N_("captura al paso"), N_("enroque"),
};

static const char *const MODE_NAME[MATE_SETS] = {
    N_("Mate en 1"), N_("Mate en 2"), N_("Mate en 3"), N_("Táctica"), N_("Problema del día"),
};

static int player_side(void)
{
    return !S.z.start.side;
}

/* moves of the player left: the solution's moves from ply on, the player's every other */
static int left_to_play(void)
{
    return (S.z.nmoves - S.ply + 1) / 2;
}

static void goal_text(char *buf, size_t n)
{
    bool white = player_side() == 0;
    if (S.mode == MATE_SET_TAC) {
        snprintf(buf, n, "%s", white ? _("Juegan blancas: la mejor jugada") : _("Juegan negras: la mejor jugada"));
    } else {
        snprintf(buf, n, white ? _("Juegan blancas: mate en %d") : _("Juegan negras: mate en %d"),
                 S.z.nmoves / 2);
    }
}

static void title_refresh(void)
{
    char b[48];
    switch (S.mode) {
    case MATE_SET_TAC:
        snprintf(b, sizeof b, "%s · %d", _("Táctica"), (int)S.elo);
        break;
    case MATE_SET_DAY:
        snprintf(b, sizeof b, "%s", _(MODE_NAME[MATE_SET_DAY]));
        break;
    default:
        snprintf(b, sizeof b, "%s · %d", _(MODE_NAME[S.mode]), S.idx + 1);
        break;
    }
    lv_label_set_text(S.title, b);
}

/* the second line before the puzzle is over: its difficulty */
static void numbers_text(void)
{
    char b[96];
    if (S.mode == MATE_SET_TAC || S.mode == MATE_SET_DAY) {
        snprintf(b, sizeof b, _("Dificultad %d"), S.z.rating);
    } else {
        snprintf(b, sizeof b, _("Problema %d de %d · dificultad %d"), S.idx + 1, (int)S.pk.count[S.mode], S.z.rating);
    }
    set_text(S.st2, b, C_DIM);
}

/* the line of moves played so far: "1.Dh7+ Rxh7 2.Tg8#" */
static void line_add(const mate_pos_t *before, mate_move_t m, int k)
{
    char san[16];
    mate_san(before, m, S.letters, san);
    char num[16] = "";
    if (k % 2 == 1) {
        snprintf(num, sizeof num, "%d.", (k + 1) / 2);
    }
    size_t len = strlen(S.line);
    snprintf(S.line + len, sizeof S.line - len, "%s%s%s", len ? " " : "", num, san);
}

static void themes_text(char *buf, size_t n)
{
    buf[0] = 0;
    for (int i = 1; i < MATE_THEMES; i++) {
        if (!(S.z.themes & (1u << i))) continue;
        size_t len = strlen(buf);
        snprintf(buf + len, n - len, "%s%s", len ? ", " : "", _(THEME_NAME[i]));
    }
}

/* -------------------------------------------------------------------------- */
/* The game                                                                    */

static void menu_refresh(void);
static void ov_close(void);
static void go_menu(void);

static void legal_refresh(void)
{
    S.nlegal = mate_legal(&S.pos, S.legal);
}

static void hint_marks(void)
{
    mate_view_t *v = &S.v;
    mate_view_mark(v, v->hint_from);
    mate_view_mark(v, v->hint_to);
    v->hint_from = v->hint_to = -1;
    if (S.hint >= 1 && S.phase == PH_PLAYER && S.ply < S.z.nmoves) {
        mate_move_t m = mate_norm(&S.pos, S.z.moves[S.ply]);
        v->hint_from = (int8_t)MATE_FROM(m);
        if (S.hint >= 2) v->hint_to = (int8_t)MATE_TO(m);
        mate_view_mark(v, v->hint_from);
        mate_view_mark(v, v->hint_to);
    }
}

static void buttons_refresh(void)
{
    bool can_hint = S.phase == PH_PLAYER && S.hint < 2;
    lv_obj_set_style_bg_opa(S.b_hint, can_hint ? LV_OPA_COVER : LV_OPA_40, 0);
    lv_obj_set_style_text_opa(lv_obj_get_child(S.b_hint, 0), can_hint ? LV_OPA_COVER : LV_OPA_40, 0);
}

/* plays m on the real position and on the board, sliding; the line grows */
static void play(mate_move_t m, int dur)
{
    mate_pos_t before = S.pos;
    bool take = S.pos.sq[MATE_TO(m)] != 0;
    if (S.ply > 0) line_add(&before, m, S.ply);     /* the opponent's opening move is not the solution */
    mate_make(&S.pos, m);
    mate_view_move(&S.v, m, &S.pos, now_ms(), dur);
    S.keep_from = (int8_t)MATE_FROM(m);
    S.keep_to = (int8_t)MATE_TO(m);
    S.ply++;
    int st = mate_status(&S.pos);
    if (st == MATE_MATE) snd_note(1047, 40, 10);
    else if (st == MATE_CHECK) snd_note(1250, 25, 4);
    else if (take) snd_note(480, 26, 4);
    else snd_note(880, 10, 2);
}

/* tactics: the score moves once per puzzle, at the first mistake or at the end */
static void rate(bool won)
{
    if (S.mode != MATE_SET_TAC || S.rated) return;
    S.rated = true;
    float e = 1.0f / (1.0f + powf(10.0f, (float)(S.z.rating - S.elo) / 400.0f));
    float k = S.tac_n < 20 ? 40.0f : 20.0f;
    int d = (int)roundf(k * ((won ? 1.0f : 0.0f) - e));
    if (won && d < 1) d = 1;
    S.elo += d;
    if (S.elo < 100) S.elo = 100;
    S.elo_delta = d;
    S.tac_n++;
    if (won) S.tac_ok++;
    pref_put("mate_elo", S.elo);
    pref_put("mate_tn", S.tac_n);
    pref_put("mate_tok", S.tac_ok);
}

static void finish(bool solved)
{
    S.phase = PH_DONE;
    mate_view_clear_marks(&S.v);
    char b[240];
    bool mate = mate_status(&S.pos) == MATE_MATE;
    if (solved && !S.saw_solution) {
        if (S.failed || S.hinted) {
            snprintf(b, sizeof b, "%s", mate ? _("¡Mate! Con ayuda") : _("Resuelto, con ayuda"));
        } else {
            snprintf(b, sizeof b, "%s", mate ? _("¡Mate!") : _("¡Resuelto!"));
        }
        set_text(S.st1, b, C_GOOD);
        snd_win();
    } else {
        set_text(S.st1, _("Así se resolvía"), C_GOLD);
    }
    bool clean = solved && !S.saw_solution;

    if (S.mode <= MATE_SET_M3) {
        if (clean && !S.failed && !S.hinted) S.solved[S.mode]++;
        S.next[S.mode] = S.idx + 1 >= (int)S.pk.count[S.mode] ? 0 : S.idx + 1;
        prefs_save_level(S.mode);
    } else if (S.mode == MATE_SET_TAC) {
        rate(clean && !S.failed && !S.hinted);
        snprintf(b, sizeof b, "%s  %s%d", S.st1 ? lv_label_get_text(S.st1) : "", S.elo_delta >= 0 ? "+" : "",
                 S.elo_delta);
        lv_label_set_text(S.st1, b);
        title_refresh();
    } else if (S.mode == MATE_SET_DAY) {
        if (clean && S.day_sol != S.today && S.day_last != S.today) {
            S.streak = S.day_last == S.today - 1 ? S.streak + 1 : 1;
            S.day_last = S.today;
            if (S.streak > S.streak_best) S.streak_best = S.streak;
            pref_put("mate_dlast", S.day_last);
            pref_put("mate_strk", S.streak);
            pref_put("mate_sbest", S.streak_best);
        }
        if (S.saw_solution) {
            S.day_sol = S.today;
            pref_put("mate_dsol", S.day_sol);
        }
        if (S.day_last == S.today) {
            int n = streak_now();
            snprintf(b, sizeof b, n == 1 ? _("%s  Racha: %d día") : _("%s  Racha: %d días"), lv_label_get_text(S.st1),
                     n);
            lv_label_set_text(S.st1, b);
        }
    }
    /* the second line: the solution, and the themes */
    char th[96];
    themes_text(th, sizeof th);
    snprintf(b, sizeof b, "%s%s%s", S.line, th[0] ? " · " : "", th);
    lv_point_t sz;
    lv_text_get_size(&sz, b, aos_font_small, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    if (sz.x > lv_obj_get_width(S.st2)) {
        snprintf(b, sizeof b, "%s", S.line);      /* the moves matter more than the themes */
    }
    set_text(S.st2, b, 0xD0D0D0);
    lv_label_set_text(S.end_next_l, S.mode == MATE_SET_DAY ? _("Táctica") : _("Siguiente"));
    S.end_hidden = false;
    show(S.end, true);
    buttons_refresh();
}

static void start_puzzle(int mode, int idx)
{
    if (!S.have_pack || !mate_pack_get(&S.pk, mode, idx, &S.z)) {
        aos_ui_toast(_("No se pudo leer el problema"), 1500);
        go_menu();
        return;
    }
    S.mode = mode;
    S.idx = idx;
    S.pos = S.z.start;
    S.ply = 0;
    S.failed = S.hinted = S.saw_solution = S.rated = false;
    S.hint = 0;
    S.elo_delta = 0;
    S.sel = -1;
    S.line[0] = 0;
    S.keep_from = S.keep_to = -1;
    S.v.flip = player_side() == 1;
    mate_view_set(&S.v, &S.pos);
    S.phase = PH_INTRO;
    S.at = now_ms() + OPEN_MS;
    show(S.end, false);
    show(S.promo, false);
    char b[96];
    goal_text(b, sizeof b);
    set_text(S.st1, b, 0xFFFFFF);
    numbers_text();
    title_refresh();
    buttons_refresh();
    if (S.mode == MATE_SET_TAC) {
        if (S.nrecent < RECENT) S.recent[S.nrecent++] = idx;
        else {
            memmove(S.recent, S.recent + 1, (RECENT - 1) * sizeof S.recent[0]);
            S.recent[RECENT - 1] = idx;
        }
    }
    aos_hal_log(TAG, "puzzle %s set %d #%d rating %d", S.z.id, mode, idx, S.z.rating);
}

/* a tactics puzzle near the player's score, not one of the last few */
static int tactics_pick(void)
{
    int n = (int)S.pk.count[MATE_SET_TAC];
    if (n <= 0) return 0;
    int lo = 0, hi = n;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        mate_puzzle_t z;
        if (!mate_pack_get(&S.pk, MATE_SET_TAC, mid, &z)) break;
        if (z.rating < S.elo) lo = mid + 1;
        else hi = mid;
    }
    for (int tries = 0; tries < 40; tries++) {
        int i = lo + (int)(rnd() % 41) - 20;
        if (i < 0) i = (int)(rnd() % 20);
        if (i >= n) i = n - 1 - (int)(rnd() % 20);
        bool seen = false;
        for (int k = 0; k < S.nrecent; k++) seen |= S.recent[k] == i;
        if (!seen) return i;
    }
    return (int)(rnd() % (uint32_t)n);
}

static int day_index(void)
{
    int n = (int)S.pk.count[MATE_SET_DAY];
    if (n <= 0) return 0;
    int d = S.today % n;
    return d < 0 ? d + n : d;
}

static void start_mode(int mode)
{
    int idx = 0;
    if (mode <= MATE_SET_M3) idx = S.next[mode];
    else if (mode == MATE_SET_TAC) idx = tactics_pick();
    else idx = day_index();
    S.scr = SCR_GAME;
    show(S.menu, false);
    show(S.game, true);
    start_puzzle(mode, idx);
}

static void go_menu(void)
{
    ov_close();
    show(S.promo, false);
    S.phase = PH_IDLE;
    S.scr = SCR_MENU;
    show(S.game, false);
    show(S.menu, true);
    menu_refresh();
}

static void next_puzzle(void)
{
    if (S.mode == MATE_SET_DAY) {
        start_mode(MATE_SET_TAC);
    } else if (S.mode == MATE_SET_TAC) {
        start_puzzle(MATE_SET_TAC, tactics_pick());
    } else {
        if (S.next[S.mode] == 0 && S.idx > 0) aos_ui_toast(_("¡Nivel completo! Vuelve a empezar"), 2000);
        start_puzzle(S.mode, S.next[S.mode]);
    }
}

/* the player's move, already legal */
static void player_move(mate_move_t m)
{
    mate_view_clear_marks(&S.v);
    S.sel = -1;
    mate_move_t want = mate_norm(&S.pos, S.z.moves[S.ply]);
    mate_pos_t after = S.pos;
    mate_make(&after, m);
    bool mates = mate_status(&after) == MATE_MATE;
    if (m == want || mates) {
        play(m, MOVE_MS);
        S.hint = 0;
        if (mates || S.ply >= S.z.nmoves) {
            S.at = now_ms() + MOVE_MS;
            S.phase = PH_DONE;      /* finish() once it lands */
            S.ply = S.z.nmoves;
            return;
        }
        S.phase = PH_REPLY;
        S.at = now_ms() + MOVE_MS + REPLY_MS;
        set_text(S.st1, _("Bien..."), C_GOOD);
        buttons_refresh();
        return;
    }
    /* wrong: shown in red, then taken back */
    S.failed = true;
    rate(false);
    mate_view_move(&S.v, m, &after, now_ms(), MOVE_MS);
    S.v.bad_from = (int8_t)MATE_FROM(m);
    S.v.bad_to = (int8_t)MATE_TO(m);
    S.phase = PH_BAD;
    S.at = now_ms() + MOVE_MS + BAD_MS;
    set_text(S.st1, _("No es esa. Probá otra."), C_BADTXT);
    snd_note(260, 90, 0);
    buttons_refresh();
}

static void promo_open(int from, int to)
{
    S.promo_from = from;
    S.promo_to = to;
    S.phase = PH_PROMO;
    uint8_t col = player_side() ? MATE_BLACK : 0;
    static const uint8_t T[4] = { MATE_Q, MATE_R, MATE_B, MATE_N };
    for (int i = 0; i < 4; i++) {
        lv_image_set_src(S.promo_img[i], mate_view_piece(&S.v, (uint8_t)(T[i] | col)));
    }
    show(S.promo, true);
}

static void promo_cb(lv_event_t *e)
{
    if (!s_m || S.phase != PH_PROMO) return;
    static const int P[4] = { 4, 3, 2, 1 };    /* Q R B N as the move's promotion */
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    show(S.promo, false);
    S.phase = PH_PLAYER;
    if (i < 0) {
        mate_view_clear_marks(&S.v);
        S.sel = -1;
        hint_marks();
        return;
    }
    player_move(MATE_MOVE(S.promo_from, S.promo_to, P[i]));
}

static void tap_square(int sq)
{
    if (sq < 0 || S.phase != PH_PLAYER || mate_view_busy(&S.v)) return;
    uint8_t pc = S.pos.sq[sq];
    if (S.sel >= 0 && sq != S.sel) {
        int promos = 0;
        mate_move_t found = 0;
        bool any = false;
        for (int i = 0; i < S.nlegal; i++) {
            if (MATE_FROM(S.legal[i]) == S.sel && MATE_TO(S.legal[i]) == sq) {
                any = true;
                found = S.legal[i];
                promos += MATE_PROMO(S.legal[i]) != 0;
            }
        }
        if (any) {
            if (promos > 1) promo_open(S.sel, sq);
            else player_move(found);
            return;
        }
    }
    if (pc && MATE_SIDE(pc) == player_side() && sq != S.sel) {
        S.sel = sq;
        mate_view_select(&S.v, sq, S.legal, S.nlegal);
        snd_note(1400, 6, 0);
    } else {
        S.sel = -1;
        mate_view_select(&S.v, -1, S.legal, 0);
    }
}

static void canvas_cb(lv_event_t *e)
{
    (void)e;
    if (!s_m || S.closing || S.scr != SCR_GAME) return;
    lv_point_t p = { 0, 0 };
    lv_indev_t *in = lv_indev_active();
    if (in) lv_indev_get_point(in, &p);
    lv_area_t co;
    lv_obj_get_coords(S.canvas, &co);
    if (S.phase == PH_DONE) {
        /* a tap on the board puts the end panel away, to look; another brings it back */
        S.end_hidden = !S.end_hidden;
        show(S.end, !S.end_hidden);
        return;
    }
    tap_square(mate_view_hit(&S.v, p.x - co.x1, p.y - co.y1));
}

static void hint_cb(lv_event_t *e)
{
    (void)e;
    if (!s_m || S.phase != PH_PLAYER || S.hint >= 2) return;
    S.hint++;
    S.hinted = true;
    rate(false);
    hint_marks();
    set_text(S.st1, S.hint == 1 ? _("Mové la pieza azul") : _("Llevala a la casilla azul"), C_HINTTXT);
    buttons_refresh();
}

static void show_solution(void)
{
    if (S.phase == PH_DONE || S.phase == PH_IDLE) return;
    S.saw_solution = S.failed = true;
    rate(false);
    show(S.promo, false);
    mate_view_set(&S.v, &S.pos);
    S.v.last_from = S.keep_from;
    S.v.last_to = S.keep_to;
    if (S.phase == PH_INTRO) {
        play(mate_norm(&S.pos, S.z.moves[0]), MOVE_MS);
    }
    S.sel = -1;
    S.hint = 0;
    S.phase = PH_SOLUTION;
    S.at = now_ms() + 500;
    set_text(S.st1, _("La solución..."), C_GOLD);
    buttons_refresh();
}

/* the timer's part of the game */
static void game_tick(uint32_t now)
{
    if (mate_view_busy(&S.v)) return;
    switch (S.phase) {
    case PH_INTRO:
        if ((int32_t)(now - S.at) < 0) return;
        play(mate_norm(&S.pos, S.z.moves[0]), MOVE_MS + 120);
        S.phase = PH_PLAYER;
        legal_refresh();
        buttons_refresh();
        if (S.dev_hint) {
            for (int i = 0; i < S.dev_hint; i++) hint_cb(NULL);
        }
        if (S.dev_sol) show_solution();
        if (S.dev_auto) S.at = now + 900;
        break;
    case PH_PLAYER:
        if (S.dev_auto && (int32_t)(now - S.at) >= 0 && S.ply < S.z.nmoves) {
            mate_move_t want = mate_norm(&S.pos, S.z.moves[S.ply]);
            if (S.dev_auto == 2 && !S.failed) {
                /* a wrong move first: the first legal one that is not the answer */
                for (int i = 0; i < S.nlegal; i++) {
                    if (S.legal[i] != want) {
                        mate_pos_t a = S.pos;
                        mate_make(&a, S.legal[i]);
                        if (mate_status(&a) != MATE_MATE) {
                            player_move(S.legal[i]);
                            return;
                        }
                    }
                }
            }
            player_move(want);
        }
        break;
    case PH_REPLY:
        if ((int32_t)(now - S.at) < 0) return;
        play(mate_norm(&S.pos, S.z.moves[S.ply]), MOVE_MS + 60);
        S.phase = PH_PLAYER;
        legal_refresh();
        {
            char b[96];
            if (S.mode == MATE_SET_TAC || S.ply >= S.z.nmoves) {
                snprintf(b, sizeof b, "%s", _("Bien. Seguí."));
            } else {
                snprintf(b, sizeof b, _("Bien. Ahora, mate en %d"), left_to_play());
            }
            set_text(S.st1, b, C_GOOD);
        }
        if (S.ply >= S.z.nmoves) {
            finish(true);       /* a tactic that ends on the defence */
            return;
        }
        if (S.dev_auto) S.at = now + 900;
        buttons_refresh();
        break;
    case PH_BAD:
        if ((int32_t)(now - S.at) < 0) return;
        mate_view_set(&S.v, &S.pos);
        S.v.last_from = S.keep_from;
        S.v.last_to = S.keep_to;
        S.phase = PH_PLAYER;
        legal_refresh();
        hint_marks();
        {
            char b[96];
            goal_text(b, sizeof b);
            set_text(S.st1, b, 0xFFFFFF);
        }
        if (S.dev_auto) S.at = now + 600;
        buttons_refresh();
        break;
    case PH_SOLUTION:
        if ((int32_t)(now - S.at) < 0) return;
        if (S.ply >= S.z.nmoves) {
            finish(false);
            return;
        }
        play(mate_norm(&S.pos, S.z.moves[S.ply]), MOVE_MS + 120);
        S.at = now + SOL_MS;
        lv_label_set_text(S.st2, S.line);
        break;
    case PH_DONE:
        /* the player's last move landed: the end */
        if (S.at && (int32_t)(now - S.at) >= 0) {
            S.at = 0;
            finish(true);
        }
        break;
    default:
        break;
    }
}

/* -------------------------------------------------------------------------- */
/* The overlays: the end, the pause, the promotion                             */

static void act_cb(lv_event_t *e)
{
    if (!s_m) return;
    int a = (int)(intptr_t)lv_event_get_user_data(e);
    switch (a) {
    case ACT_RESUME:
        ov_close();
        break;
    case ACT_SOLUTION:
        ov_close();
        show_solution();
        break;
    case ACT_SKIP:
        ov_close();
        if (S.phase != PH_DONE) {
            S.failed = true;
            rate(false);
            if (S.mode <= MATE_SET_M3) {
                S.next[S.mode] = S.idx + 1 >= (int)S.pk.count[S.mode] ? 0 : S.idx + 1;
                prefs_save_level(S.mode);
            }
        }
        next_puzzle();
        break;
    case ACT_SOUND:
        S.sound = !S.sound;
        pref_put("mate_snd", S.sound);
        lv_label_set_text(S.p_sound_l, S.sound ? _("Sonido: sí") : _("Sonido: no"));
        break;
    case ACT_MENU:
        go_menu();
        break;
    case ACT_NEXT:
        next_puzzle();
        break;
    }
}

static void pause_cb(lv_event_t *e)
{
    (void)e;
    if (!s_m) return;
    bool playing = S.phase != PH_DONE && S.phase != PH_IDLE;
    show(S.p_sol, playing);
    show(S.p_skip, playing && S.mode != MATE_SET_DAY);
    lv_label_set_text(S.p_sound_l, S.sound ? _("Sonido: sí") : _("Sonido: no"));
    show(S.pause, true);
}

static void ov_close(void)
{
    show(S.pause, false);
}

static void overlays_build(lv_obj_t *root)
{
    /* the end: two buttons over the bottom rows of the board */
    S.end = box_obj(S.game, 16, 318, 336, 66, 0x000000, 170, 18);
    button(S.end, _("Menú"), 8, 8, 150, 50, C_BTN, act_cb, ACT_MENU, NULL);
    S.end_next = button(S.end, _("Siguiente"), 178, 8, 150, 50, C_GREEN, act_cb, ACT_NEXT, &S.end_next_l);
    show(S.end, false);

    /* the promotion: four pieces in a row over the middle of the board */
    S.promo = box_obj(S.game, 0, 0, 368, 448, 0x000000, 150, 0);
    lv_obj_add_flag(S.promo, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(S.promo, promo_cb, LV_EVENT_CLICKED, (void *)(intptr_t)-1);
    lv_obj_t *row = box_obj(S.promo, 34, 170, 300, 96, C_PANEL, 255, 20);
    for (int i = 0; i < 4; i++) {
        lv_obj_t *b = box_obj(row, 8 + i * 72, 12, 68, 72, 0xF0D9B5, 255, 12);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_opa(b, LV_OPA_60, LV_STATE_PRESSED);
        lv_obj_add_event_cb(b, promo_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        S.promo_img[i] = lv_image_create(b);
        lv_image_set_scale(S.promo_img[i], 384);       /* 1.5 x */
        lv_obj_center(S.promo_img[i]);
        lv_obj_remove_flag(S.promo_img[i], LV_OBJ_FLAG_CLICKABLE);
    }
    show(S.promo, false);

    /* the pause, over everything */
    S.pause = box_obj(root, 0, 0, 368, 448, 0x000000, 215, 0);
    lv_obj_add_flag(S.pause, LV_OBJ_FLAG_CLICKABLE);
    text_box(S.pause, _("Pausa"), aos_font_title, 0xFFFFFF, 0, 30, 368);
    int y = 84;
    button(S.pause, _("Seguir"), 54, y, 260, 52, C_GREEN, act_cb, ACT_RESUME, NULL);
    y += 60;
    S.p_sol = button(S.pause, _("Ver la solución"), 54, y, 260, 52, C_BTN, act_cb, ACT_SOLUTION, NULL);
    y += 60;
    S.p_skip = button(S.pause, _("Saltar"), 54, y, 260, 52, C_BTN, act_cb, ACT_SKIP, NULL);
    y += 60;
    button(S.pause, _("Sonido: sí"), 54, y, 260, 52, C_BTN, act_cb, ACT_SOUND, &S.p_sound_l);
    y += 60;
    button(S.pause, _("Menú"), 54, y, 260, 52, C_BTN, act_cb, ACT_MENU, NULL);
    show(S.pause, false);
}

/* -------------------------------------------------------------------------- */
/* Building the screens                                                        */

static void tile_cb(lv_event_t *e)
{
    if (!s_m || !S.have_pack) return;
    start_mode((int)(intptr_t)lv_event_get_user_data(e));
}

static void menu_build(lv_obj_t *root)
{
    S.menu = box_obj(root, 0, 0, 368, 448, 0x000000, 255, 0);
    text_box(S.menu, _("Mate en dos"), aos_font_title, 0xFFFFFF, 0, 12, 368);

    /* the puzzle of the day */
    S.m_day = box_obj(S.menu, 24, 54, 320, 82, 0x2A2418, 255, 18);
    lv_obj_set_style_border_color(S.m_day, lv_color_hex(0x8A6A2A), 0);
    lv_obj_set_style_border_width(S.m_day, 2, 0);
    lv_obj_add_flag(S.m_day, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(S.m_day, LV_OPA_60, LV_STATE_PRESSED);
    lv_obj_add_event_cb(S.m_day, tile_cb, LV_EVENT_CLICKED, (void *)(intptr_t)MATE_SET_DAY);
    lv_obj_t *sq = box_obj(S.m_day, 12, 12, 54, 54, 0xF0D9B5, 255, 10);
    lv_obj_t *king = lv_image_create(sq);
    lv_image_set_src(king, mate_view_piece(&S.v, MATE_K));
    lv_image_set_scale(king, 320);
    lv_obj_center(king);
    lv_obj_t *l = text_obj(S.m_day, _("Problema del día"), aos_font_body, 0xFFFFFF);
    lv_obj_set_pos(l, 80, 12);
    lv_obj_set_size(l, 228, 26);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    S.m_day_sub = text_obj(S.m_day, "", aos_font_small, C_GOLD);
    lv_obj_set_pos(S.m_day_sub, 80, 44);
    lv_obj_set_size(S.m_day_sub, 228, 20);
    lv_label_set_long_mode(S.m_day_sub, LV_LABEL_LONG_DOT);

    /* the four levels */
    static const uint32_t TINT[4] = { 0x1D3B2A, 0x1D2F45, 0x3A2346, 0x45301A };
    static const uint8_t PIECE[4] = { MATE_N, MATE_Q, MATE_R | MATE_BLACK, MATE_B };
    for (int i = 0; i < 4; i++) {
        int x = 24 + (i % 2) * 165, y = 148 + (i / 2) * 116;
        lv_obj_t *t = box_obj(S.menu, x, y, 155, 106, TINT[i], 255, 18);
        lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_opa(t, LV_OPA_60, LV_STATE_PRESSED);
        lv_obj_add_event_cb(t, tile_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        S.m_tile[i] = t;
        lv_obj_t *img = lv_image_create(t);
        lv_image_set_src(img, mate_view_piece(&S.v, PIECE[i]));
        lv_obj_set_pos(img, 104, 52);
        lv_obj_t *name = text_obj(t, _(MODE_NAME[i]), aos_font_body, 0xFFFFFF);
        lv_obj_set_pos(name, 12, 12);
        lv_obj_set_size(name, 135, 26);
        lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
        S.m_tile_sub[i] = text_obj(t, "", aos_font_small, 0xD0D0D0);
        lv_obj_set_pos(S.m_tile_sub[i], 12, 44);
        lv_obj_set_size(S.m_tile_sub[i], 135, 20);
        lv_label_set_long_mode(S.m_tile_sub[i], LV_LABEL_LONG_DOT);
        lv_obj_t *bar = box_obj(t, 12, 84, 84, 6, 0x000000, 120, 3);
        S.m_bar[i] = box_obj(bar, 0, 0, 0, 6, C_GOOD, 255, 3);
    }

    S.m_foot = text_box(S.menu, "", aos_font_small, 0xD0D0D0, 20, 396, 328);
    S.m_foot2 = text_box(S.menu, _("Problemas de lichess.org (CC0)"), aos_font_small, C_DIM, 20, 420, 328);
    S.m_nopack = text_box(S.menu, _("Falta mate.pak en la tarjeta"), aos_font_body, C_BADTXT, 20, 396, 328);
}

static void menu_refresh(void)
{
    char b[64];
    S.today = today();
    int n = streak_now();
    if (S.day_last == S.today) {
        snprintf(b, sizeof b, n == 1 ? _("Resuelto · racha: %d día") : _("Resuelto · racha: %d días"), n);
    } else if (n > 0) {
        snprintf(b, sizeof b, n == 1 ? _("Mate en 2 · racha: %d día") : _("Mate en 2 · racha: %d días"), n);
    } else {
        snprintf(b, sizeof b, "%s", _("Mate en 2 · sin racha"));
    }
    lv_label_set_text(S.m_day_sub, b);
    for (int i = 0; i < 4; i++) {
        int total = S.have_pack ? (int)S.pk.count[i] : 0;
        int done;
        if (i < 3) {
            snprintf(b, sizeof b, _("%d de %d"), (int)S.solved[i], total);
            done = total ? (int)(S.next[i] * 84 / total) : 0;
        } else {
            snprintf(b, sizeof b, _("%d puntos"), (int)S.elo);
            int e = (int)S.elo - 600;
            done = e < 0 ? 0 : e > 2100 ? 84 : e * 84 / 2100;
        }
        lv_label_set_text(S.m_tile_sub[i], b);
        lv_obj_set_width(S.m_bar[i], done);
        lv_obj_set_style_opa(S.m_tile[i], S.have_pack ? LV_OPA_COVER : LV_OPA_40, 0);
    }
    lv_obj_set_style_opa(S.m_day, S.have_pack ? LV_OPA_COVER : LV_OPA_40, 0);
    snprintf(b, sizeof b, _("Mejor racha: %d · táctica: %d de %d"), (int)S.streak_best, (int)S.tac_ok, (int)S.tac_n);
    lv_label_set_text(S.m_foot, b);
    show(S.m_foot, S.have_pack);
    show(S.m_foot2, S.have_pack);
    show(S.m_nopack, !S.have_pack);
}

static void game_build(lv_obj_t *root)
{
    S.game = box_obj(root, 0, 0, 368, 448, 0x000000, 255, 0);
    S.b_hint = button(S.game, _("Pista"), 22, 3, 92, 32, C_BTN, hint_cb, 0, NULL);
    S.b_pause = button(S.game, "II", 278, 3, 68, 32, C_BTN, pause_cb, 0, NULL);
    S.title = text_box(S.game, "", aos_font_small, 0xFFFFFF, 116, 10, 160);

    S.canvas = lv_canvas_create(S.game);
    lv_canvas_set_buffer(S.canvas, S.v.fb, MATE_BW, MATE_BW, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_size(S.canvas, MATE_BW, MATE_BW);
    lv_obj_set_pos(S.canvas, BOARD_X, BOARD_Y);
    lv_image_set_antialias(S.canvas, false);
    lv_obj_remove_flag(S.canvas, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(S.canvas, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(S.canvas, canvas_cb, LV_EVENT_CLICKED, NULL);
    S.v.canvas = S.canvas;

    S.st1 = text_box(S.game, "", aos_font_body, 0xFFFFFF, 14, 394, 340);
    lv_obj_set_height(S.st1, 24);
    S.st2 = text_box(S.game, "", aos_font_small, C_DIM, 26, 420, 316);
    lv_obj_set_height(S.st2, 20);
    show(S.game, false);
}

/* -------------------------------------------------------------------------- */
/* The app                                                                     */

static void frame_cb(lv_timer_t *t)
{
    (void)t;
    if (!s_m || S.closing) return;
    uint32_t now = now_ms();
    if (S.pending_back) {
        S.pending_back = false;
        if (S.scr == SCR_GAME) {
            if (lv_obj_has_flag(S.pause, LV_OBJ_FLAG_HIDDEN)) pause_cb(NULL);
            else ov_close();
        }
    }
    if (S.scr == SCR_GAME && lv_obj_has_flag(S.pause, LV_OBJ_FLAG_HIDDEN)) game_tick(now);
    mate_view_frame(&S.v, now);
    snd_tick(now);
}

static void *mate_create(aos_app_t *self, lv_obj_t *root)
{
    (void)self;
    s_m = mate_alloc(sizeof(mate_t));
    if (!s_m) return NULL;
    memset(s_m, 0, sizeof(mate_t));
    S.root = root;
    S.rng = (uint32_t)aos_hal_uptime_ms() * 2654435761u + 0x9E3779B9u;
    S.sel = -1;
    prefs_load();
    S.today = today();
    /* the piece letters of the notation in the screen's language: knight,
     * bishop, rook, queen, king */
    snprintf(S.letters, sizeof S.letters, "%s", _("CATDR"));
    if (strlen(S.letters) != 5) snprintf(S.letters, sizeof S.letters, "NBRQK");

    char path[96];
    snprintf(path, sizeof path, "%s/mate.pak", aos_hal_path_apps());
    S.have_pack = mate_pack_open(&S.pk, path);
    if (!S.have_pack) aos_hal_log(TAG, "no %s", path);
    for (int i = 0; i < 3 && S.have_pack; i++) {
        if (S.next[i] >= (int)S.pk.count[i]) S.next[i] = 0;
    }

    lv_obj_set_style_bg_color(root, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    if (!mate_view_init(&S.v)) aos_hal_log(TAG, "no memory for the board");

    menu_build(root);
    game_build(root);
    overlays_build(root);
    S.scr = SCR_MENU;
    menu_refresh();

    int v, mode = -1;
    if (dev_env("MATE_AUTO", &v)) { S.dev_auto = v; S.dev = true; }
    if (dev_env("MATE_HINT", &v)) { S.dev_hint = v; S.dev = true; }
    if (dev_env("MATE_SOL", &v)) { S.dev_sol = v != 0; S.dev = true; }
    if (dev_env("MATE_ELO", &v) && v > 100) { S.elo = v; S.dev = true; }
    if (dev_env("MATE_MODE", &v) && v >= 0 && v < MATE_SETS && S.have_pack) {
        mode = v;
        S.dev = true;
    }
    if (mode >= 0) {
        start_mode(mode);
        if (dev_env("MATE_IDX", &v) && v >= 0) start_puzzle(mode, v);
        if (dev_env("MATE_PAUSE", &v) && v) pause_cb(NULL);
    }
    S.timer = lv_timer_create(frame_cb, FRAME_MS, NULL);
    return s_m;
}

static void mate_destroy(aos_app_t *self, void *inst)
{
    (void)inst;
    if (!s_m) return;
    S.closing = true;
    if (S.timer) lv_timer_delete(S.timer);
    S.timer = NULL;
    /* the objects first, with the context standing: the images point at
     * buffers about to be freed */
    if (self && self->root) lv_obj_clean(self->root);
    mate_view_free(&S.v);
    mate_pack_close(&S.pk);
    mate_free(s_m);
    s_m = NULL;
}

static bool mate_back(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    if (!s_m || S.scr != SCR_GAME) return false;
    S.pending_back = true;          /* acted on in the next frame */
    return true;
}

static bool mate_button(aos_app_t *self, void *inst, int action)
{
    (void)self;
    (void)inst;
    if (!s_m || action != AOS_BUTTON_CLICK || S.scr != SCR_GAME) return false;
    S.pending_back = true;
    return true;
}

/* The icon: a corner of a board, a white king on the light square and a
 * black one, fallen, beside it. No rotated shapes: the menu redraws icons
 * while it scrolls. */
static const uint8_t MATE_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, 0, 0, 70, 70, 10, AIC_C_LIT(0xB58863), 255),
    AIC_INTO,
    AIC_RECT(AIC_TOP_LEFT, 0, 0, 35, 35, 0, AIC_C_LIT(0xF0D9B5), 255),
    AIC_RECT(AIC_BOTTOM_RIGHT, 0, 0, 35, 35, 0, AIC_C_LIT(0xF0D9B5), 255),
    AIC_OUT,
    /* the king: cross, body, band, base, each over the last */
    AIC_RECT(AIC_CENTER, 0, -25, 5, 17, 1, AIC_C_LIT(0x161616), 255),
    AIC_RECT(AIC_CENTER, 0, -28, 15, 5, 1, AIC_C_LIT(0x161616), 255),
    AIC_RECT(AIC_CENTER, 0, -5, 36, 30, 13, AIC_C_LIT(0xFFFFFF), 255),
    AIC_BORDER(AIC_DIV(30), AIC_C_LIT(0x161616), 255),
    AIC_RECT(AIC_CENTER, 0, 12, 34, 9, 3, AIC_C_LIT(0xFFFFFF), 255),
    AIC_BORDER(AIC_DIV(30), AIC_C_LIT(0x161616), 255),
    AIC_RECT(AIC_CENTER, 0, 20, 46, 9, 3, AIC_C_LIT(0xFFFFFF), 255),
    AIC_BORDER(AIC_DIV(30), AIC_C_LIT(0x161616), 255),
    AIC_END
};

static bool mate_init(aos_app_t *app)
{
    app->desc.id       = "demo.mate";
    app->desc.name     = "Mate en dos";
    app->desc.icon     = LV_SYMBOL_OK;
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = 0x8A6A2A;
    app->desc.color_b  = 0x3A2A10;
    app->desc.order    = 158;
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN;
    aos_icon_set_ops(app, MATE_ICON, sizeof MATE_ICON);

    app->create  = mate_create;
    app->destroy = mate_destroy;
    app->back    = mate_back;
    app->button  = mate_button;
    return true;
}

AOS_APP_ENTRY(mate_init);

/*
 * Development switches (simulator; getenv() is NULL on the watch). Any of
 * them keeps the records from being saved.
 *
 *   MATE_MODE=0..4  straight into mate in 1, 2, 3, tactics, the daily
 *   MATE_IDX=<n>    ... that puzzle of the set
 *   MATE_AUTO=1     plays the solution by itself; 2: a wrong move first
 *   MATE_HINT=1..2  presses Pista once the puzzle is set
 *   MATE_SOL=1      shows the solution once the puzzle is set
 *   MATE_PAUSE=1    opens the pause
 *   MATE_ELO=<n>    the tactics score
 */
