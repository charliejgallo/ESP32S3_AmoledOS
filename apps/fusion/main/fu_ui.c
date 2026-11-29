/*
 * AmoledOS - Fusión: the screens, the input and the animation
 *
 * One lv_canvas covers the screen, 1:1, and fu_draw.c paints it: the board
 * with its slots and the HUD's two buttons live in bg, the tiles are sprites
 * placed every frame. LVGL objects go on top only for text (the score, the
 * goal line, a "+8" over a merge) and for the menu and the panels.
 *
 *   y   0..92   HUD: pause (left), the score and the goal line, undo (right)
 *   y  96..432  the board, 336 px for every size
 *
 * Nothing that is tapped ends below y = 390 (the touch window): the HUD's
 * buttons are at the top, and the board is only swiped, from anywhere on the
 * screen.
 *
 * A swipe is decided after 30 px of drag (LVGL's PRESSING) or, for a fast one
 * that the CST816 swallows as its own gesture, by aos_ui_take_gesture(); one
 * touch is one move at most, whichever path sees it first. A swipe given
 * while the last move still animates finishes that one at once and plays.
 *
 * The animation runs on the clock, not on frame counts: 100 ms of slide
 * (ease out), then 150 ms in which the merged tiles bounce and the new one
 * grows; a slow frame makes a step longer, not the move slower.
 */
#include "fu_app.h"
#include "fu_ui.h"

#include "aos_app.h"
#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_theme.h"
#include "aos_ui.h"
#include "lvgl.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define T_SLIDE     100
#define T_POP       150
#define T_BUMP      150
#define T_PLUS      650
#define T_BANNER    1700
#define SWIPE_PX    30
#define FRAME_MS    16

#define HUD_BTN     60
#define BTN_L_X     24
#define BTN_R_X     (FU_SCR_W - 24 - HUD_BTN)
#define BTN_Y       22

#define C_BOARD     0x0B0E1A
#define C_SLOT      0x161B2E
#define C_BTN       0x151A2C
#define C_BTN_DOWN  0x262D48
#define C_ICON      0xC9D2F0
#define C_ICON_OFF  0x3E4560
#define C_DIM       0x8A93B8
#define C_ACCENT    0x2FB8FF
#define C_PANEL     0x0E1120

enum { SCR_MENU, SCR_GAME, SCR_ACH };
enum { PANEL_NONE, PANEL_PAUSE, PANEL_OVER };

typedef struct {
    uint16_t id;
    bool     used, gone, moving;
    uint8_t  exp, exp_after, pop;
    int16_t  x0, y0, x1, y1;        /* the tile's top-left, from and to */
    int16_t  x, y;                  /* where it is now */
    uint16_t scale;
} view_t;

typedef struct {
    aos_app_t *self;
    lv_obj_t  *root, *canvas, *touch;
    uint16_t  *fb, *bg;
    fu_comp_t  comp;
    int        scr, panel;
    fu_geom_t  geo;
    int        art_n, art_theme;

    view_t     v[FU_NVIEWS];
    bool       animating;
    int        phase;               /* 0 sliding, 1 popping */
    uint32_t   t0;
    int        bump_dir;
    uint32_t   bump_t0;
    bool       bumping;
    uint32_t   over_at;             /* when to show the end panel, 0 = no */
    bool       over_by_time;
    bool       new_record;

    /* HUD */
    lv_obj_t  *lb_score, *lb_info, *lb_undo, *btn_pause, *btn_undo;
    lv_obj_t  *lb_plus, *banner, *banner_big, *banner_small;
    uint32_t   plus_t0, banner_t0;
    char       toast[96];               /* an achievement, waiting for the banner */
    int16_t    plus_y;
    bool       undo_on_drawn;
    int        undo_badge_drawn;
    char       info_txt[64], score_txt[24], undo_txt[8];
    uint32_t   info_color;

    /* menu */
    lv_obj_t  *menu, *chip_n[3], *lb_mode, *lb_desc, *lb_rec, *btn_play, *btn_resume, *btn_new;
    lv_obj_t  *btn_theme, *lb_theme, *btn_snd, *lb_snd;
    fu_sprite_t title[8];
    int        ntitle;
    bool       saved;

    lv_obj_t  *panel_obj, *ach;

    /* input */
    bool       pressed, touch_used;
    lv_point_t p0;
    uint32_t   release_ms;

    lv_timer_t *timer;
    bool       hidden, closing, want_exit, want_menu;
    uint32_t   last_ms;
    int32_t    last_sec;

    /* measured: frames and pixels while something moves */
    uint32_t   fps_t0, fps_ms;
    int        fps_n;
    uint32_t   fps_px;
} ui_t;

static ui_t *U;
static int s_slow = 1;
static bool s_auto;

static void build_menu(void);
static void build_game(void);
static void go_menu(void);
static void panel_close(void);
static void hud_refresh(void);
static void menu_refresh(void);

/* ------------------------------------------------------------------ helpers */

static uint32_t now_ms(void)
{
    return (uint32_t)aos_hal_uptime_ms();
}

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *f, uint32_t color, const char *txt)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, txt);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

/* A fixed box with the text centred in it: a label that changes length does
 * not move (lv_obj_align_to is not recomputed). */
static lv_obj_t *label_box(lv_obj_t *parent, const lv_font_t *f, uint32_t color, int x, int y, int w)
{
    lv_obj_t *l = label(parent, f, color, "");
    lv_obj_set_width(l, w);
    lv_obj_set_pos(l, x, y);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    return l;
}

static lv_obj_t *button(lv_obj_t *parent, const char *txt, int x, int y, int w, int h, uint32_t bg,
                        lv_event_cb_t cb, intptr_t arg, lv_obj_t **lbl_out)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, h / 2 < 22 ? h / 2 : 22, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x3A4366), LV_STATE_PRESSED);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *l = label(b, aos_font_body, 0xFFFFFF, txt);
    lv_obj_set_width(l, w - 12);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_center(l);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, (void *)arg);
    if (lbl_out) *lbl_out = l;
    return b;
}

static void set_text(lv_obj_t *l, char *cache, size_t cap, const char *txt)
{
    /* LVGL does not compare: the same text invalidates again */
    if (!l || strcmp(cache, txt) == 0) return;
    snprintf(cache, cap, "%s", txt);
    lv_label_set_text(l, txt);
}

static void fmt_num(char *out, size_t len, uint32_t v)
{
    /* groups of three with a no-break space, which the fonts have */
    char raw[16];
    snprintf(raw, sizeof raw, "%lu", (unsigned long)v);
    int n = (int)strlen(raw), o = 0;
    for (int i = 0; i < n && o < (int)len - 3; i++) {
        if (i > 0 && (n - i) % 3 == 0) {
            out[o++] = (char)0xC2;
            out[o++] = (char)0xA0;
        }
        out[o++] = raw[i];
    }
    out[o] = 0;
}

static const char *mode_name(int m)
{
    static const char *const N[FU_MODES] = { N_("Clásico"), N_("Contra reloj"), N_("Bloques") };
    return _(N[m >= 0 && m < FU_MODES ? m : 0]);
}

static const char *mode_desc(int m)
{
    static const char *const D[FU_MODES] = {
        N_("Juntá fichas iguales hasta la meta. Cada meta da otra más alta y un deshacer más."),
        N_("Dos minutos para sumar lo que puedas. Cada meta da 20 segundos; deshacer cuesta 10."),
        N_("Piedras que no se mueven y cortan las filas. Las fichas frenan contra ellas."),
    };
    return _(D[m >= 0 && m < FU_MODES ? m : 0]);
}

/* -------------------------------------------------------------- the canvas */

static void flush_rects(const fu_rect_t *r, int n)
{
    lv_area_t c;
    lv_obj_get_coords(U->canvas, &c);
    for (int i = 0; i < n; i++) {
        lv_area_t a = { c.x1 + r[i].x0, c.y1 + r[i].y0, c.x1 + r[i].x1 - 1, c.y1 + r[i].y1 - 1 };
        lv_obj_invalidate_area(U->canvas, &a);
        if (U->animating || U->bumping) U->fps_px += (uint32_t)((r[i].x1 - r[i].x0) * (r[i].y1 - r[i].y0));
    }
}

static void mark(int x, int y, int w, int h)
{
    fu_rect_t r = { (int16_t)x, (int16_t)y, (int16_t)(x + w), (int16_t)(y + h) };
    fu_comp_mark(&U->comp, r);
}

static void cell_xy(int r, int c, int *x, int *y)
{
    *x = FU_BX + U->geo.ox + c * (U->geo.S + U->geo.gap);
    *y = FU_BY + U->geo.ox + r * (U->geo.S + U->geo.gap);
}

static bool undo_possible(void);

/* The HUD's buttons, in bg. 'down' lights the one under the finger. */
static void paint_btn_pause(bool down)
{
    fu_fill(U->bg, BTN_L_X, BTN_Y, HUD_BTN, HUD_BTN, 0);
    fu_rrect(U->bg, BTN_L_X, BTN_Y, HUD_BTN, HUD_BTN, 18, down ? C_BTN_DOWN : C_BTN, 255);
    fu_icon_pause(U->bg, BTN_L_X + HUD_BTN / 2, BTN_Y + HUD_BTN / 2, 28, C_ICON);
    mark(BTN_L_X, BTN_Y, HUD_BTN, HUD_BTN);
}

static void paint_btn_undo(bool down)
{
    bool on = undo_possible();
    fu_fill(U->bg, BTN_R_X, BTN_Y, HUD_BTN + 8, HUD_BTN + 8, 0);
    fu_rrect(U->bg, BTN_R_X, BTN_Y, HUD_BTN, HUD_BTN, 18, down && on ? C_BTN_DOWN : C_BTN, 255);
    fu_icon_undo(U->bg, BTN_R_X + HUD_BTN / 2 - 2, BTN_Y + HUD_BTN / 2, 30, on ? C_ICON : C_ICON_OFF);
    /* the badge with what is left, but not in the timed mode (it costs time) */
    int badge = fu_G.mode == FU_MODE_TIME ? -1 : fu_G.undo_left;
    if (badge > 0)
        fu_rrect(U->bg, BTN_R_X + HUD_BTN - 16, BTN_Y + HUD_BTN - 16, 24, 24, 12, C_ACCENT, 255);
    U->undo_on_drawn = on;
    U->undo_badge_drawn = badge;
    mark(BTN_R_X, BTN_Y, HUD_BTN + 8, HUD_BTN + 8);
}

static void paint_board(void)
{
    fu_fill(U->bg, 0, 0, FU_SCR_W, FU_SCR_H, 0);
    bool neon = fu_P.theme == FU_TH_NEON;
    fu_rrect(U->bg, FU_BX, FU_BY, FU_BS, FU_BS, 24, neon ? 0x070913 : C_BOARD, 255);
    int n = fu_G.n, S = U->geo.S;
    for (int r = 0; r < n; r++)
        for (int c = 0; c < n; c++) {
            int x, y;
            cell_xy(r, c, &x, &y);
            if (neon) fu_rring(U->bg, x, y, S, S, S * 16 / 100, 2, 0x1C2346, 255);
            else fu_rrect(U->bg, x, y, S, S, S * 19 / 100, C_SLOT, 255);
        }
    paint_btn_pause(false);
    paint_btn_undo(false);
    U->comp.all = true;
}

static void paint_menu_bg(void)
{
    fu_fill(U->bg, 0, 0, FU_SCR_W, FU_SCR_H, 0);
    int k = U->ntitle;
    if (k > 0) {
        int side = U->title[0].w;
        int step = side + 2;
        int x = (FU_SCR_W - (k * step - 2)) / 2;
        fu_rect_t all = { 0, 0, FU_SCR_W, FU_SCR_H };
        for (int i = 0; i < k; i++)
            fu_blit(U->bg, &U->title[i], x + i * step, 26 + (i % 2) * 4, 256, all);
    }
    U->comp.all = true;
}

/* --------------------------------------------------------------- views */

static view_t *view_by_id(uint16_t id)
{
    for (int i = 0; i < FU_NVIEWS; i++)
        if (U->v[i].used && U->v[i].id == id) return &U->v[i];
    return NULL;
}

static view_t *view_alloc(uint16_t id, uint8_t exp, int r, int c)
{
    for (int i = 0; i < FU_NVIEWS; i++) {
        view_t *v = &U->v[i];
        if (v->used) continue;
        memset(v, 0, sizeof *v);
        v->used = true;
        v->id = id;
        v->exp = v->exp_after = exp;
        int x, y;
        cell_xy(r, c, &x, &y);
        v->x0 = v->x1 = v->x = (int16_t)x;
        v->y0 = v->y1 = v->y = (int16_t)y;
        v->scale = 256;
        return v;
    }
    return NULL;
}

static void views_sync(void)
{
    U->animating = false;
    U->bumping = false;
    memset(U->v, 0, sizeof U->v);
    if (!fu_G.active) return;
    for (int r = 0; r < fu_G.n; r++)
        for (int c = 0; c < fu_G.n; c++)
            if (fu_G.g.v[r][c]) view_alloc(fu_G.g.id[r][c], fu_G.g.v[r][c], r, c);
}

/* lroundf is not in the firmware's table */
static int iround(float f)
{
    return f < 0 ? -(int)(0.5f - f) : (int)(f + 0.5f);
}

static float ease_out(float p)
{
    float q = 1 - p;
    return 1 - q * q * q;
}

static float ease_back(float p)
{
    const float c1 = 1.9f, c3 = c1 + 1;
    float q = p - 1;
    return 1 + c3 * q * q * q + c1 * q * q;
}

/* The end of the slide: the swallowed tiles go, the merged ones change. */
static void slide_end(void)
{
    for (int i = 0; i < FU_NVIEWS; i++) {
        view_t *v = &U->v[i];
        if (!v->used) continue;
        if (v->moving) {
            v->x = v->x0 = v->x1;
            v->y = v->y0 = v->y1;
            v->moving = false;
        }
        if (v->gone) {
            v->used = false;
            continue;
        }
        v->exp = v->exp_after;
        if (v->pop == FU_POP_SPAWN) v->scale = 0;
    }
}

static void pop_end(void)
{
    for (int i = 0; i < FU_NVIEWS; i++) {
        view_t *v = &U->v[i];
        if (!v->used) continue;
        v->scale = 256;
        v->pop = FU_POP_NONE;
    }
    U->animating = false;
}

static void anim_finish(void)
{
    U->bumping = false;
    if (!U->animating) return;
    if (U->phase == 0) slide_end();
    pop_end();
}

static void anim_step(uint32_t now)
{
    if (!U->animating) return;
    uint32_t e = now - U->t0;
    if (U->phase == 0) {
        float p = (float)e / (float)(T_SLIDE * s_slow);
        if (p >= 1) {
            slide_end();
            U->phase = 1;
            U->t0 = now;
            return;
        }
        float k = ease_out(p);
        for (int i = 0; i < FU_NVIEWS; i++) {
            view_t *v = &U->v[i];
            if (!v->used || !v->moving) continue;
            v->x = (int16_t)(v->x0 + iround((float)(v->x1 - v->x0) * k));
            v->y = (int16_t)(v->y0 + iround((float)(v->y1 - v->y0) * k));
        }
        return;
    }
    float p = (float)e / (float)(T_POP * s_slow);
    if (p >= 1) {
        pop_end();
        return;
    }
    for (int i = 0; i < FU_NVIEWS; i++) {
        view_t *v = &U->v[i];
        if (!v->used || v->pop == FU_POP_NONE) continue;
        float s = v->pop == FU_POP_MERGE ? 1 + 0.16f * sinf(3.14159f * p) : ease_back(p);
        if (s < 0) s = 0;
        v->scale = (uint16_t)(s * 256);
    }
}

/* What the compositor draws this frame. */
static void views_to_vis(uint32_t now)
{
    memset(U->comp.now, 0, sizeof U->comp.now);
    if (U->scr != SCR_GAME) return;
    int ox = 0, oy = 0;
    if (U->bumping) {
        float p = (float)(now - U->bump_t0) / (float)(T_BUMP * s_slow);
        if (p >= 1) {
            U->bumping = false;
        } else {
            int d = (int)(sinf(3.14159f * p) * 7.0f);
            switch (U->bump_dir) {
            case FU_UP:    oy = -d; break;
            case FU_DOWN:  oy = d;  break;
            case FU_LEFT:  ox = -d; break;
            default:       ox = d;  break;
            }
        }
    }
    for (int i = 0; i < FU_NVIEWS; i++) {
        const view_t *v = &U->v[i];
        fu_vis_t *o = &U->comp.now[i];
        if (!v->used || v->scale == 0) continue;
        o->spr = fu_art_tile(v->exp);
        if (!o->spr) continue;
        o->on = true;
        o->x = (int16_t)(v->x + (v->exp == FU_BLOCK ? 0 : ox));
        o->y = (int16_t)(v->y + (v->exp == FU_BLOCK ? 0 : oy));
        o->scale = v->scale;
        o->layer = v->pop != FU_POP_NONE ? 2 : (v->moving ? 1 : 0);
    }
}

/* ------------------------------------------------------------------- game */

static void ach_unlock(int i)
{
    if (fu_P.ach & (1u << i)) return;
    fu_P.ach |= 1u << i;
    fu_prefs_save();
    char msg[96];
    snprintf(msg, sizeof msg, _("Logro: %s"), _(fu_ach_title(i)));
    /* over the goal's banner it would cover it: after it */
    if (U->banner && !lv_obj_has_flag(U->banner, LV_OBJ_FLAG_HIDDEN)) snprintf(U->toast, sizeof U->toast, "%s", msg);
    else aos_ui_toast(msg, 2200);
}

static void banner_show(const char *big, const char *small)
{
    if (!U->banner) return;
    lv_label_set_text(U->banner_big, big);
    lv_label_set_text(U->banner_small, small ? small : "");
    lv_obj_set_style_opa(U->banner, LV_OPA_COVER, 0);
    lv_obj_remove_flag(U->banner, LV_OBJ_FLAG_HIDDEN);
    U->banner_t0 = now_ms();
}

static void plus_show(uint32_t pts, int r, int c)
{
    if (!U->lb_plus || !pts) return;
    char t[16];
    snprintf(t, sizeof t, "+%lu", (unsigned long)pts);
    lv_label_set_text(U->lb_plus, t);
    int x, y;
    cell_xy(r, c, &x, &y);
    lv_obj_set_pos(U->lb_plus, x + U->geo.S / 2 - 60, y - 6);
    U->plus_y = (int16_t)(y - 6);
    lv_obj_set_style_opa(U->lb_plus, LV_OPA_COVER, 0);
    lv_obj_remove_flag(U->lb_plus, LV_OBJ_FLAG_HIDDEN);
    U->plus_t0 = now_ms();
}

static void snapshot_push(const fu_grid_t *before)
{
    if (fu_G.nundo == FU_UNDO_DEPTH) {
        memmove(&fu_G.undo[0], &fu_G.undo[1], sizeof(fu_snap_t) * (FU_UNDO_DEPTH - 1));
        fu_G.nundo--;
    }
    fu_snap_t *s = &fu_G.undo[fu_G.nundo++];
    s->g = *before;
    s->score = fu_G.score;
    s->moves = fu_G.moves;
}

static bool undo_possible(void)
{
    if (!fu_G.active || fu_G.over || !fu_G.nundo) return false;
    if (fu_G.mode == FU_MODE_TIME) return fu_G.time_ms > 10000;
    return fu_G.undo_left > 0;
}

static void do_undo(void)
{
    if (U->scr != SCR_GAME || U->panel != PANEL_NONE) return;
    if (!undo_possible()) {
        fu_snd_play(FU_S_DENY, 0);
        return;
    }
    anim_finish();
    fu_snap_t *s = &fu_G.undo[--fu_G.nundo];
    fu_G.g = s->g;
    fu_G.score = s->score;
    fu_G.moves = s->moves;
    if (fu_G.mode == FU_MODE_TIME) fu_G.time_ms -= 10000;
    else fu_G.undo_left--;
    fu_G.used_undo = true;
    views_sync();
    fu_snd_play(FU_S_UNDO, 0);
    hud_refresh();
}

static void game_end(bool by_time)
{
    fu_G.over = true;
    U->over_by_time = by_time;
    uint8_t top = (uint8_t)fu_core_top(&fu_G.g, fu_G.n);
    U->new_record = fu_record_offer(fu_G.n, fu_G.mode, fu_G.score, top) && fu_G.score > 0;
    fu_game_forget();
    U->saved = false;
    U->over_at = now_ms() + 700;
    fu_snd_play(U->new_record ? FU_S_RECORD : FU_S_OVER, 0);
}

static void goal_reached(void)
{
    char big[48], small[96], v[12];
    fu_value_text(fu_G.goal, 4, v, sizeof v);
    snprintf(big, sizeof big, _("¡Meta %s!"), v);
    bool clean = !fu_G.used_undo;
    fu_G.used_undo = false;
    fu_G.level++;
    if (fu_G.goal < FU_EXP_MAX) fu_G.goal++;
    fu_value_text(fu_G.goal, 4, v, sizeof v);
    if (fu_G.mode == FU_MODE_TIME) {
        fu_G.time_ms += 20000;
        snprintf(small, sizeof small, _("+20 segundos. Ahora, %s."), v);
    } else {
        if (fu_G.undo_left < FU_UNDO_MAX) fu_G.undo_left++;
        snprintf(small, sizeof small, _("Ahora, %s. Un deshacer más."), v);
    }
    banner_show(big, small);
    fu_snd_play(FU_S_GOAL, 0);
    if (clean) ach_unlock(FU_ACH_CLEAN);
}

static void check_achievements(const fu_move_t *m, int top)
{
    if (top >= 7) ach_unlock(FU_ACH_128);
    if (top >= 9) ach_unlock(FU_ACH_512);
    if (top >= 10) ach_unlock(FU_ACH_1024);
    if (top >= 11) ach_unlock(FU_ACH_2048);
    if (fu_G.n == 3 && top >= 8) ach_unlock(FU_ACH_POCKET);
    if (m->nmerges >= 3) ach_unlock(FU_ACH_TRIPLE);
    if (fu_G.mode == FU_MODE_TIME && fu_G.score >= 3000) ach_unlock(FU_ACH_CLOCK);
    if (fu_G.mode == FU_MODE_BLOCKS && top >= 9) ach_unlock(FU_ACH_STONES);
    if (fu_G.moves >= 500) ach_unlock(FU_ACH_MARATHON);
}

static void do_move(int dir)
{
    if (U->scr != SCR_GAME || U->panel != PANEL_NONE || !fu_G.active || fu_G.over) return;
    if (fu_G.mode == FU_MODE_TIME && fu_G.time_ms <= 0) return;
    anim_finish();

    fu_grid_t before = fu_G.g;
    fu_move_t m;
    if (!fu_core_move(&fu_G.g, fu_G.n, dir, &m)) {
        /* nothing goes that way: the tiles lean and come back */
        U->bumping = true;
        U->bump_dir = dir;
        U->bump_t0 = now_ms();
        fu_snd_play(FU_S_DENY, 0);
        return;
    }
    snapshot_push(&before);
    fu_G.moves++;
    fu_G.score += m.points;

    for (int i = 0; i < m.nslides; i++) {
        view_t *v = view_by_id(m.slide[i].id);
        if (!v) continue;
        int x, y;
        cell_xy(m.slide[i].r1, m.slide[i].c1, &x, &y);
        v->x1 = (int16_t)x;
        v->y1 = (int16_t)y;
        v->moving = true;
        v->gone = m.slide[i].gone;
    }
    int big = -1;
    for (int i = 0; i < m.nmerges; i++) {
        view_t *v = view_by_id(m.merge[i].id);
        if (!v) continue;
        v->exp_after = m.merge[i].exp;
        v->pop = FU_POP_MERGE;
        if (big < 0 || m.merge[i].exp > m.merge[big].exp) big = i;
    }
    int sr, sc;
    if (fu_core_spawn(&fu_G.g, fu_G.n, &sr, &sc)) {
        view_t *v = view_alloc(fu_G.g.id[sr][sc], fu_G.g.v[sr][sc], sr, sc);
        if (v) {
            v->pop = FU_POP_SPAWN;
            v->scale = 0;           /* unseen until the slide ends */
        }
    }
    U->animating = true;
    U->phase = 0;
    U->t0 = now_ms();

    if (m.nmerges) fu_snd_play(FU_S_MERGE, m.top);
    else fu_snd_play(FU_S_SLIDE, 0);
    if (big >= 0) plus_show(m.points, m.merge[big].r, m.merge[big].c);

    int top = fu_core_top(&fu_G.g, fu_G.n);
    if (top >= fu_G.goal) goal_reached();
    check_achievements(&m, top);
    if (!fu_core_can_move(&fu_G.g, fu_G.n)) game_end(false);
    hud_refresh();
}

static void prerender(void)
{
    /* the first values now, so the first merges do not stutter */
    for (uint8_t e = 1; e <= 6; e++) fu_art_tile(e);
    if (fu_G.mode == FU_MODE_BLOCKS) fu_art_tile(FU_BLOCK);
}

static void game_start(bool resume)
{
    if (!resume || !fu_game_load()) {
        fu_game_new(fu_P.n, fu_P.mode, now_ms() * 2654435761u ^ (uint32_t)lv_tick_get() * 40503u);
        fu_P.themes_used |= (uint8_t)(1u << fu_P.theme);
        fu_prefs_save();
        if ((fu_P.themes_used & 3) == 3) ach_unlock(FU_ACH_THEMES);
    }
    U->scr = SCR_GAME;
    U->panel = PANEL_NONE;
    U->over_at = 0;
    build_game();
}

/* -------------------------------------------------------------------- HUD */

static void hud_refresh(void)
{
    if (U->scr != SCR_GAME || !U->lb_score) return;
    char t[64], v[12];
    fmt_num(t, sizeof t, fu_G.score);
    set_text(U->lb_score, U->score_txt, sizeof U->score_txt, t);

    fu_value_text(fu_G.goal, 4, v, sizeof v);
    uint32_t col = fu_goal_rgb(fu_G.goal);
    if (fu_G.mode == FU_MODE_TIME) {
        int32_t s = fu_G.time_ms > 0 ? (fu_G.time_ms + 999) / 1000 : 0;
        char clock[16];
        /* the clock's line in white, red for the last ten seconds (no
         * recolouring: the audit measures its # marks as text) */
        snprintf(clock, sizeof clock, "%ld:%02ld", (long)(s / 60), (long)(s % 60));
        snprintf(t, sizeof t, _("%s · meta %s"), clock, v);
        col = s <= 10 ? 0xFF5A5A : 0xFFFFFF;
        U->last_sec = s;
    } else {
        snprintf(t, sizeof t, _("Meta %s"), v);
    }
    set_text(U->lb_info, U->info_txt, sizeof U->info_txt, t);
    if (col != U->info_color) {
        U->info_color = col;
        lv_obj_set_style_text_color(U->lb_info, lv_color_hex(col), 0);
    }

    int badge = fu_G.mode == FU_MODE_TIME ? -1 : fu_G.undo_left;
    if (undo_possible() != U->undo_on_drawn || badge != U->undo_badge_drawn) paint_btn_undo(false);
    snprintf(t, sizeof t, "%d", badge > 0 ? badge : 0);
    set_text(U->lb_undo, U->undo_txt, sizeof U->undo_txt, badge > 0 ? t : "");
}

/* ------------------------------------------------------------------ input */

static void move_from_drag(int dx, int dy)
{
    int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    if (ax < SWIPE_PX && ay < SWIPE_PX) return;
    U->touch_used = true;
    do_move(ax > ay ? (dx > 0 ? FU_RIGHT : FU_LEFT) : (dy > 0 ? FU_DOWN : FU_UP));
}

static void touch_cb(lv_event_t *e)
{
    if (!U || U->closing) return;
    lv_indev_t *indev = lv_indev_active();
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        U->pressed = true;
        U->touch_used = false;
        U->p0 = p;
        return;
    }
    if (!U->pressed) return;
    if (code == LV_EVENT_PRESSING) {
        if (!U->touch_used) move_from_drag(p.x - U->p0.x, p.y - U->p0.y);
        return;
    }
    /* released, or lost */
    U->pressed = false;
    U->release_ms = now_ms();
    if (!U->touch_used && code == LV_EVENT_RELEASED) move_from_drag(p.x - U->p0.x, p.y - U->p0.y);
}

/* The chip's own swipe: on the board a fast one never reaches LVGL. One
 * touch makes one move, whichever of the two paths sees it first. */
static void take_gesture(void)
{
    int g = aos_ui_take_gesture();
    if (g == AOS_TOUCH_GESTURE_NONE) return;
    uint32_t now = now_ms();
    if (U->touch_used && (U->pressed || now - U->release_ms < 500)) return;
    if (U->scr == SCR_MENU) {
        if (g == AOS_TOUCH_GESTURE_RIGHT) U->want_exit = true;
        return;
    }
    if (U->scr == SCR_ACH) {
        if (g == AOS_TOUCH_GESTURE_RIGHT) go_menu();
        return;
    }
    U->touch_used = true;
    if (!U->pressed) U->release_ms = now;
    switch (g) {
    case AOS_TOUCH_GESTURE_UP:    do_move(FU_UP);    break;
    case AOS_TOUCH_GESTURE_DOWN:  do_move(FU_DOWN);  break;
    case AOS_TOUCH_GESTURE_LEFT:  do_move(FU_LEFT);  break;
    case AOS_TOUCH_GESTURE_RIGHT: do_move(FU_RIGHT); break;
    default: break;
    }
}

/* LVGL's own gesture on the root, for the screens without a board: a swipe
 * right leaves (the menu) or goes back (the achievements). */
static void gesture_cb(lv_event_t *e)
{
    (void)e;
    if (!U || U->closing || U->scr == SCR_GAME) return;
    lv_indev_t *indev = lv_indev_active();
    if (!indev || lv_indev_get_gesture_dir(indev) != LV_DIR_RIGHT) return;
    if (U->scr == SCR_MENU) U->want_exit = true;
    else go_menu();
}

static void hud_btn_cb(lv_event_t *e)
{
    if (!U || U->closing || U->scr != SCR_GAME) return;
    bool undo = lv_event_get_target(e) == U->btn_undo;
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        if (undo) paint_btn_undo(true);
        else paint_btn_pause(true);
        return;
    }
    if (undo) paint_btn_undo(false);
    else paint_btn_pause(false);
    if (code != LV_EVENT_CLICKED) return;
    if (undo) do_undo();
    else if (U->panel == PANEL_NONE) {
        fu_snd_play(FU_S_TAP, 0);
        fu_ui_pause();
    }
}

/* ----------------------------------------------------------------- panels */

static lv_obj_t *panel_open(int kind, const char *title, int y, int h)
{
    panel_close();
    anim_finish();
    U->panel = kind;
    lv_obj_t *p = lv_obj_create(U->root);
    lv_obj_remove_style_all(p);
    lv_obj_set_size(p, 316, h);
    lv_obj_set_pos(p, (FU_SCR_W - 316) / 2, y);
    lv_obj_set_style_bg_color(p, lv_color_hex(C_PANEL), 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(p, 24, 0);
    lv_obj_set_style_border_width(p, 1, 0);
    lv_obj_set_style_border_color(p, lv_color_hex(0x2A3152), 0);
    lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *t = label_box(p, aos_font_title, 0xFFFFFF, 10, 18, 296);
    lv_label_set_text(t, title);
    U->panel_obj = p;
    return p;
}

static void panel_close(void)
{
    if (U->panel_obj) lv_obj_delete(U->panel_obj);
    U->panel_obj = NULL;
    U->panel = PANEL_NONE;
}

static void cb_resume(lv_event_t *e)
{
    (void)e;
    fu_snd_play(FU_S_TAP, 0);
    panel_close();
}

static void cb_restart(lv_event_t *e)
{
    (void)e;
    fu_snd_play(FU_S_TAP, 0);
    panel_close();
    fu_game_forget();
    game_start(false);
}

static void cb_to_menu(lv_event_t *e)
{
    (void)e;
    fu_snd_play(FU_S_TAP, 0);
    go_menu();
}

void fu_ui_pause(void)
{
    if (!U || U->scr != SCR_GAME || fu_G.over) return;
    char sub[64];
    lv_obj_t *p = panel_open(PANEL_PAUSE, _("Pausa"), 104, 274);
    snprintf(sub, sizeof sub, "%s · %d\xC3\x97%d", mode_name(fu_G.mode), fu_G.n, fu_G.n);
    lv_obj_t *s = label_box(p, aos_font_small, C_DIM, 10, 58, 296);
    lv_label_set_text(s, sub);
    button(p, _("Seguir"), 28, 92, 260, 52, 0x1D5FD6, cb_resume, 0, NULL);
    button(p, _("Empezar de nuevo"), 28, 152, 260, 52, 0x232A44, cb_restart, 0, NULL);
    button(p, _("Menú"), 28, 212, 260, 48, 0x232A44, cb_to_menu, 0, NULL);
}

static void panel_over(void)
{
    char t[96], v[16];
    lv_obj_t *p = panel_open(PANEL_OVER, U->over_by_time ? _("¡Tiempo!") : _("Sin movimientos"), 104, 280);
    lv_obj_t *sc = label_box(p, &aos_montserrat_36, 0xFFFFFF, 10, 62, 296);
    fmt_num(t, sizeof t, fu_G.score);
    lv_label_set_text(sc, t);

    lv_obj_t *rec = label_box(p, aos_font_body, U->new_record ? 0xFFD23F : C_DIM, 10, 112, 296);
    if (U->new_record) {
        lv_label_set_text(rec, _("¡Récord nuevo!"));
    } else {
        char n[24];
        fmt_num(n, sizeof n, fu_record(fu_G.n, fu_G.mode));
        snprintf(t, sizeof t, _("Récord: %s"), n);
        lv_label_set_text(rec, t);
    }
    int top = fu_core_top(&fu_G.g, fu_G.n);
    fu_value_text((uint8_t)top, 4, v, sizeof v);
    lv_obj_t *tl = label_box(p, aos_font_small, fu_goal_rgb((uint8_t)top), 10, 146, 296);
    snprintf(t, sizeof t, _("Ficha mayor: %s"), v);
    lv_label_set_text(tl, t);

    button(p, _("Otra vez"), 24, 196, 130, 56, 0x1D5FD6, cb_restart, 0, NULL);
    button(p, _("Menú"), 162, 196, 130, 56, 0x232A44, cb_to_menu, 0, NULL);
}

/* ------------------------------------------------------------ achievements */

static void cb_ach_back(lv_event_t *e)
{
    (void)e;
    go_menu();
}

/* On the list LVGL keeps the drag for the scroll and gives no gesture: a
 * swipe right is measured here, from the press to the release. */
static void ach_swipe_cb(lv_event_t *e)
{
    if (!U || U->closing || U->scr != SCR_ACH) return;
    lv_indev_t *indev = lv_indev_active();
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    if (lv_event_get_code(e) == LV_EVENT_PRESSED) {
        U->p0 = p;
        return;
    }
    int dx = p.x - U->p0.x, dy = p.y - U->p0.y;
    if (dx > 60 && (dy < 0 ? -dy : dy) < dx / 2) U->want_menu = true;
}

static void build_ach(void)
{
    lv_obj_t *a = lv_obj_create(U->root);
    lv_obj_remove_style_all(a);
    lv_obj_set_size(a, FU_SCR_W, FU_SCR_H);
    lv_obj_set_style_bg_color(a, lv_color_hex(0), 0);
    lv_obj_set_style_bg_opa(a, LV_OPA_COVER, 0);
    lv_obj_remove_flag(a, LV_OBJ_FLAG_SCROLLABLE);
    U->ach = a;

    button(a, LV_SYMBOL_LEFT, 24, 22, 56, 56, C_BTN, cb_ach_back, 0, NULL);
    int got = 0;
    for (int i = 0; i < FU_ACHS; i++)
        if (fu_P.ach & (1u << i)) got++;
    char t[48];
    snprintf(t, sizeof t, _("Logros %d/%d"), got, FU_ACHS);
    lv_obj_t *tt = label_box(a, aos_font_title, 0xFFFFFF, 84, 34, 264);
    lv_label_set_text(tt, t);

    lv_obj_t *list = lv_obj_create(a);
    lv_obj_remove_style_all(list);
    lv_obj_set_pos(list, 20, 92);
    lv_obj_set_size(list, FU_SCR_W - 40, FU_SCR_H - 92);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(list, 8, 0);
    lv_obj_set_style_pad_bottom(list, 60, 0);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_remove_flag(list, LV_OBJ_FLAG_SCROLL_CHAIN_HOR);
    lv_obj_add_event_cb(list, ach_swipe_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(list, ach_swipe_cb, LV_EVENT_RELEASED, NULL);
    for (int i = 0; i < FU_ACHS; i++) {
        bool on = (fu_P.ach & (1u << i)) != 0;
        lv_obj_t *row = lv_obj_create(list);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, FU_SCR_W - 40, LV_SIZE_CONTENT);
        lv_obj_set_style_bg_color(row, lv_color_hex(on ? 0x13203A : 0x0E1120), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(row, 16, 0);
        lv_obj_set_style_pad_all(row, 12, 0);
        lv_obj_set_style_pad_left(row, 52, 0);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_COLUMN);
        lv_obj_t *mk = label(row, aos_font_body, on ? 0x3BE07A : 0x3A4160, on ? LV_SYMBOL_OK : LV_SYMBOL_MINUS);
        lv_obj_add_flag(mk, LV_OBJ_FLAG_IGNORE_LAYOUT);
        lv_obj_align(mk, LV_ALIGN_LEFT_MID, -36, 0);
        lv_obj_t *ti = label(row, aos_font_body, on ? 0xFFFFFF : 0xA0A8C8, _(fu_ach_title(i)));
        lv_obj_set_width(ti, FU_SCR_W - 40 - 64);
        lv_label_set_long_mode(ti, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_t *tx = label(row, aos_font_small, C_DIM, _(fu_ach_text(i)));
        lv_obj_set_width(tx, FU_SCR_W - 40 - 64);
        lv_label_set_long_mode(tx, LV_LABEL_LONG_MODE_WRAP);
    }
}

/* ------------------------------------------------------------------- menu */

static void cb_size(lv_event_t *e)
{
    fu_P.n = (uint8_t)(intptr_t)lv_event_get_user_data(e);
    fu_prefs_save();
    fu_snd_play(FU_S_TAP, 0);
    menu_refresh();
}

static void cb_mode(lv_event_t *e)
{
    int d = (int)(intptr_t)lv_event_get_user_data(e);
    fu_P.mode = (uint8_t)((fu_P.mode + FU_MODES + d) % FU_MODES);
    fu_prefs_save();
    fu_snd_play(FU_S_TAP, 0);
    menu_refresh();
}

static void cb_play(lv_event_t *e)
{
    (void)e;
    fu_snd_play(FU_S_TAP, 0);
    fu_game_forget();
    game_start(false);
}

static void cb_resume_saved(lv_event_t *e)
{
    (void)e;
    fu_snd_play(FU_S_TAP, 0);
    game_start(true);
}

static void cb_theme(lv_event_t *e)
{
    (void)e;
    fu_P.theme = (uint8_t)((fu_P.theme + 1) % FU_THEMES);
    fu_prefs_save();
    fu_snd_play(FU_S_TAP, 0);
    menu_refresh();
}

static void cb_sound(lv_event_t *e)
{
    (void)e;
    fu_P.sound = !fu_P.sound;
    fu_prefs_save();
    fu_snd_enable(fu_P.sound);
    fu_snd_play(FU_S_TAP, 0);
    menu_refresh();
}

static void cb_ach(lv_event_t *e)
{
    (void)e;
    fu_snd_play(FU_S_TAP, 0);
    if (U->menu) lv_obj_delete(U->menu);
    U->menu = NULL;
    U->scr = SCR_ACH;
    build_ach();
}

static void menu_refresh(void)
{
    if (!U->menu) return;
    for (int i = 0; i < 3; i++) {
        bool on = fu_P.n == FU_NMIN + i;
        lv_obj_set_style_bg_color(U->chip_n[i], lv_color_hex(on ? 0x1D5FD6 : 0x1A1F33), 0);
    }
    lv_label_set_text(U->lb_mode, mode_name(fu_P.mode));
    lv_label_set_text(U->lb_desc, mode_desc(fu_P.mode));
    char t[96], a[24], b[12];
    uint32_t rec = fu_record(fu_P.n, fu_P.mode);
    uint8_t bt = fu_record_tile(fu_P.n, fu_P.mode);
    if (rec) {
        fmt_num(a, sizeof a, rec);
        fu_value_text(bt, 4, b, sizeof b);
        snprintf(t, sizeof t, _("Récord %s · ficha %s"), a, b);
    } else {
        snprintf(t, sizeof t, "%s", _("Sin récord todavía"));
    }
    lv_label_set_text(U->lb_rec, t);
    lv_label_set_text(U->lb_theme, _(fu_theme_name(fu_P.theme)));
    lv_label_set_text(U->lb_snd, fu_P.sound ? LV_SYMBOL_VOLUME_MAX : LV_SYMBOL_MUTE);
}

static void title_tiles(void)
{
    for (int i = 0; i < U->ntitle; i++) fu_sprite_free(&U->title[i]);
    U->ntitle = 0;
    const char *t = _("FUSIÓN");
    char glyph[8][5];
    int k = 0;
    for (const unsigned char *p = (const unsigned char *)t; *p && k < 8;) {
        int len = *p < 0x80 ? 1 : (*p >> 5) == 6 ? 2 : (*p >> 4) == 14 ? 3 : 4;
        int j = 0;
        for (; j < len && p[j]; j++) glyph[k][j] = (char)p[j];
        glyph[k][j] = 0;
        p += j;
        if (glyph[k][0] != ' ') k++;
    }
    int side = k ? (FU_SCR_W - 60 - (k - 1) * 8) / k : 48;
    if (side > 48) side = 48;
    static const uint8_t EXP[8] = { 3, 4, 5, 6, 7, 8, 9, 10 };
    for (int i = 0; i < k; i++)
        if (fu_art_letter(&U->title[U->ntitle], glyph[i], side, fu_tile_rgb(FU_TH_CANDY, EXP[i])))
            U->ntitle++;
}

static void build_menu(void)
{
    lv_obj_t *m = lv_obj_create(U->root);
    lv_obj_remove_style_all(m);
    lv_obj_set_size(m, FU_SCR_W, FU_SCR_H);
    lv_obj_remove_flag(m, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(m, LV_OBJ_FLAG_CLICKABLE);
    U->menu = m;

    for (int i = 0; i < 3; i++) {
        char t[12];
        int n = FU_NMIN + i;
        snprintf(t, sizeof t, "%d\xC3\x97%d", n, n);
        U->chip_n[i] = button(m, t, 34 + i * 104, 92, 92, 44, 0x1A1F33, cb_size, n, NULL);
    }
    button(m, LV_SYMBOL_LEFT, 34, 144, 52, 46, 0x1A1F33, cb_mode, FU_MODES - 1, NULL);
    lv_obj_t *mb = button(m, "", 92, 144, 184, 46, 0x121628, cb_mode, 1, &U->lb_mode);
    (void)mb;
    button(m, LV_SYMBOL_RIGHT, 282, 144, 52, 46, 0x1A1F33, cb_mode, 1, NULL);
    U->lb_desc = label_box(m, aos_font_small, C_DIM, 34, 198, 300);
    U->lb_rec = label_box(m, aos_font_small, 0xFFD23F, 34, 264, 300);

    U->saved = fu_game_saved();
    if (U->saved) {
        U->btn_resume = button(m, _("Seguir"), 34, 292, 146, 50, 0x1D5FD6, cb_resume_saved, 0, NULL);
        U->btn_new = button(m, _("Nueva"), 188, 292, 146, 50, 0x232A44, cb_play, 0, NULL);
    } else {
        U->btn_play = button(m, _("Jugar"), 34, 292, 300, 50, 0x1D5FD6, cb_play, 0, NULL);
    }
    button(m, _("Logros"), 34, 350, 140, 40, 0x1A1F33, cb_ach, 0, NULL);
    U->btn_theme = button(m, "", 180, 350, 96, 40, 0x1A1F33, cb_theme, 0, &U->lb_theme);
    U->btn_snd = button(m, "", 282, 350, 52, 40, 0x1A1F33, cb_sound, 0, &U->lb_snd);
    lv_obj_set_style_text_font(U->lb_theme, aos_font_small, 0);
    lv_obj_set_style_text_font(U->lb_snd, aos_font_small, 0);

    lv_obj_t *hint = label_box(m, aos_font_small, 0x5A6288, 44, 400, 280);
    lv_label_set_text(hint, _("Deslizá para mover las fichas"));
    menu_refresh();
}

/* The screens are rebuilt whole when they change: they change seldom and
 * that keeps every one simple. The canvas stays. */
static void clear_screen(void)
{
    panel_close();
    if (U->menu) lv_obj_delete(U->menu);
    if (U->ach) lv_obj_delete(U->ach);
    if (U->lb_score) lv_obj_delete(U->lb_score);
    if (U->lb_info) lv_obj_delete(U->lb_info);
    if (U->lb_undo) lv_obj_delete(U->lb_undo);
    if (U->btn_pause) lv_obj_delete(U->btn_pause);
    if (U->btn_undo) lv_obj_delete(U->btn_undo);
    if (U->lb_plus) lv_obj_delete(U->lb_plus);
    if (U->banner) lv_obj_delete(U->banner);
    U->menu = U->ach = U->lb_score = U->lb_info = U->lb_undo = NULL;
    U->btn_pause = U->btn_undo = U->lb_plus = U->banner = NULL;
    U->score_txt[0] = U->info_txt[0] = U->undo_txt[0] = 0;
    U->info_color = 0;
}

static void go_menu(void)
{
    if (fu_G.active && !fu_G.over) fu_game_save();
    clear_screen();
    U->scr = SCR_MENU;
    memset(U->v, 0, sizeof U->v);
    U->animating = U->bumping = false;
    if (!U->ntitle) title_tiles();
    paint_menu_bg();
    build_menu();
}

static lv_obj_t *hud_hit(int x)
{
    lv_obj_t *b = lv_obj_create(U->root);
    lv_obj_remove_style_all(b);
    lv_obj_set_pos(b, x - 6, BTN_Y - 8);
    lv_obj_set_size(b, HUD_BTN + 12, HUD_BTN + 16);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(b, hud_btn_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(b, hud_btn_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(b, hud_btn_cb, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_add_event_cb(b, hud_btn_cb, LV_EVENT_CLICKED, NULL);
    return b;
}

static void build_game(void)
{
    clear_screen();
    if (U->art_n != fu_G.n || U->art_theme != fu_P.theme) {
        fu_art_setup(fu_P.theme, fu_G.n);
        U->art_n = fu_G.n;
        U->art_theme = fu_P.theme;
    }
    fu_geom(fu_G.n, &U->geo);
    U->comp.margin = U->geo.margin;
    prerender();
    paint_board();
    views_sync();

    U->lb_score = label_box(U->root, &aos_montserrat_36, 0xFFFFFF, 92, 14, FU_SCR_W - 184);
    lv_label_set_long_mode(U->lb_score, LV_LABEL_LONG_MODE_CLIP);
    U->lb_info = label_box(U->root, aos_font_small, C_DIM, 92, 60, FU_SCR_W - 184);
    lv_label_set_long_mode(U->lb_info, LV_LABEL_LONG_MODE_CLIP);
    U->lb_undo = label_box(U->root, &aos_montserrat_14, 0xFFFFFF, BTN_R_X + HUD_BTN - 16, BTN_Y + HUD_BTN - 13, 24);

    U->lb_plus = label_box(U->root, aos_font_body, 0xFFFFFF, 0, 0, 120);
    lv_obj_add_flag(U->lb_plus, LV_OBJ_FLAG_HIDDEN);

    U->banner = lv_obj_create(U->root);
    lv_obj_remove_style_all(U->banner);
    lv_obj_set_size(U->banner, 300, 96);
    lv_obj_set_pos(U->banner, (FU_SCR_W - 300) / 2, FU_BY + FU_BS / 2 - 48);
    lv_obj_set_style_bg_color(U->banner, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(U->banner, LV_OPA_80, 0);
    lv_obj_set_style_radius(U->banner, 20, 0);
    lv_obj_remove_flag(U->banner, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(U->banner, LV_OBJ_FLAG_SCROLLABLE);
    U->banner_big = label_box(U->banner, aos_font_title, 0xFFD23F, 0, 14, 300);
    U->banner_small = label_box(U->banner, aos_font_small, 0xFFFFFF, 10, 54, 280);
    lv_obj_add_flag(U->banner, LV_OBJ_FLAG_HIDDEN);

    U->btn_pause = hud_hit(BTN_L_X);
    U->btn_undo = hud_hit(BTN_R_X);
    hud_refresh();
    if (fu_G.over) U->over_at = now_ms() + 300;
}

/* ------------------------------------------------------------------ frame */

static void timer_step(uint32_t dt)
{
    if (U->scr != SCR_GAME || U->panel != PANEL_NONE || fu_G.over || fu_G.mode != FU_MODE_TIME) return;
    fu_G.time_ms -= (int32_t)dt;
    int32_t s = fu_G.time_ms > 0 ? (fu_G.time_ms + 999) / 1000 : 0;
    if (s != U->last_sec) {
        if (s <= 10 && s > 0) fu_snd_play(FU_S_TICK, 0);
        hud_refresh();
        if (undo_possible() != U->undo_on_drawn) paint_btn_undo(false);
    }
    if (fu_G.time_ms <= 0) {
        fu_G.time_ms = 0;
        anim_finish();
        game_end(true);
        hud_refresh();
    }
}

static void fx_step(uint32_t now)
{
    if (U->lb_plus && !lv_obj_has_flag(U->lb_plus, LV_OBJ_FLAG_HIDDEN)) {
        uint32_t e = now - U->plus_t0;
        if (e >= T_PLUS) {
            lv_obj_add_flag(U->lb_plus, LV_OBJ_FLAG_HIDDEN);
        } else {
            float p = (float)e / T_PLUS;
            lv_obj_set_y(U->lb_plus, U->plus_y - (int)(p * 26));
            lv_obj_set_style_opa(U->lb_plus, (lv_opa_t)(255 * (p < 0.5f ? 1 : 2 * (1 - p))), 0);
        }
    }
    if (U->banner && !lv_obj_has_flag(U->banner, LV_OBJ_FLAG_HIDDEN)) {
        uint32_t e = now - U->banner_t0;
        if (e >= T_BANNER) {
            lv_obj_add_flag(U->banner, LV_OBJ_FLAG_HIDDEN);
            if (U->toast[0]) aos_ui_toast(U->toast, 2200);
            U->toast[0] = 0;
        }
        else if (e > T_BANNER - 300) lv_obj_set_style_opa(U->banner, (lv_opa_t)(255 * (T_BANNER - e) / 300), 0);
    }
}

/* FUSION_AUTO: plays by itself, for long runs (AddressSanitizer, the fps). */
static void auto_step(uint32_t now)
{
    static uint32_t next;
    if (!s_auto || U->scr != SCR_GAME || (int32_t)(now - next) < 0) return;
    next = now + 180;
    if (U->panel == PANEL_OVER) {
        panel_close();
        game_start(false);
        return;
    }
    static const int ORDER[4] = { FU_DOWN, FU_LEFT, FU_RIGHT, FU_UP };
    for (int k = 0; k < 4; k++) {
        fu_grid_t g = fu_G.g;
        fu_move_t m;
        if (fu_core_move(&g, fu_G.n, ORDER[k], &m)) {
            do_move(ORDER[k]);
            return;
        }
    }
}

static void frame_cb(lv_timer_t *t)
{
    (void)t;
    if (!U || U->closing) return;
    if (U->want_exit) {
        U->want_exit = false;
        aos_ui_back();          /* destroys us: nothing after this */
        return;
    }
    if (U->want_menu) {
        U->want_menu = false;       /* not from inside the list's own event */
        go_menu();
    }
    uint32_t now = now_ms();
    uint32_t dt = U->last_ms ? now - U->last_ms : FRAME_MS;
    if (dt > 100) dt = 100;
    U->last_ms = now;

    take_gesture();
    if (U->hidden) return;
    auto_step(now);
    timer_step(dt);
    bool moving = U->animating || U->bumping;
    anim_step(now);
    views_to_vis(now);
    fu_rect_t r[FU_MAX_RECTS];
    int n = fu_comp_frame(&U->comp, r, FU_MAX_RECTS);
    if (n) flush_rects(r, n);
    fx_step(now);
    if (U->over_at && (int32_t)(now - U->over_at) >= 0 && U->scr == SCR_GAME) {
        U->over_at = 0;
        if (U->panel == PANEL_NONE) panel_over();
    }
    fu_snd_tick();

    if (moving) {
        U->fps_n++;
        U->fps_ms += dt;
    }
    /* every 5 s with something moved: the frame rate while moving, and how
     * much of the screen a frame repainted (the panel is 164 864 px) */
    if (now - U->fps_t0 >= 5000) {
        if (U->fps_n > 2 && U->fps_ms > 0)
            aos_hal_log("fusion", "%lu fps moving (%d frames), %lu px a frame",
                        (unsigned long)((uint32_t)U->fps_n * 1000u / U->fps_ms), U->fps_n,
                        (unsigned long)(U->fps_px / (uint32_t)U->fps_n));
        U->fps_t0 = now;
        U->fps_n = 0;
        U->fps_ms = 0;
        U->fps_px = 0;
    }
}

/* -------------------------------------------------------------- life cycle */

/* FUSION_TEST="4 0 7412 1 3 2 1 ...": a game of size 4, mode 0, score 7412,
 * then the cells row by row as exponents (0 empty, 255 a stone). A board
 * with no move shows the end panel. */
static bool test_board(void)
{
    const char *s = getenv("FUSION_TEST");
    if (!s || !s[0]) return false;
    char *e;
    int n = (int)strtol(s, &e, 10);
    int mode = (int)strtol(e, &e, 10);
    long score = strtol(e, &e, 10);
    fu_game_new(n, mode, 12345);
    fu_G.score = (uint32_t)score;
    memset(&fu_G.g, 0, sizeof fu_G.g);
    for (int i = 0; i < fu_G.n * fu_G.n; i++) {
        int v = (int)strtol(e, &e, 10);
        fu_G.g.v[i / fu_G.n][i % fu_G.n] = (uint8_t)v;
        if (v) fu_G.g.id[i / fu_G.n][i % fu_G.n] = fu_new_id();
    }
    int top = fu_core_top(&fu_G.g, fu_G.n);
    while (fu_G.goal <= top && fu_G.goal < FU_EXP_MAX) fu_G.goal++;
    if (!fu_core_can_move(&fu_G.g, fu_G.n)) {
        fu_G.over = true;
        U->over_by_time = false;
    }
    /* FUSION_TIME=5000: the timed mode with that many ms left */
    const char *tm = getenv("FUSION_TIME");
    if (tm && tm[0] && fu_G.mode == FU_MODE_TIME) fu_G.time_ms = atoi(tm);
    return true;
}

void fu_ui_create(lv_obj_t *root, aos_app_t *self)
{
    U = calloc(1, sizeof *U);
    if (!U) return;
    U->self = self;
    U->root = root;
    U->art_n = -1;
    const char *sl = getenv("FUSION_SLOW");
    s_slow = sl && sl[0] ? atoi(sl) : 1;
    if (s_slow < 1) s_slow = 1;
    const char *au = getenv("FUSION_AUTO");
    s_auto = au && au[0] == '1';

    U->fb = malloc((size_t)FU_SCR_W * FU_SCR_H * 2);
    U->bg = malloc((size_t)FU_SCR_W * FU_SCR_H * 2);
    if (!U->fb || !U->bg) return;
    memset(U->fb, 0, (size_t)FU_SCR_W * FU_SCR_H * 2);
    memset(U->bg, 0, (size_t)FU_SCR_W * FU_SCR_H * 2);
    fu_comp_init(&U->comp, U->fb, U->bg);

    lv_obj_set_style_bg_color(root, lv_color_hex(0), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(root, gesture_cb, LV_EVENT_GESTURE, NULL);

    U->canvas = lv_canvas_create(root);
    lv_canvas_set_buffer(U->canvas, U->fb, FU_SCR_W, FU_SCR_H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_size(U->canvas, FU_SCR_W, FU_SCR_H);
    lv_obj_set_pos(U->canvas, 0, 0);
    lv_obj_set_style_radius(U->canvas, 0, 0);
    lv_image_set_antialias(U->canvas, false);
    lv_obj_remove_flag(U->canvas, LV_OBJ_FLAG_CLICKABLE);

    /* the board's touch layer: the whole screen, under the buttons */
    U->touch = lv_obj_create(root);
    lv_obj_remove_style_all(U->touch);
    lv_obj_set_size(U->touch, FU_SCR_W, FU_SCR_H);
    lv_obj_add_flag(U->touch, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(U->touch, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(U->touch, touch_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(U->touch, touch_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(U->touch, touch_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(U->touch, touch_cb, LV_EVENT_PRESS_LOST, NULL);

    fu_snd_enable(fu_P.sound);
    if (test_board()) {
        U->scr = SCR_GAME;
        build_game();
    } else if (s_auto) {
        game_start(false);
    } else {
        go_menu();
    }
    U->fps_t0 = now_ms();
    U->timer = lv_timer_create(frame_cb, FRAME_MS, NULL);
}

void fu_ui_destroy(void)
{
    if (!U) return;
    U->closing = true;
    if (U->timer) lv_timer_delete(U->timer);
    if (fu_G.active && !fu_G.over) fu_game_save();
    fu_snd_stop();
    /* the objects first, while U is alive: their last events are harmless */
    lv_obj_clean(U->root);
    for (int i = 0; i < U->ntitle; i++) fu_sprite_free(&U->title[i]);
    fu_art_free();
    free(U->fb);
    free(U->bg);
    free(U);
    U = NULL;
}

void fu_ui_hide(void)
{
    if (!U) return;
    U->hidden = true;
    if (fu_G.active && !fu_G.over) fu_game_save();
    fu_snd_stop();
}

void fu_ui_show(void)
{
    if (!U) return;
    U->hidden = false;
    U->last_ms = 0;
}

/* The button and the system's back: the game pauses, the pause goes to the
 * menu, the menu leaves. */
bool fu_ui_back(void)
{
    if (!U) return false;
    if (U->scr == SCR_ACH) {
        go_menu();
        return true;
    }
    if (U->scr == SCR_GAME) {
        if (U->panel == PANEL_NONE && !fu_G.over) fu_ui_pause();
        else go_menu();
        return true;
    }
    return false;
}
