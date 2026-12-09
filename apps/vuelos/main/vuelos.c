/*
 * VUELOS - the aircraft passing near, live, on a wrist radar
 *
 * A port of P4OS's Vuelos to the watch: its logic (the reading of readsb's
 * JSON, the tracks, the movement between readings, the routes, the alerts)
 * and none of its drawing. P4OS lays the aircraft over a vector map on a
 * 720x1280 panel; here the map is what fits a 368x448 screen read on the
 * wrist or in the hand: a radar disc north up, two range rings, the
 * airports of a pack on the card, and the place (Clima's city) in the
 * middle.
 *
 * The screen, fullscreen:
 *
 *   the radar   a disc of radius R around (CX, CY). Each aircraft is its
 *               shape turned to its track, coloured by altitude, with the
 *               line of where it will be in RANGE-seconds, its trail of the
 *               last readings and a label (callsign and altitude) where
 *               labels do not run into each other. A finger on one picks
 *               it; anywhere else lets it go.
 *   the bar     minus and plus change the range (six steps), the middle
 *               says how many there are and how old the reading is, or why
 *               there are none, and opens the list.
 *   the card    the picked one: callsign, type, registration, route,
 *               altitude and climb, speed, distance and direction. A touch
 *               or the back gesture closes it.
 *   the list    every aircraft by distance; a row picks it on the radar.
 *               The units (aviation or metric) are switched there.
 *
 * Drawing: one RGB565 canvas, the size of the screen, in PSRAM. The
 * background (disc, rings, compass, airports) is made with LVGL's drawing
 * into it and kept in a second buffer; each frame copies the background
 * back, draws what moves by hand (vl_draw.c) and the labels with LVGL, and
 * invalidates the radar's rows only (the bar and the card stay put). Frames
 * come as often as the fastest aircraft on screen moves a pixel: 5 a second
 * at most, one every two seconds at least, none with the screen off.
 *
 * Development switches (simulator; getenv() is NULL on the board):
 *   VUELOS_PLACE=lat,lon[,name]   the place, instead of Clima's
 *   VUELOS_FAKE=http://...        tools/fake_adsb.py instead of the services
 *   VUELOS_PICK=<callsign>        picks that aircraft when it shows up
 *   VUELOS_SCREEN=list            opens the list after the first reading
 *   VUELOS_RANGE=<0..5>           the range step
 *   VUELOS_AUDIT=1                logs every text of the bar and the card
 *                                 that does not fit its box, in the language
 *                                 in use (the bar's states cannot all be seen)
 */
#include "aos_app.h"
#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_theme.h"
#include "aos_ui.h"
#include "vuelos.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Radar rings around a small aircraft, as the app draws it. */
static const uint8_t VUELOS_ICON[] = {
    AIC_HEADER,
    AIC_RING(84, 3, AIC_C_LIT(0x3ED6C6), 110),
    AIC_RING(46, 3, AIC_C_LIT(0x3ED6C6), 150),
    AIC_RECT(AIC_CENTER,   0,  -1,  9, 50, 5, AIC_C_TEXT, 255),   /* fuselage */
    AIC_RECT(AIC_CENTER,   0,  -5, 52, 10, 5, AIC_C_TEXT, 255),   /* wings    */
    AIC_RECT(AIC_CENTER,   0,  19, 24,  8, 4, AIC_C_TEXT, 255),   /* tail     */
    AIC_END
};

#define SCR_W       368
#define SCR_H       448
#define CX          184
#define CY          186
#define R           172             /* the radar's radius, px */
#define BAR_Y       366             /* the radar's rows end here */
#define CARD_X      8
#define CARD_Y      292
#define CARD_W      352
#define CARD_H      150
#define TICK_MS     100
#define LIST_ROWS   40
#define MAX_LABELS  14

#define C_DISC      0x031113
#define C_RING      0x2A6E68
#define C_RING2     0x1B4844
#define C_AXIS      0x0E2A28
#define C_COMPASS   0x7FB8B0
#define C_AIRPORT   0x9488D8
#define C_AP_TEXT   0x8A82BE
#define C_DIM       0x8E8E93
#define C_KEY       0x1C1C1E
#define C_EMERG     0xFF453A

enum { UNITS_AVIATION = 0, UNITS_METRIC };

/* the range steps: the outer ring, and the inner one at half of it */
static const int RANGE_KM[] = { 4, 10, 20, 50, 100, 200 };
static const int RANGE_NM[] = { 4, 10, 20, 40, 80, 160 };
#define N_RANGES 6

static const char *const DIR8[8] = {
    N_("N"), N_("NE"), N_("E"), N_("SE"), N_("S"), N_("SO"), N_("O"), N_("NO"),
};

typedef struct {
    float   x, y;                   /* screen */
    int16_t i;                      /* index in feed.ac */
    int16_t size;
    float   d;                      /* px from the centre */
} spot_t;

typedef struct {
    int x0, y0, x1, y1;
} box_t;

typedef struct {
    aos_app_t  *self;
    lv_obj_t   *root;
    lv_obj_t   *canvas;
    uint16_t   *fb, *bg;
    vl_fb_t     f;
    lv_timer_t *timer;
    bool        bg_dirty;

    vl_feed_t   feed;
    vl_air_t    air;
    char        city[40];
    int32_t     lat10k, lon10k;
    bool        forced;             /* VUELOS_PLACE */
    uint32_t    place_ms;

    int         range, units;
    float       km;                 /* the range in km */
    float       k;                  /* px per km */

    int         sel;                /* index in feed.ac, -1 none */
    uint32_t    sel_hex;
    uint8_t     sel_route_state;
    spot_t      spot[VL_MAX_AC];
    box_t       bgbox[40];
    int         nbgbox;
    /* the label placement's scratch: off the LVGL task's stack */
    box_t       placed[VL_MAX_AC + MAX_LABELS + 96 + 40];
    int         shown_ap[64];
    int         nspot;

    uint32_t    drawn_ms, interval_ms, bar_ms, reading_ms;
    int         readings_seen;
    bool        picked_env, list_env;

    /* the bar */
    lv_obj_t   *minus, *plus, *mid, *l1, *l2;
    /* the card */
    lv_obj_t   *card, *c_flight, *c_tag, *c_desc, *c_route, *c_val[3], *c_cap[3];
    /* the list */
    lv_obj_t   *list, *list_box, *list_units, *list_empty;
    lv_obj_t   *row[LIST_ROWS], *row_name[LIST_ROWS], *row_alt[LIST_ROWS], *row_sub[LIST_ROWS];
    int         row_ac[LIST_ROWS];
    int         nrows;
    uint32_t    list_ms;

    /* measurements, for the log */
    uint32_t    m_frames, m_us, m_t0;
} vl_app_t;

static void frame(vl_app_t *a, uint32_t now);

/* lroundf is not in the firmware's table */
static inline int32_t rnd(float v)
{
    return (int32_t)floorf(v + 0.5f);
}

/* --------------------------------------------------------------------------
 * Preferences and the place
 * -------------------------------------------------------------------------- */

static int32_t pref_i(const char *key, int32_t def)
{
    int32_t v;
    return aos_hal_pref_get_i32(key, &v) ? v : def;
}

static void set_range(vl_app_t *a)
{
    if (a->range < 0) a->range = 0;
    if (a->range >= N_RANGES) a->range = N_RANGES - 1;
    a->km = a->units == UNITS_METRIC ? (float)RANGE_KM[a->range] : (float)RANGE_NM[a->range] * 1.852f;
    a->k = (float)R / a->km;
    a->feed.radius_km = a->km;
    a->bg_dirty = true;
}

static void air_reload(vl_app_t *a)
{
    char path[200];
    const char *dir = aos_hal_path_apps();
    snprintf(path, sizeof path, "%s/vuelos.pak", dir ? dir : ".");
    /* the farthest range of both units, so a change of range reads nothing */
    vl_air_load(&a->air, path, a->feed.lat, a->feed.lon, (float)RANGE_NM[N_RANGES - 1] * 1.852f * 1.05f);
}

/* Clima's city, from the system's preferences (the portal writes them
 * too); VUELOS_PLACE in the simulator. True if it changed. */
static bool place_read(vl_app_t *a)
{
    const char *env = getenv("VUELOS_PLACE");
    if (env && env[0]) {
        if (a->forced) return false;
        float la = 0, lo = 0;
        char name[40] = "";
        const char *c1 = strchr(env, ',');
        la = strtof(env, NULL);
        if (c1) lo = strtof(c1 + 1, NULL);
        const char *c2 = c1 ? strchr(c1 + 1, ',') : NULL;
        if (c2) snprintf(name, sizeof name, "%s", c2 + 1);
        a->forced = true;
        a->feed.lat = la;
        a->feed.lon = lo;
        a->feed.have_place = c1 != NULL;
        snprintf(a->city, sizeof a->city, "%s", name);
        return true;
    }
    int32_t lat = 0, lon = 0;
    bool ok = aos_hal_pref_get_i32("clima_lat", &lat) && aos_hal_pref_get_i32("clima_lon", &lon);
    if (ok == a->feed.have_place && lat == a->lat10k && lon == a->lon10k) return false;
    a->lat10k = lat;
    a->lon10k = lon;
    a->feed.have_place = ok;
    a->feed.lat = (float)lat / 1e4f;
    a->feed.lon = (float)lon / 1e4f;
    a->city[0] = 0;
    aos_hal_pref_get_str("clima_city", a->city, sizeof a->city);
    return true;
}

static void place_apply(vl_app_t *a, uint32_t now)
{
    for (int i = 0; i < a->feed.nac; i++) a->feed.ac[i].used = false;
    a->feed.nac = 0;
    a->feed.ok_ms = 0;
    a->feed.count = 0;
    a->feed.err = 0;
    a->sel = -1;
    a->sel_hex = 0;
    vl_feed_soon(&a->feed, now);
    if (a->feed.have_place) air_reload(a);
    else vl_air_free(&a->air);
    a->bg_dirty = true;
    aos_hal_log("vuelos", "the place: %s (%.4f, %.4f)%s", a->city, (double)a->feed.lat, (double)a->feed.lon,
                a->feed.have_place ? "" : ", none");
}

/* --------------------------------------------------------------------------
 * Text in the chosen units
 * -------------------------------------------------------------------------- */

/* 12345 -> "12 345", with a no-break space */
static void thousands(int v, char *out, size_t n)
{
    char t[16];
    int neg = v < 0;
    unsigned u = (unsigned)(neg ? -v : v);
    snprintf(t, sizeof t, "%u", u);
    size_t l = strlen(t), o = 0;
    if (neg && o + 1 < n) out[o++] = '-';
    for (size_t i = 0; i < l && o + 4 < n; i++) {
        out[o++] = t[i];
        size_t left = l - 1 - i;
        if (left && left % 3 == 0) {
            out[o++] = (char)0xC2;
            out[o++] = (char)0xA0;
        }
    }
    out[o] = 0;
}

static void fmt_alt(const vl_app_t *a, const vl_ac_t *ac, char *out, size_t n)
{
    char t[20];
    if (ac->ground) snprintf(out, n, "%s", _("en tierra"));
    else if (!ac->has_alt) snprintf(out, n, "-");
    else if (a->units == UNITS_METRIC) {
        thousands((int)roundf((float)ac->alt_ft * 0.3048f / 10.0f) * 10, t, sizeof t);
        snprintf(out, n, "%s m", t);
    } else {
        thousands((int)ac->alt_ft / 25 * 25, t, sizeof t);
        snprintf(out, n, "%s ft", t);
    }
}

/* the label's short altitude: FL350, 4500 ft, 3200 m */
static void fmt_alt_short(const vl_app_t *a, const vl_ac_t *ac, char *out, size_t n)
{
    if (ac->ground) snprintf(out, n, "%s", _("en tierra"));
    else if (!ac->has_alt) out[0] = 0;
    else if (a->units == UNITS_METRIC) snprintf(out, n, "%d m", (int)roundf((float)ac->alt_ft * 0.3048f / 10.0f) * 10);
    else if (ac->alt_ft >= 10000) snprintf(out, n, "FL%03d", (int)((ac->alt_ft + 50) / 100));
    else snprintf(out, n, "%d ft", (int)(ac->alt_ft / 100 * 100));
}

static void fmt_speed(const vl_app_t *a, const vl_ac_t *ac, char *out, size_t n)
{
    if (!ac->has_gs) snprintf(out, n, "-");
    else if (a->units == UNITS_METRIC) snprintf(out, n, "%d km/h", (int)roundf(ac->gs_kt * 1.852f));
    else snprintf(out, n, "%d kt", (int)roundf(ac->gs_kt));
}

static void fmt_vrate(const vl_app_t *a, const vl_ac_t *ac, char *out, size_t n)
{
    char t[20];
    int v = ac->vr_fpm;
    if (!ac->has_vr || ac->ground || (v > -200 && v < 200)) {
        snprintf(out, n, "%s", _("altura"));
        return;
    }
    const char *sym = v > 0 ? LV_SYMBOL_UP : LV_SYMBOL_DOWN;
    if (a->units == UNITS_METRIC) {
        float ms = fabsf((float)v) * 0.3048f / 60.0f;
        snprintf(out, n, "%s %.1f m/s", sym, (double)ms);
    } else {
        thousands(abs(v) / 50 * 50, t, sizeof t);
        snprintf(out, n, "%s %s ft/min", sym, t);
    }
}

static void fmt_dist(const vl_app_t *a, float km, char *out, size_t n)
{
    float v = a->units == UNITS_METRIC ? km : km / 1.852f;
    const char *u = a->units == UNITS_METRIC ? "km" : "NM";
    if (v < 10) snprintf(out, n, "%.1f %s", (double)v, u);
    else snprintf(out, n, "%d %s", (int)roundf(v), u);
}

static const char *dir_of(float x, float y)
{
    float b = atan2f(x, y) * 180.0f / 3.14159265f;
    if (b < 0) b += 360;
    return _(DIR8[(int)((b + 22.5f) / 45.0f) % 8]);
}

static const char *name_of(const vl_ac_t *ac, char *buf, size_t n)
{
    if (ac->flight[0]) return ac->flight;
    if (ac->reg[0]) return ac->reg;
    snprintf(buf, n, "%06X", (unsigned)(ac->hex & 0xFFFFFF));
    return buf;
}

/* --------------------------------------------------------------------------
 * The background: disc, rings, compass, airports, the place
 * -------------------------------------------------------------------------- */

static void layer_text(lv_layer_t *layer, const char *s, const lv_font_t *font, uint32_t rgb, int opa, int x, int y,
                       int w, int h, lv_text_align_t align)
{
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.text = s;
    d.text_local = 1;
    d.font = font;
    d.color = lv_color_hex(rgb);
    d.opa = (lv_opa_t)opa;
    d.align = align;
    lv_area_t ar = { x, y, x + w - 1, y + h - 1 };
    lv_draw_label(layer, &d, &ar);
}

static int text_w(const char *s, const lv_font_t *font)
{
    lv_point_t p;
    lv_text_get_size(&p, s, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return (int)p.x;
}

static bool box_hits(const box_t *b, const box_t *list, int n)
{
    for (int i = 0; i < n; i++)
        if (b->x0 < list[i].x1 && b->x1 > list[i].x0 && b->y0 < list[i].y1 && b->y1 > list[i].y0) return true;
    return false;
}

static box_t ring_label(vl_app_t *a, lv_layer_t *layer, float km_ring, float r)
{
    char t[24];
    float v = a->units == UNITS_METRIC ? km_ring : km_ring / 1.852f;
    snprintf(t, sizeof t, "%d %s", (int)roundf(v), a->units == UNITS_METRIC ? "km" : "NM");
    /* just inside the ring, on its south-east diagonal */
    int w = text_w(t, &aos_montserrat_14);
    int x = (int)((float)CX + r * 0.7071f) - w - 4;
    int y = (int)((float)CY + r * 0.7071f) - 20;
    layer_text(layer, t, &aos_montserrat_14, C_COMPASS, 200, x, y, 80, 18, LV_TEXT_ALIGN_LEFT);
    return (box_t){ x - 2, y, x + w + 2, y + 18 };
}

static void background(vl_app_t *a)
{
    lv_canvas_fill_bg(a->canvas, lv_color_hex(0), LV_OPA_COVER);
    lv_layer_t layer;
    lv_canvas_init_layer(a->canvas, &layer);

    lv_draw_rect_dsc_t disc;
    lv_draw_rect_dsc_init(&disc);
    disc.bg_color = lv_color_hex(C_DISC);
    disc.radius = LV_RADIUS_CIRCLE;
    lv_area_t da = { CX - R, CY - R, CX + R, CY + R };
    lv_draw_rect(&layer, &disc, &da);

    /* the axes, faint */
    lv_draw_line_dsc_t ln;
    lv_draw_line_dsc_init(&ln);
    ln.color = lv_color_hex(C_AXIS);
    ln.width = 1;
    ln.p1.x = CX - R + 4; ln.p1.y = CY; ln.p2.x = CX + R - 4; ln.p2.y = CY;
    lv_draw_line(&layer, &ln);
    ln.p1.x = CX; ln.p1.y = CY - R + 4; ln.p2.x = CX; ln.p2.y = CY + R - 4;
    lv_draw_line(&layer, &ln);

    lv_draw_arc_dsc_t arc;
    lv_draw_arc_dsc_init(&arc);
    arc.center.x = CX;
    arc.center.y = CY;
    arc.start_angle = 0;
    arc.end_angle = 360;
    arc.color = lv_color_hex(C_RING2);
    arc.width = 1;
    arc.radius = R / 2;
    lv_draw_arc(&layer, &arc);
    arc.color = lv_color_hex(C_RING);
    arc.width = 2;
    arc.radius = R;
    lv_draw_arc(&layer, &arc);

    /* the ticks: every 10 degrees, longer every 30 */
    ln.color = lv_color_hex(C_RING);
    for (int deg = 0; deg < 360; deg += 10) {
        float t = (float)deg * 3.14159265f / 180.0f;
        float len = deg % 30 ? 5.0f : 10.0f;
        float s = sinf(t), c = cosf(t);
        ln.p1.x = (int32_t)rnd((float)CX + s * (float)(R - 1));
        ln.p1.y = (int32_t)rnd((float)CY - c * (float)(R - 1));
        ln.p2.x = (int32_t)rnd((float)CX + s * ((float)R - len));
        ln.p2.y = (int32_t)rnd((float)CY - c * ((float)R - len));
        lv_draw_line(&layer, &ln);
    }

    /* the cardinal points */
    static const char *const CARD4[4] = { N_("N"), N_("E"), N_("S"), N_("O") };
    for (int i = 0; i < 4; i++) {
        float t = (float)i * 3.14159265f / 2;
        int x = (int)rnd((float)CX + sinf(t) * (float)(R - 26)) - 20;
        int y = (int)rnd((float)CY - cosf(t) * (float)(R - 26)) - 10;
        layer_text(&layer, _(CARD4[i]), aos_font_small, i ? C_COMPASS : 0xE6F4F0, 255, x, y, 40, 22,
                   LV_TEXT_ALIGN_CENTER);
    }

    /* the airports: the large ones always, the medium ones up to 100 km,
     * the small ones up to 20 km; a code where it runs into no other text
     * and no other airport */
    box_t *placed = a->placed;
    const int cap = 96;
    int np = 0;
    placed[np++] = ring_label(a, &layer, a->km / 2, (float)R / 2);
    placed[np++] = ring_label(a, &layer, a->km, (float)R);
    /* the compass letters and the ring labels keep their place */
    placed[np++] = (box_t){ CX - 16, CY - R + 14, CX + 16, CY - R + 38 };
    placed[np++] = (box_t){ CX - 16, CY + R - 38, CX + 16, CY + R - 14 };
    placed[np++] = (box_t){ CX + R - 40, CY - 12, CX + R - 12, CY + 12 };
    placed[np++] = (box_t){ CX - R + 12, CY - 12, CX - R + 40, CY + 12 };
    placed[np++] = (box_t){ CX - 9, CY - 9, CX + 9, CY + 9 };
    /* what the aircraft's labels keep off as well */
    memcpy(a->bgbox, placed, sizeof(box_t) * (size_t)np);
    a->nbgbox = np;
    int *shown = a->shown_ap, ns = 0;
    for (int pass = AP_LARGE; pass <= AP_SMALL; pass++) {
        if (pass == AP_MEDIUM && a->km > 110) break;
        if (pass == AP_SMALL && a->km > 25) break;
        for (int i = 0; i < a->air.n && ns < 64; i++) {
            const vl_airport_t *ap = &a->air.ap[i];
            if (ap->kind != pass) continue;
            float sx = (float)CX + ap->x * a->k, sy = (float)CY - ap->y * a->k;
            float dx = sx - CX, dy = sy - CY;
            if (dx * dx + dy * dy > (float)(R - 10) * (float)(R - 10)) continue;
            int rad = pass == AP_LARGE ? 6 : pass == AP_MEDIUM ? 4 : 3;
            lv_draw_arc_dsc_t ar;
            lv_draw_arc_dsc_init(&ar);
            ar.center.x = rnd(sx);
            ar.center.y = rnd(sy);
            ar.start_angle = 0;
            ar.end_angle = 360;
            ar.color = lv_color_hex(C_AIRPORT);
            ar.opa = pass == AP_SMALL ? 150 : 220;
            ar.width = 2;
            ar.radius = rad;
            lv_draw_arc(&layer, &ar);
            shown[ns++] = i;
            if (np < cap)
                placed[np++] = (box_t){ (int)sx - rad - 1, (int)sy - rad - 1, (int)sx + rad + 1, (int)sy + rad + 1 };
        }
    }
    for (int j = 0; j < ns && np < cap; j++) {
        const vl_airport_t *ap = &a->air.ap[shown[j]];
        bool label = ap->kind == AP_LARGE || (ap->kind == AP_MEDIUM && a->km <= 55) ||
                     (ap->kind == AP_SMALL && a->km <= 12);
        if (!label) continue;
        float sx = (float)CX + ap->x * a->k, sy = (float)CY - ap->y * a->k;
        int w = text_w(ap->code, &aos_montserrat_14) + 2;
        box_t b = { (int)sx + 8, (int)sy - 8, (int)sx + 8 + w, (int)sy + 9 };
        if (box_hits(&b, placed, np)) {
            b = (box_t){ (int)sx - 8 - w, (int)sy - 8, (int)sx - 8, (int)sy + 9 };
            if (box_hits(&b, placed, np)) continue;
        }
        placed[np++] = b;
        if (a->nbgbox < (int)(sizeof a->bgbox / sizeof a->bgbox[0])) a->bgbox[a->nbgbox++] = b;
        layer_text(&layer, ap->code, &aos_montserrat_14, C_AP_TEXT, 230, b.x0, b.y0, w + 2, 18, LV_TEXT_ALIGN_LEFT);
    }
    lv_canvas_finish_layer(a->canvas, &layer);

    /* the place */
    vl_ring(&a->f, CX, CY, 6, 1.6f, 0xE6F4F0, 220);
    vl_dot(&a->f, CX, CY, 2, 0xE6F4F0, 255);

    memcpy(a->bg, a->fb, (size_t)SCR_W * BAR_Y * 2);
    a->bg_dirty = false;
}

/* --------------------------------------------------------------------------
 * A frame
 * -------------------------------------------------------------------------- */

static bool emergency(const vl_ac_t *ac)
{
    return ac->has_sq && (ac->sq == 7500 || ac->sq == 7600 || ac->sq == 7700);
}

static int spot_cmp(const void *x, const void *y)
{
    const spot_t *p = (const spot_t *)x, *q = (const spot_t *)y;
    return p->d < q->d ? -1 : p->d > q->d;
}

static void labels(vl_app_t *a, lv_layer_t *layer, int clip_y)
{
    box_t *placed = a->placed;
    int np = 0;
    /* the shapes themselves are not covered */
    for (int i = 0; i < a->nspot; i++) {
        int h = a->spot[i].size / 2;
        placed[np++] = (box_t){ (int)a->spot[i].x - h, (int)a->spot[i].y - h, (int)a->spot[i].x + h,
                                (int)a->spot[i].y + h };
    }
    for (int i = 0; i < a->nbgbox; i++) placed[np++] = a->bgbox[i];
    int shown = 0;
    const int lh = 16;
    /* the picked one and any emergency first, then from the centre out */
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < a->nspot && shown < MAX_LABELS; i++) {
            const spot_t *s = &a->spot[i];
            const vl_ac_t *ac = &a->feed.ac[s->i];
            bool picked = s->i == a->sel;
            if ((pass == 0) != (picked || emergency(ac))) continue;
            char nb[12], alt[24];
            const char *name = name_of(ac, nb, sizeof nb);
            fmt_alt_short(a, ac, alt, sizeof alt);
            int w = text_w(name, &aos_montserrat_14);
            int w2 = alt[0] ? text_w(alt, &aos_montserrat_14) : 0;
            if (w2 > w) w = w2;
            w += 2;
            int h = alt[0] ? 2 * lh : lh;
            int half = s->size / 2;
            const int cx = (int)s->x, cy = (int)s->y;
            box_t cand[4] = {
                { cx + half + 3, cy - h / 2 - 4, cx + half + 3 + w, cy + h / 2 - 4 },
                { cx - half - 3 - w, cy - h / 2 - 4, cx - half - 3, cy + h / 2 - 4 },
                { cx - w / 2, cy + half + 1, cx + w / 2, cy + half + 1 + h },
                { cx - w / 2, cy - half - 1 - h, cx + w / 2, cy - half - 1 },
            };
            int k;
            for (k = 0; k < 4; k++) {
                box_t *b = &cand[k];
                if (b->x0 < 2 || b->x1 > SCR_W - 2 || b->y0 < 2 || b->y1 > clip_y - 2) continue;
                /* the corners inside the disc, give or take */
                bool out = false;
                const int xs[2] = { b->x0, b->x1 }, ys[2] = { b->y0, b->y1 };
                for (int q = 0; q < 4 && !out; q++) {
                    float dx = (float)xs[q & 1] - CX, dy = (float)ys[q >> 1] - CY;
                    out = dx * dx + dy * dy > (float)(R + 4) * (float)(R + 4);
                }
                if (out) continue;
                /* its own shape does not count against it */
                box_t mine = placed[i];
                placed[i] = (box_t){ 0, 0, 0, 0 };
                bool hit = box_hits(b, placed, np);
                placed[i] = mine;
                if (!hit) break;
            }
            if (k == 4) continue;
            placed[np++] = cand[k];
            shown++;
            bool em = emergency(ac);
            uint32_t c1 = em ? C_EMERG : picked ? 0xFFFFFF : 0xD8E6E4;
            int opa = picked || em ? 255 : 215;
            int x = k == 1 ? cand[k].x0 : cand[k].x0 + 1;
            lv_text_align_t al = k == 1 ? LV_TEXT_ALIGN_RIGHT : k >= 2 ? LV_TEXT_ALIGN_CENTER : LV_TEXT_ALIGN_LEFT;
            layer_text(layer, name, &aos_montserrat_14, c1, opa, x, cand[k].y0, w, lh + 2, al);
            if (alt[0])
                layer_text(layer, alt, &aos_montserrat_14, vl_alt_rgb(ac), opa, x, cand[k].y0 + lh, w, lh + 2, al);
        }
}

static void frame(vl_app_t *a, uint32_t now)
{
    uint32_t t0 = (uint32_t)aos_hal_uptime_ms();
    if (a->bg_dirty) background(a);
    const int clip_y = lv_obj_has_flag(a->card, LV_OBJ_FLAG_HIDDEN) ? BAR_Y : CARD_Y;
    memcpy(a->fb, a->bg, (size_t)SCR_W * clip_y * 2);
    a->f.clip_y1 = clip_y;

    /* where each one is now, and the fastest on screen */
    a->nspot = 0;
    float fastest = 0;
    for (int i = 0; i < a->feed.nac; i++) {
        vl_ac_t *ac = &a->feed.ac[i];
        if (!ac->used) continue;
        float x, y;
        vl_ac_pos(ac, now, &x, &y);
        float sx = (float)CX + x * a->k, sy = (float)CY - y * a->k;
        float d = sqrtf((sx - CX) * (sx - CX) + (sy - CY) * (sy - CY));
        if (d > (float)R + 2) continue;
        spot_t *s = &a->spot[a->nspot++];
        s->x = sx;
        s->y = sy;
        s->i = (int16_t)i;
        s->size = (int16_t)vl_shape_size(ac->kind);
        s->d = d;
        float v = sqrtf(ac->vx * ac->vx + ac->vy * ac->vy) * a->k;
        if (v > fastest) fastest = v;
    }
    qsort(a->spot, (size_t)a->nspot, sizeof(spot_t), spot_cmp);

    /* the trails and the lines ahead, under every shape */
    const float ahead_s = a->km;            /* 50 km: where it will be in 50 s */
    for (int j = 0; j < a->nspot; j++) {
        const spot_t *s = &a->spot[j];
        const vl_ac_t *ac = &a->feed.ac[s->i];
        uint32_t c = vl_alt_rgb(ac);
        bool picked = s->i == a->sel;
        for (int t = 0; t < ac->ntrail; t++) {
            /* oldest first, the newest brightest; the last is the fix itself */
            int idx = (ac->trail_i - ac->ntrail + t + VL_TRAIL) % VL_TRAIL;
            float px = (float)CX + ac->trail_x[idx] * a->k, py = (float)CY - ac->trail_y[idx] * a->k;
            int alpha = (picked ? 90 : 45) + (picked ? 150 : 90) * (t + 1) / (ac->ntrail + 1);
            vl_dot(&a->f, px, py, picked ? 1.6f : 1.2f, c, alpha);
        }
        if (ac->vx != 0 || ac->vy != 0) {
            float ex = s->x + ac->vx * ahead_s * a->k, ey = s->y - ac->vy * ahead_s * a->k;
            vl_line(&a->f, s->x, s->y, ex, ey, c, picked ? 230 : 150);
        }
    }
    int picked_j = -1;
    for (int j = a->nspot - 1; j >= 0; j--) {
        const spot_t *s = &a->spot[j];
        const vl_ac_t *ac = &a->feed.ac[s->i];
        if (s->i == a->sel) {
            picked_j = j;
            continue;
        }
        if (emergency(ac)) vl_ring(&a->f, s->x, s->y, (float)s->size * 0.5f + 7, 2, C_EMERG, 255);
        vl_shape_draw(&a->f, ac->kind, ac->trk, s->x, s->y, vl_alt_rgb(ac));
    }
    if (picked_j >= 0) {
        const spot_t *s = &a->spot[picked_j];
        const vl_ac_t *ac = &a->feed.ac[s->i];
        vl_ring(&a->f, s->x, s->y, (float)s->size * 0.5f + 6, 2, emergency(ac) ? C_EMERG : 0xFFFFFF, 255);
        vl_shape_draw(&a->f, ac->kind, ac->trk, s->x, s->y, vl_alt_rgb(ac));
    }

    lv_layer_t layer;
    lv_canvas_init_layer(a->canvas, &layer);
    labels(a, &layer, clip_y);
    lv_canvas_finish_layer(a->canvas, &layer);

    lv_area_t ar;
    lv_obj_get_coords(a->canvas, &ar);
    ar.y2 = ar.y1 + clip_y - 1;
    lv_obj_invalidate_area(a->canvas, &ar);

    /* as often as the fastest moves a pixel, and quickly while a new
     * reading's corrections glide away */
    uint32_t iv = fastest > 0.5f ? (uint32_t)(1000.0f / fastest) : 2000;
    if (iv < 200) iv = 200;
    if (iv > 2000) iv = 2000;
    if (now - a->reading_ms < 1500) iv = 200;
    a->interval_ms = iv;
    a->drawn_ms = now;

    uint32_t took = (uint32_t)aos_hal_uptime_ms() - t0;
    a->m_frames++;
    a->m_us += took;
    if (a->m_frames == 40) {
        uint32_t in = 0, ps = 0;
        aos_hal_heap_info(&in, &ps);
        aos_hal_log("vuelos", "40 frames in %u s: %u ms each drawing, %d on screen; heap %u KB internal, %u KB PSRAM",
                    (unsigned)((now - a->m_t0) / 1000), (unsigned)(a->m_us / 40), a->nspot, (unsigned)(in / 1024),
                    (unsigned)(ps / 1024));
        a->m_frames = 0;
        a->m_us = 0;
        a->m_t0 = now;
    }
}

/* --------------------------------------------------------------------------
 * The bar
 * -------------------------------------------------------------------------- */

static void bar_update(vl_app_t *a, uint32_t now)
{
    char l1[64], l2[96];
    const vl_feed_t *f = &a->feed;
    bool online = aos_hal_net_state() == AOS_NET_CONNECTED;
    l2[0] = 0;
    if (!f->have_place) {
        snprintf(l1, sizeof l1, "%s", _("Sin ubicación"));
        snprintf(l2, sizeof l2, "%s", _("Elegí tu ciudad en Clima"));
    } else if (!f->ok_ms) {
        if (!online) {
            snprintf(l1, sizeof l1, "%s", _("Sin wifi"));
            snprintf(l2, sizeof l2, "%s", _("Los aviones llegan con la red"));
        } else if (f->err == AOS_HTTP_ERR_SIN_HORA) {
            snprintf(l1, sizeof l1, "%s", _("Buscando aviones..."));
            snprintf(l2, sizeof l2, "%s", _("Esperando la hora"));
        } else if (f->err == 429) {
            snprintf(l1, sizeof l1, "%s", _("adsb.fi pide esperar"));
            snprintf(l2, sizeof l2, "%s", _("Demasiadas consultas"));
        } else if (f->err == AOS_HTTP_ERR_MEM) {
            snprintf(l1, sizeof l1, "%s", _("Sin memoria"));
            snprintf(l2, sizeof l2, "adsb.fi");
        } else if (f->err) {
            snprintf(l1, sizeof l1, "%s", _("adsb.fi no responde"));
            if (f->err > 0) snprintf(l2, sizeof l2, _("Error %d, reintentando"), f->err);
            else snprintf(l2, sizeof l2, "%s", _("Reintentando..."));
        } else {
            snprintf(l1, sizeof l1, "%s", _("Buscando aviones..."));
            snprintf(l2, sizeof l2, "adsb.fi");
        }
    } else {
        if (f->count == 0) snprintf(l1, sizeof l1, "%s", _("Ningún avión cerca"));
        else if (f->count == 1) snprintf(l1, sizeof l1, "%s", _("1 avión"));
        else snprintf(l1, sizeof l1, _("%d aviones"), f->count);
        uint32_t age = (now - f->ok_ms) / 1000;
        char when[40];
        if (age < 5) snprintf(when, sizeof when, "%s", _("ahora"));
        else if (age < 90) snprintf(when, sizeof when, _("hace %u s"), (unsigned)age);
        else snprintf(when, sizeof when, _("hace %u min"), (unsigned)(age / 60));
        if (!online) snprintf(l2, sizeof l2, "%s " LV_SYMBOL_BULLET " %s", _("sin red"), when);
        else if (f->err) snprintf(l2, sizeof l2, "%s " LV_SYMBOL_BULLET " %s", _("sin respuesta"), when);
        else snprintf(l2, sizeof l2, "adsb.fi " LV_SYMBOL_BULLET " %s", when);
    }
    lv_label_set_text(a->l1, l1);
    lv_label_set_text(a->l2, l2);
    a->bar_ms = now;
}

/* --------------------------------------------------------------------------
 * The card of the picked one
 * -------------------------------------------------------------------------- */

static void card_update(vl_app_t *a)
{
    if (a->sel < 0) {
        lv_obj_add_flag(a->card, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    const vl_ac_t *ac = &a->feed.ac[a->sel];
    char nb[12], t[96], u[48];
    lv_label_set_text(a->c_flight, name_of(ac, nb, sizeof nb));

    if (emergency(ac)) {
        snprintf(t, sizeof t, "%04u", (unsigned)ac->sq);
        lv_obj_set_style_text_color(a->c_tag, lv_color_hex(C_EMERG), 0);
    } else if (ac->mil) {
        snprintf(t, sizeof t, "%s", _("militar"));
        lv_obj_set_style_text_color(a->c_tag, lv_color_hex(0xFF9F0A), 0);
    } else {
        snprintf(t, sizeof t, "%s", ac->type);
        lv_obj_set_style_text_color(a->c_tag, lv_color_hex(C_DIM), 0);
    }
    lv_label_set_text(a->c_tag, t);

    t[0] = 0;
    if (ac->desc[0]) snprintf(t, sizeof t, "%s", ac->desc);
    else if (ac->type[0]) snprintf(t, sizeof t, "%s", ac->type);
    if (ac->reg[0] && strcmp(ac->reg, ac->flight)) {
        size_t l = strlen(t);
        snprintf(t + l, sizeof t - l, "%s%s", l ? "  " LV_SYMBOL_BULLET "  " : "", ac->reg);
    }
    lv_label_set_text(a->c_desc, t);

    const vl_route_t *r = vl_route_of(&a->feed, ac, false);
    if (r && r->state == 1) {
        if (r->from_city[0] && r->to_city[0])
            snprintf(t, sizeof t, "%s  " LV_SYMBOL_RIGHT "  %s", r->from_city, r->to_city);
        else
            snprintf(t, sizeof t, "%s  " LV_SYMBOL_RIGHT "  %s", r->from, r->to);
        lv_obj_set_style_text_color(a->c_route, lv_color_hex(0xFFFFFF), 0);
    } else {
        snprintf(t, sizeof t, "%s", !r ? "" : r->state == 0 ? _("Buscando la ruta...") : _("Ruta desconocida"));
        lv_obj_set_style_text_color(a->c_route, lv_color_hex(C_DIM), 0);
    }
    lv_label_set_text(a->c_route, t);
    a->sel_route_state = r ? (uint8_t)(r->state + 1) : 0;

    fmt_alt(a, ac, t, sizeof t);
    lv_label_set_text(a->c_val[0], t);
    lv_obj_set_style_text_color(a->c_val[0], lv_color_hex(vl_alt_rgb(ac)), 0);
    fmt_vrate(a, ac, t, sizeof t);
    lv_label_set_text(a->c_cap[0], t);
    fmt_speed(a, ac, t, sizeof t);
    lv_label_set_text(a->c_val[1], t);
    float x, y;
    vl_ac_pos(ac, (uint32_t)aos_hal_uptime_ms(), &x, &y);
    fmt_dist(a, sqrtf(x * x + y * y), u, sizeof u);
    snprintf(t, sizeof t, "%s %s", u, dir_of(x, y));
    lv_label_set_text(a->c_val[2], t);
    lv_obj_remove_flag(a->card, LV_OBJ_FLAG_HIDDEN);
}

static void select_ac(vl_app_t *a, int i)
{
    if (i >= 0 && (i >= a->feed.nac || !a->feed.ac[i].used)) i = -1;
    a->sel = i;
    a->sel_hex = i >= 0 ? a->feed.ac[i].hex : 0;
    if (i >= 0) vl_route_of(&a->feed, &a->feed.ac[i], true);
    card_update(a);
    frame(a, (uint32_t)aos_hal_uptime_ms());
}

/* --------------------------------------------------------------------------
 * The list
 * -------------------------------------------------------------------------- */

static void list_close(vl_app_t *a)
{
    lv_obj_add_flag(a->list, LV_OBJ_FLAG_HIDDEN);
    a->bg_dirty = true;
    frame(a, (uint32_t)aos_hal_uptime_ms());
}

static void row_cb(lv_event_t *e)
{
    vl_app_t *a = (vl_app_t *)lv_event_get_user_data(e);
    lv_obj_t *row = lv_event_get_current_target(e);
    for (int i = 0; i < a->nrows; i++)
        if (a->row[i] == row) {
            int ac = a->row_ac[i];
            lv_obj_add_flag(a->list, LV_OBJ_FLAG_HIDDEN);
            select_ac(a, ac);
            return;
        }
}

static lv_obj_t *label_at(lv_obj_t *parent, const lv_font_t *font, uint32_t rgb, int x, int y, int w, int h,
                          lv_text_align_t align)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(rgb), 0);
    lv_obj_set_style_text_align(l, align, 0);
    lv_obj_set_pos(l, x, y);
    lv_obj_set_size(l, w, h);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_label_set_text(l, "");
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

static void list_fill(vl_app_t *a)
{
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    /* by distance, from where each one is now */
    int idx[VL_MAX_AC];
    float dist[VL_MAX_AC];
    int n = 0;
    for (int i = 0; i < a->feed.nac; i++) {
        const vl_ac_t *ac = &a->feed.ac[i];
        if (!ac->used) continue;
        float x, y;
        vl_ac_pos(ac, now, &x, &y);
        float d = sqrtf(x * x + y * y);
        if (d > a->km * 1.05f) continue;
        int j = n++;
        while (j > 0 && dist[j - 1] > d) {
            idx[j] = idx[j - 1];
            dist[j] = dist[j - 1];
            j--;
        }
        idx[j] = i;
        dist[j] = d;
    }
    if (n > LIST_ROWS) n = LIST_ROWS;
    while (a->nrows < n) {
        int i = a->nrows++;
        lv_obj_t *r = lv_obj_create(a->list_box);
        lv_obj_remove_style_all(r);
        lv_obj_set_size(r, 352, 62);
        lv_obj_set_pos(r, 8, i * 68);
        lv_obj_set_style_bg_color(r, lv_color_hex(0x121618), 0);
        lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(r, 16, 0);
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(r, row_cb, LV_EVENT_CLICKED, a);
        a->row[i] = r;
        a->row_name[i] = label_at(r, aos_font_body, 0xFFFFFF, 16, 7, 170, 26, LV_TEXT_ALIGN_LEFT);
        a->row_alt[i] = label_at(r, aos_font_body, 0xFFFFFF, 176, 7, 160, 26, LV_TEXT_ALIGN_RIGHT);
        a->row_sub[i] = label_at(r, aos_font_small, C_DIM, 16, 35, 320, 22, LV_TEXT_ALIGN_LEFT);
    }
    for (int i = 0; i < a->nrows; i++) {
        if (i >= n) {
            lv_obj_add_flag(a->row[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        const vl_ac_t *ac = &a->feed.ac[idx[i]];
        char nb[12], t[64], d[24];
        a->row_ac[i] = idx[i];
        lv_label_set_text(a->row_name[i], name_of(ac, nb, sizeof nb));
        fmt_alt(a, ac, t, sizeof t);
        lv_label_set_text(a->row_alt[i], t);
        lv_obj_set_style_text_color(a->row_alt[i], lv_color_hex(vl_alt_rgb(ac)), 0);
        float x, y;
        vl_ac_pos(ac, now, &x, &y);
        fmt_dist(a, dist[i], d, sizeof d);
        if (ac->type[0]) snprintf(t, sizeof t, "%s  " LV_SYMBOL_BULLET "  %s %s", ac->type, d, dir_of(x, y));
        else snprintf(t, sizeof t, "%s %s", d, dir_of(x, y));
        lv_label_set_text(a->row_sub[i], t);
        lv_obj_remove_flag(a->row[i], LV_OBJ_FLAG_HIDDEN);
    }
    if (n) lv_obj_add_flag(a->list_empty, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_remove_flag(a->list_empty, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(a->list_units, a->units == UNITS_METRIC ? "m  " LV_SYMBOL_BULLET "  km/h" : "ft  " LV_SYMBOL_BULLET "  kt");
    a->list_ms = now;
}

static void list_open(vl_app_t *a)
{
    list_fill(a);
    lv_obj_scroll_to_y(a->list_box, 0, LV_ANIM_OFF);
    lv_obj_remove_flag(a->list, LV_OBJ_FLAG_HIDDEN);
}

static void units_cb(lv_event_t *e)
{
    vl_app_t *a = (vl_app_t *)lv_event_get_user_data(e);
    a->units = a->units == UNITS_METRIC ? UNITS_AVIATION : UNITS_METRIC;
    aos_hal_pref_set_i32("vl_units", a->units);
    set_range(a);
    vl_feed_soon(&a->feed, (uint32_t)aos_hal_uptime_ms());
    list_fill(a);
    card_update(a);
}

/* --------------------------------------------------------------------------
 * Touch
 * -------------------------------------------------------------------------- */

static void radar_cb(lv_event_t *e)
{
    vl_app_t *a = (vl_app_t *)lv_event_get_user_data(e);
    lv_point_t p;
    lv_indev_t *in = lv_indev_active();
    if (!in) return;
    lv_indev_get_point(in, &p);
    lv_area_t co;
    lv_obj_get_coords(a->canvas, &co);
    float x = (float)(p.x - co.x1), y = (float)(p.y - co.y1);
    int best = -1;
    float bd = 34 * 34;     /* a fingertip around the shape */
    for (int i = 0; i < a->nspot; i++) {
        float dx = a->spot[i].x - x, dy = a->spot[i].y - y;
        float d = dx * dx + dy * dy;
        if (d < bd) {
            bd = d;
            best = a->spot[i].i;
        }
    }
    select_ac(a, best);
}

static void card_cb(lv_event_t *e)
{
    select_ac((vl_app_t *)lv_event_get_user_data(e), -1);
}

static void zoom(vl_app_t *a, int step)
{
    int r = a->range + step;
    if (r < 0 || r >= N_RANGES) return;
    a->range = r;
    aos_hal_pref_set_i32("vl_range", r);
    set_range(a);
    vl_feed_soon(&a->feed, (uint32_t)aos_hal_uptime_ms());
    frame(a, (uint32_t)aos_hal_uptime_ms());
}

static void minus_cb(lv_event_t *e)
{
    zoom((vl_app_t *)lv_event_get_user_data(e), -1);
}

static void plus_cb(lv_event_t *e)
{
    zoom((vl_app_t *)lv_event_get_user_data(e), 1);
}

static void mid_cb(lv_event_t *e)
{
    vl_app_t *a = (vl_app_t *)lv_event_get_user_data(e);
    if (a->feed.have_place) list_open(a);
}

/* --------------------------------------------------------------------------
 * The alerts of a reading: one toast, the most serious first
 * -------------------------------------------------------------------------- */

static void alerts(vl_app_t *a, uint32_t now)
{
    int best = -1, what = 0;
    for (int i = 0; i < a->feed.nac; i++) {
        vl_ac_t *ac = &a->feed.ac[i];
        if (!ac->used || ac->seen_ms != a->feed.ok_ms) continue;
        float x, y;
        vl_ac_pos(ac, now, &x, &y);
        float d = sqrtf(x * x + y * y);
        bool over = !ac->ground && ac->has_alt && ac->alt_ft <= 10000 && d <= 3.0f;
        if (d > 6.0f) ac->alerted &= (uint8_t)~ALERT_OVER;
        int w = 0;
        if (emergency(ac) && !(ac->alerted & ALERT_EMERG)) w = ALERT_EMERG;
        else if (over && !(ac->alerted & ALERT_OVER)) w = ALERT_OVER;
        if (w && (best < 0 || w > what)) {
            best = i;
            what = w;
        }
    }
    if (best < 0) return;
    vl_ac_t *ac = &a->feed.ac[best];
    ac->alerted |= (uint8_t)what;
    char nb[12], txt[80];
    const char *name = name_of(ac, nb, sizeof nb);
    /* short: the toast is one line */
    if (what == ALERT_EMERG) {
        const char *why = ac->sq == 7700 ? _("emergencia") : ac->sq == 7600 ? _("sin radio") : _("secuestro");
        snprintf(txt, sizeof txt, "%s: %s %04u", name, why, (unsigned)ac->sq);
    } else {
        snprintf(txt, sizeof txt, "%s: %s", _("Pasa encima"), name);
    }
    aos_ui_toast(txt, 4000);
    aos_hal_log("vuelos", "alert: %s", txt);
}

/* --------------------------------------------------------------------------
 * The timer
 * -------------------------------------------------------------------------- */

static void tick_cb(lv_timer_t *t)
{
    vl_app_t *a = (vl_app_t *)lv_timer_get_user_data(t);
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    bool on = aos_hal_display_is_on();

    if (now - a->place_ms > 5000) {
        a->place_ms = now;
        if (place_read(a)) place_apply(a, now);
    }

    int readings = a->feed.readings;
    bool changed = vl_feed_pump(&a->feed, now, on);
    bool fresh = a->feed.readings != readings;
    if (fresh) {
        a->reading_ms = now;
        alerts(a, now);
    }

    /* the picked one may have gone */
    if (a->sel >= 0 && (a->sel >= a->feed.nac || !a->feed.ac[a->sel].used || a->feed.ac[a->sel].hex != a->sel_hex)) {
        int found = -1;
        for (int i = 0; i < a->feed.nac && a->sel_hex; i++)
            if (a->feed.ac[i].used && a->feed.ac[i].hex == a->sel_hex) found = i;
        a->sel = found;
        if (found < 0) a->sel_hex = 0;
        card_update(a);
    }

    /* development: VUELOS_PICK and VUELOS_SCREEN */
    if (fresh && !a->picked_env) {
        const char *pick = getenv("VUELOS_PICK");
        if (pick && pick[0])
            for (int i = 0; i < a->feed.nac; i++)
                if (a->feed.ac[i].used && !strcmp(a->feed.ac[i].flight, pick)) {
                    a->picked_env = true;
                    select_ac(a, i);
                    break;
                }
    }
    if (fresh && !a->list_env) {
        const char *scr = getenv("VUELOS_SCREEN");
        a->list_env = true;
        if (scr && !strcmp(scr, "list")) list_open(a);
    }

    if (!on) return;
    bool list = !lv_obj_has_flag(a->list, LV_OBJ_FLAG_HIDDEN);
    if (changed || now - a->bar_ms >= 1000) bar_update(a, now);
    if (a->sel >= 0) {
        const vl_route_t *r = vl_route_of(&a->feed, &a->feed.ac[a->sel], true);
        uint8_t st = r ? (uint8_t)(r->state + 1) : 0;
        if (fresh || st != a->sel_route_state || now - a->drawn_ms >= 2000) card_update(a);
    }
    if (list) {
        if (fresh || now - a->list_ms >= 3000) list_fill(a);
        return;
    }
    if (fresh || a->bg_dirty || now - a->drawn_ms >= a->interval_ms) frame(a, now);
}

/* --------------------------------------------------------------------------
 * Building the screen
 * -------------------------------------------------------------------------- */

static lv_obj_t *round_key(lv_obj_t *parent, int x, int y, int d, const char *sym, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, d, d);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(C_KEY), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x3A3A3C), LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(b, 8);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    lv_obj_t *l = lv_label_create(b);
    lv_obj_set_style_text_font(l, aos_font_body, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(0x3ED6C6), 0);
    lv_label_set_text(l, sym);
    lv_obj_center(l);
    return b;
}

static void build_card(vl_app_t *a)
{
    lv_obj_t *c = lv_obj_create(a->root);
    lv_obj_remove_style_all(c);
    lv_obj_set_pos(c, CARD_X, CARD_Y);
    lv_obj_set_size(c, CARD_W, CARD_H);
    lv_obj_set_style_bg_color(c, lv_color_hex(0x15191B), 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(c, 26, 0);
    lv_obj_set_style_border_color(c, lv_color_hex(0x2A3436), 0);
    lv_obj_set_style_border_width(c, 1, 0);
    lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(c, card_cb, LV_EVENT_CLICKED, a);
    a->card = c;
    a->c_flight = label_at(c, aos_font_title, 0xFFFFFF, 18, 8, 200, 34, LV_TEXT_ALIGN_LEFT);
    a->c_tag = label_at(c, aos_font_body, C_DIM, 200, 14, 134, 26, LV_TEXT_ALIGN_RIGHT);
    a->c_desc = label_at(c, &aos_montserrat_14, C_DIM, 18, 44, 316, 18, LV_TEXT_ALIGN_LEFT);
    a->c_route = label_at(c, aos_font_small, 0xFFFFFF, 18, 64, 316, 22, LV_TEXT_ALIGN_LEFT);
    static const char *const CAP[3] = { N_("altura"), N_("velocidad"), N_("distancia") };
    for (int i = 0; i < 3; i++) {
        int x = 10 + i * 111;
        a->c_val[i] = label_at(c, aos_font_body, 0xFFFFFF, x, 94, 110, 26, LV_TEXT_ALIGN_CENTER);
        a->c_cap[i] = label_at(c, &aos_montserrat_14, C_DIM, x, 121, 110, 18, LV_TEXT_ALIGN_CENTER);
        lv_label_set_text(a->c_cap[i], _(CAP[i]));
    }
    lv_obj_add_flag(c, LV_OBJ_FLAG_HIDDEN);
}

static void build_list(vl_app_t *a)
{
    lv_obj_t *l = lv_obj_create(a->root);
    lv_obj_remove_style_all(l);
    lv_obj_set_pos(l, 0, 0);
    lv_obj_set_size(l, SCR_W, SCR_H);
    lv_obj_set_style_bg_color(l, lv_color_hex(0), 0);
    lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
    lv_obj_add_flag(l, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_SCROLLABLE);
    a->list = l;
    lv_obj_t *title = label_at(l, aos_font_title, 0xFFFFFF, 22, 22, 180, 36, LV_TEXT_ALIGN_LEFT);
    lv_label_set_text(title, _("Aviones"));

    lv_obj_t *u = lv_obj_create(l);
    lv_obj_remove_style_all(u);
    lv_obj_set_pos(u, 206, 18);
    lv_obj_set_size(u, 146, 44);
    lv_obj_set_style_radius(u, 22, 0);
    lv_obj_set_style_bg_color(u, lv_color_hex(C_KEY), 0);
    lv_obj_set_style_bg_opa(u, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(u, lv_color_hex(0x3A3A3C), LV_STATE_PRESSED);
    lv_obj_add_flag(u, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(u, units_cb, LV_EVENT_CLICKED, a);
    a->list_units = label_at(u, aos_font_small, 0x3ED6C6, 0, 11, 146, 22, LV_TEXT_ALIGN_CENTER);

    lv_obj_t *box = lv_obj_create(l);
    lv_obj_remove_style_all(box);
    lv_obj_set_pos(box, 0, 76);
    lv_obj_set_size(box, SCR_W, SCR_H - 76);
    lv_obj_set_scroll_dir(box, LV_DIR_VER);
    lv_obj_set_style_pad_bottom(box, 24, 0);
    a->list_box = box;
    a->list_empty = label_at(l, aos_font_body, C_DIM, 0, 200, SCR_W, 28, LV_TEXT_ALIGN_CENTER);
    lv_label_set_text(a->list_empty, _("Ningún avión cerca"));
    lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
}

/* VUELOS_AUDIT: what the bar and the card could say, against their boxes */
static void audit(void)
{
    static const struct {
        const char *s;
        const lv_font_t **font;
        int w;
    } T[] = {
        { N_("Sin ubicación"), &aos_font_body, SCR_W - 160 },
        { N_("Elegí tu ciudad en Clima"), NULL, SCR_W - 160 },
        { N_("Sin wifi"), &aos_font_body, SCR_W - 160 },
        { N_("Los aviones llegan con la red"), NULL, SCR_W - 160 },
        { N_("Buscando aviones..."), &aos_font_body, SCR_W - 160 },
        { N_("Esperando la hora"), NULL, SCR_W - 160 },
        { N_("adsb.fi pide esperar"), &aos_font_body, SCR_W - 160 },
        { N_("Demasiadas consultas"), NULL, SCR_W - 160 },
        { N_("Sin memoria"), &aos_font_body, SCR_W - 160 },
        { N_("adsb.fi no responde"), &aos_font_body, SCR_W - 160 },
        { N_("Error %d, reintentando"), NULL, SCR_W - 160 },
        { N_("Reintentando..."), NULL, SCR_W - 160 },
        { N_("Ningún avión cerca"), &aos_font_body, SCR_W - 160 },
        { N_("%d aviones"), &aos_font_body, SCR_W - 160 },
        { N_("Buscando la ruta..."), &aos_font_small, 316 },
        { N_("Ruta desconocida"), &aos_font_small, 316 },
        { N_("altura"), NULL, 110 },
        { N_("velocidad"), NULL, 110 },
        { N_("distancia"), NULL, 110 },
        { N_("militar"), &aos_font_body, 134 },
        { N_("Aviones"), &aos_font_title, 180 },
    };
    char t[96];
    int bad = 0;
    for (size_t i = 0; i < sizeof T / sizeof T[0]; i++) {
        const lv_font_t *f = T[i].font ? *T[i].font : &aos_montserrat_14;
        snprintf(t, sizeof t, _(T[i].s), 88);
        int w = text_w(t, f);
        if (w > T[i].w) {
            bad++;
            aos_hal_log("vuelos", "AUDIT too wide: '%s' %d px in %d", t, w, T[i].w);
        }
    }
    /* the bar's second line with a reading: what is wrong, and its age */
    static const char *const WHY[2] = { N_("sin red"), N_("sin respuesta") };
    for (int i = 0; i < 2; i++) {
        snprintf(t, sizeof t, "%s " LV_SYMBOL_BULLET " ", _(WHY[i]));
        size_t l = strlen(t);
        snprintf(t + l, sizeof t - l, _("hace %u min"), 59u);
        int w = text_w(t, &aos_montserrat_14);
        if (w > SCR_W - 160) {
            bad++;
            aos_hal_log("vuelos", "AUDIT too wide: '%s' %d px in %d", t, w, SCR_W - 160);
        }
    }
    aos_hal_log("vuelos", "AUDIT: %d text(s) too wide", bad);
}

static void *vuelos_create(aos_app_t *self, lv_obj_t *root)
{
    vl_app_t *a = (vl_app_t *)calloc(1, sizeof(vl_app_t));
    if (!a) return NULL;
    a->self = self;
    a->root = root;
    a->sel = -1;
    lv_obj_set_style_bg_color(root, lv_color_hex(0), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);

    a->fb = (uint16_t *)malloc((size_t)SCR_W * SCR_H * 2);
    a->bg = (uint16_t *)malloc((size_t)SCR_W * BAR_Y * 2);
    if (!a->fb || !a->bg || !vl_feed_init(&a->feed) || !vl_shapes_init()) {
        aos_hal_log("vuelos", "no memory for the frames");
        free(a->fb);
        free(a->bg);
        vl_feed_free(&a->feed);
        free(a);
        lv_obj_t *l = aos_label(root, _("Sin memoria"), aos_font_body, lv_color_hex(0xFFFFFF));
        lv_obj_center(l);
        return NULL;
    }
    memset(a->fb, 0, (size_t)SCR_W * SCR_H * 2);
    a->f.px = a->fb;
    a->f.w = SCR_W;
    a->f.h = SCR_H;
    a->f.clip_y1 = BAR_Y;

    a->canvas = lv_canvas_create(root);
    lv_canvas_set_buffer(a->canvas, a->fb, SCR_W, SCR_H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(a->canvas, 0, 0);
    lv_obj_set_size(a->canvas, SCR_W, SCR_H);
    lv_image_set_antialias(a->canvas, false);
    lv_obj_add_flag(a->canvas, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(a->canvas, radar_cb, LV_EVENT_CLICKED, a);

    a->minus = round_key(root, 12, 378, 60, LV_SYMBOL_MINUS, minus_cb, a);
    a->plus = round_key(root, SCR_W - 72, 378, 60, LV_SYMBOL_PLUS, plus_cb, a);
    lv_obj_t *mid = lv_obj_create(root);
    lv_obj_remove_style_all(mid);
    lv_obj_set_pos(mid, 80, 372);
    lv_obj_set_size(mid, SCR_W - 160, 72);
    lv_obj_add_flag(mid, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(mid, mid_cb, LV_EVENT_CLICKED, a);
    a->mid = mid;
    a->l1 = label_at(mid, aos_font_body, 0xFFFFFF, 0, 8, SCR_W - 160, 26, LV_TEXT_ALIGN_CENTER);
    a->l2 = label_at(mid, &aos_montserrat_14, C_DIM, 0, 38, SCR_W - 160, 20, LV_TEXT_ALIGN_CENTER);

    build_card(a);
    build_list(a);

    a->units = (int)pref_i("vl_units", UNITS_AVIATION) == UNITS_METRIC ? UNITS_METRIC : UNITS_AVIATION;
    a->range = (int)pref_i("vl_range", 3);
    const char *rg = getenv("VUELOS_RANGE");
    if (rg && rg[0]) a->range = atoi(rg);
    set_range(a);

    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    place_read(a);
    place_apply(a, now);
    a->place_ms = now;
    a->m_t0 = now;
    bar_update(a, now);
    frame(a, now);
    a->timer = lv_timer_create(tick_cb, TICK_MS, a);
    const char *au = getenv("VUELOS_AUDIT");
    if (au && au[0] == '1') audit();
    return a;
}

static void vuelos_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    vl_app_t *a = (vl_app_t *)inst;
    if (!a) return;
    if (a->timer) lv_timer_delete(a->timer);
    vl_feed_free(&a->feed);
    vl_air_free(&a->air);
    vl_shapes_free();
    /* the canvas before its buffer: root goes after this returns */
    if (a->canvas) lv_obj_delete(a->canvas);
    free(a->fb);
    free(a->bg);
    free(a);
}

static bool vuelos_back(aos_app_t *self, void *inst)
{
    (void)self;
    vl_app_t *a = (vl_app_t *)inst;
    if (!a) return false;
    if (!lv_obj_has_flag(a->list, LV_OBJ_FLAG_HIDDEN)) {
        list_close(a);
        return true;
    }
    if (a->sel >= 0) {
        select_ac(a, -1);
        return true;
    }
    return false;
}

static bool vuelos_init(aos_app_t *app)
{
    app->desc.id       = "aos.vuelos";
    app->desc.name     = "Vuelos";
    app->desc.icon     = "Vu";
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = 0x0D3A52;
    app->desc.color_b  = 0x051722;
    app->desc.flags    = AOS_APP_FLAG_FULLSCREEN;
    app->desc.order    = 214;
    aos_icon_set_ops(app, VUELOS_ICON, sizeof VUELOS_ICON);

    app->create  = vuelos_create;
    app->destroy = vuelos_destroy;
    app->back    = vuelos_back;
    return true;
}

AOS_APP_ENTRY(vuelos_init);
