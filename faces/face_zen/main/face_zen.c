/*
 * AmoledOS - Jardín zen: a karesansui round the time.
 *
 * Raked sand with a few stones, the rings of the rake round each stone and
 * round the time, straight lines (or waves, circles, a chequerboard) across
 * the rest. Dragging a finger rakes new furrows into the sand, four tines
 * wide, and they fade by themselves over the hours until the sand is raked
 * clean again.
 *
 * The sand is a height field lit by a grazing light from the upper left:
 *
 *   - the pattern's heights, at the screen's resolution, are made once
 *     (create, a change of settings) into 'hb', with the grain and a slow
 *     undulation folded in, so the light picks out every grain;
 *   - the finger's furrows are a distance field at half resolution: per
 *     cell, which stroke is nearest (the newest wins) and how far; the
 *     furrows' profile across the rake is a table by that distance, and each
 *     stroke has a weight that falls as it ages;
 *   - a pixel is the base height blended toward the furrow's by that weight,
 *     shaded by its slope through a 256-colour table of the sand's colour,
 *     with the stones' sprites and the text over it.
 *
 * Drawing costs only what the finger touches: a segment marks the cells
 * round it, frame() makes those pixels again into the canvas' own buffer and
 * shows their rows. Still, nothing is drawn. The fading is not animated: the
 * weights are quantized to 32 levels and looked at every 30 s, and a stroke
 * is drawn again only when its level drops (every ~11 minutes for the
 * default six hours).
 *
 * The touch: the face takes PRESS, MOVE, RELEASE and, while raking, LONG.
 * A stroke is held back for its first 120 ms: a quick flick in that time is
 * still the system's (up the launcher, down the control centre) and draws
 * nothing. After it the stroke is the face's: the system's swipes are held
 * off (aos_ui_block_gestures) until the finger lifts, so a long furrow can
 * go fast and anywhere. A finger held still is the long press, and the
 * picker opens; so does the double tap.
 *
 * The strokes are kept in face_zen.surcos beside the face in the flash
 * (a few KB: the NVS is 24 KB for everyone), written a couple of seconds
 * after the finger lifts, so they come back after an app, a restart or a day.
 *
 * Settings: face_zen.cfg beside the face, key=value lines written by its
 * page in the portal: arena, patron, piedras, borrado, fecha, rastrillar.
 *
 * Dimmed: black, the time and the date in grey.
 *
 * ZEN_DEMO=1 in the simulator draws three strokes of different ages, for the
 * screenshots. getenv() always answers NULL on the board.
 */
#include "aos_watchface.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_hal.h"
#include "aos_ui.h"
#include "../../common/face_common.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define FACE_ID     "face.zen"
#define CFG_FILE    "face_zen.cfg"
#define SURCOS_FILE "face_zen.surcos"
#define STEP_MS     33
#define W           FC_W
#define H           FC_H
#define HW          (W / 2)
#define HH          (H / 2)

/* the rake */
#define S_BASE      9.0f            /* px between the lines of the pattern */
#define A_BASE      30.0f           /* their height */
#define TINES       4
#define S_FING      8.0f            /* px between the finger rake's tines */
#define A_FING      36.0f
#define R_FING      ((TINES / 2) * S_FING)      /* 16: half the rake's width */
#define R_OUT       (R_FING + 6.0f)             /* and the sand it pushes aside */
#define KS          22              /* slope to light, x16 */

/* the strokes */
#define MAX_STROKES 40
#define MAX_PTS     160
#define PT_STEP     5               /* px between kept points */
#define ARM_MS      120             /* a stroke is the face's after this */
#define ARM_PX      6               /* ... and once it moved this far */
#define LEVELS      32              /* the fading, quantized */
#define FADE_CHECK  30000
#define SAVE_DELAY  2500

#define MAX_STONES  5
#define TIME_Y      196
#define TIME_SCALE  1.55f

typedef enum { SAND_LIGHT, SAND_GREY, SAND_DARK } sand_t;
typedef enum { PAT_LINES, PAT_WAVES, PAT_CIRCLES, PAT_SQUARES } pattern_t;

typedef struct {
    int16_t x, y;
    uint8_t size;                   /* 1..3 */
} stone_cfg_t;

typedef struct {
    sand_t      sand;
    pattern_t   pattern;
    uint8_t     n_stones;
    stone_cfg_t stone[MAX_STONES];
    uint8_t     hours;              /* to fade */
    bool        date;
    int32_t     rake;               /* "rake it clean": a counter from the page */
} cfg_t;

typedef struct {
    /* where */
    float    cx, cy, r0;
    float    a[4], ph[4];           /* harmonics 2..5 of the outline */
    float    zone;                  /* the rings round it reach this far */
    /* the sprite: the stone and its shadow on the sand */
    int16_t  bx, by, bw, bh;
    uint16_t *col;
    uint8_t  *a8;                   /* the stone's coverage */
    uint8_t  *sh;                   /* its shadow, 0..255 */
} stone_t;

typedef struct {
    uint32_t  t;                    /* epoch seconds; 0 = a free slot */
    uint16_t  n;
    uint8_t   level;                /* LEVELS = fresh, 0 = gone */
    int16_t   x0, y0, x1, y1;       /* what it covers, full resolution */
    uint16_t *pt;                   /* x, y pairs */
} stroke_t;

typedef struct {
    uint8_t *a;                     /* the glyphs */
    uint8_t *sh;                    /* their shadow, blurred */
    int16_t  x, y, w, h;            /* the glyphs' box */
    int16_t  sx, sy, sw, shh;       /* the shadow's box */
} tmask_t;

typedef struct {
    lv_obj_t   *root;
    lv_obj_t   *canvas;
    uint16_t   *big;                /* the canvas, 368x448 */
    uint16_t   *strip[2];
    uint8_t     flip;
    bool        no_blit;
    bool        aod;

    cfg_t       cfg;
    char        cfg_sig[512];
    uint32_t    cfg_ms, fade_ms;

    int8_t     *hb;                 /* the pattern's heights, W x H */
    uint8_t    *gidx;               /* the furrows: stroke slot + 1, HW x HH */
    uint8_t    *gd;                 /* and the distance to it, 1/8 px */
    int8_t      gh[256];            /* the furrow's height by distance */
    uint8_t     gc[256];            /* and how much of the sand it takes */
    uint16_t    fw[MAX_STROKES + 1];/* each stroke's weight, 0..256 */
    uint16_t    lut[256];           /* the sand's colour by its light */
    uint16_t    tcol;               /* the text's */
    int         ksh;                /* how dark the text's shadow is */

    stone_t     stone[MAX_STONES];
    int         n_stones;
    /* the island round the time: a stadium */
    float       icx, icy, ihx, ihy, izone;

    stroke_t    st[MAX_STROKES];
    uint16_t   *pts;                /* MAX_STROKES * MAX_PTS * 2 */
    int32_t     rake_done;
    bool        save_due;
    uint32_t    save_at;

    /* the stroke under the finger */
    bool        down, armed, blocked;
    int         cur;                /* its slot, -1 before it is armed */
    uint32_t    down_ms, touch_ms;
    int16_t     px0, py0, lx, ly;   /* where it started, the last point kept */
    int16_t     moved;
    uint16_t    pend[2 * 48];       /* points before it is armed */
    int         n_pend;

    /* what to draw again */
    int16_t     dx0, dy0, dx1, dy1;

    tmask_t     tm[2];              /* the time, the date */
    char        last_hhmm[8];
    char        last_date[24];

    int16_t     hr[3][W];           /* three rows of heights */
    int16_t     irow[W];
#ifdef AOS_SIM_BUILTIN
    const char *demo;
#endif
} zen_t;

/* -------------------------------------------------------------------------- */
/* Small things                                                               */
/* -------------------------------------------------------------------------- */

static inline uint32_t up_ms(void)
{
    return (uint32_t)aos_hal_uptime_ms();
}

static inline uint32_t hash2(int x, int y)
{
    uint32_t h = (uint32_t)x * 0x8DA6B343u ^ (uint32_t)y * 0xD8163841u;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    return h;
}

static inline float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static inline float smooth(float e0, float e1, float x)
{
    float t = clampf((x - e0) / (e1 - e0), 0, 1);
    return t * t * (3 - 2 * t);
}

static inline float smin(float a, float b, float k)
{
    float h = k - fabsf(a - b);
    if (h <= 0) {
        return a < b ? a : b;
    }
    h /= k;
    return (a < b ? a : b) - h * h * k * 0.25f;
}

static uint32_t now_s(void)
{
    return (uint32_t)time(NULL);
}

static void dirty(zen_t *z, int x0, int y0, int x1, int y1)
{
    if (x0 < z->dx0) z->dx0 = (int16_t)LV_MAX(0, x0);
    if (y0 < z->dy0) z->dy0 = (int16_t)LV_MAX(0, y0);
    if (x1 > z->dx1) z->dx1 = (int16_t)LV_MIN(W, x1);
    if (y1 > z->dy1) z->dy1 = (int16_t)LV_MIN(H, y1);
}

static void dirty_all(zen_t *z)
{
    dirty(z, 0, 0, W, H);
}

/* -------------------------------------------------------------------------- */
/* Settings                                                                   */
/* -------------------------------------------------------------------------- */

static void file_path(char *out, size_t n, const char *name)
{
    for (int i = 0; i < aos_watchface_count(); i++) {
        const aos_watchface_t *f = aos_watchface_at(i);
        const char *path = aos_watchface_path(i);
        if (f && path && strcmp(f->id, FACE_ID) == 0) {
            const char *slash = strrchr(path, '/');
            if (slash) {
                snprintf(out, n, "%.*s/%s", (int)(slash - path), path, name);
                return;
            }
        }
    }
    snprintf(out, n, "%s/%s", aos_hal_path_data(), name);
}

static void cfg_defaults(cfg_t *c)
{
    memset(c, 0, sizeof(*c));
    c->sand = SAND_LIGHT;
    c->pattern = PAT_LINES;
    /* one large stone up on the left, a pair down on the right: the
     * asymmetry of the old gardens */
    c->n_stones = 3;
    c->stone[0] = (stone_cfg_t){ 74, 78, 3 };
    c->stone[1] = (stone_cfg_t){ 286, 352, 2 };
    c->stone[2] = (stone_cfg_t){ 330, 398, 1 };
    c->hours = 6;
    c->date = true;
}

static void parse_stones(cfg_t *c, const char *v)
{
    c->n_stones = 0;
    while (*v && c->n_stones < MAX_STONES) {
        int x, y, s;
        if (sscanf(v, "%d,%d,%d", &x, &y, &s) == 3) {
            stone_cfg_t *st = &c->stone[c->n_stones++];
            st->x = (int16_t)LV_CLAMP(0, x, W - 1);
            st->y = (int16_t)LV_CLAMP(0, y, H - 1);
            st->size = (uint8_t)LV_CLAMP(1, s, 3);
        }
        const char *semi = strchr(v, ';');
        if (!semi) {
            break;
        }
        v = semi + 1;
    }
}

/* Returns whether the file differs from the one read last time. */
static bool cfg_load(zen_t *z)
{
    char path[128], txt[512];
    file_path(path, sizeof(path), CFG_FILE);
    txt[0] = '\0';
    FILE *f = fopen(path, "r");
    if (f) {
        size_t got = fread(txt, 1, sizeof(txt) - 1, f);
        fclose(f);
        txt[got] = '\0';
    }
    if (z->cfg_sig[0] && strcmp(txt, z->cfg_sig) == 0) {
        return false;
    }
    snprintf(z->cfg_sig, sizeof(z->cfg_sig), "%s", txt[0] ? txt : "-");

    cfg_t *c = &z->cfg;
    cfg_defaults(c);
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
            if (strcmp(k, "arena") == 0) {
                c->sand = strcmp(v, "oscura") == 0 ? SAND_DARK
                        : strcmp(v, "gris") == 0   ? SAND_GREY : SAND_LIGHT;
            } else if (strcmp(k, "patron") == 0) {
                c->pattern = strcmp(v, "ondas") == 0    ? PAT_WAVES
                           : strcmp(v, "circulos") == 0 ? PAT_CIRCLES
                           : strcmp(v, "cuadros") == 0  ? PAT_SQUARES : PAT_LINES;
            } else if (strcmp(k, "piedras") == 0) {
                parse_stones(c, v);
            } else if (strcmp(k, "borrado") == 0) {
                int h = atoi(v);
                c->hours = (uint8_t)(h == 1 || h == 3 || h == 12 || h == 24 ? h : 6);
            } else if (strcmp(k, "fecha") == 0) {
                c->date = atoi(v) != 0;
            } else if (strcmp(k, "rastrillar") == 0) {
                c->rake = atoi(v);
            }
        }
        line = next;
    }
    return true;
}

/* -------------------------------------------------------------------------- */
/* The sand's colours                                                         */
/* -------------------------------------------------------------------------- */

typedef struct {
    uint32_t shadow, mid, light, text;
    int      ksh;
} sand_look_t;

static const sand_look_t SAND[3] = {
    [SAND_LIGHT] = { 0x4E4840, 0xCBC3B3, 0xFFFBF2, 0x34312C, 70 },
    [SAND_GREY]  = { 0x262626, 0x8A8884, 0xE2DFD8, 0xF6F3EC, 60 },
    [SAND_DARK]  = { 0x060504, 0x3A3631, 0x968F84, 0xECE5D6, 40 },
};

/* RGB565 rounded, not truncated: fc_rgb() drops the low bits, and with red
 * and blue losing three and green two, a dark warm grey came out green. */
static uint16_t rgb565(float r, float g, float b)
{
    int r5 = (int)(r / 255.0f * 31 + 0.5f), g6 = (int)(g / 255.0f * 63 + 0.5f);
    int b5 = (int)(b / 255.0f * 31 + 0.5f);
    r5 = LV_CLAMP(0, r5, 31); g6 = LV_CLAMP(0, g6, 63); b5 = LV_CLAMP(0, b5, 31);
    return (uint16_t)((r5 << 11) | (g6 << 5) | b5);
}

static void make_lut(zen_t *z)
{
    const sand_look_t *s = &SAND[z->cfg.sand];
    float c[3][3];
    const uint32_t hex[3] = { s->shadow, s->mid, s->light };
    for (int i = 0; i < 3; i++) {
        c[i][0] = (float)((hex[i] >> 16) & 255);
        c[i][1] = (float)((hex[i] >> 8) & 255);
        c[i][2] = (float)(hex[i] & 255);
    }
    for (int i = 0; i < 256; i++) {
        const float *a = c[1], *b;
        float t;
        if (i < 128) {
            /* into the furrow's shade: steeper near the bottom, the light
             * barely reaches there */
            t = (float)(128 - i) / 128.0f;
            t = t * (0.75f + 0.25f * t);
            b = c[0];
        } else {
            t = (float)(i - 128) / 127.0f;
            t = t * t * (3 - 2 * t) * 0.85f + t * 0.15f;
            b = c[2];
        }
        z->lut[i] = rgb565(a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t,
                           a[2] + (b[2] - a[2]) * t);
    }
    z->tcol = fc_hex(s->text);
    z->ksh = s->ksh;
}

/* -------------------------------------------------------------------------- */
/* The furrow's profile                                                       */
/* -------------------------------------------------------------------------- */

static void make_furrow(zen_t *z)
{
    for (int i = 0; i < 256; i++) {
        float d = (i + 0.5f) / 8.0f;
        float h, c;
        if (d < R_FING) {
            /* the tines: a ridge in the middle, furrows at S/2, 3S/2 */
            h = A_FING * cosf(2 * FC_PI * d / S_FING);
            c = 1;
        } else {
            /* the sand pushed aside, a low rim */
            float t = (d - R_FING) / (R_OUT - R_FING);
            h = A_FING * (1.0f + 0.25f * sinf(FC_PI * clampf(t, 0, 1)));
            c = 1 - smooth(0.25f, 1.0f, t);
        }
        z->gh[i] = (int8_t)clampf(h, -127, 127);
        z->gc[i] = (uint8_t)(c * 255);
    }
}

/* -------------------------------------------------------------------------- */
/* The stones                                                                 */
/* -------------------------------------------------------------------------- */

/* The outline's radius in the direction (c, s), a unit vector: harmonics 2
 * to 5 of the angle without the angle, by the double-angle formulas, with
 * the phases' sines and cosines worked out once. */
typedef struct {
    float ca[4], sa[4];
} stone_fast_t;

static inline float stone_r_fast(const stone_t *st, const stone_fast_t *f, float c, float s)
{
    float c2 = c * c - s * s, s2 = 2 * c * s;
    float c3 = c * c2 - s * s2, s3 = s * c2 + c * s2;
    float c4 = c2 * c2 - s2 * s2, s4 = 2 * s2 * c2;
    float c5 = c * c4 - s * s4, s5 = s * c4 + c * s4;
    return st->r0 * (1 + f->ca[0] * c2 - f->sa[0] * s2 + f->ca[1] * c3 - f->sa[1] * s3 +
                     f->ca[2] * c4 - f->sa[2] * s4 + f->ca[3] * c5 - f->sa[3] * s5);
}

static void stone_fast(const stone_t *st, stone_fast_t *f)
{
    for (int k = 0; k < 4; k++) {
        f->ca[k] = st->a[k] * cosf(st->ph[k]);
        f->sa[k] = st->a[k] * sinf(st->ph[k]);
    }
}

/* Distance from the stone's outline, for the rings: the outline's bumps
 * relax as the rings go out, the way a rake rounds them off. */
static inline float stone_dist(const stone_t *st, const stone_fast_t *f, float x, float y)
{
    float dx = x - st->cx, dy = y - st->cy;
    float rho = sqrtf(dx * dx + dy * dy);
    if (rho < 0.5f) {
        return -st->r0;
    }
    float r = stone_r_fast(st, f, dx / rho, dy / rho);
    float out = rho - st->r0;
    float k = out > 0 ? st->r0 / (st->r0 + 0.5f * out) : 1.0f;
    return rho - (st->r0 + (r - st->r0) * k) - 2.0f;
}

static const uint32_t STONE_COL[MAX_STONES] = {
    0x6E6A63, 0x5E6268, 0x6F665A, 0x66625E, 0x5A5650,
};

static void stone_free(stone_t *st)
{
    free(st->col);
    free(st->a8);
    free(st->sh);
    st->col = NULL;
    st->a8 = st->sh = NULL;
}

/* A boulder seen from above: a dome over the irregular outline, granite
 * speckle, lit from the upper left, its shadow down to the right. */
static bool stone_make(stone_t *st, const stone_cfg_t *sc, int index, uint16_t sand_mid)
{
    static const float R0[4] = { 0, 15, 22, 31 };
    uint32_t seed = (uint32_t)(sc->x * 7919 + sc->y * 104729 + index * 15485863) | 1u;
    memset(st, 0, sizeof(*st));
    st->cx = sc->x;
    st->cy = sc->y;
    st->r0 = R0[sc->size];
    st->a[0] = 0.10f + 0.14f * fc_randf(&seed);
    st->a[1] = 0.03f + 0.06f * fc_randf(&seed);
    st->a[2] = 0.01f + 0.04f * fc_randf(&seed);
    st->a[3] = 0.01f + 0.02f * fc_randf(&seed);
    for (int k = 0; k < 4; k++) {
        st->ph[k] = fc_randf(&seed) * 2 * FC_PI;
    }
    st->zone = (2.0f + sc->size) * S_BASE;

    float rm = st->r0 * 1.32f;
    float ox = st->r0 * 0.28f + 3, oy = st->r0 * 0.36f + 4, blur = st->r0 * 0.22f + 3;
    int x0 = (int)(st->cx - rm - 6), y0 = (int)(st->cy - rm - 6);
    int x1 = (int)(st->cx + rm + ox + blur + 4), y1 = (int)(st->cy + rm + oy + blur + 4);
    x0 = LV_MAX(0, x0); y0 = LV_MAX(0, y0);
    x1 = LV_MIN(W, x1); y1 = LV_MIN(H, y1);
    if (x1 <= x0 || y1 <= y0) {
        return false;
    }
    st->bx = (int16_t)x0; st->by = (int16_t)y0;
    st->bw = (int16_t)(x1 - x0); st->bh = (int16_t)(y1 - y0);
    size_t n = (size_t)st->bw * st->bh;
    st->col = malloc(n * sizeof(uint16_t));
    st->a8 = calloc(n, 1);
    st->sh = calloc(n, 1);
    if (!st->col || !st->a8 || !st->sh) {
        stone_free(st);
        return false;
    }

    stone_fast_t f;
    stone_fast(st, &f);
    uint16_t base = fc_hex(STONE_COL[index % MAX_STONES]);
    /* the light: upper left, fairly low */
    const float lx = -0.55f, ly = -0.62f, lz = 0.56f;
    /* a slow mottling, two directions */
    float m1 = fc_randf(&seed) * 6, m2 = fc_randf(&seed) * 6;
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            size_t i = (size_t)(y - y0) * st->bw + (x - x0);
            float dx = x + 0.5f - st->cx, dy = y + 0.5f - st->cy;
            float rho = sqrtf(dx * dx + dy * dy);
            float c = rho > 0.01f ? dx / rho : 1, s = rho > 0.01f ? dy / rho : 0;
            float r = stone_r_fast(st, &f, c, s);
            float cover = clampf(r - rho + 0.5f, 0, 1);
            /* the shadow: the outline moved down-right, its edge soft */
            float sdx = dx - ox, sdy = dy - oy;
            float srho = sqrtf(sdx * sdx + sdy * sdy);
            float sr = srho > 0.01f ? stone_r_fast(st, &f, sdx / srho, sdy / srho) : st->r0;
            float shade = 1 - smooth(-blur, blur, srho - sr);
            /* and where it sits, a dark line in the sand */
            float contact = 1 - smooth(0, 4, rho - r);
            float shv = LV_MAX(shade * 0.78f, contact * 0.55f);
            st->sh[i] = (uint8_t)(shv * 255);
            if (cover <= 0) {
                continue;
            }
            st->a8[i] = (uint8_t)(cover * 255);
            /* the dome: q = rho / r, height sqrt(1 - q^2) flattened at the
             * top; its slope along the radius is what the light sees */
            float q = clampf(rho / r, 0, 0.995f);
            float hz = sqrtf(1 - q * q);
            float slope = q / (hz + 0.08f) * 0.9f;      /* dz/drho, scaled */
            /* the outward normal tilted by the slope, against the light
             * (lx, ly point to it: up-left, negative) */
            float nx = c * slope, ny = s * slope;
            float inv = 1.0f / sqrtf(nx * nx + ny * ny + 1);
            float dif = (nx * lx + ny * ly + lz) * inv;
            dif = clampf(dif, 0, 1);
            /* granite: grains light and dark, a slow mottling */
            uint32_t hs = hash2(x * 3 + index * 101, y * 5);
            float grain = ((float)(hs & 255) - 128) / 128.0f;
            float mott = 0.5f * sinf(x * 0.21f + m1) * sinf(y * 0.17f + m2);
            float v = 0.30f + 0.95f * dif + 0.07f * grain + 0.06f * mott;
            /* a darker band where it meets the sand */
            v *= 0.55f + 0.45f * smooth(0.0f, 0.35f, hz);
            uint16_t col = base;
            if (((hs >> 8) & 63) == 0) {
                col = fc_hex(0xD8D4CC);             /* a white grain */
            } else if (((hs >> 8) & 63) < 3) {
                col = fc_hex(0x1E1C1A);             /* a dark one */
            }
            /* a hint of the sand's colour in the shade, bounced light */
            col = fc_mix(col, sand_mid, 24);
            uint16_t out = v >= 1 ? fc_mix(col, 0xFFFF, (uint32_t)clampf((v - 1) * 255, 0, 255))
                                  : fc_scale(col, (uint32_t)clampf(v * 255, 0, 255));
            st->col[i] = out;
        }
    }
    return true;
}

/* -------------------------------------------------------------------------- */
/* The pattern: heights into hb                                               */
/* -------------------------------------------------------------------------- */

static inline float island_dist(const zen_t *z, float x, float y)
{
    /* a stadium: a rounded rectangle whose radius is its half height */
    float r = z->ihy;
    float qx = fabsf(x - z->icx) - (z->ihx - r), qy = fabsf(y - z->icy) - (z->ihy - r);
    float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
    float out = (ox > 0 && oy > 0) ? sqrtf(ox * ox + oy * oy) : ox + oy;
    float in = qx > qy ? qx : qy;
    return out + (in < 0 ? in : 0) - r;
}

static void build_base(zen_t *z)
{
    const cfg_t *c = &z->cfg;
    int8_t cosl[256];
    for (int i = 0; i < 256; i++) {
        /* a raked profile: rounded ridges, the furrows a little sharper */
        float t = cosf(2 * FC_PI * i / 256.0f);
        float v = t >= 0 ? t : -powf(-t, 0.8f);
        cosl[i] = (int8_t)(A_BASE * v);
    }
    const float per = 256.0f / S_BASE;
    stone_fast_t f[MAX_STONES];
    for (int i = 0; i < z->n_stones; i++) {
        stone_fast(&z->stone[i], &f[i]);
    }
    /* the slow undulation of the sand, two waves, as sines of x and y */
    float *tab = malloc(5 * W * sizeof(float));
    if (!tab) {
        memset(z->hb, 0, (size_t)W * H);
        return;
    }
    float *sx1 = tab, *cx1 = tab + W, *sx2 = tab + 2 * W, *cx2 = tab + 3 * W, *wav = tab + 4 * W;
    for (int x = 0; x < W; x++) {
        sx1[x] = sinf(0.034f * x); cx1[x] = cosf(0.034f * x);
        sx2[x] = sinf(-0.016f * x); cx2[x] = cosf(-0.016f * x);
        wav[x] = 7.0f * sinf(2 * FC_PI * x / 112.0f);
    }
    const float quad = 6 * S_BASE;     /* the chequerboard's squares */
    bool everywhere = c->pattern == PAT_CIRCLES;
    for (int y = 0; y < H; y++) {
        float sy1 = sinf(0.021f * y), cy1 = cosf(0.021f * y);
        float sy2 = sinf(0.043f * y + 1.3f), cy2 = cosf(0.043f * y + 1.3f);
        int8_t *row = z->hb + y * W;
        bool near_island = everywhere ||
                           fabsf(y - z->icy) < z->ihy + z->izone + 2;
        for (int x = 0; x < W; x++) {
            float fx = x + 0.5f, fy = y + 0.5f;
            float d = 1e9f;
            bool zone = false;
            if (near_island && (everywhere || fabsf(fx - z->icx) < z->ihx + z->izone + 2)) {
                float di = island_dist(z, fx, fy);
                if (everywhere || di < z->izone + 10) {
                    d = di;
                    zone = everywhere || di < z->izone;
                }
            }
            for (int i = 0; i < z->n_stones; i++) {
                const stone_t *st = &z->stone[i];
                float reach = st->r0 * 1.35f + st->zone + 10;
                if (fabsf(fx - st->cx) > reach || fabsf(fy - st->cy) > reach) {
                    continue;
                }
                float ds = stone_dist(st, &f[i], fx, fy);
                if (ds < st->zone + 10) {
                    d = smin(d, ds, S_BASE * 1.2f);
                    zone = zone || ds < st->zone;
                }
            }
            float ph;
            if (zone) {
                ph = d;
            } else {
                switch (c->pattern) {
                case PAT_WAVES:
                    ph = fy + wav[x];
                    break;
                case PAT_SQUARES:
                    ph = ((((int)(fx / quad)) + ((int)(fy / quad))) & 1) ? fx : fy;
                    break;
                default:
                    ph = fy;
                    break;
                }
            }
            int pi = (int)floorf(ph * per);
            int h = cosl[pi & 255];
            /* the undulation and the grain */
            float lf = 5.0f * (sx1[x] * cy1 + cx1[x] * sy1) + 4.0f * (sx2[x] * cy2 + cx2[x] * sy2);
            uint32_t hs = hash2(x, y);
            h += (int)lf + (int)((hs >> 20) & 7) - 3;
            row[x] = (int8_t)LV_CLAMP(-127, h, 127);
        }
    }
    free(tab);
}

/* -------------------------------------------------------------------------- */
/* The text                                                                   */
/* -------------------------------------------------------------------------- */

static void tmask_free(tmask_t *t)
{
    free(t->a);
    free(t->sh);
    memset(t, 0, sizeof(*t));
}

/* A box blur, twice each way, of 'src' (w x h) into 'dst' (the same size). */
static void blur(uint8_t *dst, const uint8_t *src, int w, int h, int r)
{
    uint8_t *tmp = malloc((size_t)w * h);
    if (!tmp) {
        memcpy(dst, src, (size_t)w * h);
        return;
    }
    memcpy(dst, src, (size_t)w * h);
    for (int pass = 0; pass < 2; pass++) {
        for (int y = 0; y < h; y++) {
            uint32_t sum = 0;
            const uint8_t *row = dst + y * w;
            for (int x = -r; x < w + r; x++) {
                if (x + r < w) sum += row[x + r];
                if (x - r - 1 >= 0) sum -= row[x - r - 1];
                if (x >= 0 && x < w) tmp[y * w + x] = (uint8_t)(sum / (2 * r + 1));
            }
        }
        for (int x = 0; x < w; x++) {
            uint32_t sum = 0;
            for (int y = -r; y < h + r; y++) {
                if (y + r < h) sum += tmp[(y + r) * w + x];
                if (y - r - 1 >= 0) sum -= tmp[(y - r - 1) * w + x];
                if (y >= 0 && y < h) dst[y * w + x] = (uint8_t)(sum / (2 * r + 1));
            }
        }
    }
    free(tmp);
}

/* The glyphs (face_common's mask) and, for the lit face, a soft shadow cast
 * down to the right: the time lies on the sand like a stone. */
static void tmask_make(zen_t *z, tmask_t *t, const char *text, const lv_font_t *font,
                       float scale, int cx, int cy, bool shadow)
{
    tmask_free(t);
    fc_mask_t m = { 0 };
    if (!fc_mask_text(&m, z->root, text, font, scale, cx, cy, 0xFFFF, false) || !m.a) {
        return;
    }
    t->a = m.a;
    t->x = m.x; t->y = m.y; t->w = m.w; t->h = m.h;
    if (!shadow) {
        return;
    }
    int pad = (int)(5 * scale) + 4;
    int ox = (int)(2 * scale) + 1, oy = (int)(3 * scale) + 1;
    int sw = t->w + 2 * pad, sh = t->h + 2 * pad;
    uint8_t *src = calloc((size_t)sw * sh, 1);
    t->sh = malloc((size_t)sw * sh);
    if (!src || !t->sh) {
        free(src);
        free(t->sh);
        t->sh = NULL;
        return;
    }
    for (int y = 0; y < t->h; y++) {
        memcpy(src + (y + pad) * sw + pad, t->a + y * t->w, (size_t)t->w);
    }
    blur(t->sh, src, sw, sh, LV_MAX(1, (int)(2.2f * scale)));
    free(src);
    t->sx = (int16_t)(t->x - pad + ox);
    t->sy = (int16_t)(t->y - pad + oy);
    t->sw = (int16_t)sw;
    t->shh = (int16_t)sh;
}

static void tmask_dirty(zen_t *z, const tmask_t *t)
{
    if (t->a) {
        dirty(z, t->x, t->y, t->x + t->w, t->y + t->h);
    }
    if (t->sh) {
        dirty(z, t->sx, t->sy, t->sx + t->sw, t->sy + t->shh);
    }
}

static int date_y(void)
{
    return TIME_Y + 64;
}

static void text_update(zen_t *z, const struct tm *now, bool force)
{
    char hhmm[8], date[24];
    snprintf(hhmm, sizeof(hhmm), "%02d:%02d", now->tm_hour, now->tm_min);
    if (z->cfg.date) {
        snprintf(date, sizeof(date), "%s %d", aos_day_name(now->tm_wday), now->tm_mday);
    } else {
        date[0] = '\0';
    }
    if (force || strcmp(hhmm, z->last_hhmm) != 0) {
        snprintf(z->last_hhmm, sizeof(z->last_hhmm), "%s", hhmm);
        tmask_dirty(z, &z->tm[0]);
        tmask_make(z, &z->tm[0], hhmm, aos_font_huge, TIME_SCALE, W / 2, TIME_Y, !z->aod);
        tmask_dirty(z, &z->tm[0]);
    }
    if (force || strcmp(date, z->last_date) != 0) {
        snprintf(z->last_date, sizeof(z->last_date), "%s", date);
        tmask_dirty(z, &z->tm[1]);
        if (date[0]) {
            tmask_make(z, &z->tm[1], date, aos_font_body, 1.0f, W / 2, date_y(), !z->aod);
        } else {
            tmask_free(&z->tm[1]);
        }
        tmask_dirty(z, &z->tm[1]);
    }
}

/* The island the rings go round: the box of "00:00" (and the date), fixed,
 * so the pattern does not change with the minutes. */
static void island_make(zen_t *z)
{
    lv_point_t sz;
    lv_text_get_size(&sz, "00:00", aos_font_huge, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    float tw = sz.x * TIME_SCALE, th = sz.y * TIME_SCALE * 0.62f;
    float top = TIME_Y - th / 2, bottom = TIME_Y + th / 2;
    if (z->cfg.date) {
        bottom = date_y() + 12;
    }
    z->icx = W / 2.0f;
    z->icy = (top + bottom) / 2;
    z->ihy = (bottom - top) / 2 + 12;
    z->ihx = tw / 2 + 6;
    if (z->ihx < z->ihy) {
        z->ihx = z->ihy;
    }
    z->izone = 4 * S_BASE;
}

/* -------------------------------------------------------------------------- */
/* Drawing                                                                    */
/* -------------------------------------------------------------------------- */

/* One row of heights, the furrows blended in, x in [xa, xb). */
static void hrow(const zen_t *z, int y, int xa, int xb, int16_t *out)
{
    const int8_t *hb = z->hb + y * W;
    const uint8_t *gi = z->gidx + (y >> 1) * HW;
    const uint8_t *gd = z->gd + (y >> 1) * HW;
    bool yodd = (y & 1) && (y >> 1) + 1 < HH;
    for (int x = xa; x < xb; x++) {
        int cx = x >> 1;
        int k = gi[cx];
        int h = hb[x];
        if (k) {
            /* the distance at the pixel: the cell's, or the mean with the
             * next cells of the same stroke (the cell samples the pixel at
             * its top left) */
            uint32_t sum = gd[cx], n = 1;
            bool xodd = (x & 1) && cx + 1 < HW;
            if (xodd && gi[cx + 1] == k) {
                sum += gd[cx + 1]; n++;
            }
            if (yodd) {
                if (gi[cx + HW] == k) {
                    sum += gd[cx + HW]; n++;
                }
                if (xodd && gi[cx + HW + 1] == k) {
                    sum += gd[cx + HW + 1]; n++;
                }
            }
            uint32_t d8 = n == 1 ? sum : n == 2 ? sum >> 1 : sum / n;
            int w = (z->gc[d8] * z->fw[k]) >> 8;
            h += ((z->gh[d8] - h) * w) >> 8;
        }
        out[x] = (int16_t)h;
    }
}

static void render(zen_t *z, int x0, int y0, int x1, int y1)
{
    x0 = LV_MAX(0, x0); y0 = LV_MAX(0, y0);
    x1 = LV_MIN(W, x1); y1 = LV_MIN(H, y1);
    if (x0 >= x1 || y0 >= y1) {
        return;
    }
    if (z->aod) {
        uint16_t grey[2] = { fc_hex(0x9A9A9A), fc_hex(0x6A6A6A) };
        for (int y = y0; y < y1; y++) {
            uint16_t *dst = z->big + y * W;
            memset(dst + x0, 0, (size_t)(x1 - x0) * 2);
            for (int i = 0; i < 2; i++) {
                const tmask_t *t = &z->tm[i];
                if (!t->a || y < t->y || y >= t->y + t->h) continue;
                int a0 = LV_MAX(x0, t->x), a1 = LV_MIN(x1, t->x + t->w);
                const uint8_t *a = t->a + (y - t->y) * t->w - t->x;
                for (int x = a0; x < a1; x++) {
                    if (a[x]) dst[x] = fc_mix(dst[x], grey[i], a[x]);
                }
            }
        }
        return;
    }

    int xa = LV_MAX(0, x0 - 1), xb = LV_MIN(W, x1 + 1);
    int16_t *hp = z->hr[0], *hc = z->hr[1], *hn = z->hr[2];
    hrow(z, LV_MAX(0, y0 - 1), xa, xb, hp);
    hrow(z, y0, xa, xb, hc);
    int16_t *idx = z->irow;
    for (int y = y0; y < y1; y++) {
        hrow(z, LV_MIN(H - 1, y + 1), xa, xb, hn);
        /* the light: the slope toward the lower right */
        for (int x = x0; x < x1; x++) {
            int xl = x > 0 ? x - 1 : x, xr = x < W - 1 ? x + 1 : x;
            int s = (hc[xr] - hc[xl]) + (hn[x] - hp[x]);
            uint32_t hs = hash2(x + 7, y + 13);
            int v = 128 + ((s * KS) >> 4) + (int)(hs & 15) - 8;
            uint32_t sp = (hs >> 8) & 1023;
            if (sp < 5) {
                v += 46;                    /* a grain that catches the light */
            } else if (sp < 11) {
                v -= 34;                    /* a dark one */
            }
            idx[x] = (int16_t)v;
        }
        /* the stones' shadows */
        for (int i = 0; i < z->n_stones; i++) {
            const stone_t *st = &z->stone[i];
            if (!st->sh || y < st->by || y >= st->by + st->bh) continue;
            int a0 = LV_MAX(x0, st->bx), a1 = LV_MIN(x1, st->bx + st->bw);
            const uint8_t *sh = st->sh + (y - st->by) * st->bw - st->bx;
            for (int x = a0; x < a1; x++) {
                if (sh[x]) {
                    /* in the shade the slopes count for less: no direct light */
                    int v = idx[x];
                    v = 128 + (((v - 128) * (256 - sh[x] * 3 / 4)) >> 8);
                    idx[x] = (int16_t)(v - ((sh[x] * 92) >> 8));
                }
            }
        }
        /* the text's shadow */
        for (int i = 0; i < 2; i++) {
            const tmask_t *t = &z->tm[i];
            if (!t->sh || y < t->sy || y >= t->sy + t->shh) continue;
            int a0 = LV_MAX(x0, t->sx), a1 = LV_MIN(x1, t->sx + t->sw);
            const uint8_t *sh = t->sh + (y - t->sy) * t->sw - t->sx;
            for (int x = a0; x < a1; x++) {
                if (sh[x]) {
                    idx[x] = (int16_t)(idx[x] - ((sh[x] * z->ksh) >> 8));
                }
            }
        }
        uint16_t *dst = z->big + y * W;
        for (int x = x0; x < x1; x++) {
            int v = idx[x];
            dst[x] = z->lut[v < 0 ? 0 : v > 255 ? 255 : v];
        }
        /* the stones */
        for (int i = 0; i < z->n_stones; i++) {
            const stone_t *st = &z->stone[i];
            if (!st->a8 || y < st->by || y >= st->by + st->bh) continue;
            int a0 = LV_MAX(x0, st->bx), a1 = LV_MIN(x1, st->bx + st->bw);
            size_t off = (size_t)(y - st->by) * st->bw - st->bx;
            for (int x = a0; x < a1; x++) {
                uint8_t a = st->a8[off + x];
                if (a) dst[x] = fc_mix(dst[x], st->col[off + x], a);
            }
        }
        /* the text */
        for (int i = 0; i < 2; i++) {
            const tmask_t *t = &z->tm[i];
            if (!t->a || y < t->y || y >= t->y + t->h) continue;
            int a0 = LV_MAX(x0, t->x), a1 = LV_MIN(x1, t->x + t->w);
            const uint8_t *a = t->a + (y - t->y) * t->w - t->x;
            uint16_t col = z->tcol;
            uint32_t k = i ? 225 : 255;
            for (int x = a0; x < a1; x++) {
                if (a[x]) dst[x] = fc_mix(dst[x], col, (a[x] * k) >> 8);
            }
        }
        int16_t *t = hp;
        hp = hc;
        hc = hn;
        hn = t;
    }
}

/* Rows [y0, y1) of 'big' to the screen: straight to the panel when nothing
 * is over the face, through LVGL otherwise. 'big' is always the truth. */
static void show_rows(zen_t *z, int y0, int y1)
{
    y0 = LV_MAX(0, y0);
    y1 = LV_MIN(H, y1);
    if (y0 >= y1) {
        return;
    }
    if (!z->no_blit && aos_watchface_can_blit()) {
        int y = y0;
        for (; y < y1; y += FC_STRIP) {
            int rows = LV_MIN(FC_STRIP, y1 - y);
            uint16_t *buf = z->strip[z->flip ^= 1];
            const uint16_t *src = z->big + y * W;
            for (int i = 0; i < rows * W; i++) {
                buf[i] = fc_swap(src[i]);
            }
            if (!aos_hal_display_blit(0, y, W, rows, buf)) {
                break;
            }
        }
        if (y >= y1) {
            return;
        }
        y0 = y;
    }
    lv_area_t area = { 0, y0, W - 1, y1 - 1 };
    lv_obj_invalidate_area(z->canvas, &area);
}

/* Draws what was marked and shows it. */
static void flush(zen_t *z)
{
    if (z->dx1 > z->dx0 && z->dy1 > z->dy0) {
        render(z, z->dx0, z->dy0, z->dx1, z->dy1);
        show_rows(z, z->dy0, z->dy1);
    }
    z->dx0 = W;
    z->dy0 = H;
    z->dx1 = z->dy1 = 0;
}

/* -------------------------------------------------------------------------- */
/* The strokes                                                                */
/* -------------------------------------------------------------------------- */

static float fade_of(const zen_t *z, uint32_t t, uint32_t now)
{
    float span = z->cfg.hours * 3600.0f;
#ifdef AOS_SIM_BUILTIN
    if (z->demo && atoi(z->demo) == 2) {
        span = 40;
    }
#endif
    float age = now > t ? (float)(now - t) : 0;
    float u = age / span;
    if (u >= 1) {
        return 0;
    }
    /* they stay crisp a while and then give way faster */
    return 1 - u * sqrtf(u);
}

static uint8_t level_of(float w)
{
    int l = (int)ceilf(w * LEVELS);
    return (uint8_t)LV_CLAMP(0, l, LEVELS);
}

static void set_level(zen_t *z, int s, uint8_t level)
{
    z->st[s].level = level;
    z->fw[s + 1] = (uint16_t)(level * 256 / LEVELS);
}

/* Marks the cells within R_OUT of the segment for stroke slot s. */
static void raster_seg(zen_t *z, int s, float ax, float ay, float bx, float by)
{
    const float r = R_OUT;
    uint8_t k = (uint8_t)(s + 1);
    float vx = bx - ax, vy = by - ay;
    float len2 = vx * vx + vy * vy;
    int cx0 = LV_MAX(0, (int)floorf((LV_MIN(ax, bx) - r) / 2) - 1);
    int cx1 = LV_MIN(HW - 1, (int)ceilf((LV_MAX(ax, bx) + r) / 2) + 1);
    int cy0 = LV_MAX(0, (int)floorf((LV_MIN(ay, by) - r) / 2) - 1);
    int cy1 = LV_MIN(HH - 1, (int)ceilf((LV_MAX(ay, by) + r) / 2) + 1);
    const uint8_t take = (uint8_t)((R_FING + 2) * 8);
    for (int cy = cy0; cy <= cy1; cy++) {
        float py = 2 * cy + 0.5f - ay;
        for (int cx = cx0; cx <= cx1; cx++) {
            float px = 2 * cx + 0.5f - ax;
            float t = len2 > 1e-3f ? (px * vx + py * vy) / len2 : 0;
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            float dx = px - t * vx, dy = py - t * vy;
            float d2 = dx * dx + dy * dy;
            if (d2 >= r * r) {
                continue;
            }
            int d8 = (int)(sqrtf(d2) * 8);
            if (d8 > 254) d8 = 254;
            int i = cy * HW + cx;
            uint8_t g = z->gidx[i];
            if (g == k) {
                if (d8 < z->gd[i]) z->gd[i] = (uint8_t)d8;
            } else if (g == 0 || d8 < take) {
                /* the newer stroke takes the sand, but not with the edge of
                 * its rim: there the older furrow stays */
                z->gidx[i] = k;
                z->gd[i] = (uint8_t)d8;
            }
        }
    }
    stroke_t *st = &z->st[s];
    int ex0 = (int)(LV_MIN(ax, bx) - r - 2), ey0 = (int)(LV_MIN(ay, by) - r - 2);
    int ex1 = (int)(LV_MAX(ax, bx) + r + 3), ey1 = (int)(LV_MAX(ay, by) + r + 3);
    if (ex0 < st->x0) st->x0 = (int16_t)LV_MAX(0, ex0);
    if (ey0 < st->y0) st->y0 = (int16_t)LV_MAX(0, ey0);
    if (ex1 > st->x1) st->x1 = (int16_t)LV_MIN(W, ex1);
    if (ey1 > st->y1) st->y1 = (int16_t)LV_MIN(H, ey1);
    dirty(z, ex0, ey0, ex1, ey1);
}

static void raster_stroke(zen_t *z, int s)
{
    stroke_t *st = &z->st[s];
    st->x0 = W; st->y0 = H; st->x1 = st->y1 = 0;
    for (int i = 0; i < st->n; i++) {
        int j = i ? i - 1 : 0;
        raster_seg(z, s, st->pt[2 * j], st->pt[2 * j + 1], st->pt[2 * i], st->pt[2 * i + 1]);
    }
}

/* Takes a stroke out: its cells back to the pattern. */
static void stroke_clear(zen_t *z, int s)
{
    stroke_t *st = &z->st[s];
    uint8_t k = (uint8_t)(s + 1);
    if (st->x1 > st->x0) {
        for (int cy = st->y0 / 2; cy < (st->y1 + 1) / 2 && cy < HH; cy++) {
            for (int cx = st->x0 / 2; cx < (st->x1 + 1) / 2 && cx < HW; cx++) {
                int i = cy * HW + cx;
                if (z->gidx[i] == k) z->gidx[i] = 0;
            }
        }
        dirty(z, st->x0, st->y0, st->x1, st->y1);
    }
    st->t = 0;
    st->n = 0;
    st->x0 = st->y0 = st->x1 = st->y1 = 0;
    z->fw[s + 1] = 0;
}

/* A free slot, the oldest stroke's if there is none. */
static int stroke_new(zen_t *z)
{
    int oldest = -1;
    for (int s = 0; s < MAX_STROKES; s++) {
        if (!z->st[s].t) {
            return s;
        }
        if (s != z->cur && (oldest < 0 || z->st[s].t < z->st[oldest].t)) {
            oldest = s;
        }
    }
    stroke_clear(z, oldest);
    return oldest;
}

static int stroke_begin(zen_t *z, uint32_t t)
{
    int s = stroke_new(z);
    stroke_t *st = &z->st[s];
    st->t = t ? t : 1;
    st->n = 0;
    st->x0 = W; st->y0 = H; st->x1 = st->y1 = 0;
    set_level(z, s, LEVELS);
    return s;
}

/* Adds a point to the stroke under the finger, a new stroke when it is full
 * (the furrow goes on seamlessly: the new one starts where it ended). */
static void stroke_add(zen_t *z, int x, int y)
{
    stroke_t *st = &z->st[z->cur];
    if (st->n >= MAX_PTS) {
        uint16_t lx = st->pt[2 * (st->n - 1)], ly = st->pt[2 * (st->n - 1) + 1];
        z->cur = stroke_begin(z, st->t);
        st = &z->st[z->cur];
        st->pt[0] = lx;
        st->pt[1] = ly;
        st->n = 1;
    }
    st->pt[2 * st->n] = (uint16_t)LV_CLAMP(0, x, W - 1);
    st->pt[2 * st->n + 1] = (uint16_t)LV_CLAMP(0, y, H - 1);
    st->n++;
    int i = st->n - 1, j = i ? i - 1 : 0;
    raster_seg(z, z->cur, st->pt[2 * j], st->pt[2 * j + 1], st->pt[2 * i], st->pt[2 * i + 1]);
}

/* Every stroke made again into the cells, oldest first (the newest wins). */
static void raster_all(zen_t *z)
{
    memset(z->gidx, 0, HW * HH);
    memset(z->gd, 255, HW * HH);
    int order[MAX_STROKES], n = 0;
    for (int s = 0; s < MAX_STROKES; s++) {
        if (z->st[s].t && z->st[s].n) {
            order[n++] = s;
        }
    }
    for (int i = 1; i < n; i++) {
        int v = order[i], j = i - 1;
        while (j >= 0 && z->st[order[j]].t > z->st[v].t) {
            order[j + 1] = order[j];
            j--;
        }
        order[j + 1] = v;
    }
    for (int i = 0; i < n; i++) {
        raster_stroke(z, order[i]);
    }
}

/* The weights by the clock; a stroke whose level fell is drawn again, one
 * that is gone is taken out. Returns whether anything changed. */
static bool fade_update(zen_t *z)
{
    uint32_t now = now_s();
    bool any = false;
    for (int s = 0; s < MAX_STROKES; s++) {
        stroke_t *st = &z->st[s];
        if (!st->t || s == z->cur) {
            continue;
        }
        uint8_t l = level_of(fade_of(z, st->t, now));
        if (l == st->level) {
            continue;
        }
        any = true;
        if (l == 0) {
            stroke_clear(z, s);
            z->save_due = true;
            z->save_at = up_ms();
        } else {
            set_level(z, s, l);
            dirty(z, st->x0, st->y0, st->x1, st->y1);
        }
    }
    return any;
}

/* face_zen.surcos: "ZEN1", the rake counter, the count, and per stroke its
 * time, its points and the points (x, y as 16-bit pairs). */
static void strokes_save(zen_t *z)
{
    z->save_due = false;
    char path[128];
    file_path(path, sizeof(path), SURCOS_FILE);
    int n = 0;
    for (int s = 0; s < MAX_STROKES; s++) {
        if (z->st[s].t && z->st[s].n) n++;
    }
    if (n == 0 && z->rake_done == 0) {
        remove(path);
        return;
    }
    FILE *f = fopen(path, "wb");
    if (!f) {
        return;
    }
    uint32_t head[3] = { 0x314E455Au, (uint32_t)z->rake_done, (uint32_t)n };
    fwrite(head, sizeof(head), 1, f);
    for (int s = 0; s < MAX_STROKES; s++) {
        const stroke_t *st = &z->st[s];
        if (!st->t || !st->n) continue;
        uint32_t h2[2] = { st->t, st->n };
        fwrite(h2, sizeof(h2), 1, f);
        fwrite(st->pt, sizeof(uint16_t), (size_t)st->n * 2, f);
    }
    fclose(f);
}

static void strokes_load(zen_t *z)
{
    char path[128];
    file_path(path, sizeof(path), SURCOS_FILE);
    FILE *f = fopen(path, "rb");
    if (!f) {
        return;
    }
    uint32_t head[3];
    if (fread(head, sizeof(head), 1, f) == 1 && head[0] == 0x314E455Au) {
        z->rake_done = (int32_t)head[1];
        uint32_t n = head[2];
        for (uint32_t i = 0; i < n && i < MAX_STROKES; i++) {
            uint32_t h2[2];
            if (fread(h2, sizeof(h2), 1, f) != 1 || h2[1] == 0 || h2[1] > MAX_PTS) {
                break;
            }
            stroke_t *st = &z->st[i];
            if (fread(st->pt, sizeof(uint16_t), h2[1] * 2, f) != h2[1] * 2) {
                break;
            }
            st->t = h2[0];
            st->n = (uint16_t)h2[1];
            for (int j = 0; j < st->n * 2; j++) {
                st->pt[j] = (uint16_t)LV_MIN(st->pt[j], (j & 1) ? H - 1 : W - 1);
            }
        }
    }
    fclose(f);
}

static void strokes_levels(zen_t *z)
{
    uint32_t now = now_s();
    for (int s = 0; s < MAX_STROKES; s++) {
        stroke_t *st = &z->st[s];
        if (!st->t) continue;
        uint8_t l = level_of(fade_of(z, st->t, now));
        if (l == 0) {
            /* its cells too, or a new stroke in this slot would bring
             * them back */
            stroke_clear(z, s);
            z->save_due = true;
            z->save_at = up_ms();
        } else {
            set_level(z, s, l);
        }
    }
}

#ifdef AOS_SIM_BUILTIN
/* ZEN_DEMO=1: three strokes, fresh, two hours and four hours old.
 * ZEN_DEMO=2: the hours are seconds: the three fade in 40 s, looked at every
 * two seconds, and the sand is raked clean again under your eyes. */
static void demo_strokes(zen_t *z, int mode)
{
    uint32_t now = now_s();
    for (int k = 0; k < 3; k++) {
        uint32_t age = mode == 2 ? (uint32_t)k * 8 : (uint32_t)k * 2 * 3600;
        z->cur = stroke_begin(z, now - age);
        for (int i = 0; i <= 60; i++) {
            float t = i / 60.0f, x, y;
            if (k == 0) {
                /* an S across the lower half */
                x = 40 + 290 * t;
                y = 330 - 50 * sinf(t * 2 * FC_PI) - 40 * t;
            } else if (k == 1) {
                /* a loop up on the right */
                float a = t * 2 * FC_PI * 0.92f;
                x = 270 + 52 * cosf(a);
                y = 96 + 44 * sinf(a);
            } else {
                /* a long diagonal on the left */
                x = 30 + 120 * t;
                y = 240 + 160 * t;
            }
            stroke_add(z, (int)x, (int)y);
        }
        z->cur = -1;
    }
    strokes_levels(z);
}
#endif

/* -------------------------------------------------------------------------- */
/* Building it                                                                */
/* -------------------------------------------------------------------------- */

static void stones_free(zen_t *z)
{
    for (int i = 0; i < MAX_STONES; i++) {
        stone_free(&z->stone[i]);
    }
    z->n_stones = 0;
}

/* The settings into the scene: colours, the island, the stones, the
 * pattern, and the whole screen marked. */
static void apply_cfg(zen_t *z)
{
    make_lut(z);
    island_make(z);
    stones_free(z);
    uint16_t mid = fc_hex(SAND[z->cfg.sand].mid);
    for (int i = 0; i < z->cfg.n_stones; i++) {
        if (stone_make(&z->stone[z->n_stones], &z->cfg.stone[i], i, mid)) {
            z->n_stones++;
        }
    }
    build_base(z);
    /* "rake it clean" from the page */
    if (z->cfg.rake != z->rake_done) {
        for (int s = 0; s < MAX_STROKES; s++) {
            if (z->st[s].t && s != z->cur) stroke_clear(z, s);
        }
        z->rake_done = z->cfg.rake;
        strokes_save(z);
    }
    strokes_levels(z);
    z->last_hhmm[0] = '\0';
    dirty_all(z);
}

static void gestures(zen_t *z, bool block)
{
    if (z->blocked != block) {
        z->blocked = block;
        aos_ui_block_gestures(block);
    }
}

/* The finger is gone: what it raked stays, a stroke not armed is dropped. */
static void stroke_end(zen_t *z)
{
    if (z->armed && z->cur >= 0) {
        z->save_due = true;
        z->save_at = up_ms();
    }
    z->down = z->armed = false;
    z->cur = -1;
    z->n_pend = 0;
    gestures(z, false);
}

static void *create(lv_obj_t *root)
{
    zen_t *z = lv_malloc_zeroed(sizeof(zen_t));
    if (!z) {
        return NULL;
    }
    z->root = root;
    z->cur = -1;
    /* everything in PSRAM: calloc of more than 1 KB goes there, the strips
     * are asked for it by name */
    z->big = calloc((size_t)W * H, sizeof(uint16_t));
    z->hb = calloc((size_t)W * H, 1);
    z->gidx = calloc(HW * HH, 1);
    z->gd = malloc(HW * HH);
    z->pts = calloc(MAX_STROKES * MAX_PTS * 2, sizeof(uint16_t));
    if (!z->big || !z->hb || !z->gidx || !z->gd || !z->pts) {
        free(z->big); free(z->hb); free(z->gidx); free(z->gd); free(z->pts);
        lv_free(z);
        return NULL;
    }
    for (int s = 0; s < MAX_STROKES; s++) {
        z->st[s].pt = z->pts + s * MAX_PTS * 2;
    }
#ifndef AOS_SIM_BUILTIN
    for (int i = 0; i < 2; i++) {
        z->strip[i] = heap_caps_malloc(W * FC_STRIP * sizeof(uint16_t), MALLOC_CAP_SPIRAM);
    }
    if (!z->strip[0] || !z->strip[1]) {
        heap_caps_free(z->strip[0]);
        heap_caps_free(z->strip[1]);
        z->strip[0] = z->strip[1] = NULL;
        z->no_blit = true;
    }
#else
    z->no_blit = true;
    z->demo = getenv("ZEN_DEMO");
#endif
    z->canvas = lv_canvas_create(root);
    lv_canvas_set_buffer(z->canvas, z->big, W, H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_size(z->canvas, W, H);
    lv_obj_set_pos(z->canvas, 0, 0);
    lv_obj_remove_flag(z->canvas, LV_OBJ_FLAG_CLICKABLE);

    make_furrow(z);
    cfg_load(z);
    z->cfg_ms = z->fade_ms = up_ms();
    strokes_load(z);
    apply_cfg(z);
    raster_all(z);
#ifdef AOS_SIM_BUILTIN
    if (z->demo && atoi(z->demo) >= 1) {
        demo_strokes(z, atoi(z->demo));
    }
#endif
    struct tm now;
    aos_hal_time_now(&now);
    text_update(z, &now, true);
    /* the new canvas is drawn whole by LVGL: made, not pushed */
    render(z, 0, 0, W, H);
    z->dx0 = W;
    z->dy0 = H;
    z->dx1 = z->dy1 = 0;
    return z;
}

static void refresh(void *ctx, const struct tm *now)
{
    zen_t *z = ctx;
    if (!z) {
        return;
    }
    uint32_t up = up_ms();
    if (!z->aod) {
        /* a finger that never came up (the face was covered mid-stroke) */
        if (z->down && up - z->touch_ms > 3000) {
            stroke_end(z);
        }
        if (!z->down && up - z->cfg_ms > 10000) {
            z->cfg_ms = up;
            if (cfg_load(z)) {
                apply_cfg(z);
            }
        }
        uint32_t every = FADE_CHECK;
#ifdef AOS_SIM_BUILTIN
        if (z->demo && atoi(z->demo) == 2) {
            every = 2000;
        }
#endif
        if (up - z->fade_ms > every) {
            z->fade_ms = up;
            fade_update(z);
        }
        text_update(z, now, false);
        if (!z->down) {
            flush(z);
        }
    } else {
        text_update(z, now, false);
        flush(z);
    }
    if (z->save_due && !z->down && up - z->save_at > SAVE_DELAY) {
        strokes_save(z);
    }
}

static void set_aod(void *ctx, bool aod)
{
    zen_t *z = ctx;
    if (!z || z->aod == aod) {
        return;
    }
    if (z->down) {
        stroke_end(z);
    }
    z->aod = aod;
    if (aod) {
        if (z->save_due) {
            strokes_save(z);
        }
    } else {
        z->cfg_ms = z->fade_ms = up_ms();
        if (cfg_load(z)) {
            apply_cfg(z);
        }
        fade_update(z);
    }
    struct tm now;
    aos_hal_time_now(&now);
    text_update(z, &now, true);
    dirty_all(z);
    flush(z);
}

static void frame(void *ctx, uint32_t dt_ms)
{
    (void)dt_ms;
    zen_t *z = ctx;
    if (!z || z->aod) {
        return;
    }
    /* only what the finger raked since the last frame; still, nothing */
    flush(z);
}

static bool touch(void *ctx, aos_face_touch_t what, int x, int y)
{
    zen_t *z = ctx;
    if (!z || z->aod) {
        return false;
    }
    uint32_t now = up_ms();
    switch (what) {
    case AOS_FACE_TOUCH_PRESS:
        z->down = true;
        z->armed = false;
        z->cur = -1;
        z->down_ms = z->touch_ms = now;
        z->px0 = z->lx = (int16_t)x;
        z->py0 = z->ly = (int16_t)y;
        z->moved = 0;
        z->pend[0] = (uint16_t)x;
        z->pend[1] = (uint16_t)y;
        z->n_pend = 1;
        return true;

    case AOS_FACE_TOUCH_MOVE: {
        if (!z->down) {
            return false;
        }
        z->touch_ms = now;
        int m = LV_MAX(abs(x - z->px0), abs(y - z->py0));
        if (m > z->moved) z->moved = (int16_t)m;
        int step = LV_MAX(abs(x - z->lx), abs(y - z->ly));
        if (!z->armed) {
            if (step >= PT_STEP && z->n_pend < 48) {
                z->pend[2 * z->n_pend] = (uint16_t)x;
                z->pend[2 * z->n_pend + 1] = (uint16_t)y;
                z->n_pend++;
                z->lx = (int16_t)x;
                z->ly = (int16_t)y;
            }
            if (now - z->down_ms >= ARM_MS && z->moved >= ARM_PX) {
                /* a stroke, not a flick: the face's from here */
                z->armed = true;
                gestures(z, true);
                z->cur = stroke_begin(z, now_s());
                for (int i = 0; i < z->n_pend; i++) {
                    stroke_add(z, z->pend[2 * i], z->pend[2 * i + 1]);
                }
                if (step > 0 && (z->lx != x || z->ly != y)) {
                    stroke_add(z, x, y);
                    z->lx = (int16_t)x;
                    z->ly = (int16_t)y;
                }
            }
            return true;
        }
        if (step >= PT_STEP) {
            stroke_add(z, x, y);
            z->lx = (int16_t)x;
            z->ly = (int16_t)y;
        }
        return true;
    }

    case AOS_FACE_TOUCH_RELEASE:
        if (!z->down) {
            return false;
        }
        if (z->armed && z->cur >= 0 && (x != z->lx || y != z->ly)) {
            stroke_add(z, x, y);
        }
        {
            bool was = z->armed;
            stroke_end(z);
            flush(z);
            return was;
        }

    case AOS_FACE_TOUCH_LONG:
        /* raking: the long press is the face's. A finger held still is
         * the picker's, as on every face. */
        if (z->down && z->armed) {
            return true;
        }
        z->down = false;
        z->n_pend = 0;
        return false;

    case AOS_FACE_TOUCH_TAP:
    default:
        return false;
    }
}

static void destroy(void *ctx)
{
    zen_t *z = ctx;
    if (!z) {
        return;
    }
    gestures(z, false);
    if (z->save_due) {
        strokes_save(z);
    }
    for (int i = 0; i < 2; i++) {
        tmask_free(&z->tm[i]);
    }
    stones_free(z);
    /* the canvas goes with the face's root; its buffer is ours */
#ifndef AOS_SIM_BUILTIN
    if (z->strip[0]) {
        /* the last strip may still be on its way to the panel */
        uint32_t t0 = up_ms();
        while (up_ms() - t0 < 3) {
        }
        heap_caps_free(z->strip[0]);
        heap_caps_free(z->strip[1]);
    }
#endif
    free(z->big);
    free(z->hb);
    free(z->gidx);
    free(z->gd);
    free(z->pts);
    lv_free(z);
}

static bool zen_get(aos_watchface_t *face)
{
    face->id       = FACE_ID;
    face->name     = N_("Jardín zen");
    face->create   = create;
    face->refresh  = refresh;
    face->set_aod  = set_aod;
    face->destroy  = destroy;
    face->flags    = AOS_FACE_FLAG_TOUCH;
    face->touch    = touch;
    face->frame    = frame;
    face->frame_ms = STEP_MS;
    return true;
}

AOS_FACE_ENTRY(zen_get);
