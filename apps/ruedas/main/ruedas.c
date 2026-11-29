/*
 * RUEDAS
 *
 * A puzzle of wheels and rings carrying coloured beads. A bead moves from
 * one wheel to another only through a crossing, the single point (or few
 * points) where two tracks meet; the goal is every colour on its own wheel
 * and a pearl on every crossing. 24 levels in seven layouts, each with its
 * least number of moves measured by a solver, and stars for getting close.
 *
 * How it is put together:
 *
 *   rd_model   the geometry and the rules: tracks, slots, crossings, turns,
 *              the move count. No LVGL (tools/rd_harness.c solves with it).
 *   rd_levels  the levels: a layout and the turns that scramble it.
 *   rd_art     the board, the beads and the stars, drawn in code.
 *
 * What is left here is the screen. The board is ONE canvas, RGB565 at 1:1,
 * painted when a level opens and never again; the beads are lv_image objects
 * over it, one per slot, and turning a wheel is moving the eight to twelve
 * beads of that wheel along its track, a frame at a time. Nothing else on
 * the screen changes while a wheel turns, so LVGL only repaints where the
 * beads were and where they are.
 *
 * Input: drag a wheel round and the beads follow the finger; let go and it
 * settles on the nearest slot. A tap turns it one slot, clockwise on the
 * right half of the wheel and anticlockwise on the left.
 */
#include "aos_app.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include "rd_art.h"
#include "rd_levels.h"
#include "rd_model.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* --------------------------------------------------------------------------
 * Measurements and colours
 * -------------------------------------------------------------------------- */

#define HEADER_H     RD_BOARD_Y0
#define BTN          38
#define MAX_LEVELS   30
#define STAR_S       13             /* the little stars, in a strip of three */
#define STRIP_W      (3 * STAR_S + 4)
#define STAR_B       46             /* the win panel's                        */

#define C_WOOD       0xC8915A
#define C_WOOD_LO    0x9A6638
#define C_INK        0x3A2212       /* text on wood                           */
#define C_GOLD       0xFFC83D

#define KEY_STARS0   "ruedas_s0"    /* 2 bits a level, 15 levels a key        */
#define KEY_STARS1   "ruedas_s1"

#define TAP_PX       10             /* less than this and it was a tap        */
#define FRAME_MS     16

typedef enum {
    ST_MENU = 0,
    ST_PLAY,
    ST_WIN,
} rd_state_t;

typedef enum {
    AN_NONE = 0,
    AN_TURN,        /* a tap, or a drag settling: counted               */
    AN_UNDO,        /* the same, not counted                            */
    AN_CELEBRATE,   /* the beads hop, then the panel                    */
} rd_anim_t;

/* One set of bead sprites, for one diameter. */
typedef struct {
    int            d;
    uint8_t       *data[RD_NCOLORS];
    lv_image_dsc_t dsc[RD_NCOLORS];
} bead_set_t;

typedef struct {
    aos_app_t  *self;
    rd_state_t  state;
    bool        closing;
    bool        want_exit;

    /* --- the level --- */
    int        level;
    rd_geom_t  geom;
    uint8_t    col[RD_MAX_SLOTS];
    uint8_t    obj_at[RD_MAX_SLOTS];    /* which bead object sits on each slot */
    rd_hist_t  hist;
    uint8_t    stars[MAX_LEVELS];

    /* --- art --- */
    uint16_t      *board_buf;
    bead_set_t     beads[3];            /* diameters met so far */
    int            nbead_sets;
    const bead_set_t *set;              /* the current level's  */
    float          bead_c;              /* sprite origin to bead centre */
    uint8_t       *strip_data[4];
    lv_image_dsc_t strip[4];            /* 0..3 stars           */
    uint8_t       *big_data[2];
    lv_image_dsc_t big[2];              /* dim, lit             */

    /* --- play page --- */
    lv_obj_t *play_page;
    lv_obj_t *board_cv;
    lv_obj_t *bead[RD_MAX_SLOTS];
    lv_obj_t *lbl_title;
    lv_obj_t *lbl_moves;
    lv_obj_t *hud_strip;
    lv_obj_t *btn_undo;

    /* --- the finger --- */
    bool  pressed;
    bool  dragging;
    int   drag_track;
    float drag_last_u;
    float drag_acc;             /* slots turned so far, signed      */
    int   drag_tick;            /* last whole slot that clicked     */
    int   press_x, press_y;

    /* --- animation --- */
    rd_anim_t anim;
    int       anim_track;
    float     anim_from, anim_to;
    uint32_t  anim_t0, anim_ms;
    int       anim_tick;
    lv_timer_t *timer;

    /* --- menu --- */
    lv_obj_t *menu_page;
    lv_obj_t *tile[MAX_LEVELS];
    lv_obj_t *tile_lbl[MAX_LEVELS];
    lv_obj_t *tile_strip[MAX_LEVELS];
    lv_obj_t *lbl_total;

    /* --- win --- */
    lv_obj_t *win_dim;
    lv_obj_t *win_panel;
    lv_obj_t *win_title;
    lv_obj_t *win_info;
    lv_obj_t *win_star[3];
    lv_obj_t *btn_next;
} rd_app_t;

/* --------------------------------------------------------------------------
 * Small things
 * -------------------------------------------------------------------------- */

static bool env_on(const char *name)
{
    const char *v = getenv(name);
    return v && v[0];
}

static uint32_t now_ms(void)
{
    return (uint32_t)aos_hal_uptime_ms();
}

static lv_obj_t *plain(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

static lv_obj_t *round_btn(lv_obj_t *parent, const char *symbol, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = plain(parent);
    lv_obj_set_size(b, BTN, BTN);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x2C2C2E), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_50, LV_STATE_PRESSED);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    lv_obj_t *l = label(b, aos_font_small, AOS_C_TEXT);
    lv_label_set_text(l, symbol);
    lv_obj_center(l);
    return b;
}

static lv_obj_t *text_btn(lv_obj_t *parent, const char *text, uint32_t color,
                          lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = plain(parent);
    lv_obj_set_size(b, 128, 46);
    lv_obj_set_style_bg_color(b, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_60, LV_STATE_PRESSED);
    lv_obj_set_style_radius(b, 23, 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    lv_obj_t *l = label(b, aos_font_body, lv_color_hex(0x000000));
    lv_label_set_text(l, text);
    lv_obj_center(l);
    return b;
}

static void make_dsc(lv_image_dsc_t *d, uint8_t *data, int w, int h)
{
    memset(d, 0, sizeof(*d));
    d->header.magic  = LV_IMAGE_HEADER_MAGIC;
    d->header.cf     = LV_COLOR_FORMAT_RGB565A8;
    d->header.w      = (uint32_t)w;
    d->header.h      = (uint32_t)h;
    d->header.stride = (uint32_t)(w * 2);
    d->data_size     = (uint32_t)(w * h * 3);
    d->data          = data;
}

/* --------------------------------------------------------------------------
 * Sprites
 * -------------------------------------------------------------------------- */

/* The bead sprites for a diameter, made the first time a level needs them
 * and kept: a buffer LVGL has drawn from is never rewritten in place. */
static const bead_set_t *bead_set(rd_app_t *a, int d)
{
    for (int i = 0; i < a->nbead_sets; i++) {
        if (a->beads[i].d == d) {
            return &a->beads[i];
        }
    }
    if (a->nbead_sets >= 3) {
        return &a->beads[0];        /* cannot happen with today's layouts */
    }
    bead_set_t *s = &a->beads[a->nbead_sets];
    const int size = rd_art_bead_size(d);
    for (int c = 0; c < RD_NCOLORS; c++) {
        s->data[c] = malloc((size_t)size * size * 3);
        if (!s->data[c]) {
            return a->nbead_sets ? &a->beads[0] : NULL;
        }
        rd_art_bead(s->data[c], d, c);
        make_dsc(&s->dsc[c], s->data[c], size, size);
    }
    s->d = d;
    a->nbead_sets++;
    return s;
}

/* Strips of three little stars, 0 to 3 of them lit. */
static bool make_star_art(rd_app_t *a)
{
    uint8_t *lit = malloc(STAR_S * STAR_S * 3);
    uint8_t *dim = malloc(STAR_S * STAR_S * 3);
    if (!lit || !dim) {
        free(lit);
        free(dim);
        return false;
    }
    rd_art_star(lit, STAR_S, true);
    rd_art_star(dim, STAR_S, false);
    for (int n = 0; n < 4; n++) {
        uint8_t *buf = calloc((size_t)STRIP_W * STAR_S, 3);
        if (!buf) {
            free(lit);
            free(dim);
            return false;
        }
        for (int k = 0; k < 3; k++) {
            const uint8_t *src = (k < n) ? lit : dim;
            const int x0 = k * (STAR_S + 2);
            for (int y = 0; y < STAR_S; y++) {
                memcpy(buf + ((size_t)y * STRIP_W + x0) * 2, src + (size_t)y * STAR_S * 2,
                       STAR_S * 2);
                memcpy(buf + (size_t)STRIP_W * STAR_S * 2 + (size_t)y * STRIP_W + x0,
                       src + STAR_S * STAR_S * 2 + (size_t)y * STAR_S, STAR_S);
            }
        }
        a->strip_data[n] = buf;
        make_dsc(&a->strip[n], buf, STRIP_W, STAR_S);
    }
    free(lit);
    free(dim);

    for (int k = 0; k < 2; k++) {
        a->big_data[k] = malloc(STAR_B * STAR_B * 3);
        if (!a->big_data[k]) {
            return false;
        }
        rd_art_star(a->big_data[k], STAR_B, k == 1);
        make_dsc(&a->big[k], a->big_data[k], STAR_B, STAR_B);
    }
    return true;
}

/* --------------------------------------------------------------------------
 * Stars, kept
 * -------------------------------------------------------------------------- */

static void load_stars(rd_app_t *a)
{
    int32_t w[2] = { 0, 0 };
    aos_hal_pref_get_i32(KEY_STARS0, &w[0]);
    aos_hal_pref_get_i32(KEY_STARS1, &w[1]);
    for (int i = 0; i < MAX_LEVELS; i++) {
        a->stars[i] = (uint8_t)(((uint32_t)w[i / 15] >> (2 * (i % 15))) & 3);
    }
}

static void save_stars(rd_app_t *a)
{
    uint32_t w[2] = { 0, 0 };
    for (int i = 0; i < MAX_LEVELS; i++) {
        w[i / 15] |= (uint32_t)(a->stars[i] & 3) << (2 * (i % 15));
    }
    aos_hal_pref_set_i32(KEY_STARS0, (int32_t)w[0]);
    aos_hal_pref_set_i32(KEY_STARS1, (int32_t)w[1]);
}

/* A level opens when the one before it is solved; one already solved stays
 * open whatever happened to the others. */
static bool unlocked(const rd_app_t *a, int i)
{
    return i == 0 || a->stars[i] > 0 || a->stars[i - 1] > 0;
}

/* --------------------------------------------------------------------------
 * The beads on the board
 * -------------------------------------------------------------------------- */

static void place_bead(rd_app_t *a, int obj, float x, float y)
{
    /* floorf, not lroundf: lroundf is not in the firmware's symbol table. */
    lv_obj_set_pos(a->bead[obj], (int32_t)floorf(x - a->bead_c + 0.5f),
                   (int32_t)floorf(y - a->bead_c + 0.5f));
}

static void place_all(rd_app_t *a)
{
    for (int s = 0; s < a->geom.nslots; s++) {
        place_bead(a, a->obj_at[s], a->geom.sx[s], a->geom.sy[s]);
    }
}

/* Draw track t turned 'f' slots from where its beads are. */
static void show_track_offset(rd_app_t *a, int t, float f)
{
    const rd_track_t *tr = &a->geom.tr[t];
    for (int k = 0; k < tr->n; k++) {
        float x, y;
        rd_track_point(tr, (float)k + f, &x, &y);
        place_bead(a, a->obj_at[a->geom.cyc[t][k]], x, y);
    }
}

static void raise_track(rd_app_t *a, int t)
{
    /* The turning beads go over the still ones: they pass close to the
     * neighbours of a crossing. */
    for (int k = 0; k < a->geom.tr[t].n; k++) {
        lv_obj_move_foreground(a->bead[a->obj_at[a->geom.cyc[t][k]]]);
    }
}

static void update_hud(rd_app_t *a)
{
    const rd_level_t *lv = rd_level_get(a->level);
    char buf[64];
    snprintf(buf, sizeof(buf), _("Movimientos: %d  ·  mínimo: %d"), a->hist.len, lv->min);
    lv_label_set_text(a->lbl_moves, buf);
    lv_image_set_src(a->hud_strip, &a->strip[rd_stars(a->hist.len, lv->min)]);
    if (a->hist.len > 0) {
        lv_obj_remove_state(a->btn_undo, LV_STATE_DISABLED);
        lv_obj_set_style_opa(a->btn_undo, LV_OPA_COVER, 0);
    } else {
        lv_obj_add_state(a->btn_undo, LV_STATE_DISABLED);
        lv_obj_set_style_opa(a->btn_undo, LV_OPA_40, 0);
    }
}

/* --------------------------------------------------------------------------
 * Loading a level
 * -------------------------------------------------------------------------- */

static void load_level(rd_app_t *a, int idx)
{
    if (idx < 0) idx = 0;
    if (idx >= rd_level_count()) idx = rd_level_count() - 1;
    a->level    = idx;
    a->anim     = AN_NONE;
    a->pressed  = false;
    a->dragging = false;

    const rd_level_t *lv = rd_level_get(idx);
    rd_geom_build(&a->geom, lv->layout);
    rd_reset(&a->geom, a->col);
    rd_apply_scramble(&a->geom, a->col, lv->scramble);
    rd_hist_clear(&a->hist);

    const uint32_t t0 = now_ms();
    rd_art_board(a->board_buf, &a->geom);
    const uint32_t t1 = now_ms();
    lv_obj_invalidate(a->board_cv);

    a->set    = bead_set(a, a->geom.bead_d);
    a->bead_c = rd_art_bead_center(a->geom.bead_d);
    for (int s = 0; s < RD_MAX_SLOTS; s++) {
        if (s < a->geom.nslots && a->set) {
            a->obj_at[s] = (uint8_t)s;
            lv_image_set_src(a->bead[s], &a->set->dsc[a->col[s]]);
            lv_obj_remove_flag(a->bead[s], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(a->bead[s], LV_OBJ_FLAG_HIDDEN);
        }
    }
    place_all(a);
    aos_hal_log("ruedas", "level %d (%s): board painted in %u ms, %d slots",
                idx + 1, rd_layout_name(lv->layout), (unsigned)(t1 - t0), a->geom.nslots);

    char buf[48];
    snprintf(buf, sizeof(buf), _("Nivel %d  ·  %s"), idx + 1, _(rd_layout_name(lv->layout)));
    lv_label_set_text(a->lbl_title, buf);
    update_hud(a);
}

/* --------------------------------------------------------------------------
 * Turning
 * -------------------------------------------------------------------------- */

static void refresh_menu(rd_app_t *a);
static void show_win(rd_app_t *a);

static void timer_on(rd_app_t *a)
{
    lv_timer_resume(a->timer);
}

/* The turn is over: the colours and the bead objects move to their new
 * slots, and the move is counted (or uncounted, for an undo). */
static void commit_turn(rd_app_t *a, int t, int k, bool count)
{
    const int n = a->geom.tr[t].n;
    k %= n;
    if (k < 0) k += n;
    if (k != 0) {
        rd_rotate(&a->geom, a->col, t, k);
        rd_rotate(&a->geom, a->obj_at, t, k);
        if (count) {
            rd_hist_push(&a->hist, &a->geom, t, k);
        }
        aos_hal_beep(700, 14);
    }
    show_track_offset(a, t, 0.0f);
    update_hud(a);

    if (a->state == ST_PLAY && rd_solved(&a->geom, a->col)) {
        const rd_level_t *lv = rd_level_get(a->level);
        int st = rd_stars(a->hist.len, lv->min);
        if (st > a->stars[a->level]) {
            a->stars[a->level] = (uint8_t)st;
            save_stars(a);
        }
        a->state      = ST_WIN;
        a->anim       = AN_CELEBRATE;
        a->anim_t0    = now_ms();
        a->anim_ms    = 1000;
        a->anim_tick  = 0;
        timer_on(a);
    }
}

static void start_turn(rd_app_t *a, rd_anim_t kind, int t, float from, float to)
{
    a->anim       = kind;
    a->anim_track = t;
    a->anim_from  = from;
    a->anim_to    = to;
    a->anim_t0    = now_ms();
    float span    = fabsf(to - from);
    a->anim_ms    = (uint32_t)(110.0f + 120.0f * (span < 3.0f ? span : 3.0f));
    a->anim_tick  = (int)floorf(from + 0.5f);
    raise_track(a, t);
    timer_on(a);
}

/* A turn in flight is finished at once when the finger comes back: the
 * next move should never wait for the last one's animation. */
static void finish_anim(rd_app_t *a)
{
    if (a->anim == AN_TURN || a->anim == AN_UNDO) {
        rd_anim_t kind = a->anim;
        a->anim = AN_NONE;
        commit_turn(a, a->anim_track, (int)floorf(a->anim_to + 0.5f), kind == AN_TURN);
    }
}

static float ease_out(float t)
{
    float u = 1.0f - t;
    return 1.0f - u * u * u;
}

static void celebrate_frame(rd_app_t *a, float t)
{
    /* Each bead hops outwards off its track, in a wave that runs round
     * every wheel at once. */
    for (int tr = 0; tr < a->geom.ntracks; tr++) {
        const rd_track_t *T = &a->geom.tr[tr];
        for (int k = 0; k < T->n; k++) {
            int s = a->geom.cyc[tr][k];
            if (a->geom.owner[s] != tr) continue;      /* a crossing hops once */
            float local = (t - 0.45f * (float)k / (float)T->n) / 0.4f;
            float h = (local > 0.0f && local < 1.0f) ? sinf(local * 3.14159f) * 7.0f : 0.0f;
            float nx, ny;
            rd_track_normal(T, (float)k, &nx, &ny);
            place_bead(a, a->obj_at[s], a->geom.sx[s] + nx * h, a->geom.sy[s] + ny * h);
        }
    }
}

static void frame_cb(lv_timer_t *timer)
{
    rd_app_t *a = lv_timer_get_user_data(timer);
    if (a->closing) {
        return;
    }
    if (a->want_exit) {
        a->want_exit = false;
        aos_ui_back();          /* destroys the app: nothing after this */
        return;
    }

    if (a->anim == AN_NONE) {
        if (!a->pressed && !a->want_exit) {
            lv_timer_pause(timer);
        }
        return;
    }

    float t = (float)(now_ms() - a->anim_t0) / (float)a->anim_ms;
    if (t > 1.0f) t = 1.0f;

    if (a->anim == AN_CELEBRATE) {
        celebrate_frame(a, t);
        int step = (int)(t * 4.0f);
        if (step > a->anim_tick && step < 4) {
            static const int NOTES[4] = { 1047, 1319, 1568, 2093 };
            aos_hal_beep(NOTES[step], 60);
            a->anim_tick = step;
        }
        if (t >= 1.0f) {
            a->anim = AN_NONE;
            place_all(a);
            show_win(a);
        }
        return;
    }

    float f = a->anim_from + (a->anim_to - a->anim_from) * ease_out(t);
    show_track_offset(a, a->anim_track, f);
    int tick = (int)floorf(f + 0.5f);
    if (tick != a->anim_tick && t < 1.0f) {
        a->anim_tick = tick;
        aos_hal_beep(1600, 5);
    }
    if (t >= 1.0f) {
        finish_anim(a);
    }
}

/* --------------------------------------------------------------------------
 * The finger
 * -------------------------------------------------------------------------- */

/* Which track a press belongs to: the one whose groove is nearest, if it is
 * near enough; else the one it is inside of (the knob, the wood in the
 * middle of a wheel). */
static int track_at(const rd_app_t *a, float x, float y)
{
    const rd_geom_t *g = &a->geom;
    int   best = -1;
    float bd   = (float)g->bead_d * 1.1f;
    for (int t = 0; t < g->ntracks; t++) {
        float d = fabsf(rd_track_spine_dist(&g->tr[t], x, y) - g->tr[t].rad);
        if (d < bd) {
            bd   = d;
            best = t;
        }
    }
    if (best >= 0) {
        return best;
    }
    float inner = 1e9f;
    for (int t = 0; t < g->ntracks; t++) {
        float sd = rd_track_spine_dist(&g->tr[t], x, y);
        if (sd < g->tr[t].rad && sd < inner) {
            inner = sd;
            best  = t;
        }
    }
    return best;
}

static float wrap_half(float d, int n)
{
    float h = (float)n * 0.5f;
    while (d > h)  d -= (float)n;
    while (d < -h) d += (float)n;
    return d;
}

static void board_press(rd_app_t *a, int x, int y)
{
    finish_anim(a);
    if (a->state != ST_PLAY) {
        return;
    }
    int t = track_at(a, (float)x, (float)y);
    if (t < 0) {
        return;
    }
    a->pressed     = true;
    a->dragging    = false;
    a->drag_track  = t;
    a->drag_acc    = 0.0f;
    a->drag_tick   = 0;
    a->press_x     = x;
    a->press_y     = y;
    a->drag_last_u = rd_track_project(&a->geom.tr[t], (float)x, (float)y, NULL);
    timer_on(a);
}

static void board_move(rd_app_t *a, int x, int y)
{
    if (!a->pressed || a->state != ST_PLAY) {
        return;
    }
    const rd_track_t *tr = &a->geom.tr[a->drag_track];
    float u = rd_track_project(tr, (float)x, (float)y, NULL);
    a->drag_acc   += wrap_half(u - a->drag_last_u, tr->n);
    a->drag_last_u = u;

    if (!a->dragging) {
        int dx = x - a->press_x, dy = y - a->press_y;
        if (dx * dx + dy * dy < TAP_PX * TAP_PX) {
            return;
        }
        a->dragging = true;
        raise_track(a, a->drag_track);
    }
    show_track_offset(a, a->drag_track, a->drag_acc);
    int tick = (int)floorf(a->drag_acc + 0.5f);
    if (tick != a->drag_tick) {
        a->drag_tick = tick;
        aos_hal_beep(1600, 5);
    }
}

static void board_release(rd_app_t *a, int x, int y)
{
    if (!a->pressed) {
        return;
    }
    a->pressed = false;
    if (a->state != ST_PLAY) {
        return;
    }
    const int t = a->drag_track;
    if (a->dragging) {
        float to = roundf(a->drag_acc);
        start_turn(a, AN_TURN, t, a->drag_acc, to);
        a->anim_ms = 90 + (uint32_t)(fabsf(to - a->drag_acc) * 160.0f);
    } else {
        /* A tap: one slot, clockwise on the right half of the wheel. */
        (void)y;
        int dir = ((float)x >= a->geom.tr[t].cx) ? 1 : -1;
        start_turn(a, AN_TURN, t, 0.0f, (float)dir);
    }
}

static void board_event(lv_event_t *e)
{
    rd_app_t *a = lv_event_get_user_data(e);
    if (a->closing) {
        return;
    }
    lv_indev_t *indev = lv_indev_active();
    if (!indev) {
        return;
    }
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    if (env_on("RUEDAS_TRACE") && lv_event_get_code(e) != LV_EVENT_PRESSING) {
        printf("[ruedas] event %d at %d,%d state %d anim %d\n", (int)lv_event_get_code(e),
               (int)p.x, (int)p.y, (int)a->state, (int)a->anim);
    }
    switch (lv_event_get_code(e)) {
    case LV_EVENT_PRESSED:
        if (p.y >= HEADER_H) board_press(a, p.x, p.y);
        break;
    case LV_EVENT_PRESSING:
        board_move(a, p.x, p.y);
        break;
    case LV_EVENT_RELEASED:
    case LV_EVENT_PRESS_LOST:
        board_release(a, p.x, p.y);
        break;
    default:
        break;
    }
}

/* --------------------------------------------------------------------------
 * Screens
 * -------------------------------------------------------------------------- */

static void hide_win(rd_app_t *a)
{
    lv_obj_add_flag(a->win_dim, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(a->win_panel, LV_OBJ_FLAG_HIDDEN);
}

static void show_menu(rd_app_t *a)
{
    finish_anim(a);
    a->anim    = AN_NONE;
    a->pressed = false;
    a->state   = ST_MENU;
    hide_win(a);
    lv_obj_add_flag(a->play_page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(a->menu_page, LV_OBJ_FLAG_HIDDEN);
    refresh_menu(a);
}

static void start_level(rd_app_t *a, int idx)
{
    hide_win(a);
    a->state = ST_PLAY;
    lv_obj_add_flag(a->menu_page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(a->play_page, LV_OBJ_FLAG_HIDDEN);
    load_level(a, idx);
}

static void show_win(rd_app_t *a)
{
    const rd_level_t *lv = rd_level_get(a->level);
    const int  moves = a->hist.len;
    const int  st    = rd_stars(moves, lv->min);
    const bool last  = a->level + 1 >= rd_level_count();

    lv_label_set_text(a->win_title, last ? _("Todas resueltas") : _("Resuelto"));
    char buf[96];
    snprintf(buf, sizeof(buf),
             moves == 1 ? _("En %d movimiento. El mínimo es %d.")
                        : _("En %d movimientos. El mínimo es %d."),
             moves, lv->min);
    lv_label_set_text(a->win_info, buf);
    for (int k = 0; k < 3; k++) {
        lv_image_set_src(a->win_star[k], &a->big[k < st ? 1 : 0]);
    }
    if (last) {
        lv_obj_add_flag(a->btn_next, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(a->btn_next, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_remove_flag(a->win_dim, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(a->win_panel, LV_OBJ_FLAG_HIDDEN);
}

static void refresh_menu(rd_app_t *a)
{
    int total = 0, first_open = -1;
    for (int i = 0; i < rd_level_count(); i++) {
        total += a->stars[i];
        if (first_open < 0 && a->stars[i] == 0 && unlocked(a, i)) first_open = i;
    }
    for (int i = 0; i < rd_level_count(); i++) {
        lv_obj_t *t = a->tile[i];
        bool open = unlocked(a, i);
        lv_obj_set_style_bg_color(t, lv_color_hex(open ? C_WOOD : 0x2C2C2E), 0);
        lv_obj_set_style_bg_grad_color(t, lv_color_hex(open ? C_WOOD_LO : 0x1C1C1E), 0);
        lv_obj_set_style_border_width(t, i == first_open ? 3 : 0, 0);
        lv_obj_set_style_text_color(a->tile_lbl[i], open ? lv_color_hex(C_INK)
                                                         : lv_color_hex(0x5A5A5E), 0);
        lv_image_set_src(a->tile_strip[i], &a->strip[a->stars[i]]);
        if (open) {
            lv_obj_remove_flag(a->tile_strip[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(a->tile_strip[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
    char buf[48];
    snprintf(buf, sizeof(buf), _("Estrellas: %d de %d"), total, 3 * rd_level_count());
    lv_label_set_text(a->lbl_total, buf);
}

/* --------------------------------------------------------------------------
 * Buttons
 * -------------------------------------------------------------------------- */

static void cb_menu(lv_event_t *e)
{
    show_menu(lv_event_get_user_data(e));
}

static void cb_restart(lv_event_t *e)
{
    rd_app_t *a = lv_event_get_user_data(e);
    start_level(a, a->level);
}

static void cb_undo(lv_event_t *e)
{
    rd_app_t *a = lv_event_get_user_data(e);
    finish_anim(a);
    if (a->state != ST_PLAY) {
        return;
    }
    int t, k;
    if (!rd_hist_pop(&a->hist, &t, &k)) {
        return;
    }
    update_hud(a);
    start_turn(a, AN_UNDO, t, 0.0f, (float)k);
}

static void cb_next(lv_event_t *e)
{
    rd_app_t *a = lv_event_get_user_data(e);
    start_level(a, a->level + 1);
}

static void cb_tile(lv_event_t *e)
{
    rd_app_t *a = lv_event_get_user_data(e);
    int i = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_target_obj(e));
    if (!unlocked(a, i)) {
        aos_hal_beep(300, 40);
        return;
    }
    start_level(a, i);
}

static void cb_gesture(lv_event_t *e)
{
    rd_app_t *a = lv_event_get_user_data(e);
    lv_indev_t *indev = lv_indev_active();
    if (a->closing || !indev) {
        return;
    }
    if (a->state == ST_MENU && lv_indev_get_gesture_dir(indev) == LV_DIR_RIGHT) {
        a->want_exit = true;
        timer_on(a);
    }
}

/* --------------------------------------------------------------------------
 * Building
 * -------------------------------------------------------------------------- */

static void build_play(rd_app_t *a, lv_obj_t *root)
{
    a->play_page = plain(root);
    lv_obj_set_size(a->play_page, AOS_SCREEN_W, AOS_SCREEN_H);
    lv_obj_add_flag(a->play_page, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(a->play_page, board_event, LV_EVENT_PRESSED, a);
    lv_obj_add_event_cb(a->play_page, board_event, LV_EVENT_PRESSING, a);
    lv_obj_add_event_cb(a->play_page, board_event, LV_EVENT_RELEASED, a);
    lv_obj_add_event_cb(a->play_page, board_event, LV_EVENT_PRESS_LOST, a);

    a->board_cv = lv_canvas_create(a->play_page);
    lv_canvas_set_buffer(a->board_cv, a->board_buf, RD_ART_W, RD_ART_H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_size(a->board_cv, RD_ART_W, RD_ART_H);
    lv_obj_set_pos(a->board_cv, 0, 0);
    lv_image_set_antialias(a->board_cv, false);
    lv_obj_remove_flag(a->board_cv, LV_OBJ_FLAG_CLICKABLE);

    for (int s = 0; s < RD_MAX_SLOTS; s++) {
        a->bead[s] = lv_image_create(a->play_page);
        lv_obj_remove_flag(a->bead[s], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(a->bead[s], LV_OBJ_FLAG_HIDDEN);
    }

    lv_obj_t *b = round_btn(a->play_page, LV_SYMBOL_LIST, cb_menu, a);
    lv_obj_set_pos(b, 22, 6);
    a->btn_undo = round_btn(a->play_page, LV_SYMBOL_LEFT, cb_undo, a);
    lv_obj_set_pos(a->btn_undo, AOS_SCREEN_W - 2 * BTN - 30, 6);
    b = round_btn(a->play_page, LV_SYMBOL_REFRESH, cb_restart, a);
    lv_obj_set_pos(b, AOS_SCREEN_W - BTN - 22, 6);

    a->lbl_title = label(a->play_page, aos_font_body, AOS_C_TEXT);
    lv_obj_set_width(a->lbl_title, 186);
    lv_obj_set_style_text_align(a->lbl_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(a->lbl_title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(a->lbl_title, 66, 14);

    /* Below the board, where the touch does not reach: only to be read. */
    a->lbl_moves = label(a->play_page, aos_font_small, AOS_C_DIM);
    lv_obj_set_width(a->lbl_moves, 320);
    lv_obj_set_style_text_align(a->lbl_moves, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(a->lbl_moves, 24, RD_BOARD_Y1 + 6);

    a->hud_strip = lv_image_create(a->play_page);
    lv_obj_remove_flag(a->hud_strip, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(a->hud_strip, (AOS_SCREEN_W - STRIP_W) / 2, RD_BOARD_Y1 + 28);
}

static void build_menu(rd_app_t *a, lv_obj_t *root)
{
    a->menu_page = plain(root);
    lv_obj_set_size(a->menu_page, AOS_SCREEN_W, AOS_SCREEN_H);

    lv_obj_t *title = label(a->menu_page, aos_font_title, lv_color_hex(C_WOOD));
    lv_label_set_text(title, _("RUEDAS"));
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 18);

    lv_obj_t *sub = label(a->menu_page, aos_font_small, AOS_C_DIM);
    lv_label_set_text(sub, _("cada color en su rueda"));
    lv_obj_align(sub, LV_ALIGN_TOP_MID, 0, 56);

    const int cols = 6, tw = 50, th = 58, gap = 6;
    const int x0 = (AOS_SCREEN_W - (cols * tw + (cols - 1) * gap)) / 2;
    const int y0 = 88;
    for (int i = 0; i < rd_level_count() && i < MAX_LEVELS; i++) {
        lv_obj_t *t = plain(a->menu_page);
        lv_obj_set_size(t, tw, th);
        lv_obj_set_pos(t, x0 + (i % cols) * (tw + gap), y0 + (i / cols) * (th + gap));
        lv_obj_set_style_radius(t, 10, 0);
        lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_grad_dir(t, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(t, LV_OPA_60, LV_STATE_PRESSED);
        lv_obj_set_style_border_color(t, lv_color_hex(C_GOLD), 0);
        lv_obj_set_style_border_opa(t, LV_OPA_COVER, 0);
        lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_user_data(t, (void *)(intptr_t)i);
        lv_obj_add_event_cb(t, cb_tile, LV_EVENT_CLICKED, a);

        char num[8];
        snprintf(num, sizeof(num), "%d", i + 1);
        lv_obj_t *l = label(t, aos_font_body, lv_color_hex(C_INK));
        lv_label_set_text(l, num);
        lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 8);

        lv_obj_t *st = lv_image_create(t);
        lv_obj_remove_flag(st, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_align(st, LV_ALIGN_BOTTOM_MID, 0, -7);

        a->tile[i]       = t;
        a->tile_lbl[i]   = l;
        a->tile_strip[i] = st;
    }

    a->lbl_total = label(a->menu_page, aos_font_small, lv_color_hex(C_GOLD));
    lv_obj_align(a->lbl_total, LV_ALIGN_TOP_MID, 0, y0 + 4 * (th + gap) + 8);

    lv_obj_t *help = label(a->menu_page, aos_font_small, AOS_C_DIM);
    lv_obj_set_width(help, 300);
    lv_obj_set_style_text_align(help, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(help, LV_LABEL_LONG_MODE_WRAP);
    lv_label_set_text(help, _("Gira las ruedas con el dedo. Las perlas van en los cruces."));
    lv_obj_align(help, LV_ALIGN_TOP_MID, 0, y0 + 4 * (th + gap) + 34);
}

static void build_win(rd_app_t *a, lv_obj_t *root)
{
    /* The dim leaves the header alone: restart and the menu still work. */
    a->win_dim = plain(root);
    lv_obj_set_size(a->win_dim, AOS_SCREEN_W, AOS_SCREEN_H - HEADER_H);
    lv_obj_set_pos(a->win_dim, 0, HEADER_H);
    lv_obj_set_style_bg_color(a->win_dim, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(a->win_dim, LV_OPA_50, 0);
    lv_obj_add_flag(a->win_dim, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);

    a->win_panel = plain(root);
    lv_obj_set_size(a->win_panel, 300, 232);
    lv_obj_set_pos(a->win_panel, (AOS_SCREEN_W - 300) / 2, 108);
    lv_obj_set_style_bg_color(a->win_panel, lv_color_hex(0x1C1C1E), 0);
    lv_obj_set_style_bg_opa(a->win_panel, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(a->win_panel, 26, 0);
    lv_obj_set_style_border_color(a->win_panel, lv_color_hex(C_WOOD), 0);
    lv_obj_set_style_border_width(a->win_panel, 2, 0);
    lv_obj_add_flag(a->win_panel, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);

    a->win_title = label(a->win_panel, aos_font_title, lv_color_hex(C_GOLD));
    lv_obj_set_width(a->win_title, 280);
    lv_obj_set_style_text_align(a->win_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(a->win_title, 10, 14);

    for (int k = 0; k < 3; k++) {
        a->win_star[k] = lv_image_create(a->win_panel);
        lv_obj_remove_flag(a->win_star[k], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_pos(a->win_star[k], 150 - STAR_B / 2 + (k - 1) * (STAR_B + 12),
                       k == 1 ? 52 : 60);
    }

    a->win_info = label(a->win_panel, aos_font_small, AOS_C_TEXT);
    lv_obj_set_width(a->win_info, 280);
    lv_obj_set_style_text_align(a->win_info, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(a->win_info, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_pos(a->win_info, 10, 118);

    lv_obj_t *b = text_btn(a->win_panel, _("Menú"), 0x8E8E93, cb_menu, a);
    lv_obj_set_pos(b, 16, 170);
    a->btn_next = text_btn(a->win_panel, _("Siguiente"), 0x30D158, cb_next, a);
    lv_obj_set_pos(a->btn_next, 156, 170);
}

/* --------------------------------------------------------------------------
 * Development switches (getenv is always NULL on the watch):
 *
 *   RUEDAS_LEVEL=N    opens level N (1-based) straight away, unlocking it
 *   RUEDAS_TURN=h     ... and shows its first wheel turned h hundredths of
 *                     a slot, frozen (for a picture of a turn in the middle)
 *   RUEDAS_WIN=1      ... and solves it by playing the scramble backwards,
 *                     through the same path a finger takes
 *   RUEDAS_ALL=1      every level open
 *   RUEDAS_TRACE=1    prints every press and release the board gets
 * -------------------------------------------------------------------------- */

static void dev_switches(rd_app_t *a)
{
    if (env_on("RUEDAS_ALL")) {
        for (int i = 0; i < rd_level_count(); i++) {
            if (!a->stars[i]) a->stars[i] = 1;
        }
    }
    const char *lv = getenv("RUEDAS_LEVEL");
    if (!(lv && lv[0])) {
        return;
    }
    int idx = atoi(lv) - 1;
    if (idx < 0) idx = 0;
    if (idx >= rd_level_count()) idx = rd_level_count() - 1;
    start_level(a, idx);

    const char *turn = getenv("RUEDAS_TURN");
    if (turn && turn[0]) {
        raise_track(a, 0);
        show_track_offset(a, 0, (float)atoi(turn) / 100.0f);   /* no atof on the watch */
    }
    if (env_on("RUEDAS_WIN")) {
        int tr[64], am[64];
        int n = rd_parse_scramble(&a->geom, rd_level_get(idx)->scramble, tr, am, 64);
        for (int i = n - 1; i >= 0; i--) {
            commit_turn(a, tr[i], -am[i], true);
        }
    }
}

/* --------------------------------------------------------------------------
 * Life cycle
 * -------------------------------------------------------------------------- */

static void *rd_create(aos_app_t *self, lv_obj_t *root)
{
    rd_app_t *a = lv_malloc_zeroed(sizeof(rd_app_t));
    if (!a) {
        return NULL;
    }
    a->self      = self;
    a->board_buf = malloc(RD_ART_BUF_BYTES);                   /* PSRAM */
    if (!a->board_buf || !make_star_art(a)) {
        free(a->board_buf);
        lv_free(a);
        return NULL;
    }
    lv_obj_set_style_bg_color(root, AOS_C_BG, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(root, cb_gesture, LV_EVENT_GESTURE, a);

    load_stars(a);
    build_play(a, root);
    build_menu(a, root);
    build_win(a, root);

    a->timer = lv_timer_create(frame_cb, FRAME_MS, a);
    lv_timer_pause(a->timer);

    show_menu(a);
    dev_switches(a);
    return a;
}

static void rd_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    rd_app_t *a = inst;
    a->closing = true;
    if (a->timer) {
        lv_timer_delete(a->timer);
    }
    lv_obj_clean(lv_obj_get_parent(a->play_page));
    free(a->board_buf);
    for (int i = 0; i < a->nbead_sets; i++) {
        for (int c = 0; c < RD_NCOLORS; c++) {
            free(a->beads[i].data[c]);
        }
    }
    for (int n = 0; n < 4; n++) free(a->strip_data[n]);
    for (int k = 0; k < 2; k++) free(a->big_data[k]);
    lv_free(a);
}

/* The runtime's tick, five times a second. The touch chip's own gesture is
 * drained here even on the board, where it means nothing: left unread it
 * would come back as a phantom gesture after leaving the app. In the menu a
 * swipe to the right leaves, as everywhere else. */
static void rd_tick(aos_app_t *self, void *inst)
{
    (void)self;
    rd_app_t *a = inst;
    if (aos_ui_take_gesture() == AOS_TOUCH_GESTURE_RIGHT && a->state == ST_MENU) {
        a->want_exit = true;
        timer_on(a);
    }
}

static bool rd_back(aos_app_t *self, void *inst)
{
    (void)self;
    rd_app_t *a = inst;
    if (a->state != ST_MENU) {
        show_menu(a);
        return true;
    }
    return false;
}

/* The icon: two wheels touching, red beads on one and yellow on the other,
 * and a pearl where they meet. */
static const uint8_t RD_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, -19, 0, 40, 40, AIC_CIRCLE, AIC_C_TEXT, 0),
    AIC_BORDER(AIC_DIV(16), AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, 19, 0, 40, 40, AIC_CIRCLE, AIC_C_TEXT, 0),
    AIC_BORDER(AIC_DIV(16), AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, -19, -20, 14, 14, AIC_CIRCLE, AIC_C_RED, 255),
    AIC_RECT(AIC_CENTER, -39, 0, 14, 14, AIC_CIRCLE, AIC_C_RED, 255),
    AIC_RECT(AIC_CENTER, -19, 20, 14, 14, AIC_CIRCLE, AIC_C_RED, 255),
    AIC_RECT(AIC_CENTER, 19, -20, 14, 14, AIC_CIRCLE, AIC_C_YELLOW, 255),
    AIC_RECT(AIC_CENTER, 39, 0, 14, 14, AIC_CIRCLE, AIC_C_YELLOW, 255),
    AIC_RECT(AIC_CENTER, 19, 20, 14, 14, AIC_CIRCLE, AIC_C_YELLOW, 255),
    AIC_RECT(AIC_CENTER, 0, 0, 15, 15, AIC_CIRCLE, AIC_C_TEXT, 255),
    AIC_END
};

static bool rd_init(aos_app_t *app)
{
    app->desc.id       = "demo.ruedas";
    app->desc.name     = "Ruedas";
    app->desc.icon     = "R";
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = 0x9A5F2E;
    app->desc.color_b  = 0x3A2010;
    app->desc.order    = 149;
    app->desc.flags    = AOS_APP_FLAG_NO_SWIPE | AOS_APP_FLAG_FULLSCREEN |
                         AOS_APP_FLAG_LONG_DRAG;
    aos_icon_set_ops(app, RD_ICON, sizeof RD_ICON);

    app->create  = rd_create;
    app->destroy = rd_destroy;
    app->back    = rd_back;
    app->tick    = rd_tick;
    return true;
}

AOS_APP_ENTRY(rd_init);
