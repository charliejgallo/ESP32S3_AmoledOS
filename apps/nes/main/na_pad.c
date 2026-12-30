/*
 * AmoledOS - NES: the game screen. The picture on top, blitted from the
 * worker's slots; the pad below; the pause menu over the picture.
 *
 * The pad, everything level on purpose: the touch chip pairs two fingers
 * cleanly side by side and can swap their X on the ↗↙ diagonal
 * (docs/GESTURES.md), so the cross and the buttons share one height.
 *
 *      x  10..122   the cross, centre (66, 340). The finger that lands on
 *                   it keeps it until it lifts and steers by its angle from
 *                   the centre: eight ways, a small dead centre. With a
 *                   button held too, its height is worked out from both
 *                   fingers' (aos_cross.h).
 *      x 128..198   SELECT, START and MENU, one above the other.
 *      x 209..347   B (240) and A (316). The finger follows between them
 *                   (rolling from B to A works), and a thumb on the seam,
 *                   x 270..286, presses both. Decided by X only, which is
 *                   what the chip gets right.
 *
 * That is the pad's own layout. The menu offers two more, with a bigger pad
 * (aos_padview.h): a smaller picture above it, or the pad over the picture.
 *
 * Everything clickable ends above y 395, where the glass stops reading;
 * below it there is only a status line to read.
 */
#include "aos_app.h"
#include "aos_hal.h"
#include "aos_ui.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_gesture.h"
#include "aos_cross.h"
#include "lvgl.h"

#include "na_app.h"
#include "na_port.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef AOS_SIM
#define PANEL_SWAP      false
#else
#define PANEL_SWAP      true        /* the panel is big-endian */
#endif

#define PAD_Y           NA_H
#define DPAD_X          66
#define DPAD_Y          340
#define DPAD_ARM        56          /* centre to the end of an arm */
#define DPAD_W          40          /* an arm's width */
#define DPAD_DEAD       12
#define THUMB_LOW       0           /* with a button held: aos_cross_dirs() */
#define THUMB_BAND      18
#define DPAD_RIGHT_EDGE 124         /* fingers left of this hold the cross */
#define MID_RIGHT_EDGE  204         /* ... then SELECT/START/MENU */
#define MID_X           128
#define MID_W           70
#define SELECT_Y        290
#define START_Y         326
#define MENU_Y          362
#define MID_H           28
#define BTN_R           31
#define B_X             240
#define A_X             316
#define BOTH_X0         270         /* the seam between B and A */
#define BOTH_X1         286
#define MIN_PRESS_MS    50          /* three frames: a quick tap is seen */
#define STATUS_MS       2500

#define C_BODY          0x2C2C30
#define C_BODY_LIT      0x5A5A62
#define C_PIP           0x48484E
#define C_PIP_LIT       0xF2F2F2
#define C_RED           0x8E1222
#define C_RED_LIT       0xF0303E
#define C_PILL          0x3A3A40
#define C_PILL_LIT      0x8A8A94

static const uint8_t PART_BIT[NA_PAD_PARTS] = {
    NA_UP, NA_DOWN, NA_LEFT, NA_RIGHT, NA_B, NA_A, NA_SELECT, NA_START,
};

/* --------------------------------------------------------------------------
 * Drawing the pad
 * -------------------------------------------------------------------------- */

static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, int radius, uint32_t color)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static void box_text(lv_obj_t *o, const char *text, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *l = lv_label_create(o);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_center(l);
}

static uint32_t part_color(int i, bool lit)
{
    if (i < 4) return lit ? C_PIP_LIT : C_PIP;
    if (i < 6) return lit ? C_RED_LIT : C_RED;
    return lit ? C_PILL_LIT : C_PILL;
}

/* The picture's corner and size on the glass. */
static lv_area_t picture(const app_t *a)
{
    lv_area_t r = { 0, 0, NA_W - 1, NA_H - 1 };
    if (a->view == AOS_PADVIEW_SMALL) {
        lv_area_set(&r, (AOS_SCREEN_W - NA_SMALL_W) / 2, 2,
                    (AOS_SCREEN_W + NA_SMALL_W) / 2 - 1, 2 + NA_SMALL_H - 1);
    } else if (a->view == AOS_PADVIEW_OVER) {
        r.y1 = 30;
        r.y2 = 30 + NA_H - 1;
    }
    return r;
}

static int cross_x(const app_t *a) { return a->view ? AOS_PADVIEW_CROSS_X : DPAD_X; }
static int pad_y(const app_t *a)   { return a->view ? aos_padview_center_y(a->view) : DPAD_Y; }

static void build_pad(app_t *a)
{
    const bool big = a->view != AOS_PADVIEW_NORMAL;
    const int cx = cross_x(a), arm = big ? AOS_PADVIEW_ARM : DPAD_ARM;
    const int wide = big ? AOS_PADVIEW_ARM_W : DPAD_W;
    const int r = big ? AOS_PADVIEW_BTN_R : BTN_R;
    const int bx = big ? AOS_PADVIEW_B_X : B_X, ax = big ? AOS_PADVIEW_A_X : A_X;
    int cy = pad_y(a);

    if (a->pad) lv_obj_delete(a->pad);
    a->pad = box(a->game, 0, 0, AOS_SCREEN_W, AOS_SCREEN_H, 0, 0);
    lv_obj_set_style_bg_opa(a->pad, LV_OPA_TRANSP, 0);
    lv_obj_move_to_index(a->pad, a->canvas ? 1 : 0);    /* under the messages, the touch and the menu */
    memset(a->part_lit, 0, sizeof a->part_lit);

    lv_obj_t *g = a->pad;
    if (a->view == AOS_PADVIEW_OVER) {
        /* only what is below the picture: push_frame() draws the rest into it */
        int top = picture(a).y2 + 1;
        g = box(a->pad, 0, top, AOS_SCREEN_W, AOS_SCREEN_H - top, 0, 0);
        lv_obj_set_style_bg_opa(g, LV_OPA_TRANSP, 0);
        cy -= top;
    }

    /* the cross: two bars, and a pip at the end of each arm that lights */
    box(g, cx - arm, cy - wide / 2, arm * 2, wide, 8, C_BODY);
    box(g, cx - wide / 2, cy - arm, wide, arm * 2, 8, C_BODY);
    box(g, cx - 9, cy - 9, 18, 18, LV_RADIUS_CIRCLE, 0x202024);
    const int pip = 14, off = arm - 16;
    a->part[0] = box(g, cx - pip / 2, cy - off - pip / 2, pip, pip, 4, C_PIP);
    a->part[1] = box(g, cx - pip / 2, cy + off - pip / 2, pip, pip, 4, C_PIP);
    a->part[2] = box(g, cx - off - pip / 2, cy - pip / 2, pip, pip, 4, C_PIP);
    a->part[3] = box(g, cx + off - pip / 2, cy - pip / 2, pip, pip, 4, C_PIP);

    a->part[4] = box(g, bx - r, cy - r, r * 2, r * 2, LV_RADIUS_CIRCLE, C_RED);
    box_text(a->part[4], "B", aos_font_title, 0xF4E6E6);
    a->part[5] = box(g, ax - r, cy - r, r * 2, r * 2, LV_RADIUS_CIRCLE, C_RED);
    box_text(a->part[5], "A", aos_font_title, 0xF4E6E6);

    /* SELECT and START are the console's own names, as printed on it. In the
     * middle one above the other, or in a strip of their own */
    static const int own_y[3] = { SELECT_Y, START_Y, MENU_Y };
    for (int i = 0; i < 3; i++) {
        int h = big ? AOS_PADVIEW_PILL_H : MID_H;
        lv_obj_t *m = box(a->pad, big ? AOS_PADVIEW_PILL_X(i) : MID_X,
                          big ? aos_padview_strip_y(a->view) : own_y[i],
                          big ? AOS_PADVIEW_PILL_W : MID_W, h, h / 2, i == 2 ? 0x1E1E22 : C_PILL);
        if (i < 2) {
            a->part[6 + i] = m;
            box_text(m, i ? "START" : "SELECT", aos_font_small, 0xD0D0D8);
        } else {
            lv_obj_set_style_border_color(m, lv_color_hex(C_PILL), 0);
            lv_obj_set_style_border_width(m, 2, 0);
            box_text(m, _("MENÚ"), aos_font_small, 0xA0A0A8);
        }
    }
}

/* The view of a->view: the picture's size and place, and the pad. */
static void view_apply(app_t *a)
{
    lv_area_t r = picture(a);
    na_view(a->view == AOS_PADVIEW_SMALL);
    if (a->canvas) {
        memset(a->cv, 0, (size_t)NA_W * NA_H * 2);
        lv_canvas_set_buffer(a->canvas, a->cv, lv_area_get_width(&r), lv_area_get_height(&r),
                             LV_COLOR_FORMAT_RGB565);
        lv_obj_set_pos(a->canvas, r.x1, r.y1);
    }
    build_pad(a);
}

static void part_lit(app_t *a, int i, bool on)
{
    if (a->part_lit[i] == on) return;
    a->part_lit[i] = on;
    lv_obj_set_style_bg_color(a->part[i], lv_color_hex(part_color(i, on)), 0);
}

/* --------------------------------------------------------------------------
 * Fingers
 * -------------------------------------------------------------------------- */

static int claim(const app_t *a, int x, int y)
{
    if (a->view != AOS_PADVIEW_NORMAL) {
        static const int pills[3] = { NA_OWN_SELECT, NA_OWN_START, NA_OWN_MENU };
        int pill = 0;
        switch (aos_padview_at(a->view, x, y, &pill)) {
        case AOS_PADVIEW_AT_CROSS:   return NA_OWN_DPAD;
        case AOS_PADVIEW_AT_BUTTONS: return NA_OWN_AB;
        case AOS_PADVIEW_AT_PILL:    return pills[pill];
        default:                     return NA_OWN_NONE;
        }
    }
    if (y < PAD_Y - 4) return NA_OWN_NONE;          /* the picture */
    if (x < DPAD_RIGHT_EDGE) return NA_OWN_DPAD;
    if (x < MID_RIGHT_EDGE) {
        if (y < (SELECT_Y + MID_H + START_Y) / 2) return NA_OWN_SELECT;
        if (y < (START_Y + MID_H + MENU_Y) / 2) return NA_OWN_START;
        return NA_OWN_MENU;
    }
    return NA_OWN_AB;
}

static uint8_t bits_for(const app_t *a, int own, int x)
{
    switch (own) {
    case NA_OWN_AB:
        if (a->fown[0] == NA_OWN_DPAD || a->fown[1] == NA_OWN_DPAD) x += AOS_CROSS_PULL;
        if (x < (a->view ? AOS_PADVIEW_BOTH_X0 : BOTH_X0)) return NA_B;
        if (x < (a->view ? AOS_PADVIEW_BOTH_X1 : BOTH_X1)) return NA_A | NA_B;
        return NA_A;
    case NA_OWN_SELECT: return NA_SELECT;
    case NA_OWN_START:  return NA_START;
    default:            return 0;
    }
}

/* The cross, eight ways by angle. The other finger, if any, is needed for the
 * height: called on every pass, with the cross held or not. */
static uint8_t cross_bits(app_t *a)
{
    int c = -1, k = -1;                 /* the finger on the cross, on a button */
    for (int i = 0; i < 2; i++) {
        if (a->fown[i] == NA_OWN_DPAD) c = i;
        else if (a->fown[i] != NA_OWN_NONE) k = i;
    }
    float y = aos_cross_height(&a->cross, c >= 0, c >= 0 ? a->fy[c] : 0,
                               k >= 0, k >= 0 ? a->fy[k] : 0, pad_y(a));
    if (c < 0) return 0;
    int h, v;
    uint8_t b = 0;
    aos_cross_dirs(&a->cross, a->fx[c] - cross_x(a), y - pad_y(a), DPAD_DEAD, THUMB_LOW, THUMB_BAND, &h, &v);
    if (h) b |= h < 0 ? NA_LEFT : NA_RIGHT;
    if (v) b |= v < 0 ? NA_UP : NA_DOWN;
    return b;
}

/* Gives the console the union of what the fingers press, each bit held
 * at least MIN_PRESS_MS so a quick tap lasts a few frames, and lights the
 * pad to match. */
static void pad_apply(app_t *a)
{
    /* here and not as each finger moves: the button also depends on the other */
    for (int i = 0; i < 2; i++) a->fbits[i] = bits_for(a, a->fown[i], (int)a->fx[i]);
    uint8_t want = a->fbits[0] | a->fbits[1] | cross_bits(a);
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    for (int b = 0; b < 8; b++) {
        uint8_t m = (uint8_t)(1u << b);
        if ((want & m) && !(a->sent & m)) a->bit_ms[b] = now;
        if (!(want & m) && (a->sent & m) && now - a->bit_ms[b] < MIN_PRESS_MS) want |= m;
    }
    if (want != a->sent) {
        a->sent = want;
        na_pad(want);
    }
    for (int i = 0; i < NA_PAD_PARTS; i++) part_lit(a, i, (want & PART_BIT[i]) != 0);
}

static void pad_release_all(app_t *a)
{
    for (int i = 0; i < 2; i++) {
        a->fid[i] = 0;
        a->fown[i] = NA_OWN_NONE;
        a->fbits[i] = 0;
    }
    memset(&a->cross, 0, sizeof a->cross);
    a->single_owner = NA_OWN_NONE;
    a->sent = 0;
    na_pad(0);
    for (int i = 0; i < NA_PAD_PARTS; i++) part_lit(a, i, false);
}

/* A finger in slot i is at (x, y): down, moved, or (down false) up. */
static void finger(app_t *a, int i, bool down, bool landed, int x, int y)
{
    if (!down) {
        a->fown[i] = NA_OWN_NONE;
        a->fbits[i] = 0;
        return;
    }
    if (landed) {
        a->fown[i] = claim(a, x, y);
        if (a->fown[i] == NA_OWN_MENU) {
            a->fown[i] = NA_OWN_NONE;
            a->fbits[i] = 0;
            na_play_menu_toggle(a);
            return;
        }
    }
    a->fx[i] = (float)x;
    a->fy[i] = (float)y;
}

static void pad_poll(app_t *a)
{
    aos_touch_point_t pts[2];
    aos_touch_points(pts);
    for (int i = 0; i < 2 && a->mode == NA_MODE_GAME; i++) {
        uint8_t id = pts[i].down ? pts[i].id : 0;
        bool landed = id && id != a->fid[i];
        a->fid[i] = id;
        finger(a, i, id != 0, landed, (int)pts[i].x, (int)pts[i].y);
    }
    if (a->mode == NA_MODE_GAME) pad_apply(a);
}

static void touch_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED && a->exit_on_tap) {
        a->exit_on_tap = false;
        na_play_stop(a);
        na_library_show(a);
        return;
    }
    if (a->multi || a->mode != NA_MODE_GAME) return;   /* polled: pad_poll() */

    lv_indev_t *indev = lv_indev_active();
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    if (code == LV_EVENT_PRESSED) {
        finger(a, 0, true, true, p.x, p.y);
    } else if (code == LV_EVENT_PRESSING) {
        finger(a, 0, true, false, p.x, p.y);
    } else {
        finger(a, 0, false, false, 0, 0);
    }
    if (a->mode == NA_MODE_GAME) pad_apply(a);
}

/* --------------------------------------------------------------------------
 * Messages
 * -------------------------------------------------------------------------- */

static void show_msg(app_t *a, const char *text, bool tap_to_leave)
{
    lv_label_set_text(a->msg, text);
    lv_obj_remove_flag(a->msg, LV_OBJ_FLAG_HIDDEN);
    a->exit_on_tap = tap_to_leave;
}

/* The core's errors are keys for _() made on the worker's side; listed
 * here so the catalogs know them. */
static const char *const CORE_ERRORS[] = {
    N_("No se pudo abrir el archivo"), N_("No es un juego de NES"),
    N_("El archivo es demasiado grande"), N_("No hay memoria"),
    N_("Mapper %d no soportado"), N_("No se pudo cargar el juego"),
};

static void show_error(app_t *a)
{
    const char *key = na_error();
    char line[120];
    if (strcmp(key, CORE_ERRORS[4]) == 0) {
        snprintf(line, sizeof line, _("Mapper %d no soportado"), na_error_mapper());
    } else {
        snprintf(line, sizeof line, "%s", key[0] ? _(key) : _("No se pudo cargar el juego"));
    }
    char text[200];
    snprintf(text, sizeof text, "%s\n\n%s", line, _("Tocá para volver"));
    show_msg(a, text, true);
}

static void show_status(app_t *a, const char *text)
{
    lv_label_set_text(a->status, text);
    a->status_until = (uint32_t)aos_hal_uptime_ms() + STATUS_MS;
}

/* --------------------------------------------------------------------------
 * Sound
 * -------------------------------------------------------------------------- */

static void sound_open(app_t *a)
{
    if (a->spk_open || a->spk_closing) return;
    a->spk_open = aos_hal_spk_open(NA_RATE);
    if (a->spk_open) na_sound(true);
    else aos_hal_log("nes", "no speaker: playing silent");
}

static void sound_close(app_t *a)
{
    if (!a->spk_open) return;
    na_sound(false);
    a->spk_closing = true;          /* closed once the worker is quiet */
}

static void sound_tick(app_t *a)
{
    if (a->spk_closing && na_sound_quiet()) {
        aos_hal_spk_close();
        a->spk_open = false;
        a->spk_closing = false;
    }
    if (a->sound_on && !a->spk_open && !a->spk_closing && a->running
        && a->mode == NA_MODE_GAME && na_state() == NA_RUNNING) {
        sound_open(a);
    }
}

/* --------------------------------------------------------------------------
 * The menu
 * -------------------------------------------------------------------------- */

static const char *const VIEWS[AOS_PADVIEW_N] = {
    N_("Vista: normal"), N_("Vista: pantalla chica"), N_("Vista: controles encima"),
};

static void menu_refresh(app_t *a)
{
    bool have = na_file_exists(a->state_path);
    if (have) lv_obj_remove_state(a->menu_load, LV_STATE_DISABLED);
    else lv_obj_add_state(a->menu_load, LV_STATE_DISABLED);
    lv_label_set_text(lv_obj_get_child(a->menu_sound, 0),
                      a->sound_on ? _("Sonido: sí") : _("Sonido: no"));
    lv_label_set_text(lv_obj_get_child(a->menu_view, 0), _(VIEWS[a->view]));
}

static void menu_close(app_t *a)
{
    lv_obj_add_flag(a->menu, LV_OBJ_FLAG_HIDDEN);
    /* drawn away now: LVGL's redraw of that area would otherwise land on
     * top of the next blitted frame */
    lv_refr_now(NULL);
    a->mode = NA_MODE_GAME;
    na_pause(false);
}

static void menu_open(app_t *a)
{
    if (!a->running) return;
    a->mode = NA_MODE_MENU;
    na_pause(true);
    pad_release_all(a);
    menu_refresh(a);
    lv_obj_remove_flag(a->menu, LV_OBJ_FLAG_HIDDEN);
}

void na_play_menu_toggle(app_t *a)
{
    if (a->mode == NA_MODE_MENU) menu_close(a);
    else if (a->mode == NA_MODE_GAME) menu_open(a);
}

static void send_cmd(app_t *a, na_cmd_t cmd)
{
    if (a->cmd_pending || !na_command(cmd)) return;
    a->cmd_pending = true;
    a->cmd = cmd;
}

enum { MI_RESUME = 0, MI_SAVE, MI_LOAD, MI_SOUND, MI_VIEW, MI_RESET, MI_QUIT, MI_N };

static void menu_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    int item = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    switch (item) {
    case MI_RESUME:
        menu_close(a);
        break;
    case MI_SAVE:
        send_cmd(a, NA_CMD_SAVE);
        menu_close(a);
        break;
    case MI_LOAD:
        send_cmd(a, NA_CMD_LOAD);
        menu_close(a);
        break;
    case MI_SOUND:
        a->sound_on = !a->sound_on;
        aos_hal_pref_set_i32("nes_sound", a->sound_on ? 1 : 0);
        if (!a->sound_on) sound_close(a);
        menu_refresh(a);
        break;
    case MI_VIEW:                       /* the pad changes behind the menu, at once */
        a->view = (a->view + 1) % AOS_PADVIEW_N;
        aos_hal_pref_set_i32("nes_view", a->view);
        view_apply(a);
        menu_refresh(a);
        break;
    case MI_RESET:
        send_cmd(a, NA_CMD_RESET);
        menu_close(a);
        break;
    case MI_QUIT:
        lv_obj_add_flag(a->menu, LV_OBJ_FLAG_HIDDEN);
        na_play_stop(a);
        na_library_show(a);
        break;
    default:
        break;
    }
}

static void build_menu(app_t *a)
{
    a->menu = lv_obj_create(a->game);
    lv_obj_remove_style_all(a->menu);
    lv_obj_set_pos(a->menu, 24, 6);
    lv_obj_set_size(a->menu, AOS_SCREEN_W - 48, MI_N * 42 + 18);
    lv_obj_set_style_bg_color(a->menu, AOS_C_CARD, 0);
    lv_obj_set_style_bg_opa(a->menu, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(a->menu, 18, 0);
    lv_obj_set_style_border_color(a->menu, AOS_C_CARD2, 0);
    lv_obj_set_style_border_width(a->menu, 2, 0);
    lv_obj_set_style_pad_all(a->menu, 10, 0);
    lv_obj_set_style_pad_row(a->menu, 6, 0);
    lv_obj_set_flex_flow(a->menu, LV_FLEX_FLOW_COLUMN);
    lv_obj_remove_flag(a->menu, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(a->menu, LV_OBJ_FLAG_CLICKABLE);    /* eats the taps between items */

    static const char *const labels[MI_N] = {
        N_("Seguir"), N_("Guardar partida"), N_("Cargar partida"),
        N_("Sonido: sí"), N_("Vista: normal"), N_("Reiniciar"), N_("Salir del juego"),
    };
    for (int i = 0; i < MI_N; i++) {
        lv_obj_t *b = lv_obj_create(a->menu);
        lv_obj_remove_style_all(b);
        lv_obj_set_size(b, LV_PCT(100), 36);
        lv_obj_set_style_radius(b, 10, 0);
        lv_obj_set_style_bg_color(b, i == MI_RESUME ? AOS_C_ACCENT : AOS_C_CARD2, 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_60, LV_STATE_PRESSED);
        lv_obj_set_style_opa(b, LV_OPA_40, LV_STATE_DISABLED);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_user_data(b, (void *)(intptr_t)i);
        lv_obj_add_event_cb(b, menu_cb, LV_EVENT_CLICKED, a);
        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, _(labels[i]));
        lv_obj_set_style_text_font(l, aos_font_body, 0);
        lv_obj_set_style_text_color(l, AOS_C_TEXT, 0);
        lv_obj_center(l);
        if (i == MI_LOAD) a->menu_load = b;
        if (i == MI_SOUND) a->menu_sound = b;
        if (i == MI_VIEW) a->menu_view = b;
    }
    lv_obj_add_flag(a->menu, LV_OBJ_FLAG_HIDDEN);
}

/* --------------------------------------------------------------------------
 * The screen
 * -------------------------------------------------------------------------- */

static void build_game(app_t *a)
{
    a->game = lv_obj_create(a->root);
    lv_obj_remove_style_all(a->game);
    lv_obj_set_size(a->game, AOS_SCREEN_W, AOS_SCREEN_H);
    lv_obj_remove_flag(a->game, LV_OBJ_FLAG_SCROLLABLE);

    a->cv = (uint16_t *)malloc((size_t)NA_W * NA_H * 2);
    if (a->cv) {
        memset(a->cv, 0, (size_t)NA_W * NA_H * 2);
        a->canvas = lv_canvas_create(a->game);
        lv_obj_remove_flag(a->canvas, LV_OBJ_FLAG_CLICKABLE);
    }

    view_apply(a);

    a->status = lv_label_create(a->game);
    lv_obj_set_width(a->status, AOS_SCREEN_W - 40);
    lv_obj_set_style_text_align(a->status, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(a->status, aos_font_small, 0);
    lv_obj_set_style_text_color(a->status, AOS_C_DIM, 0);
    lv_label_set_long_mode(a->status, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(a->status, lv_font_get_line_height(aos_font_small));
    lv_obj_set_pos(a->status, 20, 410);
    lv_label_set_text(a->status, "");

    a->msg = lv_label_create(a->game);
    lv_obj_set_width(a->msg, AOS_SCREEN_W - 40);
    lv_obj_set_pos(a->msg, 20, 60);
    lv_label_set_long_mode(a->msg, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(a->msg, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(a->msg, AOS_C_TEXT, 0);
    lv_obj_set_style_text_font(a->msg, aos_font_body, 0);
    lv_obj_remove_flag(a->msg, LV_OBJ_FLAG_CLICKABLE);

    a->touch = lv_obj_create(a->game);
    lv_obj_remove_style_all(a->touch);
    lv_obj_set_size(a->touch, AOS_SCREEN_W, AOS_SCREEN_H);
    lv_obj_add_flag(a->touch, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(a->touch, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(a->touch, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(a->touch, touch_cb, LV_EVENT_PRESSED, a);
    lv_obj_add_event_cb(a->touch, touch_cb, LV_EVENT_PRESSING, a);
    lv_obj_add_event_cb(a->touch, touch_cb, LV_EVENT_RELEASED, a);
    lv_obj_add_event_cb(a->touch, touch_cb, LV_EVENT_PRESS_LOST, a);

    build_menu(a);                  /* above the touch layer: it takes taps */
}

void na_play_start(app_t *a, const char *file)
{
    if (!a->game) build_game(a);
    a->multi = aos_gesture_multitouch();
    na_library_hide(a);
    lv_obj_remove_flag(a->game, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(a->menu, LV_OBJ_FLAG_HIDDEN);
    a->mode = NA_MODE_GAME;
    pad_release_all(a);
    lv_label_set_text(a->status, "");
    if (a->cv) {
        memset(a->cv, 0, (size_t)NA_W * NA_H * 2);
        lv_obj_invalidate(a->canvas);
    }

    snprintf(a->playing, sizeof a->playing, "%s", file);
    aos_hal_pref_set_str("nes_last", file);
    char rom[192], save[192];
    const char *dot = strrchr(file, '.');
    na_game_path(rom, sizeof rom, NULL, file, dot ? dot : "");
    na_game_path(save, sizeof save, "saves", file, ".sav");
    na_game_path(a->state_path, sizeof a->state_path, "states", file, ".st0");
    aos_hal_log("nes", "playing %s", rom);

    a->shown_any = false;
    a->exit_on_tap = false;
    a->cmd_pending = false;
    a->log_ms = 0;
    show_msg(a, _("Cargando..."), false);
    a->running = na_start(rom, save, a->state_path, PANEL_SWAP);
    if (!a->running) {
        show_error(a);
    }
}

void na_play_stop(app_t *a)
{
    if (!a->game) return;
    na_sound(false);
    na_stop();                          /* waits; writes the battery save */
    if (a->spk_open) aos_hal_spk_close();
    a->spk_open = false;
    a->spk_closing = false;
    a->running = false;
    pad_release_all(a);
    lv_obj_add_flag(a->game, LV_OBJ_FLAG_HIDDEN);
}

static void push_frame(app_t *a)
{
    bool small;
    const uint16_t *f = na_frame_take(&small);
    if (!f) return;
    if (small != (a->view == AOS_PADVIEW_SMALL)) {      /* drawn before the view changed */
        na_frame_blitted();
        return;
    }
    lv_area_t r = picture(a);
    int w = lv_area_get_width(&r), h = lv_area_get_height(&r);
    if (a->view == AOS_PADVIEW_OVER) {
        /* the slot is ours until na_frame_blitted() of the next one */
        aos_padview_over((uint16_t *)f, r.x1, r.y1, w, h, PANEL_SWAP,
                         (a->sent >> 4 & 15u) | (a->sent & NA_B ? 16u : 0) | (a->sent & NA_A ? 32u : 0),
                         lv_color_to_u16(lv_color_hex(0x8A8A94)), lv_color_to_u16(lv_color_hex(0xFFFFFF)),
                         lv_color_to_u16(lv_color_hex(C_RED_LIT)), lv_color_to_u16(lv_color_hex(0xFFC0C4)));
    }
    if (!a->shown_any) {
        /* the "loading" label goes before the first blit, drawn away now:
         * LVGL's own redraw of that area would land on top of the frame */
        a->shown_any = true;
        lv_obj_add_flag(a->msg, LV_OBJ_FLAG_HIDDEN);
        lv_refr_now(NULL);
    }
    if (!aos_hal_display_blit(r.x1, r.y1, w, h, f)) {
        /* the simulator (or the panel asleep): through the canvas */
        if (a->cv) {
            memcpy(a->cv, f, (size_t)w * h * 2);
            lv_obj_invalidate(a->canvas);
        }
    }
    na_frame_blitted();
    a->blits++;
}

static void command_tick(app_t *a)
{
    if (!a->cmd_pending) return;
    int r = na_command_result();
    if (r < 0) return;
    a->cmd_pending = false;
    const char *text = "";
    if (a->cmd == NA_CMD_SAVE)       text = r ? _("Partida guardada") : _("No se pudo guardar");
    else if (a->cmd == NA_CMD_LOAD)  text = r ? _("Partida cargada") : _("No se pudo cargar");
    else if (a->cmd == NA_CMD_RESET) text = _("Juego reiniciado");
    show_status(a, text);
}

static void log_tick(app_t *a)
{
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    uint32_t emu, drawn, busy;
    na_counters(&emu, &drawn, &busy);
    if (!a->log_ms) {
        a->log_ms = now;
        a->log_emu = emu;
        a->log_drawn = drawn;
        a->log_busy = busy;
        a->log_blits = a->blits;
        return;
    }
    uint32_t dt = now - a->log_ms;
    if (dt < 5000) return;
    uint32_t fe = (emu - a->log_emu) * 10000 / dt;
    uint32_t fd = (drawn - a->log_drawn) * 10000 / dt;
    uint32_t fb = (a->blits - a->log_blits) * 10000 / dt;
    uint32_t pb = (busy - a->log_busy) * 100 / dt;
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log("nes", "%u.%u fps emulated, %u.%u drawn, %u.%u shown | worker busy %u%% "
                "| internal %u B, psram %u B",
                (unsigned)(fe / 10), (unsigned)(fe % 10), (unsigned)(fd / 10), (unsigned)(fd % 10),
                (unsigned)(fb / 10), (unsigned)(fb % 10), (unsigned)pb,
                (unsigned)hi, (unsigned)hp);
    a->log_ms = now;
    a->log_emu = emu;
    a->log_drawn = drawn;
    a->log_busy = busy;
    a->log_blits = a->blits;
}

void na_play_frame(app_t *a)
{
    sound_tick(a);
    if (a->status_until && (int32_t)((uint32_t)aos_hal_uptime_ms() - a->status_until) > 0) {
        a->status_until = 0;
        lv_label_set_text(a->status, "");
    }
    if (!a->running) return;

    na_state_t st = na_state();
    if (st == NA_ERROR) {
        a->running = false;
        pad_release_all(a);
        show_error(a);
        return;
    }
    command_tick(a);
    if (a->mode == NA_MODE_GAME && a->multi) pad_poll(a);
    if (a->mode != NA_MODE_MENU) push_frame(a);
    if (st == NA_RUNNING) log_tick(a);
}
