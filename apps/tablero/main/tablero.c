/*
 * TABLERO - three board games in 2D: four in a row, reversi and draughts.
 *
 * Against the watch (a machine with five levels: negamax with alpha-beta,
 * deeper and with more time the higher the level, on a worker so the
 * screen never waits) or against the paired watch over the link, taking
 * turns as in Truco and Parejas. The rules and the engines come from
 * P4OS's "mesa" (tab_game.c and the three tab_*.c, no LVGL); the board on
 * the screen is tab_view.c (a compositor of dirty rectangles over one
 * RGB565 canvas), its paint tab_draw.c, the wire tab_link.h.
 *
 * The screen. Above 38 px the two players (their piece, their count, whose
 * turn it is) and the pause; the board fills 8..360 x 38..390, exactly the
 * part the touch reaches (AOS_TOUCH_Y_MAX); under it one line that says
 * what is going on.
 *
 * One 30 ms timer runs everything: the view's animations, the machine's
 * turn, the link, the sound.
 */
#include "aos_app.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include "tab_draw.h"
#include "tab_game.h"
#include "tab_link.h"
#include "tab_view.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TAG         "tablero"
#define FRAME_MS    30
#define BOARD_X     8
#define BOARD_Y     38
#define MIN_THINK   550         /* the machine never answers faster than this */
#define PASS_MS     1500        /* a pass is said for this long before it is played */
#define HUD_D       22

#define C_ME        0x0A84FF
#define C_THEM      0xFF9F0A
#define C_PANEL     0x1C1C1E
#define C_GREEN     0x30A14E
#define C_TURN      0x3DDC84

enum { SCR_MENU = 0, SCR_GAME };
enum { OV_NONE = 0, OV_PAUSE, OV_END, OV_LOBBY, OV_GONE };
enum { MODE_BOT = 0, MODE_LINK, MODES };
enum { ACT_RESUME = 1, ACT_AGAIN, ACT_MENU, ACT_CANCEL, ACT_SOUND, ACT_RESIGN, ACT_LOOK };

static const char *const MODE_NAME[MODES] = { N_("Contra el reloj"), N_("De a dos") };
static const char *const LEVEL_NAME[TB_LEVELS] = {
    N_("Principiante"), N_("Fácil"), N_("Medio"), N_("Difícil"), N_("Maestro"),
};

/* -------------------------------------------------------------------------- */
/* State                                                                       */

/* the machine's turn, handed to the worker: one writer each, the flag last */
typedef struct {
    volatile int      req;      /* 0 idle, 1 asked (UI wrote), 2 answered (worker wrote) */
    volatile bool     cancel;
    volatile uint32_t id;       /* which question */
    tab_state_t        st;
    int               level;
    uint32_t          seed;
    tab_move_t         out;
    bool              ok;
    uint32_t          ms, nodes, t0, budget, slept;
    int               depth;
    void             *scratch;
} job_t;

typedef struct {
    bool     up;
    bool     is_host, role_known;
    bool     playing;
    uint32_t nonce, their_nonce;
    char     name[AOS_LINK_NAME_MAX + 1];
    uint8_t  their_mac[6];
    bool     have_partner;
    uint32_t enter_ms, hello_ms, away_ms;
    uint8_t  match;
    uint8_t  host_side;
    uint8_t  game;
    tbl_move_t in[TBL_INBOX];
    uint8_t  in_head, in_tail;
    bool     tx_pending;        /* my last move, not yet taken by the queue */
    tbl_move_t tx;
    bool     again_me, again_them;
    bool     start_sent;
    int      wins_me, wins_them;
} link_t;

typedef struct {
    /* settings and records */
    int      game, mode, level, first;
    bool     sound;
    int32_t  won[TB_GAMES], drawn[TB_GAMES], lost[TB_GAMES], best[TB_GAMES];

    /* the game */
    tab_state_t g;
    int        g_game;
    int        me;              /* my side: 0 moves first */
    bool       in_game, over, end_pending;
    uint32_t   end_at;
    int        resigned;        /* -1 nobody, else the side that gave up */
    tab_move_t  legal[TB_MAX_MOVES];
    int        nlegal;
    int        legal_ply;       /* the ply 'legal' is for, -1 none */
    int        sel_n;
    uint8_t    sel_path[TB_MAX_STEPS];
    uint32_t   pass_at;         /* a pass to be played then (0 none) */
    uint32_t   think_from;      /* when the machine was asked */
    uint32_t   want_id;         /* the job it waits for */
    bool       thinking;
    char       msg_now[96];

    tab_view_t  v;
    tab_spr_t   hud_spr[2];      /* side 0's and side 1's piece, for the HUD */
    int        hud_game;
    uint16_t  *thumb[TB_GAMES];
    lv_image_dsc_t thumb_dsc[TB_GAMES];

    /* the worker */
    job_t      job;
    bool       worker;
    uint32_t   rng;

    /* the interface */
    lv_obj_t *root;
    int       scr, overlay;
    lv_obj_t *menu, *gamescr, *canvas;
    lv_obj_t *m_game[TB_GAMES], *m_mode[MODES], *m_first[2];
    lv_obj_t *m_lvl, *m_lvl_name, *m_hint, *m_record, *m_firstrow;
    lv_obj_t *box[2], *box_img[2], *box_name[2], *box_val[2];
    lv_obj_t *pause_btn, *msg;
    lv_obj_t *dim, *panel;
    lv_obj_t *ov_title, *ov_text;
    lv_obj_t *ov_btn[4], *ov_btn_l[4];
    int       ov_nbtn, ov_act[4];
    uint32_t  ov_t0;
    bool      looking;          /* the results panel put away to see the board */

    /* sound: a small queue of beeps, played from the frame */
    struct { uint16_t f, ms, gap; } snd[12];
    int       snd_n;
    uint32_t  snd_at;

    link_t    lk;
    lv_timer_t *timer;
    bool      closing, pending_button;

    /* development switches (getenv; always NULL on the watch) */
    int       dev_auto;         /* TB_AUTO: my moves too are the machine's, at this level */
    int       dev_stop;         /* TB_STOP: ...until this ply */
    bool      dev_play, dev_again, dev_fast;
    int       dev_resign;       /* TB_RESIGN: give up at this ply */
    int       dev_tap;          /* TB_TAP: a cell to tap once it is my turn (draughts: lift) */
    bool      dev_check;        /* TB_CHECK: every frame against a whole repaint */
    int       dev_slow;         /* TB_SLOW: the animations this many times slower */
    int       dev_checked;
} tab_t;

static tab_t *s_tb;
#define S (*s_tb)

static void menu_refresh(void);
static void go_menu(void);
static void game_begin(int game, int me);
static void ov_close(void);
static void ov_open_pause(void);
static void ov_open_end(void);
static void ov_open_lobby(void);
static void ov_open_gone(const char *text);
static void hud_update(void);
static void link_down(void);
static void link_enter(void);
static void link_tick(uint32_t now);
static void link_send_move(const tab_state_t *before, const tab_move_t *m);
static void link_send_match(int type);

/* -------------------------------------------------------------------------- */
/* Small things                                                                */

static uint32_t now_ms(void)
{
    return (uint32_t)aos_hal_uptime_ms();
}

static uint32_t rnd(void)
{
    return tab_xr(&S.rng);
}

static bool dev_env(const char *k, int *out)
{
    const char *e = getenv(k);
    if (!e || !e[0]) return false;
    *out = atoi(e);
    return true;
}

/* the view's clock: slower with TB_SLOW, to catch an animation half way */
static uint32_t view_now(uint32_t now)
{
    return S.dev_slow > 1 ? now / (uint32_t)S.dev_slow : now;
}

static bool link_game(void)
{
    return S.mode == MODE_LINK && S.lk.playing;
}

static const char *rival_name(void)
{
    if (S.mode != MODE_LINK) return _("El reloj");
    return S.lk.name[0] ? S.lk.name : _("el otro reloj");
}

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

static const uint16_t PENTA[8] = { 523, 587, 659, 784, 880, 1047, 1175, 1319 };

static void snd_win(void)
{
    S.snd_n = 0;
    for (int i = 0; i < 5; i++) snd_note(PENTA[i + 2], 70, 20);
    snd_note(PENTA[7], 180, 0);
}

static void snd_lose(void)
{
    S.snd_n = 0;
    snd_note(523, 120, 40);
    snd_note(440, 120, 40);
    snd_note(349, 260, 0);
}

static void snd_bad(void)
{
    snd_note(260, 50, 0);
}

static void view_sound(int what)
{
    if (!s_tb) return;
    switch (what) {
    case TB_SND_LAND:  snd_note(620, 14, 4); break;
    case TB_SND_FLIP:  snd_note(1400 + (rnd() % 200), 6, 2); break;
    case TB_SND_STEP:  snd_note(880, 10, 2); break;
    case TB_SND_TAKE:  snd_note(480, 26, 4); break;
    case TB_SND_CROWN: snd_note(1047, 50, 20); snd_note(1568, 90, 0); break;
    }
}

/* -------------------------------------------------------------------------- */
/* Preferences                                                                 */

static int32_t pref_i(const char *k, int32_t def, int32_t lo, int32_t hi)
{
    int32_t v = def;
    if (!aos_hal_pref_get_i32(k, &v)) return def;
    return v < lo || v > hi ? def : v;
}

static void prefs_load(void)
{
    S.game = pref_i("tab_game", TB_RV, 0, TB_GAMES - 1);
    S.mode = pref_i("tab_mode", MODE_BOT, 0, MODES - 1);
    S.level = pref_i("tab_level", 2, 1, TB_LEVELS);
    S.first = pref_i("tab_first", 0, 0, 1);
    S.sound = pref_i("tab_snd", 1, 0, 1) != 0;
    char k[16];
    for (int i = 0; i < TB_GAMES; i++) {
        snprintf(k, sizeof k, "tab_w%d", i);
        S.won[i] = pref_i(k, 0, 0, 99999);
        snprintf(k, sizeof k, "tab_d%d", i);
        S.drawn[i] = pref_i(k, 0, 0, 99999);
        snprintf(k, sizeof k, "tab_l%d", i);
        S.lost[i] = pref_i(k, 0, 0, 99999);
        snprintf(k, sizeof k, "tab_b%d", i);
        S.best[i] = pref_i(k, 0, 0, TB_LEVELS);
    }
}

static bool dev_any(void)
{
    return S.dev_auto || S.dev_play || S.dev_again || S.dev_fast || S.dev_resign || S.dev_tap >= 0 || S.dev_check ||
           S.dev_slow;
}

static void prefs_save_settings(void)
{
    if (dev_any()) return;          /* prefs.txt is shared by every simulator */
    aos_hal_pref_set_i32("tab_game", S.game);
    aos_hal_pref_set_i32("tab_mode", S.mode);
    aos_hal_pref_set_i32("tab_level", S.level);
    aos_hal_pref_set_i32("tab_first", S.first);
    aos_hal_pref_set_i32("tab_snd", S.sound ? 1 : 0);
}

static void record_result(int r)
{
    int g = S.g_game;
    char k[16];
    if (r == S.me) {
        S.won[g]++;
        if (S.level > S.best[g]) S.best[g] = S.level;
    } else if (r == -2) {
        S.drawn[g]++;
    } else {
        S.lost[g]++;
    }
    if (dev_any()) return;
    snprintf(k, sizeof k, "tab_w%d", g);
    aos_hal_pref_set_i32(k, S.won[g]);
    snprintf(k, sizeof k, "tab_d%d", g);
    aos_hal_pref_set_i32(k, S.drawn[g]);
    snprintf(k, sizeof k, "tab_l%d", g);
    aos_hal_pref_set_i32(k, S.lost[g]);
    snprintf(k, sizeof k, "tab_b%d", g);
    aos_hal_pref_set_i32(k, S.best[g]);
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
    lv_obj_set_style_bg_opa(b, LV_OPA_70, LV_STATE_PRESSED);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, (void *)ud);
    lv_obj_t *l = text_obj(b, t, aos_font_body, 0xFFFFFF);
    lv_obj_set_width(l, w - 12);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_center(l);
    if (label_out) *label_out = l;
    return b;
}

static void chip_style(lv_obj_t *b, bool on, uint32_t tint)
{
    lv_obj_set_style_bg_color(b, lv_color_hex(on ? tint : 0x2C2C2E), 0);
    lv_obj_set_style_bg_opa(b, on ? 255 : 200, 0);
    lv_obj_set_style_border_width(b, on ? 2 : 0, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_border_opa(b, LV_OPA_60, 0);
}

static void set_msg(const char *t, uint32_t col)
{
    if (!S.msg) return;
    if (strcmp(S.msg_now, t) == 0) return;
    snprintf(S.msg_now, sizeof S.msg_now, "%s", t);
    lv_label_set_text(S.msg, t);
    lv_obj_set_style_text_color(S.msg, lv_color_hex(col), 0);
}

/* -------------------------------------------------------------------------- */
/* The machine's worker                                                        */

static bool ai_poll(tab_ai_t *ai)
{
    job_t *j = (job_t *)ai->user;
    if (aos_hal_worker_should_stop() || j->cancel) return true;
    uint32_t now = now_ms();
    if (now - j->slept > 20) {
        aos_hal_worker_sleep(1);        /* the idle task, and the watchdog, need the core now and then */
        j->slept = now_ms();
    }
    return now - j->t0 >= j->budget;
}

static void ai_worker(void *arg)
{
    job_t *j = (job_t *)arg;
    while (!aos_hal_worker_should_stop()) {
        if (j->req != 1) {
            aos_hal_worker_sleep(5);
            continue;
        }
        __sync_synchronize();
        tab_ai_t ai;
        memset(&ai, 0, sizeof ai);
        ai.poll = ai_poll;
        ai.user = j;
        ai.scratch = j->scratch;
        ai.seed = j->seed;
        j->t0 = j->slept = now_ms();
        j->budget = tab_ai_budget(j->st.game, j->level);
        j->ok = tab_ai_move(&j->st, j->level, &ai, &j->out);
        j->ms = now_ms() - j->t0;
        j->nodes = ai.nodes;
        j->depth = ai.depth;
        __sync_synchronize();
        j->req = 2;
    }
}

static void ai_ask(int level)
{
    if (!S.worker) return;
    if (S.job.req == 2) S.job.req = 0;      /* the answer to a question cancelled since */
    if (S.job.req != 0) return;             /* one still running: it stops at its next poll */
    S.job.st = S.g;
    S.job.level = level;
    S.job.seed = rnd();
    S.job.cancel = false;
    S.job.id = ++S.want_id;
    __sync_synchronize();
    S.job.req = 1;
    S.thinking = true;
    S.think_from = now_ms();
}

static void ai_cancel(void)
{
    if (S.job.req == 1) S.job.cancel = true;
    S.thinking = false;
    S.want_id++;
}

/* -------------------------------------------------------------------------- */
/* The HUD                                                                     */

static void hud_sprites(void)
{
    if (S.hud_game == S.g_game && S.hud_spr[0].data) return;
    for (int i = 0; i < 2; i++) {
        tab_spr_free(&S.hud_spr[i]);
        tab_view_piece_sprite(&S.hud_spr[i], S.g_game, TB_P0 + i, HUD_D);
    }
    S.hud_game = S.g_game;
}

static void hud_update(void)
{
    if (!S.in_game) return;
    hud_sprites();
    int turn = tab_turn(&S.g);
    for (int k = 0; k < 2; k++) {
        int side = k == 0 ? S.me : S.me ^ 1;
        if (S.hud_spr[side].data) lv_image_set_src(S.box_img[k], &S.hud_spr[side].dsc);
        lv_label_set_text(S.box_name[k], k == 0 ? _("Vos") : rival_name());
        char b[16];
        snprintf(b, sizeof b, "%d", tab_count(&S.g, side));
        lv_label_set_text(S.box_val[k], b);
        bool lit = turn == side && !S.over;
        lv_obj_set_style_border_width(S.box[k], lit ? 2 : 0, 0);
        lv_obj_set_style_bg_opa(S.box[k], lit ? 255 : 160, 0);
    }
}

/* -------------------------------------------------------------------------- */
/* The turn                                                                    */

static bool my_turn(void)
{
    return S.in_game && !S.over && tab_turn(&S.g) == S.me;
}

static bool bot_turn(void)
{
    return S.in_game && !S.over && S.mode == MODE_BOT && tab_turn(&S.g) == (S.me ^ 1);
}

/* my moves are the machine's too (TB_AUTO, simulator only) */
static bool auto_turn(void)
{
    return S.dev_auto && my_turn() && (!S.dev_stop || S.g.ply < S.dev_stop);
}

static void marks_clear(void)
{
    S.v.hints = S.v.targets = S.v.movable = S.v.path_done = 0;
    S.v.sel = -1;
    S.v.hover = -1;
    S.sel_n = 0;
}

/* what the finger may do now: the moves, the hints, who must take */
static void legal_refresh(void)
{
    if (S.legal_ply == S.g.ply) return;
    S.legal_ply = S.g.ply;
    S.nlegal = tab_moves(&S.g, S.legal, TB_MAX_MOVES);
    marks_clear();
    if (!my_turn() || auto_turn()) {
        tab_view_marks_changed(&S.v);
        return;
    }
    if (S.g_game == TB_RV) {
        for (int i = 0; i < S.nlegal; i++) {
            if (S.legal[i].n) S.v.hints |= tab_bit(S.legal[i].step[0]);
        }
        S.v.hint_rgb = S.me == 0 ? 0x111111 : 0xF4F2EC;
    } else if (S.g_game == TB_DM && tab_must_take(&S.g)) {
        for (int i = 0; i < S.nlegal; i++) S.v.movable |= tab_bit(S.legal[i].step[0]);
    }
    if (S.nlegal == 1 && S.legal[0].n == 0) S.pass_at = now_ms() + PASS_MS;
    tab_view_marks_changed(&S.v);
}

static void check_over(void)
{
    if (tab_turn(&S.g) >= 0) return;
    S.over = true;
    S.end_pending = true;
    ai_cancel();
}

/* plays a move on my board: mine, the machine's, or the other watch's */
static void play_move(const tab_move_t *m, bool mine)
{
    tab_state_t before = S.g;
    uint32_t ev = tab_apply(&S.g, m);
    uint32_t now = now_ms();
    marks_clear();
    tab_view_animate(&S.v, &before, &S.g, m, view_now(now));
    S.v.nlast = m->n;
    memcpy(S.v.last, m->step, m->n);
    if (S.g_game == TB_DM) {
        S.v.nlast = m->n ? 2 : 0;
        if (m->n) {
            S.v.last[0] = m->step[0];
            S.v.last[1] = m->step[m->n - 1];
        }
    }
    tab_view_marks_changed(&S.v);
    S.legal_ply = -1;
    S.pass_at = 0;
    if (ev & TB_EV_PASS) snd_note(330, 60, 0);
    else if (S.g_game == TB_RV) snd_note(760, 12, 0);
    if (mine && link_game()) link_send_move(&before, m);
    check_over();
    hud_update();
    aos_hal_log(TAG, "ply %d: %s moved %d steps%s", S.g.ply, mine ? "me" : "them", m->n,
                (ev & TB_EV_END) ? ", end" : "");
}

static void play_mine(const tab_move_t *m)
{
    play_move(m, true);
}

/* -------------------------------------------------------------------------- */
/* The finger                                                                  */

static bool path_starts(const tab_move_t *m, const uint8_t *path, int n)
{
    return m->n >= n && memcmp(m->step, path, (size_t)n) == 0;
}

static void dm_targets(void)
{
    S.v.targets = 0;
    S.v.path_done = 0;
    S.v.sel = S.sel_n ? S.sel_path[0] : -1;
    for (int k = 1; k < S.sel_n; k++) S.v.path_done |= tab_bit(S.sel_path[k]);
    for (int i = 0; i < S.nlegal; i++) {
        if (path_starts(&S.legal[i], S.sel_path, S.sel_n) && S.legal[i].n > S.sel_n) {
            S.v.targets |= tab_bit(S.legal[i].step[S.sel_n]);
        }
    }
    tab_view_marks_changed(&S.v);
}

static bool dm_lift(int cell)
{
    for (int i = 0; i < S.nlegal; i++) {
        if (S.legal[i].step[0] == cell) {
            S.sel_n = 1;
            S.sel_path[0] = (uint8_t)cell;
            dm_targets();
            snd_note(1100, 8, 0);
            return true;
        }
    }
    return false;
}

static bool is_mine_piece(int cell)
{
    int p = tab_piece(&S.g, cell);
    if (!p) return false;
    int side = (p == TB_P0 || p == TB_K0) ? 0 : 1;
    return side == S.me;
}

static void tap_dm(int cell)
{
    if (S.sel_n == 0) {
        if (dm_lift(cell)) return;
        if (is_mine_piece(cell)) {
            set_msg(tab_must_take(&S.g) ? _("Tenés que comer") : _("Esa no se puede mover"), 0xFF9F0A);
            snd_bad();
        }
        return;
    }
    int k = S.sel_n;
    /* the next landing */
    int next = 0, last_i = -1;
    for (int i = 0; i < S.nlegal; i++) {
        if (path_starts(&S.legal[i], S.sel_path, k) && S.legal[i].n > k && S.legal[i].step[k] == cell) {
            next++;
            last_i = i;
        }
    }
    if (next) {
        S.sel_path[S.sel_n++] = (uint8_t)cell;
        /* done when one move is exactly this path */
        for (int i = 0; i < S.nlegal; i++) {
            if (S.legal[i].n == S.sel_n && path_starts(&S.legal[i], S.sel_path, S.sel_n)) {
                tab_move_t m = S.legal[i];
                play_mine(&m);
                return;
            }
        }
        (void)last_i;
        snd_note(1100, 8, 0);
        dm_targets();
        return;
    }
    /* straight to the end, when only one way gets there */
    int ends = 0, end_i = -1;
    for (int i = 0; i < S.nlegal; i++) {
        if (path_starts(&S.legal[i], S.sel_path, k) && S.legal[i].step[S.legal[i].n - 1] == cell) {
            ends++;
            end_i = i;
        }
    }
    if (ends == 1) {
        tab_move_t m = S.legal[end_i];
        play_mine(&m);
        return;
    }
    if (k == 1 && cell == S.sel_path[0]) {
        S.sel_n = 0;            /* put it back */
        dm_targets();
        return;
    }
    if (k == 1 && is_mine_piece(cell)) {
        S.sel_n = 0;
        if (!dm_lift(cell)) {
            dm_targets();
            set_msg(tab_must_take(&S.g) ? _("Tenés que comer") : _("Esa no se puede mover"), 0xFF9F0A);
            snd_bad();
        }
        return;
    }
    snd_bad();
}

static void tap_cell(int cell)
{
    if (!my_turn() || auto_turn() || S.overlay != OV_NONE || tab_view_busy(&S.v) || S.pass_at) return;
    legal_refresh();
    if (S.g_game == TB_C4) {
        for (int i = 0; i < S.nlegal; i++) {
            if (S.legal[i].step[0] % C4W == cell) {
                tab_move_t m = S.legal[i];
                play_mine(&m);
                return;
            }
        }
        snd_bad();
        return;
    }
    if (S.g_game == TB_RV) {
        for (int i = 0; i < S.nlegal; i++) {
            if (S.legal[i].n && S.legal[i].step[0] == cell) {
                tab_move_t m = S.legal[i];
                play_mine(&m);
                return;
            }
        }
        snd_bad();
        return;
    }
    tap_dm(cell);
}

static void canvas_point(lv_event_t *e, int *x, int *y)
{
    (void)e;
    lv_point_t p = { 0, 0 };
    lv_indev_t *in = lv_indev_active();
    if (in) lv_indev_get_point(in, &p);
    lv_area_t co;
    lv_obj_get_coords(S.canvas, &co);
    *x = p.x - co.x1;
    *y = p.y - co.y1;
}

static void canvas_cb(lv_event_t *e)
{
    if (!s_tb || S.closing || S.scr != SCR_GAME) return;
    lv_event_code_t code = lv_event_get_code(e);
    int x, y;
    canvas_point(e, &x, &y);
    int cell = tab_view_hit(&S.v, x, y);
    if (S.g_game == TB_C4 && (code == LV_EVENT_PRESSED || code == LV_EVENT_PRESSING)) {
        int h = my_turn() && !auto_turn() && S.overlay == OV_NONE ? cell : -1;
        if (h != S.v.hover) {
            S.v.hover = h;
            S.v.hover_piece = TB_P0 + S.me;
            tab_view_marks_changed(&S.v);
        }
        return;
    }
    if (code == LV_EVENT_PRESS_LOST || code == LV_EVENT_RELEASED) {
        if (S.v.hover >= 0 && code == LV_EVENT_PRESS_LOST) {
            S.v.hover = -1;
            tab_view_marks_changed(&S.v);
        }
        return;
    }
    if (code != LV_EVENT_CLICKED) return;
    if (S.g_game == TB_C4 && S.v.hover >= 0) cell = S.v.hover;
    S.v.hover = -1;
    tab_view_marks_changed(&S.v);
    if (cell >= 0) tap_cell(cell);
}

/* -------------------------------------------------------------------------- */
/* The game                                                                    */

static void game_begin(int game, int me)
{
    ai_cancel();
    S.g_game = game;
    S.me = me;
    tab_init(&S.g, game);
    S.in_game = true;
    S.over = S.end_pending = false;
    S.end_at = 0;
    S.resigned = -1;
    S.legal_ply = -1;
    S.pass_at = 0;
    S.looking = false;
    marks_clear();
    bool flip = game == TB_DM && me == 1;
    uint32_t t0 = now_ms();
    if (!tab_view_setup(&S.v, game, flip)) aos_hal_log(TAG, "no memory for the board");
    aos_hal_log(TAG, "board painted in %u ms", (unsigned)(now_ms() - t0));
    tab_view_show(&S.v, &S.g);
    S.scr = SCR_GAME;
    lv_obj_add_flag(S.menu, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(S.gamescr, LV_OBJ_FLAG_HIDDEN);
    if (S.overlay != OV_NONE) ov_close();
    S.msg_now[0] = 0;
    hud_update();
    aos_hal_log(TAG, "game %s, me side %d, %s", tab_game_name(game), me, S.mode == MODE_LINK ? "link" : "machine");
}

static void game_start_local(void)
{
    game_begin(S.game, S.first == 0 ? 0 : 1);
}

static void go_menu(void)
{
    ai_cancel();
    if (S.mode == MODE_LINK) link_down();
    S.in_game = false;
    S.scr = SCR_MENU;
    if (S.overlay != OV_NONE) ov_close();
    lv_obj_add_flag(S.gamescr, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(S.menu, LV_OBJ_FLAG_HIDDEN);
    menu_refresh();
}

static void status_tick(uint32_t now)
{
    if (!S.in_game || S.over) return;
    char b[96];
    int turn = tab_turn(&S.g);
    if (S.pass_at && turn == S.me) {
        set_msg(_("No tenés jugadas: pasás"), 0xFF9F0A);
        return;
    }
    if (turn == S.me) {
        if (auto_turn()) {
            set_msg(_("Juega solo..."), 0x8E8E93);
        } else if (S.g_game == TB_DM && tab_must_take(&S.g)) {
            set_msg(_("Tenés que comer"), 0xFF9F0A);
        } else if (S.g_game == TB_C4) {
            set_msg(_("Tu turno: tocá una columna"), 0xFFFFFF);
        } else {
            set_msg(_("Tu turno"), 0xFFFFFF);
        }
        return;
    }
    if (S.mode == MODE_BOT) {
        int dots = (int)((now / 350) % 4);
        if (S.thinking && S.job.req == 2 && S.job.ok && S.job.out.n == 0) {
            set_msg(_("El reloj no tiene jugadas: pasa"), 0xFF9F0A);
            return;
        }
        snprintf(b, sizeof b, "%s%.*s", _("El reloj piensa"), dots, "...");
        set_msg(b, 0x8E8E93);
        return;
    }
    snprintf(b, sizeof b, _("Juega %s..."), rival_name());
    set_msg(b, 0x8E8E93);
}

/* the machine's side, and mine when it plays by itself */
static void machine_tick(uint32_t now)
{
    if (!S.in_game || S.over) return;
    if (S.overlay == OV_PAUSE && !link_game()) return;        /* paused: it waits */
    if (tab_view_busy(&S.v)) return;
    bool bot = bot_turn(), mine_auto = auto_turn();
    if (!bot && !mine_auto) return;
    int level = bot ? S.level : S.dev_auto;
    if (!S.thinking) {
        ai_ask(level);
        return;
    }
    if (S.job.req != 2) return;
    uint32_t min = S.dev_fast ? 120 : (S.job.ok && S.job.out.n == 0 ? PASS_MS : MIN_THINK);
    if (now - S.think_from < min) return;
    __sync_synchronize();
    bool fresh = S.job.id == S.want_id;
    tab_move_t m = S.job.out;
    bool ok = S.job.ok;
    aos_hal_log(TAG, "ai %s level %d: %u ms, depth %d, %u nodes", tab_game_name(S.g_game), S.job.level,
                (unsigned)S.job.ms, S.job.depth, (unsigned)S.job.nodes);
    S.job.req = 0;
    S.thinking = false;
    if (!fresh || !ok || !tab_legal(&S.g, &m)) return;
    play_move(&m, mine_auto);
}

static void human_tick(uint32_t now)
{
    if (!my_turn() || auto_turn() || tab_view_busy(&S.v)) return;
    legal_refresh();
    if (S.pass_at && (int32_t)(now - S.pass_at) >= 0 && S.overlay == OV_NONE) {
        S.pass_at = 0;
        tab_move_t pass;
        memset(&pass, 0, sizeof pass);
        play_mine(&pass);
        return;
    }
    if (S.dev_tap >= 0 && S.overlay == OV_NONE) {
        int c = S.dev_tap;
        S.dev_tap = -1;
        if (c == 99 && S.nlegal && S.legal[0].n) {
            c = S.legal[0].step[0];         /* the first piece that may move */
            if (S.g_game == TB_C4) c %= C4W;
        }
        if (tab_must_take(&S.g)) aos_hal_log(TAG, "must take at ply %d", S.g.ply);
        tap_cell(c);
    }
    if (S.dev_resign && S.g.ply >= S.dev_resign && S.overlay == OV_NONE) {
        S.dev_resign = 0;
        S.resigned = S.me;
        if (link_game()) link_send_match(TBL_RESIGN);
        S.over = S.end_pending = true;
    }
}

static void end_tick(uint32_t now)
{
    if (!S.in_game || !S.over) return;
    if (S.end_pending && !tab_view_busy(&S.v)) {
        S.end_pending = false;
        uint8_t w[4];
        if (S.resigned < 0 && tab_win_cells(&S.g, w)) {
            memcpy(S.v.win_cells, w, 4);
            S.v.win = true;
            S.v.dim_others = true;
            S.v.win_t0 = view_now(now);
            tab_view_marks_changed(&S.v);
        }
        int r = S.resigned >= 0 ? (S.resigned ^ 1) : tab_result(&S.g, NULL);
        aos_hal_log(TAG, "over: %s, winner side %d (me %d), ply %d, hash %08x", tab_game_name(S.g_game), r, S.me,
                    S.g.ply, (unsigned)tab_hash(&S.g));
        if (r == S.me) snd_win();
        else if (r >= 0) snd_lose();
        else snd_note(660, 120, 0);
        char b[96];
        if (r == S.me) snprintf(b, sizeof b, "%s", _("¡Ganaste!"));
        else if (r == -2) snprintf(b, sizeof b, "%s", _("Empate"));
        else if (S.mode == MODE_LINK) snprintf(b, sizeof b, _("Ganó %s"), rival_name());
        else snprintf(b, sizeof b, "%s", _("Ganó el reloj"));
        set_msg(b, r == S.me ? C_TURN : 0xFFFFFF);
        if (S.mode == MODE_BOT) record_result(r);
        else if (r == S.me) S.lk.wins_me++;
        else if (r >= 0) S.lk.wins_them++;
        hud_update();
        S.end_at = now + (S.v.win ? 1500 : 900);
    }
    if (S.end_at && (int32_t)(now - S.end_at) >= 0 && S.overlay == OV_NONE && !S.looking) {
        S.end_at = 0;
        ov_open_end();
    }
}

/* -------------------------------------------------------------------------- */
/* Panels                                                                      */

static void ov_btn_cb(lv_event_t *e);

static void ov_panel(int y, int h, bool dim)
{
    lv_obj_remove_flag(S.dim, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_opa(S.dim, dim ? 150 : 0, 0);
    lv_obj_move_to_index(S.dim, -1);
    lv_obj_set_pos(S.panel, 34, y);
    lv_obj_set_size(S.panel, 300, h);
    lv_obj_add_flag(S.ov_text, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < 4; i++) lv_obj_add_flag(S.ov_btn[i], LV_OBJ_FLAG_HIDDEN);
    S.ov_nbtn = 0;
}

static void ov_add_btn(const char *t, int act, uint32_t col, int x, int y, int w)
{
    int k = S.ov_nbtn++;
    lv_obj_set_pos(S.ov_btn[k], x, y);
    lv_obj_set_size(S.ov_btn[k], w, 48);
    lv_obj_set_style_bg_color(S.ov_btn[k], lv_color_hex(col), 0);
    lv_obj_set_width(S.ov_btn_l[k], w - 12);
    lv_label_set_text(S.ov_btn_l[k], t);
    lv_obj_center(S.ov_btn_l[k]);
    lv_obj_remove_flag(S.ov_btn[k], LV_OBJ_FLAG_HIDDEN);
    S.ov_act[k] = act;
}

static void ov_text_at(const char *t, int y)
{
    lv_label_set_text(S.ov_text, t);
    lv_obj_set_pos(S.ov_text, 10, y);
    lv_obj_remove_flag(S.ov_text, LV_OBJ_FLAG_HIDDEN);
}

/* the title in the big letters when it fits on one line, else in the body's */
static void ov_title(const char *t)
{
    lv_point_t sz;
    lv_text_get_size(&sz, t, aos_font_title, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    lv_obj_set_style_text_font(S.ov_title, sz.x > 276 ? aos_font_body : aos_font_title, 0);
    lv_label_set_text(S.ov_title, t);
}

static void ov_close(void)
{
    S.overlay = OV_NONE;
    lv_obj_add_flag(S.dim, LV_OBJ_FLAG_HIDDEN);
}

static void ov_open_pause(void)
{
    if (S.overlay != OV_NONE || !S.in_game) return;
    if (S.over) {
        S.looking = false;
        ov_open_end();
        return;
    }
    S.overlay = OV_PAUSE;
    ov_panel(74, 300, true);
    ov_title(_("Pausa"));
    ov_add_btn(_("Seguir"), ACT_RESUME, C_GREEN, 30, 64, 240);
    ov_add_btn(_("Abandonar"), ACT_RESIGN, 0x3A3A3C, 30, 122, 240);
    ov_add_btn(_("Menú"), ACT_MENU, 0x3A3A3C, 30, 180, 240);
    ov_add_btn(S.sound ? _("Sonido: sí") : _("Sonido: no"), ACT_SOUND, 0x3A3A3C, 30, 238, 240);
}

static void ov_open_end(void)
{
    S.overlay = OV_END;
    S.ov_t0 = now_ms();
    ov_panel(200, 184, false);
    int r = S.resigned >= 0 ? (S.resigned ^ 1) : tab_result(&S.g, NULL);
    const char *why = NULL;
    tab_result(&S.g, &why);
    const char *title;
    char b[200], t[96];
    if (r == S.me) title = _("¡Ganaste!");
    else if (r == -2) title = _("Empate");
    else if (S.mode == MODE_LINK) {
        snprintf(t, sizeof t, _("Ganó %s"), rival_name());
        title = t;
    } else title = _("Ganó el reloj");
    ov_title(title);
    if (S.resigned == S.me) snprintf(b, sizeof b, "%s", _("Abandonaste"));
    else if (S.resigned >= 0) snprintf(b, sizeof b, _("%s abandonó"), rival_name());
    else snprintf(b, sizeof b, "%s", why ? _(why) : "");
    size_t n = strlen(b);
    if (S.g_game == TB_RV) {
        snprintf(b + n, sizeof b - n, "%s%d - %d", n ? " · " : "", tab_count(&S.g, S.me), tab_count(&S.g, S.me ^ 1));
    }
    n = strlen(b);
    if (S.mode == MODE_LINK) {
        snprintf(b + n, sizeof b - n, "\n%s %d - %d", _("Partidas"), S.lk.wins_me, S.lk.wins_them);
        if (S.lk.again_them && !S.lk.again_me) {
            n = strlen(b);
            snprintf(b + n, sizeof b - n, "\n");
            n = strlen(b);
            snprintf(b + n, sizeof b - n, _("%s quiere otra"), rival_name());
        }
    } else {
        snprintf(b + n, sizeof b - n, "\n%s: %s", _("Nivel"), _(LEVEL_NAME[S.level - 1]));
    }
    ov_text_at(b, 50);
    ov_add_btn(S.mode == MODE_LINK ? _("Revancha") : _("Otra"), ACT_AGAIN, C_GREEN, 14, 124, 132);
    ov_add_btn(_("Menú"), ACT_MENU, 0x3A3A3C, 154, 124, 132);
}

static void ov_open_lobby(void)
{
    S.overlay = OV_LOBBY;
    ov_panel(110, 220, true);
    ov_title(_("De a dos"));
    ov_text_at(S.lk.up ? _("Buscando al otro reloj...") : _("El enlace no arrancó"), 66);
    ov_add_btn(_("Cancelar"), ACT_CANCEL, 0x3A3A3C, 60, 150, 180);
}

static void ov_open_gone(const char *text)
{
    if (S.overlay == OV_PAUSE || S.overlay == OV_END) ov_close();
    S.overlay = OV_GONE;
    ov_panel(110, 220, true);
    ov_title(_("Se cortó"));
    ov_text_at(text, 66);
    ov_add_btn(_("Menú"), ACT_MENU, 0x3A3A3C, 60, 150, 180);
    S.lk.playing = false;
    ai_cancel();
    aos_hal_beep(200, 200);
}

static void lobby_text(const char *t)
{
    if (S.overlay == OV_LOBBY) lv_label_set_text(S.ov_text, t);
}

static void again_cb(void)
{
    if (S.mode != MODE_LINK) {
        game_start_local();
        return;
    }
    if (!S.lk.playing || S.lk.again_me) return;
    S.lk.again_me = true;
    link_send_match(TBL_AGAIN);
    char b[80];
    snprintf(b, sizeof b, _("Esperando a %s..."), rival_name());
    lv_label_set_text(S.ov_text, b);
    lv_obj_add_flag(S.ov_btn[0], LV_OBJ_FLAG_HIDDEN);
}

static void resign_cb(void)
{
    if (!S.in_game || S.over) return;
    ov_close();
    S.resigned = S.me;
    if (link_game()) link_send_match(TBL_RESIGN);
    S.over = S.end_pending = true;
    ai_cancel();
}

static void ov_btn_cb(lv_event_t *e)
{
    if (!s_tb || S.closing) return;
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    if (k < 0 || k >= S.ov_nbtn) return;
    aos_hal_beep(1200, 10);
    switch (S.ov_act[k]) {
    case ACT_RESUME:
        ov_close();
        break;
    case ACT_AGAIN:
        again_cb();
        break;
    case ACT_RESIGN:
        resign_cb();
        break;
    case ACT_MENU:
    case ACT_CANCEL:
        go_menu();
        break;
    case ACT_SOUND:
        S.sound = !S.sound;
        prefs_save_settings();
        lv_label_set_text(S.ov_btn_l[k], S.sound ? _("Sonido: sí") : _("Sonido: no"));
        break;
    }
}

/* a tap on the board's empty space under the results: put them away to look */
static void dim_cb(lv_event_t *e)
{
    (void)e;
    if (!s_tb || S.closing || S.overlay != OV_END) return;
    S.looking = true;
    ov_close();
    set_msg(_("Tocá la pausa para volver"), 0x8E8E93);
}

/* -------------------------------------------------------------------------- */
/* Two watches                                                                 */

static void link_send_hello(void)
{
    aos_link_stats_t st;
    aos_hal_link_stats(&st);
    tbl_hello_t h = { .type = TBL_HELLO, .proto = TBL_PROTO, .nonce = S.lk.nonce, .game = (uint8_t)S.game };
    memcpy(h.mac, st.own_mac, 6);
    aos_hal_link_send_partner(&h, sizeof h);
}

static void link_send_move(const tab_state_t *before, const tab_move_t *m)
{
    tbl_move_t f;
    memset(&f, 0, sizeof f);
    f.type = TBL_MOVE;
    f.proto = TBL_PROTO;
    f.match = S.lk.match;
    f.side = (uint8_t)S.me;
    f.ply = before->ply;
    f.hash = tab_hash(before);
    f.n = m->n;
    memcpy(f.step, m->step, m->n);
    S.lk.tx = f;
    S.lk.tx_pending = !aos_hal_link_send_reliable(&f, sizeof f);
    if (S.lk.tx_pending) aos_hal_log(TAG, "move queued: the channel is full");
}

static void link_send_match(int type)
{
    tbl_match_t m = { .type = (uint8_t)type, .proto = TBL_PROTO, .match = S.lk.match };
    aos_hal_link_send_reliable(&m, sizeof m);
}

static void link_down(void)
{
    if (!S.lk.up) return;
    uint8_t bye[2] = { TBL_BYE, TBL_PROTO };
    for (int i = 0; i < 3; i++) aos_hal_link_send_partner(bye, sizeof bye);
    aos_hal_link_offer("");
    aos_hal_link_stop();
    memset(&S.lk, 0, sizeof S.lk);
}

/* The waiting room: the radio first, then who is out there. */
static void link_enter(void)
{
    if (!S.lk.up) {
        S.lk.up = aos_hal_link_start();
        if (S.lk.up) aos_hal_link_offer(TBL_APP);
    }
    uint32_t now = now_ms();
    S.lk.role_known = S.lk.playing = S.lk.start_sent = false;
    S.lk.their_nonce = 0;
    S.lk.nonce = ((now * 2654435761u) ^ rnd()) | 1u;
    S.lk.enter_ms = S.lk.away_ms = now;
    S.lk.hello_ms = 0;
    S.lk.match = 0;
    S.lk.in_head = S.lk.in_tail = 0;
    S.lk.wins_me = S.lk.wins_them = 0;
    S.lk.tx_pending = false;
    if (S.lk.up) aos_hal_link_reliable_reset();
    ov_open_lobby();
}

static void link_gone(const char *fmt)
{
    if (S.overlay == OV_GONE) return;
    char b[96];
    snprintf(b, sizeof b, fmt, rival_name());
    aos_hal_log(TAG, "link: %s", b);
    if (S.overlay == OV_LOBBY) {
        S.lk.role_known = S.lk.start_sent = false;
        S.lk.their_nonce = 0;
        lobby_text(b);
        return;
    }
    ov_open_gone(b);
}

/* host: a new game for both, from my menu's game */
static void host_start(void)
{
    S.lk.match++;
    S.lk.host_side = S.lk.match == 1 ? (uint8_t)(rnd() & 1) : (uint8_t)(S.lk.host_side ^ 1);
    tbl_start_t m = { .type = TBL_START, .proto = TBL_PROTO, .host_nonce = S.lk.nonce,
                      .guest_nonce = S.lk.their_nonce, .game = (uint8_t)S.game, .host_side = S.lk.host_side,
                      .match = S.lk.match };
    if (!aos_hal_link_send_reliable(&m, sizeof m)) {
        S.lk.match--;
        return;
    }
    S.lk.start_sent = true;
    S.lk.game = m.game;
    S.lk.again_me = S.lk.again_them = false;
    S.lk.in_head = S.lk.in_tail = 0;
}

static void link_play(void)
{
    S.lk.playing = true;
    S.lk.again_me = S.lk.again_them = false;
    S.lk.in_head = S.lk.in_tail = 0;
    S.lk.tx_pending = false;
    int me = S.lk.is_host ? S.lk.host_side : S.lk.host_side ^ 1;
    game_begin(S.lk.game, me);
}

static void link_frame(const uint8_t *d, int len, bool reliable)
{
    if (len < 2 || d[1] != TBL_PROTO) return;
    switch (d[0]) {
    case TBL_HELLO: {
        if (len < (int)sizeof(tbl_hello_t)) return;
        tbl_hello_t h;
        memcpy(&h, d, sizeof h);
        if (S.lk.playing && S.lk.their_nonce && h.nonce != S.lk.their_nonce) {
            link_gone(_("%s salió del juego"));     /* they left and came back */
            return;
        }
        if (S.overlay != OV_LOBBY) return;
        bool fresh = h.nonce != S.lk.their_nonce;
        S.lk.their_nonce = h.nonce;
        if (!S.lk.role_known) {
            aos_link_stats_t st;
            aos_hal_link_stats(&st);
            S.lk.is_host = memcmp(st.own_mac, h.mac, 6) < 0;
            S.lk.role_known = true;
            link_send_hello();                      /* so the other decides too */
            aos_hal_log(TAG, "link: %s", S.lk.is_host ? "host" : "guest");
        }
        if (S.lk.is_host && (fresh || !S.lk.start_sent)) host_start();
        break;
    }
    case TBL_START: {
        if (!reliable || len < (int)sizeof(tbl_start_t)) return;
        tbl_start_t m;
        memcpy(&m, d, sizeof m);
        if (m.guest_nonce != S.lk.nonce) return;    /* a game for an older me */
        if (S.overlay != OV_LOBBY && !(S.lk.playing && S.over)) return;
        S.lk.their_nonce = m.host_nonce;            /* the START may overtake the host's HELLO */
        if (!S.lk.role_known) aos_hal_log(TAG, "link: guest");
        S.lk.is_host = false;
        S.lk.role_known = true;
        S.lk.match = m.match;
        S.lk.host_side = m.host_side & 1;
        S.lk.game = m.game < TB_GAMES ? m.game : TB_RV;
        tbl_ready_t r = { .type = TBL_READY, .proto = TBL_PROTO, .host_nonce = m.host_nonce, .match = m.match };
        aos_hal_link_send_reliable(&r, sizeof r);
        link_play();
        break;
    }
    case TBL_READY: {
        if (!reliable || !S.lk.is_host || !S.lk.start_sent || len < (int)sizeof(tbl_ready_t)) return;
        tbl_ready_t r;
        memcpy(&r, d, sizeof r);
        if (r.host_nonce != S.lk.nonce || r.match != S.lk.match) return;
        S.lk.start_sent = false;
        link_play();
        break;
    }
    case TBL_MOVE: {
        if (!reliable || !S.lk.playing || len < (int)sizeof(tbl_move_t)) return;
        tbl_move_t f;
        memcpy(&f, d, sizeof f);
        if (f.match != S.lk.match) return;
        uint8_t next = (uint8_t)((S.lk.in_head + 1) % TBL_INBOX);
        if (next == S.lk.in_tail) {
            link_gone(_("Se desincronizó con %s"));
            return;
        }
        S.lk.in[S.lk.in_head] = f;
        S.lk.in_head = next;
        break;
    }
    case TBL_AGAIN: {
        if (!reliable || !S.lk.playing || len < (int)sizeof(tbl_match_t)) return;
        tbl_match_t m;
        memcpy(&m, d, sizeof m);
        if (m.match != S.lk.match) return;
        S.lk.again_them = true;
        if (S.overlay == OV_END && !S.lk.again_me) {
            char b[80];
            snprintf(b, sizeof b, _("%s quiere otra"), rival_name());
            set_msg(b, C_THEM);
            ov_open_end();
        }
        break;
    }
    case TBL_RESIGN: {
        if (!reliable || !S.lk.playing || len < (int)sizeof(tbl_match_t)) return;
        tbl_match_t m;
        memcpy(&m, d, sizeof m);
        if (m.match != S.lk.match || S.over) return;
        S.resigned = S.me ^ 1;
        S.over = S.end_pending = true;
        break;
    }
    case TBL_BYE:
        if (S.lk.playing || S.lk.role_known) link_gone(_("%s salió del juego"));
        break;
    }
}

/* one move that came over the link, played when the board is quiet */
static void link_apply(void)
{
    if (!S.lk.playing || S.over || tab_view_busy(&S.v)) return;
    if (S.lk.in_head == S.lk.in_tail) return;
    tbl_move_t f = S.lk.in[S.lk.in_tail];
    S.lk.in_tail = (uint8_t)((S.lk.in_tail + 1) % TBL_INBOX);
    tab_move_t m;
    memset(&m, 0, sizeof m);
    m.n = f.n <= TB_MAX_STEPS ? f.n : TB_MAX_STEPS;
    memcpy(m.step, f.step, m.n);
    uint32_t h = tab_hash(&S.g);
    if (f.side != (S.me ^ 1) || tab_turn(&S.g) != f.side || f.ply != S.g.ply || f.hash != h || !tab_legal(&S.g, &m)) {
        aos_hal_log(TAG, "desync: side %d turn %d ply %u/%u hash %08x/%08x", f.side, tab_turn(&S.g), f.ply, S.g.ply,
                    (unsigned)f.hash, (unsigned)h);
        link_gone(_("Se desincronizó con %s"));
        return;
    }
    play_move(&m, false);
}

static void link_tick(uint32_t now)
{
    if (!S.lk.up) return;
    aos_link_frame_t fr;
    while (aos_hal_link_recv_reliable(&fr) > 0) link_frame(fr.data, fr.len, true);
    while (aos_hal_link_recv(&fr) > 0) link_frame(fr.data, fr.len, false);
    if (!S.lk.up) return;
    if (aos_hal_link_reliable_lost()) {
        aos_hal_link_reliable_reset();
        if (S.lk.playing) link_gone(_("Sin señal de %s"));
    }

    aos_link_partner_t p;
    if (aos_hal_link_partner(&p) && p.valid) {
        S.lk.have_partner = true;
        memcpy(S.lk.their_mac, p.mac, 6);
        if (strcmp(S.lk.name, p.name) != 0) {
            snprintf(S.lk.name, sizeof S.lk.name, "%s", p.name);
            hud_update();
        }
    }

    if (S.overlay == OV_LOBBY) {
        if (!S.lk.have_partner) {
            if (now - S.lk.enter_ms > 2000) lobby_text(_("Sin pareja: apareá los relojes en Enlace"));
            return;
        }
        if (now - S.lk.hello_ms > 400) {
            S.lk.hello_ms = now;
            link_send_hello();
        }
        if (!S.lk.role_known || (S.lk.is_host && S.lk.start_sent)) {
            char b[80];
            snprintf(b, sizeof b, _("Esperando a %s..."), rival_name());
            lobby_text(b);
        }
        return;
    }

    if (!S.lk.playing) return;

    if (S.lk.tx_pending) S.lk.tx_pending = !aos_hal_link_send_reliable(&S.lk.tx, sizeof S.lk.tx);

    /* the host starts the next game when both asked for it */
    if (S.lk.is_host && S.over && S.lk.again_me && S.lk.again_them && !S.lk.start_sent) host_start();

    /* the other watch left the app: its beacon stops offering us. The one
     * waiting for a move has nothing pending of its own, so this, not
     * reliable_lost(), is what tells it (HANDOFF-LINK 5 bis). */
    aos_link_neighbour_t nb[AOS_LINK_NEIGHBOURS];
    int n = aos_hal_link_neighbours(nb, AOS_LINK_NEIGHBOURS);
    bool offering = false;
    for (int i = 0; i < n; i++) {
        if (memcmp(nb[i].mac, S.lk.their_mac, 6) == 0 && strcmp(nb[i].app, TBL_APP) == 0) offering = true;
    }
    if (offering) S.lk.away_ms = now;
    else if (now - S.lk.away_ms > 6000) link_gone(_("%s salió del juego"));

    link_apply();
}

/* -------------------------------------------------------------------------- */
/* The menu                                                                    */

static void game_cb(lv_event_t *e)
{
    if (!s_tb || S.closing) return;
    S.game = (int)(intptr_t)lv_event_get_user_data(e);
    aos_hal_beep(1100, 8);
    prefs_save_settings();
    menu_refresh();
}

static void mode_cb(lv_event_t *e)
{
    if (!s_tb || S.closing) return;
    S.mode = (int)(intptr_t)lv_event_get_user_data(e);
    aos_hal_beep(1100, 8);
    prefs_save_settings();
    menu_refresh();
}

static void first_cb(lv_event_t *e)
{
    if (!s_tb || S.closing) return;
    S.first = (int)(intptr_t)lv_event_get_user_data(e);
    aos_hal_beep(1100, 8);
    prefs_save_settings();
    menu_refresh();
}

static void level_cb(lv_event_t *e)
{
    if (!s_tb || S.closing) return;
    int d = (int)(intptr_t)lv_event_get_user_data(e);
    S.level = (S.level - 1 + d + TB_LEVELS) % TB_LEVELS + 1;
    aos_hal_beep(1100, 8);
    prefs_save_settings();
    menu_refresh();
}

static void play_cb(lv_event_t *e)
{
    (void)e;
    if (!s_tb || S.closing || S.overlay != OV_NONE) return;
    aos_hal_beep(1400, 15);
    if (S.mode == MODE_LINK) link_enter();
    else game_start_local();
}

static void pause_cb(lv_event_t *e)
{
    (void)e;
    if (!s_tb || S.closing) return;
    if (S.overlay == OV_NONE) ov_open_pause();
}

static void menu_refresh(void)
{
    for (int i = 0; i < TB_GAMES; i++) chip_style(S.m_game[i], i == S.game, 0x0A6CD6);
    for (int i = 0; i < MODES; i++) chip_style(S.m_mode[i], i == S.mode, i ? 0x7D3CC8 : 0xC77700);
    for (int i = 0; i < 2; i++) chip_style(S.m_first[i], i == S.first, 0x0A6CD6);
    bool bot = S.mode == MODE_BOT;
    char b[96];
    if (bot) {
        lv_obj_remove_flag(S.m_lvl, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(S.m_firstrow, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(S.m_hint, LV_OBJ_FLAG_HIDDEN);
        uint32_t ms = tab_ai_budget(S.game, S.level);
        snprintf(b, sizeof b, "%s · %u,%u s", _(LEVEL_NAME[S.level - 1]), (unsigned)(ms / 1000),
                 (unsigned)(ms % 1000 / 100));
        lv_label_set_text(S.m_lvl_name, b);
        int g = S.game;
        snprintf(b, sizeof b, "%s %d · %s %d · %s %d", _("Ganadas"), (int)S.won[g], _("Empates"), (int)S.drawn[g],
                 _("Perdidas"), (int)S.lost[g]);
        if (S.best[g]) {
            size_t n = strlen(b);
            snprintf(b + n, sizeof b - n, "\n%s: %s", _("Le ganaste hasta"), _(LEVEL_NAME[S.best[g] - 1]));
        }
        lv_label_set_text(S.m_record, b);
    } else {
        lv_obj_add_flag(S.m_lvl, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(S.m_firstrow, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(S.m_hint, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(S.m_hint, _("Con los relojes apareados en Enlace. El juego lo elige el anfitrión; los colores se sortean y se alternan."));
        lv_label_set_text(S.m_record, "");
    }
}

static void menu_build(lv_obj_t *root)
{
    S.menu = box_obj(root, 0, 0, AOS_SCREEN_W, AOS_SCREEN_H, 0, 0, 0);
    text_box(S.menu, _("Tablero"), aos_font_title, 0xFFFFFF, 60, 8, 248);

    lv_obj_t *l;
    for (int i = 0; i < TB_GAMES; i++) {
        int x = 10 + i * 120;
        S.m_game[i] = button(S.menu, _(tab_game_name(i)), x, 48, 108, 140, 0x2C2C2E, game_cb, i, &l);
        lv_obj_set_style_text_font(l, aos_font_small, 0);
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(l, 100);
        lv_obj_align(l, LV_ALIGN_BOTTOM_MID, 0, -6);
        if (S.thumb[i]) {
            lv_obj_t *im = lv_image_create(S.m_game[i]);
            lv_image_set_src(im, &S.thumb_dsc[i]);
            lv_obj_align(im, LV_ALIGN_TOP_MID, 0, 6);
            lv_obj_remove_flag(im, LV_OBJ_FLAG_CLICKABLE);
        }
    }
    for (int i = 0; i < MODES; i++) {
        S.m_mode[i] = button(S.menu, _(MODE_NAME[i]), 10 + i * 178, 196, 170, 42, 0x2C2C2E, mode_cb, i, &l);
    }
    S.m_lvl = box_obj(S.menu, 10, 246, 348, 42, 0, 0, 0);
    button(S.m_lvl, LV_SYMBOL_LEFT, 0, 0, 56, 42, 0x2C2C2E, level_cb, -1, &l);
    button(S.m_lvl, LV_SYMBOL_RIGHT, 292, 0, 56, 42, 0x2C2C2E, level_cb, 1, &l);
    S.m_lvl_name = text_box(S.m_lvl, "", aos_font_body, 0xFF9F0A, 58, 10, 232);
    S.m_firstrow = box_obj(S.menu, 10, 294, 348, 38, 0, 0, 0);
    S.m_first[0] = button(S.m_firstrow, _("Empezás vos"), 0, 0, 170, 38, 0x2C2C2E, first_cb, 0, &l);
    lv_obj_set_style_text_font(l, aos_font_small, 0);
    S.m_first[1] = button(S.m_firstrow, _("Empieza el reloj"), 178, 0, 170, 38, 0x2C2C2E, first_cb, 1, &l);
    lv_obj_set_style_text_font(l, aos_font_small, 0);
    S.m_hint = text_box(S.menu, "", aos_font_small, 0x8E8E93, 20, 250, 328);
    lv_label_set_long_mode(S.m_hint, LV_LABEL_LONG_WRAP);
    button(S.menu, _("Jugar"), 84, 340, 200, 48, C_GREEN, play_cb, 0, NULL);
    S.m_record = text_box(S.menu, "", aos_font_small, 0x8E8E93, 10, 396, 348);
    lv_label_set_long_mode(S.m_record, LV_LABEL_LONG_WRAP);
}

/* -------------------------------------------------------------------------- */
/* The game's screen                                                           */

static void game_build(lv_obj_t *root)
{
    S.gamescr = box_obj(root, 0, 0, AOS_SCREEN_W, AOS_SCREEN_H, 0, 0, 0);
    lv_obj_add_flag(S.gamescr, LV_OBJ_FLAG_HIDDEN);

    S.canvas = lv_canvas_create(S.gamescr);
    lv_canvas_set_buffer(S.canvas, S.v.fb.px, TB_BW, TB_BH, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_size(S.canvas, TB_BW, TB_BH);
    lv_obj_set_pos(S.canvas, BOARD_X, BOARD_Y);
    lv_image_set_antialias(S.canvas, false);
    lv_obj_remove_flag(S.canvas, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(S.canvas, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(S.canvas, canvas_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(S.canvas, canvas_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(S.canvas, canvas_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(S.canvas, canvas_cb, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_add_event_cb(S.canvas, canvas_cb, LV_EVENT_CLICKED, NULL);
    S.v.canvas = S.canvas;

    for (int k = 0; k < 2; k++) {
        int x = k ? 214 : 4;
        S.box[k] = box_obj(S.gamescr, x, 3, 150, 32, k ? 0x3A2A12 : 0x12263F, 160, 16);
        lv_obj_set_style_border_color(S.box[k], lv_color_hex(C_TURN), 0);
        S.box_img[k] = lv_image_create(S.box[k]);
        lv_obj_set_pos(S.box_img[k], 3, 1);
        lv_obj_remove_flag(S.box_img[k], LV_OBJ_FLAG_CLICKABLE);
        S.box_name[k] = text_obj(S.box[k], "", aos_font_small, 0xFFFFFF);
        lv_obj_set_pos(S.box_name[k], 31, 6);
        lv_obj_set_width(S.box_name[k], 84);
        lv_label_set_long_mode(S.box_name[k], LV_LABEL_LONG_DOT);
        S.box_val[k] = text_obj(S.box[k], "", aos_font_body, 0xFFFFFF);
        lv_obj_set_width(S.box_val[k], 30);
        lv_obj_set_style_text_align(S.box_val[k], LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_pos(S.box_val[k], 114, 4);
    }
    lv_obj_t *l;
    S.pause_btn = button(S.gamescr, LV_SYMBOL_PAUSE, 160, 2, 48, 34, 0x2C2C2E, pause_cb, 0, &l);
    S.msg = text_box(S.gamescr, "", aos_font_body, 0x8E8E93, 10, 404, 348);
}

static void overlay_build(lv_obj_t *root)
{
    S.dim = box_obj(root, 0, 0, AOS_SCREEN_W, AOS_SCREEN_H, 0x000000, 150, 0);
    lv_obj_add_flag(S.dim, LV_OBJ_FLAG_CLICKABLE);      /* takes the touches meant for the board */
    lv_obj_add_event_cb(S.dim, dim_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_flag(S.dim, LV_OBJ_FLAG_HIDDEN);
    S.panel = box_obj(S.dim, 34, 70, 300, 300, C_PANEL, 245, 26);
    lv_obj_add_flag(S.panel, LV_OBJ_FLAG_CLICKABLE);    /* a tap on the panel is not one on the dim */
    lv_obj_set_style_border_width(S.panel, 1, 0);
    lv_obj_set_style_border_color(S.panel, lv_color_hex(0x3A3A3C), 0);
    S.ov_title = text_box(S.panel, "", aos_font_title, 0xFFFFFF, 10, 12, 280);
    S.ov_text = text_box(S.panel, "", aos_font_small, 0xD0D0D4, 10, 120, 280);
    lv_label_set_long_mode(S.ov_text, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_line_space(S.ov_text, 4, 0);
    for (int i = 0; i < 4; i++) {
        S.ov_btn[i] = button(S.panel, "", 30, 60 + i * 58, 240, 48, 0x3A3A3C, ov_btn_cb, i, &S.ov_btn_l[i]);
        lv_obj_add_flag(S.ov_btn[i], LV_OBJ_FLAG_HIDDEN);
    }
}

static void thumbs_build(void)
{
    static const int TW = 96, TH = 88;
    for (int i = 0; i < TB_GAMES; i++) {
        S.thumb[i] = tab_alloc((size_t)TW * TH * 2);
        if (!S.thumb[i]) continue;
        tab_view_thumb(i, S.thumb[i], TW, TH);
        lv_image_dsc_t *d = &S.thumb_dsc[i];
        memset(d, 0, sizeof *d);
        d->header.magic = LV_IMAGE_HEADER_MAGIC;
        d->header.cf = LV_COLOR_FORMAT_RGB565;
        d->header.w = TW;
        d->header.h = TH;
        d->header.stride = TW * 2;
        d->data = (const uint8_t *)S.thumb[i];
        d->data_size = (uint32_t)(TW * TH * 2);
    }
}

/* -------------------------------------------------------------------------- */
/* The frame                                                                   */

static void frame_cb(lv_timer_t *t)
{
    (void)t;
    if (!s_tb || S.closing) return;
    uint32_t now = now_ms();
    snd_tick(now);
    link_tick(now);

    if (S.pending_button) {
        S.pending_button = false;
        if (S.overlay == OV_LOBBY || S.overlay == OV_GONE) go_menu();
        else if (S.overlay == OV_PAUSE) ov_close();
        else if (S.overlay == OV_END) go_menu();
        else if (S.scr == SCR_GAME) ov_open_pause();
    }
    if (S.dev_play) {
        S.dev_play = false;
        if (S.mode == MODE_LINK) link_enter();
        else game_start_local();
    }
    if (S.scr != SCR_GAME || !S.in_game) return;

    human_tick(now);
    machine_tick(now);
    end_tick(now);
    status_tick(now);
    tab_view_frame(&S.v, view_now(now));
    if (S.dev_check) {
        int fx, fy, n = tab_view_check(&S.v, view_now(now), &fx, &fy);
        if (n) aos_hal_log(TAG, "CHECK: %d pixels differ, the first at %d,%d (ply %d)", n, fx, fy, S.g.ply);
        S.dev_checked++;
    }
    if (S.dev_again && S.overlay == OV_END && now - S.ov_t0 > 2500 && !(S.mode == MODE_LINK && S.lk.again_me)) {
        again_cb();
    }
}

/* -------------------------------------------------------------------------- */
/* The app                                                                     */

static void *tab_create(aos_app_t *self, lv_obj_t *root)
{
    (void)self;
    s_tb = tab_alloc(sizeof(tab_t));
    if (!s_tb) return NULL;
    memset(s_tb, 0, sizeof(tab_t));
    S.root = root;
    S.rng = (uint32_t)aos_hal_uptime_ms() * 2654435761u + 0x1234567u;
    S.hud_game = -1;
    S.legal_ply = -1;
    S.resigned = -1;
    S.dev_tap = -1;
    prefs_load();

    int v;
    if (dev_env("TB_GAME", &v) && v >= 0 && v < TB_GAMES) S.game = v;
    if (dev_env("TB_MODE", &v) && v >= 0 && v < MODES) S.mode = v;
    if (dev_env("TB_LEVEL", &v) && v >= 1 && v <= TB_LEVELS) S.level = v;
    if (dev_env("TB_FIRST", &v) && v >= 0 && v <= 1) S.first = v;
    if (dev_env("TB_AUTO", &v) && v >= 1 && v <= TB_LEVELS) S.dev_auto = v;
    if (dev_env("TB_STOP", &v)) S.dev_stop = v;
    if (dev_env("TB_PLAY", &v)) S.dev_play = v != 0;
    if (dev_env("TB_AGAIN", &v)) S.dev_again = v != 0;
    if (dev_env("TB_FAST", &v)) S.dev_fast = v != 0;
    if (dev_env("TB_RESIGN", &v)) S.dev_resign = v;
    if (dev_env("TB_TAP", &v)) S.dev_tap = v;
    if (dev_env("TB_SEED", &v)) S.rng = (uint32_t)v * 2654435761u + 1u;
    if (dev_env("TB_CHECK", &v)) S.dev_check = v != 0;
    if (dev_env("TB_SLOW", &v) && v > 1 && v < 50) S.dev_slow = v;

    lv_obj_set_style_bg_color(root, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    if (!tab_view_init(&S.v)) aos_hal_log(TAG, "no memory for the board");
    S.v.sound = view_sound;
    thumbs_build();

    S.job.scratch = tab_alloc(tab_ai_scratch_size());
    if (S.job.scratch) {
        /* core 0, below LVGL's 4: busy for seconds, it must not starve app_main's
         * loop with the LVGL lock held (APP-API "A background task") */
        S.worker = aos_hal_worker_start_on("tablero_ai", ai_worker, &S.job, 8192, 0, 3);
    }
    if (!S.worker) aos_hal_log(TAG, "no worker: the machine cannot play");

    menu_build(root);
    game_build(root);
    overlay_build(root);
    S.scr = SCR_MENU;
    menu_refresh();
    S.timer = lv_timer_create(frame_cb, FRAME_MS, NULL);
    return s_tb;
}

static void tab_destroy(aos_app_t *self, void *inst)
{
    (void)inst;
    if (!s_tb) return;
    S.closing = true;
    if (S.timer) lv_timer_delete(S.timer);
    S.timer = NULL;
    S.job.cancel = true;
    aos_hal_worker_stop();
    link_down();
    /* the objects first, with the context standing: the images point at
     * buffers about to be freed */
    if (self && self->root) lv_obj_clean(self->root);
    tab_view_free(&S.v);
    for (int i = 0; i < 2; i++) tab_spr_free(&S.hud_spr[i]);
    for (int i = 0; i < TB_GAMES; i++) {
        if (S.thumb[i]) tab_free(S.thumb[i]);
    }
    if (S.job.scratch) tab_free(S.job.scratch);
    tab_free(s_tb);
    s_tb = NULL;
}

static bool tab_back(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    if (!s_tb) return false;
    if (S.overlay == OV_LOBBY || S.overlay == OV_GONE || S.overlay == OV_END) {
        go_menu();
        return true;
    }
    if (S.scr != SCR_GAME) return false;
    if (S.overlay == OV_PAUSE) ov_close();
    else ov_open_pause();
    return true;
}

static bool tab_button(aos_app_t *self, void *inst, int action)
{
    (void)self;
    (void)inst;
    if (!s_tb || action != AOS_BUTTON_CLICK) return false;
    if (S.scr != SCR_GAME && S.overlay != OV_LOBBY) return false;     /* the menu: out */
    S.pending_button = true;            /* acted on in the next frame, like back */
    return true;
}

/* The icon: a corner of a draughts board with a red disc and a white one
 * on it. No rotated shapes: the menu redraws icons while it scrolls. */
static const uint8_t TB_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, 0, 0, 70, 70, 10, AIC_C_LIT(0xE8D0A0), 255),
    AIC_INTO,
    AIC_RECT(AIC_TOP_LEFT, 0, 0, 35, 35, 0, AIC_C_LIT(0x7E4A2A), 255),
    AIC_RECT(AIC_BOTTOM_RIGHT, 0, 0, 35, 35, 0, AIC_C_LIT(0x7E4A2A), 255),
    AIC_RECT(AIC_TOP_LEFT, 4, 4, 27, 27, AIC_CIRCLE, AIC_C_LIT(0xE2322B), 255),
    AIC_RECT(AIC_TOP_LEFT, 9, 8, 9, 6, AIC_CIRCLE, AIC_C_LIT(0xFF9A90), 255),
    AIC_RECT(AIC_BOTTOM_RIGHT, -4, -4, 27, 27, AIC_CIRCLE, AIC_C_LIT(0xF4F2EC), 255),
    AIC_BORDER(2, AIC_C_LIT(0xA3A19B), 255),
    AIC_OUT,
    AIC_END
};

static bool tablero_init(aos_app_t *app)
{
    app->desc.id       = "demo.tablero";
    app->desc.name     = "Tablero";
    app->desc.icon     = LV_SYMBOL_LIST;
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = 0x2E7D4F;
    app->desc.color_b  = 0x0F3B22;
    app->desc.order    = 153;
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN;
    aos_icon_set_ops(app, TB_ICON, sizeof TB_ICON);

    app->create  = tab_create;
    app->destroy = tab_destroy;
    app->back    = tab_back;
    app->button  = tab_button;
    return true;
}

AOS_APP_ENTRY(tablero_init);

/*
 * Development switches (simulator; getenv() is NULL on the watch):
 *
 *   TB_GAME=0..2    four in a row, reversi, draughts
 *   TB_MODE=0..1    against the watch, two watches
 *   TB_LEVEL=1..5   the machine's level
 *   TB_FIRST=0..1   I move first, the machine does
 *   TB_PLAY=1       straight into a game (or the waiting room) from the menu
 *   TB_AUTO=<l>     my moves too are the machine's, at level l
 *   TB_STOP=<ply>   ... until the game reaches this ply (then I play)
 *   TB_FAST=1       the machine answers without its pause
 *   TB_AGAIN=1      presses Otra / Revancha by itself on the results
 *   TB_RESIGN=<ply> gives the game up at this ply
 *   TB_TAP=<cell>   taps this cell once it is my turn (draughts: lifts a piece);
 *                   99: the first piece that may move
 *   TB_SEED=<n>     the machine's noise from this seed: the same game every run
 *   TB_SLOW=<n>     the animations n times slower (for a picture half way)
 *   TB_CHECK=1      repaints the whole board every frame and logs any pixel the
 *                   dirty rectangles got wrong
 */
