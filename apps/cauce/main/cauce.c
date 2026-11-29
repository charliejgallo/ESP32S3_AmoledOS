/*
 * CAUCE
 *
 * A sliding puzzle of wooden pieces in a box, one square empty. Each piece
 * carries a stretch of channel; the red entry, where the ball waits, and the
 * blue exit, where it drops, are screwed down, and so are the stone blocks
 * and the metal pieces. Slide the pieces until the channel runs unbroken
 * from one to the other, and the ball rolls along it.
 *
 * 24 levels, 4x4 and then 5x5, each with its least number of moves found by
 * a breadth-first search (tools/cc_harness.c) and one solution of that
 * length written next to it.
 *
 * How it is put together:
 *
 *   cc_game    the rules: the map, sliding, following the channel. No LVGL.
 *   cc_art     the box, the pieces, the ball and the stars, painted in code
 *              into plain buffers. No LVGL either.
 *   cc_levels  the maps.
 *
 * And here: the box is one canvas painted once; every piece is a small
 * canvas of its own, painted when a level opens, so a slide moves one object
 * and LVGL repaints only where it was and where it is. The ball is an image
 * over them all.
 */
#include "aos_app.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include "cc_art.h"
#include "cc_game.h"
#include "cc_levels.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* --------------------------------------------------------------------------
 * Measurements
 * -------------------------------------------------------------------------- */

#define HEADER_H    52
#define BTN         38
#define INNER       320                         /* the tray's side          */
#define FRAME       10
#define BOX_W       (INNER + 2 * FRAME)         /* 340                      */
#define BOX_X       ((AOS_SCREEN_W - BOX_W) / 2) /* 14                      */
#define BOX_Y       HEADER_H
#define TRAY_X      (BOX_X + FRAME)
#define TRAY_Y      (BOX_Y + FRAME)
#define BOX_BOTTOM  (BOX_Y + BOX_W)             /* 392                      */
#define MAX_S       (INNER / 4)                 /* 80: the biggest piece    */

#define MAX_LEVELS  30
#define STAR_S      13
#define STRIP_W     (3 * STAR_S + 4)
#define STAR_B      46

#define C_WOOD      0xD8A86A
#define C_WOOD_LO   0xA87440
#define C_WALNUT    0x8A5630
#define C_WALNUT_LO 0x5A3418
#define C_INK       0x3A2212
#define C_GOLD      0xFFC83D

#define KEY_STARS0  "cauce_s0"      /* 2 bits a level, 15 levels a key */
#define KEY_STARS1  "cauce_s1"

#define TAP_PX      10              /* less than this and it was a tap        */
#define COMMIT      0.30f           /* of a cell dragged, and it goes         */
#define FRAME_MS    16
#define SLIDE_MS    110
#define MAX_SLIDES  6
#define MAX_HIST    512

typedef enum {
    ST_MENU = 0,
    ST_PLAY,
    ST_ROLL,        /* the ball is rolling: hands off */
    ST_WIN,
} cc_state_t;

typedef struct {
    int      obj;
    int32_t  x0, y0, x1, y1;
    uint32_t t0, ms;
} slide_t;

typedef struct {
    aos_app_t *self;
    cc_state_t state;
    bool       closing;
    bool       want_exit;
    bool       no_save;             /* a development switch is on       */
    lv_timer_t *timer;

    /* --- art --- */
    float    *lut;
    uint16_t *box_buf;
    uint16_t *piece_buf[CC_MAX_CELLS];
    uint8_t  *ball_data;
    lv_image_dsc_t ball_dsc;
    int       ball_s;               /* the piece size the ball was made for */
    uint8_t  *strip_data[4];
    lv_image_dsc_t strip[4];
    uint8_t  *big_data[2];
    lv_image_dsc_t big[2];

    /* --- the level --- */
    int        level;
    int        s;                   /* piece side: 80 or 64            */
    cc_board_t board;
    int8_t     obj_at[CC_MAX_CELLS]; /* cell -> piece object, -1 none  */
    int8_t     hist[MAX_HIST];      /* the hole before each move       */
    int        nhist;
    uint8_t    stars[MAX_LEVELS];

    /* --- slides in flight --- */
    slide_t slides[MAX_SLIDES];
    int     nslides;

    /* --- the finger --- */
    bool    pressed;
    int     press_x, press_y;
    int     press_cell;
    int     drag_dir;               /* side of the piece the hole is on, -1 none */
    int     drag_off;
    bool    line;                   /* the press was on a piece in line with the hole */

    /* --- the roll --- */
    cc_step_t steps[CC_MAX_STEPS];
    int       nsteps;
    float     roll_len;
    float     roll_d, roll_v;
    uint32_t  roll_last;
    int       roll_cell;
    uint32_t  roll_wait;            /* start after the last slide lands */
    uint32_t  drop_t0;
    bool      dropping;

    /* --- objects --- */
    lv_obj_t *play_page;
    lv_obj_t *box_cv;
    lv_obj_t *piece[CC_MAX_CELLS];
    lv_obj_t *ball;
    lv_obj_t *lbl_title;
    lv_obj_t *lbl_moves;
    lv_obj_t *hud_strip;
    lv_obj_t *btn_undo;

    lv_obj_t *menu_page;
    lv_obj_t *tile[MAX_LEVELS];
    lv_obj_t *tile_lbl[MAX_LEVELS];
    lv_obj_t *tile_strip[MAX_LEVELS];
    lv_obj_t *lbl_total;

    lv_obj_t *win_dim;
    lv_obj_t *win_panel;
    lv_obj_t *win_title;
    lv_obj_t *win_star[3];
    lv_obj_t *win_info;
    lv_obj_t *btn_next;
} cc_app_t;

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

/* The ball for this size of piece. A new size gets a new buffer: a buffer
 * LVGL has drawn from is never rewritten in place. */
static bool make_ball(cc_app_t *a, int s)
{
    if (a->ball_data && a->ball_s == s) {
        return true;
    }
    const int size = cc_art_ball_size(s);
    uint8_t *data = malloc((size_t)size * size * 3);       /* PSRAM */
    if (!data) {
        return a->ball_data != NULL;
    }
    cc_art_ball(data, s);
    if (a->ball) {
        lv_image_set_src(a->ball, NULL);
    }
    free(a->ball_data);
    a->ball_data = data;
    a->ball_s    = s;
    make_dsc(&a->ball_dsc, data, size, size);
    if (a->ball) {
        lv_image_set_src(a->ball, &a->ball_dsc);
    }
    return true;
}

static bool make_star_art(cc_app_t *a)
{
    uint8_t *lit = malloc(STAR_S * STAR_S * 3);
    uint8_t *dim = malloc(STAR_S * STAR_S * 3);
    if (!lit || !dim) {
        free(lit);
        free(dim);
        return false;
    }
    cc_art_star(lit, STAR_S, true);
    cc_art_star(dim, STAR_S, false);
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
        cc_art_star(a->big_data[k], STAR_B, k == 1);
        make_dsc(&a->big[k], a->big_data[k], STAR_B, STAR_B);
    }
    return true;
}

/* --------------------------------------------------------------------------
 * Stars, kept
 * -------------------------------------------------------------------------- */

static void load_stars(cc_app_t *a)
{
    int32_t w[2] = { 0, 0 };
    aos_hal_pref_get_i32(KEY_STARS0, &w[0]);
    aos_hal_pref_get_i32(KEY_STARS1, &w[1]);
    for (int i = 0; i < MAX_LEVELS; i++) {
        a->stars[i] = (uint8_t)(((uint32_t)w[i / 15] >> (2 * (i % 15))) & 3);
    }
}

static void save_stars(cc_app_t *a)
{
    if (a->no_save) {
        return;
    }
    uint32_t w[2] = { 0, 0 };
    for (int i = 0; i < MAX_LEVELS; i++) {
        w[i / 15] |= (uint32_t)(a->stars[i] & 3) << (2 * (i % 15));
    }
    aos_hal_pref_set_i32(KEY_STARS0, (int32_t)w[0]);
    aos_hal_pref_set_i32(KEY_STARS1, (int32_t)w[1]);
}

/* A level opens when the one before it is solved; one already solved stays
 * open whatever happened to the others. */
static bool unlocked(const cc_app_t *a, int i)
{
    return i == 0 || a->stars[i] > 0 || a->stars[i - 1] > 0;
}

/* --------------------------------------------------------------------------
 * The pieces on the board
 * -------------------------------------------------------------------------- */

static int32_t cell_x(const cc_app_t *a, int cell)
{
    return (int32_t)((cell % a->board.n) * a->s);
}

static int32_t cell_y(const cc_app_t *a, int cell)
{
    return (int32_t)((cell / a->board.n) * a->s);
}

/* Pieces are children of the box canvas, so positions are the tray's. */
static void place_piece(cc_app_t *a, int cell)
{
    int o = a->obj_at[cell];
    if (o >= 0) {
        lv_obj_set_pos(a->piece[o], TRAY_X - BOX_X + cell_x(a, cell),
                       TRAY_Y - BOX_Y + cell_y(a, cell));
    }
}

static void place_ball(cc_app_t *a, float x, float y)
{
    /* x, y in the tray. floorf, not lroundf: lroundf is not in the
     * firmware's symbol table. */
    float c = cc_art_ball_center(a->s);
    lv_obj_set_pos(a->ball, (int32_t)floorf(TRAY_X - BOX_X + x - c + 0.5f),
                   (int32_t)floorf(TRAY_Y - BOX_Y + y - c + 0.5f));
}

static void ball_home(cc_app_t *a)
{
    const int st = a->board.start;
    lv_image_set_scale(a->ball, LV_SCALE_NONE);
    lv_obj_set_style_image_opa(a->ball, LV_OPA_COVER, 0);
    place_ball(a, (float)cell_x(a, st) + a->s * 0.5f, (float)cell_y(a, st) + a->s * 0.5f);
}

static void update_hud(cc_app_t *a)
{
    const cc_level_t *lv = cc_level_get(a->level);
    char buf[64];
    snprintf(buf, sizeof(buf), _("Movimientos: %d  ·  mínimo: %d"), a->nhist, lv->min);
    lv_label_set_text(a->lbl_moves, buf);
    lv_image_set_src(a->hud_strip, &a->strip[cc_stars(a->nhist, lv->min)]);
    if (a->nhist > 0 && a->state == ST_PLAY) {
        lv_obj_remove_state(a->btn_undo, LV_STATE_DISABLED);
        lv_obj_set_style_opa(a->btn_undo, LV_OPA_COVER, 0);
    } else {
        lv_obj_add_state(a->btn_undo, LV_STATE_DISABLED);
        lv_obj_set_style_opa(a->btn_undo, LV_OPA_40, 0);
    }
}

static void load_level(cc_app_t *a, int idx)
{
    if (idx < 0) idx = 0;
    if (idx >= cc_level_count()) idx = cc_level_count() - 1;
    a->level    = idx;
    a->pressed  = false;
    a->nslides  = 0;
    a->nhist    = 0;
    a->dropping = false;
    a->state    = ST_PLAY;

    const cc_level_t *lv = cc_level_get(idx);
    if (!cc_parse(lv->map, &a->board)) {
        aos_hal_log("cauce", "level %d: bad map", idx + 1);
        cc_parse(cc_level_get(0)->map, &a->board);
    }
    const int s = INNER / a->board.n;
    a->s = s;
    make_ball(a, s);

    const uint32_t t0 = now_ms();
    int obj = 0;
    for (int i = 0; i < CC_MAX_CELLS; i++) {
        a->obj_at[i] = -1;
    }
    for (int i = 0; i < a->board.n * a->board.n; i++) {
        if (i == a->board.hole) {
            continue;
        }
        /* Each piece its own grain, the same every time the level opens. */
        cc_art_piece(a->piece_buf[obj], s, &a->board, i, (uint32_t)(idx * 131 + i * 31 + 7));
        lv_canvas_set_buffer(a->piece[obj], a->piece_buf[obj], s, s, LV_COLOR_FORMAT_RGB565);
        lv_obj_set_size(a->piece[obj], s, s);
        lv_obj_remove_flag(a->piece[obj], LV_OBJ_FLAG_HIDDEN);
        lv_obj_invalidate(a->piece[obj]);
        a->obj_at[i] = (int8_t)obj;
        place_piece(a, i);
        obj++;
    }
    for (; obj < CC_MAX_CELLS; obj++) {
        lv_obj_add_flag(a->piece[obj], LV_OBJ_FLAG_HIDDEN);
    }
    const uint32_t t1 = now_ms();
    lv_obj_move_foreground(a->ball);
    ball_home(a);
    aos_hal_log("cauce", "level %d (%dx%d): pieces painted in %u ms", idx + 1, a->board.n,
                a->board.n, (unsigned)(t1 - t0));

    char buf[48];
    snprintf(buf, sizeof(buf), _("Nivel %d"), idx + 1);
    lv_label_set_text(a->lbl_title, buf);
    update_hud(a);
}

/* --------------------------------------------------------------------------
 * Moving pieces
 * -------------------------------------------------------------------------- */

static void refresh_menu(cc_app_t *a);
static void show_win(cc_app_t *a);

static void timer_on(cc_app_t *a)
{
    lv_timer_resume(a->timer);
}

static void finish_slides(cc_app_t *a)
{
    for (int i = 0; i < a->nslides; i++) {
        lv_obj_set_pos(a->piece[a->slides[i].obj], a->slides[i].x1, a->slides[i].y1);
    }
    a->nslides = 0;
}

/* Animates piece object 'obj' from where it is drawn to cell 'cell'. */
static void slide_to(cc_app_t *a, int obj, int cell, uint32_t ms)
{
    if (a->nslides >= MAX_SLIDES) {
        finish_slides(a);
    }
    slide_t *sl = &a->slides[a->nslides++];
    sl->obj = obj;
    sl->x0  = lv_obj_get_x(a->piece[obj]);
    sl->y0  = lv_obj_get_y(a->piece[obj]);
    sl->x1  = TRAY_X - BOX_X + cell_x(a, cell);
    sl->y1  = TRAY_Y - BOX_Y + cell_y(a, cell);
    sl->t0  = now_ms();
    sl->ms  = ms;
    timer_on(a);
}

static void start_roll(cc_app_t *a);

/* After every move: is the way open? */
static void check_solved(cc_app_t *a)
{
    a->nsteps = cc_trace(&a->board, a->steps);
    if (a->nsteps > 0) {
        start_roll(a);
    }
}

/* The piece on 'cell' slides into the hole; counted, and animated from
 * wherever it is drawn now. */
static bool move_piece(cc_app_t *a, int cell, bool count)
{
    const int hole = a->board.hole;
    const int obj  = a->obj_at[cell];
    if (obj < 0 || !cc_slide(&a->board, cell)) {
        return false;
    }
    a->obj_at[hole] = (int8_t)obj;
    a->obj_at[cell] = -1;
    if (count && a->nhist < MAX_HIST) {
        a->hist[a->nhist++] = (int8_t)hole;
    }
    slide_to(a, obj, hole, SLIDE_MS);
    aos_hal_beep(520, 12);
    update_hud(a);
    return true;
}

/* The pieces between the hole and 'cell', in a line, all wooden: the cells
 * from the one next to the hole out to 'cell'. Returns how many, 0 if the
 * line is broken or 'cell' is not in line with the hole. */
static int line_to(const cc_app_t *a, int cell, int *cells)
{
    const cc_board_t *b = &a->board;
    const int n = b->n;
    const int hx = b->hole % n, hy = b->hole / n, cx = cell % n, cy = cell / n;
    int d;
    if (hx == cx && cy < hy)      d = CC_N;
    else if (hx == cx && cy > hy) d = CC_S;
    else if (hy == cy && cx > hx) d = CC_E;
    else if (hy == cy && cx < hx) d = CC_W;
    else return 0;
    int k = 0, at = b->hole;
    do {
        at = cc_neighbour(b, at, d);
        if (at < 0 || b->mat[at] != CC_WOOD) return 0;
        cells[k++] = at;
    } while (at != cell);
    return k;
}

/* --------------------------------------------------------------------------
 * The roll
 * -------------------------------------------------------------------------- */

static float step_len(const cc_app_t *a, const cc_step_t *st)
{
    const float c = a->s * 0.5f;
    if (st->in < 0 || st->out < 0) return c;           /* the well, the drop */
    if ((st->in ^ 2) == st->out) return (float)a->s;    /* straight on        */
    return c * 1.5707963f;                              /* a quarter circle   */
}

static const int8_t DXI[4] = { 0, 1, 0, -1 };
static const int8_t DYI[4] = { -1, 0, 1, 0 };

/* Where the ball is 'f' (0..1) of the way through step st, in the tray. */
static void step_point(const cc_app_t *a, const cc_step_t *st, float f, float *x, float *y)
{
    const float s = (float)a->s, c = s * 0.5f;
    const float ox = (float)cell_x(a, st->cell), oy = (float)cell_y(a, st->cell);
    float px, py;
    if (st->in < 0) {                       /* from the well out */
        px = c + DXI[st->out] * c * f;
        py = c + DYI[st->out] * c * f;
    } else if (st->out < 0) {               /* in to the drop   */
        px = c + DXI[st->in] * c * (1 - f);
        py = c + DYI[st->in] * c * (1 - f);
    } else if ((st->in ^ 2) == st->out) {   /* straight         */
        px = c + DXI[st->in] * c * (1 - 2 * f);
        py = c + DYI[st->in] * c * (1 - 2 * f);
    } else {
        /* Round the corner the two sides share. */
        const float kx = c + (DXI[st->in] + DXI[st->out]) * c;
        const float ky = c + (DYI[st->in] + DYI[st->out]) * c;
        const float a0 = atan2f(c + DYI[st->in] * c - ky, c + DXI[st->in] * c - kx);
        const float a1 = atan2f(c + DYI[st->out] * c - ky, c + DXI[st->out] * c - kx);
        float da = a1 - a0;
        while (da > 3.14159265f) da -= 6.2831853f;
        while (da < -3.14159265f) da += 6.2831853f;
        float ang = a0 + da * f;
        px = kx + c * cosf(ang);
        py = ky + c * sinf(ang);
    }
    *x = ox + px;
    *y = oy + py;
}

static void ball_at(cc_app_t *a, float d)
{
    for (int i = 0; i < a->nsteps; i++) {
        float l = step_len(a, &a->steps[i]);
        if (d <= l || i == a->nsteps - 1) {
            float f = l > 0 ? d / l : 1;
            if (f > 1) f = 1;
            float x, y;
            step_point(a, &a->steps[i], f, &x, &y);
            place_ball(a, x, y);
            if (i != a->roll_cell) {
                a->roll_cell = i;
                if (i > 0) aos_hal_beep(260 + 30 * (i % 4), 6);
            }
            return;
        }
        d -= l;
    }
}

static void start_roll(cc_app_t *a)
{
    a->state = ST_ROLL;
    a->roll_len = 0;
    for (int i = 0; i < a->nsteps; i++) {
        a->roll_len += step_len(a, &a->steps[i]);
    }
    a->roll_d    = 0;
    a->roll_v    = 0.05f;               /* px per ms, it speeds up */
    a->roll_cell = 0;
    a->roll_wait = now_ms() + SLIDE_MS + 160;
    a->roll_last = a->roll_wait;
    a->dropping  = false;
    update_hud(a);

    const cc_level_t *lv = cc_level_get(a->level);
    int st = cc_stars(a->nhist, lv->min);
    if (st > a->stars[a->level]) {
        a->stars[a->level] = (uint8_t)st;
        save_stars(a);
    }
    timer_on(a);
}

/* --------------------------------------------------------------------------
 * The frame
 * -------------------------------------------------------------------------- */

static float ease_out(float t)
{
    float u = 1.0f - t;
    return 1.0f - u * u * u;
}

static void frame_cb(lv_timer_t *timer)
{
    cc_app_t *a = lv_timer_get_user_data(timer);
    if (a->closing) {
        return;
    }
    if (a->want_exit) {
        a->want_exit = false;
        aos_ui_back();          /* destroys the app: nothing after this */
        return;
    }
    const uint32_t now = now_ms();

    /* Slides. */
    for (int i = 0; i < a->nslides;) {
        slide_t *sl = &a->slides[i];
        float t = (float)(now - sl->t0) / (float)sl->ms;
        if (t >= 1.0f) {
            lv_obj_set_pos(a->piece[sl->obj], sl->x1, sl->y1);
            a->slides[i] = a->slides[--a->nslides];
            continue;
        }
        float e = ease_out(t);
        lv_obj_set_pos(a->piece[sl->obj], sl->x0 + (int32_t)((sl->x1 - sl->x0) * e),
                       sl->y0 + (int32_t)((sl->y1 - sl->y0) * e));
        i++;
    }

    /* The roll. */
    if (a->state == ST_ROLL && (int32_t)(now - a->roll_wait) >= 0) {
        if (!a->dropping) {
            uint32_t dt = now - a->roll_last;
            if (dt > 60) dt = 60;
            a->roll_last = now;
            a->roll_v += 0.0009f * (float)dt;
            if (a->roll_v > 0.42f) a->roll_v = 0.42f;
            a->roll_d += a->roll_v * (float)dt;
            if (a->roll_d >= a->roll_len) {
                a->roll_d   = a->roll_len;
                a->dropping = true;
                a->drop_t0  = now;
                aos_hal_beep(330, 40);
            }
            ball_at(a, a->roll_d);
        } else {
            /* Into the hole: smaller and darker, then gone. */
            float t = (float)(now - a->drop_t0) / 320.0f;
            if (t > 1) t = 1;
            lv_image_set_scale(a->ball, (uint32_t)(256 * (1.0f - 0.55f * t)));
            lv_obj_set_style_image_opa(a->ball, (lv_opa_t)(255 * (1.0f - t)), 0);
            if (t >= 1) {
                a->dropping = false;
                a->state    = ST_WIN;
                lv_obj_add_flag(a->ball, LV_OBJ_FLAG_HIDDEN);
                aos_hal_beep(1319, 60);
                aos_hal_beep(1760, 90);
                show_win(a);
            }
        }
    }

    if (a->nslides == 0 && a->state != ST_ROLL && !a->want_exit) {
        lv_timer_pause(timer);
    }
}

/* --------------------------------------------------------------------------
 * The finger
 * -------------------------------------------------------------------------- */

static int cell_at(const cc_app_t *a, int x, int y)
{
    x -= TRAY_X;
    y -= TRAY_Y;
    if (x < 0 || y < 0 || x >= INNER || y >= INNER) {
        return -1;
    }
    return (y / a->s) * a->board.n + x / a->s;
}

static void board_press(cc_app_t *a, int x, int y)
{
    finish_slides(a);
    a->pressed = false;
    if (a->state != ST_PLAY) {
        return;
    }
    int cell = cell_at(a, x, y);
    if (cell < 0 || cell == a->board.hole) {
        return;
    }
    if (a->board.mat[cell] != CC_WOOD) {
        aos_hal_beep(140, 25);          /* screwed down */
        return;
    }
    int cells[CC_MAX_N];
    a->pressed    = true;
    a->press_x    = x;
    a->press_y    = y;
    a->press_cell = cell;
    a->drag_off   = 0;
    a->drag_dir   = -1;
    a->line       = false;
    int d;
    if (cc_can_slide(&a->board, cell, &d)) {
        a->drag_dir = d;
        lv_obj_move_foreground(a->piece[a->obj_at[cell]]);
        lv_obj_move_foreground(a->ball);
    } else if (line_to(a, cell, cells) > 0) {
        a->line = true;
    }
}

/* How far the finger has gone towards the hole, along the piece's way. */
static int toward(const cc_app_t *a, int x, int y, int d)
{
    return (x - a->press_x) * DXI[d] + (y - a->press_y) * DYI[d];
}

static void board_move(cc_app_t *a, int x, int y)
{
    if (!a->pressed || a->drag_dir < 0 || a->state != ST_PLAY) {
        return;
    }
    int off = toward(a, x, y, a->drag_dir);
    if (off < 0) off = 0;
    if (off > a->s) off = a->s;
    a->drag_off = off;
    const int cell = a->press_cell;
    lv_obj_set_pos(a->piece[a->obj_at[cell]],
                   TRAY_X - BOX_X + cell_x(a, cell) + DXI[a->drag_dir] * off,
                   TRAY_Y - BOX_Y + cell_y(a, cell) + DYI[a->drag_dir] * off);
}

static void board_release(cc_app_t *a, int x, int y)
{
    if (!a->pressed) {
        return;
    }
    a->pressed = false;
    if (a->state != ST_PLAY) {
        return;
    }
    const int dx = x - a->press_x, dy = y - a->press_y;
    const bool tap = dx * dx + dy * dy < TAP_PX * TAP_PX;
    const int cell = a->press_cell;

    if (a->drag_dir >= 0) {
        /* The release point counts too: on the watch a quick swipe may
         * arrive as a press and a release with nothing in between. */
        board_move(a, x, y);
        if (tap || a->drag_off >= (int)(a->s * COMMIT)) {
            move_piece(a, cell, true);
            check_solved(a);
        } else {
            slide_to(a, a->obj_at[cell], cell, 90);
        }
        return;
    }
    if (a->line) {
        int cells[CC_MAX_N];
        int k = line_to(a, cell, cells);
        if (k <= 0) {
            return;
        }
        /* A tap, or a swipe towards the hole: the whole line goes. */
        int hx = a->board.hole % a->board.n, cx = cell % a->board.n;
        int hy = a->board.hole / a->board.n, cy = cell / a->board.n;
        int d = hx > cx ? CC_E : hx < cx ? CC_W : hy > cy ? CC_S : CC_N;
        if (tap || toward(a, x, y, d) >= (int)(a->s * COMMIT)) {
            for (int i = 0; i < k; i++) {
                move_piece(a, cells[i], true);
            }
            check_solved(a);
        }
    }
}

static void board_event(lv_event_t *e)
{
    cc_app_t *a = lv_event_get_user_data(e);
    if (a->closing) {
        return;
    }
    lv_indev_t *indev = lv_indev_active();
    if (!indev) {
        return;
    }
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    if (env_on("CAUCE_TRACE") && lv_event_get_code(e) != LV_EVENT_PRESSING) {
        printf("[cauce] event %d at %d,%d state %d\n", (int)lv_event_get_code(e),
               (int)p.x, (int)p.y, (int)a->state);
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

static void hide_win(cc_app_t *a)
{
    lv_obj_add_flag(a->win_dim, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(a->win_panel, LV_OBJ_FLAG_HIDDEN);
}

static void show_menu(cc_app_t *a)
{
    finish_slides(a);
    a->pressed = false;
    a->state   = ST_MENU;
    hide_win(a);
    lv_obj_add_flag(a->play_page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(a->menu_page, LV_OBJ_FLAG_HIDDEN);
    refresh_menu(a);
}

static void start_level(cc_app_t *a, int idx)
{
    hide_win(a);
    lv_obj_add_flag(a->menu_page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(a->play_page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(a->ball, LV_OBJ_FLAG_HIDDEN);
    load_level(a, idx);
}

static void show_win(cc_app_t *a)
{
    const cc_level_t *lv = cc_level_get(a->level);
    const int  moves = a->nhist;
    const int  st    = cc_stars(moves, lv->min);
    const bool last  = a->level + 1 >= cc_level_count();

    lv_label_set_text(a->win_title, last ? _("Todos resueltos") : _("¡Adentro!"));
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

static void refresh_menu(cc_app_t *a)
{
    int total = 0, first_open = -1;
    for (int i = 0; i < cc_level_count(); i++) {
        total += a->stars[i];
        if (first_open < 0 && a->stars[i] == 0 && unlocked(a, i)) first_open = i;
    }
    for (int i = 0; i < cc_level_count() && i < MAX_LEVELS; i++) {
        lv_obj_t *t = a->tile[i];
        bool open = unlocked(a, i);
        /* The 5x5 levels in walnut, the 4x4 in maple. */
        cc_board_t b;
        bool big = cc_parse(cc_level_get(i)->map, &b) && b.n == 5;
        uint32_t hi = big ? C_WALNUT : C_WOOD, lo = big ? C_WALNUT_LO : C_WOOD_LO;
        lv_obj_set_style_bg_color(t, lv_color_hex(open ? hi : 0x2C2C2E), 0);
        lv_obj_set_style_bg_grad_color(t, lv_color_hex(open ? lo : 0x1C1C1E), 0);
        lv_obj_set_style_border_width(t, i == first_open ? 3 : 0, 0);
        lv_obj_set_style_text_color(a->tile_lbl[i],
                                    open ? lv_color_hex(big ? 0xF4E2C8 : C_INK)
                                         : lv_color_hex(0x5A5A5E), 0);
        lv_image_set_src(a->tile_strip[i], &a->strip[a->stars[i]]);
        if (open) {
            lv_obj_remove_flag(a->tile_strip[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(a->tile_strip[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
    char buf[48];
    snprintf(buf, sizeof(buf), _("Estrellas: %d de %d"), total, 3 * cc_level_count());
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
    cc_app_t *a = lv_event_get_user_data(e);
    start_level(a, a->level);
}

static void cb_undo(lv_event_t *e)
{
    cc_app_t *a = lv_event_get_user_data(e);
    if (a->state != ST_PLAY || a->nhist == 0) {
        return;
    }
    finish_slides(a);
    /* The last move took a piece from the hole of now into the hole of
     * then: it goes back. */
    int was = a->hist[--a->nhist];
    move_piece(a, was, false);
}

static void cb_next(lv_event_t *e)
{
    cc_app_t *a = lv_event_get_user_data(e);
    start_level(a, a->level + 1);
}

static void cb_tile(lv_event_t *e)
{
    cc_app_t *a = lv_event_get_user_data(e);
    int i = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_target_obj(e));
    if (!unlocked(a, i)) {
        aos_hal_beep(300, 40);
        return;
    }
    start_level(a, i);
}

static void cb_gesture(lv_event_t *e)
{
    cc_app_t *a = lv_event_get_user_data(e);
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

static void build_play(cc_app_t *a, lv_obj_t *root)
{
    a->play_page = plain(root);
    lv_obj_set_size(a->play_page, AOS_SCREEN_W, AOS_SCREEN_H);
    lv_obj_add_flag(a->play_page, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(a->play_page, board_event, LV_EVENT_PRESSED, a);
    lv_obj_add_event_cb(a->play_page, board_event, LV_EVENT_PRESSING, a);
    lv_obj_add_event_cb(a->play_page, board_event, LV_EVENT_RELEASED, a);
    lv_obj_add_event_cb(a->play_page, board_event, LV_EVENT_PRESS_LOST, a);

    a->box_cv = lv_canvas_create(a->play_page);
    lv_canvas_set_buffer(a->box_cv, a->box_buf, BOX_W, BOX_W, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_size(a->box_cv, BOX_W, BOX_W);
    lv_obj_set_pos(a->box_cv, BOX_X, BOX_Y);
    lv_image_set_antialias(a->box_cv, false);
    lv_obj_remove_flag(a->box_cv, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(a->box_cv, LV_OBJ_FLAG_SCROLLABLE);

    for (int i = 0; i < CC_MAX_CELLS; i++) {
        a->piece[i] = lv_canvas_create(a->box_cv);
        lv_canvas_set_buffer(a->piece[i], a->piece_buf[i], MAX_S, MAX_S, LV_COLOR_FORMAT_RGB565);
        lv_image_set_antialias(a->piece[i], false);
        lv_obj_remove_flag(a->piece[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(a->piece[i], LV_OBJ_FLAG_HIDDEN);
    }
    a->ball = lv_image_create(a->box_cv);
    lv_obj_remove_flag(a->ball, LV_OBJ_FLAG_CLICKABLE);
    if (a->ball_data) {
        lv_image_set_src(a->ball, &a->ball_dsc);
    }

    lv_obj_t *b = round_btn(a->play_page, LV_SYMBOL_LIST, cb_menu, a);
    lv_obj_set_pos(b, 22, 7);
    a->btn_undo = round_btn(a->play_page, LV_SYMBOL_LEFT, cb_undo, a);
    lv_obj_set_pos(a->btn_undo, AOS_SCREEN_W - 2 * BTN - 30, 7);
    b = round_btn(a->play_page, LV_SYMBOL_REFRESH, cb_restart, a);
    lv_obj_set_pos(b, AOS_SCREEN_W - BTN - 22, 7);

    a->lbl_title = label(a->play_page, aos_font_body, AOS_C_TEXT);
    lv_obj_set_width(a->lbl_title, 186);
    lv_obj_set_style_text_align(a->lbl_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(a->lbl_title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(a->lbl_title, 66, 15);

    /* Below the box, where the touch does not reach: only to be read. */
    a->lbl_moves = label(a->play_page, aos_font_small, AOS_C_DIM);
    lv_obj_set_width(a->lbl_moves, 320);
    lv_obj_set_style_text_align(a->lbl_moves, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(a->lbl_moves, 24, BOX_BOTTOM + 5);

    a->hud_strip = lv_image_create(a->play_page);
    lv_obj_remove_flag(a->hud_strip, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(a->hud_strip, (AOS_SCREEN_W - STRIP_W) / 2, BOX_BOTTOM + 28);
}

static void build_menu(cc_app_t *a, lv_obj_t *root)
{
    a->menu_page = plain(root);
    lv_obj_set_size(a->menu_page, AOS_SCREEN_W, AOS_SCREEN_H);

    lv_obj_t *title = label(a->menu_page, aos_font_title, lv_color_hex(C_WOOD));
    lv_label_set_text(title, _("CAUCE"));
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 18);

    lv_obj_t *sub = label(a->menu_page, aos_font_small, AOS_C_DIM);
    lv_label_set_text(sub, _("la bolita, de la entrada a la salida"));
    lv_obj_align(sub, LV_ALIGN_TOP_MID, 0, 56);

    const int cols = 6, tw = 50, th = 58, gap = 6;
    const int x0 = (AOS_SCREEN_W - (cols * tw + (cols - 1) * gap)) / 2;
    const int y0 = 88;
    for (int i = 0; i < cc_level_count() && i < MAX_LEVELS; i++) {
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

    const int rows = (cc_level_count() + cols - 1) / cols;
    a->lbl_total = label(a->menu_page, aos_font_small, lv_color_hex(C_GOLD));
    lv_obj_align(a->lbl_total, LV_ALIGN_TOP_MID, 0, y0 + rows * (th + gap) + 8);

    lv_obj_t *help = label(a->menu_page, aos_font_small, AOS_C_DIM);
    lv_obj_set_width(help, 300);
    lv_obj_set_style_text_align(help, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(help, LV_LABEL_LONG_MODE_WRAP);
    lv_label_set_text(help, _("Desliza las piezas al hueco hasta unir la canaleta."));
    lv_obj_align(help, LV_ALIGN_TOP_MID, 0, y0 + rows * (th + gap) + 34);
}

static void build_win(cc_app_t *a, lv_obj_t *root)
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
 *   CAUCE_LEVEL=N    opens level N (1-based) straight away
 *   CAUCE_PLAY=k     ... and plays the first k moves of its solution
 *   CAUCE_WIN=1      ... and plays all of it, through the same path a
 *                    finger takes, so the ball rolls
 *   CAUCE_DRAG=p     ... and leaves a piece next to the hole dragged p per
 *                    cent of the way (for a picture of a slide)
 *   CAUCE_ROLL=p     with CAUCE_WIN: freezes the ball p per cent along
 *   CAUCE_ALL=1      every level open
 *   CAUCE_TRACE=1    prints every press and release the board gets
 *
 * With any of them on, no stars are saved: prefs.txt is shared by every
 * simulator on the machine.
 * -------------------------------------------------------------------------- */

static void play_way(cc_app_t *a, char way)
{
    int d;
    switch (way) {
    case 'U': d = CC_N; break;
    case 'R': d = CC_E; break;
    case 'D': d = CC_S; break;
    default:  d = CC_W; break;
    }
    int cell = cc_neighbour(&a->board, a->board.hole, d ^ 2);
    if (cell >= 0) {
        move_piece(a, cell, true);
        finish_slides(a);
        check_solved(a);
    }
}

static void dev_switches(cc_app_t *a)
{
    static const char *const ALL[] = { "CAUCE_LEVEL", "CAUCE_PLAY", "CAUCE_WIN", "CAUCE_DRAG",
                                       "CAUCE_ROLL", "CAUCE_ALL", "CAUCE_TRACE" };
    for (size_t i = 0; i < sizeof ALL / sizeof ALL[0]; i++) {
        if (env_on(ALL[i])) a->no_save = true;
    }
    if (env_on("CAUCE_ALL")) {
        for (int i = 0; i < cc_level_count(); i++) {
            if (!a->stars[i]) a->stars[i] = 1;
        }
        refresh_menu(a);
    }
    const char *lv = getenv("CAUCE_LEVEL");
    if (!(lv && lv[0])) {
        return;
    }
    int idx = atoi(lv) - 1;
    if (idx < 0) idx = 0;
    if (idx >= cc_level_count()) idx = cc_level_count() - 1;
    start_level(a, idx);

    const char *sol = cc_level_get(idx)->sol;
    int k = (int)strlen(sol);
    const char *play = getenv("CAUCE_PLAY");
    if (play && play[0]) {
        k = atoi(play);
    } else if (!env_on("CAUCE_WIN")) {
        k = 0;
    }
    for (int i = 0; i < k && sol[i] && a->state == ST_PLAY; i++) {
        play_way(a, sol[i]);
    }
    const char *roll = getenv("CAUCE_ROLL");
    if (roll && roll[0] && a->state == ST_ROLL) {
        a->roll_d = a->roll_len * (float)atoi(roll) / 100.0f;
        ball_at(a, a->roll_d);
        a->state = ST_WIN;          /* frozen: the timer leaves it alone */
    }
    const char *drag = getenv("CAUCE_DRAG");
    if (drag && drag[0] && a->state == ST_PLAY) {
        for (int d = 0; d < 4; d++) {
            int cell = cc_neighbour(&a->board, a->board.hole, d);
            if (cell >= 0 && a->board.mat[cell] == CC_WOOD) {
                int obj = a->obj_at[cell];
                int off = a->s * atoi(drag) / 100;
                lv_obj_move_foreground(a->piece[obj]);
                lv_obj_move_foreground(a->ball);
                lv_obj_set_pos(a->piece[obj], TRAY_X - BOX_X + cell_x(a, cell) + DXI[d ^ 2] * off,
                               TRAY_Y - BOX_Y + cell_y(a, cell) + DYI[d ^ 2] * off);
                break;
            }
        }
    }
}

/* --------------------------------------------------------------------------
 * Life cycle
 * -------------------------------------------------------------------------- */

static void free_art(cc_app_t *a)
{
    free(a->lut);
    free(a->box_buf);
    for (int i = 0; i < CC_MAX_CELLS; i++) free(a->piece_buf[i]);
    free(a->ball_data);
    for (int n = 0; n < 4; n++) free(a->strip_data[n]);
    for (int k = 0; k < 2; k++) free(a->big_data[k]);
}

static void *cc_create(aos_app_t *self, lv_obj_t *root)
{
    cc_app_t *a = lv_malloc_zeroed(sizeof(cc_app_t));
    if (!a) {
        return NULL;
    }
    a->self = self;

    /* Every buffer in PSRAM: the box (231 KB), 25 pieces (12.8 KB each),
     * the ball, the stars and the sine table. */
    bool ok = true;
    a->lut     = malloc(CC_ART_LUT_BYTES);
    a->box_buf = malloc((size_t)BOX_W * BOX_W * 2);
    ok = a->lut && a->box_buf;
    for (int i = 0; i < CC_MAX_CELLS && ok; i++) {
        a->piece_buf[i] = malloc((size_t)MAX_S * MAX_S * 2);
        ok = a->piece_buf[i] != NULL;
    }
    ok = ok && make_star_art(a);
    if (!ok) {
        free_art(a);
        lv_free(a);
        return NULL;
    }
    cc_art_init(a->lut);
    const uint32_t t0 = now_ms();
    cc_art_box(a->box_buf, BOX_W, BOX_W, FRAME, FRAME, INNER);
    aos_hal_log("cauce", "box painted in %u ms", (unsigned)(now_ms() - t0));
    make_ball(a, INNER / 4);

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

static void cc_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    cc_app_t *a = inst;
    a->closing = true;
    if (a->timer) {
        lv_timer_delete(a->timer);
    }
    /* The objects go first: they point at the buffers freed below. */
    lv_obj_clean(lv_obj_get_parent(a->play_page));
    free_art(a);
    lv_free(a);
}

/* The runtime's tick, five times a second. The touch chip's own gesture is
 * drained here even on the board, where it means nothing: left unread it
 * would come back as a phantom gesture after leaving the app. In the menu a
 * swipe to the right leaves, as everywhere else. */
static void cc_tick(aos_app_t *self, void *inst)
{
    (void)self;
    cc_app_t *a = inst;
    if (aos_ui_take_gesture() == AOS_TOUCH_GESTURE_RIGHT && a->state == ST_MENU) {
        a->want_exit = true;
        timer_on(a);
    }
}

static bool cc_back(aos_app_t *self, void *inst)
{
    (void)self;
    cc_app_t *a = inst;
    if (a->state != ST_MENU) {
        show_menu(a);
        return true;
    }
    return false;
}

/* The icon: three pieces of the box and the hole. The red entry with the
 * ball, a wooden bend, the blue exit with its drop, and the channel running
 * through them. */
static const uint8_t CC_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, -17, -17, 30, 30, 6, AIC_C_LIT(0xC8402E), 255),
    AIC_RECT(AIC_CENTER,  17, -17, 30, 30, 6, AIC_C_LIT(0xE2B47A), 255),
    AIC_RECT(AIC_CENTER,  17,  17, 30, 30, 6, AIC_C_LIT(0x3466BC), 255),
    AIC_RECT(AIC_CENTER,   2, -17, 34, 10, 3, AIC_C_LIT(0x3A2010), 255),
    AIC_RECT(AIC_CENTER,  17,   0, 10, 34, 3, AIC_C_LIT(0x3A2010), 255),
    AIC_RECT(AIC_CENTER,  17,  17, 14, 14, AIC_CIRCLE, AIC_C_LIT(0x080808), 255),
    AIC_RECT(AIC_CENTER, -17, -17, 14, 14, AIC_CIRCLE, AIC_C_LIT(0xDCE0E8), 255),
    AIC_END
};

static bool cc_init(aos_app_t *app)
{
    app->desc.id       = "demo.cauce";
    app->desc.name     = "Cauce";
    app->desc.icon     = "C";
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = 0x6A4022;
    app->desc.color_b  = 0x22120A;
    app->desc.order    = 150;
    app->desc.flags    = AOS_APP_FLAG_NO_SWIPE | AOS_APP_FLAG_FULLSCREEN |
                         AOS_APP_FLAG_LONG_DRAG;
    aos_icon_set_ops(app, CC_ICON, sizeof CC_ICON);

    app->create  = cc_create;
    app->destroy = cc_destroy;
    app->back    = cc_back;
    app->tick    = cc_tick;
    return true;
}

AOS_APP_ENTRY(cc_init);
