/*
 * AmoledOS - Sky tonight (Cielo de hoy): the real sky over the watch's place
 * right now, with the time.
 *
 * What it shows. The stars with their brightness and colour (the 518 brighter
 * than magnitude 4 and the fainter ones the figures need, from the Yale Bright
 * Star Catalogue), the constellations' lines and names, the planets the eye
 * sees, the Moon in its phase, lit on the side the Sun is, and by day a blue
 * sky with the Sun. The ground hides what is below the horizon; the cardinal
 * points are written on it. Worked out on the watch from the clock and the
 * Clima app's place (clima_lat, clima_lon), no network: cielo_astro.h, on top
 * of the Moon face's luna_astro.h.
 *
 * Where it looks. The watch has no compass, so the face takes the way you
 * face from the tilt alone, and assumes you face the equator (south in the
 * northern hemisphere, north in the southern), where the Moon and the planets
 * go; a tap on the left or the right half turns that way 45 degrees, kept in
 * the NVS. Then the tilt is the view: held up in front of you (the screen
 * upright) it is the horizon ahead; tipped back flat, face up, the zenith;
 * past flat, the sky behind you. Lowering the right or the left edge turns the
 * view that way. Lower an edge, see further that way.
 *
 * The drawing, at the screen's full resolution (a star at half of it is a
 * square). A stereographic projection, which keeps the constellations' shapes
 * and draws the horizon as a circle (so the ground is a span a row, solved).
 * Everything goes into one 368x448 buffer in PSRAM and the rows straight to
 * the panel when nothing is over the face. It draws only when something
 * changed: the view moved more than a third of a degree (the gravity is
 * smoothed), or the minute turned (the sky turns a quarter of a degree a
 * minute). A watch held still draws once a minute. At most 12 frames a second
 * while it moves. The Sun, the Moon and the planets are worked out once a
 * minute; the stars are nine multiplications each a frame.
 *
 * Dimmed: black, the time and the date in grey, and the brightest stars of
 * the last view as faint points.
 *
 * Settings: face_cielo.cfg beside the face, key=value lines written by its
 * page: lineas, nombres (the constellations'), estrellas (the bright stars'
 * names), planetas, colores (reales, blancos, rojo: everything red, to keep
 * the eyes used to the dark), campo (normal, amplio). Read when the face is
 * made, when the screen lights and every 10 s while lit.
 *
 * Development switches, for the simulator (getenv() is NULL on the board):
 *   CIELO_POS="lat,lon"   a place instead of Clima's ("none": no place)
 *   CIELO_FECHA="2026-12-19 22:30"   that moment, local time
 *   CIELO_VISTA="pitch,turn"   a fixed tilt, degrees (90,0 the zenith)
 *   CIELO_RUMBO=<deg>    the way you face (0 north, 90 east)
 */
#include "aos_watchface.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_hal.h"
#include "aos_ui.h"
#include "../../common/face_common.h"
#include "cielo_astro.h"
#include "cielo_sky.inc"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define FACE_ID     "face.cielo"
#define CFG_FILE    "face_cielo.cfg"
#define PREF_RUMBO  "cielo_rumbo"
#define FRAME_MS    80              /* at most 12 frames a second, moving */
#define CFG_EVERY   10000

#define W           368
#define H           448
#define CX          184
#define CY          232
#define STRIP       20
#define F_NORMAL    197.0f          /* 2 tan(25) * f = half the width: 100 degrees across */
#define F_WIDE      120.0f          /* 150 degrees across */

#define TIME_Y      44
#define DATE_Y      86
#define INFO_Y      432
#define NLABEL      160
#define NRECT       96
#define MASKS_A_FRAME 10            /* names rendered a frame, at most */

#define DEF_LAT_NONE  (-999.0f)

/* -------------------------------------------------------------------------- */

typedef struct {
    bool lines, names, stars, planets, wide;
    int  colours;                   /* 0 real, 1 white, 2 red */
} cfg_t;

typedef struct {
    const char     *key;
    const lv_font_t *font;
    fc_mask_t       m;
} label_t;

typedef struct {
    lv_obj_t  *root, *canvas;
    uint16_t  *big;
    uint16_t  *strip[2];
    uint8_t    flip;
    float     (*sv)[3];             /* the stars, J2000 unit vectors */
    uint8_t   *srad;                /* their radius, 1/16 px, for the lines' gaps */
    cfg_t      cfg;
    char       cfg_sig[256];
    uint32_t   cfg_ms;
    bool       aod;
    bool       place;
    float      lat, lon;
    int32_t    shift;               /* CIELO_FECHA */

    /* the sky of this minute */
    int32_t    astro_min;
    cs_m3      m_star;              /* J2000 -> horizon */
    float      sun[3], moon[3], pl[CS_NPLANETS][3], pl_mag[CS_NPLANETS];
    float      sun_alt;
    float      moon_elong;          /* degrees, Sun - Earth - Moon */

    /* the view */
    float      heading;             /* degrees from north, the way you face */
    bool       heading_auto;
    fc_grav_t  g;
    float      pitch, turn;         /* degrees */
    bool       fixed;
    float      cam[3][3];           /* right, top, look, in the horizon's axes */
    float      drawn[2][3];         /* top and look as last drawn */
    bool       dirty;
    float      fscale;
    cs_m3      a_star;              /* J2000 -> camera, this frame */

    /* the text */
    fc_mask_t  t_time, t_date, t_info, t_msg;
    char       s_time[8], s_date[24], s_info[32];
    label_t    lab[NLABEL];
    int        nlab, budget;
    bool       more;
    int16_t    rect[NRECT][4];
    int        nrect;
} sky_t;

/* -------------------------------------------------------------------------- */
/* Settings                                                                   */
/* -------------------------------------------------------------------------- */

static void cfg_path(char *out, size_t n)
{
    for (int i = 0; i < aos_watchface_count(); i++) {
        const aos_watchface_t *w = aos_watchface_at(i);
        const char *path = aos_watchface_path(i);
        if (w && path && strcmp(w->id, FACE_ID) == 0) {
            const char *slash = strrchr(path, '/');
            if (slash) {
                snprintf(out, n, "%.*s/" CFG_FILE, (int)(slash - path), path);
                return;
            }
        }
    }
    snprintf(out, n, "%s/" CFG_FILE, aos_hal_path_data());
}

static void cfg_parse(char *txt, cfg_t *c)
{
    c->lines = c->names = c->stars = c->planets = true;
    c->wide = false;
    c->colours = 0;
    char *line = txt;
    while (line && *line) {
        char *next = strchr(line, '\n');
        if (next) {
            *next++ = '\0';
        }
        size_t n = strlen(line);
        if (n && line[n - 1] == '\r') {
            line[--n] = '\0';
        }
        char *eq = strchr(line, '=');
        if (eq) {
            *eq = '\0';
            const char *k = line, *v = eq + 1;
            bool on = atoi(v) != 0;
            if (strcmp(k, "lineas") == 0) {
                c->lines = on;
            } else if (strcmp(k, "nombres") == 0) {
                c->names = on;
            } else if (strcmp(k, "estrellas") == 0) {
                c->stars = on;
            } else if (strcmp(k, "planetas") == 0) {
                c->planets = on;
            } else if (strcmp(k, "colores") == 0) {
                c->colours = strcmp(v, "blancos") == 0 ? 1 : strcmp(v, "rojo") == 0 ? 2 : 0;
            } else if (strcmp(k, "campo") == 0) {
                c->wide = strcmp(v, "amplio") == 0;
            }
        }
        line = next;
    }
}

/* Whether the file differs from the one read last time. */
static bool cfg_load(sky_t *f)
{
    char path[128], txt[256];
    cfg_path(path, sizeof(path));
    txt[0] = '\0';
    FILE *fp = fopen(path, "r");
    if (fp) {
        size_t got = fread(txt, 1, sizeof(txt) - 1, fp);
        fclose(fp);
        txt[got] = '\0';
    }
    if (f->cfg_sig[0] && strcmp(txt[0] ? txt : "-", f->cfg_sig) == 0) {
        return false;
    }
    snprintf(f->cfg_sig, sizeof(f->cfg_sig), "%s", txt[0] ? txt : "-");
    cfg_parse(txt, &f->cfg);
    f->fscale = f->cfg.wide ? F_WIDE : F_NORMAL;
    return true;
}

/* -------------------------------------------------------------------------- */
/* Time and place                                                             */
/* -------------------------------------------------------------------------- */

static uint32_t now_ms(void)
{
    return (uint32_t)aos_hal_uptime_ms();
}

static time_t now_unix(const sky_t *f)
{
    return time(NULL) + f->shift;
}

static void now_local(const sky_t *f, struct tm *out)
{
#ifdef AOS_SIM_BUILTIN
    if (f->shift) {
        time_t t = now_unix(f);
        localtime_r(&t, out);
        return;
    }
#endif
    (void)f;
    aos_hal_time_now(out);
}

static void place_load(sky_t *f)
{
    int32_t lat = 0, lon = 0;
    const char *pos = getenv("CIELO_POS");
    float a, b;
    f->place = false;
    if (pos && strcmp(pos, "none") == 0) {
        return;
    }
    if (pos && sscanf(pos, "%f,%f", &a, &b) == 2) {
        f->lat = a;
        f->lon = b;
        f->place = true;
    } else if (aos_hal_pref_get_i32("clima_lat", &lat) && aos_hal_pref_get_i32("clima_lon", &lon)) {
        f->lat = (float)lat / 10000.0f;
        f->lon = (float)lon / 10000.0f;
        f->place = true;
    }
}

static void heading_load(sky_t *f)
{
    int32_t v;
    f->heading_auto = true;
    f->heading = f->lat < 0 ? 0.0f : 180.0f;
    const char *e = getenv("CIELO_RUMBO");
    if (e) {
        f->heading = strtof(e, NULL);
        f->heading_auto = false;
    } else if (aos_hal_pref_get_i32(PREF_RUMBO, &v) && v >= 0 && v < 360) {
        f->heading = (float)v;
        f->heading_auto = false;
    }
}

/* -------------------------------------------------------------------------- */
/* The sky of the minute                                                      */
/* -------------------------------------------------------------------------- */

static void to_horizon(const cs_m3 m, float ra, float dec, float out[3])
{
    float v[3];
    cs_vec(ra, dec, v);
    cs_mul(m, v, out);
}

static void astro(sky_t *f)
{
    time_t t = now_unix(f);
    la_t d = la_at(t);
    cs_m3 P, Hm;
    cs_precession(d, P);
    float lst = la_norm(la_gmst(d) + f->lon);
    cs_horizon(lst, f->lat, Hm);
    cs_mat_mul(Hm, P, f->m_star);

    la_pos_t sun, moon;
    la_sun(d, &sun);
    la_moon(d, &moon);
    to_horizon(Hm, sun.ra, sun.dec, f->sun);
    float geo[3];
    to_horizon(Hm, moon.ra, moon.dec, geo);
    /* the Moon from the place, not from the Earth's centre: up to a degree
     * lower (its parallax) */
    float v[3] = { geo[0] * moon.dist, geo[1] * moon.dist, geo[2] * moon.dist - 1.0f };
    float n = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    for (int i = 0; i < 3; i++) f->moon[i] = v[i] / n;
    float ce = la_cos(moon.lon - sun.lon) * la_cos(moon.lat);
    f->moon_elong = acosf(ce < -1 ? -1 : ce > 1 ? 1 : ce) * LA_DEG;
    f->sun_alt = asinf(f->sun[2] > 1 ? 1 : f->sun[2] < -1 ? -1 : f->sun[2]) * LA_DEG;

    for (int k = 0; k < CS_NPLANETS; k++) {
        cs_planet_t p;
        cs_planet(d, k, &sun, &p);
        to_horizon(Hm, p.ra, p.dec, f->pl[k]);
        f->pl_mag[k] = p.mag;
    }
    f->astro_min = (int32_t)t / 60;    /* not via 64 bits: no __divdi3 */
}

/* -------------------------------------------------------------------------- */
/* The view                                                                   */
/* -------------------------------------------------------------------------- */

static void camera(sky_t *f)
{
    float A = f->heading;
    float F[3] = { la_sin(A), la_cos(A), 0 };
    float R[3] = { la_cos(A), -la_sin(A), 0 };
    float U[3] = { 0, 0, 1 };
    float ca = la_cos(f->pitch), sa = la_sin(f->pitch);
    float cb = la_cos(f->turn), sb = la_sin(f->turn);
    float look0[3], top[3], look[3], right[3];
    for (int i = 0; i < 3; i++) {
        look0[i] = ca * F[i] + sa * U[i];
        top[i] = -sa * F[i] + ca * U[i];
    }
    for (int i = 0; i < 3; i++) {
        look[i] = cb * look0[i] + sb * R[i];
        right[i] = cb * R[i] - sb * look0[i];
    }
    memcpy(f->cam[0], right, sizeof(right));
    memcpy(f->cam[1], top, sizeof(top));
    memcpy(f->cam[2], look, sizeof(look));
}

/* The tilt, smoothed: whether the view moved enough to draw it again. */
static bool view_update(sky_t *f)
{
    if (!f->fixed) {
        fc_grav_update(&f->g, 0.35f);
        float gx = f->g.x, gy = f->g.y, gz = f->g.z;
        float n = sqrtf(gx * gx + gy * gy + gz * gz);
        if (n > 0.3f) {
            gx /= n; gy /= n; gz /= n;
            /* held on its edge the pitch is undefined: keep the last */
            if (gy * gy + gz * gz > 0.06f) {
                float p = atan2f(gz, gy) * LA_DEG;
                if (p < -100.0f) p += 360.0f;
                f->pitch = p < -10.0f ? -10.0f : p > 190.0f ? 190.0f : p;
            }
            float t = asinf(gx > 1 ? 1 : gx < -1 ? -1 : gx) * LA_DEG;
            f->turn = t < -75.0f ? -75.0f : t > 75.0f ? 75.0f : t;
        }
    }
    camera(f);
    float dt = 0, dl = 0;
    for (int i = 0; i < 3; i++) {
        dt += f->cam[1][i] * f->drawn[0][i];
        dl += f->cam[2][i] * f->drawn[1][i];
    }
    /* a third of a degree: 1 - cos(0.33) */
    return dt < 0.999983f || dl < 0.999983f;
}

/* Horizon vector -> screen. False when it is too far behind to place. */
static inline bool project_cam(const sky_t *f, const float c[3], float *x, float *y)
{
    if (c[2] < -0.45f) {
        return false;
    }
    float k = f->fscale * 2.0f / (1.0f + c[2]);
    *x = CX + k * c[0];
    *y = CY - k * c[1];
    return true;
}

static inline bool project(const sky_t *f, const float h[3], float *x, float *y)
{
    float c[3];
    cs_mul(f->cam, h, c);
    return project_cam(f, c, x, y);
}

/* -------------------------------------------------------------------------- */
/* Colours                                                                    */
/* -------------------------------------------------------------------------- */

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

/* With colores=rojo everything is a shade of red, by its brightness. */
static uint16_t col(const sky_t *f, int r, int g, int b)
{
    if (f->cfg.colours == 2) {
        int l = (r * 77 + g * 150 + b * 29) >> 8;
        l = l * 5 / 4 > 255 ? 255 : l * 5 / 4;
        return fc_rgb((uint8_t)l, (uint8_t)(l / 14), 0);
    }
    return fc_rgb((uint8_t)r, (uint8_t)g, (uint8_t)b);
}

static uint16_t lerp_col(const sky_t *f, const uint8_t *a, const uint8_t *b, float t)
{
    t = clampf(t, 0, 1);
    return col(f, (int)(a[0] + (b[0] - a[0]) * t), (int)(a[1] + (b[1] - a[1]) * t),
               (int)(a[2] + (b[2] - a[2]) * t));
}

/* The colour of a star from its B-V index, a little more saturated than the
 * eye sees, so that a small screen shows it. */
static uint16_t star_col(const sky_t *f, int bv10)
{
    static const uint8_t T[][3] = {
        { 150, 180, 255 },      /* -0.4 */
        { 175, 200, 255 },      /* -0.2 */
        { 215, 225, 255 },      /*  0.0 */
        { 245, 245, 255 },      /*  0.3 */
        { 255, 242, 225 },      /*  0.6 */
        { 255, 225, 185 },      /*  0.9 */
        { 255, 205, 150 },      /*  1.2 */
        { 255, 185, 120 },      /*  1.5 */
        { 255, 170, 100 },      /*  1.9 */
    };
    static const int X[] = { -4, -2, 0, 3, 6, 9, 12, 15, 19 };
    if (f->cfg.colours == 1) {
        return col(f, 235, 238, 245);
    }
    int i = 0;
    while (i < 7 && bv10 > X[i + 1]) i++;
    float t = clampf((float)(bv10 - X[i]) / (float)(X[i + 1] - X[i]), 0, 1);
    return lerp_col(f, T[i], T[i + 1], t);
}

/* -------------------------------------------------------------------------- */
/* Drawing into 'big'                                                         */
/* -------------------------------------------------------------------------- */

/* c added to d at a (0..256), each channel saturating: light adds up. */
static inline uint16_t add565(uint16_t d, uint16_t c, uint32_t a)
{
    uint32_t r = (d >> 11) + (((c >> 11) * a) >> 8);
    uint32_t g = ((d >> 5) & 63) + ((((c >> 5) & 63) * a) >> 8);
    uint32_t b = (d & 31) + (((c & 31) * a) >> 8);
    if (r > 31) r = 31;
    if (g > 63) g = 63;
    if (b > 31) b = 31;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static inline void plot_add(sky_t *f, int x, int y, uint16_t c, uint32_t a)
{
    if ((unsigned)x < W && (unsigned)y < H && a) {
        uint16_t *p = &f->big[y * W + x];
        *p = add565(*p, c, a > 256 ? 256 : a);
    }
}

static inline void plot_mix(sky_t *f, int x, int y, uint16_t c, uint32_t a)
{
    if ((unsigned)x < W && (unsigned)y < H && a) {
        uint16_t *p = &f->big[y * W + x];
        *p = fc_mix(*p, c, a > 255 ? 255 : a);
    }
}

static void fill(sky_t *f, uint16_t c)
{
    uint32_t c2 = c | ((uint32_t)c << 16);
    uint32_t *p = (uint32_t *)(void *)f->big;
    for (int i = 0; i < W * H / 2; i++) p[i] = c2;
}

/* A point of light at (x, y): radius r, brightness 'in' (0..1). Under a
 * pixel's size it is spread over the four pixels round it, so it moves
 * smoothly; larger, a disc with a soft edge. */
static void star_dot(sky_t *f, float x, float y, float r, float in, uint16_t c)
{
    if (r < 1.0f) {
        float fx = x - 0.5f, fy = y - 0.5f;
        int ix = (int)floorf(fx), iy = (int)floorf(fy);
        float tx = fx - ix, ty = fy - iy;
        float e = in * 256.0f * (0.9f + 1.2f * r);
        plot_add(f, ix, iy, c, (uint32_t)(e * (1 - tx) * (1 - ty)));
        plot_add(f, ix + 1, iy, c, (uint32_t)(e * tx * (1 - ty)));
        plot_add(f, ix, iy + 1, c, (uint32_t)(e * (1 - tx) * ty));
        plot_add(f, ix + 1, iy + 1, c, (uint32_t)(e * tx * ty));
        return;
    }
    int x0 = (int)floorf(x - r - 1), x1 = (int)ceilf(x + r + 1);
    int y0 = (int)floorf(y - r - 1), y1 = (int)ceilf(y + r + 1);
    for (int py = y0; py <= y1; py++) {
        float dy = py + 0.5f - y;
        for (int px = x0; px <= x1; px++) {
            float dx = px + 0.5f - x;
            float d = sqrtf(dx * dx + dy * dy);
            float cov = clampf(r + 0.5f - d, 0, 1);
            if (cov > 0) {
                /* a whiter core */
                float core = 1.0f - d / r;
                plot_add(f, px, py, c, (uint32_t)(cov * in * 256));
                if (core > 0) plot_add(f, px, py, 0xFFFF, (uint32_t)(core * core * in * 120));
            }
        }
    }
}

/* A soft round glow: the brightest stars, the planets, the Sun. */
static void glow(sky_t *f, float x, float y, float rad, float in, uint16_t c)
{
    int x0 = (int)(x - rad), x1 = (int)(x + rad) + 1;
    int y0 = (int)(y - rad), y1 = (int)(y + rad) + 1;
    if (x1 < 0 || y1 < 0 || x0 >= W || y0 >= H) return;
    float inv = 1.0f / rad;
    for (int py = LV_MAX(0, y0); py <= LV_MIN(H - 1, y1); py++) {
        float dy = (py + 0.5f - y) * inv;
        for (int px = LV_MAX(0, x0); px <= LV_MIN(W - 1, x1); px++) {
            float dx = (px + 0.5f - x) * inv;
            float d2 = dx * dx + dy * dy;
            if (d2 < 1) {
                float g = 1 - d2;
                plot_add(f, px, py, c, (uint32_t)(g * g * g * in * 256));
            }
        }
    }
}

/* Clips the segment to the screen (plus a margin). Liang-Barsky. */
static bool clip(float *x0, float *y0, float *x1, float *y1)
{
    float t0 = 0, t1 = 1, dx = *x1 - *x0, dy = *y1 - *y0;
    float p[4] = { -dx, dx, -dy, dy };
    float q[4] = { *x0 + 2, W + 1 - *x0, *y0 + 2, H + 1 - *y0 };
    for (int i = 0; i < 4; i++) {
        if (p[i] == 0) {
            if (q[i] < 0) return false;
            continue;
        }
        float t = q[i] / p[i];
        if (p[i] < 0) {
            if (t > t1) return false;
            if (t > t0) t0 = t;
        } else {
            if (t < t0) return false;
            if (t < t1) t1 = t;
        }
    }
    float ax = *x0 + t0 * dx, ay = *y0 + t0 * dy;
    *x1 = *x0 + t1 * dx;
    *y1 = *y0 + t1 * dy;
    *x0 = ax;
    *y0 = ay;
    return true;
}

/* A line a pixel wide, antialiased (Wu), mixed in at 'a' (0..255). */
static void line(sky_t *f, float x0, float y0, float x1, float y1, uint16_t c, uint32_t a)
{
    if (!clip(&x0, &y0, &x1, &y1)) return;
    bool steep = fabsf(y1 - y0) > fabsf(x1 - x0);
    if (steep) {
        float t = x0; x0 = y0; y0 = t;
        t = x1; x1 = y1; y1 = t;
    }
    if (x0 > x1) {
        float t = x0; x0 = x1; x1 = t;
        t = y0; y0 = y1; y1 = t;
    }
    float dx = x1 - x0, grad = dx < 0.01f ? 0 : (y1 - y0) / dx;
    int xa = (int)floorf(x0 + 0.5f), xb = (int)floorf(x1 + 0.5f);
    float y = y0 + grad * (xa + 0.5f - x0) - 0.5f;
    for (int x = xa; x <= xb; x++, y += grad) {
        int iy = (int)floorf(y);
        float fr = y - iy;
        /* the ends fade with how much of the pixel the segment covers */
        float cover = 1.0f;
        if (x == xa) cover = clampf(xa + 1 - x0, 0, 1);
        if (x == xb) cover = clampf(x1 - xb, 0, 1);
        uint32_t a0 = (uint32_t)((1 - fr) * a * cover), a1 = (uint32_t)(fr * a * cover);
        if (steep) {
            plot_mix(f, iy, x, c, a0);
            plot_mix(f, iy + 1, x, c, a1);
        } else {
            plot_mix(f, x, iy, c, a0);
            plot_mix(f, x, iy + 1, c, a1);
        }
    }
}

/* ---- text ---- */

static bool rect_free(const sky_t *f, int x0, int y0, int x1, int y1)
{
    if (x0 < 2 || y0 < 0 || x1 > W - 2 || y1 > H) return false;
    for (int i = 0; i < f->nrect; i++) {
        const int16_t *r = f->rect[i];
        if (x0 < r[2] && r[0] < x1 && y0 < r[3] && r[1] < y1) return false;
    }
    return true;
}

static void rect_add(sky_t *f, int x0, int y0, int x1, int y1)
{
    if (f->nrect < NRECT) {
        int16_t *r = f->rect[f->nrect++];
        r[0] = (int16_t)x0; r[1] = (int16_t)y0; r[2] = (int16_t)x1; r[3] = (int16_t)y1;
    }
}

/* The place of a text with a halo: the glyphs, not the halo round them. */
static void rect_text(sky_t *f, const fc_mask_t *m)
{
    if (m->a) {
        rect_add(f, m->x + 6, m->y + 6, m->x + m->w - 6, m->y + m->h - 6);
    }
}

/* The mask of a label, rendered once and kept while the face is up. */
static const fc_mask_t *mask_for(sky_t *f, const char *txt, const lv_font_t *font)
{
    for (int i = 0; i < f->nlab; i++) {
        if (f->lab[i].key == txt && f->lab[i].font == font) return &f->lab[i].m;
    }
    if (f->budget <= 0 || f->nlab >= NLABEL) {
        f->more = f->nlab < NLABEL;
        return NULL;
    }
    f->budget--;
    label_t *l = &f->lab[f->nlab++];
    memset(l, 0, sizeof(*l));
    l->key = txt;
    l->font = font;
    fc_mask_text(&l->m, f->root, txt, font, 1.0f, 0, 0, 0xFFFF, false);
#ifndef AOS_SIM_BUILTIN
    /* a short name is under 1 KB, which malloc gives from the internal RAM:
     * a hundred of them would be tens of KB of it. Moved to PSRAM. */
    size_t n = (size_t)l->m.w * l->m.h;
    if (l->m.a && n <= 1024) {
        uint8_t *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
        if (p) {
            memcpy(p, l->m.a, n);
            free(l->m.a);
            l->m.a = p;
        }
    }
#endif
    return &l->m;
}

/* Blends a mask with its top-left at (x, y). With its 'shadow' the low half
 * of the alpha is a dark halo (face_common.h). */
static void blend(sky_t *f, const fc_mask_t *m, int x, int y, uint16_t c, uint32_t fade)
{
    if (!m || !m->a) return;
    for (int j = 0; j < m->h; j++) {
        int py = y + j;
        if ((unsigned)py >= H) continue;
        const uint8_t *a = m->a + j * m->w;
        uint16_t *row = f->big + py * W;
        for (int i = 0; i < m->w; i++) {
            int px = x + i;
            uint32_t v = a[i];
            if (!v || (unsigned)px >= W) continue;
            if (m->shadow) {
                if (v < 128) {
                    row[px] = fc_mix(row[px], 0, v * 3 / 2);
                    continue;
                }
                v = (v - 128) * 2 + 1;
            }
            row[px] = fc_mix(row[px], c, (v * fade) >> 8);
        }
    }
}

/* A label beside a point: to its right (dx > 0) or centred on it (dx == 0),
 * only where it does not cover another. */
static bool label_at(sky_t *f, const char *txt, const lv_font_t *font, float x, float y,
                     int dx, uint16_t c, uint32_t fade)
{
    const fc_mask_t *m = mask_for(f, txt, font);
    if (!m || !m->a) return false;
    int w = m->w - 4, h = m->h - 4;     /* the glyphs, without the canvas' padding */
    int lx = dx ? (int)(x + dx) : (int)(x - m->w / 2);
    int ly = (int)(y - m->h / 2);
    if (!rect_free(f, lx + 2, ly + 2, lx + 2 + w, ly + 2 + h)) {
        if (!dx) return false;
        lx = (int)(x - dx - m->w);      /* the other side */
        if (!rect_free(f, lx + 2, ly + 2, lx + 2 + w, ly + 2 + h)) return false;
    }
    rect_add(f, lx, ly, lx + m->w, ly + m->h);
    blend(f, m, lx, ly, c, fade);
    return true;
}

static void text_mask(sky_t *f, fc_mask_t *m, const char *txt, const lv_font_t *font, float scale,
                      int cy, bool shadow)
{
    fc_mask_free(m);
    fc_mask_text(m, f->root, txt, font, scale, W / 2, cy, 0xFFFF, shadow);
}

/* -------------------------------------------------------------------------- */
/* The scene                                                                  */
/* -------------------------------------------------------------------------- */

/* What the Sun's height leaves: the sky's colour, the faintest star seen and
 * how much of the figures. */
static void light(const sky_t *f, uint16_t *sky, uint16_t *ground, float *lim)
{
    static const float A[] = { -18, -12, -6, 0, 10 };
    static const uint8_t S[][3] = {
        { 0, 0, 0 }, { 3, 5, 16 }, { 12, 22, 58 }, { 52, 86, 150 }, { 92, 150, 220 },
    };
    static const uint8_t G[][3] = {
        { 13, 14, 11 }, { 14, 15, 12 }, { 18, 20, 18 }, { 34, 40, 32 }, { 52, 66, 42 },
    };
    float s = f->sun_alt;
    int i = 0;
    while (i < 3 && s > A[i + 1]) i++;
    float t = (s - A[i]) / (A[i + 1] - A[i]);
    *sky = lerp_col(f, S[i], S[i + 1], t);
    *ground = lerp_col(f, G[i], G[i + 1], t);
    if (s <= -18) *lim = 6.5f;
    else if (s <= -12) *lim = 6.5f - (s + 18) / 6 * 2.0f;
    else if (s <= -6) *lim = 4.5f - (s + 12) / 6 * 2.5f;
    else if (s <= -2) *lim = 2.0f - (s + 6) / 4 * 2.5f;
    else *lim = -9;
}

static float star_r(float mag)
{
    return 0.65f + 0.62f * clampf(3.6f - mag, 0, 6);
}

static float star_in(float mag, float lim)
{
    float in = clampf(0.42f + 0.17f * (4.6f - mag), 0.36f, 1.0f);
    return in * clampf(lim - mag + 0.6f, 0, 1);
}

static void draw_lines(sky_t *f, float lim)
{
    float vis = clampf((lim - 2.5f) / 2.0f, 0, 1);
    if (!f->cfg.lines || vis <= 0) return;
    uint16_t c = f->cfg.colours == 2 ? col(f, 110, 40, 40) : col(f, 80, 115, 170);
    uint32_t a = (uint32_t)(165 * vis);
    float px = 0, py = 0, pr = 0;
    bool have = false;
    for (int i = 0; i < SKY_NLINE; i++) {
        uint16_t s = SKY_LINES[i];
        if (s == 0xFFFF) {
            have = false;
            continue;
        }
        float h[3], cc[3], x = 0, y = 0;
        cs_mul(f->m_star, f->sv[s], h);
        cs_mul(f->cam, h, cc);
        bool ok = h[2] > -0.15f && project_cam(f, cc, &x, &y);
        float r = f->srad[s] / 16.0f + 2.5f;
        if (ok && have) {
            /* short of the stars at either end */
            float dx = x - px, dy = y - py, d = sqrtf(dx * dx + dy * dy);
            if (d > pr + r + 1 && d < 300) {
                float ux = dx / d, uy = dy / d;
                line(f, px + ux * pr, py + uy * pr, x - ux * r, y - uy * r, c, a);
            }
        }
        have = ok;
        px = x;
        py = y;
        pr = r;
    }
}

static void draw_stars(sky_t *f, float lim)
{
    for (int i = 0; i < SKY_NSTARS; i++) {
        const sky_star_t *s = &SKY_STARS[i];
        float mag = s->mag / 10.0f;
        if (mag > lim + 0.6f) break;            /* brightest first */
        float h[3], c[3], x, y;
        cs_mul(f->m_star, f->sv[i], h);
        if (h[2] < -0.02f) continue;
        cs_mul(f->cam, h, c);
        if (!project_cam(f, c, &x, &y) || x < -8 || y < -8 || x > W + 8 || y > H + 8) continue;
        float r = star_r(mag), in = star_in(mag, lim);
        uint16_t sc = star_col(f, s->bv);
        if (mag < 1.0f) glow(f, x, y, r * 3.2f, 0.16f * in * (1.0f - mag * 0.3f), sc);
        star_dot(f, x, y, r, in, sc);
    }
}

static const char *const PLANET_NAMES[CS_NPLANETS] = {
    N_("Mercurio"), N_("Venus"), N_("Marte"), N_("Júpiter"), N_("Saturno"),
};

static uint16_t planet_col(const sky_t *f, int k)
{
    static const uint8_t C[CS_NPLANETS][3] = {
        { 215, 205, 190 }, { 255, 250, 225 }, { 255, 135, 85 }, { 250, 228, 195 }, { 240, 215, 150 },
    };
    return col(f, C[k][0], C[k][1], C[k][2]);
}

static void draw_planets(sky_t *f, float lim)
{
    if (!f->cfg.planets) return;
    for (int k = 0; k < CS_NPLANETS; k++) {
        float mag = f->pl_mag[k], x, y;
        if (mag > lim + 1.5f || f->pl[k][2] < -0.02f || !project(f, f->pl[k], &x, &y)) continue;
        if (x < -10 || y < -10 || x > W + 10 || y > H + 10) continue;
        uint16_t c = planet_col(f, k);
        float r = clampf(1.5f + 0.35f * (1.0f - mag), 1.5f, 3.4f);
        float in = clampf(lim - mag + 1.5f, 0, 1);
        glow(f, x, y, r * 3.5f, 0.22f * in, c);
        star_dot(f, x, y, r, in, c);
        if (k == CS_SATURN) {
            /* the rings, a hint */
            line(f, x - r * 2.2f, y + r * 0.5f, x + r * 2.2f, y - r * 0.5f, c, (uint32_t)(150 * in));
        }
    }
}

/* The Moon: a sphere lit from where the Sun is. Its edge towards the Sun is
 * found on the screen by projecting a point a little way from it towards the
 * Sun; the phase angle is 180 - the elongation. */
static void draw_moon(sky_t *f, float *mx, float *my, float *mr)
{
    *mr = 0;
    float x, y;
    if (f->moon[2] < -0.03f || !project(f, f->moon, &x, &y)) return;
    float R = f->cfg.wide ? 8.0f : 11.0f;
    if (x < -R || y < -R || x > W + R || y > H + R) return;
    /* towards the Sun, along the sky */
    float d = f->moon[0] * f->sun[0] + f->moon[1] * f->sun[1] + f->moon[2] * f->sun[2];
    float t[3], nx = 0, ny = -1;
    for (int i = 0; i < 3; i++) t[i] = f->sun[i] - d * f->moon[i];
    float tn = sqrtf(t[0] * t[0] + t[1] * t[1] + t[2] * t[2]);
    if (tn > 1e-4f) {
        float p[3], x2, y2;
        for (int i = 0; i < 3; i++) p[i] = f->moon[i] + 0.01f * t[i] / tn;
        if (project(f, p, &x2, &y2)) {
            float dx = x2 - x, dy = y2 - y, n = sqrtf(dx * dx + dy * dy);
            if (n > 1e-4f) {
                nx = dx / n;
                ny = dy / n;
            }
        }
    }
    float i_ang = (180.0f - f->moon_elong) * LA_RAD;
    float sx = sinf(i_ang) * nx, sy = sinf(i_ang) * ny, sz = cosf(i_ang);
    uint16_t lit = col(f, 236, 232, 214), dark = col(f, 30, 31, 38);
    glow(f, x, y, R * 2.6f, 0.10f * (1 + sz) * 0.5f + 0.02f, lit);
    for (int py = (int)(y - R - 1); py <= (int)(y + R + 1); py++) {
        if ((unsigned)py >= H) continue;
        float v = (py + 0.5f - y) / R;
        for (int px = (int)(x - R - 1); px <= (int)(x + R + 1); px++) {
            if ((unsigned)px >= W) continue;
            float u = (px + 0.5f - x) / R;
            float rr = u * u + v * v;
            float cov = clampf((1.0f - sqrtf(rr)) * R + 0.5f, 0, 1);
            if (cov <= 0) continue;
            float w = sqrtf(clampf(1 - rr, 0, 1));
            float l = u * sx + v * sy + w * sz;
            float shade = clampf(l * 5.0f + 0.5f, 0, 1);
            /* the maria, a hint: two darker patches */
            float mare = 1.0f - 0.18f * clampf(1.0f - ((u + 0.25f) * (u + 0.25f) + (v + 0.2f) * (v + 0.2f)) * 9, 0, 1)
                              - 0.14f * clampf(1.0f - ((u - 0.3f) * (u - 0.3f) + (v - 0.15f) * (v - 0.15f)) * 12, 0, 1);
            uint16_t c = fc_mix(dark, fc_scale(lit, (uint32_t)(255 * (0.78f + 0.22f * w) * mare)),
                                (uint32_t)(shade * 255));
            plot_mix(f, px, py, c, (uint32_t)(cov * 255));
        }
    }
    *mx = x;
    *my = y;
    *mr = R;
}

static bool draw_sun(sky_t *f, float *sx, float *sy)
{
    float x, y;
    if (f->sun[2] < -0.03f || !project(f, f->sun, &x, &y)) return false;
    if (x < -60 || y < -60 || x > W + 60 || y > H + 60) return false;
    uint16_t c = col(f, 255, 238, 190);
    glow(f, x, y, 60, 0.35f, c);
    glow(f, x, y, 22, 0.5f, c);
    star_dot(f, x, y, 9.0f, 1.0f, col(f, 255, 250, 225));
    *sx = x;
    *sy = y;
    return true;
}

/* The ground: below the horizon. The horizon is a circle on the screen (or a
 * line): a pixel (x', y') goes back to the sky as (4x', 4y', 4 - r^2) / (4 + r^2)
 * in the camera's axes, which is under the horizon when its 'up' is < 0, a
 * quadratic in x' on each row. */
static void draw_ground(sky_t *f, uint16_t gc)
{
    float ur = f->cam[0][2], ut = f->cam[1][2], ul = f->cam[2][2];
    float inv = 1.0f / f->fscale;
    float A = -ul, B = 4 * ur;
    for (int y = 0; y < H; y++) {
        float yp = (CY - (y + 0.5f)) * inv;
        float C = 4 * ut * yp + ul * (4 - yp * yp);
        float a0, a1;           /* the span, in x', where it is ground */
        bool two = false;
        float b0 = 0, b1 = 0;
        if (fabsf(A) < 1e-5f) {
            if (fabsf(B) < 1e-6f) {
                if (C >= 0) continue;
                a0 = -1e9f; a1 = 1e9f;
            } else if (B > 0) {
                a0 = -1e9f; a1 = -C / B;
            } else {
                a0 = -C / B; a1 = 1e9f;
            }
        } else {
            float disc = B * B - 4 * A * C;
            if (disc < 0) {
                if (A > 0) continue;
                a0 = -1e9f; a1 = 1e9f;
            } else {
                float sq = sqrtf(disc);
                float r1 = (-B - sq) / (2 * A), r2 = (-B + sq) / (2 * A);
                if (r1 > r2) { float t = r1; r1 = r2; r2 = t; }
                if (A > 0) {
                    a0 = r1; a1 = r2;
                } else {
                    a0 = -1e9f; a1 = r1;
                    two = true; b0 = r2; b1 = 1e9f;
                }
            }
        }
        for (int pass = 0; pass < (two ? 2 : 1); pass++) {
            float s0 = pass ? b0 : a0, s1 = pass ? b1 : a1;
            float x0f = CX + s0 * f->fscale, x1f = CX + s1 * f->fscale;
            int x0 = x0f < 0 ? 0 : x0f > W ? W : (int)(x0f + 0.5f);
            int x1 = x1f < 0 ? 0 : x1f > W ? W : (int)(x1f + 0.5f);
            uint16_t *row = f->big + y * W;
            for (int x = x0; x < x1; x++) row[x] = gc;
        }
    }
}

static void draw_horizon(sky_t *f, uint16_t hc)
{
    float px = 0, py = 0;
    bool have = false;
    for (int az = 0; az <= 360; az += 3) {
        float h[3] = { la_sin((float)az), la_cos((float)az), 0 }, x, y;
        bool ok = project(f, h, &x, &y);
        if (ok && have && fabsf(x - px) + fabsf(y - py) < 400) {
            line(f, px, py, x, y, hc, 200);
        }
        have = ok;
        px = x;
        py = y;
    }
}

static const char *const COMPASS[8] = {
    N_("N"), N_("NE"), N_("E"), N_("SE"), N_("S"), N_("SO"), N_("O"), N_("NO"),
};

static void draw_cardinals(sky_t *f, uint16_t c)
{
    for (int i = 0; i < 8; i++) {
        float az = i * 45.0f;
        float h[3] = { la_sin(az) * 0.9986f, la_cos(az) * 0.9986f, -0.0523f }, q[3], x, y;   /* 3 degrees down */
        cs_mul(f->cam, h, q);
        if (q[2] < 0 || !project_cam(f, q, &x, &y)) continue;
        if (x < 10 || y < 10 || x > W - 10 || y > H - 10) continue;
        label_at(f, _(COMPASS[i]), i % 2 ? aos_font_small : aos_font_body, x, y, 0, c,
                 i % 2 ? 170 : 256);
    }
}

static void draw_labels(sky_t *f, float lim, float mx, float my, float mr, bool sun, float sx, float sy)
{
    /* first the bodies, then the bright stars, then the constellations */
    if (mr > 0) {
        label_at(f, _("Luna"), aos_font_small, mx, my, (int)mr + 5, col(f, 200, 200, 190), 230);
    }
    if (sun) {
        label_at(f, _("Sol"), aos_font_small, sx, sy, 16, col(f, 255, 240, 200), 256);
    }
    if (f->cfg.planets) {
        for (int k = 0; k < CS_NPLANETS; k++) {
            float x, y;
            if (f->pl_mag[k] > lim + 1.5f || f->pl[k][2] < 0 || !project(f, f->pl[k], &x, &y)) continue;
            label_at(f, _(PLANET_NAMES[k]), aos_font_small, x, y, 7, planet_col(f, k), 220);
        }
    }
    if (f->cfg.stars && lim > 0.5f) {
        for (int i = 0; i < SKY_NNAMED; i++) {
            int s = SKY_NAMED[i].idx;
            float mag = SKY_STARS[s].mag / 10.0f, h[3], x, y;
            if (mag > lim) continue;
            cs_mul(f->m_star, f->sv[s], h);
            if (h[2] < 0.01f || !project(f, h, &x, &y)) continue;
            label_at(f, _(SKY_NAMED[i].name), aos_font_small, x, y, (int)star_r(mag) + 5,
                     col(f, 150, 150, 156), 220);
        }
    }
    if (f->cfg.names && lim > 3.0f) {
        uint16_t c = f->cfg.colours == 2 ? col(f, 120, 45, 45) : col(f, 78, 104, 150);
        uint32_t fade = (uint32_t)(256 * clampf((lim - 3.0f) / 1.5f, 0, 1));
        for (int rank = 1; rank <= 3; rank++) {
            for (int i = 0; i < SKY_NCON; i++) {
                const sky_con_t *k = &SKY_CONS[i];
                if (k->rank != rank) continue;
                float v[3], h[3], x, y;
                cs_vec(k->ra * (360.0f / 65536.0f), k->dec * (90.0f / 32767.0f), v);
                cs_mul(f->m_star, v, h);
                if (h[2] < 0.03f || !project(f, h, &x, &y)) continue;
                if (x < 0 || y < 0 || x > W || y > H) continue;
                label_at(f, _(k->name), aos_font_small, x, y, 0, c, fade);
            }
        }
    }
}

/* The view's direction under it all: "S 40°", or the zenith. */
static void info_text(const sky_t *f, char *out, size_t n)
{
    const float *L = f->cam[2];
    float alt = asinf(clampf(L[2], -1, 1)) * LA_DEG;
    if (alt > 80) {
        snprintf(out, n, "%s", _("Cenit"));
        return;
    }
    float az = la_norm(atan2f(L[0], L[1]) * LA_DEG);
    int i = (int)((az + 22.5f) / 45.0f) & 7;
    int a5 = (int)((alt + (alt < 0 ? -2.5f : 2.5f)) / 5) * 5;
    snprintf(out, n, "%s  %d\xB0", _(COMPASS[i]), a5);
}

static void texts(sky_t *f, bool force)
{
    struct tm now;
    now_local(f, &now);
    char hhmm[8], date[24], info[32];
    snprintf(hhmm, sizeof(hhmm), "%02d:%02d", now.tm_hour, now.tm_min);
    snprintf(date, sizeof(date), "%s %d", aos_day_name(now.tm_wday), now.tm_mday);
    info[0] = '\0';
    if (!f->aod && f->place) info_text(f, info, sizeof(info));
    if (force || strcmp(hhmm, f->s_time) != 0) {
        snprintf(f->s_time, sizeof(f->s_time), "%s", hhmm);
        text_mask(f, &f->t_time, hhmm, aos_font_huge, 1.0f, TIME_Y, true);
    }
    if (force || strcmp(date, f->s_date) != 0) {
        snprintf(f->s_date, sizeof(f->s_date), "%s", date);
        text_mask(f, &f->t_date, date, aos_font_small, 1.0f, DATE_Y, true);
    }
    if (force || strcmp(info, f->s_info) != 0) {
        snprintf(f->s_info, sizeof(f->s_info), "%s", info);
        text_mask(f, &f->t_info, info, aos_font_small, 1.0f, INFO_Y, true);
    }
}

/* Sends the whole buffer: to the panel when nothing is over the face,
 * through LVGL otherwise. */
static void present(sky_t *f)
{
    if (f->strip[0] && aos_watchface_can_blit()) {
        int y = 0;
        for (; y < H; y += STRIP) {
            int rows = LV_MIN(STRIP, H - y);
            uint16_t *buf = f->strip[f->flip ^= 1];
            const uint16_t *src = f->big + y * W;
            for (int i = 0; i < rows * W; i++) {
                uint16_t v = src[i];
                buf[i] = (uint16_t)((v >> 8) | (v << 8));
            }
            if (!aos_hal_display_blit(0, y, W, rows, buf)) {
                break;
            }
        }
        if (y >= H) return;
    }
    lv_obj_invalidate(f->canvas);
}

static void render_aod(sky_t *f)
{
    fill(f, 0);
    if (f->place) {
        /* the brightest stars of the last view, faint */
        uint16_t c = fc_rgb(70, 70, 76);
        for (int i = 0; i < SKY_NSTARS && SKY_STARS[i].mag <= 15; i++) {
            float h[3], x, y;
            cs_mul(f->m_star, f->sv[i], h);
            if (h[2] < 0.02f || !project(f, h, &x, &y)) continue;
            plot_mix(f, (int)x, (int)y, c, 255);
        }
    }
    uint16_t tc = fc_rgb(150, 150, 155), dc = fc_rgb(100, 100, 104);
    blend(f, &f->t_time, f->t_time.x, f->t_time.y, tc, 256);
    blend(f, &f->t_date, f->t_date.x, f->t_date.y, dc, 256);
}

static void render(sky_t *f)
{
    f->budget = MASKS_A_FRAME;
    f->more = false;
    texts(f, false);
    if (f->aod) {
        render_aod(f);
        present(f);
        return;
    }
    if (!f->place) {
        fill(f, 0);
        if (!f->t_msg.a) {
            text_mask(f, &f->t_msg, _("Elegí tu ciudad en Clima"), aos_font_body, 1.0f, H / 2, false);
        }
        blend(f, &f->t_msg, f->t_msg.x, f->t_msg.y, fc_rgb(200, 200, 205), 256);
        blend(f, &f->t_time, f->t_time.x, f->t_time.y, fc_rgb(235, 235, 240), 256);
        blend(f, &f->t_date, f->t_date.x, f->t_date.y, fc_rgb(150, 150, 158), 256);
        present(f);
        return;
    }
    uint16_t sky, ground;
    float lim;
    light(f, &sky, &ground, &lim);
    fill(f, sky);
    f->nrect = 0;
    /* the text's places are taken */
    rect_text(f, &f->t_time);
    rect_text(f, &f->t_date);
    rect_text(f, &f->t_info);

    draw_lines(f, lim);
    draw_stars(f, lim);
    draw_planets(f, lim);
    float mx = 0, my = 0, mr = 0, sx = 0, sy = 0;
    draw_moon(f, &mx, &my, &mr);
    bool sun = draw_sun(f, &sx, &sy);
    draw_ground(f, ground);
    uint16_t hc = f->cfg.colours == 2 ? col(f, 120, 40, 30) : col(f, 85, 100, 90);
    draw_horizon(f, hc);
    draw_cardinals(f, f->cfg.colours == 2 ? col(f, 180, 60, 50) : col(f, 200, 190, 150));
    draw_labels(f, lim, mx, my, mr, sun, sx, sy);

    uint16_t tc = col(f, 238, 238, 242), dc = col(f, 160, 162, 170);
    blend(f, &f->t_time, f->t_time.x, f->t_time.y, tc, 256);
    blend(f, &f->t_date, f->t_date.x, f->t_date.y, dc, 256);
    blend(f, &f->t_info, f->t_info.x, f->t_info.y, dc, 256);
    present(f);

    memcpy(f->drawn[0], f->cam[1], sizeof(f->drawn[0]));
    memcpy(f->drawn[1], f->cam[2], sizeof(f->drawn[1]));
    /* names not rendered yet (a budget a frame) come on the next */
    f->dirty = f->more;
}

/* -------------------------------------------------------------------------- */
/* The face                                                                   */
/* -------------------------------------------------------------------------- */

static void frame(void *ctx, uint32_t dt_ms)
{
    (void)dt_ms;
    sky_t *f = ctx;
    if (!f || f->aod) {
        return;
    }
    bool moved = f->place && view_update(f);
    if (moved || f->dirty) {
        render(f);
    }
}

static void free_labels(sky_t *f)
{
    for (int i = 0; i < f->nlab; i++) fc_mask_free(&f->lab[i].m);
    f->nlab = 0;
}

static void *create(lv_obj_t *root)
{
    sky_t *f = lv_malloc_zeroed(sizeof(sky_t));
    if (!f) {
        return NULL;
    }
    f->root = root;
    f->big = malloc(W * H * sizeof(uint16_t));              /* PSRAM, 330 KB */
    /* the stars' vectors and radii in one block, 11 KB: PSRAM */
    f->sv = malloc(SKY_NSTARS * (sizeof(f->sv[0]) + 1));
    if (!f->big || !f->sv) {
        free(f->big);
        free(f->sv);
        lv_free(f);
        return NULL;
    }
#ifndef AOS_SIM_BUILTIN
    /* the two strips the rows go to the panel in, PSRAM too (face_common.h) */
    for (int i = 0; i < 2; i++) {
        f->strip[i] = heap_caps_malloc(W * STRIP * sizeof(uint16_t), MALLOC_CAP_SPIRAM);
    }
    if (!f->strip[0] || !f->strip[1]) {
        heap_caps_free(f->strip[0]);
        heap_caps_free(f->strip[1]);
        f->strip[0] = f->strip[1] = NULL;
    }
#endif
    f->srad = (uint8_t *)(f->sv + SKY_NSTARS);
    for (int i = 0; i < SKY_NSTARS; i++) {
        cs_vec(SKY_STARS[i].ra * (360.0f / 65536.0f), SKY_STARS[i].dec * (90.0f / 32767.0f), f->sv[i]);
        f->srad[i] = (uint8_t)(star_r(SKY_STARS[i].mag / 10.0f) * 16);
    }
    cfg_load(f);
    f->cfg_ms = now_ms();
#ifdef AOS_SIM_BUILTIN
    const char *when = getenv("CIELO_FECHA");
    struct tm d = { 0 };
    if (when && sscanf(when, "%d-%d-%d %d:%d", &d.tm_year, &d.tm_mon, &d.tm_mday, &d.tm_hour,
                       &d.tm_min) == 5) {
        d.tm_year -= 1900;
        d.tm_mon -= 1;
        d.tm_isdst = -1;
        f->shift = (int32_t)(mktime(&d) - time(NULL));
    }
#endif
    place_load(f);
    heading_load(f);
    f->pitch = 45;
    const char *vista = getenv("CIELO_VISTA");
    if (vista && sscanf(vista, "%f,%f", &f->pitch, &f->turn) >= 1) {
        f->fixed = true;
    }
    if (f->place) {
        astro(f);
        view_update(f);
    }

    f->canvas = lv_canvas_create(root);
    lv_canvas_set_buffer(f->canvas, f->big, W, H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(f->canvas, 0, 0);
    lv_obj_remove_flag(f->canvas, LV_OBJ_FLAG_CLICKABLE);
    texts(f, true);
    render(f);
    return f;
}

static void refresh(void *ctx, const struct tm *now)
{
    (void)now;
    sky_t *f = ctx;
    if (!f) {
        return;
    }
    bool redraw = false;
    if (!f->aod && now_ms() - f->cfg_ms > CFG_EVERY) {
        f->cfg_ms = now_ms();
        if (cfg_load(f)) {
            free_labels(f);         /* the names' colours or the field changed */
            redraw = true;
        }
    }
    int32_t min = (int32_t)now_unix(f) / 60;
    if (min != f->astro_min) {
        if (f->place) {
            astro(f);
        } else {
            f->astro_min = min;
        }
        redraw = true;
    }
    if (redraw) {
        render(f);
    }
}

static void set_aod(void *ctx, bool aod)
{
    sky_t *f = ctx;
    if (!f || f->aod == aod) {
        return;
    }
    f->aod = aod;
    if (!aod) {
        f->cfg_ms = now_ms();
        if (cfg_load(f)) free_labels(f);
        place_load(f);
        if (f->place) {
            astro(f);
            f->g.primed = false;    /* the wrist moved while it was dark */
            view_update(f);
        }
    }
    texts(f, true);
    render(f);
}

/* A tap on the left or the right half turns the way you face 45 degrees. */
static bool touch(void *ctx, aos_face_touch_t what, int x, int y)
{
    (void)y;
    sky_t *f = ctx;
    if (!f || what != AOS_FACE_TOUCH_TAP || f->aod || !f->place) {
        return false;                    /* the long press opens the picker */
    }
    f->heading = la_norm(f->heading + (x < W / 2 ? -45.0f : 45.0f));
    f->heading_auto = false;
    aos_hal_pref_set_i32(PREF_RUMBO, (int32_t)(f->heading + 0.5f) % 360);
    view_update(f);
    render(f);
    return true;
}

static void destroy(void *ctx)
{
    sky_t *f = ctx;
    if (!f) {
        return;
    }
    free_labels(f);
    fc_mask_free(&f->t_time);
    fc_mask_free(&f->t_date);
    fc_mask_free(&f->t_info);
    fc_mask_free(&f->t_msg);
#ifndef AOS_SIM_BUILTIN
    if (f->strip[0]) {
        /* the last strip may still be on its way to the panel */
        uint32_t t0 = now_ms();
        while (now_ms() - t0 < 3) {
        }
        heap_caps_free(f->strip[0]);
        heap_caps_free(f->strip[1]);
    }
#endif
    /* the canvas goes with the root; its buffer is ours */
    free(f->big);
    free(f->sv);
    lv_free(f);
}

static bool cielo_get(aos_watchface_t *face)
{
    face->id       = FACE_ID;
    face->name     = N_("Cielo de hoy");
    face->create   = create;
    face->refresh  = refresh;
    face->set_aod  = set_aod;
    face->destroy  = destroy;
    face->flags    = AOS_FACE_FLAG_TOUCH;
    face->touch    = touch;
    face->frame    = frame;
    face->frame_ms = FRAME_MS;
    return true;
}

AOS_FACE_ENTRY(cielo_get);
