/*
 * PAREJAS - the memory game: turn two cards over and find the pairs.
 *
 * Four ways to play, as in P4OS's memotest: against the clock, counting
 * tries, against the machine (four levels of memory), and between two
 * watches over the link, taking turns on the same table. The rules live in
 * pj_game.c (no LVGL, the same file on both watches), the pictures in
 * pj_art.c, the painter and the flip in pj_draw.c, the wire in pj_link.h.
 *
 * The screen. Everything sits on one RGB565 image of the whole screen (the
 * felt, with a soft shadow where each card lies), painted once per game.
 * Each card is an lv_image showing one of the game's pictures (RGB565A8,
 * painted one per frame before the deal); a card that moves borrows a
 * "slot", an image a little bigger than the card that pj_warp() redraws
 * every frame while it turns. No LVGL transform, no layer. Above 56 px only
 * the counters and the pause; the board fills 58..388; under 390 (where
 * the touch does not reach) only the line that says whose turn it is.
 *
 * One 30 ms timer runs everything: the deal, the flips, the shake, the
 * machine's moves, the link, the sound and the clock.
 */
#include "aos_app.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include "pj_art.h"
#include "pj_draw.h"
#include "pj_game.h"
#include "pj_link.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TAG         "parejas"
#define FRAME_MS    30
#define SLOTS       8

#define FLIP_MS     320
#define POP_MS      380
#define DEAL_MS     320
#define DEAL_STEP   38
#define LOOK_MS     850         /* two cards up that are not a pair: time to look */
#define SHAKE_MS    280
#define WAVE_STEP   70

#define BOARD_X     14
#define BOARD_Y     58
#define BOARD_W     340
#define BOARD_H     330
#define GAP         6

#define C_ME        0x0A84FF
#define C_THEM      0xFF9F0A
#define C_PANEL     0x1C1C1E

enum { MODE_TIME = 0, MODE_MOVES, MODE_BOT, MODE_LINK, MODES };
enum { SIZES = 4 };
enum { SCR_MENU = 0, SCR_GAME };
enum { OV_NONE = 0, OV_PAUSE, OV_END, OV_LOBBY, OV_GONE };
enum { A_NONE = 0, A_FLIP, A_POP };

static const uint8_t BCOLS[SIZES] = { 4, 4, 5, 6 };
static const uint8_t BROWS[SIZES] = { 3, 4, 4, 5 };
static const char *const SIZE_NAME[SIZES] = { "4×3", "4×4", "5×4", "6×5" };

static const char *const MODE_NAME[MODES] = {
    N_("Contra reloj"), N_("Intentos"), N_("Máquina"), N_("De a dos"),
};
static const char *const MODE_HINT[MODES] = {
    N_("Todos los pares, lo antes posible"),
    N_("Todos los pares, con pocos intentos"),
    NULL,
    N_("Contra el otro reloj, por turnos"),
};
static const char *const LEVEL_NAME[PJ_LEVELS] = {
    N_("Distraída"), N_("Atenta"), N_("Memoriosa"), N_("Infalible"),
};

/* -------------------------------------------------------------------------- */
/* State                                                                       */

typedef struct {
    lv_obj_t *img;              /* the card: its still picture, or a slot while it moves */
    lv_obj_t *token;            /* who took it, in the games of two */
    int       x, y;             /* its place on the screen */
    const pj_img_t *shown;      /* the still picture img shows */
    const pj_img_t *from, *to;
    uint8_t   anim;
    int8_t    slot;
    bool      waved;
    uint32_t  t0;
    uint16_t  dur;
} view_t;

typedef struct {
    bool     up;                /* aos_hal_link_start() went through */
    bool     is_host, role_known;
    bool     playing;           /* a game of two is on (or its results) */
    uint32_t nonce, their_nonce;
    char     name[AOS_LINK_NAME_MAX + 1];
    uint8_t  their_mac[6];
    bool     have_partner;
    uint32_t enter_ms, hello_ms, away_ms, last_rx_ms;
    uint8_t  game;              /* the game of this visit */
    uint8_t  first;             /* who played first in it */
    uint16_t seq;               /* flips of this game, sent or applied */
    pjl_flip_t in[PJL_INBOX];   /* guest: FLIPs; host: the guest's PICKs as flips */
    uint8_t  in_head, in_tail;
    bool     await;             /* guest: a PICK sent, its FLIP not back */
    int      await_card;
    uint32_t await_ms;
    bool     again_me, again_them;
    bool     start_sent;        /* host: START out, waiting for READY */
    uint32_t seed;              /* host: the seed of that START */
    int      wins[2];           /* games won this visit, by seat */
} link_t;

typedef struct {
    /* settings and records */
    int      mode, size, theme, level;
    bool     sound;
    int32_t  best_ms[SIZES], best_moves[SIZES], stars[SIZES];

    /* the game */
    pj_game_t g;
    pj_bot_t  bot;
    bool      in_game;
    int       me;               /* my seat: 0, or 1 as the link's guest */
    int       g_size, g_theme;  /* what is on the table (the host's, in a duel) */
    uint32_t  t_start, t_end, t_pause;
    uint32_t  judge_at;
    bool      shaking;
    uint32_t  shake_t0;
    int       result_stars;
    bool      record;
    int       bot_step, bot_plan[2];
    uint32_t  bot_at;
    uint32_t  rng;              /* seeds, the bot, the dev autoplay; never the board */

    /* the table */
    pj_img_t  table;
    lv_obj_t *table_obj;
    int       table_theme;      /* what the table image shows now */
    int       cw, ch, cols, rows;
    int16_t   pos[PJ_MAX_CARDS * 2];
    view_t    v[PJ_MAX_CARDS];
    pj_img_t  face[PJ_PICS];
    pj_img_t  back;
    pj_img_t  slot[SLOTS];
    int8_t    slot_owner[SLOTS];
    int       smx, smy;         /* margins of a slot around its card */
    pj_cv_t   cv;
    int       faces_done;       /* pictures painted before the deal */
    bool      preparing, dealing;
    uint32_t  deal_t0;
    bool      waving;
    uint32_t  wave_t0;
    uint32_t  end_at;
    lv_obj_t *bot_cursor, *pick_cursor;

    /* the interface */
    lv_obj_t *root;
    int       scr, overlay;
    lv_obj_t *menu, *game;
    lv_obj_t *m_mode[MODES], *m_size[SIZES], *m_theme[PJ_THEMES];
    lv_obj_t *m_star[SIZES][3];
    lv_obj_t *m_hint, *m_lvl, *m_lvl_l, *m_lvl_r, *m_lvl_name;
    lv_obj_t *m_record;
    pj_img_t  m_back[PJ_THEMES];
    pj_img_t  star_s[2], star_b[2];
    lv_obj_t *box[2], *box_cap[2], *box_val[2];
    lv_obj_t *pause_btn;
    lv_obj_t *msg;
    char      last_clock[24];
    lv_obj_t *dim, *panel;
    lv_obj_t *ov_title, *ov_text, *ov_star[3];
    lv_obj_t *ov_btn[4], *ov_btn_l[4];
    int       ov_nbtn;
    int       ov_act[4];
    uint32_t  ov_t0;
    int       ov_stars_shown;

    /* sound: a small queue of beeps, played from the frame */
    struct { uint16_t f, ms, gap; } snd[12];
    int       snd_n;
    uint32_t  snd_at;

    link_t    lk;
    lv_timer_t *timer;
    bool      closing;
    bool      pending_button;

    /* development switches (getenv; always NULL on the watch) */
    int       auto_pairs;       /* PJ_AUTO: find pairs in my turns */
    int       auto_miss;        /* PJ_MISS: percent of tries it misses */
    uint32_t  auto_at;
    int       auto_plan[2];
    bool      dev_play;         /* PJ_PLAY: straight into a game */
    bool      dev_again;        /* PJ_AGAIN: presses Otra / Revancha by itself */
    uint32_t  dev_seed;
} pj_t;

static pj_t *s_pj;
#define S (*s_pj)

static void menu_refresh(void);
static void go_menu(void);
static void game_start_local(void);
static void ov_close(void);
static void ov_open_pause(void);
static void ov_open_end(void);
static void ov_open_lobby(void);
static void ov_open_gone(const char *text);
static void hud_update(void);
static void link_down(void);
static void link_enter(void);
static void link_tick(uint32_t now);
static void link_send_flip(int card, int who);

/* -------------------------------------------------------------------------- */
/* Small things                                                                */

static uint32_t now_ms(void)
{
    return (uint32_t)aos_hal_uptime_ms();
}

static uint32_t rnd(void)
{
    return pj_rng(&S.rng);
}

static float ease_io(float t)
{
    return t < 0.5f ? 2 * t * t : 1 - (-2 * t + 2) * (-2 * t + 2) / 2;
}

static float ease_out(float t)
{
    float u = 1 - t;
    return 1 - u * u * u;
}

static bool dev_env(const char *k, int *out)
{
    const char *e = getenv(k);
    if (!e || !e[0]) return false;
    *out = atoi(e);
    return true;
}

static void fmt_time(char *buf, size_t n, uint32_t ms)
{
    uint32_t s = ms / 1000;
    snprintf(buf, n, "%u:%02u", (unsigned)(s / 60), (unsigned)(s % 60));
}

static bool duel(void)
{
    return S.in_game && S.g.duel;
}

static bool link_game(void)
{
    return S.in_game && S.mode == MODE_LINK;
}

static uint32_t seat_color(int seat)
{
    return seat == S.me ? C_ME : C_THEM;
}

static const char *rival_name(void)
{
    if (S.mode == MODE_LINK) return S.lk.name[0] ? S.lk.name : _("el otro reloj");
    return _("Máquina");
}

/* ---- sound ---- */

static void snd_note(uint16_t f, uint16_t ms, uint16_t gap)
{
    if (!S.sound || S.snd_n >= (int)(sizeof S.snd / sizeof S.snd[0])) return;
    S.snd[S.snd_n].f = f;
    S.snd[S.snd_n].ms = ms;
    S.snd[S.snd_n].gap = gap;
    S.snd_n++;
}

static void snd_clear(void)
{
    S.snd_n = 0;
}

static void snd_tick(uint32_t now)
{
    if (!S.snd_n || (int32_t)(now - S.snd_at) < 0) return;
    aos_hal_beep(S.snd[0].f, S.snd[0].ms);
    S.snd_at = now + S.snd[0].ms + S.snd[0].gap;
    S.snd_n--;
    memmove(&S.snd[0], &S.snd[1], (size_t)S.snd_n * sizeof S.snd[0]);
}

static const uint16_t PENTA[10] = { 523, 587, 659, 784, 880, 1047, 1175, 1319, 1568, 1760 };

static void snd_flip(void)  { snd_note(1500, 8, 4); }
static void snd_down(void)  { snd_note(900, 8, 4); }
static void snd_turn(void)  { snd_note(660, 25, 10); }
static void snd_miss(void)  { snd_clear(); snd_note(392, 60, 20); snd_note(311, 90, 0); }
static void snd_pair(int streak)
{
    int k = streak < 0 ? 0 : streak > 7 ? 7 : streak;
    snd_clear();
    snd_note(PENTA[k], 60, 15);
    snd_note(PENTA[k + 2], 90, 0);
}
static void snd_win(void)
{
    snd_clear();
    snd_note(523, 90, 20);
    snd_note(659, 90, 20);
    snd_note(784, 90, 20);
    snd_note(1047, 220, 0);
}
static void snd_lose(void)
{
    snd_clear();
    snd_note(440, 120, 30);
    snd_note(349, 120, 30);
    snd_note(262, 260, 0);
}

/* ---- preferences ---- */

static int32_t pref_i(const char *k, int32_t def, int32_t lo, int32_t hi)
{
    int32_t v = def;
    if (!aos_hal_pref_get_i32(k, &v)) return def;
    return v < lo || v > hi ? def : v;
}

static void prefs_load(void)
{
    S.mode = pref_i("pj_mode", MODE_TIME, 0, MODES - 1);
    S.size = pref_i("pj_size", 1, 0, SIZES - 1);
    S.theme = pref_i("pj_theme", PJ_TH_ANIMALS, 0, PJ_THEMES - 1);
    S.level = pref_i("pj_level", 1, 0, PJ_LEVELS - 1);
    S.sound = pref_i("pj_snd", 1, 0, 1) != 0;
    char k[16];
    for (int i = 0; i < SIZES; i++) {
        snprintf(k, sizeof k, "pj_bt%d", i);
        S.best_ms[i] = pref_i(k, 0, 0, 0x7FFFFFFF);
        snprintf(k, sizeof k, "pj_bm%d", i);
        S.best_moves[i] = pref_i(k, 0, 0, 9999);
        snprintf(k, sizeof k, "pj_st%d", i);
        S.stars[i] = pref_i(k, 0, 0, 63);
    }
}

static void prefs_save_settings(void)
{
    aos_hal_pref_set_i32("pj_mode", S.mode);
    aos_hal_pref_set_i32("pj_size", S.size);
    aos_hal_pref_set_i32("pj_theme", S.theme);
    aos_hal_pref_set_i32("pj_level", S.level);
    aos_hal_pref_set_i32("pj_snd", S.sound ? 1 : 0);
}

/* two bits a mode: the clock, the tries, the machine */
static int stars_of(int size, int mode)
{
    if (mode > MODE_BOT) return 0;
    return (int)((S.stars[size] >> (mode * 2)) & 3);
}

static void stars_set(int size, int mode, int n)
{
    if (mode > MODE_BOT || n <= stars_of(size, mode)) return;
    S.stars[size] = (S.stars[size] & ~(3 << (mode * 2))) | (n << (mode * 2));
    char k[16];
    snprintf(k, sizeof k, "pj_st%d", size);
    aos_hal_pref_set_i32(k, S.stars[size]);
}

/* -------------------------------------------------------------------------- */
/* Widgets                                                                     */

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

/* a label in a box of its own width, centred: it does not move when the
 * text changes length */
static lv_obj_t *text_box(lv_obj_t *parent, const char *t, const lv_font_t *font, uint32_t col,
                          int x, int y, int w)
{
    lv_obj_t *l = text_obj(parent, t, font, col);
    lv_obj_set_pos(l, x, y);
    lv_obj_set_width(l, w);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    return l;
}

static lv_obj_t *button(lv_obj_t *parent, const char *t, int x, int y, int w, int h,
                        uint32_t bg, lv_event_cb_t cb, intptr_t ud, lv_obj_t **label_out)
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
    lv_label_set_text(S.msg, t);
    lv_obj_set_style_text_color(S.msg, lv_color_hex(col), 0);
}

/* -------------------------------------------------------------------------- */
/* The table and the cards                                                     */

static void board_geom(int size)
{
    int cols = BCOLS[size], rows = BROWS[size];
    int cw = (BOARD_W - (cols - 1) * GAP) / cols;
    int ch = (BOARD_H - (rows - 1) * GAP) / rows;
    if (cw * 10 > ch * 9) cw = ch * 9 / 10;         /* never wider than 0.9 of its height */
    if (ch * 100 > cw * 136) ch = cw * 136 / 100;    /* nor taller than 1.36 of its width */
    S.cols = cols;
    S.rows = rows;
    S.cw = cw;
    S.ch = ch;
    int x0 = BOARD_X + (BOARD_W - (cols * cw + (cols - 1) * GAP)) / 2;
    int y0 = BOARD_Y + (BOARD_H - (rows * ch + (rows - 1) * GAP)) / 2;
    for (int i = 0; i < cols * rows; i++) {
        S.pos[i * 2] = (int16_t)(x0 + (i % cols) * (cw + GAP));
        S.pos[i * 2 + 1] = (int16_t)(y0 + (i / cols) * (ch + GAP));
    }
}

static void table_paint(int theme, bool with_cards)
{
    if (!S.table.data) return;
    pj_art_table(&S.table, theme, S.pos, with_cards ? S.g.n : 0, S.cw, S.ch);
    S.table_theme = with_cards ? -1 : theme;
    if (S.table_obj) lv_obj_invalidate(S.table_obj);
}

static void board_images_free(void)
{
    for (int i = 0; i < PJ_PICS; i++) pj_img_free(&S.face[i]);
    pj_img_free(&S.back);
    for (int i = 0; i < SLOTS; i++) pj_img_free(&S.slot[i]);
    pj_cv_free(&S.cv);
}

static void board_objects_free(void)
{
    for (int i = 0; i < PJ_MAX_CARDS; i++) {
        if (S.v[i].img) lv_obj_delete(S.v[i].img);
        if (S.v[i].token) lv_obj_delete(S.v[i].token);
        memset(&S.v[i], 0, sizeof S.v[i]);
        S.v[i].slot = -1;
    }
}

static const pj_img_t *face_of(int i)
{
    return &S.face[S.g.c[i].sym];
}

static void card_click_cb(lv_event_t *e);

/* The objects of a new game, and its back; the faces come one per frame. */
static bool board_build(void)
{
    board_objects_free();
    board_images_free();
    board_geom(S.g_size);
    if (!pj_cv_init(&S.cv, S.cw, S.ch) || !pj_img_alloc(&S.back, S.cw, S.ch)) return false;
    pj_art_card(&S.cv, S.g_theme, -1);
    pj_img_from_cv(&S.back, &S.cv);
    int sw = (int)(S.cw * 1.14f) + 4, sh = (int)(S.ch * 1.34f) + 4;
    sw += (sw - S.cw) & 1;
    sh += (sh - S.ch) & 1;
    S.smx = (sw - S.cw) / 2;
    S.smy = (sh - S.ch) / 2;
    for (int i = 0; i < SLOTS; i++) {
        if (!pj_img_alloc(&S.slot[i], sw, sh)) return false;
        S.slot_owner[i] = -1;
    }
    table_paint(S.g_theme, true);

    for (int i = 0; i < S.g.n; i++) {
        view_t *v = &S.v[i];
        v->x = S.pos[i * 2];
        v->y = S.pos[i * 2 + 1];
        v->slot = -1;
        v->img = lv_image_create(S.game);
        lv_image_set_src(v->img, &S.back.dsc);
        v->shown = &S.back;
        lv_obj_set_pos(v->img, v->x, v->y);
        lv_obj_add_flag(v->img, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(v->img, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_ext_click_area(v->img, GAP / 2);
        lv_obj_add_event_cb(v->img, card_click_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        v->token = box_obj(S.game, v->x + S.cw - 13, v->y + 3, 10, 10, C_ME, 255, LV_RADIUS_CIRCLE);
        lv_obj_set_style_border_width(v->token, 1, 0);
        lv_obj_set_style_border_color(v->token, lv_color_hex(0xFFFFFF), 0);
        lv_obj_add_flag(v->token, LV_OBJ_FLAG_HIDDEN);
    }
    /* the cursors go over the cards */
    lv_obj_move_to_index(S.bot_cursor, -1);
    lv_obj_move_to_index(S.pick_cursor, -1);
    lv_obj_set_size(S.bot_cursor, S.cw + 8, S.ch + 8);
    lv_obj_set_size(S.pick_cursor, S.cw + 8, S.ch + 8);
    lv_obj_add_flag(S.bot_cursor, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(S.pick_cursor, LV_OBJ_FLAG_HIDDEN);
    S.faces_done = 0;
    S.preparing = true;
    S.dealing = false;
    return true;
}

/* One picture of the game a frame: tens of ms each on the watch. */
static void prepare_step(uint32_t now)
{
    int np = pj_pairs_total(&S.g);
    if (S.faces_done < np) {
        int k = S.faces_done;
        if (pj_img_alloc(&S.face[k], S.cw, S.ch)) {
            pj_art_card(&S.cv, S.g_theme, S.g.pic[k]);
            pj_img_from_cv(&S.face[k], &S.cv);
        }
        S.faces_done++;
        return;
    }
    S.preparing = false;
    S.dealing = true;
    S.deal_t0 = now + 60;
    for (int i = 0; i < S.g.n; i++) {
        lv_obj_set_pos(S.v[i].img, AOS_SCREEN_W / 2 - S.cw / 2, AOS_SCREEN_H);
        lv_obj_remove_flag(S.v[i].img, LV_OBJ_FLAG_HIDDEN);
    }
}

/* the cards fly in from below, one after the other, nearest row last */
static void deal_step(uint32_t now)
{
    bool all = true;
    int sx = AOS_SCREEN_W / 2 - S.cw / 2, sy = AOS_SCREEN_H + 10;
    for (int i = 0; i < S.g.n; i++) {
        view_t *v = &S.v[i];
        int32_t t = (int32_t)(now - (S.deal_t0 + (uint32_t)i * DEAL_STEP));
        if (t < 0) {
            all = false;
            continue;
        }
        float k = t >= DEAL_MS ? 1.0f : ease_out((float)t / DEAL_MS);
        if (k < 1.0f) all = false;
        int x = sx + (int)((v->x - sx) * k), y = sy + (int)((v->y - sy) * k);
        if (lv_obj_get_x(v->img) != x || lv_obj_get_y(v->img) != y) lv_obj_set_pos(v->img, x, y);
        if (t >= DEAL_MS && t < DEAL_MS + FRAME_MS) snd_note(1900 - (i % 4) * 120, 4, 0);
    }
    if (all) {
        S.dealing = false;
        S.t_start = now;
        hud_update();
    }
}

/* ---- slots and animations ---- */

static int slot_take(int card)
{
    for (int k = 0; k < SLOTS; k++) {
        if (S.slot_owner[k] < 0) {
            S.slot_owner[k] = (int8_t)card;
            return k;
        }
    }
    return -1;
}

static void view_still(view_t *v, const pj_img_t *im)
{
    lv_image_set_src(v->img, &im->dsc);
    lv_obj_set_pos(v->img, v->x, v->y);
    v->shown = im;
}

static void view_release(view_t *v)
{
    if (v->slot >= 0) S.slot_owner[v->slot] = -1;
    v->slot = -1;
    v->anim = A_NONE;
}

/* kind A_FLIP turns it to 'to'; A_POP makes it hop where it is */
static bool view_animate(int i, int kind, const pj_img_t *to)
{
    view_t *v = &S.v[i];
    const pj_img_t *from = v->anim == A_FLIP ? v->to : v->shown;
    if (v->anim != A_NONE) {
        view_still(v, from);
        view_release(v);
    }
    int k = slot_take(i);
    if (k < 0) {
        if (kind == A_FLIP) view_still(v, to);
        return false;
    }
    v->slot = (int8_t)k;
    v->anim = (uint8_t)kind;
    v->from = from;
    v->to = kind == A_POP ? from : to;
    v->t0 = now_ms();
    v->dur = kind == A_POP ? POP_MS : FLIP_MS;
    pj_warp(&S.slot[k], v->from, v->from, 0, 1.0f);
    lv_image_set_src(v->img, &S.slot[k].dsc);
    lv_obj_set_pos(v->img, v->x - S.smx, v->y - S.smy);
    lv_obj_move_to_index(v->img, -1);
    lv_obj_move_to_index(S.bot_cursor, -1);
    lv_obj_move_to_index(S.pick_cursor, -1);
    return true;
}

static void view_step(int i, uint32_t now)
{
    view_t *v = &S.v[i];
    if (v->anim == A_NONE) return;
    float t = (float)(now - v->t0) / (float)v->dur;
    if (t >= 1.0f) {
        view_still(v, v->to);
        view_release(v);
        return;
    }
    pj_img_t *sl = &S.slot[v->slot];
    if (v->anim == A_FLIP) {
        float e = ease_io(t);
        pj_warp(sl, v->from, v->to, 3.14159265f * e, 1.0f + 0.08f * sinf(3.14159265f * e));
    } else {
        pj_warp(sl, v->from, v->from, 0, 1.0f + 0.13f * sinf(3.14159265f * t));
    }
    lv_obj_invalidate(v->img);
}

static void shake_step(uint32_t now)
{
    if (!S.shaking) return;
    uint32_t t = now - S.shake_t0;
    int dx = 0;
    if (t < SHAKE_MS) {
        float k = 1.0f - (float)t / SHAKE_MS;
        dx = (int)(5.0f * k * sinf((float)t * 0.075f));
    } else {
        S.shaking = false;
    }
    for (int q = 0; q < 2; q++) {
        int i = S.g.pick[q];
        if (i >= 0 && S.v[i].img) lv_obj_set_style_translate_x(S.v[i].img, dx, 0);
    }
}

static void wave_step(uint32_t now)
{
    if (!S.waving) return;
    bool left = false;
    for (int i = 0; i < S.g.n; i++) {
        view_t *v = &S.v[i];
        if (v->waved) continue;
        int col = i % S.cols, row = i / S.cols;
        if ((int32_t)(now - (S.wave_t0 + (uint32_t)(col + row) * WAVE_STEP)) < 0 || v->anim != A_NONE) {
            left = true;
            continue;
        }
        if (view_animate(i, A_POP, NULL)) v->waved = true;
        else left = true;
    }
    if (!left) S.waving = false;
}

static void cursor_at(lv_obj_t *cur, int i)
{
    if (i < 0 || i >= S.g.n) {
        lv_obj_add_flag(cur, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_set_pos(cur, S.v[i].x - 4, S.v[i].y - 4);
    lv_obj_remove_flag(cur, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_to_index(cur, -1);
}

/* -------------------------------------------------------------------------- */
/* The game                                                                    */

static uint32_t clock_ms(uint32_t now)
{
    if (!S.in_game || S.preparing || S.dealing) return 0;
    if (S.g.state == PJ_OVER) return S.t_end - S.t_start;
    if (S.overlay == OV_PAUSE && !link_game()) return S.t_pause - S.t_start;
    return now - S.t_start;
}

static bool bot_turn(void)
{
    return S.in_game && S.mode == MODE_BOT && S.g.turn == 1;
}

static bool my_turn(void)
{
    return S.g.turn == S.me;
}

/* nothing moving, nothing being judged: a card may be turned over */
static bool table_quiet(void)
{
    return S.in_game && !S.preparing && !S.dealing && S.g.state == PJ_PLAY;
}

static void turn_msg(void)
{
    char b[64];
    if (S.mode == MODE_LINK) {
        if (my_turn()) {
            set_msg(_("Tu turno"), C_ME);
        } else {
            snprintf(b, sizeof b, _("Turno de %s"), rival_name());
            set_msg(b, C_THEM);
        }
    } else if (S.mode == MODE_BOT) {
        set_msg(my_turn() ? _("Tu turno") : _("La máquina piensa..."), seat_color(S.g.turn));
    } else {
        set_msg(_("Encontrá los pares"), 0x8E8E93);
    }
}

/* Every card turned over goes through here, whoever turned it. */
static void flip_up(int i)
{
    if (!pj_pick(&S.g, i)) return;
    view_animate(i, A_FLIP, face_of(i));
    snd_flip();
    if (S.mode == MODE_BOT) pj_bot_saw(&S.bot, &S.g, i);
    if (S.g.state == PJ_JUDGE) {
        S.judge_at = now_ms() + FLIP_MS + (S.g.match ? 140 : LOOK_MS);
        hud_update();
    }
}

static void game_over(void)
{
    S.t_end = now_ms();
    int N = pj_pairs_total(&S.g);
    uint32_t ms = S.t_end - S.t_start;
    int st = 0;
    bool won = true;
    char k[16];
    S.record = false;
    if (S.mode == MODE_TIME) {
        uint32_t sec = ms / 1000;
        st = sec <= (uint32_t)(3 * N + 6) ? 3 : sec <= (uint32_t)(5 * N + 12) ? 2 : 1;
        if (!S.best_ms[S.g_size] || (int32_t)ms < S.best_ms[S.g_size]) {
            S.record = S.best_ms[S.g_size] != 0;
            S.best_ms[S.g_size] = (int32_t)ms;
            snprintf(k, sizeof k, "pj_bt%d", S.g_size);
            aos_hal_pref_set_i32(k, (int32_t)ms);
        }
    } else if (S.mode == MODE_MOVES) {
        st = S.g.moves <= N + N / 2 + 1 ? 3 : S.g.moves <= 2 * N + 2 ? 2 : 1;
        if (!S.best_moves[S.g_size] || S.g.moves < S.best_moves[S.g_size]) {
            S.record = S.best_moves[S.g_size] != 0;
            S.best_moves[S.g_size] = S.g.moves;
            snprintf(k, sizeof k, "pj_bm%d", S.g_size);
            aos_hal_pref_set_i32(k, S.g.moves);
        }
    } else {
        int mine = S.g.pairs[S.me], theirs = S.g.pairs[S.me ^ 1];
        won = mine > theirs;
        if (S.mode == MODE_BOT && won) {
            float share = (float)mine / (float)N;
            st = share >= 0.75f ? 3 : share >= 0.6f ? 2 : 1;
        }
        if (S.mode == MODE_LINK && mine != theirs) S.lk.wins[mine > theirs ? S.me : S.me ^ 1]++;
    }
    S.result_stars = st;
    stars_set(S.g_size, S.mode, st);
    cursor_at(S.bot_cursor, -1);
    cursor_at(S.pick_cursor, -1);
    hud_update();
    int mine = S.g.pairs[S.me], theirs = S.g.pairs[S.me ^ 1];
    if (won) {
        S.wave_t0 = now_ms() + 120;
        S.waving = true;
        for (int i = 0; i < S.g.n; i++) S.v[i].waved = false;
        snd_win();
        set_msg(duel() ? _("¡Ganaste!") : _("¡Listo!"), 0x30D158);
    } else {
        if (mine == theirs) snd_turn(); else snd_lose();
        set_msg(mine == theirs ? _("Empate") : _("Perdiste"), 0x8E8E93);
    }
    S.end_at = now_ms() + (won ? 1500 : 900);
    aos_hal_log(TAG, "over: mode %d size %d moves %d pairs %d-%d %ums hash %08x", S.mode, S.g_size,
                S.g.moves, S.g.pairs[0], S.g.pairs[1], (unsigned)ms, (unsigned)pj_hash(&S.g));
}

/* The two cards that are up have been looked at long enough. */
static void judge_step(uint32_t now)
{
    if (S.g.state != PJ_JUDGE || (int32_t)(now - S.judge_at) < 0) return;
    int a = S.g.pick[0], b = S.g.pick[1];
    if (!S.g.match) {
        if (!S.shaking && (int32_t)(now - S.judge_at) < SHAKE_MS) {
            S.shaking = true;
            S.shake_t0 = now;
            snd_miss();
            return;
        }
        if (S.shaking) return;
    }
    int r = pj_judge(&S.g);
    if (r == PJ_J_PAIR || r == PJ_J_LAST) {
        view_animate(a, A_POP, NULL);
        view_animate(b, A_POP, NULL);
        if (S.g.duel) {
            uint32_t col = seat_color(S.g.c[a].owner);
            for (int q = 0; q < 2; q++) {
                lv_obj_t *t = S.v[q ? b : a].token;
                lv_obj_set_style_bg_color(t, lv_color_hex(col), 0);
                lv_obj_remove_flag(t, LV_OBJ_FLAG_HIDDEN);
                lv_obj_move_to_index(t, -1);
            }
        }
        if (S.mode == MODE_BOT) pj_bot_taken(&S.bot, &S.g, S.g.c[a].sym);
        if (r == PJ_J_LAST) {
            game_over();
            return;
        }
        snd_pair(S.g.streak - 1);
        if (S.g.duel) {
            set_msg(my_turn() ? _("¡Par! Seguís vos") : _("¡Par! Sigue jugando"), seat_color(S.g.turn));
        } else {
            set_msg(_("¡Par!"), 0x30D158);
        }
        S.bot_step = 0;
        S.bot_at = now + 650;
    } else {
        for (int q = 0; q < 2; q++) {
            int i = q ? b : a;
            lv_obj_set_style_translate_x(S.v[i].img, 0, 0);
            view_animate(i, A_FLIP, &S.back);
        }
        snd_down();
        if (S.g.duel) {
            if (S.mode == MODE_BOT) pj_bot_forget(&S.bot, &S.g);
            snd_turn();
            S.bot_step = 0;
            S.bot_at = now + 600;
        }
        turn_msg();
    }
    hud_update();
}

/* A card touched here, by the finger or the dev autoplay. */
static void local_pick(int i)
{
    if (!table_quiet() || S.overlay != OV_NONE || !my_turn()) return;
    if (!pj_can_pick(&S.g, i)) return;
    if (S.mode == MODE_LINK) {
        if (!S.lk.playing) return;
        if (!S.lk.is_host) {
            /* the guest asks; the card turns when the host's FLIP comes back */
            if (S.lk.await || S.lk.in_head != S.lk.in_tail) return;
            pjl_pick_t m = { .type = PJL_PICK, .proto = PJL_PROTO, .game = S.lk.game, .card = (uint8_t)i };
            if (!aos_hal_link_send_reliable(&m, sizeof m)) return;
            S.lk.await = true;
            S.lk.await_card = i;
            S.lk.await_ms = now_ms();
            cursor_at(S.pick_cursor, i);
            return;
        }
        link_send_flip(i, S.me);
    }
    flip_up(i);
}

static void card_click_cb(lv_event_t *e)
{
    if (!s_pj || S.closing || S.scr != SCR_GAME) return;
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    local_pick(i);
}

/* ---- the machine ---- */

static void bot_tick(uint32_t now)
{
    if (!bot_turn() || !table_quiet() || S.overlay != OV_NONE) return;
    if ((int32_t)(now - S.bot_at) < 0) return;
    switch (S.bot_step) {
    case 0:
        S.bot_plan[0] = pj_bot_first(&S.bot, &S.g, &S.bot_plan[1]);
        if (S.bot_plan[0] < 0) return;
        cursor_at(S.bot_cursor, S.bot_plan[0]);
        S.bot_step = 1;
        S.bot_at = now + 420;
        break;
    case 1:
        flip_up(S.bot_plan[0]);
        S.bot_step = 2;
        S.bot_at = now + FLIP_MS + 450;
        break;
    case 2:
        if (S.bot_plan[1] < 0) S.bot_plan[1] = pj_bot_second(&S.bot, &S.g, S.bot_plan[0]);
        if (S.bot_plan[1] < 0) return;
        cursor_at(S.bot_cursor, S.bot_plan[1]);
        S.bot_step = 3;
        S.bot_at = now + 420;
        break;
    case 3:
        flip_up(S.bot_plan[1]);
        cursor_at(S.bot_cursor, -1);
        S.bot_step = 4;
        break;
    default:
        break;
    }
}

/* ---- PJ_AUTO: plays my turns, to take pictures and to test the link ---- */

static void auto_tick(uint32_t now)
{
    if (S.auto_pairs <= 0 || !table_quiet() || S.overlay != OV_NONE || !my_turn()) return;
    if (S.mode == MODE_LINK && (!S.lk.playing || S.lk.await)) return;
    if (S.g.found >= S.auto_pairs && S.mode != MODE_LINK) return;
    if ((int32_t)(now - S.auto_at) < 0) return;
    int want;
    if (S.g.npick == 0) {
        S.auto_plan[0] = S.auto_plan[1] = -1;
        for (int i = 0; i < S.g.n && S.auto_plan[0] < 0; i++) {
            if (S.g.c[i].state != PJ_DOWN) continue;
            for (int j = i + 1; j < S.g.n; j++) {
                if (S.g.c[j].state == PJ_DOWN && S.g.c[j].sym == S.g.c[i].sym) {
                    S.auto_plan[0] = i;
                    S.auto_plan[1] = j;
                    break;
                }
            }
        }
        if (S.auto_plan[0] >= 0 && (int)(rnd() % 100) < S.auto_miss) {
            for (int tries = 0; tries < 50; tries++) {
                int j = (int)(rnd() % (uint32_t)S.g.n);
                if (j != S.auto_plan[0] && S.g.c[j].state == PJ_DOWN && S.g.c[j].sym != S.g.c[S.auto_plan[0]].sym) {
                    S.auto_plan[1] = j;
                    break;
                }
            }
        }
        want = S.auto_plan[0];
    } else {
        want = S.auto_plan[1];
    }
    if (want >= 0) local_pick(want);
    S.auto_at = now + 380;
}

/* ---- starting a game ---- */

static void game_begin(int size, int theme, uint32_t seed, bool two, int first)
{
    ov_close();
    S.g_size = size;
    S.g_theme = theme;
    pj_new(&S.g, BCOLS[size], BROWS[size], seed, two, first);
    pj_bot_reset(&S.bot, S.level, rnd());
    S.in_game = true;
    S.result_stars = 0;
    S.record = false;
    S.shaking = S.waving = false;
    S.bot_step = 0;
    S.bot_at = 0;
    S.t_start = S.t_end = 0;
    S.end_at = 0;
    S.last_clock[0] = 0;
    S.scr = SCR_GAME;
    lv_obj_add_flag(S.menu, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(S.game, LV_OBJ_FLAG_HIDDEN);
    if (!board_build()) {
        aos_hal_log(TAG, "no memory for the board");
        aos_ui_toast(_("Sin memoria"), 2000);
        go_menu();
        return;
    }
    hud_update();
    turn_msg();
    aos_hal_log(TAG, "game: mode %d %dx%d theme %d seed %08x first %d me %d", S.mode,
                BCOLS[size], BROWS[size], theme, (unsigned)seed, first, S.me);
}

static void game_start_local(void)
{
    S.me = 0;
    uint32_t seed = S.dev_seed ? S.dev_seed : rnd();
    game_begin(S.size, S.theme, seed, S.mode == MODE_BOT, S.mode == MODE_BOT ? (int)(rnd() & 1) : 0);
}

static void go_menu(void)
{
    if (S.lk.up) link_down();
    ov_close();
    S.in_game = false;
    S.preparing = S.dealing = S.waving = false;
    board_objects_free();
    board_images_free();
    S.scr = SCR_MENU;
    lv_obj_add_flag(S.game, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(S.menu, LV_OBJ_FLAG_HIDDEN);
    table_paint(S.theme, false);
    menu_refresh();
}

/* -------------------------------------------------------------------------- */
/* The counters                                                                */

static void hud_box(int k, const char *cap, const char *val, uint32_t col, bool lit)
{
    lv_label_set_text(S.box_cap[k], cap);
    lv_label_set_text(S.box_val[k], val);
    lv_obj_set_style_text_color(S.box_val[k], lv_color_hex(col), 0);
    lv_obj_set_style_bg_color(S.box[k], lv_color_hex(col), 0);
    lv_obj_set_style_bg_opa(S.box[k], lit ? 70 : 0, 0);
    lv_obj_set_style_border_width(S.box[k], lit ? 2 : 0, 0);
    lv_obj_set_style_border_color(S.box[k], lv_color_hex(col), 0);
}

static void hud_update(void)
{
    if (!S.in_game) return;
    char a[24], b[24];
    if (S.g.duel) {
        snprintf(a, sizeof a, "%d", S.g.pairs[S.me]);
        snprintf(b, sizeof b, "%d", S.g.pairs[S.me ^ 1]);
        bool over = S.g.state == PJ_OVER;
        hud_box(0, _("Vos"), a, C_ME, !over && my_turn());
        hud_box(1, rival_name(), b, C_THEM, !over && !my_turn());
        return;
    }
    if (S.mode == MODE_TIME) {
        fmt_time(a, sizeof a, clock_ms(now_ms()));
        snprintf(S.last_clock, sizeof S.last_clock, "%s", a);
        hud_box(0, _("Tiempo"), a, 0xFFFFFF, false);
    } else {
        snprintf(a, sizeof a, "%d", S.g.moves);
        hud_box(0, _("Intentos"), a, 0xFFFFFF, false);
    }
    snprintf(b, sizeof b, "%d/%d", S.g.found, pj_pairs_total(&S.g));
    hud_box(1, _("Pares"), b, 0x30D158, false);
}

static void hud_clock(uint32_t now)
{
    if (!S.in_game || S.g.duel || S.mode != MODE_TIME) return;
    char a[16];
    fmt_time(a, sizeof a, clock_ms(now));
    if (strcmp(a, S.last_clock) != 0) {
        snprintf(S.last_clock, sizeof S.last_clock, "%s", a);
        lv_label_set_text(S.box_val[0], a);
    }
}

/* -------------------------------------------------------------------------- */
/* Panels                                                                      */

enum { ACT_RESUME = 1, ACT_AGAIN, ACT_MENU, ACT_SOUND, ACT_CANCEL };

static void ov_btn_cb(lv_event_t *e);

static void ov_panel(int h)
{
    lv_obj_remove_flag(S.dim, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_to_index(S.dim, -1);
    int y = 230 - h / 2;
    if (y < 60) y = 60;
    lv_obj_set_pos(S.panel, 34, y);
    lv_obj_set_size(S.panel, 300, h);
    lv_obj_add_flag(S.ov_text, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < 3; i++) lv_obj_add_flag(S.ov_star[i], LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < 4; i++) lv_obj_add_flag(S.ov_btn[i], LV_OBJ_FLAG_HIDDEN);
    S.ov_nbtn = 0;
}

/* buttons stacked from y (inside the panel), or side by side when 'row' */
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

static void ov_close(void)
{
    if (S.overlay == OV_PAUSE && S.in_game && !link_game() && S.t_start &&
        (int32_t)(S.t_pause - S.t_start) >= 0) {
        S.t_start += now_ms() - S.t_pause;     /* the clock stood still */
    }
    S.overlay = OV_NONE;
    lv_obj_add_flag(S.dim, LV_OBJ_FLAG_HIDDEN);
}

static void ov_open_pause(void)
{
    if (S.overlay != OV_NONE || !S.in_game) return;
    S.overlay = OV_PAUSE;
    S.t_pause = now_ms();
    bool lk = link_game();
    ov_panel(lk ? 236 : 300);
    lv_label_set_text(S.ov_title, _("Pausa"));
    int y = 64;
    ov_add_btn(_("Seguir"), ACT_RESUME, 0x30A14E, 30, y, 240);
    y += 58;
    if (!lk) {
        ov_add_btn(_("Empezar de nuevo"), ACT_AGAIN, 0x3A3A3C, 30, y, 240);
        y += 58;
    }
    ov_add_btn(_("Menú"), ACT_MENU, 0x3A3A3C, 30, y, 240);
    y += 58;
    ov_add_btn(S.sound ? _("Sonido: sí") : _("Sonido: no"), ACT_SOUND, 0x3A3A3C, 30, y, 240);
}

static void ov_open_end(void)
{
    S.overlay = OV_END;
    S.ov_t0 = now_ms();
    S.ov_stars_shown = 0;
    bool stars = S.mode != MODE_LINK;
    ov_panel(stars ? 300 : 250);
    int mine = S.g.pairs[S.me], theirs = S.g.pairs[S.me ^ 1];
    const char *title;
    if (!S.g.duel) title = _("¡Listo!");
    else if (mine > theirs) title = _("¡Ganaste!");
    else if (mine < theirs) title = _("Perdiste");
    else title = _("Empate");
    lv_label_set_text(S.ov_title, title);
    if (stars) {
        for (int i = 0; i < 3; i++) {
            lv_image_set_src(S.ov_star[i], &S.star_b[0].dsc);
            lv_obj_set_pos(S.ov_star[i], 150 - 28 + (i - 1) * 64, 52 - (i == 1 ? 6 : 0));
            lv_obj_remove_flag(S.ov_star[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
    char b[160], t1[16], t2[16];
    uint32_t ms = S.t_end - S.t_start;
    fmt_time(t1, sizeof t1, ms);
    if (S.mode == MODE_TIME) {
        fmt_time(t2, sizeof t2, (uint32_t)S.best_ms[S.g_size]);
        snprintf(b, sizeof b, "%s %s\n%s %d\n%s", _("Tiempo"), t1, _("Intentos"), S.g.moves,
                 S.record ? _("¡Récord nuevo!") : "");
        if (!S.record) snprintf(b + strlen(b), sizeof b - strlen(b), "%s %s", _("Récord"), t2);
    } else if (S.mode == MODE_MOVES) {
        snprintf(b, sizeof b, "%s %d\n%s %s\n", _("Intentos"), S.g.moves, _("Tiempo"), t1);
        if (S.record) snprintf(b + strlen(b), sizeof b - strlen(b), "%s", _("¡Récord nuevo!"));
        else snprintf(b + strlen(b), sizeof b - strlen(b), "%s %d", _("Récord"), (int)S.best_moves[S.g_size]);
    } else if (S.mode == MODE_BOT) {
        snprintf(b, sizeof b, "%s %d · %s %d\n%s %s", _("Vos"), mine, _("Máquina"), theirs,
                 _("Nivel"), _(LEVEL_NAME[S.level]));
    } else {
        snprintf(b, sizeof b, "%s %d · %s %d\n%s %d - %d", _("Vos"), mine, rival_name(), theirs,
                 _("Partidas"), S.lk.wins[S.me], S.lk.wins[S.me ^ 1]);
    }
    if (S.mode == MODE_LINK && S.lk.again_them) {
        size_t n = strlen(b);
        snprintf(b + n, sizeof b - n, "\n");
        n = strlen(b);
        snprintf(b + n, sizeof b - n, _("%s quiere otra"), rival_name());
    }
    lv_label_set_text(S.ov_text, b);
    lv_obj_set_pos(S.ov_text, 10, stars ? 122 : 64);
    lv_obj_remove_flag(S.ov_text, LV_OBJ_FLAG_HIDDEN);
    int by = stars ? 232 : 172;
    ov_add_btn(S.mode == MODE_LINK ? _("Revancha") : _("Otra"), ACT_AGAIN, 0x30A14E, 20, by, 126);
    ov_add_btn(_("Menú"), ACT_MENU, 0x3A3A3C, 154, by, 126);
}

static void ov_open_lobby(void)
{
    S.overlay = OV_LOBBY;
    ov_panel(220);
    lv_label_set_text(S.ov_title, _("De a dos"));
    lv_label_set_text(S.ov_text, S.lk.up ? _("Buscando al otro reloj...") : _("El enlace no arrancó"));
    lv_obj_set_pos(S.ov_text, 10, 66);
    lv_obj_remove_flag(S.ov_text, LV_OBJ_FLAG_HIDDEN);
    ov_add_btn(_("Cancelar"), ACT_CANCEL, 0x3A3A3C, 60, 150, 180);
}

static void ov_open_gone(const char *text)
{
    if (S.overlay == OV_PAUSE) ov_close();
    S.overlay = OV_GONE;
    ov_panel(220);
    lv_label_set_text(S.ov_title, _("Se cortó"));
    lv_label_set_text(S.ov_text, text);
    lv_obj_set_pos(S.ov_text, 10, 66);
    lv_obj_remove_flag(S.ov_text, LV_OBJ_FLAG_HIDDEN);
    ov_add_btn(_("Menú"), ACT_MENU, 0x3A3A3C, 60, 150, 180);
    S.lk.playing = false;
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
    pjl_again_t m = { .type = PJL_AGAIN, .proto = PJL_PROTO, .game = S.lk.game };
    aos_hal_link_send_reliable(&m, sizeof m);
    char b[80];
    snprintf(b, sizeof b, _("Esperando a %s..."), rival_name());
    lv_label_set_text(S.ov_text, b);
    lv_obj_add_flag(S.ov_btn[0], LV_OBJ_FLAG_HIDDEN);
}

static void ov_btn_cb(lv_event_t *e)
{
    if (!s_pj || S.closing) return;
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

static void end_step(uint32_t now)
{
    if (S.overlay != OV_END || S.mode == MODE_LINK) return;
    if (S.ov_stars_shown >= S.result_stars) return;
    if (now - S.ov_t0 < 350u + (uint32_t)S.ov_stars_shown * 300u) return;
    lv_image_set_src(S.ov_star[S.ov_stars_shown], &S.star_b[1].dsc);
    snd_note(PENTA[4 + S.ov_stars_shown * 2], 80, 0);
    S.ov_stars_shown++;
}

/* -------------------------------------------------------------------------- */
/* Two watches                                                                 */

static void link_send_hello(void)
{
    aos_link_stats_t st;
    aos_hal_link_stats(&st);
    pjl_hello_t h = { .type = PJL_HELLO, .proto = PJL_PROTO, .nonce = S.lk.nonce };
    memcpy(h.mac, st.own_mac, 6);
    aos_hal_link_send_partner(&h, sizeof h);
}

static void link_send_flip(int card, int who)
{
    pjl_flip_t f = { .type = PJL_FLIP, .proto = PJL_PROTO, .game = S.lk.game, .card = (uint8_t)card,
                     .who = (uint8_t)who, .sym = S.g.c[card].sym, .seq = S.lk.seq++,
                     .hash = pj_hash(&S.g) };
    if (!aos_hal_link_send_reliable(&f, sizeof f)) {
        aos_hal_log(TAG, "flip %d not sent", card);
    }
}

static void link_down(void)
{
    if (!S.lk.up) return;
    uint8_t bye[2] = { PJL_BYE, PJL_PROTO };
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
        if (S.lk.up) aos_hal_link_offer(PJL_APP);
    }
    uint32_t now = now_ms();
    S.lk.role_known = S.lk.playing = S.lk.start_sent = false;
    S.lk.their_nonce = 0;
    S.lk.nonce = ((now * 2654435761u) ^ rnd()) | 1u;
    S.lk.enter_ms = S.lk.away_ms = S.lk.last_rx_ms = now;
    S.lk.hello_ms = 0;
    S.lk.game = 0;
    S.lk.in_head = S.lk.in_tail = 0;
    S.lk.wins[0] = S.lk.wins[1] = 0;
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

/* host: a new game for both, from my menu's board and theme */
static void host_start(void)
{
    S.lk.game++;
    S.lk.first = S.lk.game == 1 ? (uint8_t)(rnd() & 1) : (uint8_t)(S.lk.first ^ 1);
    pjl_start_t m = { .type = PJL_START, .proto = PJL_PROTO,
                      .seed = S.dev_seed ? S.dev_seed + S.lk.game : (rnd() ^ (now_ms() * 2246822519u)),
                      .host_nonce = S.lk.nonce, .guest_nonce = S.lk.their_nonce,
                      .size = (uint8_t)S.size, .theme = (uint8_t)S.theme,
                      .first = S.lk.first, .game = S.lk.game };
    if (!aos_hal_link_send_reliable(&m, sizeof m)) {
        S.lk.game--;
        return;
    }
    S.lk.start_sent = true;
    S.lk.seed = m.seed;             /* dealt when the guest says READY */
    S.lk.again_me = S.lk.again_them = false;
    S.lk.in_head = S.lk.in_tail = 0;
    S.lk.seq = 0;
    S.g_size = m.size;
    S.g_theme = m.theme;
}

static void link_play(uint32_t seed, int size, int theme, int first)
{
    S.lk.playing = true;
    S.lk.await = false;
    S.lk.again_me = S.lk.again_them = false;
    S.lk.in_head = S.lk.in_tail = 0;
    S.lk.seq = 0;
    S.me = S.lk.is_host ? 0 : 1;
    game_begin(size, theme, seed, true, first);
}

static bool inbox_push(const pjl_flip_t *f)
{
    uint8_t next = (uint8_t)((S.lk.in_head + 1) % PJL_INBOX);
    if (next == S.lk.in_tail) return false;
    S.lk.in[S.lk.in_head] = *f;
    S.lk.in_head = next;
    return true;
}

static bool inbox_pop(pjl_flip_t *f)
{
    if (S.lk.in_head == S.lk.in_tail) return false;
    *f = S.lk.in[S.lk.in_tail];
    S.lk.in_tail = (uint8_t)((S.lk.in_tail + 1) % PJL_INBOX);
    return true;
}

static void link_frame(const uint8_t *d, int len, bool reliable)
{
    if (len < 2 || d[1] != PJL_PROTO) return;
    S.lk.last_rx_ms = now_ms();
    switch (d[0]) {
    case PJL_HELLO: {
        if (len < (int)sizeof(pjl_hello_t)) return;
        pjl_hello_t h;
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
    case PJL_START: {
        if (!reliable || len < (int)sizeof(pjl_start_t)) return;
        pjl_start_t m;
        memcpy(&m, d, sizeof m);
        if (m.guest_nonce != S.lk.nonce) return;    /* a game for an older me */
        if (S.overlay != OV_LOBBY && !(S.lk.playing && S.g.state == PJ_OVER)) return;
        /* the START may overtake the host's HELLO: the host is whoever sent it */
        S.lk.their_nonce = m.host_nonce;
        if (!S.lk.role_known) aos_hal_log(TAG, "link: guest");
        S.lk.is_host = false;
        S.lk.role_known = true;
        S.lk.game = m.game;
        S.lk.first = m.first;
        pjl_ready_t r = { .type = PJL_READY, .proto = PJL_PROTO, .host_nonce = m.host_nonce, .game = m.game };
        aos_hal_link_send_reliable(&r, sizeof r);
        link_play(m.seed, m.size < SIZES ? m.size : 1, m.theme < PJ_THEMES ? m.theme : 0, m.first);
        break;
    }
    case PJL_READY: {
        if (!reliable || !S.lk.is_host || !S.lk.start_sent || len < (int)sizeof(pjl_ready_t)) return;
        pjl_ready_t r;
        memcpy(&r, d, sizeof r);
        if (r.host_nonce != S.lk.nonce || r.game != S.lk.game) return;
        S.lk.start_sent = false;
        link_play(S.lk.seed, S.g_size, S.g_theme, S.lk.first);
        break;
    }
    case PJL_PICK: {
        if (!reliable || !S.lk.is_host || !S.lk.playing || len < (int)sizeof(pjl_pick_t)) return;
        pjl_pick_t m;
        memcpy(&m, d, sizeof m);
        if (m.game != S.lk.game) return;
        pjl_flip_t f = { .type = PJL_PICK, .game = m.game, .card = m.card, .who = 1 };
        if (!inbox_push(&f)) aos_hal_log(TAG, "host inbox full");
        break;
    }
    case PJL_FLIP: {
        if (!reliable || S.lk.is_host || !S.lk.playing || len < (int)sizeof(pjl_flip_t)) return;
        pjl_flip_t f;
        memcpy(&f, d, sizeof f);
        if (f.game != S.lk.game) return;
        if (!inbox_push(&f)) link_gone(_("Se desincronizó con %s"));
        break;
    }
    case PJL_AGAIN: {
        if (!reliable || !S.lk.playing || len < (int)sizeof(pjl_again_t)) return;
        pjl_again_t m;
        memcpy(&m, d, sizeof m);
        if (m.game != S.lk.game) return;
        S.lk.again_them = true;
        if (S.overlay == OV_END && !S.lk.again_me) {
            char b[80];
            snprintf(b, sizeof b, _("%s quiere otra"), rival_name());
            lv_label_set_text(S.ov_text, b);
        }
        break;
    }
    case PJL_BYE:
        if (S.lk.playing || S.lk.role_known) link_gone(_("%s salió del juego"));
        break;
    }
}

/* One touch that came over the link, applied when the table is quiet. */
static void link_apply(void)
{
    if (!S.lk.playing || !table_quiet()) return;
    pjl_flip_t f;
    if (!inbox_pop(&f)) return;
    if (S.lk.is_host) {
        /* the guest's touch: only on its turn and on a card that is down */
        if (S.g.turn != 1 || !pj_can_pick(&S.g, f.card)) {
            aos_hal_log(TAG, "guest pick %d refused", f.card);
            return;
        }
        link_send_flip(f.card, 1);
        flip_up(f.card);
        return;
    }
    uint32_t h = pj_hash(&S.g);
    if (f.seq != S.lk.seq || f.hash != h || f.card >= S.g.n || S.g.c[f.card].sym != f.sym ||
        f.who != S.g.turn || !pj_can_pick(&S.g, f.card)) {
        aos_hal_log(TAG, "desync: seq %u/%u hash %08x/%08x card %d", f.seq, S.lk.seq,
                    (unsigned)f.hash, (unsigned)h, f.card);
        link_gone(_("Se desincronizó con %s"));
        return;
    }
    S.lk.seq++;
    if (f.who == S.me) {
        S.lk.await = false;
        cursor_at(S.pick_cursor, -1);
    }
    flip_up(f.card);
}

static void link_tick(uint32_t now)
{
    if (!S.lk.up) return;
    aos_link_frame_t fr;
    while (aos_hal_link_recv_reliable(&fr) > 0) link_frame(fr.data, fr.len, true);
    while (aos_hal_link_recv(&fr) > 0) link_frame(fr.data, fr.len, false);
    if (aos_hal_link_reliable_lost()) {
        aos_hal_link_reliable_reset();
        if (S.lk.playing) link_gone(_("Sin señal de %s"));
    }

    aos_link_partner_t p;
    if (aos_hal_link_partner(&p) && p.valid) {
        S.lk.have_partner = true;
        memcpy(S.lk.their_mac, p.mac, 6);
        snprintf(S.lk.name, sizeof S.lk.name, "%s", p.name);
    }

    if (S.overlay == OV_LOBBY) {
        if (!S.lk.up) return;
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

    /* the host starts the next game when both asked for it */
    if (S.lk.is_host && S.g.state == PJ_OVER && S.lk.again_me && S.lk.again_them && !S.lk.start_sent) {
        host_start();
    }

    /* the other watch left the app: its beacon stops offering us */
    aos_link_neighbour_t nb[AOS_LINK_NEIGHBOURS];
    int n = aos_hal_link_neighbours(nb, AOS_LINK_NEIGHBOURS);
    bool offering = false;
    for (int i = 0; i < n; i++) {
        if (memcmp(nb[i].mac, S.lk.their_mac, 6) == 0 && strcmp(nb[i].app, PJL_APP) == 0) offering = true;
    }
    if (offering) S.lk.away_ms = now;
    else if (now - S.lk.away_ms > 6000) link_gone(_("%s salió del juego"));

    /* the guest's touch that the host never took: let the finger try again */
    if (S.lk.await && now - S.lk.await_ms > 3500) {
        S.lk.await = false;
        cursor_at(S.pick_cursor, -1);
    }
    link_apply();
}

/* -------------------------------------------------------------------------- */
/* The menu                                                                    */

static void mode_cb(lv_event_t *e)
{
    if (!s_pj || S.closing) return;
    S.mode = (int)(intptr_t)lv_event_get_user_data(e);
    aos_hal_beep(1100, 8);
    prefs_save_settings();
    menu_refresh();
}

static void size_cb(lv_event_t *e)
{
    if (!s_pj || S.closing) return;
    S.size = (int)(intptr_t)lv_event_get_user_data(e);
    aos_hal_beep(1100, 8);
    prefs_save_settings();
    menu_refresh();
}

static void theme_cb(lv_event_t *e)
{
    if (!s_pj || S.closing) return;
    int t = (int)(intptr_t)lv_event_get_user_data(e);
    aos_hal_beep(1100, 8);
    if (t == S.theme) return;
    S.theme = t;
    prefs_save_settings();
    table_paint(S.theme, false);
    menu_refresh();
}

static void level_cb(lv_event_t *e)
{
    if (!s_pj || S.closing) return;
    int d = (int)(intptr_t)lv_event_get_user_data(e);
    S.level = (S.level + d + PJ_LEVELS) % PJ_LEVELS;
    aos_hal_beep(1100, 8);
    prefs_save_settings();
    menu_refresh();
}

static void play_cb(lv_event_t *e)
{
    (void)e;
    if (!s_pj || S.closing || S.overlay != OV_NONE) return;
    aos_hal_beep(1400, 15);
    if (S.mode == MODE_LINK) link_enter();
    else game_start_local();
}

static void pause_cb(lv_event_t *e)
{
    (void)e;
    if (!s_pj || S.closing) return;
    if (S.overlay == OV_NONE) ov_open_pause();
}

static void menu_refresh(void)
{
    static const uint32_t MODE_TINT[MODES] = { 0x0A6CD6, 0x0A6CD6, 0xC77700, 0x7D3CC8 };
    for (int i = 0; i < MODES; i++) chip_style(S.m_mode[i], i == S.mode, MODE_TINT[i]);
    for (int i = 0; i < SIZES; i++) {
        chip_style(S.m_size[i], i == S.size, 0x0A6CD6);
        int st = stars_of(i, S.mode);
        for (int k = 0; k < 3; k++) {
            lv_image_set_src(S.m_star[i][k], &S.star_s[k < st ? 1 : 0].dsc);
            if (S.mode == MODE_LINK) lv_obj_add_flag(S.m_star[i][k], LV_OBJ_FLAG_HIDDEN);
            else lv_obj_remove_flag(S.m_star[i][k], LV_OBJ_FLAG_HIDDEN);
        }
    }
    for (int i = 0; i < PJ_THEMES; i++) chip_style(S.m_theme[i], i == S.theme, 0x0A6CD6);

    bool bot = S.mode == MODE_BOT;
    if (bot) {
        lv_obj_add_flag(S.m_hint, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(S.m_lvl, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(S.m_lvl_name, _(LEVEL_NAME[S.level]));
    } else {
        lv_obj_add_flag(S.m_lvl, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(S.m_hint, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(S.m_hint, _(MODE_HINT[S.mode]));
    }

    char b[80], t[16];
    b[0] = 0;
    if (S.mode == MODE_TIME && S.best_ms[S.size]) {
        fmt_time(t, sizeof t, (uint32_t)S.best_ms[S.size]);
        snprintf(b, sizeof b, "%s %s", _("Récord"), t);
    } else if (S.mode == MODE_MOVES && S.best_moves[S.size]) {
        snprintf(b, sizeof b, "%s %d %s", _("Récord"), (int)S.best_moves[S.size], _("intentos"));
    } else if (S.mode == MODE_LINK) {
        snprintf(b, sizeof b, "%s", _("El tablero lo elige el anfitrión"));
    }
    lv_label_set_text(S.m_record, b);
}

static void menu_build(lv_obj_t *root)
{
    S.menu = box_obj(root, 0, 0, AOS_SCREEN_W, AOS_SCREEN_H, 0, 0, 0);

    lv_obj_t *t = text_box(S.menu, _("Parejas"), aos_font_title, 0xFFFFFF, 60, 14, 248);
    (void)t;

    /* the four modes, two by two */
    for (int i = 0; i < MODES; i++) {
        int x = 24 + (i % 2) * 164, y = 56 + (i / 2) * 46;
        lv_obj_t *l;
        S.m_mode[i] = button(S.menu, _(MODE_NAME[i]), x, y, 156, 40, 0x2C2C2E, mode_cb, i, &l);
        lv_obj_set_style_text_font(l, aos_font_small, 0);
        lv_obj_center(l);
    }

    /* what the mode is, or the machine's memory */
    S.m_hint = text_box(S.menu, "", aos_font_small, 0x8E8E93, 24, 158, 320);
    S.m_lvl = box_obj(S.menu, 24, 148, 320, 40, 0, 0, 0);
    lv_obj_t *l;
    S.m_lvl_l = button(S.m_lvl, LV_SYMBOL_LEFT, 0, 0, 56, 40, 0x2C2C2E, level_cb, -1, &l);
    S.m_lvl_r = button(S.m_lvl, LV_SYMBOL_RIGHT, 264, 0, 56, 40, 0x2C2C2E, level_cb, 1, &l);
    S.m_lvl_name = text_box(S.m_lvl, "", aos_font_body, 0xFF9F0A, 60, 8, 200);

    /* the boards, with their stars */
    for (int i = 0; i < SIZES; i++) {
        int x = 24 + i * 82;
        S.m_size[i] = button(S.menu, SIZE_NAME[i], x, 196, 76, 52, 0x2C2C2E, size_cb, i, &l);
        lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 5);
        for (int k = 0; k < 3; k++) {
            S.m_star[i][k] = lv_image_create(S.m_size[i]);
            lv_image_set_src(S.m_star[i][k], &S.star_s[0].dsc);
            lv_obj_align(S.m_star[i][k], LV_ALIGN_BOTTOM_MID, (k - 1) * 17, -4);
            lv_obj_remove_flag(S.m_star[i][k], LV_OBJ_FLAG_CLICKABLE);
        }
    }

    /* the themes, each with its back */
    for (int i = 0; i < PJ_THEMES; i++) {
        int x = 24 + i * 110;
        S.m_theme[i] = button(S.menu, _(pj_theme_name(i)), x, 256, 100, 76, 0x2C2C2E, theme_cb, i, &l);
        lv_obj_set_style_text_font(l, aos_font_small, 0);
        lv_obj_align(l, LV_ALIGN_BOTTOM_MID, 0, -4);
        lv_obj_t *im = lv_image_create(S.m_theme[i]);
        lv_image_set_src(im, &S.m_back[i].dsc);
        lv_obj_align(im, LV_ALIGN_TOP_MID, 0, 5);
        lv_obj_remove_flag(im, LV_OBJ_FLAG_CLICKABLE);
    }

    button(S.menu, _("Jugar"), 84, 340, 200, 48, 0x30A14E, play_cb, 0, NULL);
    S.m_record = text_box(S.menu, "", aos_font_small, 0x8E8E93, 44, 398, 280);
}

/* -------------------------------------------------------------------------- */
/* The screen                                                                  */

static void game_build(lv_obj_t *root)
{
    S.game = box_obj(root, 0, 0, AOS_SCREEN_W, AOS_SCREEN_H, 0, 0, 0);
    lv_obj_add_flag(S.game, LV_OBJ_FLAG_HIDDEN);
    for (int k = 0; k < 2; k++) {
        int x = k ? 214 : 38;
        S.box[k] = box_obj(S.game, x, 6, 116, 48, C_ME, 0, 14);
        S.box_cap[k] = text_box(S.box[k], "", aos_font_small, 0x8E8E93, 2, 2, 112);
        S.box_val[k] = text_box(S.box[k], "", aos_font_body, 0xFFFFFF, 2, 22, 112);
    }
    lv_obj_t *l;
    S.pause_btn = button(S.game, LV_SYMBOL_PAUSE, 162, 10, 44, 40, 0x2C2C2E, pause_cb, 0, &l);
    S.msg = text_box(S.game, "", aos_font_body, 0x8E8E93, 34, 398, 300);

    S.bot_cursor = box_obj(S.game, 0, 0, 10, 10, 0, 0, 10);
    lv_obj_set_style_border_width(S.bot_cursor, 3, 0);
    lv_obj_set_style_border_color(S.bot_cursor, lv_color_hex(C_THEM), 0);
    lv_obj_add_flag(S.bot_cursor, LV_OBJ_FLAG_HIDDEN);
    S.pick_cursor = box_obj(S.game, 0, 0, 10, 10, 0, 0, 10);
    lv_obj_set_style_border_width(S.pick_cursor, 3, 0);
    lv_obj_set_style_border_color(S.pick_cursor, lv_color_hex(0xFFFFFF), 0);
    lv_obj_add_flag(S.pick_cursor, LV_OBJ_FLAG_HIDDEN);
}

static void overlay_build(lv_obj_t *root)
{
    S.dim = box_obj(root, 0, 0, AOS_SCREEN_W, AOS_SCREEN_H, 0x000000, 150, 0);
    lv_obj_add_flag(S.dim, LV_OBJ_FLAG_CLICKABLE);      /* takes the touches meant for the board */
    lv_obj_add_flag(S.dim, LV_OBJ_FLAG_HIDDEN);
    S.panel = box_obj(S.dim, 34, 70, 300, 300, C_PANEL, 250, 26);
    lv_obj_set_style_border_width(S.panel, 1, 0);
    lv_obj_set_style_border_color(S.panel, lv_color_hex(0x3A3A3C), 0);
    S.ov_title = text_box(S.panel, "", aos_font_title, 0xFFFFFF, 10, 14, 280);
    S.ov_text = text_box(S.panel, "", aos_font_body, 0xD0D0D4, 10, 120, 280);
    lv_label_set_long_mode(S.ov_text, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_line_space(S.ov_text, 6, 0);
    for (int i = 0; i < 3; i++) {
        S.ov_star[i] = lv_image_create(S.panel);
        lv_obj_remove_flag(S.ov_star[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(S.ov_star[i], LV_OBJ_FLAG_HIDDEN);
    }
    for (int i = 0; i < 4; i++) {
        S.ov_btn[i] = button(S.panel, "", 30, 60 + i * 58, 240, 48, 0x3A3A3C, ov_btn_cb, i, &S.ov_btn_l[i]);
        lv_obj_add_flag(S.ov_btn[i], LV_OBJ_FLAG_HIDDEN);
    }
}

static bool art_build(void)
{
    pj_cv_t cv;
    if (!pj_cv_init(&cv, 36, 46)) return false;
    for (int i = 0; i < PJ_THEMES; i++) {
        if (!pj_img_alloc(&S.m_back[i], 36, 46)) break;
        pj_art_card(&cv, i, -1);
        pj_img_from_cv(&S.m_back[i], &cv);
    }
    pj_cv_free(&cv);
    static const int SZ[2] = { 15, 56 };
    for (int s = 0; s < 2; s++) {
        if (!pj_cv_init(&cv, SZ[s], SZ[s])) return false;
        for (int lit = 0; lit < 2; lit++) {
            pj_img_t *im = s ? &S.star_b[lit] : &S.star_s[lit];
            if (!pj_img_alloc(im, SZ[s], SZ[s])) break;
            pj_art_star(&cv, lit != 0);
            pj_img_from_cv(im, &cv);
        }
        pj_cv_free(&cv);
    }
    return pj_img565_alloc(&S.table, AOS_SCREEN_W, AOS_SCREEN_H);
}

/* -------------------------------------------------------------------------- */
/* The frame                                                                   */

static void frame_cb(lv_timer_t *t)
{
    (void)t;
    if (!s_pj || S.closing) return;
    uint32_t now = now_ms();
    snd_tick(now);
    link_tick(now);

    if (S.pending_button) {
        S.pending_button = false;
        if (S.overlay == OV_LOBBY || S.overlay == OV_END || S.overlay == OV_GONE) go_menu();
        else if (S.overlay == OV_PAUSE) ov_close();
        else if (S.scr == SCR_GAME) ov_open_pause();
    }
    if (S.dev_play) {
        S.dev_play = false;
        if (S.mode == MODE_LINK) link_enter();
        else game_start_local();
    }
    if (S.scr != SCR_GAME || !S.in_game) return;

    if (S.preparing) {
        prepare_step(now);
        return;
    }
    if (S.dealing) deal_step(now);
    for (int i = 0; i < S.g.n; i++) view_step(i, now);
    shake_step(now);
    wave_step(now);
    if (S.overlay == OV_NONE || S.overlay == OV_END || link_game()) judge_step(now);
    bot_tick(now);
    auto_tick(now);
    hud_clock(now);
    end_step(now);
    if (S.dev_again && S.overlay == OV_END && now - S.ov_t0 > 2500 && !S.lk.again_me) again_cb();
    if (S.g.state == PJ_OVER && S.end_at && (int32_t)(now - S.end_at) >= 0 && S.overlay == OV_NONE) {
        S.end_at = 0;
        ov_open_end();
    }
}

/* -------------------------------------------------------------------------- */
/* The app                                                                     */

static void *pj_create(aos_app_t *self, lv_obj_t *root)
{
    (void)self;
    s_pj = pj_alloc(sizeof(pj_t));
    if (!s_pj) return NULL;
    memset(s_pj, 0, sizeof(pj_t));
    S.root = root;
    S.rng = (uint32_t)aos_hal_uptime_ms() * 2654435761u + 0x1234567u;
    S.lk.await_card = -1;
    for (int i = 0; i < PJ_MAX_CARDS; i++) S.v[i].slot = -1;
    prefs_load();

    int v;
    if (dev_env("PJ_MODE", &v) && v >= 0 && v < MODES) S.mode = v;
    if (dev_env("PJ_SIZE", &v) && v >= 0 && v < SIZES) S.size = v;
    if (dev_env("PJ_THEME", &v) && v >= 0 && v < PJ_THEMES) S.theme = v;
    if (dev_env("PJ_LEVEL", &v) && v >= 0 && v < PJ_LEVELS) S.level = v;
    if (dev_env("PJ_AUTO", &v)) S.auto_pairs = v;
    if (dev_env("PJ_MISS", &v)) S.auto_miss = v;
    if (dev_env("PJ_SEED", &v)) S.dev_seed = (uint32_t)v;
    if (dev_env("PJ_PLAY", &v)) S.dev_play = v != 0;
    if (dev_env("PJ_AGAIN", &v)) S.dev_again = v != 0;

    lv_obj_set_style_bg_color(root, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    if (!art_build()) {
        aos_hal_log(TAG, "no memory for the pictures");
    }
    S.table_obj = lv_image_create(root);
    lv_image_set_src(S.table_obj, &S.table.dsc);
    lv_obj_set_pos(S.table_obj, 0, 0);
    lv_obj_remove_flag(S.table_obj, LV_OBJ_FLAG_CLICKABLE);
    board_geom(S.size);
    table_paint(S.theme, false);

    menu_build(root);
    game_build(root);
    overlay_build(root);
    S.scr = SCR_MENU;
    menu_refresh();
    S.timer = lv_timer_create(frame_cb, FRAME_MS, NULL);
    return s_pj;
}

static void pj_destroy(aos_app_t *self, void *inst)
{
    (void)inst;
    if (!s_pj) return;
    S.closing = true;
    if (S.timer) lv_timer_delete(S.timer);
    S.timer = NULL;
    link_down();
    /* the objects first, with the context standing: the images point at
     * buffers about to be freed */
    if (self && self->root) lv_obj_clean(self->root);
    board_images_free();
    for (int i = 0; i < PJ_THEMES; i++) pj_img_free(&S.m_back[i]);
    for (int i = 0; i < 2; i++) {
        pj_img_free(&S.star_s[i]);
        pj_img_free(&S.star_b[i]);
    }
    pj_img_free(&S.table);
    free(s_pj);
    s_pj = NULL;
}

static bool pj_back(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    if (!s_pj) return false;
    if (S.overlay == OV_LOBBY || S.overlay == OV_GONE || S.overlay == OV_END) {
        go_menu();
        return true;
    }
    if (S.scr != SCR_GAME) return false;
    if (S.overlay == OV_PAUSE) ov_close();
    else ov_open_pause();
    return true;
}

static bool pj_button(aos_app_t *self, void *inst, int action)
{
    (void)self;
    (void)inst;
    if (!s_pj || action != AOS_BUTTON_CLICK) return false;
    if (S.scr != SCR_GAME && S.overlay != OV_LOBBY) return false;     /* the menu: out */
    S.pending_button = true;            /* acted on in the next frame, like back */
    return true;
}

/* The icon: two cards, the one behind face down, the one in front with its
 * picture up. No rotated shapes: the menu redraws icons while it scrolls. */
static const uint8_t PJ_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, -12, -6, 36, 48, 6, AIC_C_TEXT, 110),
    AIC_INTO,
    AIC_RECT(AIC_CENTER, 0, 0, 26, 38, 4, AIC_C_TEXT, 0),
    AIC_BORDER(2, AIC_C_TEXT, 200),
    AIC_OUT,
    AIC_RECT(AIC_CENTER, 11, 6, 36, 48, 6, AIC_C_TEXT, 255),
    AIC_INTO,
    AIC_RECT(AIC_CENTER, 0, 0, 22, 22, AIC_CIRCLE, AIC_C_LIT(0xE63946), 255),
    AIC_OUT,
    AIC_END
};

static bool pj_init(aos_app_t *app)
{
    app->desc.id       = "demo.parejas";
    app->desc.name     = "Parejas";
    app->desc.icon     = LV_SYMBOL_IMAGE;
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = 0x2E7D4F;
    app->desc.color_b  = 0x123D28;
    app->desc.order    = 152;
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN;
    aos_icon_set_ops(app, PJ_ICON, sizeof PJ_ICON);

    app->create  = pj_create;
    app->destroy = pj_destroy;
    app->back    = pj_back;
    app->button  = pj_button;
    return true;
}

AOS_APP_ENTRY(pj_init);

/*
 * Development switches (simulator; getenv() is NULL on the watch):
 *
 *   PJ_MODE=0..3    0 clock, 1 tries, 2 the machine, 3 two watches
 *   PJ_SIZE=0..3    4x3, 4x4, 5x4, 6x5
 *   PJ_THEME=0..2   shapes, food, animals
 *   PJ_LEVEL=0..3   the machine's memory
 *   PJ_PLAY=1       straight into a game (or the waiting room) from the menu
 *   PJ_AUTO=<n>     find n pairs by itself in my turns (all of them in a duel)
 *   PJ_MISS=<pct>   ... and miss this often
 *   PJ_SEED=<n>     the board's seed (the host's, in a duel)
 *   PJ_AGAIN=1      presses Otra / Revancha by itself on the results
 */
