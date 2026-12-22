/*
 * MAREJADA - the panels: the menu, the garage, the race's options, the
 * settings, the results. All LVGL; the picture that moves over the menu is
 * pushed straight to the panel and LVGL never draws there.
 */
#include "mj_app.h"
#include "mj_pak.h"

#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include <stdio.h>

#define SEAC   0x06141F             /* the panels' water                      */
#define ACCENT 0xFFC22E
#define CYAN   0x4CD0F0
#define SOFT   0x9FB4C4

void ui_time(char *b, size_t n, float t)
{
    int c = t > 0 ? (int)(t * 100.0f) : 0;
    snprintf(b, n, "%d:%02d.%02d", c / 6000, (c / 100) % 60, c % 100);
}

static const char *place_name(int i)
{
    static const char *const N[PL_N] = { N_("Arrecife"), N_("Puerto"), N_("Fiordo") };
    return _(N[mj_iclamp(i, 0, PL_N - 1)]);
}
static const char *mode_name(int i)
{
    static const char *const N[GM_MODES] = { N_("Carrera"), N_("Relevos"), N_("Postas"), N_("Contrarreloj"), N_("Paseo libre"), N_("Dos relojes") };
    return _(N[mj_iclamp(i, 0, GM_MODES - 1)]);
}
static const char *craft_name(int i)
{
    static const char *const N[CR_N] = { N_("Ágil"), N_("Clásica"), N_("Potente"), N_("Lancha") };
    return _(N[mj_iclamp(i, 0, CR_N - 1)]);
}

/* ---- pieces ---- */

static lv_obj_t *mk_panel(app_t *a, int st, uint32_t col, int opa)
{
    lv_obj_t *p = lv_obj_create(a->root);
    lv_obj_remove_style_all(p);
    lv_obj_set_size(p, AOS_SCREEN_W, AOS_SCREEN_H);
    lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(p, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(p, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_color(p, lv_color_hex(col), 0);
    lv_obj_set_style_bg_opa(p, (lv_opa_t)opa, 0);
    a->panel[st] = p;
    return p;
}

static lv_obj_t *mk_label(lv_obj_t *parent, const char *text, const lv_font_t *font, uint32_t color, int x, int y, int w, lv_text_align_t al)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(l, al, 0);
    lv_obj_set_width(l, w);
    lv_obj_set_pos(l, x, y);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

static lv_obj_t *mk_button(lv_obj_t *parent, const char *text, int x, int y, int w, int h, uint32_t col, bool solid, lv_event_cb_t cb, void *data)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, w, h);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_style_radius(b, 14, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(solid ? col : 0x102838), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(solid ? 0xFFFFFF : col), LV_STATE_PRESSED);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, data);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, h >= 50 ? aos_font_title : (w >= 90 ? aos_font_body : aos_font_small), 0);
    lv_obj_set_style_text_color(l, lv_color_hex(solid ? 0x10202C : 0xFFFFFF), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(l, w - 8);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_center(l);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return b;
}

static void b_text(lv_obj_t *b, const char *t) { lv_label_set_text(lv_obj_get_child(b, 0), t); }

static app_t *app_of(lv_event_t *e) { return (app_t *)lv_event_get_user_data(e); }
static int id_of(lv_event_t *e) { return (int)(intptr_t)lv_obj_get_user_data((lv_obj_t *)lv_event_get_current_target(e)); }

static bool still(app_t *a)         /* a change of panel is under way         */
{
    return a->next >= 0 || a->closing;
}

/* "name   <  value  >": ids are the row's number, negative to go back */
static lv_obj_t *stepper(app_t *a, lv_obj_t *p, int y, const char *name, int row, lv_event_cb_t cb, lv_obj_t **cont)
{
    lv_obj_t *c = lv_obj_create(p);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, AOS_SCREEN_W - 32, 40);
    lv_obj_set_pos(c, 16, y);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(c, lv_color_hex(0x0C2230), 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(c, 12, 0);
    lv_obj_t *n = mk_label(c, name, aos_font_small, SOFT, 10, 11, 112, LV_TEXT_ALIGN_LEFT);
    lv_label_set_long_mode(n, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(n, 20);
    lv_obj_t *l = mk_button(c, LV_SYMBOL_LEFT, 122, 1, 44, 38, CYAN, false, cb, a);
    lv_obj_set_user_data(l, (void *)(intptr_t)(-row - 1));
    lv_obj_t *r = mk_button(c, LV_SYMBOL_RIGHT, AOS_SCREEN_W - 32 - 45, 1, 44, 38, CYAN, false, cb, a);
    lv_obj_set_user_data(r, (void *)(intptr_t)(row + 1));
    lv_obj_t *v = mk_label(c, "", aos_font_body, 0xFFFFFF, 167, 8, 123, LV_TEXT_ALIGN_CENTER);
    lv_label_set_long_mode(v, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(v, 26);
    if (cont) *cont = c;
    return v;
}

static void turn(int *v, int dir, int lo, int hi)
{
    int n = hi - lo + 1;
    *v = lo + ((*v - lo + dir) % n + n) % n;
}

/* --------------------------------------------------------------------------
 * The menu
 * -------------------------------------------------------------------------- */

static void menu_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    if (still(a)) return;
    app_snd(a, SND_TICK);
    switch (id_of(e)) {
    case 0: app_go(a, ST_SETUP); break;
    case 1: app_go(a, ST_GARAGE); break;
    case 2: app_go(a, ST_SETTINGS); break;
    case 3:
        if (link_available(a)) link_begin(a);
        else aos_ui_toast(_("Primero emparejá los dos relojes en Ajustes, Enlace."), 3500);
        break;
    default: break;
    }
}

static void build_menu(app_t *a)
{
    lv_obj_t *p = mk_panel(a, ST_MENU, SEAC, LV_OPA_COVER);
    static const struct { int x, y, w, h; } R[4] = { { 28, 232, 312, 54 }, { 28, 294, 152, 48 }, { 188, 294, 152, 48 }, { 28, 350, 312, 48 } };
    const char *t[4] = { _("Al agua"), _("Garaje"), _("Ajustes"), _("Dos relojes") };
    for (int i = 0; i < 4; i++) {
        lv_obj_t *b = mk_button(p, t[i], R[i].x, R[i].y, R[i].w, R[i].h, i ? CYAN : ACCENT, i == 0, menu_cb, a);
        lv_obj_set_user_data(b, (void *)(intptr_t)i);
    }
}

/* --------------------------------------------------------------------------
 * The race's options
 * -------------------------------------------------------------------------- */

static void setup_refresh(app_t *a)
{
    static const char *const SKY[SKY_N] = { N_("Día"), N_("Atardecer"), N_("Nublado"), N_("Noche") };
    static const char *const SEA[SEA_N] = { N_("Calmo"), N_("Picado"), N_("Agitado"), N_("Bravo") };
    static const char *const DIF[DF_N] = { N_("Fáciles"), N_("Parejos"), N_("Duros") };
    opts_t *o = &a->o;
    char b[96];
    lv_label_set_text(a->set_val[0], mode_name(o->mode));
    lv_label_set_text(a->set_val[1], place_name(o->place));
    lv_label_set_text(a->set_val[2], _(SKY[o->sky]));
    lv_label_set_text(a->set_val[3], _(SEA[o->sea]));
    lv_label_set_text(a->set_val[4], _(DIF[o->diff]));
    snprintf(b, sizeof b, "%d", o->laps);
    lv_label_set_text(a->set_val[5], b);
    lv_label_set_text(a->set_val[6], o->rev ? _("Al revés") : _("Normal"));
    /* what this mode does not use fades */
    bool rivals = o->mode == GM_RACE || o->mode == GM_RELAY, laps = o->mode == GM_RACE || o->mode == GM_TRIAL;
    lv_obj_set_style_opa(a->set_row[4], rivals ? LV_OPA_COVER : LV_OPA_30, 0);
    lv_obj_set_style_opa(a->set_row[5], laps ? LV_OPA_COVER : LV_OPA_30, 0);
    char t[16];
    int32_t v;
    switch (o->mode) {
    case GM_RACE:
        v = rec_get("l", o->place, o->rev, 0);
        ui_time(t, sizeof t, (float)v * 0.01f);
        if (v) snprintf(b, sizeof b, "%s %s", _("Mejor vuelta"), t);
        else snprintf(b, sizeof b, "%s", _("Dejá las rojas a tu izquierda y las amarillas a tu derecha."));
        break;
    case GM_RELAY: snprintf(b, sizeof b, "%s", _("Tres vueltas, tres motos: en cada una seguís con el compañero.")); break;
    case GM_GATES:
        v = rec_get("g", o->place, o->rev, 0);
        if (v) snprintf(b, sizeof b, "%s: %d", _("Récord de boyas"), (int)v);
        else snprintf(b, sizeof b, "%s", _("Cada boya suma segundos. ¿Cuántas llegás a pasar?"));
        break;
    case GM_TRIAL:
        v = rec_get("t", o->place, o->rev, o->laps);
        ui_time(t, sizeof t, (float)v * 0.01f);
        if (v) snprintf(b, sizeof b, "%s %s", _("Récord"), t);
        else snprintf(b, sizeof b, "%s", _("Solo contra el reloj. Después, contra tu propio fantasma."));
        break;
    default: snprintf(b, sizeof b, "%s", _("Sin reloj ni rivales: a pasear.")); break;
    }
    lv_label_set_text(a->set_rec, b);
}

static void setup_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    int id = id_of(e), dir = id > 0 ? 1 : -1, row = (id > 0 ? id : -id) - 1;
    opts_t *o = &a->o;
    if (still(a)) return;
    app_snd(a, SND_TICK);
    switch (row) {
    case 0: turn(&o->mode, dir, 0, GM_FREE); break;
    case 1: turn(&o->place, dir, 0, PL_N - 1); break;
    case 2: turn(&o->sky, dir, 0, SKY_N - 1); break;
    case 3: turn(&o->sea, dir, 0, SEA_N - 1); break;
    case 4: turn(&o->diff, dir, 0, DF_N - 1); break;
    case 5: turn(&o->laps, dir, 1, 3); break;
    case 6: turn(&o->rev, dir, 0, 1); break;
    default: break;
    }
    setup_refresh(a);
}

static void go_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    if (still(a)) return;
    app_snd(a, SND_TICK);
    app_prefs_save(a);
    app_race_opts(a);
    app_race(a);
}

static void build_setup(app_t *a)
{
    lv_obj_t *p = mk_panel(a, ST_SETUP, SEAC, LV_OPA_COVER);
    const char *n[7] = { _("Modo"), _("Lugar"), _("Cielo"), _("Mar"), _("Rivales"), _("Vueltas"), _("Sentido") };
    for (int i = 0; i < 7; i++) a->set_val[i] = stepper(a, p, 22 + i * 43, n[i], i, setup_cb, &a->set_row[i]);
    a->set_rec = mk_label(p, "", aos_font_small, CYAN, 26, 325, AOS_SCREEN_W - 52, LV_TEXT_ALIGN_CENTER);
    mk_button(p, _("¡Largar!"), 64, 372, AOS_SCREEN_W - 128, 50, ACCENT, true, go_cb, a);
}

/* --------------------------------------------------------------------------
 * The garage
 * -------------------------------------------------------------------------- */

static int *part_of(app_t *a, int k)
{
    style_t *m = &a->o.me;
    int *const P[4] = { &m->paint, &m->paint2, &m->suit, &m->helmet };
    return P[mj_iclamp(k, 0, 3)];
}

static void garage_refresh(app_t *a)
{
    char b[80];
    const craft_t *c = &g_craft[a->o.me.craft];
    snprintf(b, sizeof b, "%s · %d km/h", craft_name(a->o.me.craft), (int)(c->vmax * 3.6f + 0.5f));
    lv_label_set_text(a->gar_name, b);
    bool num = a->gar_part == 4;
    for (int i = 0; i < 5; i++) {
        lv_obj_set_style_bg_color(a->gar_chip[i], lv_color_hex(i == a->gar_part ? ACCENT : 0x102838), 0);
        lv_obj_set_style_text_color(lv_obj_get_child(a->gar_chip[i], 0), lv_color_hex(i == a->gar_part ? 0x10202C : 0xFFFFFF), 0);
    }
    for (int i = 0; i < PAL_N; i++) {
        if (num) lv_obj_add_flag(a->gar_sw[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(a->gar_sw[i], LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_border_width(a->gar_sw[i], !num && *part_of(a, a->gar_part) == i ? 4 : 0, 0);
    }
    if (num) lv_obj_remove_flag(a->gar_num, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(a->gar_num, LV_OBJ_FLAG_HIDDEN);
    snprintf(b, sizeof b, "%d", a->o.me.number);
    lv_label_set_text(lv_obj_get_child(a->gar_num, 0), b);
}

static void craft_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    app_snd(a, SND_TICK);
    turn(&a->o.me.craft, id_of(e), 0, CR_N - 1);
    garage_refresh(a);
}
static void chip_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    a->gar_part = id_of(e);
    app_snd(a, SND_TICK);
    garage_refresh(a);
}
static void swatch_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    if (a->gar_part > 3) return;
    *part_of(a, a->gar_part) = id_of(e);
    a->look_dirty = true;
    app_snd(a, SND_TICK);
    garage_refresh(a);
}
static void num_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    turn(&a->o.me.number, id_of(e), 0, 99);
    a->look_dirty = true;
    app_snd(a, SND_TICK);
    garage_refresh(a);
}
static void garage_back_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    lv_indev_t *in = lv_indev_active();
    lv_point_t pt;
    if (still(a) || !in) return;
    lv_indev_get_point(in, &pt);
    if (pt.x > 110 || pt.y > 110) return;
    app_prefs_save(a);
    app_go(a, ST_MENU);
}

static void build_garage(app_t *a)
{
    lv_obj_t *p = mk_panel(a, ST_GARAGE, SEAC, LV_OPA_COVER);
    lv_obj_add_event_cb(p, garage_back_cb, LV_EVENT_CLICKED, a);
    lv_obj_t *l = mk_button(p, LV_SYMBOL_LEFT, 16, 228, 52, 42, CYAN, false, craft_cb, a);
    lv_obj_set_user_data(l, (void *)(intptr_t)-1);
    l = mk_button(p, LV_SYMBOL_RIGHT, AOS_SCREEN_W - 68, 228, 52, 42, CYAN, false, craft_cb, a);
    lv_obj_set_user_data(l, (void *)(intptr_t)1);
    a->gar_name = mk_label(p, "", aos_font_body, 0xFFFFFF, 72, 237, AOS_SCREEN_W - 144, LV_TEXT_ALIGN_CENTER);
    const char *n[5] = { _("Moto"), _("Vivos"), _("Traje"), _("Casco"), _("Nº") };
    for (int i = 0; i < 5; i++) {
        a->gar_chip[i] = mk_button(p, n[i], 16 + i * 68, 276, 64, 38, ACCENT, false, chip_cb, a);
        lv_obj_set_user_data(a->gar_chip[i], (void *)(intptr_t)i);
    }
    for (int i = 0; i < PAL_N; i++) {
        lv_obj_t *s = lv_obj_create(p);
        lv_obj_remove_style_all(s);
        lv_obj_set_size(s, 48, 42);
        lv_obj_set_pos(s, 18 + (i % 6) * 57, 322 + (i / 6) * 48);
        lv_obj_set_style_radius(s, 12, 0);
        lv_obj_set_style_bg_color(s, lv_color_hex(g_paints[i]), 0);
        lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(s, lv_color_hex(0xFFFFFF), 0);
        lv_obj_set_style_outline_color(s, lv_color_hex(0x35505F), 0);
        lv_obj_set_style_outline_width(s, 1, 0);
        lv_obj_add_flag(s, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_user_data(s, (void *)(intptr_t)i);
        lv_obj_add_event_cb(s, swatch_cb, LV_EVENT_CLICKED, a);
        a->gar_sw[i] = s;
    }
    lv_obj_t *c = lv_obj_create(p);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, AOS_SCREEN_W - 32, 90);
    lv_obj_set_pos(c, 16, 322);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    mk_label(c, "", &aos_montserrat_48, 0xFFFFFF, 118, 16, 100, LV_TEXT_ALIGN_CENTER);
    static const struct { int x, d; const char *t; } B[4] = { { 0, -10, "-10" }, { 60, -1, "-1" }, { 222, 1, "+1" }, { 282, 10, "+10" } };
    for (int i = 0; i < 4; i++) {
        lv_obj_t *b = mk_button(c, B[i].t, B[i].x, 20, 54, 46, CYAN, false, num_cb, a);
        lv_obj_set_user_data(b, (void *)(intptr_t)B[i].d);
    }
    a->gar_num = c;
}

/* --------------------------------------------------------------------------
 * The settings
 * -------------------------------------------------------------------------- */

static void settings_refresh(app_t *a)
{
    static const char *const SENS[3] = { N_("Suave"), N_("Media"), N_("Rápida") };
    static const char *const CAM[CAM_N] = { N_("Cerca"), N_("Lejos"), N_("A bordo") };
    const opts_t *o = &a->o;
    lv_label_set_text(a->cfg_val[0], o->control == CT_TILT ? _("Inclinar") : _("Tocar"));
    lv_label_set_text(a->cfg_val[1], _(SENS[o->sens]));
    lv_label_set_text(a->cfg_val[2], o->autogas || o->control == CT_TOUCH ? _("Automático") : _("Botón"));
    lv_label_set_text(a->cfg_val[3], _(CAM[o->cam]));
    lv_label_set_text(a->cfg_val[4], o->sfx ? _("Sí") : _("No"));
    lv_label_set_text(a->cfg_val[5], o->fps ? _("Sí") : _("No"));
}

static void settings_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    int id = id_of(e), dir = id > 0 ? 1 : -1, row = (id > 0 ? id : -id) - 1;
    opts_t *o = &a->o;
    switch (row) {
    case 0: o->control ^= 1; break;
    case 1: turn(&o->sens, dir, 0, 2); break;
    case 2: o->autogas ^= 1; break;
    case 3: turn(&o->cam, dir, 0, CAM_N - 1); break;
    case 4:
        o->sfx ^= 1;
        if (o->sfx && !mj_audio_is_open()) mj_audio_open();
        if (!o->sfx) mj_audio_close();
        break;
    case 5: o->fps ^= 1; break;
    default: break;
    }
    app_snd(a, SND_TICK);
    settings_refresh(a);
}

static void build_settings(app_t *a)
{
    lv_obj_t *p = mk_panel(a, ST_SETTINGS, SEAC, LV_OPA_COVER);
    const char *n[6] = { _("Manejo"), _("Respuesta"), _("Acelerador"), _("Cámara"), _("Sonido"), _("Ver los fps") };
    for (int i = 0; i < 6; i++) a->cfg_val[i] = stepper(a, p, 24 + i * 45, n[i], i, settings_cb, NULL);
    mk_label(p, _("El centro se toma en la cuenta regresiva: sostené el reloj como vas a manejar. En la pausa se puede volver a centrar."), aos_font_small, SOFT, 24, 304,
             AOS_SCREEN_W - 48, LV_TEXT_ALIGN_CENTER);
}

/* --------------------------------------------------------------------------
 * Loading, the pause, the results, the lobby
 * -------------------------------------------------------------------------- */

static void pause_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    if (still(a)) return;
    app_snd(a, SND_TICK);
    switch (id_of(e)) {
    case 0:
        /* two watches: the other one's clock did not stop */
        if (a->link_on) a->game.t += (float)((uint32_t)aos_hal_uptime_ms() - a->pause_ms) * 0.001f;
        app_go(a, ST_RACE);
        break;
    case 1:
        app_center(a);
        aos_ui_toast(_("Centrado"), 900);
        break;
    case 2: turn(&a->o.cam, 1, 0, CAM_N - 1); settings_refresh(a); ui_show(a, ST_PAUSE); break;
    case 3: app_race(a); break;
    case 4:
        if (a->link_on) link_end(a);
        app_go(a, ST_MENU);
        break;
    default: break;
    }
}

static void result_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    if (still(a)) return;
    app_snd(a, SND_TICK);
    if (id_of(e) == 0) {
        if (a->r_mode == GM_LINK) {
            link_begin(a);
            return;
        }
        a->r_seed = ((uint32_t)aos_hal_uptime_ms() * 2654435761u) | 1u;
        app_race(a);
        return;
    }
    if (a->link_on) link_end(a);
    app_go(a, ST_MENU);
}

static void lobby_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    if (still(a)) return;
    link_end(a);
    app_go(a, ST_MENU);
}

static lv_obj_t *mk_bar(lv_obj_t *p, int y)
{
    lv_obj_t *b = lv_bar_create(p);
    lv_obj_set_size(b, 232, 10);
    lv_obj_set_pos(b, 68, y);
    lv_bar_set_range(b, 0, 100);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x16384A), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(ACCENT), LV_PART_INDICATOR);
    return b;
}

static void build_misc(app_t *a)
{
    lv_obj_t *p = mk_panel(a, ST_BOOT, SEAC, LV_OPA_COVER);
    mk_label(p, "MAREJADA", &aos_montserrat_48, 0xFFFFFF, 0, 138, AOS_SCREEN_W, LV_TEXT_ALIGN_CENTER);
    a->boot_bar = mk_bar(p, 226);
    a->load_lbl = mk_label(p, _("Cargando..."), aos_font_body, SOFT, 30, 254, AOS_SCREEN_W - 60, LV_TEXT_ALIGN_CENTER);

    p = mk_panel(a, ST_LOADING, SEAC, LV_OPA_COVER);
    mk_label(p, "", aos_font_title, 0xFFFFFF, 0, 126, AOS_SCREEN_W, LV_TEXT_ALIGN_CENTER);
    a->load_bar = mk_bar(p, 182);
    mk_label(p, "", aos_font_body, SOFT, 30, 216, AOS_SCREEN_W - 60, LV_TEXT_ALIGN_CENTER);

    p = mk_panel(a, ST_PAUSE, 0x000000, 150);
    mk_label(p, _("Pausa"), aos_font_title, 0xFFFFFF, 0, 48, AOS_SCREEN_W, LV_TEXT_ALIGN_CENTER);
    const char *t[5] = { _("Seguir"), _("Centrar"), "", _("De nuevo"), _("Al menú") };
    for (int i = 0; i < 5; i++) {
        lv_obj_t *b = mk_button(p, t[i], 60, 96 + i * 60, AOS_SCREEN_W - 120, i ? 48 : 52, i ? CYAN : ACCENT, i == 0, pause_cb, a);
        lv_obj_set_user_data(b, (void *)(intptr_t)i);
        if (i == 2) a->pause_cam = b;
        if (i == 3) a->pause_again = b;
    }

    p = mk_panel(a, ST_RESULT, 0x000000, 175);
    a->res_title = mk_label(p, "", &aos_montserrat_36, ACCENT, 0, 40, AOS_SCREEN_W, LV_TEXT_ALIGN_CENTER);
    a->res_body = mk_label(p, "", aos_font_body, 0xFFFFFF, 20, 104, AOS_SCREEN_W - 40, LV_TEXT_ALIGN_CENTER);
    lv_obj_set_style_text_line_space(a->res_body, 8, 0);
    for (int i = 0; i < 2; i++) {
        lv_obj_t *b = mk_button(p, i ? _("Menú") : _("Otra vez"), i ? 190 : 24, 358, 154, 50, i ? CYAN : ACCENT, i == 0, result_cb, a);
        lv_obj_set_user_data(b, (void *)(intptr_t)i);
    }

    p = mk_panel(a, ST_LOBBY, SEAC, LV_OPA_COVER);
    mk_label(p, _("Dos relojes"), aos_font_title, 0xFFFFFF, 0, 70, AOS_SCREEN_W, LV_TEXT_ALIGN_CENTER);
    a->lobby_lbl = mk_label(p, "", aos_font_body, SOFT, 26, 132, AOS_SCREEN_W - 52, LV_TEXT_ALIGN_CENTER);
    mk_button(p, _("Cancelar"), 84, 350, AOS_SCREEN_W - 168, 50, CYAN, false, lobby_cb, a);
}

void ui_loading(app_t *a)
{
    /* by what has been read; the first time there is more of it */
    uint32_t got = (uint32_t)mj_pak_read_bytes() - a->load_from, k = a->load_len ? got / (a->load_len / 100u + 1u) : 0;
    lv_obj_t *b = a->state == ST_BOOT ? a->boot_bar : a->load_bar;
    if (k > 100) k = 100;
    if ((int32_t)k != lv_bar_get_value(b)) lv_bar_set_value(b, (int32_t)k, LV_ANIM_OFF);
}

void ui_result(app_t *a)
{
    game_t *g = &a->game;
    const racer_t *m = &g->r[g->me];
    char b[320], t[16];
    int of = 0, pl = game_place(g, &of), k = 0;
    const char *title = _("¡Llegaste!");
    b[0] = 0;
#define ADD(...) do { if (k < (int)sizeof b) k += snprintf(b + k, sizeof b - (size_t)k, __VA_ARGS__); } while (0)
    int32_t best = (int32_t)(m->best_lap * 100.0f), was = rec_get("l", a->r_place, a->r_rev, 0);
    bool mine = !a->pilot || a->pilot_rec;
    bool newlap = mine && best > 0 && (!was || best < was);
    if (newlap) rec_set("l", a->r_place, a->r_rev, 0, best);
    if (a->r_mode == GM_GATES) {
        title = _("Tiempo");
        int32_t r = rec_get("g", a->r_place, a->r_rev, 0);
        ADD("%s: %d\n", _("Boyas"), g->gates);
        if (mine && g->gates > r) {
            rec_set("g", a->r_place, a->r_rev, 0, g->gates);
            ADD("%s\n", _("¡Récord nuevo!"));
        } else {
            ADD("%s: %d\n", _("Récord de boyas"), (int)r);
        }
    } else {
        ui_time(t, sizeof t, m->time);
        if (a->r_mode != GM_TRIAL) {
            if (a->r_mode == GM_LINK) {
                bool lost = a->net.peer_done && a->net.peer_time < m->time;
                title = !a->net.peer_done || !lost ? _("¡Ganaste!") : _("Perdiste");
            } else if (pl == 1) {
                title = _("¡Ganaste!");
                if (mine) rec_set("w", 0, 0, 0, rec_get("w", 0, 0, 0) + 1);
            }
            ADD("%s %d / %d\n", _("Puesto"), a->r_mode == GM_LINK ? (a->net.peer_done && a->net.peer_time < m->time ? 2 : 1) : pl, of);
        }
        ADD("%s %s\n", _("Tiempo"), t);
        if (a->r_mode == GM_TRIAL) {
            int32_t c = (int32_t)(m->time * 100.0f), r = rec_get("t", a->r_place, a->r_rev, a->r_laps);
            if (mine && c > 0 && (!r || c < r)) {
                rec_set("t", a->r_place, a->r_rev, a->r_laps, c);
                a->ghost_new = true;
                ADD("%s\n", _("¡Récord nuevo!"));
            } else if (r) {
                ui_time(t, sizeof t, (float)r * 0.01f);
                ADD("%s %s\n", _("Récord"), t);
            }
        }
        if (a->r_mode == GM_LINK && a->net.peer_done) {
            ui_time(t, sizeof t, a->net.peer_time);
            ADD("%s %s\n", a->partner, t);
        }
    }
    if (best > 0) {
        ui_time(t, sizeof t, m->best_lap);
        ADD("%s %s%s\n", _("Mejor vuelta"), t, newlap ? " " LV_SYMBOL_OK : "");
    }
    if (m->missed > 0) ADD("%s: %d\n", _("Boyas perdidas"), m->missed);
    if (g->air_best > 0.4f) ADD("%s %d.%d s", _("Mejor salto"), (int)g->air_best, (int)(g->air_best * 10.0f) % 10);
#undef ADD
    lv_label_set_text(a->res_title, title);
    lv_label_set_text(a->res_body, b);
}

void ui_show(app_t *a, int st)
{
    char b[120];
    switch (st) {
    case ST_BOOT:
        a->load_from = (uint32_t)mj_pak_read_bytes();
        a->load_len = 3000000;
        break;
    case ST_SETUP: setup_refresh(a); break;
    case ST_GARAGE: garage_refresh(a); break;
    case ST_SETTINGS: settings_refresh(a); break;
    case ST_LOADING: {
        static const char *const TIP[5] = {
            N_("Soltá el turbo a la salida de las curvas: se llena con cada boya y cada salto."),
            N_("La flecha sobre la boya dice de qué lado hay que pasarla."),
            N_("La estela de otro te mueve: cruzala de frente o aprovechá el salto."),
            N_("Tocá el mapa para cambiar de cámara, y arriba a la izquierda para la pausa."),
            N_("Frenar antes de doblar cierra la curva."),
        };
        a->load_from = (uint32_t)mj_pak_read_bytes();
        a->load_len = a->menu_place == a->r_place ? 160000 : 1100000;
        snprintf(b, sizeof b, "%s", place_name(a->r_place));
        lv_label_set_text(lv_obj_get_child(a->panel[ST_LOADING], 0), b);
        lv_label_set_text(lv_obj_get_child(a->panel[ST_LOADING], 2), _(TIP[(uint32_t)aos_hal_uptime_ms() / 7 % 5]));
        lv_bar_set_value(a->load_bar, 0, LV_ANIM_OFF);
        break;
    }
    case ST_PAUSE:
        snprintf(b, sizeof b, "%s: %s", _("Cámara"), lv_label_get_text(a->cfg_val[3]));
        b_text(a->pause_cam, b);
        if (a->link_on) lv_obj_add_flag(a->pause_again, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(a->pause_again, LV_OBJ_FLAG_HIDDEN);
        break;
    default: break;
    }
    for (int i = 0; i < ST_N; i++) {
        if (a->panel[i] && i != st) lv_obj_add_flag(a->panel[i], LV_OBJ_FLAG_HIDDEN);
    }
    if (a->panel[st]) {
#if !defined(ESP_PLATFORM)
        /* no panel to push to: the canvas shows the picture that moves */
        if (st == ST_MENU || st == ST_GARAGE) lv_obj_set_style_bg_opa(a->panel[st], LV_OPA_TRANSP, 0);
#endif
        lv_obj_remove_flag(a->panel[st], LV_OBJ_FLAG_HIDDEN);
    }
}

void ui_build(app_t *a)
{
    build_menu(a);
    build_setup(a);
    build_garage(a);
    build_settings(a);
    build_misc(a);
    settings_refresh(a);
}

/* --------------------------------------------------------------------------
 * The words and figures that go inside the frame, drawn once by LVGL
 * -------------------------------------------------------------------------- */

static bool mask(hmask_t *o, const char *txt, const lv_font_t *font, int edge)
{
    lv_point_t sz;
    lv_text_get_size(&sz, txt, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int w = sz.x + 2, h = sz.y;
    if (w <= 2 || h <= 0) return false;
    lv_draw_buf_t *db = lv_draw_buf_create((uint32_t)w, (uint32_t)h, LV_COLOR_FORMAT_L8, 0);
    if (!db) return false;
    lv_obj_t *c = lv_canvas_create(lv_layer_top());
    lv_obj_add_flag(c, LV_OBJ_FLAG_HIDDEN);
    lv_canvas_set_draw_buf(c, db);
    lv_canvas_fill_bg(c, lv_color_hex(0x000000), LV_OPA_COVER);
    lv_layer_t layer;
    lv_canvas_init_layer(c, &layer);
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.color = lv_color_hex(0xFFFFFF);
    d.font = font;
    d.text = txt;
    lv_area_t area = { 1, 0, w - 1, h - 1 };
    lv_draw_label(&layer, &d, &area);
    lv_canvas_finish_layer(c, &layer);
    uint8_t *t = (uint8_t *)mj_malloc((size_t)w * (size_t)h);
    bool ok = t != NULL;
    if (t) {
        for (int y = 0; y < h; y++) memcpy(t + (size_t)y * (size_t)w, db->data + (size_t)y * db->header.stride, (size_t)w);
        /* without the empty rows of the font's line */
        int y0 = 0, y1 = h;
        for (bool blank = true; blank && y0 < h - 1;) {
            for (int x = 0; x < w; x++) blank = blank && t[y0 * w + x] < 24;
            if (blank) y0++;
        }
        for (bool blank = true; blank && y1 > y0 + 1;) {
            for (int x = 0; x < w; x++) blank = blank && t[(y1 - 1) * w + x] < 24;
            if (blank) y1--;
        }
        /* figures keep the whole line, so that they stand on one */
        if (font == &aos_montserrat_48 && w < 60) y0 = 0, y1 = h;
        if (edge < 0) y0 = 0, y1 = h, edge = -edge;
        ok = hud_bake(o, t + (size_t)y0 * (size_t)w, w, y1 - y0, edge);
    }
    free(t);
    lv_obj_delete(c);
    lv_draw_buf_destroy(db);
    return ok;
}

void ui_masks(app_t *a)
{
    static const lv_font_t *const F[HF_FONTS] = { &aos_montserrat_48, &aos_montserrat_28, &aos_montserrat_20 };
    static const int EDGE[HF_FONTS] = { -3, -2, -1 };
    static const char C[] = HG_CHARS;
    for (int f = 0; f < HF_FONTS; f++) {
        for (int i = 0; i < HG_N; i++) {
            char s[2] = { C[i], 0 };
            mask(&a->hud.g[f][i], s, F[f], EDGE[f]);
        }
    }
    const char *w[HW_N] = {
        [HW_LAP] = _("VUELTA"), [HW_KMH] = "km/h", [HW_GO] = _("¡YA!"), [HW_LASTLAP] = _("ÚLTIMA VUELTA"), [HW_FINISH] = _("¡LLEGADA!"),
        [HW_MISS] = _("BOYA PERDIDA"), [HW_WRONG] = _("AL REVÉS"), [HW_RELAY] = _("¡RELEVO!"), [HW_TIMEUP] = _("SIN TIEMPO"),
        [HW_LOW] = _("¡APURATE!"), [HW_BEST] = _("MEJOR VUELTA"), [HW_JUMP] = _("¡SALTO!"), [HW_RESCUE] = _("AL AGUA OTRA VEZ"),
        [HW_TURBO] = _("TURBO"), [HW_GATES] = _("BOYAS"), [HW_LEG] = _("POSTA"), [HW_TITLE] = "MAREJADA",
    };
    for (int i = 0; i < HW_N; i++) {
        bool small = i == HW_LAP || i == HW_KMH || i == HW_TURBO || i == HW_GATES || i == HW_LEG;
        const lv_font_t *f = small ? &aos_montserrat_14 : (i == HW_TITLE ? &aos_montserrat_48 : &aos_montserrat_36);
        lv_point_t sz;
        lv_text_get_size(&sz, w[i], f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        /* a long translation gets smaller letters, not a cut word */
        if (i == HW_TURBO && sz.x > 54) f = &aos_montserrat_14;
        else if (!small && sz.x > AOS_SCREEN_W - 24) f = &aos_montserrat_28;
        if (!small && f == &aos_montserrat_28) {
            lv_text_get_size(&sz, w[i], f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
            if (sz.x > AOS_SCREEN_W - 24) f = &aos_montserrat_20;
        }
        mask(&a->hud.w[i], w[i], f, small ? 1 : 3);
    }
}
