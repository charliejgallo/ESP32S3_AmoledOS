/*
 * AmoledOS - Moon: today's Moon, as it looks from where you are.
 *
 * The phase drawn large, its terminator curved and the lit side where your
 * hemisphere sees it: in the south the Moon is upside down from the north's,
 * so a waxing Moon is lit on the left. Under it the time, the phase, how
 * much of it is lit and how many days to the next full or new Moon, and the
 * rising and setting of the Sun and of the Moon today. A tap turns it into
 * the month's lunar calendar and back.
 *
 * Nothing comes from the network: luna_astro.h works the Sun and the Moon
 * out from the clock (README: the error against timeanddate.com). The place
 * is the Clima app's, the same one the Landscape uses (clima_lat, clima_lon,
 * set in the portal); without one it is Buenos Aires.
 *
 * Drawing: one full-screen RGB565 canvas in PSRAM (malloc of more than 1 KB
 * goes there), under LVGL labels. It changes when the Moon has moved enough
 * to show (half a degree of phase, about an hour), when the day changes and
 * on a tap; the labels once a minute. Nothing animates, so there is no
 * frame().
 */
#include "aos_watchface.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_hal.h"
#include "luna_astro.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define W           AOS_SCREEN_W
#define H           AOS_SCREEN_H
#define MOON_CX     184
#define MOON_CY     232
#define MOON_R      96
#define ALB_N       (2 * MOON_R + 2)    /* the albedo map's side, pixels */
#define STARS       34

/* Buenos Aires, when the Clima app has no place */
#define DEF_LAT     -34.6037f
#define DEF_LON     -58.3816f

/* the calendar */
#define CAL_X0      9
#define CAL_TOP     84
#define CAL_CW      50
#define CAL_RH      48
#define CAL_R       11

enum { V_MOON = 0, V_CAL };

typedef struct {
    lv_obj_t  *root;
    lv_obj_t  *canvas;
    uint16_t  *px;                      /* W x H, PSRAM */
    uint8_t   *alb;                     /* the Moon's ground, seen from the north */

    lv_obj_t  *time, *date, *phase, *info;
    lv_obj_t  *rs[4];                   /* sun rise, sun set, moon rise, moon set */
    lv_obj_t  *cal;                     /* the calendar's labels, NULL when not shown */

    bool       aod;
    int        view;
    int32_t    shift;                   /* LUNA_FECHA: seconds added to the clock */
    float      lat, lon;
    bool       south;
    char       city[40];

    /* what is drawn, to know when to draw again */
    int        drawn_view, drawn_yday, drawn_mon;
    float      drawn_elong;
    bool       drawn_aod, drawn_south;
    int        last_min, last_yday;
    float      last_lat, last_lon;
    time_t     next_event;              /* recompute the texts once it has passed */

    char       txt[8][48];              /* what each label shows */
} luna_t;

/* -------------------------------------------------------------------------- */
/* Pixels                                                                     */
/* -------------------------------------------------------------------------- */

static inline uint16_t rgb(float r, float g, float b)
{
    int ri = (int)(r + 0.5f), gi = (int)(g + 0.5f), bi = (int)(b + 0.5f);
    ri = ri < 0 ? 0 : ri > 255 ? 255 : ri;
    gi = gi < 0 ? 0 : gi > 255 ? 255 : gi;
    bi = bi < 0 ? 0 : bi > 255 ? 255 : bi;
    return (uint16_t)(((ri >> 3) << 11) | ((gi >> 2) << 5) | (bi >> 3));
}

static inline void blend(uint16_t *px, int x, int y, float r, float g, float b, float a)
{
    if (x < 0 || y < 0 || x >= W || y >= H || a <= 0) {
        return;
    }
    uint16_t *p = &px[y * W + x];
    float pr = (float)((*p >> 11) & 31) * (255.0f / 31.0f);
    float pg = (float)((*p >> 5) & 63) * (255.0f / 63.0f);
    float pb = (float)(*p & 31) * (255.0f / 31.0f);
    a = a > 1 ? 1 : a;
    *p = rgb(pr + (r - pr) * a, pg + (g - pg) * a, pb + (b - pb) * a);
}

static void disc(uint16_t *px, float cx, float cy, float r, uint32_t hex, float alpha)
{
    float cr = (float)(hex >> 16), cg = (float)((hex >> 8) & 255), cb = (float)(hex & 255);
    for (int y = (int)(cy - r - 1); y <= (int)(cy + r + 1); y++) {
        for (int x = (int)(cx - r - 1); x <= (int)(cx + r + 1); x++) {
            float dx = (float)x + 0.5f - cx, dy = (float)y + 0.5f - cy;
            float in = r - sqrtf(dx * dx + dy * dy) + 0.5f;
            if (in > 0) {
                blend(px, x, y, cr, cg, cb, (in > 1 ? 1 : in) * alpha);
            }
        }
    }
}

static void ring(uint16_t *px, float cx, float cy, float r, float w, uint32_t hex, float alpha)
{
    float cr = (float)(hex >> 16), cg = (float)((hex >> 8) & 255), cb = (float)(hex & 255);
    for (int y = (int)(cy - r - w); y <= (int)(cy + r + w); y++) {
        for (int x = (int)(cx - r - w); x <= (int)(cx + r + w); x++) {
            float dx = (float)x + 0.5f - cx, dy = (float)y + 0.5f - cy;
            float in = w * 0.5f - fabsf(sqrtf(dx * dx + dy * dy) - r) + 0.5f;
            if (in > 0) {
                blend(px, x, y, cr, cg, cb, (in > 1 ? 1 : in) * alpha);
            }
        }
    }
}

/* A small triangle, pointing up or down, its centre at (cx, cy). */
static void arrow(uint16_t *px, float cx, float cy, bool up, uint32_t hex)
{
    float cr = (float)(hex >> 16), cg = (float)((hex >> 8) & 255), cb = (float)(hex & 255);
    const float hw = 5.5f, hh = 4.5f;
    for (int y = (int)(cy - hh - 1); y <= (int)(cy + hh + 1); y++) {
        for (int x = (int)(cx - hw - 1); x <= (int)(cx + hw + 1); x++) {
            float fy = ((float)y + 0.5f - cy) / hh;         /* -1 top .. 1 bottom */
            float t = up ? (fy + 1) * 0.5f : (1 - fy) * 0.5f; /* 0 at the tip */
            if (t < 0 || t > 1) {
                continue;
            }
            float half = t * hw, dx = fabsf((float)x + 0.5f - cx);
            float in = half - dx + 0.5f;
            if (in > 0) {
                blend(px, x, y, cr, cg, cb, in > 1 ? 1 : in);
            }
        }
    }
}

/* -------------------------------------------------------------------------- */
/* The Moon's face                                                            */
/* -------------------------------------------------------------------------- */

static inline float hash3(int x, int y, int z)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + (uint32_t)z * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (float)(h & 0xFFFF) * (1.0f / 65535.0f);
}

static float vnoise(float x, float y, float z)
{
    float fx = floorf(x), fy = floorf(y), fz = floorf(z);
    int ix = (int)fx, iy = (int)fy, iz = (int)fz;
    float tx = x - fx, ty = y - fy, tz = z - fz;
    tx = tx * tx * (3 - 2 * tx);
    ty = ty * ty * (3 - 2 * ty);
    tz = tz * tz * (3 - 2 * tz);
    float c[2][2];
    for (int j = 0; j < 2; j++) {
        for (int k = 0; k < 2; k++) {
            float a = hash3(ix, iy + j, iz + k), b = hash3(ix + 1, iy + j, iz + k);
            c[j][k] = a + (b - a) * tx;
        }
    }
    float a = c[0][0] + (c[1][0] - c[0][0]) * ty;
    float b = c[0][1] + (c[1][1] - c[0][1]) * ty;
    return a + (b - a) * tz;
}

/* The seas, on the Moon's own map: longitude east positive (Crisium's side),
 * latitude, radius in degrees (from their sizes in km), how much darker.
 * Several round ones make the shapes that are not round (Procellarum,
 * Frigoris); grown a little, neighbours run into each other as they do. */
static const struct { float lon, lat, r, dark; } MARIA[] = {
    { -57,  18, 20, 0.28f }, { -50,  -2, 13, 0.28f }, { -62,  36, 12, 0.26f },  /* Procellarum */
    { -44,  32, 11, 0.28f }, { -72,  10, 10, 0.24f }, { -40,   8, 10, 0.26f },
    { -16,  33, 19, 0.36f },                            /* Imbrium */
    { -31.5f, 44, 4.5f, 0.30f },                        /* Sinus Iridum */
    {  17.5f, 28, 11, 0.38f },                          /* Serenitatis */
    {  29,  38,  5, 0.26f },                            /* Lacus Somniorum */
    {  31,  8.5f, 13, 0.36f }, { 22, 4, 6, 0.32f },     /* Tranquillitatis */
    {  59,  17,  9, 0.40f },                            /* Crisium */
    {  51,  -6, 10, 0.30f }, { 55, -14, 6, 0.28f },     /* Fecunditatis */
    {  35, -15,  5.5f, 0.32f },                         /* Nectaris */
    { -17, -21, 12, 0.30f },                            /* Nubium */
    { -23, -10,  6, 0.26f },                            /* Cognitum */
    { -39, -24,  6.5f, 0.32f },                         /* Humorum */
    { -31,   7,  8.5f, 0.24f },                         /* Insularum */
    {   4,  13,  4.5f, 0.28f },                         /* Vaporum */
    {  -9,  11,  4, 0.26f },                            /* Sinus Aestuum */
    {   1,   2,  3, 0.22f },                            /* Sinus Medii */
    {   0,  26,  3, 0.24f },                            /* Palus Putredinis */
    { -30,  56,  6, 0.24f }, { -10, 57, 6, 0.26f }, { 10, 57, 6, 0.26f }, { 30, 56, 5, 0.22f },
    {  87,   1,  7, 0.30f }, {  86,  13, 5, 0.26f }, {  88, -40, 7, 0.22f }, {  80, 57, 4, 0.22f },
    {  -9.3f, 51.6f, 2, 0.40f },                        /* Plato */
    { -68.3f, -5.2f, 3.2f, 0.40f },                     /* Grimaldi */
};
/* the bright young craters, and how far their rays reach (radians) */
static const struct { float lon, lat, r, glow, rays; } BRIGHT[] = {
    { -11.4f, -43.3f, 1.6f, 0.30f, 0.9f },              /* Tycho */
    { -20.1f,   9.6f, 1.8f, 0.22f, 0.35f },             /* Copernicus */
    { -38.0f,   8.1f, 1.2f, 0.18f, 0.20f },             /* Kepler */
    { -47.4f,  23.7f, 1.0f, 0.30f, 0 },                 /* Aristarchus */
    {  -1.0f, -46.0f, 1.0f, 0.10f, 0 }, { 30, -40, 1.0f, 0.08f, 0 }, { 62, -30, 1.2f, 0.08f, 0 },
    {  46.0f,   5.0f, 0.8f, 0.14f, 0.15f },             /* Proclus-like, east */
};

#define N_MARIA     (int)(sizeof(MARIA) / sizeof(MARIA[0]))
#define N_BRIGHT    (int)(sizeof(BRIGHT) / sizeof(BRIGHT[0]))

/* The tables as points on the sphere, worked out once: no trigonometry for
 * every pixel. */
typedef struct {
    float mv[N_MARIA][3], mr[N_MARIA];
    float bv[N_BRIGHT][3], be[N_BRIGHT][3], bn[N_BRIGHT][3];
} sel_t;

static void sel_init(sel_t *s)
{
    for (int i = 0; i < N_MARIA; i++) {
        float cl = la_cos(MARIA[i].lat);
        s->mv[i][0] = cl * la_sin(MARIA[i].lon);
        s->mv[i][1] = la_sin(MARIA[i].lat);
        s->mv[i][2] = cl * la_cos(MARIA[i].lon);
        s->mr[i] = MARIA[i].r * LA_RAD;
    }
    for (int i = 0; i < N_BRIGHT; i++) {
        float cl = la_cos(BRIGHT[i].lat);
        float cx = cl * la_sin(BRIGHT[i].lon), cy = la_sin(BRIGHT[i].lat), cz = cl * la_cos(BRIGHT[i].lon);
        s->bv[i][0] = cx;
        s->bv[i][1] = cy;
        s->bv[i][2] = cz;
        /* the plane that touches the sphere there: east = north x centre,
         * and north again square to it */
        float ex = cz, ez = -cx, el = sqrtf(ex * ex + ez * ez) + 1e-6f;
        ex /= el;
        ez /= el;
        s->be[i][0] = ex;
        s->be[i][1] = 0;
        s->be[i][2] = ez;
        s->bn[i][0] = cy * ez;
        s->bn[i][1] = cz * ex - cx * ez;
        s->bn[i][2] = -cy * ex;
    }
}

/* How bright the Moon's ground is at (X, Y, Z) on its sphere, X east, Y
 * north, Z towards the Earth: 0.45 .. 1.1. */
static float albedo(const sel_t *s, float X, float Y, float Z)
{
    float n = vnoise(X * 5 + 7, Y * 5 + 3, Z * 5) * 0.6f + vnoise(X * 13, Y * 13 + 11, Z * 13) * 0.3f
              + vnoise(X * 31 + 5, Y * 31, Z * 31 + 2) * 0.1f;       /* 0..1 */
    float wob = vnoise(X * 2.6f + 1, Y * 2.6f + 5, Z * 2.6f + 9);
    float fray = vnoise(X * 9 + 4, Y * 9 + 1, Z * 9 + 6);
    float a = 0.93f + (n - 0.5f) * 0.10f;
    float sea = 0;
    for (int i = 0; i < N_MARIA; i++) {
        float dx = X - s->mv[i][0], dy = Y - s->mv[i][1], dz = Z - s->mv[i][2];
        float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 > 0.5f) {
            continue;                   /* farther than any sea reaches */
        }
        float dist = sqrtf(d2);         /* ~ radians */
        /* the shores wander: a slow noise grows and shrinks each sea, a
         * faster one frays its edge */
        float r = s->mr[i] * (0.8f + 0.5f * wob) + (fray - 0.5f) * 0.16f + (n - 0.5f) * 0.06f;
        float t = (r + 0.05f - dist) / 0.10f;
        if (t > 0) {
            t = t > 1 ? 1 : t;
            t = t * t * (3 - 2 * t);
            float v = t * MARIA[i].dark * (0.85f + 0.3f * n);
            sea = v > sea ? v : sea;
        }
    }
    a -= sea;
    /* the highlands are rough: craters too small to draw, as speckle */
    a += (vnoise(X * 60, Y * 60 + 9, Z * 60 + 4) - 0.5f) * (0.14f - sea * 0.2f);
    a += (vnoise(X * 140 + 3, Y * 140, Z * 140 + 8) - 0.5f) * 0.06f;
    for (int i = 0; i < N_BRIGHT; i++) {
        float dx = X - s->bv[i][0], dy = Y - s->bv[i][1], dz = Z - s->bv[i][2];
        float d = dx * dx + dy * dy + dz * dz;
        float rr = BRIGHT[i].r * LA_RAD;
        float d2 = d / (rr * rr);
        a += BRIGHT[i].glow * (d2 < 1 ? 1.0f : 1.0f / (1.0f + (d2 - 1) * 0.6f));
        float reach = BRIGHT[i].rays;
        if (reach > 0 && d < reach * reach) {
            /* rays: by the angle round the crater */
            float u = dx * s->be[i][0] + dy * s->be[i][1] + dz * s->be[i][2];
            float v = dx * s->bn[i][0] + dy * s->bn[i][1] + dz * s->bn[i][2];
            float th = atan2f(v, u);
            float s1 = sinf(th * 7 + 1.3f), s2 = sinf(th * 11 + 0.4f), s3 = sinf(th * 17 + 2.1f);
            s1 *= s1 * s1;
            s2 *= s2;
            s2 *= s2;
            s3 *= s3;
            float ray = s1 * s1 + 0.6f * s2 * s2 + 0.4f * s3 * s3 * s3 * s3 * s3;
            float dd = sqrtf(d), fade = (1 - dd / reach) * LV_MIN(1.0f, dd / (rr * 6));
            a += 0.08f * ray * fade * (1 - sea * 1.5f);
        }
    }
    return a < 0.45f ? 0.45f : a > 1.1f ? 1.1f : a;
}

/* The albedo map 'alb' is the big Moon's, seen from the north: pixel (ax, ay)
 * is at x = (ax - MOON_R - 0.5) / MOON_R. The south's is the same turned half
 * round, and a smaller Moon averages it. */
static float alb_sample(const uint8_t *alb, float x, float y, float R, bool south)
{
    if (south) {
        x = -x;
        y = -y;
    }
    int k = (int)((float)MOON_R / R + 0.5f);
    k = k < 1 ? 1 : k;
    int ax = (int)floorf(x * MOON_R + MOON_R + 1.0f) - k / 2;
    int ay = (int)floorf(y * MOON_R + MOON_R + 1.0f) - k / 2;
    int sum = 0, cnt = 0;
    for (int j = 0; j < k; j++) {
        int yy = ay + j;
        if (yy < 0 || yy >= ALB_N) {
            continue;
        }
        for (int i = 0; i < k; i++) {
            int xx = ax + i;
            if (xx >= 0 && xx < ALB_N) {
                sum += alb[yy * ALB_N + xx];
                cnt++;
            }
        }
    }
    return cnt ? (float)sum / (200.0f * (float)cnt) : 0.9f;
}

/* The Moon at (cx, cy) of radius R, 'elong' its phase (0 new .. 180 full ..
 * 360), 'gain' how bright the lit part, 'earth' the earthshine on the dark
 * part, its ground from the albedo map. */
static void moon_draw(uint16_t *px, const uint8_t *alb, float cx, float cy, float R, float elong,
                      bool south, float gain, float earth)
{
    /* where the Sun is, seen from the Moon: x to the right, z towards us.
     * Waxing it lights the right side in the north, the left in the south. */
    float lx = la_sin(elong) * (south ? -1.0f : 1.0f), lz = -la_cos(elong);
    int x0 = (int)(cx - R - 1), y0 = (int)(cy - R - 1);
    int x1 = (int)(cx + R + 1), y1 = (int)(cy + R + 1);
    for (int py = y0; py <= y1; py++) {
        for (int pxx = x0; pxx <= x1; pxx++) {
            float x = ((float)pxx + 0.5f - cx) / R, y = ((float)py + 0.5f - cy) / R;
            float rr = x * x + y * y;
            float edge = (1.0f - sqrtf(rr)) * R + 0.5f;
            if (edge <= 0) {
                continue;
            }
            float z = rr < 1 ? sqrtf(1 - rr) : 0;
            float a = alb_sample(alb, x, y, R, south);
            /* Lommel-Seeliger: the full Moon is as bright at its edge as in
             * its middle, and the ground darkens towards the terminator */
            float mu0 = x * lx + z * lz;
            float lit = 0;
            if (mu0 > 0) {
                lit = 2 * mu0 / (mu0 + z + 0.02f);
                lit = lit > 1 ? 1 : lit;
                lit = sqrtf(lit);
            }
            /* a terminator a pixel and a half soft */
            float soft = mu0 * R / 1.5f + 0.5f;
            soft = soft < 0 ? 0 : soft > 1 ? 1 : soft;
            lit *= soft;
            float v = a * lit * gain;
            float e = a * earth * (1 - soft);
            float r = 255 * v + 120 * e, g = 250 * v + 135 * e, b = 238 * v + 165 * e;
            blend(px, pxx, py, r, g, b, edge > 1 ? 1 : edge);
        }
    }
}

/* The map takes a while to make (the seas, the noise, the rays for 30000
 * pixels), so it is made once and kept beside the face's other data. The
 * first byte is the version: a new drawing of the Moon makes it again. */
#define ALB_FILE    "face_luna.alb"
#define ALB_VER     1

static void albedo_make(luna_t *l)
{
    char path[96];
    snprintf(path, sizeof(path), "%s/" ALB_FILE, aos_hal_path_data());
    FILE *f = fopen(path, "rb");
    if (f) {
        uint8_t ver = 0;
        bool ok = fread(&ver, 1, 1, f) == 1 && ver == ALB_VER &&
                  fread(l->alb, 1, (size_t)ALB_N * ALB_N, f) == (size_t)ALB_N * ALB_N;
        fclose(f);
        if (ok) {
            return;
        }
    }
    sel_t *s = malloc(sizeof(sel_t));
    if (!s) {
        memset(l->alb, 180, (size_t)ALB_N * ALB_N);
        return;
    }
    sel_init(s);
    for (int ay = 0; ay < ALB_N; ay++) {
        for (int ax = 0; ax < ALB_N; ax++) {
            float x = ((float)ax - MOON_R - 0.5f) / MOON_R, y = ((float)ay - MOON_R - 0.5f) / MOON_R;
            float rr = x * x + y * y;
            float z = rr < 1 ? sqrtf(1 - rr) : 0;
            float a = rr < 1.05f ? albedo(s, x, -y, z) : 0.9f;
            l->alb[ay * ALB_N + ax] = (uint8_t)(a * 200.0f + 0.5f);
        }
    }
    free(s);
    f = fopen(path, "wb");
    if (f) {
        uint8_t ver = ALB_VER;
        fwrite(&ver, 1, 1, f);
        fwrite(l->alb, 1, (size_t)ALB_N * ALB_N, f);
        fclose(f);
    }
}

/* -------------------------------------------------------------------------- */
/* Time and place                                                             */
/* -------------------------------------------------------------------------- */

static time_t now_t(const luna_t *l)
{
    return time(NULL) + l->shift;
}

/* Local midnight of the day 't' is in. */
static time_t midnight(time_t t)
{
    struct tm lt;
    localtime_r(&t, &lt);
    lt.tm_hour = lt.tm_min = lt.tm_sec = 0;
    lt.tm_isdst = -1;
    return mktime(&lt);
}

/* Whole local days from 'a' to 'b'. */
static int days_between(time_t a, time_t b)
{
    struct tm ta, tb;
    localtime_r(&a, &ta);
    localtime_r(&b, &tb);
    ta.tm_hour = tb.tm_hour = 12;
    ta.tm_min = tb.tm_min = ta.tm_sec = tb.tm_sec = 0;
    ta.tm_isdst = tb.tm_isdst = -1;
    int32_t s = (int32_t)(mktime(&tb) - mktime(&ta));
    return (s + (s >= 0 ? 43200 : -43200)) / 86400;
}

static void place_load(luna_t *l)
{
    int32_t lat = 0, lon = 0;
    const char *pos = getenv("LUNA_POS");          /* "lat,lon", for the simulator */
    float flat, flon;
    if (pos && sscanf(pos, "%f,%f", &flat, &flon) == 2) {
        l->lat = flat;
        l->lon = flon;
        snprintf(l->city, sizeof(l->city), "%s", pos);
    } else if (aos_hal_pref_get_i32("clima_lat", &lat) && aos_hal_pref_get_i32("clima_lon", &lon)) {
        l->lat = (float)lat / 10000.0f;
        l->lon = (float)lon / 10000.0f;
        l->city[0] = 0;
        aos_hal_pref_get_str("clima_city", l->city, sizeof(l->city));
    } else {
        l->lat = DEF_LAT;
        l->lon = DEF_LON;
        snprintf(l->city, sizeof(l->city), "Buenos Aires");
    }
    l->south = l->lat < 0;
}

static const char *const MONTHS[] = {
    N_("Enero"), N_("Febrero"), N_("Marzo"), N_("Abril"), N_("Mayo"), N_("Junio"),
    N_("Julio"), N_("Agosto"), N_("Septiembre"), N_("Octubre"), N_("Noviembre"), N_("Diciembre"),
};

/* The phase's name: the day of a new, quarter or full Moon by its event,
 * the days between by the phase. */
static const char *phase_name(time_t now)
{
    static const char *const EVENT[] = {
        N_("Luna nueva"), N_("Cuarto creciente"), N_("Luna llena"), N_("Cuarto menguante"),
    };
    static const char *const BETWEEN[] = {
        N_("Luna creciente"), N_("Gibosa creciente"), N_("Gibosa menguante"), N_("Luna menguante"),
    };
    time_t m0 = midnight(now);
    for (int i = 0; i < 4; i++) {
        time_t ev = la_next_phase(m0 - 60, 90.0f * (float)i);
        if (ev < m0 + 86400) {
            return _(EVENT[i]);
        }
    }
    int q = (int)(la_phase(now) / 90.0f);
    return _(BETWEEN[q < 0 ? 0 : q > 3 ? 3 : q]);
}

static void hm(char *out, size_t n, time_t t)
{
    if (!t) {
        snprintf(out, n, "--:--");
        return;
    }
    struct tm lt;
    localtime_r(&t, &lt);
    snprintf(out, n, "%02d:%02d", lt.tm_hour, lt.tm_min);
}

static void set_text(luna_t *l, int i, lv_obj_t *label, const char *s)
{
    if (strcmp(l->txt[i], s) != 0) {
        snprintf(l->txt[i], sizeof(l->txt[i]), "%s", s);
        lv_label_set_text(label, s);
    }
}

/* -------------------------------------------------------------------------- */
/* The two views                                                              */
/* -------------------------------------------------------------------------- */

static void stars(uint16_t *px)
{
    uint32_t s = 0x9E3779B9u;
    for (int i = 0, tries = 0; i < STARS && tries < 400; tries++) {
        s = s * 1664525u + 1013904223u;
        int x = 10 + (int)((s >> 8) % (W - 20));
        s = s * 1664525u + 1013904223u;
        int y = 8 + (int)((s >> 8) % (H - 16));
        s = s * 1664525u + 1013904223u;
        float dx = (float)(x - MOON_CX), dy = (float)(y - MOON_CY);
        if (dx * dx + dy * dy < (MOON_R + 16) * (MOON_R + 16)) {
            continue;
        }
        /* not behind the time, nor the lines of text under the Moon */
        if ((y > 18 && y < 128 && x > 70 && x < 298) || (y > 336 && y < 440 && x > 50 && x < 318)) {
            continue;
        }
        float b = 50.0f + (float)((s >> 8) % 150);
        float bl = 1.0f + (float)((s >> 4) % 3) * 0.05f;
        blend(px, x, y, b, b, b * bl, 1);
        if (b > 170) {                  /* the brighter ones get a little cross */
            blend(px, x + 1, y, b, b, b * bl, 0.35f);
            blend(px, x - 1, y, b, b, b * bl, 0.35f);
            blend(px, x, y + 1, b, b, b * bl, 0.35f);
            blend(px, x, y - 1, b, b, b * bl, 0.35f);
        }
        i++;
    }
}

#define ROW_Y0      398
#define ROW_Y1      426
#define ROW_ICON    100
#define ROW_UP      124
#define ROW_UPT     136
#define ROW_DN      214
#define ROW_DNT     226

static void draw_moon_view(luna_t *l, time_t now)
{
    memset(l->px, 0, (size_t)W * H * sizeof(uint16_t));
    float elong = la_phase(now);
    if (l->aod) {
        moon_draw(l->px, l->alb, MOON_CX, MOON_CY, MOON_R, elong, l->south, 0.30f, 0);
    } else {
        stars(l->px);
        moon_draw(l->px, l->alb, MOON_CX, MOON_CY, MOON_R, elong, l->south, 1.0f, 0.10f);
        /* the rows' icons: a sun, and a young Moon */
        disc(l->px, ROW_ICON, ROW_Y0, 11, 0xFFB52E, 0.18f);
        disc(l->px, ROW_ICON, ROW_Y0, 7, 0xFFC94A, 1);
        moon_draw(l->px, l->alb, ROW_ICON, ROW_Y1, 8, 70, l->south, 1.0f, 0.18f);
        arrow(l->px, ROW_UP, ROW_Y0, true, 0xC8C8C8);
        arrow(l->px, ROW_DN, ROW_Y0, false, 0x7A7A7A);
        arrow(l->px, ROW_UP, ROW_Y1, true, 0xC8C8C8);
        arrow(l->px, ROW_DN, ROW_Y1, false, 0x7A7A7A);
    }
    l->drawn_elong = elong;
}

static void cal_hide(luna_t *l)
{
    if (l->cal) {
        lv_obj_delete(l->cal);
        l->cal = NULL;
    }
}

/* the first two letters of a day's name, in UTF-8 */
static void two_letters(char *out, size_t n, const char *s)
{
    size_t i = 0;
    for (int chars = 0; s[i] && chars < 2; chars++) {
        i++;
        while ((s[i] & 0xC0) == 0x80) {
            i++;
        }
    }
    snprintf(out, n, "%.*s", (int)i, s);
}

static lv_obj_t *cal_label(lv_obj_t *parent, const char *s, const lv_font_t *f, uint32_t hex,
                           int cx, int cy)
{
    lv_obj_t *t = aos_label(parent, s, f, lv_color_hex(hex));
    lv_obj_align(t, LV_ALIGN_TOP_MID, cx - W / 2, cy - (int)lv_font_get_line_height(f) / 2);
    return t;
}

static void draw_cal_view(luna_t *l, time_t now)
{
    memset(l->px, 0, (size_t)W * H * sizeof(uint16_t));
    cal_hide(l);
    l->cal = lv_obj_create(l->root);
    lv_obj_remove_style_all(l->cal);
    lv_obj_set_size(l->cal, W, H);
    lv_obj_remove_flag(l->cal, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    struct tm lt;
    localtime_r(&now, &lt);
    char buf[64];
    snprintf(buf, sizeof(buf), "%s %d", _(MONTHS[lt.tm_mon]), lt.tm_year + 1900);
    cal_label(l->cal, buf, aos_font_title, 0xFFFFFF, W / 2, 32);

    /* Monday first */
    for (int c = 0; c < 7; c++) {
        two_letters(buf, sizeof(buf), aos_day_name((c + 1) % 7));
        cal_label(l->cal, buf, aos_font_small, c >= 5 ? 0x6E6E73 : 0x8E8E93,
                  CAL_X0 + c * CAL_CW + CAL_CW / 2, 66);
    }

    struct tm first = lt;
    first.tm_mday = 1;
    first.tm_hour = 12;
    first.tm_min = first.tm_sec = 0;
    first.tm_isdst = -1;
    time_t t1 = mktime(&first);
    localtime_r(&t1, &first);
    int col0 = (first.tm_wday + 6) % 7;
    static const int MDAYS[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int y = lt.tm_year + 1900;
    int ndays = MDAYS[lt.tm_mon] + (lt.tm_mon == 1 && (y % 4 == 0 && (y % 100 != 0 || y % 400 == 0)));

    /* the new and full Moons of the month, by day */
    time_t m0 = midnight(t1);
    int ev_day[8], ev_kind[8], nev = 0;
    for (int k = 0; k < 2; k++) {
        time_t t = m0 - 60;
        for (int i = 0; i < 3 && nev < 8; i++) {
            t = la_next_phase(t, k ? 180.0f : 0.0f);
            struct tm e;
            localtime_r(&t, &e);
            if (e.tm_mon != lt.tm_mon || e.tm_year != lt.tm_year) {
                break;
            }
            ev_day[nev] = e.tm_mday;
            ev_kind[nev++] = k;
            t += 3600;
        }
    }

    for (int d = 1; d <= ndays; d++) {
        int cell = col0 + d - 1;
        int cx = CAL_X0 + (cell % 7) * CAL_CW + CAL_CW / 2;
        int top = CAL_TOP + (cell / 7) * CAL_RH;
        int kind = -1;
        for (int i = 0; i < nev; i++) {
            if (ev_day[i] == d) {
                kind = ev_kind[i];
            }
        }
        bool today = d == lt.tm_mday;
        if (today) {
            disc(l->px, (float)cx, (float)top + 22, 23, 0x1C2A44, 0.85f);
        }
        time_t noon = t1 + (time_t)(d - 1) * 86400;
        float el = la_phase(noon);
        moon_draw(l->px, l->alb, (float)cx, (float)top + 15, CAL_R, el, l->south, 1.0f, 0.16f);
        if (kind >= 0) {        /* a ring round the new and the full Moon */
            ring(l->px, (float)cx, (float)top + 15, CAL_R + 2.5f, 1.3f, kind ? 0xE0B860 : 0x8E9BB0, 1);
        }
        snprintf(buf, sizeof(buf), "%d", d);
        uint32_t col = today ? 0xFFFFFF : kind == 1 ? 0xFFD98A : kind == 0 ? 0xA8B8D0 : 0x9A9A9A;
        cal_label(l->cal, buf, aos_font_small, col, cx, top + 37);
    }

    /* the legend: the days of the new and the full Moons */
    char nw[24] = "", fl[24] = "";
    for (int i = 0; i < nev; i++) {
        char *dst = ev_kind[i] ? fl : nw;
        size_t len = strlen(dst);
        snprintf(dst + len, 24 - len, "%s%d", len ? ", " : "", ev_day[i]);
    }
    if (nw[0] && fl[0]) {
        snprintf(buf, sizeof(buf), "%s %s  ·  %s %s", _("Nueva"), nw, _("Llena"), fl);
    } else if (nw[0]) {
        snprintf(buf, sizeof(buf), "%s %s", _("Nueva"), nw);
    } else {
        snprintf(buf, sizeof(buf), "%s %s", _("Llena"), fl);
    }
    cal_label(l->cal, buf, aos_font_body, 0xC8C8C8, W / 2, 386);
    cal_label(l->cal, l->city, aos_font_small, 0x6E6E73, W / 2, 414);
}

static void show_moon_labels(luna_t *l, bool show)
{
    lv_obj_t *all[] = { l->time, l->date, l->phase, l->info, l->rs[0], l->rs[1], l->rs[2], l->rs[3] };
    for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); i++) {
        bool on = show && (!l->aod || all[i] == l->time);
        if (on) {
            lv_obj_remove_flag(all[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(all[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
}

/* The day's texts: the phase, the next new or full Moon, the risings. */
static void texts_update(luna_t *l, time_t now)
{
    char buf[64];
    struct tm lt;
    localtime_r(&now, &lt);
    snprintf(buf, sizeof(buf), "%s %d %s", aos_day_name(lt.tm_wday), lt.tm_mday, aos_month_name(lt.tm_mon));
    set_text(l, 1, l->date, buf);
    set_text(l, 2, l->phase, phase_name(now));

    time_t tn = la_next_phase(now, 0), tf = la_next_phase(now, 180);
    bool full = tf < tn;
    time_t ev = full ? tf : tn;
    l->next_event = ev;
    int days = days_between(now, ev);
    char when[40];
    if (days <= 0) {
        snprintf(when, sizeof(when), "%s", full ? _("llena hoy") : _("nueva hoy"));
    } else if (days == 1) {
        snprintf(when, sizeof(when), "%s", full ? _("llena mañana") : _("nueva mañana"));
    } else {
        snprintf(when, sizeof(when), full ? _("llena en %d días") : _("nueva en %d días"), days);
    }
    int pct = (int)(la_illuminated(now) * 100.0f + 0.5f);
    snprintf(buf, sizeof(buf), "%d %%  ·  %s", pct, when);
    set_text(l, 3, l->info, buf);

    time_t m0 = midnight(now), r, s;
    la_rise_set(m0, 86400, false, l->lat, l->lon, &r, &s);
    hm(buf, sizeof(buf), r);
    set_text(l, 4, l->rs[0], buf);
    hm(buf, sizeof(buf), s);
    set_text(l, 5, l->rs[1], buf);
    la_rise_set(m0, 86400, true, l->lat, l->lon, &r, &s);
    hm(buf, sizeof(buf), r);
    set_text(l, 6, l->rs[2], buf);
    hm(buf, sizeof(buf), s);
    set_text(l, 7, l->rs[3], buf);
}

/* Draws again whatever changed. 'force' after a tap or a dimming. */
static void update(luna_t *l, bool force)
{
    time_t now = now_t(l);
    struct tm lt;
    localtime_r(&now, &lt);
    int minute = lt.tm_hour * 60 + lt.tm_min;
    if (!force && minute == l->last_min) {
        return;
    }
    l->last_min = minute;

    char hhmm[8];
    snprintf(hhmm, sizeof(hhmm), "%02d:%02d", lt.tm_hour, lt.tm_min);
    set_text(l, 0, l->time, hhmm);

    /* the place may have changed in the portal */
    place_load(l);
    bool moved = l->lat != l->last_lat || l->lon != l->last_lon;
    if (moved || lt.tm_yday != l->last_yday || now >= l->next_event) {
        texts_update(l, now);
        l->last_lat = l->lat;
        l->last_lon = l->lon;
        l->last_yday = lt.tm_yday;
    }

    int view = l->aod ? V_MOON : l->view;
    bool redraw = force || moved || view != l->drawn_view || l->aod != l->drawn_aod;
    if (view == V_MOON) {
        redraw = redraw || fabsf(la_phase(now) - l->drawn_elong) > 0.5f;
    } else {
        redraw = redraw || lt.tm_yday != l->drawn_yday;
    }
    if (!redraw) {
        return;
    }
    if (view == V_MOON) {
        cal_hide(l);
        draw_moon_view(l, now);
        show_moon_labels(l, true);
    } else {
        show_moon_labels(l, false);
        draw_cal_view(l, now);
    }
    l->drawn_view = view;
    l->drawn_aod = l->aod;
    l->drawn_yday = lt.tm_yday;
    lv_obj_invalidate(l->canvas);
}

/* -------------------------------------------------------------------------- */
/* The contract                                                               */
/* -------------------------------------------------------------------------- */

static lv_obj_t *label_at(lv_obj_t *root, const lv_font_t *f, uint32_t hex, int x, int cy, bool centre)
{
    lv_obj_t *t = aos_label(root, "", f, lv_color_hex(hex));
    int y = cy - (int)lv_font_get_line_height(f) / 2;
    if (centre) {
        lv_obj_align(t, LV_ALIGN_TOP_MID, 0, y);
    } else {
        lv_obj_set_pos(t, x, y);
    }
    return t;
}

static void *create(lv_obj_t *root)
{
    luna_t *l = lv_malloc_zeroed(sizeof(luna_t));
    if (!l) {
        return NULL;
    }
    l->px = malloc((size_t)W * H * sizeof(uint16_t));
    l->alb = malloc((size_t)ALB_N * ALB_N);
    if (!l->px || !l->alb) {
        free(l->px);
        free(l->alb);
        lv_free(l);
        return NULL;
    }
    memset(l->px, 0, (size_t)W * H * sizeof(uint16_t));
    l->root = root;
    l->canvas = lv_canvas_create(root);
    lv_canvas_set_buffer(l->canvas, l->px, W, H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(l->canvas, 0, 0);

    l->time = aos_label_scaled(root, "--:--", aos_font_huge, lv_color_hex(0xFFFFFF), 384);
    lv_obj_align(l->time, LV_ALIGN_TOP_MID, 0, 34);
    l->date = label_at(root, aos_font_body, 0x8E9BB0, 0, 116, true);
    l->phase = label_at(root, aos_font_body, 0xFFFFFF, 0, 350, true);
    l->info = label_at(root, aos_font_small, 0x9A9A9A, 0, 373, true);
    l->rs[0] = label_at(root, aos_font_body, 0xE8E8E8, ROW_UPT, ROW_Y0, false);
    l->rs[1] = label_at(root, aos_font_body, 0xA0A0A0, ROW_DNT, ROW_Y0, false);
    l->rs[2] = label_at(root, aos_font_body, 0xE8E8E8, ROW_UPT, ROW_Y1, false);
    l->rs[3] = label_at(root, aos_font_body, 0xA0A0A0, ROW_DNT, ROW_Y1, false);

    /* LUNA_FECHA="2026-12-24 21:30" shows that moment, local time: a
     * development switch for the simulator (getenv() is NULL on the board) */
    const char *when = getenv("LUNA_FECHA");
    struct tm d = { 0 };
    if (when && sscanf(when, "%d-%d-%d %d:%d", &d.tm_year, &d.tm_mon, &d.tm_mday, &d.tm_hour, &d.tm_min) >= 3) {
        d.tm_year -= 1900;
        d.tm_mon -= 1;
        d.tm_isdst = -1;
        l->shift = (int32_t)(mktime(&d) - time(NULL));
    }
    const char *view = getenv("LUNA_VISTA");        /* 1 starts on the calendar */
    l->view = view && atoi(view) == 1 ? V_CAL : V_MOON;

    place_load(l);
    albedo_make(l);
    l->last_min = l->last_yday = l->drawn_view = -1;
    l->last_lat = l->last_lon = 999;
    update(l, true);
    return l;
}

static void refresh(void *ctx, const struct tm *now)
{
    (void)now;                          /* our own clock: LUNA_FECHA moves it */
    luna_t *l = ctx;
    if (l) {
        update(l, false);
    }
}

static void set_aod(void *ctx, bool aod)
{
    luna_t *l = ctx;
    if (!l || l->aod == aod) {
        return;
    }
    l->aod = aod;
    l->view = V_MOON;                   /* it lights up on the Moon */
    lv_obj_set_style_text_color(l->time, lv_color_hex(aod ? 0x8A8A8A : 0xFFFFFF), 0);
    update(l, true);
}

static bool touch(void *ctx, aos_face_touch_t what, int x, int y)
{
    (void)x;
    (void)y;
    luna_t *l = ctx;
    if (!l || what != AOS_FACE_TOUCH_TAP || l->aod) {
        return false;                   /* the long press opens the picker */
    }
    l->view = l->view == V_MOON ? V_CAL : V_MOON;
    update(l, true);
    return true;
}

static void destroy(void *ctx)
{
    luna_t *l = ctx;
    if (!l) {
        return;
    }
    /* the canvas and the labels go with the root; the buffers are ours */
    free(l->px);
    free(l->alb);
    lv_free(l);
}

static bool luna_get(aos_watchface_t *face)
{
    face->id      = "face.luna";
    face->name    = N_("Luna");
    face->create  = create;
    face->refresh = refresh;
    face->set_aod = set_aod;
    face->destroy = destroy;
    face->flags   = AOS_FACE_FLAG_TOUCH;
    face->touch   = touch;
    return true;
}

AOS_FACE_ENTRY(luna_get);
