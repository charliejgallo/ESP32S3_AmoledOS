/*
 * AmoledOS - Infographic, a watchface: much at a glance round the time.
 *
 * The time large in the middle with the date over it, and six places for
 * "complications" around it: a round gauge in each corner (an arc, a small
 * icon, the number and a short word in the arc's gap) and a wide one between
 * the two at the top and the two at the bottom (the icon, the number large
 * and a line under it). Round the edge, if asked, sixty ticks fill with the
 * seconds.
 *
 * What a place can show, chosen on its page (/face_info):
 *   - the weather: the temperature and the sky, from Open-Meteo for the
 *     Clima app's place (clima_lat, clima_lon), as the Landscape asks it;
 *   - the watch's battery, with an arc;
 *   - the day's steps against the goal, with an arc;
 *   - the next alarm and how long to it;
 *   - the iPhone's battery, and how many notifications are on the list;
 *   - the Moon's phase (faces/face_luna's own code) or the seconds.
 * The calendar's events are not there: nothing lends them to a module.
 *
 * Nearly still, by design. Nothing animates: there is no frame(). refresh()
 * (5 times a second lit) compares and returns; the watch's own figures are
 * read every 3 s, the alarms every 30 s, the Moon every 10 minutes, the
 * weather asked every 30 minutes at most, lit and in view, with the WiFi on.
 * A place is touched only when its text, arc or icon changed, and an icon is
 * redrawn into its small canvas only then. The seconds ring changes one tick
 * a second.
 *
 * Dimmed: black, the time in grey and the two middle places (unless one is
 * the seconds), nothing else. Once a minute.
 *
 * Settings: face_info.cfg beside the face (written by its page), key=value:
 *   s1..s6=clima|bateria|pasos|alarma|iphone|avisos|luna|segundos|nada
 *        (1 top left, 2 top middle, 3 top right, 4..6 the same at the bottom)
 *   color=multi|cian|verde|naranja|rosa|violeta|blanco
 *   fondo=negro|grafito|azul|verde|burdeos
 *   anillo=segundos|nada
 * The last weather known is a preference (info_wx), so the face comes up
 * with it, with no card.
 */
#include "lvgl.h"
#include "aos_watchface.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_hal.h"
#include "../../face_luna/main/luna_astro.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* aos_apps.h is not on a module's include path; the symbol is lent. */
bool aos_alarm_get(int index, int *minute_of_day, bool *enabled, int *days);

#define FACE_ID         "face.info"
#define CFG_FILE        "face_info.cfg"
#define WX_PREF         "info_wx"

#define W               368
#define H               448
#define NSLOTS          6
#define ALARMS          6

#define LOCAL_EVERY_MS  3000
#define ALARM_EVERY_MS  30000
#define MOON_EVERY_S    600
#define CFG_EVERY_MS    10000
#define FETCH_EVERY_S   1800
#define RETRY_MS        90000
#define RESP_MAX        1024

/* the places: four round ones in the corners, two wide ones between them */
#define G_R             46              /* a gauge's outer radius */
#define G_ARC           6
#define G_ICON          24
#define M_ICON          30
#define ROW_TOP         70
#define ROW_BOT         378
#define COL_L           62
#define COL_R           (W - 62)
#define TIME_Y          228
#define DATE_Y          150
#define TIME_SCALE      600             /* aos_font_huge x 2.34 */

/* the seconds ring: a rounded rectangle 'RING_IN' inside the edge */
#define RING_IN         5
#define RING_RAD        52
#define TICKS           60

typedef enum {
    K_NONE = 0, K_WEATHER, K_BATT, K_STEPS, K_ALARM, K_PHONE, K_NOTIF, K_MOON, K_SECONDS, K_N
} kind_t;

static const char *const KIND_KEY[K_N] = {
    "nada", "clima", "bateria", "pasos", "alarma", "iphone", "avisos", "luna", "segundos",
};

/* 1 top left, 2 top middle, 3 top right, 4..6 the same at the bottom */
static const kind_t DEFAULT_SLOT[NSLOTS] = { K_BATT, K_WEATHER, K_STEPS, K_PHONE, K_ALARM, K_NOTIF };

/* each kind's colour when every place has its own */
static const uint32_t KIND_COL[K_N] = {
    0x8E8E93, 0x64D2FF, 0x30D158, 0xFF9F0A, 0xBF5AF2, 0x409CFF, 0xFF453A, 0xE8E2C8, 0xFFD60A,
};

typedef struct { const char *key; uint32_t rgb; } named_t;

static const named_t ACCENTS[] = {
    { "multi", 0 }, { "cian", 0x5AC8FA }, { "verde", 0x32D74B }, { "naranja", 0xFF9F0A },
    { "rosa", 0xFF375F }, { "violeta", 0xBF5AF2 }, { "blanco", 0xE5E5EA },
};
#define NACCENTS (int)(sizeof(ACCENTS) / sizeof(ACCENTS[0]))

static const named_t BACKS[] = {
    { "negro", 0x000000 }, { "grafito", 0x121417 }, { "azul", 0x06101F },
    { "verde", 0x06130E }, { "burdeos", 0x17070C },
};
#define NBACKS (int)(sizeof(BACKS) / sizeof(BACKS[0]))

#define C_VALUE     0xF2F2F7
#define C_CAPTION   0x8E8E93
#define C_DATE      0xA9ADB5
#define C_AOD_TIME  0x8A8A8A
#define C_AOD_VALUE 0x6E6E6E
#define C_AOD_CAP   0x4A4A4A

/* the icons */
enum {
    I_NONE = 0, I_BATT, I_PHONE, I_STEPS, I_BELL, I_ALARM, I_MOON, I_STOPWATCH,
    I_SUN, I_NIGHT, I_FEW, I_FEW_NIGHT, I_CLOUD, I_FOG, I_DRIZZLE, I_RAIN, I_SNOW, I_STORM,
};

/* -------------------------------------------------------------------------- */

typedef struct {
    bool    valid;
    int     code, temp10, max10, min10, is_day;
    int32_t fetched;
} wx_t;

/* What the places show, read now and then. */
typedef struct {
    int      batt, charging;        /* -1 unknown */
    uint32_t steps, goal;
    int      phone;                 /* -1 not known (not connected) */
    int      notifs;
    char     notif_app[24];
    int      alarm_min;             /* minute of the day, -1 none */
    int      alarm_in;              /* minutes from now */
    int      alarm_wday;
    float    moon_phase, moon_lit;
    int      sec;
} data_t;

typedef struct {
    kind_t    kind;
    bool      corner;
    int       cx, cy, isz;
    lv_obj_t *disc, *arc, *icon, *value, *cap;
    uint32_t *ibuf;
    /* what is drawn, to change only what changed */
    char      v[16], c[40];
    int       arcv;
    int       font;               /* 0 not set, 1 body, 2 title */
    uint32_t  icon_key, icon_col, col;
} slot_t;

typedef struct {
    lv_obj_t   *root;
    lv_obj_t   *bg, *time, *date;
    lv_obj_t   *tick[TICKS];
    lv_point_precise_t tick_pt[TICKS][2];
    slot_t      slot[NSLOTS];
    bool        aod;
    bool        built;

    /* settings */
    kind_t      kinds[NSLOTS];
    int         accent, back;
    bool        ring;

    data_t      d;
    wx_t        wx;
    bool        have_place;
    int32_t     lat, lon;
    int         req;
    uint32_t    next_try_ms;
    bool        demo;

    uint32_t    local_ms, alarm_ms, cfg_ms;
    int32_t     moon_at;
    int         last_min, last_sec, ticks_lit, last_mday;
    int32_t     shift;              /* INFO_HORA: seconds added to the clock */
    struct tm   now;
} info_t;

static uint32_t up_ms(void)
{
    return (uint32_t)aos_hal_uptime_ms();
}

static uint32_t mix(uint32_t a, uint32_t b, float t)
{
    int r = (int)(((a >> 16) & 0xFF) * (1 - t) + ((b >> 16) & 0xFF) * t);
    int g = (int)(((a >> 8) & 0xFF) * (1 - t) + ((b >> 8) & 0xFF) * t);
    int bl = (int)((a & 0xFF) * (1 - t) + (b & 0xFF) * t);
    return (uint32_t)(r << 16 | g << 8 | bl);
}

/* -------------------------------------------------------------------------- */
/* Icons: small shapes by their signed distance, into an ARGB8888 canvas      */
/* Drawn on a grid of 24 units, scaled to the canvas.                         */
/* -------------------------------------------------------------------------- */

typedef float (*sdf_fn)(float x, float y, const float *p);

typedef struct {
    uint32_t *px;
    int       n;
    float     k;                    /* pixels per unit */
} ic_t;

static float sd_disc(float x, float y, const float *p)
{
    return sqrtf((x - p[0]) * (x - p[0]) + (y - p[1]) * (y - p[1])) - p[2];
}

static float sd_ring(float x, float y, const float *p)
{
    return fabsf(sd_disc(x, y, p)) - p[3] * 0.5f;
}

/* a capsule from (p0,p1) to (p2,p3), p4 wide */
static float sd_seg(float x, float y, const float *p)
{
    float ax = x - p[0], ay = y - p[1], bx = p[2] - p[0], by = p[3] - p[1];
    float l = bx * bx + by * by;
    float t = l > 0 ? (ax * bx + ay * by) / l : 0;
    t = t < 0 ? 0 : (t > 1 ? 1 : t);
    float dx = ax - bx * t, dy = ay - by * t;
    return sqrtf(dx * dx + dy * dy) - p[4] * 0.5f;
}

/* a box from (p0,p1) to (p2,p3), corners p4 round */
static float sd_box(float x, float y, const float *p)
{
    float cx = (p[0] + p[2]) * 0.5f, cy = (p[1] + p[3]) * 0.5f;
    float hx = (p[2] - p[0]) * 0.5f - p[4], hy = (p[3] - p[1]) * 0.5f - p[4];
    float qx = fabsf(x - cx) - hx, qy = fabsf(y - cy) - hy;
    float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
    float in = qx > qy ? qx : qy;
    return sqrtf(ox * ox + oy * oy) + (in < 0 ? in : 0) - p[4];
}

/* the outline of the box, p5 wide */
static float sd_box_line(float x, float y, const float *p)
{
    return fabsf(sd_box(x, y, p)) - p[5] * 0.5f;
}

/* an ellipse centred on (p0,p1), radii p2, p3 (near enough for an icon) */
static float sd_ellipse(float x, float y, const float *p)
{
    float dx = (x - p[0]) / p[2], dy = (y - p[1]) / p[3];
    return (sqrtf(dx * dx + dy * dy) - 1.0f) * (p[2] < p[3] ? p[2] : p[3]);
}

/* a cloud: three puffs on a flat base, shifted by (p0,p1) and scaled by p2 */
static float sd_cloud(float x, float y, const float *p)
{
    x = (x - p[0]) / p[2];
    y = (y - p[1]) / p[2];
    const float a[] = { 7.5f, 14.5f, 4.2f }, b[] = { 13.0f, 11.0f, 5.8f }, c[] = { 17.5f, 14.8f, 3.8f };
    const float box[] = { 7.5f, 12.5f, 17.5f, 18.6f, 0.0f };
    float d = sd_disc(x, y, a);
    float e = sd_disc(x, y, b);
    float f = sd_disc(x, y, c);
    float g = sd_box(x, y, box);
    d = d < e ? d : e;
    d = d < f ? d : f;
    d = d < g ? d : g;
    return d * p[2];
}

/* Paints a shape over what is there (or erases it, 'grow' units wider). */
static void ic_paint(ic_t *c, sdf_fn fn, const float *p, uint32_t rgb, float alpha, bool erase, float grow)
{
    float sr = ((rgb >> 16) & 0xFF), sg = ((rgb >> 8) & 0xFF), sb = (rgb & 0xFF);
    for (int y = 0; y < c->n; y++) {
        for (int x = 0; x < c->n; x++) {
            float d = (fn((x + 0.5f) / c->k, (y + 0.5f) / c->k, p) - grow) * c->k;
            float cov = 0.5f - d;
            if (cov <= 0) {
                continue;
            }
            if (cov > 1) {
                cov = 1;
            }
            uint32_t *q = &c->px[y * c->n + x];
            float da = (*q >> 24) / 255.0f;
            if (erase) {
                *q = (*q & 0x00FFFFFF) | ((uint32_t)(da * (1 - cov) * 255.0f + 0.5f) << 24);
                continue;
            }
            float sa = cov * alpha;
            float oa = sa + da * (1 - sa);
            if (oa <= 0) {
                continue;
            }
            float dr = ((*q >> 16) & 0xFF), dg = ((*q >> 8) & 0xFF), db = (*q & 0xFF);
            float k = da * (1 - sa);
            uint32_t r = (uint32_t)((sr * sa + dr * k) / oa + 0.5f);
            uint32_t g = (uint32_t)((sg * sa + dg * k) / oa + 0.5f);
            uint32_t b = (uint32_t)((sb * sa + db * k) / oa + 0.5f);
            *q = ((uint32_t)(oa * 255.0f + 0.5f) << 24) | (r << 16) | (g << 8) | b;
        }
    }
}

#define P(...) ((const float[]){ __VA_ARGS__ })

static void ic_sun(ic_t *c, float cx, float cy, float s, uint32_t col)
{
    ic_paint(c, sd_disc, P(cx, cy, 4.4f * s), col, 1, false, 0);
    for (int i = 0; i < 8; i++) {
        float a = i * (LA_PI / 4), ca = cosf(a), sa = sinf(a);
        ic_paint(c, sd_seg, P(cx + ca * 6.8f * s, cy + sa * 6.8f * s, cx + ca * 9.0f * s, cy + sa * 9.0f * s,
                              1.8f * s), col, 1, false, 0);
    }
}

static void ic_crescent(ic_t *c, float cx, float cy, float r, uint32_t col)
{
    ic_paint(c, sd_disc, P(cx, cy, r), col, 1, false, 0);
    ic_paint(c, sd_disc, P(cx + r * 0.55f, cy - r * 0.45f, r * 0.82f), 0, 1, true, 0);
}

static void ic_bolt(ic_t *c, float x, float y, float s, uint32_t col)
{
    ic_paint(c, sd_seg, P(x + 2.5f * s, y, x - 1.0f * s, y + 5.0f * s, 2.0f * s), col, 1, false, 0);
    ic_paint(c, sd_seg, P(x - 1.0f * s, y + 5.0f * s, x + 2.0f * s, y + 5.0f * s, 2.0f * s), col, 1, false, 0);
    ic_paint(c, sd_seg, P(x + 2.0f * s, y + 5.0f * s, x - 1.5f * s, y + 10.0f * s, 2.0f * s), col, 1, false, 0);
}

/* The Moon at 'phase' degrees (0 new, 180 full), lit on the right while it
 * waxes in the north; 'south' turns it over as it is seen there. */
static void ic_moon(ic_t *c, float phase, bool south, uint32_t col)
{
    float R = 9.5f * c->k, cx = c->n * 0.5f, cy = c->n * 0.5f;
    float cp = cosf(phase * LA_RAD);
    bool waxing = phase < 180.0f;
    float sr = ((col >> 16) & 0xFF), sg = ((col >> 8) & 0xFF), sb = (col & 0xFF);
    for (int y = 0; y < c->n; y++) {
        for (int x = 0; x < c->n; x++) {
            float dx = (x + 0.5f - cx), dy = (y + 0.5f - cy);
            float d = sqrtf(dx * dx + dy * dy);
            float cov = R + 0.5f - d;
            if (cov <= 0) {
                continue;
            }
            cov = cov > 1 ? 1 : cov;
            float xn = (south ? -dx : dx) / R, yn = dy / R;
            float h2 = 1.0f - yn * yn;
            float half = sqrtf(h2 > 0 ? h2 : 0);
            /* how far the pixel is into the lit side past the terminator,
             * which is at cos(phase) of the half-width on this row: waxing
             * lit on the right, waning on the left */
            float t = waxing ? (xn - cp * half) : (-cp * half - xn);
            float lit = t * R + 0.5f;
            lit = lit < 0 ? 0 : (lit > 1 ? 1 : lit);
            float a = cov * (0.22f + 0.78f * lit);
            c->px[y * c->n + x] = ((uint32_t)(a * 255.0f + 0.5f) << 24) | ((uint32_t)sr << 16) |
                                  ((uint32_t)sg << 8) | (uint32_t)sb;
        }
    }
}

/* 'param' is a level 0..100 for the batteries, the phase for the Moon. */
static void icon_draw(uint32_t *px, int n, int icon, int param, bool flag, uint32_t col, bool multi)
{
    memset(px, 0, (size_t)n * n * 4);
    ic_t c = { px, n, n / 24.0f };
    const uint32_t SUN = multi ? 0xFFD60A : col, CLOUD = multi ? 0xE5E5EA : col;
    const uint32_t RAIN = multi ? 0x64D2FF : col, MOONC = multi ? 0xE8E2C8 : col;
    float lv = (param < 0 ? 0 : (param > 100 ? 100 : param)) / 100.0f;

    switch (icon) {
    case I_BATT:
        ic_paint(&c, sd_box_line, P(2.5f, 7.0f, 19.5f, 17.0f, 2.5f, 1.8f), col, 1, false, 0);
        ic_paint(&c, sd_box, P(20.3f, 10.0f, 22.3f, 14.0f, 0.8f), col, 1, false, 0);
        if (lv > 0.02f) {
            ic_paint(&c, sd_box, P(4.6f, 9.1f, 4.6f + 12.8f * lv, 14.9f, 1.0f), col, 1, false, 0);
        }
        if (flag) {
            ic_paint(&c, sd_box, P(8.0f, 4.0f, 14.0f, 20.0f, 0.0f), 0, 1, true, 0);
            ic_bolt(&c, 11.0f, 6.5f, 1.05f, multi ? 0xFFD60A : col);
        }
        break;
    case I_PHONE:
        ic_paint(&c, sd_box_line, P(6.5f, 2.0f, 17.5f, 22.0f, 3.0f, 1.8f), col, 1, false, 0);
        ic_paint(&c, sd_seg, P(10.5f, 4.6f, 13.5f, 4.6f, 1.2f), col, 1, false, 0);
        if (lv > 0.02f) {
            ic_paint(&c, sd_box, P(8.6f, 19.9f - 13.0f * lv, 15.4f, 19.9f, 1.0f), col, 0.9f, false, 0);
        }
        break;
    case I_STEPS:
        ic_paint(&c, sd_ellipse, P(7.6f, 10.0f, 3.1f, 5.0f), col, 1, false, 0);
        ic_paint(&c, sd_disc, P(8.2f, 18.2f, 2.4f), col, 1, false, 0);
        ic_paint(&c, sd_ellipse, P(16.4f, 5.6f, 3.1f, 5.0f), col, 1, false, 0);
        ic_paint(&c, sd_disc, P(15.8f, 13.8f, 2.4f), col, 1, false, 0);
        break;
    case I_BELL:
        ic_paint(&c, sd_disc, P(12.0f, 10.0f, 6.2f), col, 1, false, 0);
        ic_paint(&c, sd_box, P(5.8f, 10.0f, 18.2f, 17.0f, 0.0f), col, 1, false, 0);
        ic_paint(&c, sd_seg, P(4.0f, 17.2f, 20.0f, 17.2f, 2.4f), col, 1, false, 0);
        ic_paint(&c, sd_disc, P(12.0f, 20.2f, 2.2f), col, 1, false, 0);
        ic_paint(&c, sd_disc, P(12.0f, 3.6f, 1.4f), col, 1, false, 0);
        break;
    case I_ALARM:
        ic_paint(&c, sd_ring, P(12.0f, 13.0f, 7.6f, 2.0f), col, 1, false, 0);
        ic_paint(&c, sd_seg, P(12.0f, 13.0f, 12.0f, 8.6f, 1.8f), col, 1, false, 0);
        ic_paint(&c, sd_seg, P(12.0f, 13.0f, 15.0f, 15.0f, 1.8f), col, 1, false, 0);
        ic_paint(&c, sd_seg, P(3.0f, 6.0f, 6.5f, 2.8f, 2.4f), col, 1, false, 0);
        ic_paint(&c, sd_seg, P(21.0f, 6.0f, 17.5f, 2.8f, 2.4f), col, 1, false, 0);
        ic_paint(&c, sd_seg, P(7.0f, 19.0f, 5.2f, 21.6f, 1.8f), col, 1, false, 0);
        ic_paint(&c, sd_seg, P(17.0f, 19.0f, 18.8f, 21.6f, 1.8f), col, 1, false, 0);
        break;
    case I_STOPWATCH:
        ic_paint(&c, sd_ring, P(12.0f, 13.5f, 8.0f, 2.0f), col, 1, false, 0);
        ic_paint(&c, sd_seg, P(10.0f, 2.4f, 14.0f, 2.4f, 2.2f), col, 1, false, 0);
        ic_paint(&c, sd_seg, P(12.0f, 3.0f, 12.0f, 5.0f, 2.0f), col, 1, false, 0);
        ic_paint(&c, sd_seg, P(12.0f, 13.5f, 12.0f + 5.0f * sinf(param * 6 * LA_RAD),
                               13.5f - 5.0f * cosf(param * 6 * LA_RAD), 1.8f), col, 1, false, 0);
        break;
    case I_MOON:
        ic_moon(&c, (float)param, flag, MOONC);
        break;
    case I_SUN:
        ic_sun(&c, 12.0f, 12.0f, 1.0f, SUN);
        break;
    case I_NIGHT:
        ic_crescent(&c, 11.0f, 13.0f, 8.0f, MOONC);
        break;
    case I_FEW:
    case I_FEW_NIGHT:
        if (icon == I_FEW) {
            ic_sun(&c, 8.6f, 8.6f, 0.78f, SUN);
        } else {
            ic_crescent(&c, 8.6f, 8.8f, 6.2f, MOONC);
        }
        ic_paint(&c, sd_cloud, P(2.6f, 2.8f, 0.86f), 0, 1, true, 1.4f);
        ic_paint(&c, sd_cloud, P(2.6f, 2.8f, 0.86f), CLOUD, 1, false, 0);
        break;
    case I_CLOUD:
        ic_paint(&c, sd_cloud, P(-0.2f, 0.0f, 1.0f), CLOUD, 1, false, 0);
        break;
    case I_FOG:
        ic_paint(&c, sd_cloud, P(0.5f, -3.5f, 0.92f), CLOUD, 0.55f, false, 0);
        ic_paint(&c, sd_seg, P(3.5f, 16.0f, 20.5f, 16.0f, 2.0f), CLOUD, 1, false, 0);
        ic_paint(&c, sd_seg, P(5.5f, 20.0f, 18.5f, 20.0f, 2.0f), CLOUD, 1, false, 0);
        break;
    case I_DRIZZLE:
    case I_RAIN:
    case I_SNOW:
    case I_STORM:
        ic_paint(&c, sd_cloud, P(0.0f, -4.0f, 1.0f), CLOUD, 1, false, 0);
        for (int i = 0; i < 3; i++) {
            float x = 7.5f + i * 4.5f;
            if (icon == I_RAIN) {
                ic_paint(&c, sd_seg, P(x, 17.0f, x - 1.6f, 21.5f, 1.7f), RAIN, 1, false, 0);
            } else if (icon == I_DRIZZLE) {
                ic_paint(&c, sd_disc, P(x - 0.6f, 18.6f + (i & 1) * 2.0f, 1.1f), RAIN, 1, false, 0);
            } else if (icon == I_SNOW) {
                ic_paint(&c, sd_disc, P(x - 0.6f, 18.4f + (i & 1) * 2.4f, 1.5f), CLOUD, 1, false, 0);
            }
        }
        if (icon == I_STORM) {
            ic_bolt(&c, 11.5f, 13.0f, 0.95f, multi ? 0xFFD60A : col);
        }
        break;
    default:
        break;
    }
}

/* -------------------------------------------------------------------------- */
/* The weather (as faces/face_paisaje asks it)                                */
/* -------------------------------------------------------------------------- */

static int wx_icon(const wx_t *w)
{
    int code = w->code;
    bool day = w->is_day;
    if (code == 0)                  return day ? I_SUN : I_NIGHT;
    if (code <= 2)                  return day ? I_FEW : I_FEW_NIGHT;
    if (code == 3)                  return I_CLOUD;
    if (code == 45 || code == 48)   return I_FOG;
    if (code >= 51 && code <= 57)   return I_DRIZZLE;
    if ((code >= 71 && code <= 77) || code == 85 || code == 86) return I_SNOW;
    if (code >= 95)                 return I_STORM;
    return I_RAIN;
}

static const char *wx_text(int code)
{
    static const char *const T[] = {
        N_("Despejado"), N_("Algo nublado"), N_("Nublado"), N_("Niebla"),
        N_("Llovizna"), N_("Lluvia"), N_("Nieve"), N_("Tormenta"),
    };
    int k;
    if (code == 0)                  k = 0;
    else if (code <= 2)             k = 1;
    else if (code == 3)             k = 2;
    else if (code == 45 || code == 48) k = 3;
    else if (code >= 51 && code <= 57) k = 4;
    else if ((code >= 71 && code <= 77) || code == 85 || code == 86) k = 6;
    else if (code >= 95)            k = 7;
    else                            k = 5;
    return _(T[k]);
}

static const char *after(const char *obj, const char *key)
{
    char pat[40];
    snprintf(pat, sizeof(pat), "\"%s\":", key);
    const char *p = obj ? strstr(obj, pat) : NULL;
    return p ? p + strlen(pat) : NULL;
}

static int num10(const char *p)
{
    return p ? (int)(strtof(p, NULL) * 10.0f + (*p == '-' ? -0.5f : 0.5f)) : 0;
}

static const char *first(const char *p)
{
    return (p && *p == '[') ? p + 1 : NULL;
}

static bool wx_parse(const char *json, wx_t *w)
{
    const char *cur = strstr(json, "\"current\":{");
    const char *day = strstr(json, "\"daily\":{");
    if (!cur || !day || !after(cur, "weather_code")) {
        return false;
    }
    memset(w, 0, sizeof(*w));
    w->code = atoi(after(cur, "weather_code"));
    w->temp10 = num10(after(cur, "temperature_2m"));
    w->is_day = after(cur, "is_day") ? atoi(after(cur, "is_day")) : 1;
    w->max10 = num10(first(after(day, "temperature_2m_max")));
    w->min10 = num10(first(after(day, "temperature_2m_min")));
    w->fetched = (int32_t)time(NULL);
    w->valid = true;
    return true;
}

/* kept in the NVS: no card needed, written at most every half hour */
static void wx_save(const info_t *f)
{
    char s[96];
    const wx_t *w = &f->wx;
    snprintf(s, sizeof(s), "%ld %ld %ld %d %d %d %d %d", (long)f->lat, (long)f->lon, (long)w->fetched,
             w->code, w->temp10, w->max10, w->min10, w->is_day);
    aos_hal_pref_set_str(WX_PREF, s);
}

static void wx_load(info_t *f)
{
    char s[96];
    if (!aos_hal_pref_get_str(WX_PREF, s, sizeof(s))) {
        return;
    }
    long lat = 0, lon = 0, at = 0;
    wx_t w = { 0 };
    if (sscanf(s, "%ld %ld %ld %d %d %d %d %d", &lat, &lon, &at, &w.code, &w.temp10, &w.max10, &w.min10,
               &w.is_day) == 8 && lat == f->lat && lon == f->lon) {
        w.fetched = (int32_t)at;
        w.valid = true;
        f->wx = w;
    }
}

static void deg(char *out, size_t n, int32_t v)
{
    snprintf(out, n, "%s%ld.%04ld", (v < 0 && v > -10000) ? "-" : "", (long)(v / 10000),
             (long)labs(v % 10000));
}

static void wx_fetch(info_t *f)
{
    char lat[16], lon[16], url[300];
    deg(lat, sizeof(lat), f->lat);
    deg(lon, sizeof(lon), f->lon);
    snprintf(url, sizeof(url),
             "https://api.open-meteo.com/v1/forecast?latitude=%s&longitude=%s"
             "&current=temperature_2m,weather_code,is_day"
             "&daily=temperature_2m_max,temperature_2m_min&forecast_days=1&timezone=auto", lat, lon);
    int id = aos_hal_http_get(url, RESP_MAX);
    if (id > 0) {
        f->req = id;
    }
    f->next_try_ms = up_ms() + RETRY_MS;
}

static bool wx_poll(info_t *f)
{
    if (!f->req || aos_hal_http_state(f->req) == AOS_HTTP_BUSY) {
        return false;
    }
    const char *body = aos_hal_http_body(f->req);
    wx_t fresh;
    bool got = aos_hal_http_state(f->req) == AOS_HTTP_DONE && body && wx_parse(body, &fresh);
    if (got) {
        f->wx = fresh;
        wx_save(f);
    }
    aos_hal_http_release(f->req);
    f->req = 0;
    return got;
}

static void wx_maybe_fetch(info_t *f)
{
    bool used = false;
    for (int i = 0; i < NSLOTS; i++) {
        used |= f->kinds[i] == K_WEATHER;
    }
    if (!used || !f->have_place || f->demo || f->req || f->aod || !aos_watchface_live()) {
        return;
    }
    int32_t now = (int32_t)time(NULL);
    bool old = !f->wx.valid || now - f->wx.fetched > FETCH_EVERY_S || now < f->wx.fetched;
    if (old && aos_hal_net_state() == AOS_NET_CONNECTED && (int32_t)(up_ms() - f->next_try_ms) >= 0) {
        wx_fetch(f);
    }
}

/* -------------------------------------------------------------------------- */
/* Its settings                                                               */
/* -------------------------------------------------------------------------- */

static void cfg_path(char *out, size_t n)
{
    for (int i = 0; i < aos_watchface_count(); i++) {
        const aos_watchface_t *fc = aos_watchface_at(i);
        const char *path = aos_watchface_path(i);
        if (fc && path && strcmp(fc->id, FACE_ID) == 0) {
            const char *slash = strrchr(path, '/');
            snprintf(out, n, "%.*s/" CFG_FILE, (int)(slash - path), path);
            return;
        }
    }
    snprintf(out, n, "%s/" CFG_FILE, aos_hal_path_data());
}

/* Reads the file; true if anything changed. */
static bool cfg_load(info_t *f)
{
    kind_t kinds[NSLOTS];
    memcpy(kinds, DEFAULT_SLOT, sizeof(kinds));
    int accent = 0, back = 0;
    bool ring = true;
    char path[128];
    cfg_path(path, sizeof(path));
    FILE *fp = fopen(path, "r");
    if (fp) {
        char txt[384];
        size_t got = fread(txt, 1, sizeof(txt) - 1, fp);
        fclose(fp);
        txt[got] = '\0';
        char *line = txt;
        while (line && *line) {
            char *next = strchr(line, '\n');
            if (next) *next++ = '\0';
            size_t n = strlen(line);
            if (n && line[n - 1] == '\r') line[--n] = '\0';
            char *eq = strchr(line, '=');
            if (eq) {
                *eq = '\0';
                const char *v = eq + 1;
                if (line[0] == 's' && line[1] >= '1' && line[1] <= '6' && line[2] == '\0') {
                    for (int k = 0; k < K_N; k++) {
                        if (strcmp(v, KIND_KEY[k]) == 0) kinds[line[1] - '1'] = (kind_t)k;
                    }
                } else if (strcmp(line, "color") == 0) {
                    for (int i = 0; i < NACCENTS; i++) {
                        if (strcmp(v, ACCENTS[i].key) == 0) accent = i;
                    }
                } else if (strcmp(line, "fondo") == 0) {
                    for (int i = 0; i < NBACKS; i++) {
                        if (strcmp(v, BACKS[i].key) == 0) back = i;
                    }
                } else if (strcmp(line, "anillo") == 0) {
                    ring = strcmp(v, "nada") != 0;
                }
            }
            line = next;
        }
    }
    bool changed = memcmp(kinds, f->kinds, sizeof(kinds)) != 0 || accent != f->accent ||
                   back != f->back || ring != f->ring;
    memcpy(f->kinds, kinds, sizeof(kinds));
    f->accent = accent;
    f->back = back;
    f->ring = ring;
    return changed;
}

/* -------------------------------------------------------------------------- */
/* What the places show                                                       */
/* -------------------------------------------------------------------------- */

/* The clock as the face reads it; INFO_HORA="HH:MM[:SS]" in the simulator. */
static void now_tm(const info_t *f, struct tm *out)
{
    aos_hal_time_now(out);
    if (f->shift) {
        time_t t = mktime(out) + f->shift;
        localtime_r(&t, out);
    }
}

static void read_local(info_t *f)
{
    data_t *d = &f->d;
    aos_battery_t b;
    if (aos_hal_battery_read(&b)) {
        d->batt = b.percent;
        d->charging = b.charging;
    } else {
        d->batt = -1;
        d->charging = 0;
    }
    aos_steps_info_t st;
    if (aos_hal_steps_get(&st)) {
        d->steps = st.today;
        d->goal = st.goal ? st.goal : 8000;
    }
    int p = -1;
    d->phone = aos_hal_bt_phone_battery(&p) ? p : -1;
    d->notifs = aos_hal_notif_count();
    d->notif_app[0] = '\0';
    if (d->notifs > 0) {
        aos_notif_t *n = lv_malloc(sizeof(aos_notif_t));    /* 400 bytes: not on the stack */
        if (n && aos_hal_notif_at(0, n)) {
            /* only what the fonts have: ASCII and Latin-1 */
            int j = 0;
            for (const unsigned char *s = (const unsigned char *)n->app; *s && j < (int)sizeof(d->notif_app) - 1; s++) {
                if (*s >= 0x20 && *s < 0x7F) d->notif_app[j++] = (char)*s;
            }
            d->notif_app[j] = '\0';
        }
        lv_free(n);
    }
    if (f->demo) {
        d->batt = 76;
        d->charging = 0;
        d->steps = 6214;
        d->goal = 8000;
        d->phone = 58;
        d->notifs = 3;
        snprintf(d->notif_app, sizeof(d->notif_app), "WhatsApp");
    }
}

static void read_alarm(info_t *f)
{
    data_t *d = &f->d;
    int now_min = f->now.tm_hour * 60 + f->now.tm_min;
    int best = -1;
    d->alarm_min = -1;
    for (int i = 0; i < ALARMS; i++) {
        int m = -1, days = 0;
        bool on = false;
        if (!aos_alarm_get(i, &m, &on, &days) || m < 0 || !on) {
            continue;
        }
        for (int ahead = 0; ahead <= 7; ahead++) {
            int wday = (f->now.tm_wday + ahead) % 7;
            int in = ahead * 1440 + m - now_min;
            if (in <= 0 || !(days & (1 << wday))) {
                continue;
            }
            if (best < 0 || in < best) {
                best = in;
                d->alarm_min = m;
                d->alarm_wday = wday;
            }
            break;
        }
    }
    d->alarm_in = best;
}

static void read_moon(info_t *f)
{
    time_t t = time(NULL) + f->shift;
    f->d.moon_phase = la_phase(t);
    f->d.moon_lit = la_illuminated(t);
}

static const char *moon_name(float ph)
{
    static const char *const N[] = {
        N_("Luna nueva"), N_("Creciente"), N_("Cuarto creciente"), N_("Gibosa creciente"),
        N_("Luna llena"), N_("Gibosa menguante"), N_("Cuarto menguante"), N_("Menguante"),
    };
    int i = (int)((ph + 22.5f) / 45.0f) % 8;
    return _(N[i]);
}

typedef struct {
    char     v[16], c[40];
    int      arc;               /* 0..1000, -1 none */
    int      icon, param;
    bool     flag;
    uint32_t col;
} look_t;

static uint32_t kind_col(const info_t *f, kind_t k)
{
    return ACCENTS[f->accent].rgb ? ACCENTS[f->accent].rgb : KIND_COL[k];
}

static void look_of(const info_t *f, const slot_t *s, look_t *o)
{
    const data_t *d = &f->d;
    memset(o, 0, sizeof(*o));
    o->arc = -1;
    o->col = kind_col(f, s->kind);
    bool corner = s->corner;
    switch (s->kind) {
    case K_WEATHER:
        if (f->wx.valid) {
            const wx_t *w = &f->wx;
            snprintf(o->v, sizeof(o->v), "%d\xC2\xB0", (w->temp10 + (w->temp10 < 0 ? -5 : 5)) / 10);
            int lo = (w->min10 + (w->min10 < 0 ? -5 : 5)) / 10, hi = (w->max10 + (w->max10 < 0 ? -5 : 5)) / 10;
            if (corner) {
                snprintf(o->c, sizeof(o->c), "%d/%d", lo, hi);
                if (w->max10 > w->min10) {
                    int a = (w->temp10 - w->min10) * 1000 / (w->max10 - w->min10);
                    o->arc = a < 0 ? 0 : (a > 1000 ? 1000 : a);
                } else {
                    o->arc = 500;
                }
            } else {
                snprintf(o->c, sizeof(o->c), "%s\n%d\xC2\xB0 / %d\xC2\xB0", wx_text(w->code), lo, hi);
            }
            o->icon = wx_icon(w);
        } else {
            snprintf(o->v, sizeof(o->v), "--");
            snprintf(o->c, sizeof(o->c), "%s", !f->have_place ? _("Sin lugar") : (corner ? "" : _("Clima")));
            o->icon = I_CLOUD;
            o->arc = corner ? 0 : -1;
        }
        break;
    case K_BATT:
        if (d->batt >= 0) {
            snprintf(o->v, sizeof(o->v), "%d%%", d->batt);
            o->arc = d->batt * 10;
        } else {
            snprintf(o->v, sizeof(o->v), "--");
            o->arc = 0;
        }
        snprintf(o->c, sizeof(o->c), "%s", d->charging ? (corner ? _("CARGA") : _("Cargando"))
                                                       : (corner ? _("RELOJ") : _("Reloj")));
        o->icon = I_BATT;
        o->param = d->batt;
        o->flag = d->charging;
        if (!ACCENTS[f->accent].rgb && d->batt >= 0 && d->batt < 20 && !d->charging) {
            o->col = 0xFF453A;
        }
        break;
    case K_STEPS: {
        snprintf(o->v, sizeof(o->v), "%lu", (unsigned long)d->steps);
        uint32_t g = d->goal ? d->goal : 8000;
        int a = (int)((uint64_t)d->steps * 1000 / g);
        o->arc = a > 1000 ? 1000 : a;
        if (corner) {
            snprintf(o->c, sizeof(o->c), "%d%%", (int)((uint64_t)d->steps * 100 / g));
        } else {
            snprintf(o->c, sizeof(o->c), _("de %lu pasos"), (unsigned long)g);
        }
        o->icon = I_STEPS;
        break;
    }
    case K_ALARM:
        o->icon = I_ALARM;
        if (d->alarm_min >= 0) {
            snprintf(o->v, sizeof(o->v), "%02d:%02d", d->alarm_min / 60, d->alarm_min % 60);
            int in = d->alarm_in;
            if (in >= 1440) {
                snprintf(o->c, sizeof(o->c), "%s", aos_day_name(d->alarm_wday));
            } else if (in < 60) {
                snprintf(o->c, sizeof(o->c), _("en %d min"), in);
            } else if (corner) {
                snprintf(o->c, sizeof(o->c), _("en %d h"), (in + 30) / 60);
            } else {
                snprintf(o->c, sizeof(o->c), _("en %d h %d min"), in / 60, in % 60);
            }
            o->arc = in >= 1440 ? 0 : 1000 - in * 1000 / 1440;
        } else {
            snprintf(o->v, sizeof(o->v), "--");
            snprintf(o->c, sizeof(o->c), "%s", corner ? _("ALARMA") : _("Sin alarma"));
            o->arc = 0;
        }
        break;
    case K_PHONE:
        o->icon = I_PHONE;
        if (d->phone >= 0) {
            snprintf(o->v, sizeof(o->v), "%d%%", d->phone);
            o->arc = d->phone * 10;
            o->param = d->phone;
            snprintf(o->c, sizeof(o->c), "%s", corner ? "IPHONE" : "iPhone");
        } else {
            snprintf(o->v, sizeof(o->v), "--");
            o->arc = 0;
            snprintf(o->c, sizeof(o->c), "%s", corner ? "IPHONE" : _("Sin iPhone"));
        }
        break;
    case K_NOTIF:
        o->icon = I_BELL;
        snprintf(o->v, sizeof(o->v), d->notifs > 99 ? "99+" : "%d", d->notifs);
        o->arc = (d->notifs > 10 ? 10 : d->notifs) * 100;
        if (corner) {
            snprintf(o->c, sizeof(o->c), "%s", _("AVISOS"));
        } else if (d->notifs > 0 && d->notif_app[0]) {
            snprintf(o->c, sizeof(o->c), "%s", d->notif_app);
        } else {
            snprintf(o->c, sizeof(o->c), "%s", d->notifs ? _("Avisos") : _("Sin avisos"));
        }
        if (!corner) {
            o->arc = -1;
        }
        break;
    case K_MOON:
        o->icon = I_MOON;
        o->param = (int)d->moon_phase;
        o->flag = f->lat < 0;
        snprintf(o->v, sizeof(o->v), "%d%%", (int)(d->moon_lit * 100.0f + 0.5f));
        o->arc = (int)(d->moon_lit * 1000.0f);
        snprintf(o->c, sizeof(o->c), "%s", corner ? _("LUNA") : moon_name(d->moon_phase));
        break;
    case K_SECONDS:
        o->icon = I_STOPWATCH;
        o->param = d->sec;
        snprintf(o->v, sizeof(o->v), "%02d", d->sec);
        o->arc = d->sec * 1000 / 60;
        snprintf(o->c, sizeof(o->c), "%s", corner ? _("SEG") : _("segundos"));
        break;
    default:
        break;
    }
    if (!corner && s->kind != K_SECONDS) {
        o->arc = -1;
    }
}

/* -------------------------------------------------------------------------- */
/* Drawing                                                                    */
/* -------------------------------------------------------------------------- */

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, uint32_t col)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(l, "");
    return l;
}

static void slot_build(info_t *f, slot_t *s, int index)
{
    int col = index % 3, row = index / 3;
    s->kind = f->kinds[index];
    s->corner = col != 1;
    s->cx = col == 0 ? COL_L : (col == 1 ? W / 2 : COL_R);
    s->cy = row == 0 ? ROW_TOP : ROW_BOT;
    s->isz = s->corner ? G_ICON : M_ICON;
    s->arcv = -2;
    s->v[0] = s->c[0] = '\0';
    s->icon_key = 0xFFFFFFFFu;
    if (s->kind == K_NONE) {
        return;
    }
    uint32_t bg = BACKS[f->back].rgb;
    if (s->corner) {
        s->disc = lv_obj_create(f->root);
        lv_obj_remove_style_all(s->disc);
        lv_obj_set_size(s->disc, 2 * G_R - 2, 2 * G_R - 2);
        lv_obj_set_pos(s->disc, s->cx - G_R + 1, s->cy - G_R + 1);
        lv_obj_set_style_radius(s->disc, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(s->disc, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(s->disc, lv_color_hex(mix(bg, 0x2A2C33, 0.45f)), 0);
        lv_obj_remove_flag(s->disc, LV_OBJ_FLAG_CLICKABLE);

        s->arc = lv_arc_create(f->root);
        lv_obj_remove_style_all(s->arc);
        lv_obj_set_size(s->arc, 2 * G_R, 2 * G_R);
        lv_obj_set_pos(s->arc, s->cx - G_R, s->cy - G_R);
        lv_obj_remove_flag(s->arc, LV_OBJ_FLAG_CLICKABLE);
        lv_arc_set_bg_angles(s->arc, 135, 45);
        lv_arc_set_range(s->arc, 0, 1000);
        lv_arc_set_value(s->arc, 0);
        for (int part = 0; part < 2; part++) {
            lv_part_t p = part ? LV_PART_INDICATOR : LV_PART_MAIN;
            lv_obj_set_style_arc_width(s->arc, G_ARC, p);
            lv_obj_set_style_arc_rounded(s->arc, true, p);
            lv_obj_set_style_arc_opa(s->arc, LV_OPA_COVER, p);
        }
    }
    s->ibuf = calloc((size_t)s->isz * s->isz, 4);
    if (s->ibuf) {
        s->icon = lv_canvas_create(f->root);
        lv_canvas_set_buffer(s->icon, s->ibuf, s->isz, s->isz, LV_COLOR_FORMAT_ARGB8888);
        lv_obj_set_pos(s->icon, s->cx - s->isz / 2, s->cy - (s->corner ? 34 : 52));
    }
    s->value = label(f->root, aos_font_title, C_VALUE);
    lv_obj_set_width(s->value, s->corner ? 2 * G_R - 10 : 150);
    lv_label_set_long_mode(s->value, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_set_pos(s->value, s->cx - (s->corner ? G_R - 5 : 75), s->cy - (s->corner ? 11 : 20));
    s->cap = label(f->root, aos_font_small, C_CAPTION);
    if (s->corner) {
        /* one line, in the arc's gap */
        lv_obj_set_size(s->cap, 84, 20);
        lv_label_set_long_mode(s->cap, LV_LABEL_LONG_MODE_CLIP);
        lv_obj_set_pos(s->cap, s->cx - 42, s->cy + 25);
        lv_obj_set_style_text_letter_space(s->cap, 1, 0);
    } else {
        /* up to two lines: the weather's sky and its range */
        lv_obj_set_width(s->cap, 160);
        lv_obj_set_pos(s->cap, s->cx - 80, s->cy + 12);
    }
}

/* Puts a look on a place, touching only what changed. */
static void slot_show(info_t *f, slot_t *s)
{
    if (s->kind == K_NONE || !s->value) {
        return;
    }
    look_t o;
    look_of(f, s, &o);
    bool aod = f->aod;
    uint32_t col = aod ? C_AOD_VALUE : o.col;
    if (strcmp(o.v, s->v) != 0) {
        /* a corner's number large while it fits the gauge: 4 characters */
        int font = s->corner && strlen(o.v) > 4 ? 1 : 2;
        if (font != s->font) {
            s->font = font;
            lv_obj_set_style_text_font(s->value, font == 1 ? aos_font_body : aos_font_title, 0);
            if (s->corner) {
                lv_obj_set_y(s->value, s->cy - (font == 1 ? 7 : 11));
            }
        }
        snprintf(s->v, sizeof(s->v), "%s", o.v);
        lv_label_set_text(s->value, o.v);
    }
    if (strcmp(o.c, s->c) != 0) {
        snprintf(s->c, sizeof(s->c), "%s", o.c);
        lv_label_set_text(s->cap, o.c);
    }
    if (s->arc) {
        uint32_t bg = BACKS[f->back].rgb;
        if (col != s->col) {
            lv_obj_set_style_arc_color(s->arc, lv_color_hex(col), LV_PART_INDICATOR);
            lv_obj_set_style_arc_color(s->arc, lv_color_hex(mix(mix(bg, 0x2A2C33, 0.45f), col, 0.22f)),
                                       LV_PART_MAIN);
        }
        int a = o.arc < 0 ? 0 : o.arc;
        if (a != s->arcv) {
            s->arcv = a;
            lv_arc_set_value(s->arc, a);
            /* an empty arc would still draw its rounded end as a dot */
            lv_obj_set_style_arc_opa(s->arc, a > 0 ? LV_OPA_COVER : LV_OPA_TRANSP, LV_PART_INDICATOR);
        }
    }
    s->col = col;
    uint32_t key = (uint32_t)o.icon << 24 | (uint32_t)(o.param & 0x3FF) << 1 | (o.flag ? 1u : 0u);
    if (s->kind == K_BATT || s->kind == K_PHONE) {
        key = (uint32_t)o.icon << 24 | (uint32_t)((o.param + 5) / 10 & 0x3FF) << 1 | (o.flag ? 1u : 0u);
        o.param = (o.param + 5) / 10 * 10;
    }
    if (s->kind == K_MOON) {
        key = (uint32_t)o.icon << 24 | (uint32_t)((o.param / 3) & 0x3FF) << 1 | (o.flag ? 1u : 0u);
    }
    if (s->icon && (key != s->icon_key || col != s->icon_col)) {
        s->icon_key = key;
        s->icon_col = col;
        icon_draw(s->ibuf, s->isz, o.icon, o.param, o.flag, col, !aod && !ACCENTS[f->accent].rgb);
        if (aod) {
            /* grey, and fainter */
            for (int i = 0; i < s->isz * s->isz; i++) {
                uint32_t a = s->ibuf[i] >> 24;
                s->ibuf[i] = ((a * 3 / 4) << 24) | (C_AOD_VALUE & 0xFFFFFF);
            }
        }
        lv_obj_invalidate(s->icon);
    }
}

static void slots_show(info_t *f, bool only_seconds)
{
    for (int i = 0; i < NSLOTS; i++) {
        if (!only_seconds || f->slot[i].kind == K_SECONDS) {
            slot_show(f, &f->slot[i]);
        }
    }
}

/* The point at 'u' (0..1, from the top centre, clockwise) of the rounded
 * rectangle 'in' px inside the edge, and the normal out of it. */
static void ring_at(float u, float *x, float *y, float *nx, float *ny)
{
    const float x0 = RING_IN, y0 = RING_IN, x1 = W - RING_IN, y1 = H - RING_IN, r = RING_RAD;
    const float sw = (x1 - x0) - 2 * r, sh = (y1 - y0) - 2 * r, q = LA_PI * r / 2;
    const float seg[9] = { sw / 2, q, sh, q, sw, q, sh, q, sw / 2 };
    float d = u * (2 * sw + 2 * sh + 4 * q);
    int i = 0;
    while (i < 8 && d > seg[i]) {
        d -= seg[i++];
    }
    float a;
    switch (i) {
    case 0: *x = W / 2 + d; *y = y0; *nx = 0; *ny = -1; return;
    case 2: *x = x1; *y = y0 + r + d; *nx = 1; *ny = 0; return;
    case 4: *x = x1 - r - d; *y = y1; *nx = 0; *ny = 1; return;
    case 6: *x = x0; *y = y1 - r - d; *nx = -1; *ny = 0; return;
    case 8: *x = x0 + r + d; *y = y0; *nx = 0; *ny = -1; return;
    case 1: a = -LA_PI / 2 + d / r; *nx = cosf(a); *ny = sinf(a); *x = x1 - r + r * *nx; *y = y0 + r + r * *ny; return;
    case 3: a = d / r; *nx = cosf(a); *ny = sinf(a); *x = x1 - r + r * *nx; *y = y1 - r + r * *ny; return;
    case 5: a = LA_PI / 2 + d / r; *nx = cosf(a); *ny = sinf(a); *x = x0 + r + r * *nx; *y = y1 - r + r * *ny; return;
    default: a = LA_PI + d / r; *nx = cosf(a); *ny = sinf(a); *x = x0 + r + r * *nx; *y = y0 + r + r * *ny; return;
    }
}

static uint32_t ring_col(const info_t *f)
{
    return ACCENTS[f->accent].rgb ? ACCENTS[f->accent].rgb : 0xFFD60A;
}

static void tick_set(info_t *f, int i, bool lit)
{
    uint32_t c = lit ? ring_col(f) : mix(BACKS[f->back].rgb, 0x5A5D66, i % 5 ? 0.55f : 1.0f);
    lv_obj_set_style_line_color(f->tick[i], lv_color_hex(c), 0);
}

static void ring_show(info_t *f, int sec)
{
    if (!f->ring || f->aod) {
        return;
    }
    /* ticks 1..sec lit; at the minute they all go out together */
    int want = sec;
    if (want == f->ticks_lit) {
        return;
    }
    for (int i = 1; i < TICKS; i++) {
        bool was = i <= f->ticks_lit, now = i <= want;
        if (was != now) {
            tick_set(f, i, now);
        }
    }
    f->ticks_lit = want;
}

static void build(info_t *f)
{
    lv_obj_t *root = f->root;
    uint32_t bg = BACKS[f->back].rgb;
    f->bg = lv_obj_create(root);
    lv_obj_remove_style_all(f->bg);
    lv_obj_set_size(f->bg, W, H);
    lv_obj_set_style_bg_opa(f->bg, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(f->bg, lv_color_hex(bg), 0);
    lv_obj_remove_flag(f->bg, LV_OBJ_FLAG_CLICKABLE);
    if (bg == 0) {
        lv_obj_add_flag(f->bg, LV_OBJ_FLAG_HIDDEN);     /* the root is black already */
    }

    for (int i = 0; i < TICKS; i++) {
        f->tick[i] = NULL;
    }
    if (f->ring) {
        for (int i = 0; i < TICKS; i++) {
            float x, y, nx, ny;
            ring_at(i / (float)TICKS, &x, &y, &nx, &ny);
            float len = i % 5 ? 5.0f : 9.0f;
            float x2 = x - nx * len, y2 = y - ny * len;
            /* the object only as big as its tick: a line at (0,0) would be
             * as large as its farthest point, and recolouring one tick a
             * second would redraw most of the screen, the time included */
            int ox = (int)(x < x2 ? x : x2) - 3, oy = (int)(y < y2 ? y : y2) - 3;   /* all positive */
            f->tick_pt[i][0] = (lv_point_precise_t){ (lv_value_precise_t)(x - ox), (lv_value_precise_t)(y - oy) };
            f->tick_pt[i][1] = (lv_point_precise_t){ (lv_value_precise_t)(x2 - ox), (lv_value_precise_t)(y2 - oy) };
            lv_obj_t *l = lv_line_create(root);
            lv_obj_remove_style_all(l);
            lv_obj_set_pos(l, ox, oy);
            lv_obj_set_size(l, (int32_t)fabsf(x - x2) + 8, (int32_t)fabsf(y - y2) + 8);
            lv_line_set_points(l, f->tick_pt[i], 2);
            lv_obj_set_style_line_width(l, i % 5 ? 2 : 3, 0);
            lv_obj_set_style_line_rounded(l, true, 0);
            lv_obj_set_style_line_opa(l, LV_OPA_COVER, 0);
            lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
            f->tick[i] = l;
            tick_set(f, i, i == 0);
        }
    }
    f->ticks_lit = 0;

    for (int i = 0; i < NSLOTS; i++) {
        slot_build(f, &f->slot[i], i);
    }

    f->date = label(root, aos_font_body, ACCENTS[f->accent].rgb ? ACCENTS[f->accent].rgb : C_DATE);
    lv_obj_set_width(f->date, W - 40);
    lv_obj_set_style_text_letter_space(f->date, 2, 0);
    lv_obj_set_pos(f->date, 20, DATE_Y - 11);

    f->time = aos_label_scaled(root, "--:--", aos_font_huge, lv_color_hex(0xFFFFFF), TIME_SCALE);
    lv_obj_align(f->time, LV_ALIGN_TOP_MID, 0, TIME_Y - 30);
    f->last_min = -1;
    f->last_mday = -1;
    f->built = true;
}

static void unbuild(info_t *f)
{
    if (!f->built) {
        return;
    }
    lv_obj_clean(f->root);
    for (int i = 0; i < NSLOTS; i++) {
        free(f->slot[i].ibuf);
        memset(&f->slot[i], 0, sizeof(slot_t));
    }
    f->built = false;
}

static void time_show(info_t *f)
{
    int m = f->now.tm_hour * 60 + f->now.tm_min;
    if (m != f->last_min) {
        f->last_min = m;
        lv_label_set_text_fmt(f->time, "%02d:%02d", f->now.tm_hour, f->now.tm_min);
    }
    if (f->now.tm_mday != f->last_mday) {
        f->last_mday = f->now.tm_mday;
        lv_label_set_text_fmt(f->date, "%s %d %s", aos_day_name(f->now.tm_wday), f->now.tm_mday,
                              aos_month_name(f->now.tm_mon));
    }
}

/* What the dimmed look keeps: the time and the two middle places. */
static void look_apply(info_t *f)
{
    bool aod = f->aod;
    if (BACKS[f->back].rgb) {
        if (aod) lv_obj_add_flag(f->bg, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(f->bg, LV_OBJ_FLAG_HIDDEN);
    }
    for (int i = 0; i < TICKS; i++) {
        if (f->tick[i]) {
            if (aod) lv_obj_add_flag(f->tick[i], LV_OBJ_FLAG_HIDDEN);
            else lv_obj_remove_flag(f->tick[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
    for (int i = 0; i < NSLOTS; i++) {
        slot_t *s = &f->slot[i];
        if (s->kind == K_NONE || !s->value) {
            continue;
        }
        /* dimmed, only the middle two, and never a still seconds */
        bool hide = aod && (s->corner || s->kind == K_SECONDS);
        lv_obj_t *objs[] = { s->disc, s->arc, s->icon, s->value, s->cap };
        for (int j = 0; j < 5; j++) {
            if (!objs[j]) continue;
            if (hide) lv_obj_add_flag(objs[j], LV_OBJ_FLAG_HIDDEN);
            else lv_obj_remove_flag(objs[j], LV_OBJ_FLAG_HIDDEN);
        }
        lv_obj_set_style_text_color(s->value, lv_color_hex(aod ? C_AOD_VALUE : C_VALUE), 0);
        lv_obj_set_style_text_color(s->cap, lv_color_hex(aod ? C_AOD_CAP : C_CAPTION), 0);
        s->icon_key = 0xFFFFFFFFu;      /* drawn again in its colours */
        s->col = 0xFFFFFFFFu;
    }
    if (aod) lv_obj_add_flag(f->date, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_remove_flag(f->date, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_text_color(f->time, lv_color_hex(aod ? C_AOD_TIME : 0xFFFFFF), 0);
}

static void read_all(info_t *f)
{
    read_local(f);
    read_alarm(f);
    read_moon(f);
    f->d.sec = f->now.tm_sec;
    f->local_ms = f->alarm_ms = up_ms();
    f->moon_at = (int32_t)time(NULL);
}

static void rebuild(info_t *f)
{
    unbuild(f);
    build(f);
    look_apply(f);
    time_show(f);
    slots_show(f, false);
    ring_show(f, f->now.tm_sec);
}

/* -------------------------------------------------------------------------- */
/* The contract                                                               */
/* -------------------------------------------------------------------------- */

static void *create(lv_obj_t *root)
{
    info_t *f = lv_malloc_zeroed(sizeof(info_t));
    if (!f) {
        return NULL;
    }
    f->root = root;
    for (int i = 0; i < NSLOTS; i++) {
        f->kinds[i] = (kind_t)-1;
    }
    cfg_load(f);
    f->cfg_ms = up_ms();

    int32_t lat = 0, lon = 0;
    f->have_place = aos_hal_pref_get_i32("clima_lat", &lat) && aos_hal_pref_get_i32("clima_lon", &lon);
    f->lat = lat;
    f->lon = lon;
    if (f->have_place) {
        wx_load(f);
    }
    /* Development switches, for captures; on the board getenv() is NULL.
     * INFO_DEMO="code,tenths": made-up figures and that weather.
     * INFO_HORA="HH:MM[:SS]": that time, going on from now. */
    const char *demo = getenv("INFO_DEMO");
    if (demo) {
        int code = 2, t10 = 230;
        sscanf(demo, "%d,%d", &code, &t10);
        f->demo = true;
        f->have_place = true;
        f->wx = (wx_t){ .valid = true, .code = code, .temp10 = t10, .max10 = t10 + 40, .min10 = t10 - 90,
                        .is_day = 1, .fetched = (int32_t)time(NULL) };
    }
    const char *hora = getenv("INFO_HORA");
    if (hora) {
        int hh = 10, mm = 9, ss = 30;
        sscanf(hora, "%d:%d:%d", &hh, &mm, &ss);
        struct tm t;
        aos_hal_time_now(&t);
        f->shift = (hh - t.tm_hour) * 3600 + (mm - t.tm_min) * 60 + (ss - t.tm_sec);
    }
    now_tm(f, &f->now);
    read_all(f);
    build(f);
    look_apply(f);
    time_show(f);
    slots_show(f, false);
    ring_show(f, f->now.tm_sec);
    f->last_sec = f->now.tm_sec;
    return f;
}

static void refresh(void *ctx, const struct tm *now_in)
{
    (void)now_in;
    info_t *f = ctx;
    if (!f || !f->built) {
        return;
    }
    now_tm(f, &f->now);
    bool all = wx_poll(f);
    uint32_t t = up_ms();

    if (f->aod) {
        /* once a minute: the time and the two places it keeps */
        int m = f->now.tm_hour * 60 + f->now.tm_min;
        if (m != f->last_min || all) {
            read_local(f);
            read_alarm(f);
            time_show(f);
            slots_show(f, false);
        }
        return;
    }

    if (t - f->cfg_ms >= CFG_EVERY_MS) {
        f->cfg_ms = t;
        if (cfg_load(f)) {
            rebuild(f);
            return;
        }
    }
    bool new_min = f->now.tm_hour * 60 + f->now.tm_min != f->last_min;
    time_show(f);
    if (f->now.tm_sec != f->last_sec) {
        f->last_sec = f->now.tm_sec;
        f->d.sec = f->now.tm_sec;
        ring_show(f, f->now.tm_sec);
        slots_show(f, true);
    }
    if (t - f->local_ms >= LOCAL_EVERY_MS) {
        f->local_ms = t;
        read_local(f);
        all = true;
    }
    if (t - f->alarm_ms >= ALARM_EVERY_MS || new_min) {
        f->alarm_ms = t;
        read_alarm(f);
        all = true;
    }
    if ((int32_t)time(NULL) - f->moon_at >= MOON_EVERY_S) {
        read_moon(f);
        f->moon_at = (int32_t)time(NULL);
        all = true;
    }
    if (all) {
        slots_show(f, false);
    }
    wx_maybe_fetch(f);
}

static void set_aod(void *ctx, bool aod)
{
    info_t *f = ctx;
    if (!f || f->aod == aod) {
        return;
    }
    f->aod = aod;
    now_tm(f, &f->now);
    read_all(f);
    if (!aod && cfg_load(f)) {
        f->cfg_ms = up_ms();
        rebuild(f);             /* a save from the page while it was dark */
        return;
    }
    f->cfg_ms = up_ms();
    look_apply(f);
    if (!aod) {
        f->ticks_lit = -1;
        for (int i = 0; i < TICKS; i++) {
            if (f->tick[i]) tick_set(f, i, i == 0);
        }
        f->ticks_lit = 0;
        ring_show(f, f->now.tm_sec);
    }
    time_show(f);
    slots_show(f, false);
}

static void destroy(void *ctx)
{
    info_t *f = ctx;
    if (!f) {
        return;
    }
    if (f->req) {
        aos_hal_http_release(f->req);       /* the slots are the whole system's */
    }
    /* the objects go with the root; the icons' buffers are ours */
    for (int i = 0; i < NSLOTS; i++) {
        free(f->slot[i].ibuf);
    }
    lv_free(f);
}

static bool info_get(aos_watchface_t *face)
{
    face->id      = FACE_ID;
    face->name    = N_("Infográfica");
    face->create  = create;
    face->refresh = refresh;
    face->set_aod = set_aod;
    face->destroy = destroy;
    return true;
}

AOS_FACE_ENTRY(info_get);
