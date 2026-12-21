/*
 * AmoledOS - Criaturas míticas: a sanctuary of mythical creatures that grows
 * a little at a time and keeps going while the watch sleeps.
 *
 * Six nests on a floating island, ten species from the phoenix to the yeti,
 * eggs that take from a minute to four hours, creatures that evolve through
 * four forms (cría, joven, adulta, ascendida) as they level up, crosses that
 * give a rare creature (one species' body in another's element, 90 of them)
 * and a bestiary of 10 x 10 to fill. Three short games with a creature -
 * Duel, Flight, Runes - pay in essence.
 *
 * Nothing runs in the background. The game keeps the epoch second of its
 * last accrual; on opening it counts what the sanctuary produced since then
 * (twelve hours at most) and says so: "Mientras no estabas...".
 *
 * The art is 3D, modelled and rendered in Blender by script
 * (tools/blender), packed in criaturas.pak on the card (cr_pak.c) and
 * coloured here by region, so a rare creature costs no art (cr_art.c).
 * Drawing: LVGL objects over still backgrounds. A creature's four idle
 * frames and its blink are painted once into images; every few seconds one
 * of them blinks, plays its loop or hops at 8 frames a second; in between,
 * and with the screen off, nothing is drawn. Every image lives in PSRAM.
 *
 * Development switches (getenv is always NULL on the board):
 *   CRIATURAS_NEW=1      start from the first egg, ignoring the saved game
 *   CRIATURAS_DEMO=1     a sanctuary well on its way, for pictures
 *   CRIATURAS_AWAY=<s>   as if the watch had been <s> seconds away
 *   CRIATURAS_SKIP=<s>   each press of the physical button (space in the
 *                        simulator) moves the clock <s> seconds on
 *   CRIATURAS_RICH=<n>   n more essence
 *   CRIATURAS_SHOW=<scr> open a screen: beast, play, pick, incub, shop, best,
 *                        duel, flight, runes
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "aos_app.h"
#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include "cr_art.h"
#include "cr_game.h"
#include "cr_mini.h"
#include "cr_pak.h"
#include "cr_text.h"

#define SCR_W         368
#define SCR_H         448
#define TICK_MS       125           /* 8 frames a second at most */
#define SAVE_MS       60000
#define AWAY_CARD_S   600           /* the summary, after ten minutes away */

#define C_TEXT   0xFFFFFF
#define C_DIM    0x9A94A8
#define C_GOLD   0xFFD86A
#define C_CARD   0x1A1822
#define C_CARD2  0x2A2734
#define C_GREEN  0x2E9E5E
#define C_RED    0xFF7A6A

/* An egg with a crack and three specks, over a glow. */
static const uint8_t CRIATURAS_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, 0, 2, 50, 62, AIC_CIRCLE, AIC_C_TEXT, 255),
    AIC_INTO,
    AIC_RECT(AIC_TOP_MID, -9, 14, 10, 10, AIC_CIRCLE, AIC_C_LIT(0xFFB44A), 255),
    AIC_RECT(AIC_TOP_MID, 11, 24, 8, 8, AIC_CIRCLE, AIC_C_LIT(0xFF7A4A), 255),
    AIC_RECT(AIC_TOP_MID, -4, 38, 12, 12, AIC_CIRCLE, AIC_C_LIT(0xF04A8A), 255),
    AIC_RECT(AIC_CENTER, 10, 14, 6, 6, AIC_CIRCLE, AIC_C_LIT(0xFFB44A), 255),
    AIC_OUT,
    AIC_RECT(AIC_TOP_MID, 0, 6, 6, 6, AIC_CIRCLE, AIC_C_YELLOW, 255),
    AIC_RECT(AIC_TOP_MID, -22, 16, 4, 4, AIC_CIRCLE, AIC_C_YELLOW, 220),
    AIC_RECT(AIC_TOP_MID, 22, 20, 4, 4, AIC_CIRCLE, AIC_C_YELLOW, 220),
    AIC_END
};

enum { SCR_HOME, SCR_BEAST, SCR_PLAY, SCR_PICK, SCR_INCUB, SCR_BEST, SCR_GAME, SCR_N };
enum { OV_NONE, OV_AWAY, OV_HATCH, OV_NEST, OV_RELEASE, OV_CROSS, OV_RESULT };
enum { AN_NONE, AN_BLINK, AN_IDLE, AN_HOP };

/* A creature on screen: its four idle frames and the blink, painted once. */
#define LOOK_BLINK CR_FRAMES
typedef struct {
    lv_obj_t *img;
    cr_pic_t  look[CR_FRAMES + 1];
    int       cx, ground;      /* where its feet go, in its parent */
    bool      large;           /* the creature's page: twice the size */
    bool      mirror;
    int8_t    body, elem, stage;   /* what is painted; -1 nothing */
    uint32_t  next;            /* next small action */
    uint8_t   anim, step;
    int8_t    shown;           /* the look shown */
    int8_t    dy;
    bool      sleeping;
} actor_t;

typedef struct {
    lv_obj_t *chip, *chip_l, *zz, *tap;
    actor_t   act;
    int       x, y;            /* the nest on the island */
    int8_t    state;           /* -1 locked, 0 free, 1 creature: what it shows */
} nest_ui_t;

#define SHOP_N CR_N_SPECIES
#define PICK_N (CR_NESTS - 1)

typedef struct {
    aos_app_t  *self;
    lv_obj_t   *root;
    lv_timer_t *timer;
    bool        closing;
    uint32_t    rng;

    cr_game_t   g;
    bool        time_ok;
    int32_t     base_s;        /* without a valid clock: stamp + uptime */
    uint32_t    base_ms;
    int32_t     skip_s;        /* CRIATURAS_SKIP */
    volatile bool skip_req;
    uint32_t    last_sec_ms, last_save_ms;
    bool        was_active;
    bool        dirty;

    lv_obj_t   *page[SCR_N];
    int         scr;
    int         sel;           /* the nest of the beast page */
    int         pick_for[PICK_N];
    int         pending_hatch; /* a nest whose birth is still to be told */

    /* home */
    lv_obj_t   *l_ess, *l_rate, *ess_row, *island_o, *l_nopak;
    cr_pic_t    ess_icon, island;
    nest_ui_t   nest[CR_NESTS];
    lv_obj_t   *b_incub, *l_incub, *i_incub, *b_best;
    cr_pic_t    egg_small;
    int8_t      egg_small_elem;

    /* beast */
    lv_obj_t   *b_title, *b_sub, *b_hab, *b_lvl, *b_rate, *b_note;
    lv_obj_t   *b_up, *b_up_l, *b_up_c, *b_play, *b_cross, *b_free;
    actor_t     b_act;

    /* play */
    lv_obj_t   *p_title, *p_btn[CR_MINI_N], *p_desc[CR_MINI_N];

    /* pick */
    lv_obj_t   *k_title, *k_empty, *k_row[PICK_N], *k_img[PICK_N], *k_name[PICK_N], *k_res[PICK_N];
    cr_pic_t    k_pic[PICK_N];
    int         k_cross_with;

    /* incubator */
    lv_obj_t   *n_title, *n_eggv, *n_egg, *n_name, *n_time, *n_bar, *n_fill, *n_note;
    cr_pic_t    n_eggimg;
    int8_t      n_eggelem;
    lv_obj_t   *n_list, *n_row[SHOP_N], *n_rimg[SHOP_N], *n_rname[SHOP_N], *n_rinfo[SHOP_N];
    cr_pic_t    n_rpic[SHOP_N];
    int8_t      n_rstate[SHOP_N];

    /* bestiary */
    lv_obj_t   *s_title, *s_img, *s_name, *s_hint;
    cr_img_t    s_pic;

    /* the game */
    cr_mini_t  *mini;
    int         mini_mode;

    /* the card */
    lv_obj_t   *ov, *ov_box, *ov_img, *ov_title, *ov_text, *ov_btn, *ov_btn_l, *ov_btn2;
    cr_pic_t    ov_pic;
    int         ov_kind;
    int         ov_arg;
} cr_app_t;

/* ---- small things ----------------------------------------------------------------- */

static uint32_t rnd(cr_app_t *a)
{
    a->rng ^= a->rng << 13;
    a->rng ^= a->rng >> 17;
    a->rng ^= a->rng << 5;
    return a->rng;
}

static uint32_t ms_now(void)
{
    return (uint32_t)aos_hal_uptime_ms();
}

static int32_t now_s(cr_app_t *a)
{
    int32_t t;
    if (a->time_ok) {
        t = (int32_t)time(NULL);
    } else {
        t = a->base_s + (int32_t)((ms_now() - a->base_ms) / 1000u);
    }
    return t + a->skip_s;
}

static lv_obj_t *mk_box(lv_obj_t *p, int x, int y, int w, int h, uint32_t col, int radius)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, lv_color_hex(col), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static lv_obj_t *mk_label(lv_obj_t *p, const lv_font_t *f, uint32_t col, const char *t)
{
    lv_obj_t *l = lv_label_create(p);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
    lv_label_set_text(l, t);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

/* a label across the screen, centred */
static lv_obj_t *mk_line(lv_obj_t *p, const lv_font_t *f, uint32_t col, int y, int margin)
{
    lv_obj_t *l = mk_label(p, f, col, "");
    lv_obj_set_width(l, SCR_W - 2 * margin);
    lv_obj_set_pos(l, margin, y);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    return l;
}

static void set_text(lv_obj_t *l, const char *t)
{
    const char *cur = lv_label_get_text(l);
    if (!cur || strcmp(cur, t) != 0) {
        lv_label_set_text(l, t);
    }
}

static void set_color(lv_obj_t *o, uint32_t col)
{
    lv_color_t c = lv_color_hex(col);
    if (!lv_color_eq(lv_obj_get_style_text_color(o, 0), c)) {
        lv_obj_set_style_text_color(o, c, 0);
    }
}

static void set_bg(lv_obj_t *o, uint32_t col)
{
    lv_color_t c = lv_color_hex(col);
    if (!lv_color_eq(lv_obj_get_style_bg_color(o, 0), c)) {
        lv_obj_set_style_bg_color(o, c, 0);
    }
}

static void set_hidden(lv_obj_t *o, bool hidden)
{
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN) != hidden) {
        if (hidden) {
            lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static lv_obj_t *mk_button(lv_obj_t *p, int x, int y, int w, int h, uint32_t col,
                           lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = mk_box(p, x, y, w, h, col, h / 2 > 24 ? 24 : h / 2);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(b, LV_OPA_70, LV_STATE_PRESSED);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    return b;
}

static lv_obj_t *btn_label(lv_obj_t *b, const lv_font_t *f, const char *t)
{
    lv_obj_t *l = mk_label(b, f, C_TEXT, t);
    lv_obj_center(l);
    return l;
}

static void beep_ok(void)
{
    aos_hal_beep(988, 40);
}

static void beep_no(void)
{
    aos_hal_beep(220, 60);
}

static void toast_short(uint64_t need)
{
    char n[24], b[64];
    cr_fmt_num(need, n, sizeof n);
    snprintf(b, sizeof b, _("Faltan %s de esencia"), n);
    aos_ui_toast(b, 1500);
    beep_no();
}

/* ---- saving --------------------------------------------------------------------------- */

#define SAVE_VER 1

static void save(cr_app_t *a)
{
    cr_game_t *g = &a->g;
    char k[8];
    aos_hal_pref_set_i32("cr_v", SAVE_VER);
    aos_hal_pref_set_i32("cr_e0", (int32_t)(uint32_t)(g->essence & 0xFFFFFFFFu));
    aos_hal_pref_set_i32("cr_e1", (int32_t)(uint32_t)(g->essence >> 32));
    aos_hal_pref_set_i32("cr_fr", (int32_t)g->frac);
    aos_hal_pref_set_i32("cr_ts", g->stamp);
    aos_hal_pref_set_i32("cr_op", g->open);
    for (int i = 0; i < CR_NESTS; i++) {
        const cr_beast_t *b = &g->nest[i];
        int32_t v = b->used ? (1 | (b->body << 4) | (b->elem << 8) | (b->level << 12)) : 0;
        snprintf(k, sizeof k, "cr_n%d", i);
        aos_hal_pref_set_i32(k, v);
        snprintf(k, sizeof k, "cr_r%d", i);
        aos_hal_pref_set_i32(k, b->rest_until);
    }
    aos_hal_pref_set_i32("cr_eg", g->egg_on ? (1 | (g->egg_body << 4) | (g->egg_elem << 8)) : 0);
    aos_hal_pref_set_i32("cr_et", g->egg_ready);
    for (int i = 0; i < 4; i++) {
        snprintf(k, sizeof k, "cr_s%d", i);
        aos_hal_pref_set_i32(k, (int32_t)g->seen[i]);
    }
    aos_hal_pref_set_i32("cr_ar", g->arena);
    aos_hal_pref_set_i32("cr_ht", (int32_t)g->hatched);
    a->dirty = false;
    a->last_save_ms = ms_now();
}

static int32_t pref(const char *k, int32_t def)
{
    int32_t v;
    return aos_hal_pref_get_i32(k, &v) ? v : def;
}

/* false: no saved game */
static bool load(cr_app_t *a)
{
    cr_game_t *g = &a->g;
    if (pref("cr_v", 0) != SAVE_VER) {
        return false;
    }
    char k[8];
    memset(g, 0, sizeof *g);
    g->essence = (uint64_t)(uint32_t)pref("cr_e0", 0) | ((uint64_t)(uint32_t)pref("cr_e1", 0) << 32);
    g->frac = (uint32_t)pref("cr_fr", 0) % 3600u;
    g->stamp = pref("cr_ts", 0);
    int op = pref("cr_op", CR_NESTS_FREE);
    g->open = (uint8_t)(op < CR_NESTS_FREE ? CR_NESTS_FREE : (op > CR_NESTS ? CR_NESTS : op));
    for (int i = 0; i < CR_NESTS; i++) {
        snprintf(k, sizeof k, "cr_n%d", i);
        int32_t v = pref(k, 0);
        cr_beast_t *b = &g->nest[i];
        int body = (v >> 4) & 15, elem = (v >> 8) & 15, lvl = (v >> 12) & 15;
        if ((v & 1) && body < CR_N_SPECIES && elem < CR_N_SPECIES && lvl >= 1 &&
            lvl <= CR_LVL_MAX && i < g->open) {
            b->used = 1;
            b->body = (uint8_t)body;
            b->elem = (uint8_t)elem;
            b->level = (uint8_t)lvl;
            snprintf(k, sizeof k, "cr_r%d", i);
            b->rest_until = pref(k, 0);
        }
    }
    int32_t e = pref("cr_eg", 0);
    if ((e & 1) && ((e >> 4) & 15) < CR_N_SPECIES && ((e >> 8) & 15) < CR_N_SPECIES) {
        g->egg_on = 1;
        g->egg_body = (uint8_t)((e >> 4) & 15);
        g->egg_elem = (uint8_t)((e >> 8) & 15);
        g->egg_ready = pref("cr_et", 0);
    }
    for (int i = 0; i < 4; i++) {
        snprintf(k, sizeof k, "cr_s%d", i);
        g->seen[i] = (uint32_t)pref(k, 0);
    }
    g->arena = (uint16_t)pref("cr_ar", 0);
    g->hatched = (uint32_t)pref("cr_ht", 0);
    return true;
}

/* ---- actors ----------------------------------------------------------------------------- */

static void actor_init(actor_t *ac, lv_obj_t *parent, int cx, int ground, bool large)
{
    memset(ac, 0, sizeof *ac);
    ac->img = lv_image_create(parent);
    lv_obj_remove_flag(ac->img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(ac->img, LV_OBJ_FLAG_HIDDEN);
    ac->cx = cx;
    ac->ground = ground;
    ac->large = large;
    ac->body = ac->elem = ac->stage = -1;
    ac->shown = -1;
}

static void actor_free(actor_t *ac)
{
    for (int k = 0; k <= CR_FRAMES; k++) {
        cr_pic_free(&ac->look[k]);
    }
    ac->body = ac->elem = ac->stage = -1;
}

static void actor_place(actor_t *ac)
{
    const cr_pic_t *p = &ac->look[ac->shown < 0 ? 0 : ac->shown];
    lv_obj_set_pos(ac->img, ac->cx - p->ax, ac->ground - p->ay + ac->dy);
}

static void actor_look(actor_t *ac, int look)
{
    if (ac->shown != look && ac->look[look].img.buf) {
        lv_image_set_src(ac->img, &ac->look[look].img.dsc);
        ac->shown = (int8_t)look;
        actor_place(ac);
    }
}

/* paint a creature into the actor if it is not that one already */
/* paint a creature into the actor if it is not that one already */
static void actor_set(cr_app_t *a, actor_t *ac, const cr_beast_t *b)
{
    if (!b || !b->used || !cr_art_ok()) {
        set_hidden(ac->img, true);
        return;
    }
    int stage = cr_stage(b);
    if (ac->body != b->body || ac->elem != b->elem || ac->stage != stage || !ac->look[0].img.buf) {
        /* the image must not show a buffer being freed */
        set_hidden(ac->img, true);
        lv_image_set_src(ac->img, NULL);
        actor_free(ac);
        unsigned fl = ac->mirror ? CR_PAINT_MIRROR : 0u;
        for (int f = 0; f < CR_FRAMES; f++) {
            cr_pic_beast(&ac->look[f], b->body, b->elem, stage, f, ac->large, fl);
        }
        cr_pic_beast(&ac->look[LOOK_BLINK], b->body, b->elem, stage, 0, ac->large,
                     fl | CR_PAINT_BLINK);
        ac->body = (int8_t)b->body;
        ac->elem = (int8_t)b->elem;
        ac->stage = (int8_t)stage;
        ac->shown = -1;
        ac->anim = AN_NONE;
        ac->dy = 0;
        ac->next = ms_now() + 600 + rnd(a) % 3000;
    }
    actor_look(ac, ac->sleeping ? LOOK_BLINK : 0);
    set_hidden(ac->img, false);
}

/* every few seconds a creature blinks, runs its idle loop or hops; in
 * between nothing changes and nothing is drawn */
static void actor_tick(cr_app_t *a, actor_t *ac, uint32_t t)
{
    if (ac->body < 0 || lv_obj_has_flag(ac->img, LV_OBJ_FLAG_HIDDEN)) {
        return;
    }
    if (ac->sleeping) {
        if (ac->anim != AN_NONE || ac->dy) {
            ac->anim = AN_NONE;
            ac->dy = 0;
            actor_place(ac);
        }
        actor_look(ac, LOOK_BLINK);
        return;
    }
    if (ac->anim == AN_NONE) {
        if ((int32_t)(t - ac->next) < 0) {
            return;
        }
        uint32_t r = rnd(a) % 100;
        ac->anim = r < 35 ? AN_BLINK : (r < 85 ? AN_IDLE : AN_HOP);
        ac->step = 0;
    }
    bool end = false;
    switch (ac->anim) {
    case AN_BLINK:
        actor_look(ac, ac->step < 2 ? LOOK_BLINK : 0);
        end = ac->step >= 2;
        break;
    case AN_IDLE:
        /* the loop twice: 1 2 3 0 1 2 3 0, at 8 frames a second */
        actor_look(ac, (ac->step + 1) % CR_FRAMES);
        end = ac->step >= 2 * CR_FRAMES - 1;
        break;
    case AN_HOP: {
        static const int8_t H[] = { -2, -4, -5, -4, -2, 0 };
        int dy = H[ac->step] * (ac->large ? 2 : 1);
        if (dy != ac->dy) {
            ac->dy = (int8_t)dy;
            actor_place(ac);
        }
        end = ac->step >= sizeof H - 1;
        break;
    }
    default:
        end = true;
        break;
    }
    ac->step++;
    if (end) {
        ac->anim = AN_NONE;
        ac->next = t + 2500 + rnd(a) % 5500;
    }
}

/* ---- forward ------------------------------------------------------------------------------ */

static void show(cr_app_t *a, int scr);
static void card(cr_app_t *a, int kind, int arg);
static void refresh_all(cr_app_t *a);

/* ---- home ------------------------------------------------------------------------------ */


static void nest_cb(lv_event_t *e)
{
    cr_app_t *a = lv_event_get_user_data(e);
    lv_obj_t *t = lv_event_get_current_target(e);
    int i = 0;
    while (i < CR_NESTS && a->nest[i].tap != t) {
        i++;
    }
    if (i == CR_NESTS || a->closing) {
        return;
    }
    if (i >= a->g.open) {
        if (i == a->g.open) {
            card(a, OV_NEST, 0);
        } else {
            aos_ui_toast(_("Primero abrí el nido anterior"), 1500);
        }
        return;
    }
    if (!a->g.nest[i].used) {
        show(a, SCR_INCUB);
        return;
    }
    a->sel = i;
    show(a, SCR_BEAST);
}

static void incub_cb(lv_event_t *e)
{
    show(lv_event_get_user_data(e), SCR_INCUB);
}

static void best_cb(lv_event_t *e)
{
    show(lv_event_get_user_data(e), SCR_BEST);
}

/* The sanctuary: a floating island rendered in Blender with its six nests,
 * the creatures standing on them (back to front), a chip under each nest
 * and, over everything, an invisible tap area per nest. */
static void build_home(cr_app_t *a)
{
    lv_obj_t *p = a->page[SCR_HOME];

    /* a few still stars on the black */
    for (int i = 0; i < 34; i++) {
        int sz = 1 + (int)(rnd(a) % 2);
        lv_obj_t *d = mk_box(p, 8 + (int)(rnd(a) % 352), 64 + (int)(rnd(a) % 330), sz, sz, 0xB8C0FF, 1);
        lv_obj_set_style_bg_opa(d, (lv_opa_t)(50 + rnd(a) % 140), 0);
    }
    a->island_o = lv_image_create(p);
    lv_obj_remove_flag(a->island_o, LV_OBJ_FLAG_CLICKABLE);
    if (cr_pic_island(&a->island)) {
        lv_image_set_src(a->island_o, &a->island.img.dsc);
        lv_obj_set_pos(a->island_o, 184 - a->island.ax, 232 - a->island.ay);
    }

    /* the creatures, from the back of the island to the front */
    int order[CR_NESTS];
    for (int i = 0; i < CR_NESTS; i++) {
        order[i] = i;
        cr_art_nest(i, &a->nest[i].x, &a->nest[i].y);
    }
    for (int i = 0; i < CR_NESTS; i++) {
        for (int j = i + 1; j < CR_NESTS; j++) {
            if (a->nest[order[j]].y < a->nest[order[i]].y) {
                int t = order[i];
                order[i] = order[j];
                order[j] = t;
            }
        }
    }
    for (int k = 0; k < CR_NESTS; k++) {
        nest_ui_t *n = &a->nest[order[k]];
        actor_init(&n->act, p, n->x, n->y + 4, false);
        n->act.mirror = n->x > SCR_W / 2;          /* the right ones look in */
    }
    for (int i = 0; i < CR_NESTS; i++) {
        nest_ui_t *n = &a->nest[i];
        n->chip = mk_box(p, n->x - 34, n->y - 16, 68, 20, 0x000000, 10);
        lv_obj_set_style_bg_opa(n->chip, LV_OPA_60, 0);
        n->chip_l = mk_label(n->chip, &aos_montserrat_14, C_TEXT, "");
        lv_obj_center(n->chip_l);
        n->zz = mk_label(p, aos_font_small, 0xB8C8FF, "z z");
        lv_obj_set_pos(n->zz, n->x + 16, n->y - 74);
        n->state = -2;
    }
    /* back to front too, so that where two overlap the nearer one wins */
    for (int k = 0; k < CR_NESTS; k++) {
        nest_ui_t *n = &a->nest[order[k]];
        n->tap = lv_obj_create(p);
        lv_obj_remove_style_all(n->tap);
        lv_obj_set_pos(n->tap, n->x - 52, n->y - 72);
        lv_obj_set_size(n->tap, 104, 96);
        lv_obj_add_flag(n->tap, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(n->tap, nest_cb, LV_EVENT_CLICKED, a);
    }

    /* the essence, the one number that matters */
    a->ess_row = lv_obj_create(p);
    lv_obj_remove_style_all(a->ess_row);
    lv_obj_set_size(a->ess_row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(a->ess_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(a->ess_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(a->ess_row, 8, 0);
    lv_obj_remove_flag(a->ess_row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(a->ess_row, LV_ALIGN_TOP_MID, 0, 10);
    lv_obj_t *ic = lv_image_create(a->ess_row);
    lv_obj_remove_flag(ic, LV_OBJ_FLAG_CLICKABLE);
    if (cr_pic_ess(&a->ess_icon, CR_SIZE_S)) {
        lv_image_set_src(ic, &a->ess_icon.img.dsc);
    }
    a->l_ess = mk_label(a->ess_row, aos_font_title, C_GOLD, "0");
    a->l_rate = mk_line(p, aos_font_small, C_DIM, 44, 60);

    a->b_incub = mk_button(p, 16, 364, 216, 44, C_CARD2, incub_cb, a);
    a->i_incub = lv_image_create(a->b_incub);
    lv_obj_remove_flag(a->i_incub, LV_OBJ_FLAG_CLICKABLE);
    a->egg_small_elem = -1;
    a->l_incub = mk_label(a->b_incub, aos_font_small, C_TEXT, "");
    lv_obj_set_pos(a->l_incub, 44, 12);
    lv_obj_set_width(a->l_incub, 166);
    lv_label_set_long_mode(a->l_incub, LV_LABEL_LONG_MODE_DOTS);
    a->b_best = mk_button(p, 240, 364, 112, 44, C_CARD2, best_cb, a);
    btn_label(a->b_best, aos_font_small, _("Bestiario"));

    a->l_nopak = mk_line(p, aos_font_body, C_RED, 190, 30);
    lv_label_set_long_mode(a->l_nopak, LV_LABEL_LONG_MODE_WRAP);
    set_text(a->l_nopak, cr_art_ok() ? "" : _("Falta criaturas.pak en la tarjeta"));
}

static void refresh_nest(cr_app_t *a, int i)
{
    nest_ui_t *n = &a->nest[i];
    const cr_game_t *g = &a->g;
    const cr_beast_t *b = &g->nest[i];
    int state = i >= g->open ? -1 : (b->used ? 1 : 0);
    char buf[48], num[24];

    if (state != 1) {
        set_hidden(n->act.img, true);
        set_hidden(n->zz, true);
        if (state == 0) {
            set_text(n->chip_l, _("Libre"));
            set_color(n->chip_l, C_DIM);
            set_hidden(n->chip, false);
        } else if (i == g->open) {
            cr_fmt_num(cr_nest_cost(g), num, sizeof num);
            snprintf(buf, sizeof buf, _("Abrir %s"), num);
            set_text(n->chip_l, buf);
            set_color(n->chip_l, g->essence >= cr_nest_cost(g) ? C_GOLD : 0x8A8498);
            set_hidden(n->chip, false);
        } else {
            set_hidden(n->chip, true);
        }
        lv_obj_update_layout(n->chip_l);
        lv_obj_set_width(n->chip, lv_obj_get_width(n->chip_l) + 20);
        lv_obj_set_x(n->chip, n->x - lv_obj_get_width(n->chip) / 2);
        n->state = (int8_t)state;
        return;
    }
    n->state = 1;
    n->act.sleeping = b->rest_until > now_s(a);
    actor_set(a, &n->act, b);
    set_hidden(n->zz, !n->act.sleeping);
    /* a creature needs no chip: its page has the numbers, and a chip would
     * cover the one standing in front */
    set_hidden(n->chip, true);
}

static void refresh_header(cr_app_t *a)
{
    char num[24], buf[64];
    cr_fmt_num(a->g.essence, num, sizeof num);
    set_text(a->l_ess, num);
    cr_fmt_num(cr_total_rate(&a->g), num, sizeof num);
    snprintf(buf, sizeof buf, _("%s por hora"), num);
    set_text(a->l_rate, buf);
}

static void refresh_incub_button(cr_app_t *a)
{
    const cr_game_t *g = &a->g;
    char buf[64], t[24];
    if (g->egg_on) {
        if (a->egg_small_elem != g->egg_elem) {
            lv_image_set_src(a->i_incub, NULL);
            cr_pic_free(&a->egg_small);
            if (cr_pic_egg(&a->egg_small, g->egg_elem, CR_SIZE_S, 0, 0)) {
                lv_image_set_src(a->i_incub, &a->egg_small.img.dsc);
                lv_obj_set_pos(a->i_incub, 26 - a->egg_small.ax, 36 - a->egg_small.ay);
            }
            a->egg_small_elem = (int8_t)g->egg_elem;
        }
        set_hidden(a->i_incub, false);
        int32_t left = g->egg_ready - now_s(a);
        if (left <= 0) {
            set_text(a->l_incub, _("¡Listo! Falta nido"));
            set_color(a->l_incub, C_GOLD);
        } else {
            cr_fmt_clock(left, t, sizeof t);
            snprintf(buf, sizeof buf, _("Nace en %s"), t);
            set_text(a->l_incub, buf);
            set_color(a->l_incub, C_TEXT);
        }
        lv_obj_set_x(a->l_incub, 44);
    } else {
        set_hidden(a->i_incub, true);
        set_text(a->l_incub, _("Incubar un huevo"));
        set_color(a->l_incub, C_GOLD);
        lv_obj_set_x(a->l_incub, 18);
    }
}

/* ---- the beast page ---------------------------------------------------------------- */

static void up_cb(lv_event_t *e)
{
    cr_app_t *a = lv_event_get_user_data(e);
    cr_beast_t *b = &a->g.nest[a->sel];
    uint64_t c = cr_upgrade_cost(b);
    if (!c) {
        return;
    }
    int stage = cr_stage(b);
    if (!cr_upgrade(&a->g, a->sel)) {
        toast_short(c - a->g.essence);
        return;
    }
    beep_ok();
    if (cr_stage(b) != stage) {
        char n[48], m[96];
        cr_beast_name(b->body, b->elem, n, sizeof n);
        snprintf(m, sizeof m, _("¡%s evolucionó!"), n);
        aos_ui_toast(m, 2000);
        aos_hal_beep(1319, 80);
    }
    a->dirty = true;
    save(a);
    refresh_all(a);
}

static void play_cb(lv_event_t *e)
{
    cr_app_t *a = lv_event_get_user_data(e);
    const cr_beast_t *b = &a->g.nest[a->sel];
    if (b->rest_until > now_s(a)) {
        aos_ui_toast(_("Está descansando"), 1500);
        return;
    }
    show(a, SCR_PLAY);
}

static void cross_cb(lv_event_t *e)
{
    cr_app_t *a = lv_event_get_user_data(e);
    const cr_beast_t *b = &a->g.nest[a->sel];
    if (!cr_is_adult(b)) {
        aos_ui_toast(_("Cruza desde el nivel 5"), 1500);
        return;
    }
    show(a, SCR_PICK);
}

static void free_cb(lv_event_t *e)
{
    cr_app_t *a = lv_event_get_user_data(e);
    card(a, OV_RELEASE, a->sel);
}

static void build_beast(cr_app_t *a)
{
    lv_obj_t *p = a->page[SCR_BEAST];
    a->b_hab = mk_box(p, 24, 76, 320, 170, C_CARD, 28);
    lv_obj_set_style_bg_grad_dir(a->b_hab, LV_GRAD_DIR_VER, 0);
    /* on the page, not in the panel: a big one may stand out of it */
    actor_init(&a->b_act, p, 184, 232, true);
    a->b_title = mk_line(p, aos_font_title, C_TEXT, 10, 30);
    lv_label_set_long_mode(a->b_title, LV_LABEL_LONG_MODE_DOTS);
    a->b_sub = mk_line(p, aos_font_body, C_GOLD, 44, 30);
    a->b_lvl = mk_line(p, aos_font_body, C_TEXT, 250, 24);
    a->b_rate = mk_line(p, aos_font_small, C_DIM, 274, 24);

    a->b_up = mk_button(p, 24, 300, 320, 52, C_GREEN, up_cb, a);
    a->b_up_l = mk_label(a->b_up, aos_font_body, C_TEXT, _("Mejorar"));
    lv_obj_align(a->b_up_l, LV_ALIGN_LEFT_MID, 22, 0);
    a->b_up_c = mk_label(a->b_up, aos_font_body, C_TEXT, "");
    lv_obj_align(a->b_up_c, LV_ALIGN_RIGHT_MID, -22, 0);

    a->b_play = mk_button(p, 24, 360, 100, 46, 0x3A3060, play_cb, a);
    btn_label(a->b_play, aos_font_small, _("Jugar"));
    a->b_cross = mk_button(p, 132, 360, 104, 46, 0x5A3050, cross_cb, a);
    btn_label(a->b_cross, aos_font_small, _("Cruzar"));
    a->b_free = mk_button(p, 244, 360, 100, 46, C_CARD2, free_cb, a);
    btn_label(a->b_free, aos_font_small, _("Liberar"));
    a->b_note = mk_line(p, &aos_montserrat_14, C_DIM, 414, 70);
}

static void refresh_beast(cr_app_t *a)
{
    const cr_game_t *g = &a->g;
    const cr_beast_t *b = &g->nest[a->sel];
    if (!b->used) {
        show(a, SCR_HOME);
        return;
    }
    char buf[96], num[24];
    set_text(a->b_title, cr_species_name(b->body));
    cr_elem_name(b->body, b->elem, buf, sizeof buf);
    set_text(a->b_sub, buf);
    if (a->b_act.body != b->body || a->b_act.elem != b->elem) {
        set_bg(a->b_hab, cr_elem_tint(b->elem, 1, 26));
        lv_obj_set_style_bg_grad_color(a->b_hab, lv_color_hex(cr_elem_tint(b->elem, 0, 8)), 0);
    }
    int32_t now = now_s(a);
    a->b_act.sleeping = b->rest_until > now;
    actor_set(a, &a->b_act, b);
    static const char *const STAGE[4] = { N_("cría"), N_("joven"), N_("adulta"), N_("ascendida") };
    snprintf(buf, sizeof buf, _("Nivel %d de %d · %s"), b->level, CR_LVL_MAX, _(STAGE[cr_stage(b)]));
    set_text(a->b_lvl, buf);
    cr_fmt_num(cr_beast_rate(b), num, sizeof num);
    snprintf(buf, sizeof buf, _("Da %s de esencia por hora"), num);
    set_text(a->b_rate, buf);

    uint64_t c = cr_upgrade_cost(b);
    if (c) {
        set_text(a->b_up_l, _("Mejorar"));
        cr_fmt_num(c, num, sizeof num);
        set_text(a->b_up_c, num);
        set_bg(a->b_up, g->essence >= c ? C_GREEN : 0x23382C);
        set_color(a->b_up_c, g->essence >= c ? C_TEXT : C_RED);
        set_hidden(a->b_up_c, false);
    } else {
        set_text(a->b_up_l, _("Nivel máximo"));
        set_bg(a->b_up, C_CARD2);
        set_hidden(a->b_up_c, true);
    }
    bool resting = b->rest_until > now;
    set_bg(a->b_play, resting ? C_CARD2 : 0x3A3060);
    set_bg(a->b_cross, cr_is_adult(b) ? 0x5A3050 : C_CARD2);
    if (resting) {
        cr_fmt_dur(b->rest_until - now, num, sizeof num);
        snprintf(buf, sizeof buf, _("Descansa %s"), num);
    } else if (cr_stage(b) < 3) {
        static const int NEXT[3] = { 3, CR_ADULT_LVL, 8 };
        snprintf(buf, sizeof buf, _("Evoluciona en el nivel %d"), NEXT[cr_stage(b)]);
    } else {
        buf[0] = '\0';
    }
    set_text(a->b_note, buf);
}

/* ---- play ----------------------------------------------------------------------------- */

static void mini_cb(lv_event_t *e)
{
    cr_app_t *a = lv_event_get_user_data(e);
    lv_obj_t *t = lv_event_get_current_target(e);
    for (int i = 0; i < CR_MINI_N; i++) {
        if (a->p_btn[i] == t) {
            a->mini_mode = i;
            show(a, SCR_GAME);
            return;
        }
    }
}

static void build_play(cr_app_t *a)
{
    static const char *const NAME[CR_MINI_N] = { N_("Duelo"), N_("Vuelo"), N_("Runas") };
    static const uint32_t COL[CR_MINI_N] = { 0x5A1E2A, 0x1E2E5E, 0x3E1E5E };
    lv_obj_t *p = a->page[SCR_PLAY];
    a->p_title = mk_line(p, aos_font_body, C_TEXT, 22, 40);
    for (int i = 0; i < CR_MINI_N; i++) {
        lv_obj_t *b = mk_button(p, 24, 72 + i * 110, 320, 98, COL[i], mini_cb, a);
        lv_obj_t *l = mk_label(b, aos_font_title, C_TEXT, _(NAME[i]));
        lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 16);
        a->p_desc[i] = mk_label(b, aos_font_small, 0xD0C8E8, "");
        lv_obj_set_width(a->p_desc[i], 290);
        lv_obj_set_style_text_align(a->p_desc[i], LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(a->p_desc[i], LV_ALIGN_TOP_MID, 0, 56);
        a->p_btn[i] = b;
    }
}

static void refresh_play(cr_app_t *a)
{
    const cr_beast_t *b = &a->g.nest[a->sel];
    char n[48], buf[96];
    cr_beast_name(b->body, b->elem, n, sizeof n);
    snprintf(buf, sizeof buf, _("Jugar con %s"), n);
    set_text(a->p_title, buf);
    snprintf(buf, sizeof buf, _("Contra una salvaje · rango %d"), a->g.arena + 1);
    set_text(a->p_desc[CR_MINI_DUEL], buf);
    set_text(a->p_desc[CR_MINI_FLIGHT], _("Juntá polvo de estrellas"));
    set_text(a->p_desc[CR_MINI_RUNES], _("Repetí las runas en orden"));
}

/* ---- pick a partner ----------------------------------------------------------------- */

static void pick_cb(lv_event_t *e)
{
    cr_app_t *a = lv_event_get_user_data(e);
    lv_obj_t *t = lv_event_get_current_target(e);
    for (int i = 0; i < PICK_N; i++) {
        if (a->k_row[i] == t && a->pick_for[i] >= 0) {
            card(a, OV_CROSS, a->pick_for[i]);
            return;
        }
    }
}

static void build_pick(cr_app_t *a)
{
    lv_obj_t *p = a->page[SCR_PICK];
    a->k_title = mk_line(p, aos_font_body, C_TEXT, 20, 40);
    a->k_empty = mk_line(p, aos_font_body, C_DIM, 150, 40);
    for (int i = 0; i < PICK_N; i++) {
        lv_obj_t *r = mk_button(p, 24, 60 + i * 68, 320, 62, C_CARD, pick_cb, a);
        lv_obj_set_style_radius(r, 18, 0);
        a->k_img[i] = lv_image_create(r);
        lv_obj_remove_flag(a->k_img[i], LV_OBJ_FLAG_CLICKABLE);
        a->k_name[i] = mk_label(r, aos_font_small, C_TEXT, "");
        lv_obj_set_pos(a->k_name[i], 76, 8);
        lv_obj_set_width(a->k_name[i], 232);
        lv_label_set_long_mode(a->k_name[i], LV_LABEL_LONG_MODE_DOTS);
        a->k_res[i] = mk_label(r, &aos_montserrat_14, C_GOLD, "");
        lv_obj_set_pos(a->k_res[i], 76, 32);
        lv_obj_set_width(a->k_res[i], 232);
        lv_label_set_long_mode(a->k_res[i], LV_LABEL_LONG_MODE_DOTS);
        a->k_row[i] = r;
        a->pick_for[i] = -1;
    }
}

static void refresh_pick(cr_app_t *a)
{
    const cr_game_t *g = &a->g;
    const cr_beast_t *me = &g->nest[a->sel];
    char n[48], buf[96];
    cr_beast_name(me->body, me->elem, n, sizeof n);
    snprintf(buf, sizeof buf, _("Cruzar %s con..."), n);
    set_text(a->k_title, buf);
    int k = 0;
    if (!g->egg_on) {
        for (int i = 0; i < CR_NESTS && k < PICK_N; i++) {
            const cr_beast_t *o = &g->nest[i];
            if (i == a->sel || !cr_can_cross(me, o)) {
                continue;
            }
            a->pick_for[k] = i;
            lv_image_set_src(a->k_img[k], NULL);
            cr_pic_free(&a->k_pic[k]);
            if (cr_pic_thumb(&a->k_pic[k], o->body, o->elem, CR_PAINT_NOSHADOW, 0)) {
                lv_image_set_src(a->k_img[k], &a->k_pic[k].img.dsc);
                lv_obj_set_pos(a->k_img[k], 36 - a->k_pic[k].ax, 54 - a->k_pic[k].ay);
            }
            cr_beast_name(o->body, o->elem, n, sizeof n);
            set_text(a->k_name[k], n);
            cr_beast_name(me->body, o->elem, n, sizeof n);
            snprintf(buf, sizeof buf, cr_seen(g, me->body, o->elem) ? _("da: %s") : _("da: %s · ¡nueva!"), n);
            set_text(a->k_res[k], buf);
            set_hidden(a->k_row[k], false);
            k++;
        }
    }
    for (int i = k; i < PICK_N; i++) {
        a->pick_for[i] = -1;
        set_hidden(a->k_row[i], true);
    }
    if (g->egg_on) {
        set_text(a->k_empty, _("La incubadora está ocupada: esperá a que nazca el huevo."));
    } else if (k == 0) {
        set_text(a->k_empty, _("Hace falta otra criatura adulta, de otro elemento."));
    } else {
        set_text(a->k_empty, "");
    }
    set_hidden(a->k_empty, k > 0);
}

/* ---- incubator ----------------------------------------------------------------------- */

static void shop_cb(lv_event_t *e)
{
    cr_app_t *a = lv_event_get_user_data(e);
    lv_obj_t *t = lv_event_get_current_target(e);
    int s = 0;
    while (s < SHOP_N && a->n_row[s] != t) {
        s++;
    }
    if (s == SHOP_N || a->g.egg_on) {
        return;
    }
    if (!cr_species_open(&a->g, s)) {
        beep_no();
        return;
    }
    if (!cr_buy_egg(&a->g, s, now_s(a))) {
        toast_short(cr_egg_cost(s) - a->g.essence);
        return;
    }
    beep_ok();
    save(a);
    refresh_all(a);
}

static void build_incub(cr_app_t *a)
{
    lv_obj_t *p = a->page[SCR_INCUB];
    a->n_title = mk_line(p, aos_font_title, C_TEXT, 14, 40);
    set_text(a->n_title, _("Incubadora"));

    a->n_eggv = lv_obj_create(p);
    lv_obj_remove_style_all(a->n_eggv);
    lv_obj_set_pos(a->n_eggv, 0, 50);
    lv_obj_set_size(a->n_eggv, SCR_W, 360);
    lv_obj_remove_flag(a->n_eggv, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *glow = mk_box(a->n_eggv, 114, 10, 140, 140, 0xFFD86A, LV_RADIUS_CIRCLE);
    lv_obj_set_style_bg_opa(glow, LV_OPA_10, 0);
    a->n_egg = lv_image_create(a->n_eggv);
    lv_obj_remove_flag(a->n_egg, LV_OBJ_FLAG_CLICKABLE);
    a->n_eggelem = -1;
    a->n_name = mk_line(a->n_eggv, aos_font_body, C_TEXT, 162, 30);
    a->n_time = mk_line(a->n_eggv, aos_font_huge, C_GOLD, 194, 30);
    a->n_bar = mk_box(a->n_eggv, 64, 260, 240, 12, C_CARD2, 6);
    a->n_fill = mk_box(a->n_bar, 0, 0, 0, 12, C_GOLD, 6);
    a->n_note = mk_line(a->n_eggv, aos_font_small, C_DIM, 288, 40);
    lv_label_set_long_mode(a->n_note, LV_LABEL_LONG_MODE_WRAP);

    a->n_list = lv_obj_create(p);
    lv_obj_remove_style_all(a->n_list);
    lv_obj_set_pos(a->n_list, 16, 54);
    lv_obj_set_size(a->n_list, 336, 354);
    lv_obj_set_scroll_dir(a->n_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(a->n_list, LV_SCROLLBAR_MODE_OFF);
    for (int s = 0; s < SHOP_N; s++) {
        lv_obj_t *r = mk_button(a->n_list, 0, s * 70, 336, 64, C_CARD, shop_cb, a);
        lv_obj_set_style_radius(r, 18, 0);
        a->n_rimg[s] = lv_image_create(r);
        lv_obj_remove_flag(a->n_rimg[s], LV_OBJ_FLAG_CLICKABLE);
        a->n_rname[s] = mk_label(r, aos_font_body, C_TEXT, "");
        lv_obj_set_pos(a->n_rname[s], 68, 8);
        a->n_rinfo[s] = mk_label(r, &aos_montserrat_14, C_DIM, "");
        lv_obj_set_pos(a->n_rinfo[s], 68, 36);
        lv_obj_set_width(a->n_rinfo[s], 256);
        lv_label_set_long_mode(a->n_rinfo[s], LV_LABEL_LONG_MODE_DOTS);
        a->n_row[s] = r;
        a->n_rstate[s] = -1;
    }
}

static void refresh_incub(cr_app_t *a)
{
    const cr_game_t *g = &a->g;
    char buf[96], n[48], t[24];
    int32_t now = now_s(a);
    set_hidden(a->n_eggv, !g->egg_on);
    set_hidden(a->n_list, g->egg_on);
    if (g->egg_on) {
        set_text(a->n_title, _("Incubadora"));
        if (a->n_eggelem != g->egg_elem) {
            lv_image_set_src(a->n_egg, NULL);
            cr_pic_free(&a->n_eggimg);
            if (cr_pic_egg(&a->n_eggimg, g->egg_elem, CR_SIZE_L, 0, 0)) {
                lv_image_set_src(a->n_egg, &a->n_eggimg.img.dsc);
                lv_obj_set_pos(a->n_egg, 184 - a->n_eggimg.ax, 138 - a->n_eggimg.ay);
            }
            a->n_eggelem = (int8_t)g->egg_elem;
        }
        cr_beast_name(g->egg_body, g->egg_elem, n, sizeof n);
        snprintf(buf, sizeof buf, _("Huevo de %s"), n);
        set_text(a->n_name, buf);
        int32_t left = g->egg_ready - now;
        int32_t total = g->egg_body == g->egg_elem ? cr_hatch_s(g->egg_body) : 0;
        if (!total) {
            const cr_beast_t x = { 1, g->egg_body, g->egg_body, CR_ADULT_LVL, 0 };
            const cr_beast_t y = { 1, g->egg_elem, g->egg_elem, CR_ADULT_LVL, 0 };
            total = cr_cross_s(&x, &y);
        }
        if (g->hatched == 0) {
            total = CR_FIRST_EGG_S;
        }
        if (left > 0) {
            cr_fmt_clock(left, t, sizeof t);
            set_text(a->n_time, t);
            set_text(a->n_note, _("Nace aunque cierres la app"));
        } else {
            set_text(a->n_time, _("¡Listo!"));
            set_text(a->n_note, _("Falta un nido libre: abrí uno o liberá una criatura."));
        }
        int32_t done = total - (left > 0 ? left : 0);
        int w = total > 0 ? (int)((int64_t)240 * (done < 0 ? 0 : done) / total) : 240;
        if (w > 240) {
            w = 240;
        }
        if (lv_obj_get_width(a->n_fill) != w) {
            lv_obj_set_width(a->n_fill, w);
        }
        return;
    }
    set_text(a->n_title, _("Elegí un huevo"));
    for (int s = 0; s < SHOP_N; s++) {
        bool open = cr_species_open(g, s);
        int state = open ? 1 : 0;
        if (a->n_rstate[s] != state) {
            lv_image_set_src(a->n_rimg[s], NULL);
            cr_pic_free(&a->n_rpic[s]);
            if (cr_pic_egg(&a->n_rpic[s], s, CR_SIZE_M, open ? 0 : CR_PAINT_DARK,
                           cr_rgb565(0x2A2834))) {
                lv_image_set_src(a->n_rimg[s], &a->n_rpic[s].img.dsc);
                lv_obj_set_pos(a->n_rimg[s], 34 - a->n_rpic[s].ax, 56 - a->n_rpic[s].ay);
            }
            a->n_rstate[s] = (int8_t)state;
        }
        if (open) {
            set_text(a->n_rname[s], cr_species_name(s));
            set_color(a->n_rname[s], C_TEXT);
            cr_fmt_num(cr_egg_cost(s), n, sizeof n);
            cr_fmt_dur(cr_hatch_s(s), t, sizeof t);
            snprintf(buf, sizeof buf, _("%s de esencia · nace en %s"), n, t);
            set_text(a->n_rinfo[s], buf);
            set_color(a->n_rinfo[s], g->essence >= cr_egg_cost(s) ? C_GOLD : C_RED);
        } else {
            set_text(a->n_rname[s], "???");
            set_color(a->n_rname[s], 0x6A6478);
            snprintf(buf, sizeof buf, _("Se descubre criando: %s"), cr_species_name(s - 1));
            set_text(a->n_rinfo[s], buf);
            set_color(a->n_rinfo[s], 0x6A6478);
        }
    }
}

/* ---- bestiary -------------------------------------------------------------------------- */

#define BEST_CELL 33
#define BEST_X    19
#define BEST_Y    44

static void best_paint(cr_app_t *a)
{
    const cr_game_t *g = &a->g;
    cr_img_t *im = &a->s_pic;
    if (!im->buf && !cr_img_alloc(im, BEST_CELL * 10, BEST_CELL * 10, false)) {
        return;
    }
    uint16_t *px = (uint16_t *)im->buf;
    for (int r = 0; r < 10; r++) {
        for (int c = 0; c < 10; c++) {
            uint16_t bg = r == c ? cr_rgb565(0x2A2440) : ((r + c) & 1 ? cr_rgb565(0x15131C) :
                                                          cr_rgb565(0x1B1824));
            for (int y = 0; y < BEST_CELL; y++) {
                for (int x = 0; x < BEST_CELL; x++) {
                    px[(r * BEST_CELL + y) * im->w + c * BEST_CELL + x] = bg;
                }
            }
        }
    }
    /* each thumbnail stands on the bottom of its cell, centred */
    for (int r = 0; r < 10; r++) {
        for (int c = 0; c < 10; c++) {
            int x = c * BEST_CELL + BEST_CELL / 2, y = r * BEST_CELL + BEST_CELL - 3;
            if (cr_seen(g, r, c)) {
                cr_paint_thumb(im, x, y, r, c, CR_PAINT_NOSHADOW, 0);
            } else {
                cr_paint_thumb(im, x, y, r, c, CR_PAINT_DARK, cr_rgb565(0x34303F));
            }
        }
    }
    lv_image_set_src(a->s_img, &im->dsc);
    lv_obj_invalidate(a->s_img);
}

static void best_tap_cb(lv_event_t *e)
{
    cr_app_t *a = lv_event_get_user_data(e);
    lv_indev_t *in = lv_indev_active();
    if (!in) {
        return;
    }
    lv_point_t pt;
    lv_indev_get_point(in, &pt);
    lv_area_t ar;
    lv_obj_get_coords(a->s_img, &ar);
    int c = (pt.x - ar.x1) / BEST_CELL, r = (pt.y - ar.y1) / BEST_CELL;
    if (c < 0 || c > 9 || r < 0 || r > 9) {
        return;
    }
    char n[48], m[48], buf[128];
    if (cr_seen(&a->g, r, c)) {
        cr_beast_name(r, c, n, sizeof n);
        set_text(a->s_name, n);
        set_color(a->s_name, C_TEXT);
        set_text(a->s_hint, "");
    } else {
        set_text(a->s_name, "???");
        set_color(a->s_name, C_DIM);
        if (r == c) {
            if (cr_species_open(&a->g, r)) {
                snprintf(buf, sizeof buf, _("Incubá un huevo de %s"), cr_species_name(r));
            } else {
                snprintf(buf, sizeof buf, _("Se descubre criando: %s"),
                         cr_species_name(r - 1));
            }
        } else {
            snprintf(n, sizeof n, "%s", cr_species_name(r));
            snprintf(m, sizeof m, "%s", cr_species_name(c));
            snprintf(buf, sizeof buf, _("Cruzá %s con %s, las dos adultas"), n, m);
        }
        set_text(a->s_hint, buf);
    }
}

static void build_best(cr_app_t *a)
{
    lv_obj_t *p = a->page[SCR_BEST];
    a->s_title = mk_line(p, aos_font_body, C_TEXT, 12, 50);
    a->s_img = lv_image_create(p);
    lv_obj_set_pos(a->s_img, BEST_X, BEST_Y);
    lv_obj_add_flag(a->s_img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(a->s_img, best_tap_cb, LV_EVENT_PRESSED, a);
    a->s_name = mk_line(p, aos_font_body, C_TEXT, 380, 40);
    a->s_hint = mk_line(p, &aos_montserrat_14, C_DIM, 406, 56);
    lv_label_set_long_mode(a->s_hint, LV_LABEL_LONG_MODE_WRAP);
}

static void refresh_best(cr_app_t *a)
{
    char buf[64];
    snprintf(buf, sizeof buf, _("Bestiario · %d de 100"), cr_seen_count(&a->g));
    set_text(a->s_title, buf);
}

/* ---- the card --------------------------------------------------------------------------- */

static void ov_close(cr_app_t *a)
{
    a->ov_kind = OV_NONE;
    set_hidden(a->ov, true);
}

static void ov_btn_cb(lv_event_t *e)
{
    cr_app_t *a = lv_event_get_user_data(e);
    int kind = a->ov_kind, arg = a->ov_arg;
    ov_close(a);
    switch (kind) {
    case OV_NEST:
        if (cr_open_nest(&a->g)) {
            beep_ok();
            save(a);
        } else {
            toast_short(cr_nest_cost(&a->g) - a->g.essence);
        }
        break;
    case OV_RELEASE: {
        cr_release(&a->g, arg);
        beep_ok();
        save(a);
        show(a, SCR_HOME);
        break;
    }
    case OV_CROSS:
        if (cr_buy_cross(&a->g, a->sel, arg, now_s(a))) {
            beep_ok();
            save(a);
            show(a, SCR_INCUB);
        } else if (!a->g.egg_on) {
            toast_short(cr_cross_cost(&a->g.nest[a->sel], &a->g.nest[arg]) - a->g.essence);
        }
        break;
    case OV_RESULT:
        show(a, SCR_BEAST);
        break;
    default:
        aos_hal_beep(1175, 30);
        break;
    }
    refresh_all(a);
}

static void ov_cancel_cb(lv_event_t *e)
{
    cr_app_t *a = lv_event_get_user_data(e);
    int kind = a->ov_kind;
    ov_close(a);
    if (kind == OV_RESULT) {
        show(a, SCR_BEAST);
    }
    refresh_all(a);
}

static void build_card(cr_app_t *a)
{
    a->ov = lv_obj_create(a->root);
    lv_obj_remove_style_all(a->ov);
    lv_obj_set_size(a->ov, SCR_W, SCR_H);
    lv_obj_set_style_bg_color(a->ov, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(a->ov, LV_OPA_80, 0);
    lv_obj_add_flag(a->ov, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(a->ov, LV_OBJ_FLAG_SCROLLABLE);

    a->ov_box = lv_obj_create(a->ov);
    lv_obj_remove_style_all(a->ov_box);
    lv_obj_set_width(a->ov_box, 324);
    lv_obj_set_height(a->ov_box, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(a->ov_box, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_bg_opa(a->ov_box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(a->ov_box, 28, 0);
    lv_obj_set_style_border_width(a->ov_box, 2, 0);
    lv_obj_set_style_border_color(a->ov_box, lv_color_hex(0x3A3448), 0);
    lv_obj_set_style_pad_all(a->ov_box, 16, 0);
    lv_obj_set_style_pad_row(a->ov_box, 8, 0);
    lv_obj_set_flex_flow(a->ov_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(a->ov_box, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(a->ov_box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(a->ov_box, LV_ALIGN_CENTER, 0, -6);

    a->ov_img = lv_image_create(a->ov_box);
    lv_obj_remove_flag(a->ov_img, LV_OBJ_FLAG_CLICKABLE);
    a->ov_title = mk_label(a->ov_box, aos_font_title, C_TEXT, "");
    lv_obj_set_width(a->ov_title, 290);
    lv_obj_set_style_text_align(a->ov_title, LV_TEXT_ALIGN_CENTER, 0);
    a->ov_text = mk_label(a->ov_box, aos_font_small, 0xD0CADC, "");
    lv_obj_set_width(a->ov_text, 290);
    lv_obj_set_style_text_align(a->ov_text, LV_TEXT_ALIGN_CENTER, 0);
    a->ov_btn = lv_obj_create(a->ov_box);
    lv_obj_remove_style_all(a->ov_btn);
    lv_obj_set_size(a->ov_btn, 260, 54);
    lv_obj_set_style_bg_color(a->ov_btn, lv_color_hex(C_GREEN), 0);
    lv_obj_set_style_bg_opa(a->ov_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(a->ov_btn, LV_OPA_70, LV_STATE_PRESSED);
    lv_obj_set_style_radius(a->ov_btn, 27, 0);
    lv_obj_add_flag(a->ov_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(a->ov_btn, ov_btn_cb, LV_EVENT_CLICKED, a);
    a->ov_btn_l = btn_label(a->ov_btn, aos_font_body, "");
    a->ov_btn2 = lv_obj_create(a->ov_box);
    lv_obj_remove_style_all(a->ov_btn2);
    lv_obj_set_size(a->ov_btn2, 200, 40);
    lv_obj_add_flag(a->ov_btn2, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(a->ov_btn2, ov_cancel_cb, LV_EVENT_CLICKED, a);
    lv_obj_t *l = mk_label(a->ov_btn2, aos_font_small, C_DIM, _("Cancelar"));
    lv_obj_center(l);
    lv_obj_add_flag(a->ov, LV_OBJ_FLAG_HIDDEN);
}

/* paint the card's picture: a creature, an egg or the essence */
/* the card's picture: a creature (in its stage), an egg or the essence */
static void ov_picture(cr_app_t *a, int what, int body, int elem, int stage)
{
    lv_image_set_src(a->ov_img, NULL);
    cr_pic_free(&a->ov_pic);
    bool ok;
    if (what == 0) {
        /* the big frames of the small stages, the nests' of the big ones */
        ok = cr_pic_beast(&a->ov_pic, body, elem, stage, 0, stage < 2, 0);
    } else if (what == 1) {
        ok = cr_pic_egg(&a->ov_pic, elem, CR_SIZE_L, 0, 0);
    } else {
        ok = cr_pic_ess(&a->ov_pic, CR_SIZE_L);
    }
    if (ok) {
        lv_image_set_src(a->ov_img, &a->ov_pic.img.dsc);
    }
}

static void card_set(cr_app_t *a, const char *title, const char *text, const char *btn,
                     uint32_t btn_col, bool cancel)
{
    set_text(a->ov_title, title);
    set_text(a->ov_text, text);
    set_hidden(a->ov_text, !text[0]);
    set_text(a->ov_btn_l, btn);
    lv_obj_set_style_bg_color(a->ov_btn, lv_color_hex(btn_col), 0);
    set_hidden(a->ov_btn2, !cancel);
    set_hidden(a->ov, false);
    lv_obj_move_foreground(a->ov);
}

static cr_away_t s_last_away;          /* the summary shown by OV_AWAY */
static cr_mini_result_t s_last_game;   /* and by OV_RESULT */

static void card(cr_app_t *a, int kind, int arg)
{
    const cr_game_t *g = &a->g;
    char t[96], x[192], n[48], m[48], d[32];
    a->ov_kind = kind;
    a->ov_arg = arg;
    switch (kind) {
    case OV_AWAY: {
        const cr_away_t *r = &s_last_away;
        ov_picture(a, 2, 0, 0, 0);
        cr_fmt_dur(r->away_s, d, sizeof d);
        cr_fmt_num(r->gained, n, sizeof n);
        int len = snprintf(x, sizeof x, _("Pasaron %s. El santuario juntó %s de esencia."), d, n);
        if (r->counted_s < r->away_s && len > 0 && len < (int)sizeof x) {
            len += snprintf(x + len, sizeof x - (size_t)len, " %s", _("(Cuenta hasta 12 horas.)"));
        }
        if (r->hatched >= 0 && len > 0 && len < (int)sizeof x) {
            const cr_beast_t *b = &g->nest[r->hatched];
            cr_beast_name(b->body, b->elem, m, sizeof m);
            snprintf(x + len, sizeof x - (size_t)len, _("\nNació: %s."), m);
        } else if (r->egg_waiting && len > 0 && len < (int)sizeof x) {
            snprintf(x + len, sizeof x - (size_t)len, "\n%s", _("El huevo está listo y falta un nido."));
        }
        card_set(a, _("Mientras no estabas"), x, _("Recoger"), C_GREEN, false);
        break;
    }
    case OV_HATCH: {
        const cr_beast_t *b = &g->nest[arg];
        ov_picture(a, 0, b->body, b->elem, 0);
        cr_beast_name(b->body, b->elem, n, sizeof n);
        snprintf(t, sizeof t, _("¡Nació tu %s!"), n);
        x[0] = '\0';
        if (b->body == b->elem && b->body + 1 < CR_N_SPECIES && g->hatched > 0) {
            bool first = true;
            for (int i = 0; i < CR_NESTS; i++) {
                if (i != arg && g->nest[i].used && g->nest[i].body == b->body &&
                    g->nest[i].elem == b->elem) {
                    first = false;
                }
            }
            if (first) {
                snprintf(x, sizeof x, _("Ya podés incubar un huevo de %s."),
                         cr_species_name(b->body + 1));
            }
        } else if (b->body != b->elem) {
            snprintf(x, sizeof x, "%s", _("Una criatura rara: produce el triple."));
        }
        card_set(a, t, x, _("¡Hola!"), C_GREEN, false);
        break;
    }
    case OV_NEST:
        ov_picture(a, 2, 0, 0, 0);
        cr_fmt_num(cr_nest_cost(g), n, sizeof n);
        snprintf(x, sizeof x, _("Cuesta %s de esencia."), n);
        card_set(a, _("¿Abrir un nido?"), x, _("Abrir"), g->essence >= cr_nest_cost(g) ?
                 C_GREEN : 0x3A3448, true);
        break;
    case OV_RELEASE: {
        const cr_beast_t *b = &g->nest[arg];
        ov_picture(a, 0, b->body, b->elem, cr_stage(b));
        cr_beast_name(b->body, b->elem, n, sizeof n);
        snprintf(t, sizeof t, _("¿Liberar %s?"), n);
        cr_fmt_num(cr_release_value(b), m, sizeof m);
        snprintf(x, sizeof x, _("Vuelve al bosque y deja %s de esencia. Sigue en el bestiario."), m);
        card_set(a, t, x, _("Liberar"), 0x8A3A3A, true);
        break;
    }
    case OV_CROSS: {
        const cr_beast_t *me = &g->nest[a->sel], *o = &g->nest[arg];
        ov_picture(a, 1, 0, o->elem, 0);
        cr_beast_name(me->body, o->elem, n, sizeof n);
        snprintf(t, sizeof t, _("Huevo de %s"), n);
        cr_fmt_num(cr_cross_cost(me, o), m, sizeof m);
        cr_fmt_dur(cr_cross_s(me, o), d, sizeof d);
        snprintf(x, sizeof x, _("Cuesta %s de esencia y nace en %s."), m, d);
        card_set(a, t, x, _("Cruzar"), g->essence >= cr_cross_cost(me, o) ? 0x8A3A7A : 0x3A3448,
                 true);
        break;
    }
    case OV_RESULT: {
        const cr_beast_t *b = &g->nest[a->sel];
        const cr_mini_result_t *r = &s_last_game;
        ov_picture(a, 0, b->body, b->elem, cr_stage(b));
        cr_fmt_num(cr_reward(g, r->tenths), n, sizeof n);
        if (a->mini_mode == CR_MINI_DUEL) {
            snprintf(t, sizeof t, "%s", r->won ? _("¡Victoria!") : _("Esta vez no"));
        } else if (a->mini_mode == CR_MINI_FLIGHT) {
            snprintf(t, sizeof t, _("%u estrellas"), (unsigned)r->score);
        } else {
            snprintf(t, sizeof t, _("%u rondas"), (unsigned)r->score);
        }
        int len = snprintf(x, sizeof x, _("+%s de esencia."), n);
        if (a->mini_mode == CR_MINI_DUEL && r->won && len > 0) {
            snprintf(x + len, sizeof x - (size_t)len, _(" Arena: rango %d."), g->arena + 1);
        }
        cr_fmt_dur(CR_REST_S, d, sizeof d);
        len = (int)strlen(x);
        snprintf(x + len, sizeof x - (size_t)len, _("\nAhora descansa %s."), d);
        card_set(a, t, x, _("Seguir"), C_GREEN, false);
        break;
    }
    default:
        ov_close(a);
        break;
    }
}

/* ---- screens ------------------------------------------------------------------------------ */

static void set_keep_awake(cr_app_t *a, bool on)
{
    if (on) {
        a->self->desc.flags |= AOS_APP_FLAG_KEEP_AWAKE;
    } else {
        a->self->desc.flags &= ~(uint32_t)AOS_APP_FLAG_KEEP_AWAKE;
    }
}

static void mini_finish(cr_app_t *a, bool paid)
{
    if (!a->mini) {
        return;
    }
    cr_mini_result_t r;
    bool done = cr_mini_done(a->mini, &r);
    cr_mini_stop(a->mini);
    a->mini = NULL;
    set_keep_awake(a, false);
    if (!paid || !done) {
        return;
    }
    cr_beast_t *b = &a->g.nest[a->sel];
    s_last_game = r;
    if (a->mini_mode == CR_MINI_DUEL && r.won) {
        a->g.arena++;
    }
    a->g.essence += cr_reward(&a->g, r.tenths);
    b->rest_until = now_s(a) + CR_REST_S;
    save(a);
}

static void show(cr_app_t *a, int scr)
{
    if (a->scr == SCR_GAME && scr != SCR_GAME) {
        mini_finish(a, false);
    }
    if (a->scr == SCR_BEST && scr != SCR_BEST) {
        lv_image_set_src(a->s_img, NULL);
        cr_img_free(&a->s_pic);
    }
    a->scr = scr;
    for (int i = 0; i < SCR_N; i++) {
        set_hidden(a->page[i], i != scr);
    }
    if (scr == SCR_GAME) {
        cr_beast_t *b = &a->g.nest[a->sel];
        a->mini = cr_mini_start(a->page[SCR_GAME], a->mini_mode, b, a->g.arena);
        if (!a->mini) {
            show(a, SCR_BEAST);
            return;
        }
        set_keep_awake(a, true);
        return;
    }
    if (scr == SCR_BEST) {
        set_text(a->s_name, "");
        set_text(a->s_hint, _("Tocá una casilla"));
        best_paint(a);
    }
    if (scr == SCR_INCUB) {
        lv_obj_scroll_to_y(a->n_list, 0, LV_ANIM_OFF);
    }
    refresh_all(a);
}

static void refresh_all(cr_app_t *a)
{
    switch (a->scr) {
    case SCR_HOME:
        refresh_header(a);
        for (int i = 0; i < CR_NESTS; i++) {
            refresh_nest(a, i);
        }
        refresh_incub_button(a);
        break;
    case SCR_BEAST:
        refresh_beast(a);
        break;
    case SCR_PLAY:
        refresh_play(a);
        break;
    case SCR_PICK:
        refresh_pick(a);
        break;
    case SCR_INCUB:
        refresh_incub(a);
        break;
    case SCR_BEST:
        refresh_best(a);
        break;
    default:
        break;
    }
}

/* ---- time --------------------------------------------------------------------------------- */

/* advance the sanctuary; `away` shows the summary if enough time passed */
static void advance(cr_app_t *a, bool away)
{
    cr_away_t r;
    cr_advance(&a->g, now_s(a), &r);
    if (r.hatched >= 0) {
        a->pending_hatch = r.hatched;
        a->dirty = true;
    }
    if (away && r.away_s >= AWAY_CARD_S) {
        s_last_away = r;
        if (a->scr == SCR_GAME) {
            return;
        }
        a->pending_hatch = -1;      /* the summary tells it */
        card(a, OV_AWAY, 0);
        save(a);
    }
}

static void tick_cb(lv_timer_t *tm)
{
    cr_app_t *a = lv_timer_get_user_data(tm);
    if (a->closing) {
        return;
    }
    if (aos_hal_display_state() != AOS_DISPLAY_ACTIVE) {
        if (a->was_active) {
            a->was_active = false;
            save(a);                 /* before any sleep */
        }
        return;
    }
    uint32_t t = ms_now();
    if (!a->was_active) {
        a->was_active = true;
        advance(a, true);
        refresh_all(a);
    }
    if (a->skip_req) {
        a->skip_req = false;
        int32_t s = 0;
        const char *v = getenv("CRIATURAS_SKIP");
        if (v && v[0] >= '0' && v[0] <= '9') {
            s = atoi(v);
        }
        a->skip_s += s;
        advance(a, true);
        refresh_all(a);
    }

    if (a->scr == SCR_GAME) {
        cr_mini_result_t r;
        if (a->mini && cr_mini_done(a->mini, &r)) {
            mini_finish(a, true);
            a->scr = SCR_BEAST;
            for (int i = 0; i < SCR_N; i++) {
                set_hidden(a->page[i], i != SCR_BEAST);
            }
            refresh_all(a);
            card(a, OV_RESULT, 0);
        }
        return;
    }

    if (t - a->last_sec_ms >= 1000) {
        a->last_sec_ms = t;
        advance(a, false);
        if (a->pending_hatch >= 0 && a->ov_kind == OV_NONE) {
            int n = a->pending_hatch;
            a->pending_hatch = -1;
            save(a);
            refresh_all(a);
            card(a, OV_HATCH, n);
        }
        refresh_all(a);
        if (t - a->last_save_ms >= SAVE_MS || a->dirty) {
            save(a);
        }
    }

    if (a->ov_kind != OV_NONE) {
        return;
    }
    if (a->scr == SCR_HOME) {
        for (int i = 0; i < CR_NESTS; i++) {
            actor_tick(a, &a->nest[i].act, t);
        }
    } else if (a->scr == SCR_BEAST) {
        actor_tick(a, &a->b_act, t);
    } else if (a->scr == SCR_INCUB && a->g.egg_on) {
        /* the egg rocks now and then, more as it gets close */
        int32_t left = a->g.egg_ready - now_s(a);
        uint32_t period = left < 60 ? 1200 : 4000;
        uint32_t ph = t % period;
        int dx = ph < 500 ? ((ph / 125) % 2 ? 3 : -3) : 0;
        int x0 = 184 - a->n_eggimg.ax;
        if (a->n_eggimg.img.buf && lv_obj_get_x(a->n_egg) != x0 + dx) {
            lv_obj_set_x(a->n_egg, x0 + dx);
        }
    }
}

/* ---- life cycle --------------------------------------------------------------------------- */

static int env_int(const char *name)
{
    const char *v = getenv(name);
    if (!v || v[0] < '0' || v[0] > '9') {
        return -1;
    }
    return atoi(v);
}

static void demo_game(cr_app_t *a, int32_t now)
{
    cr_game_t *g = &a->g;
    static const uint8_t N[CR_NESTS][3] = {
        { 0, 0, 7 }, { 1, 1, 6 }, { 3, 0, 5 }, { 2, 2, 4 }, { 4, 4, 3 }, { 5, 5, 1 },
    };
    cr_new(g, now);
    g->egg_on = 1;
    g->egg_body = 6;
    g->egg_elem = 6;
    g->egg_ready = now + 2400;
    g->open = CR_NESTS;
    g->essence = 48250;
    g->arena = 3;
    g->hatched = 14;
    for (int i = 0; i < CR_NESTS; i++) {
        cr_beast_t *b = &g->nest[i];
        b->used = 1;
        b->body = N[i][0];
        b->elem = N[i][1];
        b->level = N[i][2];
        cr_mark_seen(g, b->body, b->elem);
    }
    g->nest[3].rest_until = now + 420;
    for (int s = 0; s < 6; s++) {
        cr_mark_seen(g, s, s);
    }
    cr_mark_seen(g, 1, 0);
    cr_mark_seen(g, 0, 1);
    cr_mark_seen(g, 2, 4);
    cr_mark_seen(g, 4, 2);
    cr_mark_seen(g, 1, 3);
}

static lv_obj_t *mk_page(lv_obj_t *root)
{
    lv_obj_t *p = lv_obj_create(root);
    lv_obj_remove_style_all(p);
    lv_obj_set_size(p, SCR_W, SCR_H);
    lv_obj_set_style_bg_color(p, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_TRANSP, 0);
    lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(p, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(p, LV_OBJ_FLAG_HIDDEN);
    return p;
}

static void *criaturas_create(aos_app_t *self, lv_obj_t *root)
{
    cr_app_t *a = calloc(1, sizeof *a);          /* > 1 KB: PSRAM */
    if (!a) {
        return NULL;
    }
    a->self = self;
    a->root = root;
    a->rng = (uint32_t)aos_hal_uptime_ms() * 2654435761u ^ 0x7F4A7C15u;
    if (!a->rng) {
        a->rng = 1;
    }
    a->pending_hatch = -1;
    a->time_ok = aos_hal_time_is_valid();
    if (!cr_art_init()) {
        aos_hal_log("criaturas", "criaturas.pak is missing or unreadable");
    }
    a->base_ms = ms_now();

    bool fresh = env_int("CRIATURAS_NEW") == 1;
    bool loaded = !fresh && load(a);
    a->base_s = loaded ? a->g.stamp : 1700000000;
    int32_t now = now_s(a);
    if (env_int("CRIATURAS_DEMO") == 1) {
        demo_game(a, now);
    } else if (!loaded) {
        cr_new(&a->g, now);
    }
    int away = env_int("CRIATURAS_AWAY");
    if (away > 0) {
        /* as if that much time had gone by: everything saved moves back */
        a->g.stamp -= away;
        if (a->g.egg_on) {
            a->g.egg_ready -= away;
        }
        for (int i = 0; i < CR_NESTS; i++) {
            if (a->g.nest[i].rest_until) {
                a->g.nest[i].rest_until -= away;
            }
        }
    }
    int rich = env_int("CRIATURAS_RICH");
    if (rich > 0) {
        a->g.essence += (uint64_t)rich;
    }

    lv_obj_set_style_bg_color(root, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    for (int i = 0; i < SCR_N; i++) {
        a->page[i] = mk_page(root);
    }
    build_home(a);
    build_beast(a);
    build_play(a);
    build_pick(a);
    build_incub(a);
    build_best(a);
    build_card(a);

    a->scr = -1;
    show(a, SCR_HOME);
    a->was_active = true;
    advance(a, true);
    if (a->ov_kind == OV_NONE && a->pending_hatch >= 0) {
        int n = a->pending_hatch;
        a->pending_hatch = -1;
        card(a, OV_HATCH, n);
    }
    refresh_all(a);
    save(a);
    a->last_sec_ms = ms_now();
    a->timer = lv_timer_create(tick_cb, TICK_MS, a);

    const char *scr = getenv("CRIATURAS_SHOW");
    if (scr && scr[0]) {
        ov_close(a);
        a->sel = 2;
        if (!a->g.nest[a->sel].used) {
            a->sel = 0;
        }
        if (!strcmp(scr, "beast")) show(a, SCR_BEAST);
        else if (!strcmp(scr, "play")) show(a, SCR_PLAY);
        else if (!strcmp(scr, "pick")) show(a, SCR_PICK);
        else if (!strcmp(scr, "incub")) show(a, SCR_INCUB);
        else if (!strcmp(scr, "shop")) { a->g.egg_on = 0; show(a, SCR_INCUB); }
        else if (!strcmp(scr, "best")) show(a, SCR_BEST);
        else if (!strcmp(scr, "duel")) { a->mini_mode = CR_MINI_DUEL; show(a, SCR_GAME); }
        else if (!strcmp(scr, "flight")) { a->mini_mode = CR_MINI_FLIGHT; show(a, SCR_GAME); }
        else if (!strcmp(scr, "runes")) { a->mini_mode = CR_MINI_RUNES; show(a, SCR_GAME); }
        else if (!strcmp(scr, "release")) card(a, OV_RELEASE, a->sel);
        else if (!strcmp(scr, "cross")) { a->g.egg_on = 0; show(a, SCR_PICK); }
    }
    return a;
}

static void criaturas_destroy(aos_app_t *self, void *inst)
{
    cr_app_t *a = inst;
    a->closing = true;
    if (a->timer) {
        lv_timer_delete(a->timer);
    }
    if (a->mini) {
        cr_mini_stop(a->mini);
        a->mini = NULL;
    }
    set_keep_awake(a, false);
    cr_advance(&a->g, now_s(a), NULL);
    save(a);
    /* the objects first: they show the images freed below */
    lv_obj_clean(self->root);
    for (int i = 0; i < CR_NESTS; i++) {
        actor_free(&a->nest[i].act);
    }
    actor_free(&a->b_act);
    for (int i = 0; i < PICK_N; i++) {
        cr_pic_free(&a->k_pic[i]);
    }
    for (int s = 0; s < SHOP_N; s++) {
        cr_pic_free(&a->n_rpic[s]);
    }
    cr_pic_free(&a->ess_icon);
    cr_pic_free(&a->island);
    cr_pic_free(&a->egg_small);
    cr_pic_free(&a->n_eggimg);
    cr_img_free(&a->s_pic);
    cr_pic_free(&a->ov_pic);
    cr_art_done();
    free(a);
}

static bool criaturas_back(aos_app_t *self, void *inst)
{
    (void)self;
    cr_app_t *a = inst;
    if (a->ov_kind != OV_NONE) {
        int kind = a->ov_kind;
        ov_close(a);
        if (kind == OV_RESULT) {
            show(a, SCR_BEAST);
        }
        refresh_all(a);
        return true;
    }
    switch (a->scr) {
    case SCR_BEAST:
    case SCR_INCUB:
    case SCR_BEST:
        show(a, SCR_HOME);
        return true;
    case SCR_PLAY:
    case SCR_PICK:
    case SCR_GAME:
        show(a, SCR_BEAST);
        return true;
    default:
        return false;
    }
}

static bool criaturas_button(aos_app_t *self, void *inst, int action)
{
    (void)self;
    cr_app_t *a = inst;
    if (a && env_int("CRIATURAS_SKIP") > 0) {
        if (action == AOS_BUTTON_CLICK) {
            a->skip_req = true;           /* acted on in the next frame */
        }
        return true;
    }
    return false;
}

static bool criaturas_init(aos_app_t *app)
{
    app->desc.id       = "demo.criaturas";
    app->desc.name     = "Criaturas";
    app->desc.icon     = "Cr";
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = 0x5A2A78;
    app->desc.color_b  = 0x1E2A6A;
    app->desc.flags    = AOS_APP_FLAG_FULLSCREEN;
    app->desc.order    = 240;
    aos_icon_set_ops(app, CRIATURAS_ICON, sizeof CRIATURAS_ICON);

    app->create  = criaturas_create;
    app->destroy = criaturas_destroy;
    app->back    = criaturas_back;
    app->button  = criaturas_button;
    return true;
}

AOS_APP_ENTRY(criaturas_init);
