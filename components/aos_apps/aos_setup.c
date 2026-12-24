/*
 * The setup assistant: what a watch asks the first time it is switched on.
 *
 * Language, touch calibration, Wi-Fi, time zone, phone, the gestures, done.
 * Every page can be passed without doing anything on it, and back and forward
 * go one page at a time; nothing here is a setting of its own, each page uses
 * the one Settings has.
 *
 * aos_setup_check() runs once at boot. Only a watch with nothing on it sees
 * the assistant by itself: with a network, a language or a face already
 * chosen it is marked as done, so an update never shows it to an owner. It
 * stays in Settings > About.
 *
 * It is not an app: an app would have an icon in the menu, and the language
 * change (aos_ui.c, apply_language) destroys every app. It is a box over the
 * stage that the UI knows about (aos_ui_set_modal), and being on the screen
 * and not on lv_layer_top leaves the toasts and the pairing dialog on top.
 *
 * The Wi-Fi has no keyboard on purpose: the password is typed on the phone,
 * in the watch's own page (Settings > Wi-Fi > Set up network). Two QR codes
 * take the typing out of the rest: the first joins the watch's network and,
 * once a phone is on it, the second opens the form.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "aos_apps.h"
#include "aos_settings_screens.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_settings_glyphs.h"
#include "aos_theme.h"
#include "aos_ui.h"
#include "aos_wifi_qr.h"

enum { P_LANG, P_TOUCH, P_WIFI, P_TIME, P_PHONE, P_GUIDE, P_DONE, P_COUNT };

#define PREF        "setup"         /* 0 = left half way, 1 = done or not needed */
#define TOP_H       34
#define BOTTOM_H    78
#define W           (AOS_SCREEN_W - 32)
#define AWAKE_MS    (5 * 60 * 1000)
#define LANGS       12

/* The Wi-Fi page is one of these at a time; drawn again when it changes. */
enum { W_INTRO = 1, W_RAISING, W_JOIN, W_FORM, W_CONNECTING, W_FAILED, W_CONNECTED };

static struct {
    lv_obj_t   *box, *body, *clock;
    lv_timer_t *timer;
    int         page;
    int         key;            /* what the page was drawn for: see page_key() */
    char        lang[AOS_LANG_CODE_MAX];
    aos_lang_t *langs;
    int         lang_n;
    bool        raise_ap;       /* asked for; done on the next tick           */
    bool        my_ap;          /* the setup network is up because of us      */
    bool        first;          /* opened by itself, not from Settings        */
    bool        guess_zone;     /* no time zone was ever chosen               */
    uint64_t    awake_until;
} s;

static const struct { const char *name, *tz, *utc; } ZONES[] = {
    { N_("Argentina, Uruguay, Paraguay, Brasil"), "ART3",                       "UTC-3"  },
    { N_("Chile"),                       "<-04>4<-03>,M9.1.6/24,M4.1.6/24",     "UTC-4"  },
    { N_("Bolivia, Venezuela"),          "<-04>4",                              "UTC-4"  },
    { N_("Colombia, Perú, Ecuador"),     "<-05>5",                              "UTC-5"  },
    { N_("México (Ciudad de México)"),   "CST6",                                "UTC-6"  },
    { N_("EE. UU., este"),               "EST5EDT,M3.2.0,M11.1.0",              "UTC-5"  },
    { N_("EE. UU., centro"),             "CST6CDT,M3.2.0,M11.1.0",              "UTC-6"  },
    { N_("EE. UU., montaña"),            "MST7MDT,M3.2.0,M11.1.0",              "UTC-7"  },
    { N_("EE. UU., Pacífico"),           "PST8PDT,M3.2.0,M11.1.0",              "UTC-8"  },
    { N_("Reino Unido, Portugal"),       "GMT0BST,M3.5.0/1,M10.5.0",            "UTC"    },
    { N_("España, Francia, Alemania, Italia"), "CET-1CEST,M3.5.0,M10.5.0/3",    "UTC+1"  },
    { N_("Grecia, Finlandia, Ucrania"),  "EET-2EEST,M3.5.0/3,M10.5.0/4",        "UTC+2"  },
    { N_("Turquía, Moscú"),              "MSK-3",                               "UTC+3"  },
    { N_("India"),                       "IST-5:30",                            "UTC+5:30" },
    { N_("China, Singapur"),             "CST-8",                               "UTC+8"  },
    { N_("Japón, Corea"),                "JST-9",                               "UTC+9"  },
    { N_("Australia (Sídney)"),          "AEST-10AEDT,M10.1.0,M4.1.0/3",        "UTC+10" },
    { N_("Nueva Zelanda"),               "NZST-12NZDT,M9.5.0,M4.1.0/3",         "UTC+12" },
    { "UTC",                             "UTC0",                                ""       },
};
#define ZONE_N  ((int)(sizeof ZONES / sizeof ZONES[0]))

static void show(int page);

/* -------------------------------------------------------------------------- */
/* Pieces                                                                      */
/* -------------------------------------------------------------------------- */

static lv_obj_t *text(const char *t, const lv_font_t *font, lv_color_t color)
{
    lv_obj_t *l = aos_label(s.body, t, font, color);
    lv_obj_set_width(l, W);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    return l;
}

static void icon(const char *g, lv_color_t color)
{
    lv_obj_t *dot = lv_obj_create(s.body);
    lv_obj_remove_style_all(dot);
    lv_obj_set_size(dot, 56, 56);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(dot, color, 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    lv_obj_remove_flag(dot, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *l = lv_label_create(dot);
    lv_label_set_text(l, g);
    lv_obj_set_style_text_font(l, &aos_settings_font, 0);
    lv_obj_set_style_text_color(l, AOS_C_TEXT, 0);
    lv_obj_center(l);
}

static void good(const char *t)
{
    char buf[128];
    snprintf(buf, sizeof buf, LV_SYMBOL_OK "  %s", t);
    text(buf, aos_font_read, AOS_C_GREEN);
}

/* Black on white with a white margin: half the phones do not read an
 * inverted one (aos_app_settings.c, ap_box_open). */
static void qr(const char *t, int size)
{
    lv_obj_t *q = lv_qrcode_create(s.body);
    lv_qrcode_set_size(q, size);
    lv_qrcode_set_dark_color(q, lv_color_black());
    lv_qrcode_set_light_color(q, lv_color_white());
    lv_obj_set_style_border_color(q, lv_color_white(), 0);
    lv_obj_set_style_border_width(q, 8, 0);
    lv_qrcode_update(q, t, (uint32_t)strlen(t));
}

static lv_obj_t *card(void)
{
    lv_obj_t *c = lv_obj_create(s.body);
    lv_obj_remove_style_all(c);
    lv_obj_set_width(c, W);
    lv_obj_set_height(c, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(c, AOS_C_CARD, 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(c, 18, 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    return c;
}

/* A row of a card: a text that wraps and something short at its right. With
 * a callback the whole row is the button. */
static lv_obj_t *row(lv_obj_t *c, const char *left, const char *right, lv_color_t right_color,
                     lv_event_cb_t cb, int index)
{
    lv_obj_t *r = lv_obj_create(c);
    lv_obj_remove_style_all(r);
    lv_obj_set_width(r, lv_pct(100));
    lv_obj_set_height(r, LV_SIZE_CONTENT);
    lv_obj_set_style_min_height(r, 52, 0);
    lv_obj_set_style_pad_hor(r, 14, 0);
    lv_obj_set_style_pad_ver(r, 8, 0);
    lv_obj_set_style_pad_column(r, 10, 0);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
    if (lv_obj_get_child_count(c) > 1) {
        lv_obj_set_style_border_side(r, LV_BORDER_SIDE_TOP, 0);
        lv_obj_set_style_border_width(r, 1, 0);
        lv_obj_set_style_border_color(r, AOS_C_CARD2, 0);
    }
    lv_obj_t *l = aos_label(r, left, aos_font_read, AOS_C_TEXT);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_flex_grow(l, 1);
    aos_label(r, right, aos_font_note, right_color);
    aos_make_decorative(r);
    if (cb) {
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(r, AOS_C_CARD2, LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(r, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_add_event_cb(r, cb, LV_EVENT_CLICKED, (void *)(intptr_t)index);
    }
    return r;
}

/* -------------------------------------------------------------------------- */
/* Pages                                                                       */
/* -------------------------------------------------------------------------- */

static void lang_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    const char *code = s.langs[i].code;
    if (strcmp(code, aos_i18n_current()) == 0) {
        return;
    }
    /* A first guess of the zone, for its page to open on: only while nobody
     * has chosen one. English says nothing, and Brazil shares the default. */
    if (s.guess_zone) {
        bool cet = !strcmp(code, "de") || !strcmp(code, "fr") || !strcmp(code, "it");
        aos_hal_timezone_set(cet ? "CET-1CEST,M3.5.0,M10.5.0/3" : "ART3");
    }
    aos_ui_request_language(code);      /* deferred; tick() draws the page again */
}

static void page_lang(void)
{
    /* the one page read before the language is chosen */
    text("Idioma · Language · Sprache", aos_font_body, AOS_C_TEXT);
    lv_obj_t *c = card();
    for (int i = 0; i < s.lang_n; i++) {
        bool on = strcmp(s.langs[i].code, aos_i18n_current()) == 0;
        row(c, s.langs[i].name, on ? LV_SYMBOL_OK : "", AOS_C_ACCENT, lang_cb, i);
    }
}

static void cal_cb(lv_event_t *e)
{
    (void)e;
    aos_settings_open_calibration();
}

/* By its owner: a v2 starts from a fit of its own (aos_ui.c, cal_load). */
static bool calibrated(void)
{
    int32_t v;
    return aos_hal_pref_get_i32("cal_ay", &v);
}

static void page_touch(void)
{
    icon(AOS_SG_GESTURE_TAP, AOS_C_TEAL);
    text(_("Pantalla táctil"), aos_font_title, AOS_C_TEXT);
    text(_("Tocá el centro de cinco cruces y el reloj ajusta dónde cae tu dedo."),
         aos_font_read, AOS_C_DIM);
    if (calibrated()) {
        good(_("Tactil calibrado"));
    }
    aos_button(s.body, calibrated() ? _("Repetir") : _("Calibrar"), AOS_C_ACCENT, cal_cb, NULL);
}

static void raise_cb(lv_event_t *e)
{
    (void)e;
    s.raise_ap = true;
}

static int wifi_state(void)
{
    if (aos_hal_net_state() == AOS_NET_CONNECTED) {
        return W_CONNECTED;
    }
    if (s.raise_ap) {
        return W_RAISING;
    }
    if (aos_hal_net_ap_active()) {
        return aos_hal_net_ap_stations() > 0 ? W_FORM : W_JOIN;
    }
    if (aos_hal_net_has_credentials() && aos_hal_net_enabled()) {
        return aos_hal_net_state() == AOS_NET_FAILED ? W_FAILED : W_CONNECTING;
    }
    return W_INTRO;
}

static void page_wifi(void)
{
    char buf[160];
    int st = wifi_state();

    if (st != W_JOIN && st != W_FORM) {
        icon(AOS_SG_WIFI, AOS_C_ACCENT);
        text(_("Wifi"), aos_font_title, AOS_C_TEXT);
    }
    switch (st) {
    case W_INTRO:
        text(_("Para la hora, el clima, la Tienda y el portal web. "
               "Se configura desde el teléfono: el reloj arma su propia red y vos le decís cuál es la tuya."),
             aos_font_read, AOS_C_DIM);
        aos_button(s.body, _("Conectar"), AOS_C_ACCENT, raise_cb, NULL);
        break;
    case W_RAISING:
        text(_("Levantando red..."), aos_font_read, AOS_C_DIM);
        break;
    case W_JOIN:
        text(_("1 de 2: escaneá con la cámara del teléfono y unite a la red del reloj"),
             aos_font_read, AOS_C_TEXT);
        if (aos_wifi_qr_text(buf, sizeof buf, aos_hal_net_ap_ssid(), aos_hal_net_ap_pass())) {
            qr(buf, 150);
        }
        snprintf(buf, sizeof buf, "%s\n%s %s", aos_hal_net_ap_ssid(), _("clave"),
                 aos_hal_net_ap_pass());
        text(buf, aos_font_note, AOS_C_DIM);
        break;
    case W_FORM:
        text(_("2 de 2: ahora escaneá este y elegí tu wifi en la página que se abre"),
             aos_font_read, AOS_C_TEXT);
        snprintf(buf, sizeof buf, "http://%s/wifi", aos_hal_net_ap_ip());
        qr(buf, 150);
        text(buf, aos_font_note, AOS_C_ACCENT);
        text(_("El teléfono va a avisar que esa red no tiene internet: quedate en ella."),
             aos_font_note, AOS_C_DIM);
        break;
    case W_CONNECTING:
        text(_("Conectando..."), aos_font_read, AOS_C_DIM);
        break;
    case W_FAILED:
        text(_("No se pudo conectar. Casi siempre es la clave; y la red tiene que ser de 2,4 GHz."),
             aos_font_read, AOS_C_ORANGE);
        aos_button(s.body, _("Repetir"), AOS_C_ACCENT, raise_cb, NULL);
        break;
    case W_CONNECTED:
        good(aos_hal_net_ssid());
        text(_("El teléfono ya puede volver a su wifi de siempre."), aos_font_read, AOS_C_DIM);
        break;
    }
}

static void clock_text(void)
{
    if (!s.clock) {
        return;
    }
    struct tm t;
    aos_hal_time_now(&t);
    char hm[16], buf[32];
    aos_ui_time_hm(hm, sizeof hm, t.tm_hour, t.tm_min);
    const char *ap = aos_ui_ampm(t.tm_hour);
    snprintf(buf, sizeof buf, "%s%s%s", hm, ap && ap[0] ? " " : "", ap ? ap : "");
    if (strcmp(buf, lv_label_get_text(s.clock)) != 0) {
        lv_label_set_text(s.clock, buf);
    }
}

static void zone_cb(lv_event_t *e)
{
    s.guess_zone = false;
    aos_hal_timezone_set(ZONES[(int)(intptr_t)lv_event_get_user_data(e)].tz);
    /* only the ticks change: drawing the page again would lose the scroll */
    lv_obj_t *r = lv_event_get_current_target(e);
    lv_obj_t *c = lv_obj_get_parent(r);
    for (uint32_t i = 0; i < lv_obj_get_child_count(c); i++) {
        lv_obj_t *q = lv_obj_get_child(c, (int32_t)i);
        lv_obj_t *mark = lv_obj_get_child(q, 1);
        int z = (int)(intptr_t)lv_obj_get_user_data(q);
        lv_label_set_text(mark, q == r ? LV_SYMBOL_OK : ZONES[z].utc);
        lv_obj_set_style_text_color(mark, q == r ? AOS_C_ACCENT : AOS_C_DIM, 0);
    }
    clock_text();
}

static void h12_cb(lv_event_t *e)
{
    (void)e;
    aos_hal_clock_set_12h(!aos_hal_clock_12h());
    s.key = -1;         /* drawn again on the next tick */
}

static void by_hand_cb(lv_event_t *e)
{
    (void)e;
    aos_settings_open_clock();
}

static void page_time(void)
{
    text(_("Hora"), aos_font_title, AOS_C_TEXT);
    s.clock = text("", aos_font_huge, AOS_C_TEXT);
    clock_text();

    lv_obj_t *c2 = card();
    lv_obj_t *sw = lv_switch_create(row(c2, _("Formato de 12 horas"), "", AOS_C_DIM, h12_cb, 0));
    lv_obj_set_size(sw, 52, 30);
    lv_obj_set_style_bg_color(sw, AOS_C_GREEN, LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_remove_flag(sw, LV_OBJ_FLAG_CLICKABLE);      /* the row is the button */
    lv_obj_set_state(sw, LV_STATE_CHECKED, aos_hal_clock_12h());
    if (aos_hal_net_state() != AOS_NET_CONNECTED) {
        row(c2, _("Ajustar a mano"), LV_SYMBOL_RIGHT, AOS_C_DIM, by_hand_cb, 0);
    }

    text(_("Tu zona horaria"), aos_font_read, AOS_C_DIM);
    lv_obj_t *c = card();
    const char *tz = aos_hal_timezone_get();
    /* the chosen one first: the list is longer than the screen */
    for (int chosen = 1; chosen >= 0; chosen--) {
        for (int i = 0; i < ZONE_N; i++) {
            if ((strcmp(ZONES[i].tz, tz) == 0) != chosen) {
                continue;
            }
            lv_obj_t *r = row(c, _(ZONES[i].name), chosen ? LV_SYMBOL_OK : ZONES[i].utc,
                              chosen ? AOS_C_ACCENT : AOS_C_DIM, zone_cb, i);
            lv_obj_set_user_data(r, (void *)(intptr_t)i);
        }
    }
}

static void pair_cb(lv_event_t *e)
{
    (void)e;
    aos_settings_open_pairing();
}

static void page_phone(void)
{
    icon(AOS_SG_CELLPHONE, AOS_C_GREEN);
    text(_("Teléfono"), aos_font_title, AOS_C_TEXT);
    text(_("Con un iPhone emparejado, el reloj muestra sus notificaciones y maneja la música. "
           "Con Android todavía no."), aos_font_read, AOS_C_DIM);
    if (aos_hal_bt_bonded()) {
        good(aos_hal_bt_peer()[0] ? aos_hal_bt_peer() : _("Telefono emparejado"));
    }
    aos_button(s.body, _("Emparejar telefono"), aos_hal_bt_bonded() ? AOS_C_CARD2 : AOS_C_ACCENT,
               pair_cb, NULL);
}

static void page_guide(void)
{
    text(_("Cómo se usa"), aos_font_title, AOS_C_TEXT);
    lv_obj_t *c = card();
    row(c, _("Tus apps: deslizá hacia arriba"), LV_SYMBOL_UP, AOS_C_ACCENT, NULL, 0);
    row(c, _("Centro de control: deslizá hacia abajo"), LV_SYMBOL_DOWN, AOS_C_ACCENT, NULL, 0);
    row(c, _("Volver: deslizá hacia la derecha"), LV_SYMBOL_RIGHT, AOS_C_ACCENT, NULL, 0);
    row(c, _("Otra esfera: mantené el dedo sobre ella"), LV_SYMBOL_EDIT, AOS_C_ACCENT, NULL, 0);
    row(c, _("Botón PWR: prende y apaga la pantalla"), LV_SYMBOL_POWER, AOS_C_GREEN, NULL, 0);
    row(c, _("Botón BOOT: volver; mantenido, va a la hora"), LV_SYMBOL_HOME, AOS_C_GREEN, NULL, 0);
}

static void page_done(void)
{
    icon(AOS_SG_WATCH_VARIANT, AOS_C_GREEN);
    text(_("¡Listo!"), aos_font_title, AOS_C_TEXT);
    if (aos_hal_net_state() == AOS_NET_CONNECTED) {
        text(_("Desde el navegador, el portal del reloj: más apps y esferas en la Tienda, tus fotos y tu música."),
             aos_font_read, AOS_C_DIM);
        /* the address and not <name>.local: some phones do not resolve it */
        char url[64];
        snprintf(url, sizeof url, "http://%s/", aos_hal_net_ip());
        qr(url, 110);
        snprintf(url, sizeof url, "http://%s.local", aos_hal_device_name());
        text(url, aos_font_note, AOS_C_ACCENT);
    } else {
        text(_("El wifi queda para cuando quieras, en Ajustes. Con él llegan la hora, la Tienda y el portal."),
             aos_font_read, AOS_C_DIM);
    }
    text(_("Este asistente queda en Ajustes, Acerca del reloj."), aos_font_note, AOS_C_DIM);
}

/* -------------------------------------------------------------------------- */
/* The frame                                                                   */
/* -------------------------------------------------------------------------- */

/* What the page shows and can change under it. */
static int page_key(void)
{
    switch (s.page) {
    case P_TOUCH: return calibrated();
    case P_WIFI:  return wifi_state();
    case P_TIME:
    case P_DONE:  return aos_hal_net_state() == AOS_NET_CONNECTED;
    case P_PHONE: return aos_hal_bt_bonded();
    default:      return 0;
    }
}

static void next_cb(lv_event_t *e)
{
    (void)e;
    if (s.page == P_DONE) {
        aos_setup_close();
        return;
    }
    show(s.page + 1);
}

static void back(void)
{
    if (aos_settings_screen_back()) {
        return;
    }
    if (s.page > 0) {
        show(s.page - 1);
    } else if (!s.first) {
        aos_setup_close();
    }
}

static void back_cb(lv_event_t *e)
{
    (void)e;
    back();
}

/* Leaving the Wi-Fi page without a network takes ours down. With one, the
 * portal does it itself, once its page has answered the phone (aos_web.c). */
static void ap_drop(void)
{
    s.raise_ap = false;
    if (s.my_ap && aos_hal_net_ap_active() && aos_hal_net_state() != AOS_NET_CONNECTED) {
        aos_hal_net_ap_stop();
    }
    s.my_ap = false;
}

static void draw(void)
{
    lv_obj_clean(s.box);
    s.clock = NULL;
    s.key = page_key();

    lv_obj_t *dots = lv_obj_create(s.box);
    lv_obj_remove_style_all(dots);
    lv_obj_set_size(dots, LV_SIZE_CONTENT, 8);
    lv_obj_set_flex_flow(dots, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(dots, 8, 0);
    lv_obj_align(dots, LV_ALIGN_TOP_MID, 0, 14);
    for (int i = 0; i < P_COUNT; i++) {
        lv_obj_t *d = lv_obj_create(dots);
        lv_obj_remove_style_all(d);
        lv_obj_set_size(d, i == s.page ? 22 : 8, 8);
        lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(d, i <= s.page ? AOS_C_ACCENT : AOS_C_CARD2, 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
    }

    s.body = lv_obj_create(s.box);
    lv_obj_remove_style_all(s.body);
    lv_obj_set_size(s.body, AOS_SCREEN_W, AOS_SCREEN_H - TOP_H - BOTTOM_H);
    lv_obj_set_pos(s.body, 0, TOP_H);
    lv_obj_set_flex_flow(s.body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s.body, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(s.body, 12, 0);
    lv_obj_set_style_pad_ver(s.body, 6, 0);
    lv_obj_set_scroll_dir(s.body, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s.body, LV_SCROLLBAR_MODE_OFF);

    static void (*const PAGE[P_COUNT])(void) = {
        page_lang, page_touch, page_wifi, page_time, page_phone, page_guide, page_done,
    };
    PAGE[s.page]();

    /* the foot: back, and what goes on */
    bool can_back = s.page > 0 || !s.first;
    if (can_back) {
        lv_obj_t *b = aos_button(s.box, LV_SYMBOL_LEFT, AOS_C_CARD2, back_cb, NULL);
        lv_obj_set_size(b, 72, 56);
        lv_obj_align(b, LV_ALIGN_BOTTOM_LEFT, 22, -12);
    }
    /* "Skip" where the page asks for something and nothing was done */
    bool skip = (s.page == P_WIFI && s.key != W_CONNECTED) ||
                ((s.page == P_TOUCH || s.page == P_PHONE) && !s.key);
    lv_obj_t *n = aos_button(s.box, s.page == P_DONE ? _("Empezar") : skip ? _("Saltar") : _("Siguiente"),
                             skip ? AOS_C_CARD2 : AOS_C_ACCENT, next_cb, NULL);
    lv_obj_set_size(n, can_back ? AOS_SCREEN_W - 44 - 72 - 12 : AOS_SCREEN_W - 44, 56);
    lv_obj_align(n, LV_ALIGN_BOTTOM_RIGHT, -22, -12);
}

static void show(int page)
{
    if (s.page == P_WIFI && page != P_WIFI) {
        ap_drop();
    }
    s.page = page;
    s.awake_until = aos_hal_uptime_ms() + AWAKE_MS;
    draw();
}

static void tick(lv_timer_t *t)
{
    (void)t;
    /* the phone is what gets touched on the Wi-Fi page: five minutes lit
     * from the last change, and then the watch's own timeout */
    if (aos_hal_display_state() == AOS_DISPLAY_ACTIVE && aos_hal_uptime_ms() < s.awake_until) {
        aos_hal_activity();
    }

    if (strcmp(s.lang, aos_i18n_current()) != 0) {
        snprintf(s.lang, sizeof s.lang, "%s", aos_i18n_current());
        draw();
        return;
    }
    if (s.raise_ap && s.key == W_RAISING) {     /* "raising" is on screen: it blocks a moment */
        s.raise_ap = false;
        s.my_ap = aos_hal_net_ap_start();
        if (!s.my_ap) {
            aos_ui_toast(_("No se pudo levantar la red"), 2000);
        }
    }
    clock_text();
    if (page_key() != s.key && !aos_settings_screen_open()) {
        s.awake_until = aos_hal_uptime_ms() + AWAKE_MS;
        draw();
    }
}

void aos_setup_open(void)
{
    if (s.box) {
        return;
    }
    memset(&s, 0, sizeof s);
    s.langs = lv_malloc(LANGS * sizeof *s.langs);
    if (!s.langs) {
        return;
    }
    s.lang_n = aos_i18n_scan(s.langs, LANGS);
    /* The three every watch has go first, the card's after them in the order
     * it lists them; each under its own name, Spanish too. */
    snprintf(s.langs[0].name, sizeof s.langs[0].name, "Español");
    static const char *const FIRST[] = { "es", "en", "de" };
    for (int f = 1; f < 3; f++) {
        for (int i = f + 1; i < s.lang_n; i++) {
            if (strcmp(s.langs[i].code, FIRST[f]) == 0) {
                aos_lang_t t = s.langs[i];
                memmove(&s.langs[f + 1], &s.langs[f], (size_t)(i - f) * sizeof t);
                s.langs[f] = t;
                break;
            }
        }
    }
    snprintf(s.lang, sizeof s.lang, "%s", aos_i18n_current());
    char tz[40];
    s.guess_zone = !aos_hal_pref_get_str("tz", tz, sizeof tz) || !tz[0];

    s.box = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(s.box);
    lv_obj_set_size(s.box, AOS_SCREEN_W, AOS_SCREEN_H);
    lv_obj_set_style_bg_color(s.box, AOS_C_BG, 0);
    lv_obj_set_style_bg_opa(s.box, LV_OPA_COVER, 0);
    lv_obj_add_flag(s.box, LV_OBJ_FLAG_CLICKABLE);      /* nothing reaches what is under */
    lv_obj_remove_flag(s.box, LV_OBJ_FLAG_SCROLLABLE);
    aos_ui_set_modal(s.box, back);

    int page = 0;
#ifdef AOS_SIM
    const char *env = getenv("AOS_SIM_SETUP");          /* =<page>, for screenshots */
    page = env ? atoi(env) % P_COUNT : 0;
#endif
    show(page);
    s.timer = lv_timer_create(tick, 300, NULL);
}

void aos_setup_close(void)
{
    if (!s.box) {
        return;
    }
    ap_drop();
    aos_hal_pref_set_i32(PREF, 1);
    lv_timer_delete(s.timer);
    aos_ui_set_modal(NULL, NULL);
    lv_obj_delete_async(s.box);     /* the button being pressed is inside it */
    lv_free(s.langs);
    memset(&s, 0, sizeof s);
}

void aos_setup_check(void)
{
    int32_t done;
    if (!aos_hal_pref_get_i32(PREF, &done)) {
        char v[40];
        bool used = aos_hal_net_has_credentials() ||
                    (aos_hal_pref_get_str("lang", v, sizeof v) && v[0]) ||
                    (aos_hal_pref_get_str("face", v, sizeof v) && v[0]);
        done = used;
        /* a language chosen half way and a flat battery: 0 brings it back */
        aos_hal_pref_set_i32(PREF, done);
    }
    if (!done) {
        aos_setup_open();
        s.first = true;
        draw();
    }
}
