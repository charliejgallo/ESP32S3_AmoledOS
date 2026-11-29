/*
 * AmoledOS - VITRAL
 *
 * Pieces of coloured glass fall into a window of lead; a full row breaks.
 * The pieces are of three and of five squares (never four), the well is
 * twelve wide, and a full row of one colour is a "vitral": it scores three
 * times and takes the row under it with it. Clear glass goes with any
 * colour.
 *
 *   Maratón       a level every ten rows; it speeds up, and the awkward
 *                 pentominoes come in by level
 *   Contrarreloj  three minutes, the best score
 *   Rompecabezas  thirty windows to fill exactly with the pieces given;
 *                 undo, a hint, stars by time
 *
 * A port of P4OS's Vitral (P4OS/apps/vitral): the rules, the modes, the
 * scoring and the puzzles are its vt_game.c unchanged; the drawing is its
 * vt_gfx.c drawn again at this screen's size (nothing is scaled), and the
 * layout, the controls and the panels are new for 368x448 and one finger.
 * P4OS's fourth mode, two players on one screen, does not fit a watch.
 *
 * One RGB565 canvas of the whole screen, 1:1, plus a background buffer;
 * only the 8x8 tiles that change are invalidated (vt_view.c). Words are
 * LVGL labels over it.
 *
 * The files are listed in vt_app.h.
 */
#include "vt_app.h"

#include "aos_app.h"
#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define KEY_HI_MAR   "vt_hi_mar"
#define KEY_HI_TIME  "vt_hi_time"
#define KEY_PZ_OPEN  "vt_pz_open"
#define KEY_PZ_S1    "vt_pz_s1"     /* stars of levels 1-15, two bits each */
#define KEY_PZ_S2    "vt_pz_s2"     /* and 16-30 */
#define KEY_OPTS     "vt_opts"      /* bit 0 tilt, 1 no sound, 2 no ghost, 8.. start level */

#define FRAME_MS     25             /* 40 fps asked; period_tune relaxes it */
#define FRAME_MAX    60

static const char *TAG = "vitral";
vt_app_t *vt_A;

void vt_menu_free(void);

/* -------------------------------------------------------------------------- */
/* Sound                                                                       */

void vt_snd(vt_app_t *a, int snd)
{
    if (!a->sound) return;
    static const uint16_t S[][2] = {
        [VT_SND_ROTATE] = { 1700, 8 },  [VT_SND_LOCK] = { 330, 18 },   [VT_SND_HARD] = { 220, 30 },
        [VT_SND_HOLD] = { 990, 20 },    [VT_SND_CLEAR1] = { 660, 60 }, [VT_SND_CLEAR2] = { 784, 80 },
        [VT_SND_CLEAR3] = { 988, 110 }, [VT_SND_VITRAL] = { 1319, 160 }, [VT_SND_LEVEL] = { 1175, 90 },
        [VT_SND_OVER] = { 196, 300 },   [VT_SND_REJECT] = { 150, 70 }, [VT_SND_WIN] = { 1568, 200 },
        [VT_SND_TAP] = { 1200, 10 },    [VT_SND_TICK] = { 500, 6 },
    };
    aos_hal_beep(S[snd][0], S[snd][1]);
}

/* -------------------------------------------------------------------------- */
/* Preferences                                                                 */

static void prefs_load(vt_app_t *a)
{
    int32_t v = 0;
    a->sound = true;
    a->ghost = true;
    a->start_level = 1;
    a->pz_open = 1;
    if (aos_hal_pref_get_i32(KEY_HI_MAR, &v) && v > 0) a->hi_marathon = (uint32_t)v;
    if (aos_hal_pref_get_i32(KEY_HI_TIME, &v) && v > 0) a->hi_time = (uint32_t)v;
    if (aos_hal_pref_get_i32(KEY_PZ_OPEN, &v) && v > 0) a->pz_open = (uint8_t)(v > VT_PZ_LEVELS ? VT_PZ_LEVELS : v);
    for (int k = 0; k < 2; k++) {
        if (aos_hal_pref_get_i32(k ? KEY_PZ_S2 : KEY_PZ_S1, &v)) {
            for (int i = 0; i < 15; i++) a->pz_stars[k * 15 + i] = (uint8_t)(((uint32_t)v >> (2 * i)) & 3);
        }
    }
    if (aos_hal_pref_get_i32(KEY_OPTS, &v)) {
        a->tilt = v & 1;
        a->sound = !(v & 2);
        a->ghost = !(v & 4);
        int lv = (v >> 8) & 0xFF;
        a->start_level = lv >= 1 && lv <= 15 ? lv : 1;
    }
}

void vt_prefs_save(vt_app_t *a)
{
    if (a->no_save) return;         /* the simulator's switches fake records */
    aos_hal_pref_set_i32(KEY_HI_MAR, (int32_t)a->hi_marathon);
    aos_hal_pref_set_i32(KEY_HI_TIME, (int32_t)a->hi_time);
    aos_hal_pref_set_i32(KEY_PZ_OPEN, a->pz_open);
    for (int k = 0; k < 2; k++) {
        uint32_t v = 0;
        for (int i = 0; i < 15; i++) v |= (uint32_t)(a->pz_stars[k * 15 + i] & 3) << (2 * i);
        aos_hal_pref_set_i32(k ? KEY_PZ_S2 : KEY_PZ_S1, (int32_t)v);
    }
    int32_t o = (a->tilt ? 1 : 0) | (a->sound ? 0 : 2) | (a->ghost ? 0 : 4) | (a->start_level << 8);
    aos_hal_pref_set_i32(KEY_OPTS, o);
}

/* -------------------------------------------------------------------------- */
/* The buttons over the game                                                   */

static void on_pause(lv_event_t *e)
{
    vt_app_t *a = (vt_app_t *)lv_event_get_user_data(e);
    if (!a || a->closing) return;
    vt_set_paused(a, true);
}

static void on_undo(lv_event_t *e)
{
    vt_app_t *a = (vt_app_t *)lv_event_get_user_data(e);
    if (!a || a->closing || a->paused || a->panel_kind != PANEL_NONE || a->over) return;
    vt_pz_undo(&a->g);
}

static void on_hint(lv_event_t *e)
{
    vt_app_t *a = (vt_app_t *)lv_event_get_user_data(e);
    if (!a || a->closing || a->paused || a->panel_kind != PANEL_NONE || a->over) return;
    a->hint_t = 150;
    vt_snd(a, VT_SND_TAP);
}

static lv_obj_t *round_btn(vt_app_t *a, const char *sym, int x, int y, int w, int h, lv_event_cb_t cb)
{
    lv_obj_t *b = lv_obj_create(a->root);
    lv_obj_remove_style_all(b);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, 14, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x24212C), 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x3E3846), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(0x8A7346), 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, a);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, sym);
    lv_obj_set_style_text_font(l, &aos_montserrat_20, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(0xF2D58A), 0);
    lv_obj_center(l);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_HIDDEN);
    return b;
}

void vt_game_buttons(vt_app_t *a, bool on)
{
    lv_obj_t *const b[3] = { a->btn_pause, a->btn_undo, a->btn_hint };
    for (int i = 0; i < 3; i++) {
        bool show = on && (i == 0 || a->mode == VT_MODE_PUZZLE);
        if (show) {
            lv_obj_remove_flag(b[i], LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(b[i]);
        } else {
            lv_obj_add_flag(b[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
}

/* -------------------------------------------------------------------------- */
/* Screens                                                                     */

static void game_ui(vt_app_t *a, bool on)
{
    if (on) {
        lv_obj_remove_flag(a->hud, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(a->hud);
    } else {
        lv_obj_add_flag(a->hud, LV_OBJ_FLAG_HIDDEN);
    }
    vt_game_buttons(a, on);
}

void vt_start(vt_app_t *a, vt_mode_t mode, int level)
{
    vt_menu_hide(a);
    a->panel_from = PANEL_NONE;
    vt_menu_title_show(a, false);
    vt_menu_levels_show(a, false);
    a->mode = mode;
    a->screen = SCR_GAME;
    a->paused = false;
    a->over = false;
    a->end_t = -1;
    a->new_record = false;
    a->hint_t = 0;
    a->lock_t = a->trail_t = a->ray_t = a->reject_t = 0;
    uint32_t seed = (uint32_t)aos_hal_uptime_ms() * 2654435761u + ++a->games * 0x9E3779B9u;
    if (mode == VT_MODE_PUZZLE) {
        a->pz_level = level;
        vt_init(&a->g, VT_MODE_PUZZLE, 1, 1);
        uint32_t t0 = (uint32_t)aos_hal_uptime_ms();
        bool ok = vt_pz_build(&a->g, level);
        aos_hal_log(TAG, "puzzle %d %s in %u ms (try %d, %d pieces)", level + 1, ok ? "built" : "FAILED",
                    (unsigned)((uint32_t)aos_hal_uptime_ms() - t0), a->g.pz_try, a->g.pz_n);
    } else {
        vt_init(&a->g, mode, seed, mode == VT_MODE_TIME ? 1 : level);
    }
    vt_events_clear(&a->g);
    vt_input_reset(a);
    vt_view_game(a);
    vt_hud_setup(a);
    game_ui(a, true);
    vt_snd(a, VT_SND_LEVEL);
    aos_hal_log(TAG, "start | mode %d level %d", mode, level);
}

void vt_go_title(vt_app_t *a)
{
    vt_menu_hide(a);
    a->panel_from = PANEL_NONE;
    game_ui(a, false);
    vt_menu_levels_show(a, false);
    a->screen = SCR_TITLE;
    a->paused = false;
    a->over = false;
    vt_view_title(a);
    vt_menu_title_show(a, true);
}

void vt_go_levels(vt_app_t *a)
{
    vt_menu_hide(a);
    a->panel_from = PANEL_NONE;
    game_ui(a, false);
    vt_menu_title_show(a, false);
    a->screen = SCR_LEVELS;
    a->paused = false;
    a->over = false;
    vt_view_levels(a);
    vt_menu_levels_show(a, true);
}

void vt_set_paused(vt_app_t *a, bool p)
{
    if (a->screen != SCR_GAME) return;
    if (p) {
        if (a->over || a->panel_kind != PANEL_NONE) return;
        a->paused = true;
        vt_input_reset(a);
        vt_menu_show(a, PANEL_PAUSE);
    } else {
        a->paused = false;
        vt_menu_hide(a);
        vt_input_reset(a);
    }
}

/* the end of a game: records, then the panel a moment later */
static void game_ended(vt_app_t *a)
{
    vt_game_t *g = &a->g;
    a->over = true;
    a->end_t = 1300;
    if (a->mode == VT_MODE_MARATHON && g->score > a->hi_marathon) {
        a->hi_marathon = g->score;
        a->new_record = true;
    }
    if (a->mode == VT_MODE_TIME && g->score > a->hi_time) {
        a->hi_time = g->score;
        a->new_record = true;
    }
    if (a->mode == VT_MODE_PUZZLE) {
        if (g->state == VT_WON) {
            uint32_t par = vt_pz_par(g);
            a->stars_now = g->time_ms <= par ? 3 : g->time_ms <= par * 2 ? 2 : 1;
            if (a->stars_now > a->pz_stars[a->pz_level]) a->pz_stars[a->pz_level] = (uint8_t)a->stars_now;
            if (a->pz_level + 2 > a->pz_open)
                a->pz_open = (uint8_t)(a->pz_level + 2 > VT_PZ_LEVELS ? VT_PZ_LEVELS : a->pz_level + 2);
            a->end_t = 1800;
        } else {
            a->end_t = 500;
        }
    }
    vt_game_buttons(a, false);
    vt_prefs_save(a);
    aos_hal_log(TAG, "end | mode %d score %u lines %u vitrals %u level %u", a->mode, (unsigned)g->score,
                (unsigned)g->lines, (unsigned)g->vitrals, (unsigned)g->level);
}

/* -------------------------------------------------------------------------- */
/* The bot (VT_DEMO and VT_AUTO in the simulator; harmless on the board)       */

static void bot_choose(const vt_game_t *g, int *out_r, int *out_x)
{
    int best = 1 << 30, br = 0, bx = g->cur.x;
    for (int r = 0; r < 4; r++) {
        for (int x = -3; x < g->cols; x++) {
            if (!vt_fits(g, g->cur.type, r, x, g->cur.y)) continue;
            int y = g->cur.y;
            while (vt_fits(g, g->cur.type, r, x, y + 1)) y++;
            uint8_t col[VT_ROWS][VT_COLS_MAX];
            memcpy(col, g->col, sizeof col);
            const vt_shape_t *s = &vt_shapes[g->cur.type];
            for (int i = 0; i < s->n; i++) col[y + s->c[r][i].y][x + s->c[r][i].x] = 1;
            int sc = 0, prev = -1, full = 0;
            for (int yy = 0; yy < VT_ROWS; yy++) {
                bool f = true;
                int same = 0;
                for (int xx = 0; xx < g->cols; xx++) {
                    if (!col[yy][xx]) f = false;
                    if (g->col[yy][xx] == g->cur.color) same++;
                }
                if (f) full++;
                /* the bot likes to put a colour where that colour is */
                for (int i = 0; i < s->n; i++)
                    if (y + s->c[r][i].y == yy) sc -= same;
            }
            for (int xx = 0; xx < g->cols; xx++) {
                int yy = 0;
                while (yy < VT_ROWS && !col[yy][xx]) yy++;
                int h = VT_ROWS - yy;
                sc += h * 5;
                if (prev >= 0) sc += (h > prev ? h - prev : prev - h) * 4;
                prev = h;
                for (int y2 = yy + 1; y2 < VT_ROWS; y2++)
                    if (!col[y2][xx]) sc += 35;
            }
            sc -= full * 40;
            if (sc < best) {
                best = sc;
                br = r;
                bx = x;
            }
        }
    }
    *out_r = br;
    *out_x = bx;
}

static void bot_place(vt_game_t *g)
{
    int r, x;
    bot_choose(g, &r, &x);
    while (g->cur.rot != r && vt_rotate(g, 1)) {}
    for (int k = 0; k < 14 && g->cur.x != x; k++) vt_move(g, x > g->cur.x ? 1 : -1);
    vt_hard(g);
}

#ifdef AOS_SIM_BUILTIN
/* plays n pieces without drawing in between: a board with something on it */
static void demo_run(vt_app_t *a, int n)
{
    vt_game_t *g = &a->g;
    for (int k = 0; k < n && g->state != VT_OVER; k++) {
        while (!g->has_cur && g->state != VT_OVER) {
            vt_tick(g, 17);
            vt_events_clear(g);
        }
        if (g->state == VT_OVER) break;
        bot_place(g);
        vt_events_clear(g);
        for (int t = 0; t < 30; t++) {
            vt_tick(g, 17);
            vt_events_clear(g);
        }
    }
    a->nparts = 0;
    a->board_all = true;
    a->previews_dirty = true;
}

/* VT_SCENE=1: a stack of glass with a gap down column 9 whose bottom row is
 * all sapphire, and a sapphire bar of three right over the gap: one drop and
 * two rows break, one of them a vitral. 2: the same without the bar. */
static void scene_set(vt_app_t *a, int kind)
{
    vt_game_t *g = &a->g;
    static const uint8_t TOPS[VT_COLS_MAX] = { 17, 16, 15, 16, 17, 18, 17, 16, 17, VT_ROWS, 18, 17 };
    memset(g->col, 0, sizeof g->col);
    memset(g->pid, 0, sizeof g->pid);
    if (!vt_scene(g, TOPS, 11u + (uint32_t)kind)) return;
    if (kind == 1) {
        uint16_t ids[VT_COLS_MAX];
        for (int x = 0; x < g->cols; x++) ids[x] = g->pid[VT_ROWS - 1][x];
        for (int y = 0; y < VT_ROWS; y++)
            for (int x = 0; x < g->cols; x++)
                for (int k = 0; k < g->cols; k++)
                    if (ids[k] && g->pid[y][x] == ids[k]) g->col[y][x] = VT_SAPPHIRE;
        g->cur.type = PC_I3;
        g->cur.rot = 1;
        g->cur.color = VT_SAPPHIRE;
        g->cur.x = 9 - 2;
        g->cur.y = 8;
    }
    a->board_all = true;
}
#endif

/* -------------------------------------------------------------------------- */
/* The frame                                                                   */

/* If a frame comes out dearer than the period, the timer is always overdue,
 * LVGL's task never sleeps and the watchdog fires. Rather than that, the game
 * relaxes (Claude Jump's and Burbujas's). */
static void period_tune(vt_app_t *a)
{
    int want = a->period;
    if (a->real_ms > want + want / 3) want = a->real_ms;
    else if (a->real_ms <= want + 2 && want > FRAME_MS) want -= 4;
    if (want < FRAME_MS) want = FRAME_MS;
    if (want > FRAME_MAX) want = FRAME_MAX;
    if (want != a->period) {
        aos_hal_log(TAG, "real frame %d ms: period %d -> %d ms", a->real_ms, a->period, want);
        a->period = (int16_t)want;
        lv_timer_set_period(a->timer, (uint32_t)want);
    }
}

static void handle_chip_on_menus(vt_app_t *a, int gst)
{
    /* on the title a swipe right leaves, as everywhere; elsewhere it goes back */
    if (gst != AOS_TOUCH_GESTURE_RIGHT) return;
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (now - a->last_gesture_ms < 400) return;
    a->last_gesture_ms = now;
    if (a->screen == SCR_TITLE && a->panel_kind == PANEL_NONE) a->want_exit = true;
    else if (a->screen != SCR_GAME || a->panel_kind == PANEL_OPTIONS || a->panel_kind == PANEL_HELP) vt_menu_back(a);
}

/* LVGL's own swipe (the simulator's mouse, a slow swipe on the board) */
static void gesture_cb(lv_event_t *e)
{
    vt_app_t *a = (vt_app_t *)lv_event_get_user_data(e);
    lv_indev_t *in = lv_indev_active();
    if (!a || a->closing || !in) return;
    if (a->screen == SCR_GAME && a->panel_kind == PANEL_NONE) return;     /* play */
    if (lv_indev_get_gesture_dir(in) == LV_DIR_RIGHT) {
        handle_chip_on_menus(a, AOS_TOUCH_GESTURE_RIGHT);
        lv_indev_wait_release(in);
    }
}

static void frame(lv_timer_t *timer)
{
    vt_app_t *a = (vt_app_t *)lv_timer_get_user_data(timer);
    if (a->want_exit) {
        /* aos_ui_back() destroys the app: after this 'a' no longer exists */
        a->want_exit = false;
        a->leaving = true;
        aos_ui_back();
        return;
    }
    if (a->hidden) return;

    int dt = FRAME_MS;
    uint64_t nowms = aos_hal_uptime_ms();
    if (a->frames < 0xFFFFFF) a->frames++;
    if (a->prev_ms && nowms > a->prev_ms) {
        uint32_t d = (uint32_t)(nowms - a->prev_ms);
        dt = d > 100 ? 100 : (int)d;
        if (a->frames > 8 && d > 0) {
            int inst = (int)(10000u / d);
            a->fps10 = (int16_t)(a->fps10 ? (a->fps10 * 7 + inst) / 8 : inst);
            a->real_ms = (int16_t)(a->real_ms ? (a->real_ms * 7 + (int)d) / 8 : (int)d);
        }
    }
    a->prev_ms = nowms;
    if (a->frames > 60 && ++a->tune_t >= 20) {
        a->tune_t = 0;
        period_tune(a);
    }

    int gst = aos_ui_take_gesture();
    if (a->screen != SCR_GAME || a->panel_kind != PANEL_NONE) handle_chip_on_menus(a, gst);
    if (a->want_exit) return;

    /* the view counts its effects in 60ths of a second */
    a->view_acc += (uint32_t)dt * VT_VIEW_HZ;
    int ticks = (int)(a->view_acc / 1000);
    a->view_acc %= 1000;

    if (a->screen == SCR_GAME && !a->paused) {
        a->now += (uint32_t)dt;
        if (!a->over) vt_input_frame(a, gst);
        vt_game_t *g = &a->g;
        if (a->demo && !a->over && g->has_cur && g->state == VT_PLAY && g->cur.y >= VT_HIDDEN) bot_place(g);
        vt_tick(g, a->over && g->state != VT_CLEARING ? 0 : (uint32_t)dt);
        vt_view_events(a);
        vt_events_clear(g);
        if (!a->over) {
            vt_state_t s = g->state;
            if (s == VT_OVER || s == VT_WON || s == VT_STUCK) game_ended(a);
        } else if (a->end_t >= 0) {
            a->end_t -= dt;
            if (a->end_t < 0) {
                a->end_t = -1;
                vt_menu_show(a, g->state == VT_WON ? PANEL_WON : g->state == VT_STUCK ? PANEL_STUCK : PANEL_OVER);
#ifdef AOS_SIM_BUILTIN
                if (a->demo > 1 && g->state == VT_OVER) vt_start(a, a->mode, a->start_level);
#endif
            }
        }
    }
    vt_view_frame(a, ticks);
    vt_view_hud(a);

    a->log_frames++;
    uint32_t n32 = (uint32_t)nowms;
    if (!a->log_t0) a->log_t0 = n32;
    if (n32 - a->log_t0 >= 5000) {
        uint32_t fr = a->log_frames ? a->log_frames : 1;
        aos_hal_log(TAG, "%u.%u fps | draw %u.%u ms avg, %u max | %u%% of the screen a frame | parts %d",
                    (unsigned)(a->fps10 / 10), (unsigned)(a->fps10 % 10), (unsigned)(a->draw_us / fr),
                    (unsigned)(a->draw_us * 10 / fr % 10),
                    (unsigned)a->draw_max, (unsigned)(a->push_px * 100u / (fr * (uint32_t)(VT_W * VT_H))), a->nparts);
        a->log_frames = 0;
        a->draw_us = a->draw_max = 0;
        a->push_px = 0;
        a->log_t0 = n32;
    }
}

/* -------------------------------------------------------------------------- */
/* Life cycle                                                                  */

static bool vt_back(aos_app_t *self, void *inst)
{
    (void)self;
    vt_app_t *a = (vt_app_t *)inst;
    /* 'leaving': our own exit goes through aos_ui_back(), which asks us first */
    if (!a || a->leaving || a->closing) return false;
    return vt_menu_back(a);
}

static void vt_hide(aos_app_t *self, void *inst)
{
    (void)self;
    vt_app_t *a = (vt_app_t *)inst;
    if (!a) return;
    /* leaving mid-game does not lose the game: it pauses */
    if (a->screen == SCR_GAME && !a->over && a->panel_kind == PANEL_NONE) vt_set_paused(a, true);
    a->hidden = true;
}

static void vt_show(aos_app_t *self, void *inst)
{
    (void)self;
    vt_app_t *a = (vt_app_t *)inst;
    if (!a) return;
    a->hidden = false;
    a->prev_ms = 0;
}

static void free_all(vt_app_t *a)
{
    free(a->bg);
    free(a->fb);
    free(a->rose);
    free(a->g.undo);
    free(a);
}

static void *vt_create(aos_app_t *self, lv_obj_t *root)
{
    (void)self;
    uint32_t heap_int = 0, heap_psram = 0;
    aos_hal_heap_info(&heap_int, &heap_psram);
    aos_hal_log(TAG, "opening | internal %u B, psram %u B", (unsigned)heap_int, (unsigned)heap_psram);

    /* everything through malloc(), which sends anything over 1 KB to PSRAM */
    vt_app_t *a = (vt_app_t *)malloc(sizeof *a);
    if (!a) return NULL;
    memset(a, 0, sizeof *a);
    a->bg = (uint16_t *)malloc((size_t)VT_W * VT_H * 2);
    a->fb = (uint16_t *)malloc((size_t)VT_W * VT_H * 2);
    a->g.undo = (uint8_t *)malloc(vt_pz_undo_size() * VT_PZ_MAX_SEQ);
    if (!a->bg || !a->fb || !a->g.undo) {
        aos_hal_log(TAG, "out of memory");
        free_all(a);
        return NULL;
    }
    memset(a->fb, 0, (size_t)VT_W * VT_H * 2);
    vt_A = a;
    a->root = root;
    a->end_t = -1;
    prefs_load(a);
    vt_init(&a->g, VT_MODE_MARATHON, 1, 1);     /* the shapes, and a game to point at */
    vt_view_init(a);

    lv_obj_set_style_bg_color(root, lv_color_hex(0x0A090E), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);

    a->canvas = lv_canvas_create(root);
    lv_canvas_set_buffer(a->canvas, a->fb, VT_W, VT_H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_size(a->canvas, VT_W, VT_H);
    lv_obj_set_pos(a->canvas, 0, 0);
    lv_image_set_antialias(a->canvas, false);
    lv_obj_remove_flag(a->canvas, LV_OBJ_FLAG_CLICKABLE);

    /* the layer the finger plays on: the whole screen, under the buttons */
    a->touch = lv_obj_create(root);
    lv_obj_remove_style_all(a->touch);
    lv_obj_set_size(a->touch, VT_W, VT_H);
    lv_obj_set_pos(a->touch, 0, 0);
    lv_obj_remove_flag(a->touch, LV_OBJ_FLAG_SCROLLABLE);
    vt_input_attach(a);

    vt_view_hud_build(a);
    const vt_layout_t *L = &a->L;
    a->btn_pause = round_btn(a, LV_SYMBOL_PAUSE, 300, 344, 52, 52, on_pause);
    a->btn_undo = round_btn(a, LV_SYMBOL_REFRESH, 16, 262, 52, 52, on_undo);
    a->btn_hint = round_btn(a, LV_SYMBOL_EYE_OPEN, 16, 326, 52, 52, on_hint);
    (void)L;
    vt_menu_build(a);

    /* the gesture is listened for on the ROOT, which LVGL hands it to when
     * the root lacks GESTURE_BUBBLE: the runtime's swipe-back is off
     * (NO_SWIPE), and the chip's gestures come through the frame */
    lv_obj_remove_flag(root, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(root, gesture_cb, LV_EVENT_GESTURE, a);

    a->period = FRAME_MS;
    a->timer = lv_timer_create(frame, FRAME_MS, a);

    vt_go_title(a);

#ifdef AOS_SIM_BUILTIN
    /* Shortcuts for the simulator (getenv() is always NULL on the board):
     *   VT_MODE=0..2     starts that mode at once (0 maratón, 1 contrarreloj, 2 puzzle)
     *   VT_LEVEL=n       its level (the puzzle's, from 0)
     *   VT_DEMO=n        a bot places n pieces at once (a board to look at)
     *   VT_AUTO=1        the bot plays every piece, live, and starts again
     *   VT_SCENE=1|2     a stack with a vitral one drop away (2: no bar)
     *   VT_PZ_PLACE=n    places the first n pieces of a puzzle
     *   VT_SCREEN=pause|over|won|stuck|options|help|levels   straight into it
     *   VT_TILT=1        moving by tilt
     *   VT_REC=n         fake records, to see them on the title
     */
    {
        const char *env;
        int mode = -1, level = -1;
        static const char *const SW[] = { "VT_MODE", "VT_LEVEL", "VT_DEMO", "VT_AUTO", "VT_SCENE",
                                          "VT_PZ_PLACE", "VT_SCREEN", "VT_TILT", "VT_REC", "VT_CHECK", "VT_INPUT" };
        for (unsigned i = 0; i < sizeof SW / sizeof SW[0]; i++)
            if (getenv(SW[i])) a->no_save = true;
        if ((env = getenv("VT_TILT")) && env[0]) a->tilt = env[0] == '1';
        if ((env = getenv("VT_CHECK")) && env[0]) a->check = true;
        if ((env = getenv("VT_REC")) && env[0]) {
            a->hi_marathon = (uint32_t)atoi(env);
            a->hi_time = (uint32_t)atoi(env) / 2u;
            a->pz_open = 9;
            for (int i = 0; i < 8; i++) a->pz_stars[i] = (uint8_t)(1 + (i * 7) % 3);
            vt_go_title(a);
        }
        if ((env = getenv("VT_MODE")) && env[0]) mode = atoi(env);
        if ((env = getenv("VT_LEVEL")) && env[0]) level = atoi(env);
        if ((env = getenv("VT_AUTO")) && env[0]) {
            a->demo = 2;
            if (mode < 0) mode = 0;
        }
        const char *scr = getenv("VT_SCREEN");
        if (scr && !strcmp(scr, "levels")) {
            vt_go_levels(a);
        } else if (scr && !strcmp(scr, "options")) {
            vt_menu_show(a, PANEL_OPTIONS);
        } else if (scr && !strcmp(scr, "help")) {
            vt_menu_show(a, PANEL_HELP);
        } else if (scr && scr[0] && mode < 0) {
            mode = !strcmp(scr, "won") || !strcmp(scr, "stuck") ? 2 : 0;
        }
        if (mode >= 0 && mode <= 2) {
            if (mode == 2) vt_start(a, VT_MODE_PUZZLE, level >= 0 && level < VT_PZ_LEVELS ? level : 0);
            else vt_start(a, (vt_mode_t)mode, level >= 1 ? level : a->start_level);
            if ((env = getenv("VT_DEMO")) && env[0]) demo_run(a, atoi(env));
            if ((env = getenv("VT_SCENE")) && env[0]) scene_set(a, atoi(env));
            if ((env = getenv("VT_PZ_PLACE")) && env[0] && mode == 2) {
                vt_game_t *g = &a->g;
                int n = atoi(env);
                for (int k = 0; k < n && g->pz_i < g->pz_n && g->has_cur; k++) {
                    g->cur.x = g->pz_sol[g->pz_i].x;
                    g->cur.y = g->pz_sol[g->pz_i].y;
                    g->cur.rot = g->pz_sol[g->pz_i].rot;
                    vt_hard(g);
                    for (int t = 0; t < 30; t++) vt_tick(g, 17);
                    vt_events_clear(g);
                }
                a->board_all = true;
                a->previews_dirty = true;
            }
            vt_view_game(a);
            vt_hud_setup(a);
            if ((env = getenv("VT_INPUT")) && env[0]) vt_input_selftest(a);
            if (scr && !strcmp(scr, "pause")) {
                vt_set_paused(a, true);
            } else if (scr && (!strcmp(scr, "over") || !strcmp(scr, "won") || !strcmp(scr, "stuck"))) {
                vt_game_t *g = &a->g;
                if (!strcmp(scr, "over")) {
                    g->score = 12480;
                    g->lines = 37;
                    g->vitrals = 2;
                    g->level = 4;
                    g->state = VT_OVER;
                } else if (!strcmp(scr, "won")) {
                    g->state = VT_WON;
                    g->time_ms = 41000;
                } else {
                    g->state = VT_STUCK;
                }
                game_ended(a);
                a->end_t = -1;
                vt_menu_show(a, g->state == VT_WON ? PANEL_WON : g->state == VT_STUCK ? PANEL_STUCK : PANEL_OVER);
            }
        }
    }
#endif

    aos_hal_heap_info(&heap_int, &heap_psram);
    aos_hal_log(TAG, "ready | internal %u B, psram %u B | app %u B", (unsigned)heap_int, (unsigned)heap_psram,
                (unsigned)sizeof *a);
    return a;
}

static void vt_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    vt_app_t *a = (vt_app_t *)inst;
    if (!a) return;
    if (a->timer) lv_timer_delete(a->timer);
    /* the objects go HERE and not with the runtime: it calls destroy() and
     * only then deletes the root, so the last events of a finger still down
     * would reach callbacks with the context freed */
    a->closing = true;
    if (a->root) lv_obj_clean(a->root);
    vt_prefs_save(a);
    aos_hal_log(TAG, "closing | records %u / %u, puzzles open %u", (unsigned)a->hi_marathon,
                (unsigned)a->hi_time, (unsigned)a->pz_open);
    vt_menu_free();
    vt_A = NULL;
    free_all(a);
}

/* The launcher icon: a lancet window of lead, an oculus, two panes of
 * different colours and, at the bottom, a row of one colour: a vitral. */
static const uint8_t VITRAL_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, 0, -10, 58, 48, 27, AIC_C_LIT(0x26262E), 255),
    AIC_RECT(AIC_CENTER, 0, 16, 58, 40, 6, AIC_C_LIT(0x26262E), 255),
    AIC_RECT(AIC_CENTER, 0, -20, 17, 17, AIC_CIRCLE, AIC_C_LIT(0xFFE08A), 255),
    AIC_RECT(AIC_CENTER, -12, 1, 21, 18, 3, AIC_C_LIT(0xD8283F), 255),
    AIC_RECT(AIC_CENTER, 12, 1, 21, 18, 3, AIC_C_LIT(0x2F66F0), 255),
    AIC_RECT(AIC_CENTER, -16, 23, 13, 20, 3, AIC_C_LIT(0xF2A81E), 255),
    AIC_RECT(AIC_CENTER, 0, 23, 13, 20, 3, AIC_C_LIT(0xF2A81E), 255),
    AIC_RECT(AIC_CENTER, 16, 23, 13, 20, 3, AIC_C_LIT(0xF2A81E), 255),
    AIC_END
};

static bool vt_init_app(aos_app_t *app)
{
    app->desc.id = "demo.vitral";
    app->desc.name = "Vitral";              /* not wrapped: the menu translates it */
    app->desc.icon = LV_SYMBOL_IMAGE;       /* the fallback, if the blob were refused */
    app->desc.icon_vec = AOS_ICON_NONE;
    aos_icon_set_ops(app, VITRAL_ICON, sizeof VITRAL_ICON);
    app->desc.color_a = 0x1E2448;           /* night through the glass */
    app->desc.color_b = 0x0B0C18;
    app->desc.order = 160;
    /* NO_SWIPE and LONG_DRAG: a drag across the well is play, longer than
     * the runtime's 50 px, and must not lose its release */
    app->desc.flags = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN | AOS_APP_FLAG_NO_SWIPE |
                      AOS_APP_FLAG_LONG_DRAG;
    app->create = vt_create;
    app->destroy = vt_destroy;
    app->show = vt_show;
    app->hide = vt_hide;
    app->back = vt_back;
    return true;
}

AOS_APP_ENTRY(vt_init_app);
