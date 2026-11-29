/*
 * SUDOKU - the screens.
 *
 *   MENU      continue, the daily challenge, the four modes, themes, settings
 *   LEVELS    a mode's levels, with what each asks for and the best time
 *   WAIT      a board is being made (only when the stock had none)
 *   GAME      the canvas of sd_draw.c, the time, the line under the board,
 *             and its panels: the pause, a hint, the end
 *   THEMES    six palettes, bought with the coins the games pay
 *   SETTINGS  four switches and the streaks
 *
 * The menus are LVGL objects in a scrolling column (a few dozen objects,
 * built when the screen is shown and deleted when it goes). The game is one
 * canvas and a handful of labels.
 *
 * Every change of screen or panel is noted and done from the timer, never
 * from the event that asked for it: it deletes the object whose event is
 * being dispatched (APP-API, "Never call aos_ui_back() from an event
 * callback", the same trap one level down).
 */
#include "sd_app.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern int sd_draw_preview;
extern int sd_draw_pressed;

/* clang-format off */
const sd_theme_t SD_THEME[SD_THEMES] = {
    /* name, price, bg, board, line, box, given, user, note, err, sel, peer, same,
     * cage, hint, key, keytext, accent, text, dim */
    { N_("Noche"), 0, 0x000000,
      0x101217, 0x2A2E37, 0x7D879A, 0xF2F4F8, 0x5AB0FF, 0xAEB7C6, 0xFF5A52, 0x1F4C8C, 0x1A1F2A, 0x24406A,
      0xD9B043, 0xFFD54A, 0x1C1F26, 0xF2F4F8, 0x0A84FF, 0xFFFFFF, 0x8E8E93 },
    { N_("Papel"), 150, 0x000000,
      0xF4F1EA, 0xBDB8AE, 0x2B2B2B, 0x1A1A1A, 0x1F5FD0, 0x55524C, 0xE0352B, 0x9CC2FF, 0xDCE2EA, 0xB5CBEA,
      0x8A6420, 0xF0A400, 0x2A2A2E, 0xF4F1EA, 0x1F5FD0, 0xFFFFFF, 0x8E8E93 },
    { N_("Océano"), 300, 0x000000,
      0x06243A, 0x174463, 0x5FC4E8, 0xE6FBFF, 0x4FE0C8, 0x96C8DA, 0xFF6B6B, 0x1C6E8F, 0x0B3550, 0x15506E,
      0xFFD27F, 0xFFE066, 0x0C3350, 0xE6FBFF, 0x2BB8C8, 0xFFFFFF, 0x8EC3D6 },
    { N_("Bosque"), 450, 0x000000,
      0x14231A, 0x2A4231, 0x9CCB86, 0xF1F7E8, 0xF2C64A, 0xB4C9A6, 0xFF6A55, 0x3D6B33, 0x1C3123, 0x2E5230,
      0xF2B134, 0xFFD15A, 0x1E3324, 0xF1F7E8, 0x5FAE3E, 0xFFFFFF, 0xB4C9A6 },
    { N_("Madera"), 600, 0x000000,
      0xC99A63, 0x9C7044, 0x3A200C, 0x2A1608, 0x123E66, 0x4A2E16, 0xB32617, 0xF0C27A, 0xD8AE7A, 0xEBC48A,
      0x4A2C14, 0x7A1F00, 0x3A2414, 0xF7E8D4, 0xC9772A, 0xFFFFFF, 0xC8A988 },
    { N_("Neón"), 900, 0x000000,
      0x0E0820, 0x2A1A4A, 0x00E5FF, 0xFF4FE1, 0x5CF6FF, 0xB08CFF, 0xFF3355, 0x4A1F7A, 0x1A0F35, 0x3A1F66,
      0xFFE14D, 0xFFE14D, 0x170A2A, 0xF6E8FF, 0xD61FB8, 0xFFFFFF, 0xA58BC0 },
};
/* clang-format on */

const sd_theme_t *sd_theme(void)
{
    return &SD_THEME[sd_D.theme < SD_THEMES ? sd_D.theme : 0];
}

enum { SCR_NONE = -1, SCR_MENU = 0, SCR_LEVELS, SCR_WAIT, SCR_GAME, SCR_THEMES, SCR_SETTINGS };
enum { PANEL_NONE = 0, PANEL_PAUSE, PANEL_HINT, PANEL_WON };

/* the ids of the buttons, one callback for all */
enum {
    B_CONTINUE = 1, B_DAILY, B_MODE0, B_THEMES = B_MODE0 + SD_M_DAILY, B_SETTINGS,
    B_LEVEL0 = 20,
    B_CANCEL = 40,
    B_RESUME = 50, B_AUTONOTES, B_REDO, B_RESTART, B_TO_MENU,
    B_HINT_APPLY = 60, B_HINT_CLOSE, B_HINT_FLIP,
    B_AGAIN = 70,
    B_THEME0 = 80,
    B_SET0 = 100,
};

static struct {
    aos_app_t  *self;
    lv_obj_t   *root;
    lv_obj_t   *scr;            /* the screen's own objects                 */
    int         screen;
    int         go;             /* the screen to build on the next tick     */
    int         level_mode;     /* LEVELS: of which mode                    */
    lv_timer_t *timer;
    uint32_t    last_ms;
    int         pump_tick;
    bool        shown;
    /* game */
    lv_obj_t   *canvas, *lbl_time, *lbl_info;
    lv_obj_t   *panel;
    int         panel_kind, panel_req;
    bool        hint_top;       /* the hint's card sits at the top           */
    sd_step_t   hint;
    uint16_t    hint_cand[SD_MAXC];
    int         hint_req;       /* the hint button: compute on the tick     */
    bool        dirty;
    uint32_t    save_at;        /* when the game is due to the card, 0 none */
    uint32_t    shown_s;        /* the time label's second                  */
    int         press_hit;      /* what the finger went down on             */
    /* the toast */
    lv_obj_t   *toast;
    uint32_t    toast_until;
    /* wait */
    int         want_mode, want_level;
    uint32_t    want_daily;
    uint32_t    wait_t0;
    lv_obj_t   *lbl_wait;
    /* themes */
    uint16_t   *swatch[SD_THEMES];
    int         buy_pending;
} U;

static void build(int screen);
static void start_game(int mode, int level, uint32_t daily);

static uint32_t now_ms(void)
{
    return (uint32_t)aos_hal_uptime_ms();
}

static void fmt_time(char *out, size_t n, uint32_t s)
{
    if (s >= 3600) snprintf(out, n, "%u:%02u:%02u", (unsigned)(s / 3600), (unsigned)(s / 60 % 60), (unsigned)(s % 60));
    else snprintf(out, n, "%u:%02u", (unsigned)(s / 60), (unsigned)(s % 60));
}

/* ==========================================================================
 * Small builders
 * ========================================================================== */

static void on_button(lv_event_t *e);

static lv_obj_t *label(lv_obj_t *parent, const char *text, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

static lv_obj_t *box(lv_obj_t *parent, uint32_t color, int radius)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

/* A button: a rounded box that answers CLICKED with its id. */
static lv_obj_t *button(lv_obj_t *parent, int id, int w, int h, uint32_t color)
{
    lv_obj_t *b = box(parent, color, 16);
    lv_obj_set_size(b, w, h);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(b, LV_OPA_70, LV_STATE_PRESSED);
    lv_obj_add_event_cb(b, on_button, LV_EVENT_CLICKED, (void *)(intptr_t)id);
    return b;
}

/* A row of the menus: a title, a line under it, and something at the right. */
static lv_obj_t *row(lv_obj_t *parent, int id, const char *title, const char *sub, const char *right,
                     uint32_t color, uint32_t right_color)
{
    lv_obj_t *b = button(parent, id, 336, sub ? 64 : 54, color);
    lv_obj_t *t = label(b, title, aos_font_body, 0xFFFFFF);
    lv_obj_align(t, sub ? LV_ALIGN_TOP_LEFT : LV_ALIGN_LEFT_MID, 18, sub ? 9 : 0);
    if (sub) {
        lv_obj_t *s = label(b, sub, aos_font_small, 0xA8ADB8);
        lv_obj_align(s, LV_ALIGN_TOP_LEFT, 18, 36);
        lv_label_set_long_mode(s, LV_LABEL_LONG_DOT);
        lv_obj_set_size(s, right ? 250 : 300, lv_font_get_line_height(aos_font_small));
    }
    if (right) {
        lv_obj_t *r = label(b, right, aos_font_small, right_color);
        lv_obj_align(r, LV_ALIGN_RIGHT_MID, -16, 0);
    }
    return b;
}

/* The scrolling column the menus are built in. The bottom padding lets the
 * last row scroll up into the band the finger reaches. */
static lv_obj_t *column(lv_obj_t *parent)
{
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, SD_W, SD_H);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_top(c, 22, 0);
    lv_obj_set_style_pad_bottom(c, 80, 0);
    lv_obj_set_style_pad_row(c, 8, 0);
    lv_obj_set_scroll_dir(c, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(c, LV_SCROLLBAR_MODE_OFF);
    return c;
}

static lv_obj_t *header(lv_obj_t *parent, const char *title, bool coins)
{
    lv_obj_t *h = box(parent, 0x000000, 0);
    lv_obj_set_style_bg_opa(h, LV_OPA_TRANSP, 0);
    lv_obj_set_size(h, 320, 44);
    lv_obj_t *t = label(h, title, aos_font_title, 0xFFFFFF);
    lv_obj_align(t, coins ? LV_ALIGN_LEFT_MID : LV_ALIGN_CENTER, coins ? 8 : 0, 0);
    if (coins) {
        char b[24];
        snprintf(b, sizeof b, "%u", (unsigned)sd_D.coins);
        lv_obj_t *c = label(h, b, aos_font_body, 0xFFD54A);
        lv_obj_align(c, LV_ALIGN_RIGHT_MID, -8, 0);
        lv_obj_t *dot = box(h, 0xFFB800, LV_RADIUS_CIRCLE);
        lv_obj_set_size(dot, 16, 16);
        lv_obj_set_style_border_color(dot, lv_color_hex(0xFFE58A), 0);
        lv_obj_set_style_border_width(dot, 2, 0);
        lv_obj_align_to(dot, c, LV_ALIGN_OUT_LEFT_MID, -6, 0);
    }
    return h;
}

void sd_ui_toast(const char *msg)
{
    if (!U.root) return;
    if (U.toast) lv_obj_delete(U.toast);
    U.toast = box(U.root, 0x2C2C2E, 14);
    lv_obj_set_style_bg_opa(U.toast, LV_OPA_90, 0);
    lv_obj_set_style_pad_all(U.toast, 10, 0);
    lv_obj_set_size(U.toast, 300, LV_SIZE_CONTENT);
    lv_obj_t *l = label(U.toast, msg, aos_font_small, 0xFFFFFF);
    lv_obj_set_width(l, 280);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(U.toast, LV_ALIGN_TOP_MID, 0, 64);
    U.toast_until = now_ms() + 2500;
}

/* ==========================================================================
 * MENU and LEVELS
 * ========================================================================== */

static const char *weekday_name(int w)
{
    static const char *const N[7] = { N_("Domingo"), N_("Lunes"), N_("Martes"), N_("Miércoles"),
                                      N_("Jueves"), N_("Viernes"), N_("Sábado") };
    return _(N[w < 0 || w > 6 ? 0 : w]);
}

static void build_menu(lv_obj_t *s)
{
    lv_obj_t *c = column(s);
    header(c, _("Sudoku"), true);
    char sub[96], right[32];
    if (sd_G.active && !sd_G.won) {
        char t[16];
        fmt_time(t, sizeof t, sd_game_seconds());
        if (sd_G.mode == SD_M_DAILY) snprintf(sub, sizeof sub, "%s", _(SD_MODE_NAME[SD_M_DAILY]));
        else snprintf(sub, sizeof sub, "%s · %s", _(SD_MODE_NAME[sd_G.mode]), _(SD_LEVEL_NAME[sd_G.level]));
        row(c, B_CONTINUE, _("Continuar"), sub, t, sd_theme()->accent, 0xFFFFFF);
    }
    uint32_t ymd;
    int wday;
    if (sd_today(&ymd, &wday)) {
        int m, l;
        sd_daily_pick(ymd, wday, &m, &l);
        snprintf(sub, sizeof sub, "%s · %s %s", weekday_name(wday), _(SD_MODE_NAME[m]), _(SD_LEVEL_NAME[l]));
        bool done = sd_D.daily_done == ymd;
        if (done) {
            char t[16];
            fmt_time(t, sizeof t, sd_D.daily_time_s);
            snprintf(right, sizeof right, "%s", t);
        } else if (sd_D.daily_streak > 1 && sd_D.daily_done && sd_ymd_days(sd_D.daily_done) + 1 == sd_ymd_days(ymd)) {
            snprintf(right, sizeof right, _("racha %u"), (unsigned)sd_D.daily_streak);
        } else {
            right[0] = 0;
        }
        row(c, B_DAILY, _("Desafío del día"), sub, right[0] ? right : NULL, 0x3A2A10, done ? 0x30D158 : 0xFFD54A);
    } else {
        row(c, B_DAILY, _("Desafío del día"), _("Espera a que el reloj tenga hora"), NULL, 0x2A2418, 0);
    }
    static const char *const SUBS[SD_M_DAILY] = { N_("9×9, cinco niveles"), N_("Para empezar"),
                                                  N_("Sin repetir en las diagonales"),
                                                  N_("Jaulas que suman") };
    for (int m = 0; m < SD_M_DAILY; m++) row(c, B_MODE0 + m, _(SD_MODE_NAME[m]), _(SUBS[m]), NULL, 0x1C1F26, 0);
    row(c, B_THEMES, _("Temas"), NULL, LV_SYMBOL_RIGHT, 0x1C1F26, 0x8E8E93);
    row(c, B_SETTINGS, _("Ajustes"), NULL, LV_SYMBOL_RIGHT, 0x1C1F26, 0x8E8E93);
}

static void build_levels(lv_obj_t *s)
{
    int m = U.level_mode;
    lv_obj_t *c = column(s);
    header(c, _(SD_MODE_NAME[m]), false);
    for (int l = 0; l < SD_MODE_LEVELS[m]; l++) {
        const sd_stat_t *st = &sd_D.st[m][l];
        char right[32];
        right[0] = 0;
        if (st->best_s) fmt_time(right, sizeof right, st->best_s);
        static const uint32_t TINT[SD_LEVELS] = { 0x173A22, 0x1B2F45, 0x3A2A10, 0x3D1A1A, 0x2E1A40 };
        row(c, B_LEVEL0 + l, _(SD_LEVEL_NAME[l]), sd_level_techs(m, l), right[0] ? right : NULL, TINT[l],
            0xFFD54A);
    }
}

/* ==========================================================================
 * WAIT
 * ========================================================================== */

static void build_wait(lv_obj_t *s)
{
    lv_obj_t *t = label(s, _("Armando el tablero"), aos_font_title, 0xFFFFFF);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 110);
    char b[96];
    if (U.want_daily) snprintf(b, sizeof b, "%s", _(SD_MODE_NAME[SD_M_DAILY]));
    else snprintf(b, sizeof b, "%s · %s", _(SD_MODE_NAME[U.want_mode]), _(SD_LEVEL_NAME[U.want_level]));
    lv_obj_t *m = label(s, b, aos_font_body, 0xA8ADB8);
    lv_obj_align(m, LV_ALIGN_TOP_MID, 0, 156);
    U.lbl_wait = label(s, "", aos_font_body, 0xFFD54A);
    lv_obj_align(U.lbl_wait, LV_ALIGN_TOP_MID, 0, 196);
    lv_obj_t *hint = label(s, _("El próximo ya va a estar listo"), aos_font_small, 0x8E8E93);
    lv_obj_align(hint, LV_ALIGN_TOP_MID, 0, 236);
    lv_obj_t *bt = button(s, B_CANCEL, 200, 54, 0x2C2C2E);
    lv_obj_align(bt, LV_ALIGN_TOP_MID, 0, 300);
    lv_obj_t *bl = label(bt, _("Cancelar"), aos_font_body, 0xFFFFFF);
    lv_obj_center(bl);
}

/* ==========================================================================
 * GAME
 * ========================================================================== */

static void refresh_labels(void)
{
    if (!U.lbl_time) return;
    char t[16];
    fmt_time(t, sizeof t, sd_game_seconds());
    lv_label_set_text(U.lbl_time, t);
    U.shown_s = sd_game_seconds();
    char b[128];
    const char *name = sd_G.mode == SD_M_DAILY ? _(SD_MODE_NAME[SD_M_DAILY]) : _(SD_MODE_NAME[sd_G.mode]);
    char lv[48];
    if (sd_G.mode == SD_M_DAILY) {
        int dm = sd_shape.ncages ? SD_M_KILLER : sd_shape.diag ? SD_M_DIAG : SD_M_CLASSIC;
        snprintf(lv, sizeof lv, "%s %s", _(SD_MODE_NAME[dm]), _(SD_LEVEL_NAME[sd_G.puz.level % SD_LEVELS]));
    } else {
        snprintf(lv, sizeof lv, "%s", _(SD_LEVEL_NAME[sd_G.level]));
    }
    if (sd_G.mistakes == 1) snprintf(b, sizeof b, _("%s · %s · 1 error"), name, lv);
    else if (sd_G.mistakes) snprintf(b, sizeof b, _("%s · %s · %u errores"), name, lv, (unsigned)sd_G.mistakes);
    else snprintf(b, sizeof b, "%s · %s", name, lv);
    lv_label_set_text(U.lbl_info, b);
}

static void redraw(void)
{
    if (U.screen != SCR_GAME || !U.canvas) return;
    sd_draw_all();
    lv_obj_invalidate(U.canvas);
    refresh_labels();
    U.dirty = false;
}

void sd_ui_board_changed(void)
{
    U.dirty = true;
    U.save_at = now_ms() + 1500;
}

static void act_on_cell(int c)
{
    if (sd_G.won) return;
    if (c == sd_G.sel && sd_C.pad != SD_PAD_NONE) {
        sd_C.pad = SD_PAD_NONE;             /* the chosen cell again: closes the pad */
        return;
    }
    sd_G.sel = (int8_t)c;
    if (sd_G.val[c]) sd_G.digit = sd_G.val[c];
    if (sd_G.puz.given[c]) sd_C.pad = SD_PAD_NONE;
    else sd_draw_open_pad();
}

static void act_on_key(int d)
{
    int c = sd_G.sel;
    if (c < 0) return;
    if (d == 0) {
        sd_game_erase();
        return;
    }
    sd_game_input(d);
    /* a digit placed closes the pad; notes keep it open for the next one */
    if (!sd_G.notes_mode && sd_G.val[c]) sd_C.pad = SD_PAD_NONE;
}

static void act_on_bar(int b)
{
    switch (b) {
    case SD_BAR_MENU: U.panel_req = PANEL_PAUSE; break;
    case SD_BAR_NOTES: sd_G.notes_mode = !sd_G.notes_mode; break;
    case SD_BAR_UNDO:
        sd_game_undo();
        sd_C.pad = SD_PAD_NONE;
        break;
    case SD_BAR_HINT: U.hint_req = 1; break;
    default: break;
    }
}

static void on_canvas(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (U.panel_kind != PANEL_NONE) return;
    lv_indev_t *in = lv_indev_active();
    lv_point_t p = { 0, 0 };
    if (in) lv_indev_get_point(in, &p);
    int hit = sd_draw_hit(p.x, p.y);
    if (getenv("SD_TRACE") && code != LV_EVENT_PRESSING)
        aos_hal_log(SD_TAG, "touch %d at %d,%d hit %d (start %d, pressed %d)", (int)code, (int)p.x, (int)p.y, hit,
                    U.press_hit, sd_draw_pressed);
    if (code == LV_EVENT_PRESSED) {
        U.press_hit = hit;
        if (hit >= 0 && hit < SD_HIT_KEY) sd_draw_preview = hit;
        else if (hit >= SD_HIT_KEY) sd_draw_pressed = hit;
        U.dirty = true;
    } else if (code == LV_EVENT_PRESSING) {
        if (U.press_hit >= 0 && U.press_hit < SD_HIT_KEY) {
            /* following the finger over the board; over the pad it stays */
            if (hit >= 0 && hit < SD_HIT_KEY && hit != sd_draw_preview) {
                sd_draw_preview = hit;
                U.dirty = true;
            }
        } else if (U.press_hit >= SD_HIT_KEY) {
            int want = hit == U.press_hit ? hit : -1;
            if (want != sd_draw_pressed) {
                sd_draw_pressed = want;
                U.dirty = true;
            }
        }
    } else if (code == LV_EVENT_RELEASED) {
        int start = U.press_hit;
        U.press_hit = SD_HIT_NONE;
        if (start >= 0 && start < SD_HIT_KEY) {
            int c = sd_draw_preview;
            sd_draw_preview = -1;
            if (c >= 0) act_on_cell(c);
        } else if (start >= SD_HIT_BAR && sd_draw_pressed == start) {
            sd_draw_pressed = -1;
            act_on_bar(start - SD_HIT_BAR);
        } else if (start >= SD_HIT_KEY && sd_draw_pressed == start) {
            sd_draw_pressed = -1;
            act_on_key(start - SD_HIT_KEY);
        }
        sd_draw_pressed = -1;
        U.dirty = true;
    } else if (code == LV_EVENT_PRESS_LOST) {
        U.press_hit = SD_HIT_NONE;
        sd_draw_preview = -1;
        sd_draw_pressed = -1;
        U.dirty = true;
    }
}

static void build_game(lv_obj_t *s)
{
    sd_draw_layout();
    if (!sd_C.buf) sd_C.buf = (uint16_t *)malloc((size_t)SD_W * SD_H * 2);
    if (!sd_C.buf) {
        label(s, _("Sin memoria"), aos_font_body, 0xFF453A);
        return;
    }
    sd_C.pad = SD_PAD_NONE;
    sd_C.hint = NULL;
    sd_draw_preview = sd_draw_pressed = -1;
    U.canvas = lv_canvas_create(s);
    lv_canvas_set_buffer(U.canvas, sd_C.buf, SD_W, SD_H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(U.canvas, 0, 0);
    lv_obj_add_flag(U.canvas, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(U.canvas, on_canvas, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(U.canvas, on_canvas, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(U.canvas, on_canvas, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(U.canvas, on_canvas, LV_EVENT_PRESS_LOST, NULL);

    U.lbl_time = label(s, "", aos_font_body, sd_theme()->text);
    lv_obj_set_width(U.lbl_time, 96);
    lv_obj_set_style_text_align(U.lbl_time, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(U.lbl_time, LV_ALIGN_TOP_MID, 0, 18);
    U.lbl_info = label(s, "", aos_font_small, 0xA8ADB8);
    lv_obj_set_width(U.lbl_info, 300);
    lv_label_set_long_mode(U.lbl_info, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(U.lbl_info, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(U.lbl_info, LV_ALIGN_TOP_MID, 0, 404);
    redraw();
}

/* ---- the panels ------------------------------------------------------------- */

static void close_panel(void)
{
    if (U.panel) lv_obj_delete(U.panel);
    U.panel = NULL;
    U.panel_kind = PANEL_NONE;
    sd_C.hint = NULL;
    sd_C.hint_cand = NULL;
    U.dirty = true;
}

static lv_obj_t *veil(void)
{
    lv_obj_t *v = box(U.scr, 0x000000, 0);
    lv_obj_set_size(v, SD_W, SD_H);
    lv_obj_set_style_bg_opa(v, LV_OPA_80, 0);
    lv_obj_add_flag(v, LV_OBJ_FLAG_CLICKABLE);     /* eats the touches meant for the board */
    return v;
}

static lv_obj_t *panel_button(lv_obj_t *parent, int id, const char *text, int w, uint32_t color)
{
    lv_obj_t *b = button(parent, id, w, 50, color);
    lv_obj_t *l = label(b, text, aos_font_body, 0xFFFFFF);
    lv_obj_center(l);
    return b;
}

static void open_pause(void)
{
    U.panel = veil();
    U.panel_kind = PANEL_PAUSE;
    lv_obj_t *t = label(U.panel, _("Pausa"), aos_font_title, 0xFFFFFF);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 26);
    static const char *const W[5] = { N_("Seguir"), N_("Notas automáticas"), N_("Rehacer"), N_("Empezar de nuevo"),
                                      N_("Salir al menú") };
    static const uint8_t ID[5] = { B_RESUME, B_AUTONOTES, B_REDO, B_RESTART, B_TO_MENU };
    for (int k = 0; k < 5; k++) {
        uint32_t col = k == 0 ? sd_theme()->accent : 0x2C2C2E;
        bool off = (ID[k] == B_REDO && sd_G.nundo >= sd_G.ntop);
        lv_obj_t *b = panel_button(U.panel, ID[k], _(W[k]), 300, col);
        lv_obj_align(b, LV_ALIGN_TOP_MID, 0, 74 + k * 60);
        if (off) lv_obj_set_style_bg_opa(b, LV_OPA_40, 0);
    }
}

static void hint_card(void);

static void open_hint(void)
{
    sd_C.pad = SD_PAD_NONE;
    if (!sd_game_hint(&U.hint, U.hint_cand)) {
        sd_ui_toast(_("No hay nada que sugerir"));
        return;
    }
    sd_C.hint = &U.hint;
    sd_C.hint_cand = U.hint_cand;
    if (U.hint.cell >= 0) sd_G.sel = U.hint.cell;
    /* the card goes where it hides fewer of the cells the hint is about:
     * at the top it covers rows 0-3 of a 9x9 (0-2 of a 6x6), at the bottom
     * rows 5-8 (3-5) */
    int n = sd_shape.n, top = 0, bottom = 0;
    for (int c = 0; c < sd_shape.ncells; c++) {
        bool in = U.hint.cell == c;
        for (int k = 0; !in && k < U.hint.ncells; k++) in = U.hint.cells[k] == c;
        for (int k = 0; !in && k < U.hint.nelim; k++) in = U.hint.elim_cell[k] == c;
        for (int k = 0; !in && k < U.hint.nchain; k++) in = (U.hint.chain[k] >> 4) == c;
        if (!in) continue;
        int r = c / n;
        if (r < (n == 9 ? 4 : 3)) top++;
        if (r >= (n == 9 ? 5 : 3)) bottom++;
    }
    U.hint_top = top < bottom;
    hint_card();
}

/* The card: at the bottom it covers the last four rows and runs into the
 * strip that is only read, its buttons on top, in reach; at the top it
 * covers the bar and the first rows, its buttons below the text. A tap on
 * the text moves it to the other half. */
static void hint_card(void)
{
    lv_obj_t *p = box(U.scr, 0x15171C, 22);
    U.panel = p;
    U.panel_kind = PANEL_HINT;
    lv_obj_set_style_border_color(p, lv_color_hex(sd_theme()->hint), 0);
    lv_obj_set_style_border_width(p, 2, 0);
    lv_obj_set_size(p, SD_W - 8, 204);
    lv_obj_set_pos(p, 4, U.hint_top ? -20 : 248);
    lv_obj_add_flag(p, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(p, on_button, LV_EVENT_CLICKED, (void *)(intptr_t)B_HINT_FLIP);
    char text[360];
    sd_hint_text(&U.hint, text, sizeof text);
    int text_y = U.hint_top ? 32 : 64, btn_y = U.hint_top ? 148 : 8;
    lv_obj_t *t = label(p, sd_tech_name(U.hint.tech), aos_font_body, sd_theme()->hint);
    lv_obj_set_pos(t, 20, text_y);
    lv_obj_t *x = label(p, text, aos_font_small, 0xE8EAF0);
    lv_obj_set_width(x, SD_W - 52);
    lv_label_set_long_mode(x, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(x, 20, text_y + 26);
    if (U.hint_top) {
        lv_obj_set_height(x, 86);
        lv_label_set_long_mode(x, LV_LABEL_LONG_DOT);
    }
    lv_obj_t *a = panel_button(p, B_HINT_APPLY, _("Aplicar"), 160, sd_theme()->accent);
    lv_obj_set_pos(a, 14, btn_y);
    lv_obj_t *c = panel_button(p, B_HINT_CLOSE, _("Cerrar"), 160, 0x2C2C2E);
    lv_obj_set_pos(c, SD_W - 8 - 14 - 160 - 4, btn_y);
    U.dirty = true;
}

void sd_ui_won(void)
{
    U.panel_req = PANEL_WON;
}

static void open_won(void)
{
    sd_C.pad = SD_PAD_NONE;
    U.panel = veil();
    U.panel_kind = PANEL_WON;
    lv_obj_set_style_bg_opa(U.panel, LV_OPA_70, 0);
    lv_obj_t *card = box(U.panel, 0x15171C, 24);
    lv_obj_align(card, LV_ALIGN_TOP_MID, 0, 40);
    lv_obj_t *t = label(card, _("¡Resuelto!"), aos_font_title, 0x30D158);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 14);
    char b[64], tm[16];
    fmt_time(tm, sizeof tm, sd_game_seconds());
    if (sd_G.record) snprintf(b, sizeof b, _("%s · récord"), tm);
    else snprintf(b, sizeof b, "%s", tm);
    lv_obj_t *l = label(card, b, aos_font_body, sd_G.record ? 0xFFD54A : 0xFFFFFF);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 54);
    /* what the coins came from */
    static const char *const WHY[6] = { N_("Tablero"), N_("Sin pistas"), N_("Sin errores"), N_("A tiempo"),
                                        N_("Sin ayudas"), N_("Racha") };
    int y = 92;
    for (int k = 0; k < 6; k++) {
        if (!sd_G.pay[k]) continue;
        lv_obj_t *w = label(card, _(WHY[k]), aos_font_small, 0xA8ADB8);
        lv_obj_set_pos(w, 40, y);
        snprintf(b, sizeof b, "+%u", (unsigned)sd_G.pay[k]);
        lv_obj_t *v = label(card, b, aos_font_small, 0xFFD54A);
        lv_obj_align(v, LV_ALIGN_TOP_RIGHT, -40, y);
        y += 22;
    }
    lv_obj_t *line = box(card, 0x3A3A3C, 0);
    lv_obj_set_size(line, 256, 1);
    lv_obj_set_pos(line, 40, y + 4);
    lv_obj_t *w = label(card, _("Monedas"), aos_font_body, 0xFFFFFF);
    lv_obj_set_pos(w, 40, y + 12);
    snprintf(b, sizeof b, "+%u", (unsigned)sd_G.coins_won);
    lv_obj_t *v = label(card, b, aos_font_body, 0xFFD54A);
    lv_obj_align(v, LV_ALIGN_TOP_RIGHT, -40, y + 12);
    y += 44;
    /* the buttons at the card's foot, which ends above 390 */
    lv_obj_set_size(card, 336, y + 70);
    lv_obj_t *again = panel_button(card, B_AGAIN, _("Otro"), 146, sd_theme()->accent);
    lv_obj_align(again, LV_ALIGN_BOTTOM_LEFT, 14, -12);
    lv_obj_t *menu = panel_button(card, B_TO_MENU, _("Menú"), 146, 0x2C2C2E);
    lv_obj_align(menu, LV_ALIGN_BOTTOM_RIGHT, -14, -12);
}

/* ==========================================================================
 * THEMES and SETTINGS
 * ========================================================================== */

#define SWATCH 54

static void build_themes(lv_obj_t *s)
{
    lv_obj_t *c = column(s);
    header(c, _("Temas"), true);
    for (int k = 0; k < SD_THEMES; k++) {
        const sd_theme_t *t = &SD_THEME[k];
        bool owned = (sd_D.owned >> k) & 1;
        char right[48];
        uint32_t rc = 0xFFD54A;
        if (k == sd_D.theme) {
            snprintf(right, sizeof right, "%s", _("En uso"));
            rc = 0x30D158;
        } else if (owned) {
            snprintf(right, sizeof right, "%s", _("Usar"));
            rc = 0xFFFFFF;
        } else if (U.buy_pending == k) {
            snprintf(right, sizeof right, "%s", _("¿Comprar?"));
        } else {
            snprintf(right, sizeof right, "%u", (unsigned)t->price);
            if (sd_D.coins < t->price) rc = 0x8E8E93;
        }
        lv_obj_t *b = button(c, B_THEME0 + k, 336, 70, k == sd_D.theme ? 0x22303F : 0x1C1F26);
        if (!U.swatch[k]) U.swatch[k] = (uint16_t *)malloc(SWATCH * SWATCH * 2);
        if (U.swatch[k]) {
            sd_draw_swatch(U.swatch[k], SWATCH, SWATCH, k);
            lv_obj_t *cv = lv_canvas_create(b);
            lv_canvas_set_buffer(cv, U.swatch[k], SWATCH, SWATCH, LV_COLOR_FORMAT_RGB565);
            lv_obj_align(cv, LV_ALIGN_LEFT_MID, 10, 0);
            lv_obj_remove_flag(cv, LV_OBJ_FLAG_CLICKABLE);
        }
        lv_obj_t *n = label(b, _(t->name), aos_font_body, 0xFFFFFF);
        lv_obj_align(n, LV_ALIGN_LEFT_MID, 80, 0);
        lv_obj_t *r = label(b, right, aos_font_small, rc);
        lv_obj_align(r, LV_ALIGN_RIGHT_MID, -16, 0);
    }
}

static bool *setting_ptr(int k)
{
    switch (k) {
    case 0: return &sd_D.mark_errors;
    case 1: return &sd_D.hl_peers;
    case 2: return &sd_D.auto_clean;
    default: return &sd_D.awake;
    }
}

static void apply_awake(void)
{
    if (!U.self) return;
    if (sd_D.awake) U.self->desc.flags |= AOS_APP_FLAG_KEEP_AWAKE;
    else U.self->desc.flags &= ~AOS_APP_FLAG_KEEP_AWAKE;
}

static void build_settings(lv_obj_t *s)
{
    lv_obj_t *c = column(s);
    header(c, _("Ajustes"), false);
    static const char *const T[4] = { N_("Marcar errores"), N_("Resaltar vecinas"), N_("Limpiar notas"),
                                      N_("Pantalla encendida") };
    static const char *const S[4] = { N_("Sin marcarlos se gana más"), N_("Fila, columna y caja"),
                                      N_("Lo puesto sale de las notas"), N_("Gasta más batería") };
    for (int k = 0; k < 4; k++) {
        bool on = *setting_ptr(k);
        row(c, B_SET0 + k, _(T[k]), _(S[k]), on ? _("Sí") : _("No"), 0x1C1F26, on ? 0x30D158 : 0x8E8E93);
    }
    char b[200];
    snprintf(b, sizeof b, _("Días seguidos ganando: %u (récord %u)\nMonedas ganadas: %u"), (unsigned)sd_D.streak,
             (unsigned)sd_D.best_streak, (unsigned)sd_D.coins_total);
    lv_obj_t *l = label(c, b, aos_font_small, 0x8E8E93);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
}

/* ==========================================================================
 * The buttons
 * ========================================================================== */

static void start_game(int mode, int level, uint32_t daily)
{
    sd_packed_t *p = (sd_packed_t *)malloc(sizeof(sd_packed_t));
    if (!p) return;
    if (sd_gen_take(mode, level, daily, p)) {
        sd_game_new(daily ? SD_M_DAILY : mode, daily ? 0 : level, daily, p);
        if (daily) sd_G.level = 0;
        U.go = SCR_GAME;
    } else {
        U.want_mode = mode;
        U.want_level = level;
        U.want_daily = daily;
        U.wait_t0 = now_ms();
        U.go = SCR_WAIT;
    }
    free(p);
}

static void on_button(lv_event_t *e)
{
    int id = (int)(intptr_t)lv_event_get_user_data(e);
    if (id == B_CONTINUE) {
        U.go = SCR_GAME;
    } else if (id == B_DAILY) {
        uint32_t ymd;
        int wday;
        if (!sd_today(&ymd, &wday)) return;
        if (sd_D.daily_done == ymd) {
            sd_ui_toast(_("Ya está resuelto. Mañana hay otro."));
            return;
        }
        if (sd_G.active && sd_G.daily == ymd) {
            U.go = SCR_GAME;
            return;
        }
        int m, l;
        sd_daily_pick(ymd, wday, &m, &l);
        start_game(m, l, ymd);
    } else if (id >= B_MODE0 && id < B_MODE0 + SD_M_DAILY) {
        U.level_mode = id - B_MODE0;
        U.go = SCR_LEVELS;
    } else if (id == B_THEMES) {
        U.buy_pending = -1;
        U.go = SCR_THEMES;
    } else if (id == B_SETTINGS) {
        U.go = SCR_SETTINGS;
    } else if (id >= B_LEVEL0 && id < B_LEVEL0 + SD_LEVELS) {
        start_game(U.level_mode, id - B_LEVEL0, 0);
    } else if (id == B_CANCEL) {
        sd_gen_cancel();
        U.go = U.want_daily ? SCR_MENU : SCR_LEVELS;
    } else if (id == B_RESUME) {
        U.panel_req = -1;
    } else if (id == B_AUTONOTES) {
        sd_game_autonotes();
        U.panel_req = -1;
    } else if (id == B_REDO) {
        sd_game_redo();
        U.panel_req = -1;
    } else if (id == B_RESTART) {
        sd_game_restart();
        U.panel_req = -1;
    } else if (id == B_TO_MENU) {
        U.go = SCR_MENU;
    } else if (id == B_HINT_APPLY) {
        sd_step_t st = U.hint;
        U.panel_req = -1;
        sd_game_hint_apply(&st);
    } else if (id == B_HINT_CLOSE) {
        U.panel_req = -1;
    } else if (id == B_HINT_FLIP) {
        /* a tap on the card's text moves it to the other half */
        U.panel_req = -2;
    } else if (id == B_AGAIN) {
        int m = sd_G.mode, l = sd_G.level;
        if (m == SD_M_DAILY) U.go = SCR_MENU;
        else start_game(m, l, 0);
    } else if (id >= B_THEME0 && id < B_THEME0 + SD_THEMES) {
        int k = id - B_THEME0;
        if ((sd_D.owned >> k) & 1) {
            sd_D.theme = (uint8_t)k;
            sd_data_save();
        } else if (sd_D.coins < SD_THEME[k].price) {
            char b[96];
            snprintf(b, sizeof b, _("Faltan %u monedas"), (unsigned)(SD_THEME[k].price - sd_D.coins));
            sd_ui_toast(b);
            return;
        } else if (U.buy_pending == k) {
            sd_D.coins -= SD_THEME[k].price;
            sd_D.owned |= 1u << k;
            sd_D.theme = (uint8_t)k;
            U.buy_pending = -1;
            sd_data_save();
        } else {
            U.buy_pending = k;
        }
        U.go = SCR_THEMES;
    } else if (id >= B_SET0 && id < B_SET0 + 4) {
        bool *p = setting_ptr(id - B_SET0);
        *p = !*p;
        apply_awake();
        sd_data_save();
        U.go = SCR_SETTINGS;
    }
}

/* ==========================================================================
 * Screens, the timer, the life cycle
 * ========================================================================== */

static void free_swatches(void)
{
    for (int k = 0; k < SD_THEMES; k++) {
        free(U.swatch[k]);
        U.swatch[k] = NULL;
    }
}

static void build(int screen)
{
    /* the game leaving goes to the card first */
    if (U.screen == SCR_GAME && sd_G.active) sd_game_save();
    if (U.toast) {
        lv_obj_delete(U.toast);
        U.toast = NULL;
    }
    if (U.scr) lv_obj_delete(U.scr);
    U.scr = NULL;
    U.canvas = U.lbl_time = U.lbl_info = U.panel = U.lbl_wait = NULL;
    U.panel_kind = PANEL_NONE;
    U.panel_req = U.hint_req = 0;
    sd_C.hint = NULL;
    if (U.screen == SCR_THEMES) free_swatches();
    if (screen == SCR_GAME && !sd_G.active && !sd_G.won) screen = SCR_MENU;

    U.screen = screen;
    U.scr = lv_obj_create(U.root);
    lv_obj_remove_style_all(U.scr);
    lv_obj_set_size(U.scr, SD_W, SD_H);
    lv_obj_set_style_bg_color(U.scr, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(U.scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(U.scr, LV_OBJ_FLAG_SCROLLABLE);
    switch (screen) {
    case SCR_LEVELS: build_levels(U.scr); break;
    case SCR_WAIT: build_wait(U.scr); break;
    case SCR_GAME: build_game(U.scr); break;
    case SCR_THEMES: build_themes(U.scr); break;
    case SCR_SETTINGS: build_settings(U.scr); break;
    default: build_menu(U.scr); break;
    }
}

static void timer_cb(lv_timer_t *t)
{
    (void)t;
    uint32_t now = now_ms();
    uint32_t dt = now - U.last_ms;
    U.last_ms = now;
    if (dt > 1000) dt = 1000;

    /* the generator: every 200 ms is plenty, and right away when a board
     * was asked for */
    if (++U.pump_tick >= 4 || U.screen == SCR_WAIT) {
        U.pump_tick = 0;
        sd_gen_pump();
    }

    if (U.go != SCR_NONE) {
        int g = U.go;
        U.go = SCR_NONE;
        build(g);
    }
    if (U.toast && now >= U.toast_until) {
        lv_obj_delete(U.toast);
        U.toast = NULL;
    }

    if (U.screen == SCR_WAIT) {
        sd_packed_t *p = (sd_packed_t *)malloc(sizeof(sd_packed_t));
        if (p && sd_gen_poll(p)) {
            sd_game_new(U.want_daily ? SD_M_DAILY : U.want_mode, U.want_daily ? 0 : U.want_level, U.want_daily, p);
            build(SCR_GAME);
        } else if (U.lbl_wait) {
            char b[32];
            snprintf(b, sizeof b, "%u s", (unsigned)((now - U.wait_t0) / 1000));
            lv_label_set_text(U.lbl_wait, b);
        }
        free(p);
        return;
    }
    if (U.screen != SCR_GAME) return;

    if (U.panel_req) {
        int r = U.panel_req;
        U.panel_req = 0;
        if (r == -2) {
            /* the hint's card to the other half, the same hint */
            if (U.panel) lv_obj_delete(U.panel);
            U.hint_top = !U.hint_top;
            hint_card();
        } else {
            if (U.panel) close_panel();
            if (r == PANEL_PAUSE) open_pause();
            else if (r == PANEL_WON) open_won();
        }
    }
    if (U.hint_req) {
        U.hint_req = 0;
        if (U.panel) close_panel();
        open_hint();
    }
    /* the clock runs while the board is in sight */
    if (U.shown && U.panel_kind != PANEL_PAUSE && sd_G.active && !sd_G.won) {
        sd_game_tick(dt);
        if (sd_game_seconds() != U.shown_s) refresh_labels();
    }
    if (U.dirty) redraw();
    if (U.save_at && now >= U.save_at) {
        U.save_at = 0;
        if (sd_G.active) sd_game_save();
    }
}

void sd_ui_create(lv_obj_t *root, aos_app_t *self)
{
    memset(&U, 0, sizeof U);
    U.root = root;
    U.self = self;
    U.screen = SCR_NONE;
    U.go = SCR_NONE;
    U.buy_pending = -1;
    U.press_hit = SD_HIT_NONE;
    U.shown = true;
    U.last_ms = now_ms();
    apply_awake();
    /* a game in course opens straight on its board */
    build(sd_G.active && !sd_G.won ? SCR_GAME : SCR_MENU);
    U.timer = lv_timer_create(timer_cb, 50, NULL);
    /* SD_START=mode,level: a new game of that mode and level at once;
     * SD_SCREEN=n: open on that screen (2 wait, 4 themes, 5 settings) */
    const char *st = getenv("SD_START");
    int m = 0, l = 0;
    if (st && sscanf(st, "%d,%d", &m, &l) == 2 && m >= 0 && m < SD_M_DAILY && l >= 0 && l < SD_MODE_LEVELS[m])
        start_game(m, l, 0);
    /* SD_STEPS=n: the solver plays n steps first (to reach a hint worth a
     * picture); they leave no trace in the counters */
    const char *steps = getenv("SD_STEPS");
    for (int k = steps ? atoi(steps) : 0; k > 0 && sd_G.active && !sd_G.won; k--) {
        sd_step_t h;
        if (!sd_game_hint(&h, NULL)) break;
        sd_game_hint_apply(&h);
        sd_G.hints = 0;
        sd_G.nundo = sd_G.ntop = 0;
    }
    const char *sc = getenv("SD_SCREEN");
    if (sc) U.go = atoi(sc);
}

void sd_ui_destroy(void)
{
    if (U.timer) lv_timer_delete(U.timer);
    U.timer = NULL;
    if (sd_G.active) sd_game_save();
    if (U.toast) lv_obj_delete(U.toast);
    U.toast = NULL;
    if (U.scr) lv_obj_delete(U.scr);
    U.scr = NULL;
    free_swatches();
    free(sd_C.buf);
    sd_C.buf = NULL;
}

bool sd_ui_back(void)
{
    switch (U.screen) {
    case SCR_GAME:
        if (U.panel_kind == PANEL_HINT || U.panel_kind == PANEL_PAUSE) {
            U.panel_req = -1;
            return true;
        }
        if (sd_C.pad != SD_PAD_NONE) {
            sd_C.pad = SD_PAD_NONE;
            U.dirty = true;
            return true;
        }
        U.go = SCR_MENU;
        return true;
    case SCR_WAIT:
        sd_gen_cancel();
        U.go = U.want_daily ? SCR_MENU : SCR_LEVELS;
        return true;
    case SCR_LEVELS:
    case SCR_THEMES:
    case SCR_SETTINGS:
        U.go = SCR_MENU;
        return true;
    default:
        return false;
    }
}

void sd_ui_show(void)
{
    U.shown = true;
    U.last_ms = now_ms();
}

void sd_ui_hide(void)
{
    U.shown = false;
    if (sd_G.active) sd_game_save();
}
