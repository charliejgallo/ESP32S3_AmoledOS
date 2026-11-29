/*
 * VITRAL - the panels
 *
 * The title's modes, the puzzle's levels, options, how to play, pause and
 * the three ends (game over, a puzzle won, a puzzle that ran out of
 * pieces). P4OS made each panel when it opened and drove it with a pad as
 * well as the finger; here every panel is built ONCE with the app and only
 * shown, hidden and filled: rebuilding objects is what costs on the board
 * and never on the Mac (HANDOFF-APPS, "Objetos LVGL").
 *
 * The title and the levels are words over the canvas, which draws the rose
 * window and the stone tiles with their stars; the other panels darken the
 * game under them.
 *
 * Boxes are fixed and their labels cut with dots: these are absolute
 * positions, and German grows.
 */
#include "vt_app.h"

#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_ui.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GOLD    0xD9B45A
#define LIGHT   0xF2D58A
#define INK     0xF4EEDC
#define STONE   0x24212C
#define STONE_P 0x3E3846
#define RIM     0x8A7346

/* the panels' parts that change */
static lv_obj_t *s_opt[4];
static lv_obj_t *s_pause_btn[5];
static lv_obj_t *s_over_title, *s_over_score, *s_over_rec, *s_over_stats;
static lv_obj_t *s_won_star[3], *s_won_time;

/* two stars of 40x40 in ARGB8888, drawn once */
#define STAR_PX 40
static uint32_t *s_star_px[2];
static lv_image_dsc_t s_star[2];

/* -------------------------------------------------------------------------- */
/* Pieces                                                                      */

static lv_obj_t *make_panel(vt_app_t *a, int opa)
{
    lv_obj_t *p = lv_obj_create(a->root);
    lv_obj_remove_style_all(p);
    lv_obj_set_size(p, VT_W, VT_H);
    lv_obj_set_pos(p, 0, 0);
    lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE);
    if (opa) {
        lv_obj_set_style_bg_color(p, lv_color_hex(0x07060A), 0);
        lv_obj_set_style_bg_opa(p, (lv_opa_t)opa, 0);
        lv_obj_add_flag(p, LV_OBJ_FLAG_CLICKABLE);      /* the game under it gets no touch */
    } else {
        lv_obj_remove_flag(p, LV_OBJ_FLAG_CLICKABLE);
    }
    lv_obj_add_flag(p, LV_OBJ_FLAG_HIDDEN);
    return p;
}

static lv_obj_t *text(lv_obj_t *parent, const char *t, const lv_font_t *font, uint32_t color, int x, int y,
                      int w, int h)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, t);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(l, x, y);
    lv_obj_set_size(l, w, h);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

/* a key of carved stone with a gold rim */
static lv_obj_t *button(lv_obj_t *parent, const char *t, int x, int y, int w, int h, const lv_font_t *font,
                        lv_event_cb_t cb, void *data)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, w, h);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_style_bg_color(b, lv_color_hex(STONE), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    /* the press shows by colour, never by a transform: a transform is a layer */
    lv_obj_set_style_bg_color(b, lv_color_hex(STONE_P), LV_STATE_PRESSED);
    lv_obj_set_style_border_color(b, lv_color_hex(RIM), 0);
    lv_obj_set_style_border_color(b, lv_color_hex(LIGHT), LV_STATE_PRESSED);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_radius(b, 12, 0);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, data);
    if (t) {
        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, t);
        lv_obj_set_style_text_font(l, font, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(INK), 0);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_size(l, w - 12, lv_font_get_line_height(font));
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_center(l);
        lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    }
    return b;
}

static void btn_text(lv_obj_t *b, const char *t)
{
    lv_label_set_text(lv_obj_get_child(b, 0), t);
}

static void star_build(void)
{
    for (int k = 0; k < 2; k++) {
        if (s_star_px[k]) continue;
        s_star_px[k] = (uint32_t *)malloc(STAR_PX * STAR_PX * 4);
        if (!s_star_px[k]) return;
        float cx = STAR_PX / 2.0f, cy = STAR_PX / 2.0f + 1.0f, R = STAR_PX / 2.0f - 1.5f;
        float px[10], py[10];
        for (int i = 0; i < 10; i++) {
            float an = -1.5707963f + (float)i * 0.6283185f;
            float rr = (i & 1) ? R * 0.45f : R;
            px[i] = cx + cosf(an) * rr;
            py[i] = cy + sinf(an) * rr;
        }
        for (int y = 0; y < STAR_PX; y++) {
            for (int x = 0; x < STAR_PX; x++) {
                int cover = 0;
                for (int sy = 0; sy < 4; sy++) {
                    for (int sx = 0; sx < 4; sx++) {
                        float fx = (float)x + (sx + 0.5f) / 4.0f, fy = (float)y + (sy + 0.5f) / 4.0f;
                        bool in = false;
                        for (int i = 0, j = 9; i < 10; j = i++)
                            if ((py[i] > fy) != (py[j] > fy) &&
                                fx < (px[j] - px[i]) * (fy - py[i]) / (py[j] - py[i]) + px[i])
                                in = !in;
                        cover += in;
                    }
                }
                /* gold glass, lit from above, or dark stone */
                int r, g, b;
                if (k) {
                    int lift = 40 - y * 2;
                    r = 255; g = 200 + lift / 2; b = 70 + lift;
                    if (g > 255) g = 255;
                    if (b < 0) b = 0;
                    if (b > 255) b = 255;
                } else {
                    r = 70; g = 64; b = 78;
                }
                uint32_t al = (uint32_t)(cover * 255 / 16);
                s_star_px[k][y * STAR_PX + x] = (al << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
            }
        }
        lv_image_dsc_t *d = &s_star[k];
        memset(d, 0, sizeof *d);
        d->header.magic = LV_IMAGE_HEADER_MAGIC;
        d->header.cf = LV_COLOR_FORMAT_ARGB8888;
        d->header.w = STAR_PX;
        d->header.h = STAR_PX;
        d->header.stride = STAR_PX * 4;
        d->data_size = STAR_PX * STAR_PX * 4;
        d->data = (const uint8_t *)s_star_px[k];
    }
}

static void fmt_pts(char *b, size_t n, uint32_t v)
{
    if (v >= 1000000) snprintf(b, n, "%u %03u %03u", (unsigned)(v / 1000000), (unsigned)(v / 1000 % 1000), (unsigned)(v % 1000));
    else if (v >= 1000) snprintf(b, n, "%u %03u", (unsigned)(v / 1000), (unsigned)(v % 1000));
    else snprintf(b, n, "%u", (unsigned)v);
}

/* -------------------------------------------------------------------------- */
/* Callbacks                                                                   */

static vt_app_t *app_of(lv_event_t *e)
{
    vt_app_t *a = (vt_app_t *)lv_event_get_user_data(e);
    return a && !a->closing ? a : NULL;
}

static void on_mode(lv_event_t *e)
{
    vt_app_t *a = app_of(e);
    if (!a) return;
    lv_obj_t *t = lv_event_get_current_target(e);
    int m = (int)(intptr_t)lv_obj_get_user_data(t);
    vt_snd(a, VT_SND_TAP);
    if (m == VT_MODE_PUZZLE) vt_go_levels(a);
    else vt_start(a, (vt_mode_t)m, m == VT_MODE_TIME ? 1 : a->start_level);
}

static void on_options(lv_event_t *e)
{
    vt_app_t *a = app_of(e);
    if (!a) return;
    vt_snd(a, VT_SND_TAP);
    a->panel_from = a->panel_kind;
    vt_menu_show(a, PANEL_OPTIONS);
}

static void on_help(lv_event_t *e)
{
    vt_app_t *a = app_of(e);
    if (!a) return;
    vt_snd(a, VT_SND_TAP);
    a->panel_from = PANEL_NONE;
    vt_menu_show(a, PANEL_HELP);
}

static void on_back(lv_event_t *e)
{
    vt_app_t *a = app_of(e);
    if (!a) return;
    vt_snd(a, VT_SND_TAP);
    vt_menu_back(a);
}

static void on_level(lv_event_t *e)
{
    vt_app_t *a = app_of(e);
    if (!a) return;
    lv_indev_t *in = lv_indev_active();
    if (!in) return;
    lv_point_t pt;
    lv_indev_get_point(in, &pt);
    int i = vt_view_level_at(pt.x, pt.y);
    if (i < 0 || i >= a->pz_open) return;
    vt_snd(a, VT_SND_TAP);
    vt_start(a, VT_MODE_PUZZLE, i);
}

static void options_refresh(vt_app_t *a);

static void on_opt(lv_event_t *e)
{
    vt_app_t *a = app_of(e);
    if (!a) return;
    int k = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    if (k == 0) a->tilt = !a->tilt;
    if (k == 1) a->ghost = !a->ghost;
    if (k == 2) a->sound = !a->sound;
    if (k == 3) a->start_level = a->start_level >= 15 ? 1 : a->start_level == 1 ? 5 : a->start_level + 5;
    vt_snd(a, VT_SND_TAP);
    vt_prefs_save(a);
    options_refresh(a);
}

static void on_resume(lv_event_t *e)
{
    vt_app_t *a = app_of(e);
    if (!a) return;
    vt_snd(a, VT_SND_TAP);
    vt_set_paused(a, false);
}

static void on_restart(lv_event_t *e)
{
    vt_app_t *a = app_of(e);
    if (!a) return;
    vt_snd(a, VT_SND_TAP);
    vt_start(a, a->mode, a->mode == VT_MODE_PUZZLE ? a->pz_level : a->mode == VT_MODE_TIME ? 1 : a->start_level);
}

static void on_next(lv_event_t *e)
{
    vt_app_t *a = app_of(e);
    if (!a) return;
    vt_snd(a, VT_SND_TAP);
    int n = a->pz_level + 1;
    if (n >= VT_PZ_LEVELS) n = 0;
    vt_start(a, VT_MODE_PUZZLE, n);
}

static void on_levels(lv_event_t *e)
{
    vt_app_t *a = app_of(e);
    if (!a) return;
    vt_snd(a, VT_SND_TAP);
    vt_go_levels(a);
}

static void on_menu(lv_event_t *e)
{
    vt_app_t *a = app_of(e);
    if (!a) return;
    vt_snd(a, VT_SND_TAP);
    vt_go_title(a);
}

static void on_undo_panel(lv_event_t *e)
{
    vt_app_t *a = app_of(e);
    if (!a) return;
    vt_snd(a, VT_SND_TAP);
    vt_menu_hide(a);
    vt_pz_undo(&a->g);
    a->over = false;
    a->end_t = -1;
    vt_game_buttons(a, true);
}

/* -------------------------------------------------------------------------- */
/* Title and levels                                                            */

static const char *const MODE_NAME[3] = { N_("Maratón"), N_("Contrarreloj"), N_("Rompecabezas") };

static void build_title(vt_app_t *a)
{
    lv_obj_t *p = make_panel(a, 0);
    a->title = p;
    lv_obj_t *t = text(p, "VITRAL", &aos_montserrat_36, LIGHT, 74, 214, 220, 44);
    lv_obj_set_style_text_letter_space(t, 6, 0);
    lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);

    button(p, LV_SYMBOL_SETTINGS, 22, 212, 46, 46, &aos_montserrat_20, on_options, a);
    button(p, "?", 300, 212, 46, 46, &aos_montserrat_28, on_help, a);

    for (int m = 0; m < 3; m++) {
        lv_obj_t *b = button(p, NULL, 44, 266 + m * 46, 280, 40, NULL, on_mode, a);
        lv_obj_set_user_data(b, (void *)(intptr_t)m);
        lv_obj_t *n = text(b, _(MODE_NAME[m]), &aos_montserrat_20, INK, 12, 7, 168, 24);
        lv_obj_set_style_text_align(n, LV_TEXT_ALIGN_LEFT, 0);
        a->lb_rec[m] = text(b, "", &aos_montserrat_16, GOLD, 180, 10, 88, 20);
        lv_obj_set_style_text_align(a->lb_rec[m], LV_TEXT_ALIGN_RIGHT, 0);
    }
}

static void title_refresh(vt_app_t *a)
{
    char b[32];
    uint32_t hi[2] = { a->hi_marathon, a->hi_time };
    for (int m = 0; m < 2; m++) {
        if (hi[m]) fmt_pts(b, sizeof b, hi[m]);
        else b[0] = 0;
        lv_label_set_text(a->lb_rec[m], b);
    }
    int stars = 0;
    for (int i = 0; i < VT_PZ_LEVELS; i++) stars += a->pz_stars[i];
    snprintf(b, sizeof b, "%d/%d", stars, VT_PZ_LEVELS * 3);
    lv_label_set_text(a->lb_rec[2], stars ? b : "");
}

void vt_menu_title_show(vt_app_t *a, bool on)
{
    if (on) {
        title_refresh(a);
        lv_obj_remove_flag(a->title, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(a->title);
    } else {
        lv_obj_add_flag(a->title, LV_OBJ_FLAG_HIDDEN);
    }
}

static void build_levels(vt_app_t *a)
{
    lv_obj_t *p = make_panel(a, 0);
    a->levels = p;
    text(p, _("Rompecabezas"), &aos_montserrat_28, LIGHT, 34, 22, 300, 34);
    /* one listening layer over the grid instead of thirty buttons */
    lv_obj_t *hit = lv_obj_create(p);
    lv_obj_remove_style_all(hit);
    lv_obj_set_pos(hit, 24, 63);
    lv_obj_set_size(hit, 320, 337);
    lv_obj_add_flag(hit, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(hit, on_level, LV_EVENT_CLICKED, a);
    for (int i = 0; i < VT_PZ_LEVELS; i++) {
        int x, y, w, h;
        vt_view_level_box(i, &x, &y, &w, &h);
        char t[8];
        snprintf(t, sizeof t, "%d", i + 1);
        a->lb_lvl[i] = text(p, t, &aos_montserrat_20, INK, x, y + 7, w, 24);
    }
}

void vt_menu_levels_show(vt_app_t *a, bool on)
{
    if (!on) {
        lv_obj_add_flag(a->levels, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    for (int i = 0; i < VT_PZ_LEVELS; i++)
        lv_obj_set_style_text_color(a->lb_lvl[i], lv_color_hex(i < a->pz_open ? INK : 0x5A5462), 0);
    lv_obj_remove_flag(a->levels, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(a->levels);
}

/* -------------------------------------------------------------------------- */
/* Options and help                                                            */

static void options_refresh(vt_app_t *a)
{
    char b[96];
    snprintf(b, sizeof b, "%s: %s", _("Mover"), a->tilt ? _("inclinando") : _("con el dedo"));
    btn_text(s_opt[0], b);
    snprintf(b, sizeof b, "%s: %s", _("Sombra de la pieza"), a->ghost ? _("sí") : _("no"));
    btn_text(s_opt[1], b);
    snprintf(b, sizeof b, "%s: %s", _("Sonido"), a->sound ? _("sí") : _("no"));
    btn_text(s_opt[2], b);
    snprintf(b, sizeof b, "%s: %d", _("Nivel inicial"), a->start_level);
    btn_text(s_opt[3], b);
}

static void build_options(vt_app_t *a)
{
    lv_obj_t *p = make_panel(a, 236);
    a->panel[PANEL_OPTIONS] = p;
    text(p, _("Opciones"), &aos_montserrat_28, LIGHT, 34, 30, 300, 34);
    for (int i = 0; i < 4; i++) {
        s_opt[i] = button(p, "", 30, 84 + i * 54, 308, 46, &aos_montserrat_16, on_opt, a);
        lv_obj_set_user_data(s_opt[i], (void *)(intptr_t)i);
    }
    button(p, _("Listo"), 84, 322, 200, 46, &aos_montserrat_20, on_back, a);
}

static void build_help(vt_app_t *a)
{
    lv_obj_t *p = make_panel(a, 236);
    a->panel[PANEL_HELP] = p;
    text(p, _("Cómo se juega"), &aos_montserrat_28, LIGHT, 34, 22, 300, 34);
    lv_obj_t *box = lv_obj_create(p);
    lv_obj_remove_style_all(box);
    lv_obj_set_pos(box, 26, 62);
    lv_obj_set_size(box, 316, 286);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(box, 10, 0);
    lv_obj_set_scroll_dir(box, LV_DIR_VER);
    lv_obj_add_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    static const char *const PARA[] = {
        N_("Caen piezas de vidrio de tres y de cinco cuadros. Una fila completa se rompe y suma puntos; "
           "varias juntas suman más."),
        N_("Una fila completa de un solo color es un vitral: vale el triple y se lleva también la fila de "
           "abajo. El vidrio transparente va con cualquier color."),
        N_("Deslizá a los costados para mover la pieza y hacia abajo para bajarla. Un golpe rápido hacia "
           "abajo la tira y uno hacia arriba la guarda. Un toque la gira: a la derecha en la mitad derecha, "
           "al revés en la izquierda. Tocá la guardada para cambiarla."),
        N_("En Opciones se puede mover la pieza inclinando el reloj. El botón pausa."),
    };
    for (unsigned i = 0; i < sizeof PARA / sizeof PARA[0]; i++) {
        lv_obj_t *l = lv_label_create(box);
        lv_label_set_text(l, _(PARA[i]));
        lv_obj_set_width(l, 316);
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_text_font(l, &aos_montserrat_16, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(INK), 0);
        lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    }
    button(p, _("Volver"), 84, 356, 200, 44, &aos_montserrat_20, on_back, a);
}

/* -------------------------------------------------------------------------- */
/* Pause and the ends                                                          */

static void build_pause(vt_app_t *a)
{
    lv_obj_t *p = make_panel(a, 204);
    a->panel[PANEL_PAUSE] = p;
    text(p, _("Pausa"), &aos_montserrat_36, LIGHT, 34, 54, 300, 44);
    s_pause_btn[0] = button(p, _("Seguir"), 54, 0, 260, 46, &aos_montserrat_20, on_resume, a);
    s_pause_btn[1] = button(p, _("Empezar de nuevo"), 54, 0, 260, 46, &aos_montserrat_20, on_restart, a);
    s_pause_btn[2] = button(p, _("Niveles"), 54, 0, 260, 46, &aos_montserrat_20, on_levels, a);
    s_pause_btn[3] = button(p, _("Opciones"), 54, 0, 260, 46, &aos_montserrat_20, on_options, a);
    s_pause_btn[4] = button(p, _("Menú"), 54, 0, 260, 46, &aos_montserrat_20, on_menu, a);
}

static void pause_refresh(vt_app_t *a)
{
    int y = a->mode == VT_MODE_PUZZLE ? 112 : 130;
    for (int i = 0; i < 5; i++) {
        bool on = i != 2 || a->mode == VT_MODE_PUZZLE;
        if (!on) {
            lv_obj_add_flag(s_pause_btn[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_remove_flag(s_pause_btn[i], LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_y(s_pause_btn[i], y);
        y += 56;
    }
}

static void build_over(vt_app_t *a)
{
    lv_obj_t *p = make_panel(a, 204);
    a->panel[PANEL_OVER] = p;
    s_over_title = text(p, "", &aos_montserrat_28, LIGHT, 24, 60, 320, 34);
    s_over_score = text(p, "", &aos_montserrat_48, INK, 24, 100, 320, 58);
    s_over_rec = text(p, "", &aos_montserrat_16, GOLD, 24, 164, 320, 20);
    s_over_stats = text(p, "", &aos_montserrat_16, INK, 24, 190, 320, 20);
    button(p, _("Otra vez"), 54, 234, 260, 50, &aos_montserrat_28, on_restart, a);
    button(p, _("Menú"), 54, 296, 260, 46, &aos_montserrat_20, on_menu, a);
}

static void build_won(vt_app_t *a)
{
    lv_obj_t *p = make_panel(a, 204);
    a->panel[PANEL_WON] = p;
    text(p, _("¡Vitral completo!"), &aos_montserrat_28, LIGHT, 24, 56, 320, 34);
    for (int k = 0; k < 3; k++) {
        s_won_star[k] = lv_image_create(p);
        lv_obj_set_pos(s_won_star[k], VT_W / 2 - STAR_PX / 2 + (k - 1) * 52, 100);
        lv_obj_remove_flag(s_won_star[k], LV_OBJ_FLAG_CLICKABLE);
    }
    s_won_time = text(p, "", &aos_montserrat_16, INK, 24, 150, 320, 20);
    button(p, _("Siguiente"), 54, 186, 260, 50, &aos_montserrat_28, on_next, a);
    button(p, _("Otra vez"), 54, 248, 260, 46, &aos_montserrat_20, on_restart, a);
    button(p, _("Niveles"), 54, 306, 260, 46, &aos_montserrat_20, on_levels, a);
}

static void build_stuck(vt_app_t *a)
{
    lv_obj_t *p = make_panel(a, 204);
    a->panel[PANEL_STUCK] = p;
    text(p, _("Se acabaron las piezas"), &aos_montserrat_20, LIGHT, 24, 64, 320, 26);
    lv_obj_t *t = text(p, _("Quedó vidrio sin llenar. Deshacé la última o empezá de nuevo."), &aos_montserrat_16,
                       INK, 34, 100, 300, 66);
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_WRAP);
    button(p, _("Deshacer"), 54, 186, 260, 50, &aos_montserrat_28, on_undo_panel, a);
    button(p, _("Empezar de nuevo"), 54, 248, 260, 46, &aos_montserrat_20, on_restart, a);
    button(p, _("Niveles"), 54, 306, 260, 46, &aos_montserrat_20, on_levels, a);
}

static void over_refresh(vt_app_t *a)
{
    char b[96], n[24];
    vt_game_t *g = &a->g;
    bool timeup = a->mode == VT_MODE_TIME && g->time_ms >= g->time_limit;
    lv_label_set_text(s_over_title, timeup ? _("¡Tiempo!") : _("Se llenó el vitral"));
    fmt_pts(n, sizeof n, g->score);
    lv_label_set_text(s_over_score, n);
    uint32_t hi = a->mode == VT_MODE_TIME ? a->hi_time : a->hi_marathon;
    if (a->new_record) {
        lv_label_set_text(s_over_rec, _("¡Récord nuevo!"));
    } else if (hi) {
        fmt_pts(n, sizeof n, hi);
        snprintf(b, sizeof b, "%s %s", _("Récord:"), n);
        lv_label_set_text(s_over_rec, b);
    } else {
        lv_label_set_text(s_over_rec, "");
    }
    snprintf(b, sizeof b, _("%d filas, %d vitrales, nivel %d"), g->lines, g->vitrals, g->level);
    lv_label_set_text(s_over_stats, b);
}

static void won_refresh(vt_app_t *a)
{
    for (int k = 0; k < 3; k++) lv_image_set_src(s_won_star[k], &s_star[k < a->stars_now ? 1 : 0]);
    char b[64];
    int secs = (int)(a->g.time_ms / 1000);
    snprintf(b, sizeof b, "%s %d:%02d", _("Tiempo:"), secs / 60, secs % 60);
    lv_label_set_text(s_won_time, b);
}

/* -------------------------------------------------------------------------- */

void vt_menu_build(vt_app_t *a)
{
    star_build();
    build_title(a);
    build_levels(a);
    build_options(a);
    build_help(a);
    build_pause(a);
    build_over(a);
    build_won(a);
    build_stuck(a);
}

void vt_menu_hide(vt_app_t *a)
{
    for (int i = 0; i < PANEL_COUNT; i++)
        if (a->panel[i]) lv_obj_add_flag(a->panel[i], LV_OBJ_FLAG_HIDDEN);
    a->panel_kind = PANEL_NONE;
}

void vt_menu_show(vt_app_t *a, vt_panel_t k)
{
    vt_panel_t from = a->panel_from;
    vt_menu_hide(a);
    a->panel_from = from;
    if (k == PANEL_NONE || !a->panel[k]) return;
    switch (k) {
    case PANEL_OPTIONS: options_refresh(a); break;
    case PANEL_PAUSE: pause_refresh(a); break;
    case PANEL_OVER: over_refresh(a); break;
    case PANEL_WON: won_refresh(a); break;
    default: break;
    }
    a->panel_kind = k;
    lv_obj_remove_flag(a->panel[k], LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(a->panel[k]);
}

/* the system's back (the button, a swipe on the title): true if used */
bool vt_menu_back(vt_app_t *a)
{
    switch (a->panel_kind) {
    case PANEL_OPTIONS:
        if (a->panel_from == PANEL_PAUSE) {
            a->panel_from = PANEL_NONE;
            vt_menu_show(a, PANEL_PAUSE);
        } else {
            vt_menu_hide(a);
        }
        return true;
    case PANEL_HELP:
        vt_menu_hide(a);
        return true;
    case PANEL_PAUSE:
    case PANEL_OVER:
        vt_go_title(a);
        return true;
    case PANEL_WON:
    case PANEL_STUCK:
        vt_go_levels(a);
        return true;
    default:
        break;
    }
    if (a->screen == SCR_LEVELS) {
        vt_go_title(a);
        return true;
    }
    if (a->screen == SCR_GAME) {
        if (a->over) vt_go_title(a);
        else vt_set_paused(a, true);
        return true;
    }
    return false;
}

void vt_menu_free(void)
{
    for (int k = 0; k < 2; k++) {
        free(s_star_px[k]);
        s_star_px[k] = NULL;
    }
}
