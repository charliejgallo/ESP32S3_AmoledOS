/*
 * AmoledOS - Esqueleto, a watchface: a skeletonised mechanical watch with a
 * one-minute flying tourbillon at 6, the partner of Crono.
 *
 * Through the open dial the whole going train turns at its real ratios: the
 * barrel at 12 (once in eight hours, its mainspring showing through the
 * cover), the centre wheel under the hands (once an hour: it carries the
 * minute hand), the third wheel (eight turns an hour) and the tourbillon's
 * cage, which carries the balance and the escapement round once a minute and
 * is the seconds hand, against a scale round its aperture. In the cage the
 * balance swings at 4 Hz (28 800 vibrations an hour), the hairspring breathes
 * with it, the pallet fork flips at every beat and the escape wheel steps 12
 * degrees; the cage, the seconds, steps with them, eight times a second.
 * Bridges with polished chamfers and Geneva stripes, a perlage plate, rubies
 * in gold chatons, blued screws.
 *
 * Drawing, the whole point of the design:
 *   - the still part is drawn ONCE when the face is made, in three layers
 *     (368x448 RGB565, PSRAM): 'under' (the background seen through the
 *     movement, the plate, the chapter ring), 'over' with its alpha (the
 *     bridges, the ratchet and crown wheels, the aperture's ring, jewels and
 *     screws: what is above the wheels), and 'still', which is 'under' with
 *     the slow wheels drawn in. A slow wheel that moves (the third wheel
 *     about once a second, the centre one every 10 s, the barrel once a
 *     minute) is drawn again in its own box only;
 *   - what turns fast is in the tourbillon's aperture, and every part of it
 *     turns about the same point. So each is drawn once into a POLAR texture
 *     (rows are radii, columns 1024 angles a turn), and turning it is adding
 *     to the column: a table gives each pixel of the aperture its radius and
 *     angle, and a frame is four lookups a pixel, no trigonometry. The cage
 *     (its lower frame and its upper bridge, round the balance), the
 *     escapement (six states: 5 spokes, 15 teeth, 12 degrees a beat), the
 *     balance (180-degree symmetric, in six levels of motion blur along the
 *     angle, for a part that crosses a hundred degrees in a frame);
 *     the hairspring is a formula on the same table;
 *   - a frame recomposes only what moved: on a beat the aperture (120x120),
 *     between beats the balance's disc (60x60), straight from 'still': the
 *     cage, the balance, the hairspring, the cage's bridge, 'over', and the
 *     hands the full way where they reach in. Only those columns go to the
 *     panel (aos_hal_display_blit) when nothing is over the face. 12.5
 *     frames a second, or 25: the host's timer, set from the file when the
 *     module is opened.
 *
 * The balance: theta = A sin(pi t / 125 ms), its sign changing every beat,
 * so it passes its centre exactly when the escapement releases. Drawn at
 * 12.5 frames a second (25 with "fluida"), each frame shows where it is with
 * the blur of a 6 ms exposure: sharp at the ends of its swing, a blur in
 * the middle, as a camera sees a real one.
 *
 * Dimmed: black, twelve faint marks, the aperture's ring, the hands in grey.
 *
 * Settings: face_esqueleto.cfg beside the face (written by its page,
 * /face_esqueleto): metal=acero|oro|rosa|negro, fondo=negro|azul|gris|verde|
 * burdeos, fluida=0|1.
 */
#include "lvgl.h"
#include "aos_watchface.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_hal.h"

#ifndef AOS_SIM_BUILTIN
#include "esp_heap_caps.h"
#endif

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define FACE_ID     "face.esqueleto"
#define CFG_FILE    "face_esqueleto.cfg"

#define W           368
#define H           448
#define CX          184
#define CY          224
#define STRIP       20                  /* rows a blit takes at a time */
#define PI_F        3.14159265f
#define TAU_F       6.28318531f
#define DEG         (PI_F / 180.0f)

#define FRAME_MS    80                  /* the host's timer: 12.5 frames a second */
#define FRAME_FLUID 40                  /* with fluida=1, when the face is mounted: 25 */
#define R_IN        30                  /* what changes between beats: the balance's disc */
#define BEAT_MS     125                 /* 8 beats a second */
#define CFG_EVERY   10000

/* the balance */
#define AMPL_DEG    250.0f              /* its swing, each way */
#define EXPO_MS     6                   /* the "exposure" its blur is drawn for: 1/160 s */

/* light: from the upper left, a little in front */
#define LX          (-0.45f)
#define LY          (-0.62f)
#define LZ          0.64f

/* the dial */
#define R_DIAL      184.0f              /* the chapter ring's outside */
#define R_RING      158.0f              /* its inside: the movement within */
#define R_PLATE     144.0f              /* the plate's ring, inside */

/* the tourbillon */
#define TX          CX
#define TY          (CY + 86)
#define RA          60                  /* the aperture: recomposed every frame */
#define CB          (2 * RA)            /* its box's side */
#define NB          1024                /* angle bins a turn */
#define CAGE_ROWS   58                  /* radii in the cage's textures */
#define BAL_ROWS    29                  /* in the balance's */
#define CAGE_ROWS4  60                  /* rounded up to whole tiles */
#define BAL_ROWS4   32

/* The polar textures are kept in tiles of 4 radii by 8 angles (128 bytes),
 * not in rows: a row of the screen walks across radii near the centre's
 * level and across angles above and below it, and in tiles both stay in a
 * few cache lines. 'lg' is log2 of the columns. */
#define TIX(ri, f, lg)  ((((ri) >> 2) << ((lg) + 2)) | (((f) >> 3) << 5) | (((ri) & 3) << 3) | ((f) & 7))
#define LG_NB       10
#define BAL_BINS    512                 /* half a turn: the balance is 180-degree symmetric */
#define NBL         6                   /* its blur levels */

typedef struct {
    int16_t x0, y0, x1, y1;             /* x1, y1 excluded; empty when x0 >= x1 */
} rect_t;

/* -------------------------------------------------------------------------- */
/* Colours                                                                    */
/* -------------------------------------------------------------------------- */

typedef struct {
    const char *key;
    uint32_t bridge;        /* the bridges' surface */
    uint32_t bevel;         /* their polished chamfers */
    uint32_t plate;         /* the plate under them */
    uint32_t wheel;         /* the train */
    uint32_t ring;          /* the chapter ring */
    uint32_t print;         /* what is printed on it */
    uint32_t hand;
    uint32_t cage;          /* the tourbillon's cage */
} metal_t;

static const metal_t METALS[] = {
    /* rhodium bridges, a gilt train */
    { "acero", 0xB9C0C8, 0xF0F3F7, 0x7E858E, 0xD2AE62, 0xC9CED6, 0x1E2126, 0xE8ECF2, 0xD0D5DC },
    { "oro",   0xCFAA64, 0xF6E0A6, 0x9C7E46, 0xDDBE7C, 0xD9B46A, 0x2A2218, 0xEECD88, 0xDDC084 },
    { "rosa",  0xD6A084, 0xF8D4C0, 0xA2735E, 0xDCAA8A, 0xE0A88A, 0x2C1C16, 0xF0BEA4, 0xE6B8A0 },
    /* black (ruthenium) bridges with steel chamfers, a gilt train */
    { "negro", 0x2C2E33, 0xB4BAC2, 0x1A1C20, 0xD2AE62, 0x2E3136, 0xD8C08A, 0xE8C67E, 0x9097A0 },
};
#define NMETALS ((int)(sizeof(METALS) / sizeof(METALS[0])))

typedef struct {
    const char *key;
    uint32_t col;
} fondo_t;

/* what is seen through the movement */
static const fondo_t FONDOS[] = {
    { "negro",   0x000000 },
    { "azul",    0x0C1E46 },
    { "gris",    0x1E232A },
    { "verde",   0x0B2C1F },
    { "burdeos", 0x3C0C16 },
};
#define NFONDOS ((int)(sizeof(FONDOS) / sizeof(FONDOS[0])))

#define C_SCREW     0x2F5BD0            /* blued steel */
#define C_RUBY      0xB0142E
#define C_CHATON    0xD8B062
#define C_BALANCE   0xD2A05A            /* a glucydur balance, gold screws */
#define C_SPRING    0xB4C2D8
#define C_STEEL     0xC8CED6

static inline uint16_t rgb(uint8_t r, uint8_t g, uint8_t b)
{
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

static inline uint16_t hex(uint32_t c)
{
    return rgb((uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c);
}

/* a over b, a 0..255 */
static inline uint16_t mix(uint16_t b, uint16_t a_col, uint32_t a)
{
    if (a == 0) {
        return b;
    }
    if (a >= 255) {
        return a_col;
    }
    uint32_t rb = b & 0xF81F, gb = b & 0x07E0;
    uint32_t ra = a_col & 0xF81F, ga = a_col & 0x07E0;
    uint32_t k = (a + 4) >> 3;
    uint32_t r = (rb + (((ra - rb) * k) >> 5)) & 0xF81F;
    uint32_t g = (gb + (((ga - gb) * k) >> 5)) & 0x07E0;
    return (uint16_t)(r | g);
}

/* 24-bit 'c' at light 'l': 0 black, 1 itself, 2 white */
static uint16_t lit(uint32_t c, float l)
{
    float r = (float)((c >> 16) & 0xFF), g = (float)((c >> 8) & 0xFF), b = (float)(c & 0xFF);
    if (l <= 1.0f) {
        if (l < 0) l = 0;
        r *= l; g *= l; b *= l;
    } else {
        float t = l - 1.0f;
        if (t > 1) t = 1;
        r += (255 - r) * t; g += (255 - g) * t; b += (255 - b) * t;
    }
    return rgb((uint8_t)r, (uint8_t)g, (uint8_t)b);
}

static inline float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static inline uint32_t hash32(uint32_t x)
{
    x ^= x >> 16; x *= 0x7FEB352Du;
    x ^= x >> 15; x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

/* Polished metal seen along a normal: bright up and to the left, dark below,
 * and the light's highlight (Crono's). */
static float metal_light(float nx, float ny, float nz)
{
    float rx = 2 * nz * nx, ry = 2 * nz * ny;
    float up = -(0.55f * rx + 0.85f * ry);
    float env = 0.30f + 1.05f * clampf(up * 1.3f + 0.45f, 0, 1);
    float d = nx * LX + ny * LY + nz * LZ;
    float rz = 2 * d * nz - LZ;
    float s = rz > 0 ? rz : 0;
    s *= s; s *= s; s *= s; s *= s;
    return env + 0.8f * s;
}

/* atan2, clockwise from 12 when called as fast_atan2(dx, -dy) */
static inline float fast_atan2(float y, float x)
{
    float ax = fabsf(x), ay = fabsf(y);
    float mn = ax < ay ? ax : ay, mx = ax < ay ? ay : ax;
    if (mx < 1e-6f) return 0;
    float a = mn / mx, s = a * a;
    float r = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * a + a;
    if (ay > ax) r = 1.57079637f - r;
    if (x < 0) r = 3.14159274f - r;
    if (y < 0) r = -r;
    return r;
}

/* Light 0..2 in 256 steps, to a colour */
#define LUT_N       256
static inline int LUT_L(float l)
{
    int i = (int)(l * 128.0f);
    return i < 0 ? 0 : i > LUT_N - 1 ? LUT_N - 1 : i;
}

static void lut_lit(uint16_t *lut, uint32_t c)
{
    for (int i = 0; i < LUT_N; i++) {
        lut[i] = lit(c, i / 128.0f);
    }
}

/* the materials, each a table of its colour by light */
enum { M_BRIDGE = 0, M_BEVEL, M_PLATE, M_WHEEL, M_RING, M_CAGE, M_BALANCE, M_STEEL, M_SCREW,
       M_CHATON, M_SPRING, M_N };

/* -------------------------------------------------------------------------- */
/* Rectangles                                                                 */
/* -------------------------------------------------------------------------- */

static inline bool r_empty(rect_t r)
{
    return r.x0 >= r.x1 || r.y0 >= r.y1;
}

static inline rect_t r_and(rect_t a, rect_t b)
{
    rect_t r = { LV_MAX(a.x0, b.x0), LV_MAX(a.y0, b.y0), LV_MIN(a.x1, b.x1), LV_MIN(a.y1, b.y1) };
    return r;
}

static inline rect_t r_or(rect_t a, rect_t b)
{
    if (r_empty(a)) return b;
    if (r_empty(b)) return a;
    rect_t r = { LV_MIN(a.x0, b.x0), LV_MIN(a.y0, b.y0), LV_MAX(a.x1, b.x1), LV_MAX(a.y1, b.y1) };
    return r;
}

static inline bool r_meet(rect_t a, rect_t b)
{
    return !r_empty(r_and(a, b));
}

static const rect_t SCREEN = { 0, 0, W, H };

static rect_t r_circle(float x, float y, float r)
{
    rect_t b = { (int16_t)floorf(x - r), (int16_t)floorf(y - r), (int16_t)ceilf(x + r) + 1, (int16_t)ceilf(y + r) + 1 };
    return r_and(b, SCREEN);
}

static rect_t r_points(const float *x, const float *y, int n, float pad)
{
    float x0 = x[0], x1 = x[0], y0 = y[0], y1 = y[0];
    for (int i = 1; i < n; i++) {
        x0 = LV_MIN(x0, x[i]); x1 = LV_MAX(x1, x[i]);
        y0 = LV_MIN(y0, y[i]); y1 = LV_MAX(y1, y[i]);
    }
    rect_t r = { (int16_t)floorf(x0 - pad), (int16_t)floorf(y0 - pad),
                 (int16_t)ceilf(x1 + pad) + 1, (int16_t)ceilf(y1 + pad) + 1 };
    return r_and(r, SCREEN);
}

/* -------------------------------------------------------------------------- */
/* Shapes at full resolution, clipped (Crono's)                               */
/* -------------------------------------------------------------------------- */

static void poly(uint16_t *buf, const float *px, const float *py, int n,
                 uint16_t col, uint32_t alpha, float soft, rect_t clip)
{
    if (n < 3 || n > 8) {
        return;
    }
    float ea[8], eb[8], ec[8];
    float area = 0;
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        area += px[i] * py[j] - px[j] * py[i];
    }
    if (area > -1e-3f && area < 1e-3f) {
        return;
    }
    float sg = area > 0 ? 1.0f : -1.0f;
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        float ex = px[j] - px[i], ey = py[j] - py[i];
        float len = sqrtf(ex * ex + ey * ey);
        if (len < 1e-4f) {
            ea[i] = 0; eb[i] = 0; ec[i] = 1e6f;
            continue;
        }
        ea[i] = -ey * sg / len;
        eb[i] = ex * sg / len;
        ec[i] = -(ea[i] * px[i] + eb[i] * py[i]);
    }
    rect_t r = r_and(r_points(px, py, n, soft), clip);
    if (r_empty(r)) {
        return;
    }
    float h = soft * 0.5f, inv = 1.0f / soft;
    for (int y = r.y0; y < r.y1; y++) {
        float fy = y + 0.5f;
        float lo = (float)r.x0, hi = (float)r.x1;
        float ilo = lo, ihi = hi;
        bool none = false, inner = true;
        for (int i = 0; i < n; i++) {
            float base = eb[i] * fy + ec[i];
            float a = ea[i];
            if (a > 1e-5f) {
                lo = LV_MAX(lo, (-h - base) / a);
                ilo = LV_MAX(ilo, (h - base) / a);
            } else if (a < -1e-5f) {
                hi = LV_MIN(hi, (-h - base) / a);
                ihi = LV_MIN(ihi, (h - base) / a);
            } else {
                if (base < -h) none = true;
                if (base < h) inner = false;
            }
        }
        if (none || lo >= hi) {
            continue;
        }
        if (!inner) {
            ilo = 1e9f; ihi = -1e9f;
        }
        int xa = LV_MAX(r.x0, (int)floorf(lo - 0.5f));
        int xb = LV_MIN(r.x1, (int)ceilf(hi + 0.5f));
        uint16_t *row = buf + y * W;
        for (int x = xa; x < xb; x++) {
            float fx = x + 0.5f;
            uint32_t a;
            if (fx >= ilo && fx <= ihi) {
                a = alpha;
            } else {
                float d = 1e9f;
                for (int i = 0; i < n; i++) {
                    float v = ea[i] * fx + eb[i] * fy + ec[i];
                    if (v < d) d = v;
                }
                float cov = d * inv + 0.5f;
                if (cov <= 0) continue;
                a = cov >= 1 ? alpha : (uint32_t)(cov * alpha);
            }
            row[x] = mix(row[x], col, a);
        }
    }
}

/* A disc; with 'dome' its surface is polished metal of colour c24. With
 * 'abuf' it is drawn into a layer that keeps its alpha. */
static void disc(uint16_t *buf, uint8_t *abuf, float cx, float cy, float rad, uint16_t col, uint32_t alpha,
                 float soft, rect_t clip, bool dome, uint32_t c24)
{
    rect_t r = r_and(r_circle(cx, cy, rad + soft), clip);
    float inv = 1.0f / soft, ir = 1.0f / rad;
    float out2 = (rad + soft) * (rad + soft);
    for (int y = r.y0; y < r.y1; y++) {
        float dy = y + 0.5f - cy;
        for (int x = r.x0; x < r.x1; x++) {
            float dx = x + 0.5f - cx;
            float d2 = dx * dx + dy * dy;
            if (d2 > out2) continue;
            float d = sqrtf(d2);
            float cov = (rad - d) * inv + 0.5f;
            if (cov <= 0) continue;
            uint32_t a = cov >= 1 ? alpha : (uint32_t)(cov * alpha);
            uint16_t c = col;
            if (dome) {
                float nx = dx * ir * 0.8f, ny = dy * ir * 0.8f;
                float nz = sqrtf(LV_MAX(0.0f, 1 - nx * nx - ny * ny));
                c = lit(c24, metal_light(nx, ny, nz));
            }
            int p = y * W + x;
            buf[p] = mix(buf[p], c, a);
            if (abuf) {
                abuf[p] = (uint8_t)(a + abuf[p] * (255 - a) / 255);
            }
        }
    }
}

static inline void polar(float cx, float cy, float r, float a, float *x, float *y)
{
    *x = cx + r * sinf(a * DEG);
    *y = cy - r * cosf(a * DEG);
}

/* a straight mark along a radius from r0 to r1, 'w' wide */
static void tick(uint16_t *buf, float cx, float cy, float a, float r0, float r1, float w,
                 uint16_t col, uint32_t alpha, rect_t clip)
{
    float s = sinf(a * DEG), c = -cosf(a * DEG);
    float px = -c, py = s;
    float hw = w * 0.5f;
    float x[4] = { cx + s * r0 + px * hw, cx + s * r1 + px * hw, cx + s * r1 - px * hw, cx + s * r0 - px * hw };
    float y[4] = { cy + c * r0 + py * hw, cy + c * r1 + py * hw, cy + c * r1 - py * hw, cy + c * r0 - py * hw };
    poly(buf, x, y, 4, col, alpha, 1.0f, clip);
}

/* -------------------------------------------------------------------------- */
/* The layout                                                                 */
/* -------------------------------------------------------------------------- */

/* A wheel on a fixed arbor, drawn by formula (the slow ones, and the still
 * ones over the bridges). Angles in degrees, clockwise. */
enum { K_WHEEL = 0, K_BARREL, K_RING, K_RATCHET };

typedef struct {
    float x, y;
    uint8_t kind;
    int   teeth;
    float r_tip, r_root, r_rim;         /* the teeth, and the rim's inside */
    int   spokes;
    float spoke_w, curve, r_hub;
    int   leaves;
    float r_pin;                        /* the pinion under it, its tips */
    float phase;                        /* degrees, so teeth sit where they mesh */
} wheel_t;

enum { WH_BARREL = 0, WH_CENTER, WH_THIRD, WH_FIXED, WH_N };   /* the slow ones, back to front */

typedef struct {
    float bx, by;                       /* the barrel */
    float tx3, ty3;                     /* the third wheel */
    wheel_t wh[WH_N];
    wheel_t ratchet, crown;             /* on the barrel bridge, still */
    /* the cage, in its own frame: polar from its centre, angle cw from its 0 */
    float esc_d, esc_a;                 /* the escape wheel's arbor */
    float pal_d;                        /* the pallet's arbor, on the same ray */
    float stud_a;                       /* the hairspring's stud */
    float esc_tip;                      /* the escape wheel's radius */
    int   patch_r0, patch_r1;           /* the escapement's patch: radii */
    int   patch_f0, patch_fw;           /* and angles (bins) */
} geo_t;

static geo_t G;

/* teeth by pitch radius, in this module (px a tooth's pitch / pi) */
static void wheel_init(wheel_t *w, float x, float y, int teeth, float pitch_r, float module)
{
    memset(w, 0, sizeof(*w));
    w->x = x; w->y = y;
    w->kind = K_WHEEL;
    w->teeth = teeth;
    w->r_tip = pitch_r + module;
    w->r_root = pitch_r - 1.25f * module;
    w->r_rim = w->r_root - 4.0f;
}

static void geo_init(void)
{
    memset(&G, 0, sizeof(G));
    /* The train, at module 1.25 px: barrel 96 -> centre pinion 12 (8 hours a
     * turn), centre 80 -> third pinion 10 (8 turns an hour), third 60 -> the
     * cage's pinion 8 (a turn a minute), module 1.6 for that last pair. */
    float m = 1.25f, m2 = 1.6f;
    float r_center = 80 * m / 2, r_cpin = 12 * m / 2;       /* 50, 7.5 */
    float r_barrel = 96 * m / 2;                            /* 60 */
    float r_tpin = 10 * m / 2;                              /* 6.25 */
    float r_third = 60 * m2 / 2, r_kpin = 8 * m2 / 2;       /* 48, 6.4 */
    G.bx = CX;
    G.by = CY - (r_barrel + r_cpin);
    /* the third wheel: r_center + r_tpin from the centre, r_third + r_kpin
     * from the cage, on the right */
    float a = r_center + r_tpin, b = r_third + r_kpin, d = (float)(TY - CY);
    float cosA = (a * a + d * d - b * b) / (2 * a * d);
    float A = acosf(clampf(cosA, -1, 1));
    G.tx3 = CX + a * sinf(A);
    G.ty3 = CY + a * cosf(A);

    wheel_t *w = &G.wh[WH_BARREL];
    wheel_init(w, G.bx, G.by, 96, r_barrel, m);
    w->kind = K_BARREL;
    w->r_rim = w->r_root - 5.0f;
    w->spokes = 5; w->spoke_w = 9.0f; w->curve = 0.10f; w->r_hub = 12.0f;

    w = &G.wh[WH_CENTER];
    wheel_init(w, CX, CY, 80, r_center, m);
    w->spokes = 4; w->spoke_w = 4.2f; w->curve = 0.16f; w->r_hub = 8.5f;
    w->leaves = 12; w->r_pin = r_cpin + m;

    w = &G.wh[WH_THIRD];
    wheel_init(w, G.tx3, G.ty3, 60, r_third, m2);
    w->spokes = 5; w->spoke_w = 3.6f; w->curve = -0.14f; w->r_hub = 6.5f;
    w->leaves = 10; w->r_pin = r_tpin + m;

    /* the fixed seconds wheel round the cage, 96 teeth, which the escape
     * pinion (6 leaves) rolls round: 16 x 0.75 = 12 degrees a beat */
    w = &G.wh[WH_FIXED];
    wheel_init(w, TX, TY, 96, 34.0f, 34.0f * 2 / 96);
    w->kind = K_RING;
    w->r_rim = w->r_root - 3.5f;

    /* the ratchet wheel on the barrel's arbor, over its bridge, and the
     * crown wheel beside it, towards the crown at 3 */
    w = &G.ratchet;
    wheel_init(w, G.bx, G.by, 48, 27.0f, 27.0f * 2 / 48);
    w->kind = K_RATCHET;
    w->r_rim = 0;
    w = &G.crown;
    float ca = 62.0f, cd = 27.0f + 14.5f;
    wheel_init(w, G.bx + cd * sinf(ca * DEG), G.by - cd * cosf(ca * DEG), 30, 13.5f, 13.5f * 2 / 30);
    w->kind = K_RATCHET;
    w->r_rim = 0;

    /* the escapement, on one ray of the cage: the escape arbor 36.1 out
     * (its pinion meshing the fixed wheel: 34 + 34 / 16), the pallet's 1.2
     * escape radii further in, the balance's arbor at the centre: a
     * straight-line escapement */
    G.esc_d = 34.0f + 34.0f / 16;
    G.esc_a = 60.0f;
    G.esc_tip = 13.0f;
    G.pal_d = G.esc_d - 1.2f * G.esc_tip;
    G.stud_a = 132.0f;
    G.patch_r0 = 4;
    G.patch_r1 = 51;
    G.patch_fw = 2 * 114;
    G.patch_f0 = ((int)(G.esc_a / 360.0f * NB) - 114 + NB) % NB;
}

/* -------------------------------------------------------------------------- */
/* The face                                                                   */
/* -------------------------------------------------------------------------- */

enum { IT_HOUR = 0, IT_MIN, IT_CAP, IT_N };

typedef struct {
    lv_obj_t  *root;
    lv_obj_t  *canvas;
    uint16_t  *under;               /* background, plate, chapter ring */
    uint16_t  *still;               /* under with the slow wheels */
    uint16_t  *over;                /* bridges and what is on them */
    uint8_t   *over_a;
    uint16_t  *big;                 /* the canvas */
    uint16_t  *strip[2];
    uint8_t    flip;

    /* the aperture */
    uint32_t  *pol;                 /* CB x CB: r*16 << 16 | angle in 4096ths, or ~0 */
    uint32_t  *t_lo;                /* CAGE_ROWS x NB: the cage's lower frame */
    uint32_t  *t_hi;                /* its upper bridge */
    uint32_t  *t_patch;             /* 6 x rows x fw: the escapement's states */
    uint8_t    patch_ok;            /* which of them are drawn: each when first needed */
    uint32_t  *t_bal[NBL];          /* the balance, by blur */
    uint16_t   lut[M_N][LUT_N];
    uint8_t    sun[NB];             /* circular graining's light, by angle */

    int        metal, fondo;
    bool       fluid;
    bool       aod;
    bool       ready;               /* the layers are drawn */

    /* what is drawn */
    int32_t    st[IT_N];
    rect_t     box[IT_N];
    bool       drawn;
    int32_t    wst[WH_N];           /* the slow wheels' states */
    int32_t    beat;                /* beats in the minute, 0..479 */
    int        cage_b;              /* the cage's angle, bins */
    int        bal_b;               /* the balance's (blur centre), bins */
    int        bal_lv;              /* its blur level */
    int32_t    spring_t;            /* the hairspring's inner end, 65536ths of a turn */
    int32_t    spring_blur;         /* and how far it moved in the exposure */

    /* the clock */
    struct tm  now;
    bool       have_now;
    int32_t    last_epoch;
    uint32_t   sec_up;
    int32_t    shift;               /* ESQ_HORA, the simulator's */
    uint32_t   last_draw;           /* uptime of the last frame drawn */
    int32_t    drawn_beat;          /* the beat the aperture's outside was drawn at */
    uint32_t   cfg_ms;

#ifdef AOS_SIM_BUILTIN
    bool       bench;
    uint32_t   b_t0, b_draws, b_rows, b_us;
    const char *dump;               /* ESQ_DUMP=<dir>: frames as PPM files */
    int        dump_n;
#endif

    rect_t     dirty[16];
    int        ndirty;
} esq_t;

static inline uint32_t up_ms(void)
{
    return (uint32_t)aos_hal_uptime_ms();
}

static uint32_t part_us(void)
{
#ifdef AOS_SIM_BUILTIN
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000000u + ts.tv_nsec / 1000);
#else
    return (uint32_t)aos_hal_uptime_ms() * 1000u;
#endif
}

static void palette(esq_t *c)
{
    const metal_t *m = &METALS[c->metal];
    lut_lit(c->lut[M_BRIDGE], m->bridge);
    lut_lit(c->lut[M_BEVEL], m->bevel);
    lut_lit(c->lut[M_PLATE], m->plate);
    lut_lit(c->lut[M_WHEEL], m->wheel);
    lut_lit(c->lut[M_RING], m->ring);
    lut_lit(c->lut[M_CAGE], m->cage);
    lut_lit(c->lut[M_BALANCE], C_BALANCE);
    lut_lit(c->lut[M_STEEL], C_STEEL);
    lut_lit(c->lut[M_SCREW], C_SCREW);
    lut_lit(c->lut[M_CHATON], C_CHATON);
    lut_lit(c->lut[M_SPRING], C_SPRING);
    /* circular graining: two bright wedges where the light catches the
     * brushing, fine streaks */
    for (int i = 0; i < NB; i++) {
        float a = (i + 0.5f) * (TAU_F / NB);
        float c2 = cosf(2.0f * (a + 0.6f));
        float band = c2 > 0 ? c2 * c2 : 0;
        float streak = (float)(hash32((uint32_t)i * 7u) & 255) / 255.0f - 0.5f;
        c->sun[i] = (uint8_t)LV_MIN(255.0f, (0.78f + 0.40f * band + 0.08f * streak) * 128.0f);
    }
}

static inline int ang_bin(float dx, float dy)
{
    float a = fast_atan2(dx, -dy);              /* -pi..pi, cw from 12 */
    int b = (int)(a * (NB / TAU_F) + NB) & (NB - 1);
    return b;
}

/* -------------------------------------------------------------------------- */
/* Signed distances: the plate and the bridges                                */
/* -------------------------------------------------------------------------- */

enum { P_CAP = 0, P_DISC, P_RING, P_ARC };

typedef struct {
    uint8_t kind;
    float   ax, ay, bx, by, r;          /* P_CAP: a to b, half width r; P_DISC: a, r; P_RING: a, bx..r;
                                         * P_ARC: from a to b round (cx, cy), half width r */
    float   cx, cy, R, sg;
    rect_t  box;                        /* where it reaches, before the pad */
} prim_t;

static prim_t cap(float ax, float ay, float bx, float by, float w)
{
    prim_t p = { P_CAP, ax, ay, bx, by, w, 0, 0, 0, 0, { 0, 0, 0, 0 } };
    float x[2] = { ax, bx }, y[2] = { ay, by };
    p.box = r_points(x, y, 2, w);
    return p;
}

static prim_t dsc(float x, float y, float r)
{
    prim_t p = { P_DISC, x, y, 0, 0, r, 0, 0, 0, 0, r_circle(x, y, r) };
    return p;
}

static prim_t ring(float x, float y, float r0, float r1)
{
    prim_t p = { P_RING, x, y, r0, 0, r1, 0, 0, 0, 0, r_circle(x, y, r1) };
    return p;
}

/* An arc through three points (less than half a circle), half width w. */
static prim_t arc3(float ax, float ay, float mx, float my, float bx, float by, float w)
{
    prim_t p = { P_ARC, ax, ay, bx, by, w, 0, 0, 0, 0, { 0, 0, 0, 0 } };
    /* the circle through the three */
    float d = 2 * (ax * (my - by) + mx * (by - ay) + bx * (ay - my));
    if (fabsf(d) < 1e-3f) {
        return cap(ax, ay, bx, by, w);
    }
    float a2 = ax * ax + ay * ay, m2 = mx * mx + my * my, b2 = bx * bx + by * by;
    p.cx = (a2 * (my - by) + m2 * (by - ay) + b2 * (ay - my)) / d;
    p.cy = (a2 * (bx - mx) + m2 * (ax - bx) + b2 * (mx - ax)) / d;
    p.R = sqrtf((ax - p.cx) * (ax - p.cx) + (ay - p.cy) * (ay - p.cy));
    p.sg = ((ax - p.cx) * (by - p.cy) - (ay - p.cy) * (bx - p.cx)) > 0 ? 1.0f : -1.0f;
    float xs[9], ys[9];
    float a0 = atan2f(ay - p.cy, ax - p.cx), a1 = atan2f(by - p.cy, bx - p.cx);
    float da = a1 - a0;
    while (da > PI_F) da -= TAU_F;
    while (da < -PI_F) da += TAU_F;
    for (int i = 0; i < 9; i++) {
        float a = a0 + da * i / 8;
        xs[i] = p.cx + p.R * cosf(a);
        ys[i] = p.cy + p.R * sinf(a);
    }
    p.box = r_points(xs, ys, 9, w);
    return p;
}

/* The signed distance; past 'far' px out it answers 'far' + 1 without
 * working it out. */
static float prim_d(const prim_t *p, float x, float y, float far)
{
    float dx = x - p->ax, dy = y - p->ay;
    float out = p->r + far, out2 = out * out;
    switch (p->kind) {
    case P_CAP: {
        float ex = p->bx - p->ax, ey = p->by - p->ay;
        float t = clampf((dx * ex + dy * ey) / (ex * ex + ey * ey), 0, 1);
        float qx = dx - ex * t, qy = dy - ey * t;
        float q2 = qx * qx + qy * qy;
        return q2 > out2 ? far + 1 : sqrtf(q2) - p->r;
    }
    case P_DISC: {
        float q2 = dx * dx + dy * dy;
        return q2 > out2 ? far + 1 : sqrtf(q2) - p->r;
    }
    case P_ARC: {
        float vx = x - p->cx, vy = y - p->cy;
        float c0 = (p->ax - p->cx) * vy - (p->ay - p->cy) * vx;
        float c1 = vx * (p->by - p->cy) - vy * (p->bx - p->cx);
        if (c0 * p->sg >= 0 && c1 * p->sg >= 0) {
            float v2 = vx * vx + vy * vy;
            float lo = LV_MAX(0.0f, p->R - out), hi = p->R + out;
            if (v2 < lo * lo || v2 > hi * hi) return far + 1;
            return fabsf(sqrtf(v2) - p->R) - p->r;
        }
        float ex = x - p->bx, ey = y - p->by;
        float q2 = LV_MIN(dx * dx + dy * dy, ex * ex + ey * ey);
        return q2 > out2 ? far + 1 : sqrtf(q2) - p->r;
    }
    default: {
        float r = sqrtf(dx * dx + dy * dy);
        return LV_MAX(p->bx - r, r - p->r);
    }
    }
}

/* Fills 'dist' (1/16 px) with the union of the shapes, only where they
 * reach; returns the box. Past 'pad' px out it stays far. */
#define D_FAR       32000
static rect_t sdf_fill(int16_t *dist, const prim_t *ps, int n, float pad)
{
    rect_t all = { 0, 0, 0, 0 };
    int ipad = (int)ceilf(pad);
    for (int i = 0; i < n; i++) {
        rect_t b = ps[i].box;
        b.x0 -= ipad; b.y0 -= ipad; b.x1 += ipad; b.y1 += ipad;
        all = r_or(all, r_and(b, SCREEN));
    }
    /* far everywhere it may be read: the box, and the shadow's offset */
    rect_t far = { (int16_t)(all.x0 - 6), (int16_t)(all.y0 - 6), (int16_t)(all.x1 + 2), (int16_t)(all.y1 + 2) };
    far = r_and(far, SCREEN);
    for (int y = far.y0; y < far.y1; y++) {
        int16_t *row = dist + y * W;
        for (int x = far.x0; x < far.x1; x++) row[x] = D_FAR;
    }
    for (int i = 0; i < n; i++) {
        const prim_t *p = &ps[i];
        rect_t b = p->box;
        b.x0 -= ipad; b.y0 -= ipad; b.x1 += ipad; b.y1 += ipad;
        b = r_and(b, SCREEN);
        /* a ring: only the band is worked out */
        float in2 = 0, out2 = 1e12f;
        if (p->kind == P_RING) {
            float a = LV_MAX(0.0f, p->bx - pad);
            in2 = a * a;
            out2 = (p->r + pad) * (p->r + pad);
        }
        for (int y = b.y0; y < b.y1; y++) {
            float fy = y + 0.5f;
            int16_t *row = dist + y * W;
            int xa = b.x0, xb = b.x1, ha = b.x1, hb = b.x1;     /* [xa, xb) less the hole [ha, hb) */
            if (p->kind == P_RING) {
                float dy = fy - p->ay, dy2 = dy * dy;
                if (dy2 >= out2) continue;
                float xo = sqrtf(out2 - dy2) + 1;
                xa = LV_MAX(b.x0, (int)(p->ax - xo));
                xb = LV_MIN(b.x1, (int)(p->ax + xo) + 1);
                if (dy2 < in2) {
                    float xi = sqrtf(in2 - dy2) - 1;
                    ha = (int)(p->ax - xi) + 1;
                    hb = (int)(p->ax + xi);
                }
            }
            for (int x = xa; x < xb; x++) {
                if (x >= ha && x < hb) {
                    x = hb - 1;
                    continue;
                }
                float d = prim_d(p, x + 0.5f, fy, pad);
                if (d > pad) continue;
                int v = (int)(d * 16.0f);
                if (v < -2032) v = -2032;
                if (v < row[x]) row[x] = (int16_t)v;
            }
        }
    }
    return all;
}

/* -------------------------------------------------------------------------- */
/* The still layers                                                           */
/* -------------------------------------------------------------------------- */

/* the background seen through the movement, and the chapter ring */
static void draw_dial(esq_t *c)
{
    const metal_t *m = &METALS[c->metal];
    uint32_t fc = FONDOS[c->fondo].col;
    uint16_t fl[64];
    for (int i = 0; i < 64; i++) {
        /* lighter in the middle, darker to the edge (scaled: black stays
         * black) */
        float t = i / 63.0f, k = 1.25f - 0.55f * t;
        fl[i] = rgb((uint8_t)LV_MIN(255.0f, ((fc >> 16) & 0xFF) * k), (uint8_t)LV_MIN(255.0f, ((fc >> 8) & 0xFF) * k),
                    (uint8_t)LV_MIN(255.0f, (fc & 0xFF) * k));
    }
    const uint16_t *ring = c->lut[M_RING];
    float r_in2 = R_RING * R_RING, r_out2 = (R_DIAL + 1) * (R_DIAL + 1);
    float deep2 = r_in2 - 4 * R_RING, kf = 63.0f / (R_RING * R_RING);
    memset(c->under, 0, W * H * sizeof(uint16_t));
    for (int y = 0; y < H; y++) {
        float dy = y + 0.5f - CY, dy2 = dy * dy;
        if (dy2 >= r_out2) {
            continue;
        }
        uint16_t *row = c->under + y * W;
        /* the row's span inside the dial, and inside the movement */
        float xo = sqrtf(r_out2 - dy2);
        float xi = dy2 < deep2 ? sqrtf(deep2 - dy2) - 1.0f : -1.0f;
        int x0 = LV_MAX(0, (int)(CX - xo)), x1 = LV_MIN(W, (int)(CX + xo) + 1);
        for (int x = x0; x < x1; x++) {
            float dx = x + 0.5f - CX;
            float r2 = dx * dx + dy2;
            if (fabsf(dx) < xi || r2 < deep2) {
                if (!fc) continue;                  /* black: already */
                /* a little noise in the step: no rings in the gradient */
                static const uint8_t BAYER[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };
                int i = (int)(r2 * kf + BAYER[(x & 3) | ((y & 3) << 2)] * (1.0f / 16.0f));
                row[x] = fl[i > 63 ? 63 : i];
                continue;
            }
            if (r2 >= r_out2) {
                continue;
            }
            /* the chapter ring: circular brushing, a polished step inside,
             * a shadow on the movement under it */
            float r = sqrtf(r2);
            if (r < R_RING) {
                float t = (R_RING - r) / 2.0f;
                row[x] = mix(fl[63], 0, (uint32_t)(200 * (1 - t)));
                continue;
            }
            float l;
            if (r < R_RING + 2.2f) {
                float nx = -dx / r, ny = -dy / r;         /* the step faces inwards */
                l = metal_light(nx * 0.7f, ny * 0.7f, 0.7f);
            } else {
                l = c->sun[ang_bin(dx, dy)] * (1.0f / 128.0f);
                if (r > R_DIAL - 2.0f) {
                    float nx = dx / r, ny = dy / r;       /* its rounded edge */
                    l = metal_light(nx * 0.6f, ny * 0.6f, 0.8f) * 0.85f;
                }
            }
            uint16_t col = ring[LUT_L(l)];
            float cov = R_DIAL - r + 0.5f;
            row[x] = cov >= 1 ? col : mix(0, col, (uint32_t)(clampf(cov, 0, 1) * 255));
        }
    }
    /* the minute track and the hour indices on it */
    uint16_t pc = hex(m->print);
    for (int i = 0; i < 60; i++) {
        float a = i * 6.0f;
        if (i % 5) {
            tick(c->under, CX, CY, a, R_DIAL - 9.0f, R_DIAL - 4.0f, 1.1f, pc, 220, SCREEN);
        }
    }
    for (int h = 0; h < 12; h++) {
        float a = h * 30.0f;
        int n = h == 0 ? 2 : 1;
        for (int k = 0; k < n; k++) {
            float off = n == 2 ? (k ? 4.4f : -4.4f) : 0;
            float s = sinf(a * DEG), cc = -cosf(a * DEG);
            float qx = -cc, qy = s;
            float ox = CX + qx * off, oy = CY + qy * off;
            float r0 = R_RING + 3.0f, r1 = R_DIAL - 6.0f, hw = (h % 3 == 0 ? 3.4f : 2.6f);
            /* shadow, then two faces and the ridge, as Crono's indices */
            float x[4], y[4];
            x[0] = ox + s * r0 + qx * hw + 1.4f; y[0] = oy + cc * r0 + qy * hw + 2.0f;
            x[1] = ox + s * r1 + qx * hw + 1.4f; y[1] = oy + cc * r1 + qy * hw + 2.0f;
            x[2] = ox + s * r1 - qx * hw + 1.4f; y[2] = oy + cc * r1 - qy * hw + 2.0f;
            x[3] = ox + s * r0 - qx * hw + 1.4f; y[3] = oy + cc * r0 - qy * hw + 2.0f;
            poly(c->under, x, y, 4, 0, 140, 2.0f, SCREEN);
            for (int f = 0; f < 2; f++) {
                float sg = f ? -1.0f : 1.0f;
                uint16_t col = lit(m->hand, metal_light(qx * sg * 0.62f, qy * sg * 0.62f, 0.78f));
                x[0] = ox + s * r0;                 y[0] = oy + cc * r0;
                x[1] = ox + s * r1;                 y[1] = oy + cc * r1;
                x[2] = ox + s * r1 + qx * hw * sg;  y[2] = oy + cc * r1 + qy * hw * sg;
                x[3] = ox + s * r0 + qx * hw * sg;  y[3] = oy + cc * r0 + qy * hw * sg;
                poly(c->under, x, y, 4, col, 255, 1.0f, SCREEN);
            }
        }
    }
}

/* Shades the shapes in 'dist' as metal into 'buf': polished chamfers along
 * the edges, the surface striped (Geneva stripes) or grained (perlage); and,
 * into 'abuf' when there is one, their coverage and a soft shadow round them. */
enum { FIN_STRIPES = 0, FIN_PERLAGE };

static void sdf_shade(esq_t *c, const int16_t *dist, rect_t box, uint16_t *buf, uint8_t *abuf,
                      int surf_mat, int finish, float bevel)
{
    const uint16_t *ls = c->lut[surf_mat], *lb = c->lut[M_BEVEL];
    if (c->metal != 3 && surf_mat == M_PLATE) {
        lb = c->lut[M_PLATE];
    }
    int bev16 = (int)(bevel * 16);
    rect_t in = { 1, 1, W - 1, H - 1 };
    box = r_and(box, in);
    for (int y = box.y0; y < box.y1; y++) {
        const int16_t *row = dist + y * W;
        uint16_t *out = buf + y * W;
        for (int x = box.x0; x < box.x1; x++) {
            int d16 = row[x];
            if (d16 >= 8) {
                /* outside: the shadow it casts (down and to the right) */
                if (abuf) {
                    int sx = x - 3, sy = y - 4;
                    if (sx >= 0 && sy >= 0) {
                        int sd = dist[sy * W + sx];
                        if (sd < 48) {
                            float t = clampf((48 - sd) / 96.0f, 0, 1);
                            uint32_t sa = (uint32_t)(t * 120);
                            int p = y * W + x;
                            if (sa > abuf[p]) {
                                out[x] = 0;
                                abuf[p] = (uint8_t)sa;
                            }
                        }
                    }
                }
                continue;
            }
            uint16_t col;
            if (-d16 < bev16) {
                /* the chamfer: its normal leans out, along the distance's slope */
                float gx = (float)(row[x + 1] - row[x - 1]);
                float gy = (float)(row[x + W] - row[x - W]);
                float gl = sqrtf(gx * gx + gy * gy) + 1e-3f;
                float l = metal_light(gx / gl * 0.72f, gy / gl * 0.72f, 0.69f);
                col = lb[LUT_L(l)];
                if (-d16 < 12) {
                    col = mix(col, 0, 70);          /* the very edge, a dark line */
                }
            } else {
                float l;
                if (finish == FIN_STRIPES) {
                    /* Geneva stripes: bands 13 px wide across the bridge,
                     * each brighter towards one side */
                    float s = (x * 0.80f + y * 0.60f) * (1.0f / 13.0f);
                    s -= floorf(s);
                    l = 0.72f + 0.42f * s * s;
                    if (s < 0.06f) l -= 0.10f;
                } else {
                    /* perlage: overlapping spots of circular graining on a
                     * 9 px grid, each laid over the ones before it (to the
                     * right and down), each lit as a little sunburst: its
                     * light by twice the angle, from the coordinates alone */
                    int gx = (x + 1) / 11, gy = (y + 1) / 11;
                    float best = -1, lx = 0, ly = 0;
                    for (int j = 1; j >= 0 && best < 0; j--) {
                        for (int i = 1; i >= 0; i--) {
                            float ccx = (gx + i) * 11.0f - 5.0f + ((gy + j) & 1) * 5.5f;
                            float ccy = (gy + j) * 11.0f - 5.0f;
                            float qx = x + 0.5f - ccx, qy = y + 0.5f - ccy;
                            float q2 = qx * qx + qy * qy;
                            if (q2 < 62.0f) {
                                best = q2; lx = qx; ly = qy;
                                break;
                            }
                        }
                    }
                    if (best < 0) {
                        l = 0.8f;
                    } else {
                        float inv = 1.0f / (best + 0.5f);
                        float c2 = (lx * lx - ly * ly) * inv, s2 = 2 * lx * ly * inv;
                        /* the light from the upper left: twice its angle */
                        l = 0.76f + 0.10f * (c2 * -0.28f + s2 * 0.96f) - (best > 50.0f ? 0.05f : 0);
                    }
                }
                col = ls[LUT_L(l)];
            }
            int p = y * W + x;
            uint32_t a = d16 <= -8 ? 255 : (uint32_t)((8 - d16) * 16);
            out[x] = mix(out[x], col, a);
            if (abuf) {
                abuf[p] = (uint8_t)(a + abuf[p] * (255 - a) / 255);
            }
        }
    }
}

/* A jewel in its gold chaton, over a layer. */
static void jewel(uint16_t *buf, uint8_t *abuf, float x, float y, float r)
{
    disc(buf, abuf, x + 1.0f, y + 1.4f, r + 1.6f, 0, 110, 1.6f, SCREEN, false, 0);
    disc(buf, abuf, x, y, r + 1.4f, 0, 255, 1.0f, SCREEN, true, C_CHATON);
    disc(buf, abuf, x, y, r, hex(C_RUBY), 255, 1.0f, SCREEN, false, 0);
    disc(buf, abuf, x - r * 0.3f, y - r * 0.3f, r * 0.45f, lit(C_RUBY, 1.55f), 255, 1.0f, SCREEN, false, 0);
    disc(buf, abuf, x, y, r * 0.22f + 0.3f, rgb(40, 0, 8), 255, 1.0f, SCREEN, false, 0);
}

/* A blued screw with its slot at 'slot' degrees. */
static void screw(uint16_t *buf, uint8_t *abuf, float x, float y, float r, float slot)
{
    disc(buf, abuf, x + 1.0f, y + 1.4f, r + 1.0f, 0, 120, 1.6f, SCREEN, false, 0);
    disc(buf, abuf, x, y, r, 0, 255, 1.0f, SCREEN, true, C_SCREW);
    float s = sinf(slot * DEG), cc = cosf(slot * DEG);
    float hw = r * 0.18f + 0.2f, L = r * 0.92f;
    float px[4] = { x - cc * L - s * hw, x + cc * L - s * hw, x + cc * L + s * hw, x - cc * L + s * hw };
    float py[4] = { y - s * L + cc * hw, y + s * L + cc * hw, y + s * L - cc * hw, y - s * L - cc * hw };
    poly(buf, px, py, 4, rgb(10, 18, 40), 230, 1.0f, SCREEN);
}

/* A wheel by formula, turned 'ang' degrees, over 'buf' (and its alpha, for
 * the still wheels of 'over'); pixels where 'hide' is opaque are skipped. */
static void draw_wheel(esq_t *c, uint16_t *buf, uint8_t *abuf, const wheel_t *w, float ang,
                       rect_t clip, const uint8_t *hide)
{
    rect_t b = r_and(r_circle(w->x, w->y, w->r_tip + 1.5f), clip);
    if (r_empty(b)) {
        return;
    }
    const uint16_t *lw = c->lut[w->kind == K_RATCHET ? M_BEVEL : w->kind == K_RING ? M_STEEL : M_WHEEL];
    const uint16_t *lp = c->lut[M_STEEL];
    float out2 = (w->r_tip + 1) * (w->r_tip + 1);
    float u0 = (ang + w->phase) / 360.0f;
    float tk = (float)w->teeth, sk = (float)w->spokes, pk = (float)w->leaves;
    float tooth_px = TAU_F / tk;
    float span = w->r_root - w->r_tip;
    for (int y = b.y0; y < b.y1; y++) {
        float dy = y + 0.5f - w->y;
        for (int x = b.x0; x < b.x1; x++) {
            int p = y * W + x;
            if (hide && hide[p] == 255) continue;
            float dx = x + 0.5f - w->x;
            float d2 = dx * dx + dy * dy;
            if (d2 > out2) continue;
            float r = sqrtf(d2);
            float a = fast_atan2(dx, -dy);
            float us = a * (1.0f / TAU_F);                  /* screen angle, turns */
            float ul = us - u0;                             /* the wheel's own */
            float e = -9;                                   /* inside distance, px */
            int part = 0;                                   /* 0 wheel, 1 pinion, 2 spring */
            /* the teeth */
            if (r > w->r_root - 1.5f) {
                float t = ul * tk;
                t -= floorf(t);
                float s = clampf((r - w->r_root) / -span, 0, 1);
                float hw = w->kind == K_RATCHET ? 0.5f - 0.42f * s : 0.27f - 0.13f * s * s;
                float off = w->kind == K_RATCHET ? t - 0.5f + 0.42f * s : fabsf(t - 0.5f);
                float ea = (hw - fabsf(off)) * tooth_px * r;
                float et = LV_MIN(ea, w->r_tip - r);
                e = LV_MAX(e, et);
            }
            /* the rim, or the whole disc for the ratchet and crown wheels */
            if (w->kind == K_RATCHET) {
                e = LV_MAX(e, w->r_root + 0.5f - r);
            } else {
                e = LV_MAX(e, LV_MIN(w->r_root + 0.5f - r, r - w->r_rim));
            }
            if (w->kind != K_RING && w->kind != K_RATCHET && r < w->r_rim + 1) {
                /* the spokes, curved, and the hub */
                float t = ul * sk + 0.5f + w->curve * (r - w->r_hub) / (w->r_rim - w->r_hub);
                t -= floorf(t);
                float es = w->spoke_w * 0.5f - fabsf(t - 0.5f) * (TAU_F / sk) * r;
                e = LV_MAX(e, LV_MIN(es, w->r_rim + 1 - r));
                e = LV_MAX(e, w->r_hub - r);
                if (e < 0.5f && w->kind == K_BARREL) {
                    /* through the cover: the mainspring's coils */
                    if (r > 11.0f) {
                        e = 3;
                        part = 2;
                    }
                } else if (e < 0.5f && w->leaves && r < w->r_pin + 0.5f) {
                    float t2 = ul * pk * 1.0f;
                    t2 -= floorf(t2);
                    float ep = LV_MIN((0.3f - fabsf(t2 - 0.5f)) * (TAU_F / pk) * r, w->r_pin - r);
                    ep = LV_MAX(ep, w->r_pin - 2.2f - r);
                    if (ep > e) {
                        e = ep;
                        part = 1;
                    }
                }
            }
            float cov = e + 0.5f;
            if (cov <= 0) continue;
            uint16_t col;
            if (part == 2) {
                /* a band coiled round the arbor: dark blued steel, each coil
                 * lit across */
                float s = (r - 11.0f) * (1.0f / 2.3f) - ul;
                s -= floorf(s);
                float l = 0.28f + 0.55f * (1 - fabsf(s - 0.5f) * 2);
                col = mix(lit(0x50607A, l * 1.4f), 0, s < 0.12f ? 160 : 0);
            } else if (part == 1) {
                col = lp[LUT_L(e < 1.0f ? 0.45f : 0.75f)];
            } else {
                int bin = (int)((us + 1.0f) * NB) & (NB - 1);
                float l = c->sun[bin] * (1.0f / 128.0f);
                if (w->kind == K_RATCHET) {
                    /* snailing: the sunburst is finer and turns with radius */
                    bin = (bin + (int)(r * 3.0f)) & (NB - 1);
                    l = 0.75f + 0.5f * (c->sun[bin] * (1.0f / 128.0f) - 0.78f) + 0.12f * sinf(r * 1.7f);
                }
                if (e < 1.2f) l *= 0.55f;                   /* the edge */
                col = lw[LUT_L(l)];
            }
            uint32_t al = cov >= 1 ? 255 : (uint32_t)(cov * 255);
            buf[p] = mix(buf[p], col, al);
            if (abuf) {
                abuf[p] = (uint8_t)(al + abuf[p] * (255 - al) / 255);
            }
        }
    }
}

/* The plate: its ring under the chapter ring, the tourbillon's seat with
 * three arms to the fixed wheel. Perlage. */
static void draw_plate(esq_t *c, int16_t *dist)
{
    prim_t ps[8];
    int n = 0;
    ps[n++] = ring(CX, CY, R_PLATE, R_RING + 0.5f);
    ps[n++] = ring(TX, TY, 54.0f, 66.0f);
    for (int i = 0; i < 3; i++) {
        float a = 30.0f + i * 120.0f;
        float x0, y0, x1, y1;
        polar(TX, TY, 56.0f, a, &x0, &y0);
        polar(TX, TY, 30.0f, a, &x1, &y1);
        ps[n++] = cap(x0, y0, x1, y1, 4.0f);
    }
    rect_t b = sdf_fill(dist, ps, n, 2.0f);
    sdf_shade(c, dist, b, c->under, NULL, M_PLATE, FIN_PERLAGE, 1.6f);
}

/* where a bridge's foot is: on the plate's ring at 'a' degrees */
static void foot(float a, float *x, float *y)
{
    polar(CX, CY, R_PLATE + 5, a, x, y);
}

/* The bridges, and everything still that is above the wheels. */
static void draw_bridges(esq_t *c, int16_t *dist)
{
    prim_t ps[16];
    int n = 0;
    float x0, y0, x1, y1;
    /* the barrel bridge: a boss over the barrel's arbor, held from the
     * plate at 11 and at 1 by two arms bowed outwards */
    ps[n++] = dsc(G.bx, G.by, 31.0f);
    for (int i = 0; i < 2; i++) {
        float sg = i ? 1.0f : -1.0f;
        foot(i ? 36.0f : 324.0f, &x1, &y1);
        polar(G.bx, G.by, 24.0f, i ? 48.0f : 312.0f, &x0, &y0);
        ps[n++] = arc3(x0, y0, (x0 + x1) * 0.5f + sg * 7.0f, (y0 + y1) * 0.5f + 2.0f, x1, y1, 8.0f);
    }
    /* the train bridge: bosses over the centre and the third wheel, an arm
     * between them, one out to 4 and one sweeping out to 8 */
    ps[n++] = dsc(CX, CY, 11.0f);
    ps[n++] = dsc(G.tx3, G.ty3, 9.5f);
    ps[n++] = cap(CX, CY, G.tx3, G.ty3, 5.5f);
    foot(116.0f, &x1, &y1);
    ps[n++] = arc3(G.tx3, G.ty3, (G.tx3 + x1) * 0.5f + 4.0f, (G.ty3 + y1) * 0.5f - 12.0f, x1, y1, 6.5f);
    foot(244.0f, &x1, &y1);
    polar(CX, CY, 9.0f, 245.0f, &x0, &y0);
    ps[n++] = arc3(x0, y0, (x0 + x1) * 0.5f + 6.0f, (y0 + y1) * 0.5f + 16.0f, x1, y1, 6.5f);
    /* the aperture's ring round the tourbillon, the seconds on it */
    ps[n++] = ring(TX, TY, RA + 0.6f, RA + 9.0f);
    rect_t b = sdf_fill(dist, ps, n, 5.0f);
    sdf_shade(c, dist, b, c->over, c->over_a, M_BRIDGE, FIN_STRIPES, 2.4f);

    /* the seconds, on the aperture's ring */
    const metal_t *m = &METALS[c->metal];
    uint16_t pc = c->metal == 3 ? hex(m->print) : rgb(28, 30, 34);
    for (int i = 0; i < 60; i++) {
        float a = i * 6.0f;
        float r0 = RA + (i % 15 == 0 ? 2.0f : i % 5 == 0 ? 3.0f : 4.6f);
        tick(c->over, TX, TY, a, r0, RA + 7.2f, i % 5 == 0 ? 1.4f : 0.8f, pc, 230, SCREEN);
    }

    /* the ratchet wheel and the crown wheel, still (they turn only when the
     * watch is wound), with their screws */
    draw_wheel(c, c->over, c->over_a, &G.ratchet, 7.0f, SCREEN, NULL);
    draw_wheel(c, c->over, c->over_a, &G.crown, 0.0f, SCREEN, NULL);
    screw(c->over, c->over_a, G.bx, G.by, 6.5f, 35.0f);
    screw(c->over, c->over_a, G.crown.x, G.crown.y, 3.6f, 70.0f);

    /* jewels: the third wheel's and the centre wheel's pivots */
    jewel(c->over, c->over_a, G.tx3, G.ty3, 3.0f);
    jewel(c->over, c->over_a, CX, CY, 3.4f);

    /* screws at the bridges' feet */
    static const float sa[] = { 324, 36, 116, 244 };
    for (int i = 0; i < 4; i++) {
        float x, y;
        polar(CX, CY, R_PLATE - 1, sa[i], &x, &y);
        screw(c->over, c->over_a, x, y, 4.0f, sa[i] * 1.7f);
    }
}

/* 'still' in a box: 'under' and the slow wheels at their states. */
static float wheel_angle(int which, int32_t st)
{
    switch (which) {
    case WH_BARREL: return -st * 0.75f;            /* 0.75 degree a minute */
    case WH_CENTER: return st * 1.0f;              /* the minute hand's */
    case WH_THIRD:  return -st * 1.5f;             /* 240 steps in 7.5 min */
    default:        return 0;
    }
}

static void still_box(esq_t *c, rect_t r)
{
    r = r_and(r, SCREEN);
    if (r_empty(r)) {
        return;
    }
    for (int y = r.y0; y < r.y1; y++) {
        memcpy(c->still + y * W + r.x0, c->under + y * W + r.x0, (size_t)(r.x1 - r.x0) * 2);
    }
    for (int i = 0; i < WH_N; i++) {
        draw_wheel(c, c->still, NULL, &G.wh[i], wheel_angle(i, c->wst[i]), r, c->over_a);
    }
}

static rect_t wheel_box(int i)
{
    return r_circle(G.wh[i].x, G.wh[i].y, G.wh[i].r_tip + 2);
}

/* -------------------------------------------------------------------------- */
/* The tourbillon's textures                                                  */
/* -------------------------------------------------------------------------- */

static float SINT[NB], COST[NB];

static inline uint32_t texel(uint16_t col, uint32_t a)
{
    return a ? (a << 16) | col : 0;
}

/* over: t on top of what is in *dst (straight alpha) */
static inline void tx_over(uint32_t *dst, uint16_t col, float cov)
{
    if (cov <= 0) return;
    uint32_t a = cov >= 1 ? 255 : (uint32_t)(cov * 255);
    uint32_t d = *dst, da = d >> 16;
    if (a == 255 || da == 0) {
        *dst = texel(col, a);
        return;
    }
    uint32_t oa = a + da * (255 - a) / 255;
    /* the colour weighted by what each brings */
    uint16_t oc = mix((uint16_t)d, col, a * 255 / (oa ? oa : 1));
    *dst = texel(oc, oa);
}

/* An arm of the cage: centred on angle 'a0' (degrees), from r0 to r1, its
 * half width w0 to w1, bent by 'bend' degrees at the outer end. */
static inline float arm_c(float r, float a0, float r0, float r1, float bend)
{
    float t = clampf((r - r0) / (r1 - r0), 0, 1);
    return a0 + bend * t * t;
}

/* An arm on one row: its centre angle, half width and how far in from its
 * ends, worked out once a row instead of once a texel. */
typedef struct {
    float c, hw, lim;
    bool  on;
} rarm_t;

static rarm_t rarm(float r, float a0, float r0, float r1, float w0, float w1, float bend)
{
    rarm_t m = { 0, 0, 0, false };
    if (r < r0 - 1 || r > r1 + 1) return m;
    float t = (r - r0) / (r1 - r0);
    m.c = arm_c(r, a0, r0, r1, bend);
    m.hw = w0 + (w1 - w0) * t;
    m.lim = LV_MIN(r - r0 + 1, r1 + 1 - r);
    m.on = true;
    return m;
}

static inline float rarm_e(const rarm_t *m, float a, float r)
{
    if (!m->on) return -9;
    float d = a - m->c;
    if (d > 180.0f) d -= 360.0f;
    else if (d < -180.0f) d += 360.0f;
    return LV_MIN(m->hw - fabsf(d) * DEG * r, m->lim);
}

/* Which texels of a row are worth working out: a row of marks, set by
 * what may reach them. Angles in radians, clockwise from 12. */
static void mark_range(uint8_t *mk, float a0, float a1)
{
    int b0 = (int)floorf(a0 * (NB / TAU_F)) - 1, b1 = (int)ceilf(a1 * (NB / TAU_F)) + 1;
    if (b1 - b0 >= NB) {
        memset(mk, 1, NB);
        return;
    }
    for (int b = b0; b <= b1; b++) mk[b & (NB - 1)] = 1;
}

/* a disc (cx, cy, R) of the cage's frame, on the row of radius rr */
static void mark_disc(uint8_t *mk, float rr, float cx, float cy, float R)
{
    float pr = sqrtf(cx * cx + cy * cy), R1 = R + 1.5f;
    if (rr < pr - R1 || rr > pr + R1) return;
    if (pr <= R1 || rr < 1.0f) {
        memset(mk, 1, NB);
        return;
    }
    float cs = (rr * rr + pr * pr - R1 * R1) / (2 * rr * pr);
    float half = cs <= -1 ? PI_F : cs >= 1 ? 0.0f : acosf(cs);
    float pa = fast_atan2(cx, -cy);
    mark_range(mk, pa - half, pa + half);
}

/* an arm, centred on 'c' degrees at this radius, 'hw' px half wide */
static void mark_arm(uint8_t *mk, float rr, float c, float hw)
{
    float h = (hw + 1.5f) / LV_MAX(rr, 1.0f);
    mark_range(mk, c * DEG - h, c * DEG + h);
}

/* the lower frame of the cage: its ring and three arms between the upper
 * ones, under the balance */
#define LO_ARM(k)   (60.0f + (k) * 120.0f)
static void build_lo(esq_t *c)
{
    const uint16_t *lc = c->lut[M_CAGE];
    uint8_t mk[NB];
    memset(c->t_lo, 0, CAGE_ROWS4 * NB * 4);
    for (int ri = 6; ri < CAGE_ROWS; ri++) {
        float r = ri + 0.5f;
        /* the ring is the same all round: once a row */
        float er = LV_MIN(r - 51.0f, 56.5f - r);
        if (er > -0.5f) {
            uint32_t rt = 0;
            tx_over(&rt, lc[LUT_L(er < 1.0f ? 0.4f : 0.72f)], er + 0.5f);
            for (int fj = 0; fj < NB; fj++) c->t_lo[TIX(ri, fj, LG_NB)] = rt;
        }
        memset(mk, 0, NB);
        for (int k = 0; k < 3; k++) mark_arm(mk, r, LO_ARM(k), 4.2f);
        rarm_t am[3];
        for (int k = 0; k < 3; k++) am[k] = rarm(r, LO_ARM(k), 7.0f, 56.5f, 1.6f, 3.0f, 0);
        for (int fj = 0; fj < NB; fj++) {
            if (!mk[fj]) continue;
            float a = (fj + 0.5f) * (360.0f / NB);
            float e = -9;
            for (int k = 0; k < 3; k++) {
                e = LV_MAX(e, rarm_e(&am[k], a, r));
            }
            e = LV_MAX(e, LV_MIN(r - 51.0f, 56.5f - r));
            if (e <= -0.5f) continue;
            float l = e < 1.0f ? 0.4f : 0.72f;
            uint32_t *t = &c->t_lo[TIX(ri, fj, LG_NB)];
            *t = 0;
            tx_over(t, lc[LUT_L(l)], e + 0.5f);
        }
    }
}

/* The escapement in state s (0..5): the escape wheel 12 s degrees on, the
 * pallet to one side or the other. Into its patch, over the lower frame. */
static void build_patch(esq_t *c, int s)
{
    int fw = G.patch_fw;
    uint32_t *pt = c->t_patch + (size_t)s * (G.patch_r1 - G.patch_r0) * fw;
    const uint16_t *lw = c->lut[M_WHEEL], *lp = c->lut[M_STEEL];
    uint16_t ruby = hex(C_RUBY), hole = rgb(40, 0, 8);
    float ea = G.esc_a * DEG;
    float ex = G.esc_d * sinf(ea), ey = -G.esc_d * cosf(ea);
    float px = G.pal_d * sinf(ea), py = -G.pal_d * cosf(ea);
    float fl = G.pal_d - 4.5f;                  /* the fork's length */
    float fx = (G.pal_d - fl * 0.5f) * sinf(ea), fy = -(G.pal_d - fl * 0.5f) * cosf(ea);
    float esc_rot = s * 12.0f;                  /* degrees, turning anticlockwise in the cage */
    float pal_rot = (s & 1) ? 5.0f : -5.0f;
    /* the pallet's frame: +u from its arbor towards the escape wheel */
    float pa = ea + pal_rot * DEG;
    float ux = sinf(pa), uy = -cosf(pa);
    float vx = -uy, vy = ux;
    float re_tip = G.esc_tip, k = G.esc_tip / 10.5f;
    float ue_d = G.esc_d - G.pal_d;             /* the escape arbor, in the pallet's frame */
    /* the stones: on the escape wheel's circle, 30 degrees each side */
    float su = ue_d - (re_tip - 0.8f) * 0.866f, sv = (re_tip - 0.8f) * 0.5f;
    uint8_t mk[NB];
    for (int ri = G.patch_r0; ri < G.patch_r1; ri++) {
        float r = ri + 0.5f;
        uint32_t *row = pt + (ri - G.patch_r0) * fw;
        for (int q = 0; q < fw; q++) {
            row[q] = c->t_lo[TIX(ri, (G.patch_f0 + q) & (NB - 1), LG_NB)];
        }
        memset(mk, 0, NB);
        mark_disc(mk, r, ex, ey, re_tip + 0.5f);
        mark_disc(mk, r, px, py, 9.5f);
        mark_disc(mk, r, fx, fy, fl * 0.5f + 3.0f);
        for (int q = 0; q < fw; q++) {
            int fj = (G.patch_f0 + q) & (NB - 1);
            if (!mk[fj]) continue;
            uint32_t *t = row + q;
            float x = r * SINT[fj], y = -r * COST[fj];
            /* the escape wheel: 15 club teeth, 5 spokes */
            float dx = x - ex, dy = y - ey;
            float d2 = dx * dx + dy * dy;
            if (d2 < (re_tip + 1) * (re_tip + 1)) {
                float re = sqrtf(d2);
                float ue = fast_atan2(dx, -dy) * (1.0f / TAU_F) + esc_rot / 360.0f;
                float e = -9;
                float root = re_tip - 2.4f * k;
                if (re > root - 0.5f) {
                    float tt = ue * 15.0f;
                    tt -= floorf(tt);
                    float sr = clampf((re - root) / (re_tip - root), 0, 1);
                    /* a tooth leaning back, wider at its club */
                    float c0 = 0.25f + 0.22f * sr, hw = 0.08f + 0.10f * sr * sr;
                    float ec = (hw - fabsf(tt - c0)) * (TAU_F / 15.0f) * re;
                    e = LV_MAX(e, LV_MIN(ec, re_tip - re));
                }
                e = LV_MAX(e, LV_MIN(root + 0.2f - re, re - (root - 1.6f * k)));
                if (re < root - 1.2f * k) {
                    float ts = ue * 5.0f;
                    ts -= floorf(ts);
                    e = LV_MAX(e, LV_MIN(0.8f * k - fabsf(ts - 0.5f) * (TAU_F / 5.0f) * re, root - 1.2f * k - re));
                    e = LV_MAX(e, 2.8f - re);
                }
                if (e > -0.5f) {
                    tx_over(t, lw[LUT_L(e < 0.9f ? 0.55f : 1.0f)], e + 0.5f);
                }
            }
            /* the pallet: two arms with their stones, and the fork */
            float qx = x - px, qy = y - py;
            float u = qx * ux + qy * uy, v = qx * vx + qy * vy;
            if (u > -fl - 3 && u < 11.0f && fabsf(v) < 11.0f) {
                float e = -9, es = -9;
                for (int sg = -1; sg <= 1; sg += 2) {
                    /* the arm, out to its stone */
                    float bx = su - 0.6f, by = (sv - 0.4f) * sg;
                    float t2 = clampf((u * bx + v * by) / (bx * bx + by * by), 0, 1);
                    float ddx = u - bx * t2, ddy = v - by * t2;
                    e = LV_MAX(e, 1.45f - sqrtf(ddx * ddx + ddy * ddy));
                    /* the stone: a little bar pointing at the escape wheel's arbor */
                    float au = u - su, av = v - sv * sg;
                    float nx = ue_d - su, ny = -sv * sg, nl = sqrtf(nx * nx + ny * ny);
                    nx /= nl; ny /= nl;
                    float along = au * nx + av * ny, across = -au * ny + av * nx;
                    es = LV_MAX(es, LV_MIN(2.0f - fabsf(along + 0.4f), 0.95f - fabsf(across)));
                }
                if (u < 0) {
                    /* the fork, towards the balance's roller, and its horns */
                    float ef = LV_MIN(0.9f - fabsf(v), LV_MIN(u + fl, -u + 1.0f));
                    e = LV_MAX(e, ef);
                    float hu = u + fl - 1.2f;
                    e = LV_MAX(e, LV_MIN(1.2f - fabsf(hu), LV_MIN(2.4f - fabsf(v), fabsf(v) - 0.7f)));
                }
                e = LV_MAX(e, 2.3f - sqrtf(u * u + v * v));
                if (e > -0.5f) {
                    tx_over(t, lp[LUT_L(e < 0.9f ? 0.55f : 1.15f)], e + 0.5f);
                }
                if (es > -0.5f) {
                    tx_over(t, es > 0.6f ? lit(C_RUBY, 1.25f) : ruby, es + 0.5f);
                }
                /* its arbor's jewel */
                float jd = sqrtf(u * u + v * v);
                if (jd < 1.9f) {
                    tx_over(t, jd < 0.6f ? hole : ruby, 1.9f - jd + 0.5f);
                }
            }
        }
    }
}

/* The upper bridge of the cage: its ring, three lyre arms to the balance's
 * jewel, blued screws, the seconds pointer, the escape wheel's cock, the
 * hairspring's stud. */
#define HI_R0       6.0f
#define HI_R1       53.0f
#define HI_BEND     16.0f
#define STUD_R      19.6f
static void build_hi(esq_t *c)
{
    const uint16_t *lc = c->lut[M_CAGE], *ls = c->lut[M_SCREW], *lg = c->lut[M_CHATON];
    uint16_t ruby = hex(C_RUBY), hole = rgb(40, 0, 8);
    memset(c->t_hi, 0, CAGE_ROWS4 * NB * 4);
    /* the ring's bevels by angle: the outer one faces out, the inner in */
    uint16_t *bev = malloc(2 * NB * sizeof(uint16_t));
    if (!bev) {
        return;
    }
    for (int fj = 0; fj < NB; fj++) {
        float nx = SINT[fj], ny = -COST[fj];
        bev[fj] = lc[LUT_L(metal_light(nx * 0.7f, ny * 0.7f, 0.7f))];
        bev[NB + fj] = lc[LUT_L(metal_light(-nx * 0.7f, -ny * 0.7f, 0.7f))];
    }
    float ea = G.esc_a * DEG;
    float ex = G.esc_d * sinf(ea), ey = -G.esc_d * cosf(ea);
    float ka = (G.esc_a + 26.0f) * DEG;
    float kx = 54.0f * sinf(ka), ky = -54.0f * cosf(ka);
    float sta = G.stud_a * DEG;
    float stx = STUD_R * sinf(sta), sty = -STUD_R * cosf(sta);
    float inv_kb = 1.0f / ((ex - kx) * (ex - kx) + (ey - ky) * (ey - ky));
    uint8_t mk[NB];
    for (int ri = 0; ri < CAGE_ROWS; ri++) {
        float r = ri + 0.5f;
        /* what depends on the radius alone, all round: the ring, the centre's
         * ring and its jewel. The same rules as below, without the rest. */
        {
            float er = LV_MIN(r - 52.0f, 57.0f - r), ec = LV_MIN(r - 2.6f, 6.2f - r);
            float e_all = LV_MAX(er, ec);
            if (e_all > -0.5f || r < 4.6f) {
                const uint16_t *bv = bev + (r > 54.5f ? 0 : NB);
                bool bevel = er >= ec && er < 1.4f;
                uint16_t flat = lc[LUT_L(e_all < 0.9f ? 0.55f : er >= ec ? 1.05f : 1.2f)];
                for (int fj = 0; fj < NB; fj++) {
                    uint32_t t = 0;
                    if (e_all > -0.5f) tx_over(&t, bevel ? bv[fj] : flat, e_all + 0.5f);
                    if (r < 4.6f) {
                        if (r < 3.4f) tx_over(&t, r < 0.8f ? hole : ruby, 3.4f - r + 0.5f);
                        else tx_over(&t, lg[LUT_L(1.2f)], 4.6f - r + 0.5f);
                    }
                    c->t_hi[TIX(ri, fj, LG_NB)] = t;
                }
            }
        }
        memset(mk, 0, NB);
        for (int k = 0; k < 3; k++) mark_arm(mk, r, arm_c(r, k * 120.0f, HI_R0, HI_R1, HI_BEND), 2.8f);
        mark_disc(mk, r, (kx + ex) * 0.5f, (ky + ey) * 0.5f,
                  sqrtf((kx - ex) * (kx - ex) + (ky - ey) * (ky - ey)) * 0.5f + 3.0f);
        mark_disc(mk, r, stx, sty, 2.5f);
        mark_arm(mk, r, arm_c(r, G.stud_a, STUD_R, 30.0f, -12.0f), 1.0f);
        if (r > 50.0f) {
            mark_range(mk, -8.0f * DEG, 8.0f * DEG);                /* the pointer */
            for (int k = 0; k < 3; k++) {                           /* the screws */
                mark_range(mk, (60.0f + k * 120.0f - 4.5f) * DEG, (60.0f + k * 120.0f + 4.5f) * DEG);
            }
        }
        rarm_t am[3], sm = rarm(r, G.stud_a, STUD_R, 30.0f, 1.0f, 1.0f, -12.0f);
        for (int k = 0; k < 3; k++) am[k] = rarm(r, k * 120.0f, HI_R0, HI_R1, 1.3f, 2.8f, HI_BEND);
        for (int fj = 0; fj < NB; fj++) {
            if (!mk[fj]) continue;
            float a = (fj + 0.5f) * (360.0f / NB);
            float x = r * SINT[fj], y = -r * COST[fj];
            uint32_t *t = &c->t_hi[TIX(ri, fj, LG_NB)];
            *t = 0;
            float e = -9;
            /* the ring, a polished band with a bevel each side */
            float er = LV_MIN(r - 52.0f, 57.0f - r);
            /* the arms: lyres, bent toward their tips */
            for (int k = 0; k < 3; k++) {
                e = LV_MAX(e, rarm_e(&am[k], a, r));
            }
            /* the escape wheel's cock, from the ring to its arbor */
            {
                float bx = ex - kx, by = ey - ky;
                float tt = clampf(((x - kx) * bx + (y - ky) * by) * inv_kb, 0, 1);
                float qx = x - kx - bx * tt, qy = y - ky - by * tt;
                float q2 = qx * qx + qy * qy;
                if (q2 < 3.0f * 3.0f) e = LV_MAX(e, 2.2f - sqrtf(q2));
                float dx = x - ex, dy = y - ey;
                q2 = dx * dx + dy * dy;
                if (q2 < 4.0f * 4.0f) e = LV_MAX(e, 3.2f - sqrtf(q2));
            }
            /* the stud, and its arm out to the bridge's */
            if (r > STUD_R - 3 && r < 31.0f) {
                float dx = x - stx, dy = y - sty;
                float q2 = dx * dx + dy * dy;
                if (q2 < 3.0f * 3.0f) e = LV_MAX(e, 1.9f - sqrtf(q2));
                e = LV_MAX(e, rarm_e(&sm, a, r));
            }
            /* the centre: a ring round the balance's jewel */
            e = LV_MAX(e, LV_MIN(r - 2.6f, 6.2f - r));
            float e_all = LV_MAX(e, er);
            if (e_all > -0.5f) {
                float l;
                if (er >= e && er < 1.4f) {
                    /* the ring's bevels: the outer faces out, the inner in */
                    float nx = SINT[fj], ny = -COST[fj];
                    float sg = r > 54.5f ? 1.0f : -1.0f;
                    l = metal_light(nx * 0.7f * sg, ny * 0.7f * sg, 0.7f);
                } else if (e_all < 0.9f) {
                    l = 0.55f;
                } else {
                    l = er >= e ? 1.05f : 1.2f;
                }
                tx_over(t, lc[LUT_L(l)], e_all + 0.5f);
            }
            /* the pointer: arm 0 ends in a blued arrow at the scale */
            float d0 = a > 180 ? a - 360 : a;
            if (r > 50.0f && fabsf(d0) < 8.0f) {
                float hw = (57.8f - r) * 0.55f;
                float ep = LV_MIN(hw - fabsf(d0) * DEG * r, 57.8f - r);
                if (ep > -0.5f) {
                    tx_over(t, ls[LUT_L(1.0f + 0.3f * (d0 < 0 ? 1 : -1))], ep + 0.5f);
                }
            }
            /* blued screws on the ring, between the arms */
            float d60 = r > 50.0f ? a - 60.0f - 120.0f * floorf((a - 60.0f) / 120.0f + 0.5f) : 99.0f;
            if (fabsf(d60) < 4.5f) {
                for (int k = 0; k < 3; k++) {
                    float sa = (60.0f + k * 120.0f) * DEG;
                    float dx = x - 54.5f * sinf(sa), dy = y + 54.5f * cosf(sa);
                    float dd = sqrtf(dx * dx + dy * dy);
                    if (dd < 3.0f) {
                        float nz = sqrtf(LV_MAX(0.0f, 1 - dd * dd / 9.0f));
                        float l = metal_light(dx / 3.0f * 0.8f, dy / 3.0f * 0.8f, nz);
                        uint16_t col = fabsf(dx * 0.6f - dy * 0.8f) < 0.5f ? rgb(10, 18, 40) : ls[LUT_L(l)];
                        tx_over(t, col, 2.5f - dd + 0.5f);
                    }
                }
            }
            /* the jewels: the balance's, the escape wheel's */
            if (r < 4.6f) {
                if (r < 3.4f) tx_over(t, r < 0.8f ? hole : ruby, 3.4f - r + 0.5f);
                else tx_over(t, lg[LUT_L(1.2f)], 4.6f - r + 0.5f);
            }
            {
                float dx = x - ex, dy = y - ey;
                float q2 = dx * dx + dy * dy;
                if (q2 < 2.5f * 2.5f) {
                    float dd = sqrtf(q2);
                    tx_over(t, dd < 0.6f ? hole : ruby, 1.9f - dd + 0.5f);
                }
            }
        }
    }
    free(bev);
}

/* The balance, sharp: a rim with sixteen screws, two arms, a roller under
 * the hub. 180-degree symmetric: BAL_BINS columns are half a turn. Then the
 * blurred levels, along the angle: half widths in bins. */
#define BAL_RIM0    20.8f
#define BAL_RIM1    25.0f
#define BAL_SCREW   26.4f
static const int BAL_BLUR[NBL] = { 0, 5, 14, 36, 90, 256 };
static int bal_cols(int lv) { return lv < 2 ? BAL_BINS : BAL_BINS / 4; }
static int bal_lg(int lv) { return lv < 2 ? 9 : 7; }

static void build_balance(esq_t *c)
{
    uint32_t *t0 = c->t_bal[0];
    const uint16_t *lb = c->lut[M_BALANCE], *lg = c->lut[M_CHATON];
    memset(t0, 0, BAL_ROWS4 * BAL_BINS * 4);
    for (int ri = 0; ri < BAL_ROWS; ri++) {
        float r = ri + 0.5f;
        for (int fj = 0; fj < BAL_BINS; fj++) {
            float a = (fj + 0.5f) * (360.0f / NB);           /* 0..180 */
            uint32_t *t = &t0[TIX(ri, fj, 9)];
            float er = LV_MIN(r - BAL_RIM0, BAL_RIM1 - r);
            float d = a > 90 ? 180 - a : a;
            float ea = LV_MIN(2.1f - d * DEG * r, BAL_RIM0 + 1 - r);
            float eh = 4.6f - r;                              /* the hub and roller */
            float e = LV_MAX(LV_MAX(er, ea), eh);
            if (e > -0.5f) {
                float l = e < 0.9f ? 0.6f : (er >= ea ? 1.05f + 0.35f * (BAL_RIM1 - r) / (BAL_RIM1 - BAL_RIM0) : 1.25f);
                if (eh >= e && r < 2.6f) l = 1.5f;
                tx_over(t, lb[LUT_L(l)], e + 0.5f);
            }
            /* sixteen screws: every 22.5 degrees, on the rim's outside */
            if (r > BAL_RIM1 - 1) {
                float sa = a - 22.5f * floorf(a / 22.5f + 0.5f);
                float dx = sa * DEG * BAL_SCREW, dy = r - BAL_SCREW;
                float dd = sqrtf(dx * dx + dy * dy);
                if (dd < 2.2f) {
                    tx_over(t, lg[LUT_L(dd < 0.9f ? 1.55f : 1.0f)], 1.7f - dd + 0.5f);
                }
            }
        }
    }
    /* the blurs: a box along the angle on the colours weighted by alpha,
     * from one set of running sums a row */
    float *acc = malloc((BAL_BINS + 1) * 4 * sizeof(float));
    if (!acc) {
        return;
    }
    for (int ri = 0; ri < BAL_ROWS; ri++) {
        acc[0] = acc[1] = acc[2] = acc[3] = 0;
        for (int i = 0; i < BAL_BINS; i++) {
            uint32_t v = t0[TIX(ri, i, 9)];
            float a = (float)(v >> 16);
            uint16_t col = (uint16_t)v;
            float *o = acc + (i + 1) * 4, *p = acc + i * 4;
            o[0] = p[0] + a;
            o[1] = p[1] + a * ((col >> 11) & 31);
            o[2] = p[2] + a * ((col >> 5) & 63);
            o[3] = p[3] + a * (col & 31);
        }
        const float *tot = acc + BAL_BINS * 4;
        for (int lv = 1; lv < NBL; lv++) {
            int h = BAL_BLUR[lv], cols = bal_cols(lv), step = BAL_BINS / cols, lg = bal_lg(lv);
            uint32_t *tl = c->t_bal[lv];
            for (int q = 0; q < cols; q++) {
                int ctr = q * step + step / 2;
                int n = 2 * h + 1;
                float sm[4];
                if (n >= BAL_BINS) {
                    for (int z = 0; z < 4; z++) sm[z] = tot[z];
                    n = BAL_BINS;
                } else {
                    int l0 = ((ctr - h) % BAL_BINS + BAL_BINS) % BAL_BINS, l1 = l0 + n;
                    for (int z = 0; z < 4; z++) {
                        sm[z] = l1 <= BAL_BINS ? acc[l1 * 4 + z] - acc[l0 * 4 + z]
                                               : tot[z] - acc[l0 * 4 + z] + acc[(l1 - BAL_BINS) * 4 + z];
                    }
                }
                uint32_t a = (uint32_t)(sm[0] / n + 0.5f);
                uint32_t out = 0;
                if (a > 0 && sm[0] > 0) {
                    float inv = 1.0f / sm[0];
                    uint16_t col = (uint16_t)(((uint32_t)(sm[1] * inv + 0.5f) << 11) |
                                              ((uint32_t)(sm[2] * inv + 0.5f) << 5) |
                                              (uint32_t)(sm[3] * inv + 0.5f));
                    out = texel(col, a > 255 ? 255 : a);
                }
                tl[TIX(ri, q, lg)] = out;
            }
        }
    }
    free(acc);
}

/* every pixel of the aperture's box: its radius (16ths) and angle (4096ths) */
static void build_polar(esq_t *c)
{
    for (int y = 0; y < CB; y++) {
        float dy = y + 0.5f - RA;
        for (int x = 0; x < CB; x++) {
            float dx = x + 0.5f - RA;
            float r2 = dx * dx + dy * dy;
            uint32_t v = 0xFFFFFFFFu;
            if (r2 < RA * RA) {
                float r = sqrtf(r2);
                float a = fast_atan2(dx, -dy);
                int f = (int)(a * (4096 / TAU_F) + 4096) & 4095;
                v = ((uint32_t)(r * 16.0f) << 16) | (uint32_t)f;
            }
            c->pol[y * CB + x] = v;
        }
    }
}

static const rect_t CAGE_BOX = { TX - RA, TY - RA, TX + RA, TY + RA };

static void patch_need(esq_t *c)
{
    int s = c->beat % 6;
    if (!(c->patch_ok & (1u << s))) {
        build_patch(c, s);
        c->patch_ok |= (uint8_t)(1u << s);
    }
}

/* -------------------------------------------------------------------------- */
/* A frame of the aperture                                                    */
/* -------------------------------------------------------------------------- */

static inline uint16_t over_tx(uint16_t v, uint32_t t)
{
    uint32_t a = t >> 16;
    if (!a) return v;
    if (a >= 255) return (uint16_t)t;
    return mix(v, (uint16_t)t, a);
}

/* the hairspring: 6 coils from r 4.6 to 18.2, its outer end at the stud */
#define SP_IN       (4.6f * 16)
#define SP_OUT      (18.2f * 16)
#define SP_COILS    6.0f

/* The aperture's pixels within 'r' and within 'rmax16' (16ths of a px) of
 * its centre, over 'base' (the canvas already holding 'still', or 'still'
 * itself), into the canvas; with 'over', what of 'over' falls there too
 * (the ring's shadow on the cage). */
static void cage_render(esq_t *c, rect_t r, const uint16_t *base, int rmax16, bool with_over)
{
    rect_t b = r_and(r, CAGE_BOX);
    if (r_empty(b) || !c->t_lo) {
        return;
    }
    const uint32_t *lo = c->t_lo, *hi = c->t_hi;
    patch_need(c);
    int ps = c->beat % 6;
    const uint32_t *patch = c->t_patch + (size_t)ps * (G.patch_r1 - G.patch_r0) * G.patch_fw;
    int lv = c->bal_lv;
    const uint32_t *bal = c->t_bal[lv];
    int bshift = lv < 2 ? 0 : 2, blg = bal_lg(lv);
    int cage = c->cage_b, balb = c->bal_b;
    int pr0 = G.patch_r0, pr1 = G.patch_r1, pf0 = G.patch_f0, pfw = G.patch_fw;
    /* the hairspring, in 65536ths of a turn: where the coil crosses radius
     * r (16ths) is u0 + (r - in) * kr + theta * (out - r) / (out - in) */
    int32_t u0 = (int32_t)((G.stud_a / 360.0f - SP_COILS) * 65536.0f);
    float kr = 65536.0f * SP_COILS / (SP_OUT - SP_IN);
    float kt = (float)c->spring_t / (SP_OUT - SP_IN);
    float pitch16 = (SP_OUT - SP_IN) / SP_COILS;             /* 16ths of a px */
    float blur = (float)c->spring_blur / 65536.0f;          /* turns, at the inner end */
    uint16_t spc = c->lut[M_SPRING][LUT_L(0.85f)];
    for (int y = b.y0; y < b.y1; y++) {
        const uint32_t *pr = c->pol + (y - CAGE_BOX.y0) * CB - CAGE_BOX.x0;
        uint16_t *row = c->big + y * W;
        const uint16_t *brow = base + y * W;
        const uint8_t *arow = c->over_a + y * W;
        const uint16_t *orow = c->over + y * W;
        for (int x = b.x0; x < b.x1; x++) {
            uint32_t pe = pr[x];
            int r16 = (int)(pe >> 16);
            if (pe == 0xFFFFFFFFu || r16 >= rmax16) continue;
            int f12 = (int)(pe & 0xFFFF);
            int ri = r16 >> 4, f = f12 >> 2;
            uint16_t v = brow[x];
            if (ri >= CAGE_ROWS) {
                goto out;
            }
            int fc = (f - cage) & (NB - 1);
            /* the cage's bridge first: where it is opaque nothing under it counts */
            uint32_t th = hi[TIX(ri, fc, LG_NB)];
            if ((th >> 16) >= 255) {
                v = (uint16_t)th;
                goto out;
            }
            {
                int k = (fc - pf0) & (NB - 1);
                uint32_t t = (ri >= pr0 && ri < pr1 && k < pfw) ? patch[(ri - pr0) * pfw + k] : lo[TIX(ri, fc, LG_NB)];
                v = over_tx(v, t);
                if (r16 > SP_IN - 16 && r16 < SP_OUT + 16) {
                    int u = (fc << 6) | ((f12 & 3) << 4);              /* 65536ths */
                    float rr = (float)(r16 - SP_IN);
                    float frac = (SP_OUT - r16) / (SP_OUT - SP_IN);
                    int32_t us = u0 + (int32_t)(rr * kr) + (int32_t)(kt * (SP_OUT - r16));
                    int16_t dd = (int16_t)(u - us);
                    float dist = fabsf((float)dd) * (1.0f / 65536.0f) * pitch16 * (1.0f / 16.0f);
                    float bl = blur * frac * pitch16 * (1.0f / 16.0f);
                    float hw = 0.55f + bl * 0.5f;
                    float cov = (hw + 0.5f - dist) / (1.0f + bl);
                    if (r16 < SP_IN) cov -= (SP_IN - r16) / 16.0f;
                    if (r16 > SP_OUT) cov -= (r16 - SP_OUT) / 16.0f;
                    if (cov > 0) {
                        v = mix(v, spc, cov >= 1 ? 230 : (uint32_t)(cov * 230));
                    }
                }
                /* the balance over its hairspring */
                if (ri < BAL_ROWS) {
                    int fb = ((f - balb) & (BAL_BINS - 1)) >> bshift;
                    v = over_tx(v, bal[TIX(ri, fb, blg)]);
                }
                v = over_tx(v, th);
            }
        out:
            if (with_over && arow[x]) {
                v = mix(v, orow[x], arow[x]);
            }
            row[x] = v;
        }
    }
}

/* -------------------------------------------------------------------------- */
/* The hands                                                                  */
/* -------------------------------------------------------------------------- */

typedef struct {
    float cx, cy, s, c;
} frame_t;

static inline frame_t hframe(float cx, float cy, float a)
{
    frame_t f = { cx, cy, sinf(a * DEG), -cosf(a * DEG) };
    return f;
}

static inline void hpt(const frame_t *f, float u, float v, float *x, float *y)
{
    *x = f->cx + f->s * u - f->c * v;
    *y = f->cy + f->c * u + f->s * v;
}

#define HOUR_LEN    92.0f
#define MIN_LEN     140.0f

/* A faceted dauphine hand with a dark edge (it has to read over a movement),
 * and its shadow. */
static void hand_dauphine(uint16_t *buf, const frame_t *f, float len, float tail, float w,
                          float widest, uint32_t c24, int pass, rect_t clip)
{
    if (pass == 0) {
        float us[5] = { len, widest, -tail, -tail, widest }, vs[5] = { 0, w, w * 0.55f, -w * 0.55f, -w };
        float x[5], y[5];
        for (int i = 0; i < 5; i++) {
            hpt(f, us[i], vs[i], &x[i], &y[i]);
            x[i] += 3.0f; y[i] += 4.5f;
        }
        poly(buf, x, y, 5, 0, 150, 4.0f, clip);
        return;
    }
    /* the dark outline: the hand a little larger */
    {
        float us[5] = { len + 1.6f, widest, -tail - 1.2f, -tail - 1.2f, widest }, vs[5] = { 0, w + 1.2f, w * 0.55f + 1.2f, -w * 0.55f - 1.2f, -w - 1.2f };
        float x[5], y[5];
        for (int i = 0; i < 5; i++) hpt(f, us[i], vs[i], &x[i], &y[i]);
        poly(buf, x, y, 5, rgb(8, 8, 10), 200, 1.0f, clip);
    }
    float u[4] = { len, widest, -tail, -tail };
    float v[4] = { 0, w, w * 0.55f, 0 };
    for (int side = 0; side < 2; side++) {
        float sg = side ? -1.0f : 1.0f;
        float x[4], y[4];
        for (int i = 0; i < 4; i++) hpt(f, u[i], v[i] * sg, &x[i], &y[i]);
        float ax = -f->c * sg, ay = f->s * sg;
        uint16_t col = lit(c24, metal_light(ax * 0.7f, ay * 0.7f, 0.71f));
        poly(buf, x, y, 4, col, 255, 1.0f, clip);
    }
}

static float st_angle(int it, int32_t st)
{
    return it == IT_HOUR ? st * 0.5f : it == IT_MIN ? st * 1.0f : 0;
}

static void item_draw(esq_t *c, int it, rect_t clip, int pass)
{
    uint16_t *b = c->big;
    if (c->aod) {
        if (pass != 1) return;
        if (it == IT_HOUR || it == IT_MIN) {
            frame_t f = hframe(CX, CY, st_angle(it, c->st[it]));
            bool hr = it == IT_HOUR;
            float len = hr ? HOUR_LEN - 4 : MIN_LEN - 6, w = hr ? 5.5f : 4.5f;
            float u[5] = { len, 18, -12, -12, 18 }, v[5] = { 0, w, w * 0.5f, -w * 0.5f, -w };
            float x[5], y[5];
            for (int i = 0; i < 5; i++) hpt(&f, u[i], v[i], &x[i], &y[i]);
            poly(b, x, y, 5, hr ? rgb(96, 96, 96) : rgb(120, 120, 120), 255, 1.0f, clip);
        } else if (it == IT_CAP) {
            disc(b, NULL, CX, CY, 4.0f, rgb(110, 110, 110), 255, 1.0f, clip, false, 0);
        }
        return;
    }
    const metal_t *m = &METALS[c->metal];
    if (it == IT_HOUR || it == IT_MIN) {
        bool hr = it == IT_HOUR;
        frame_t f = hframe(CX, CY, st_angle(it, c->st[it]));
        if (pass < 2) {
            hand_dauphine(b, &f, hr ? HOUR_LEN : MIN_LEN, hr ? 16 : 20, hr ? 7.5f : 5.8f, hr ? 20 : 24,
                          m->hand, pass, clip);
        }
        return;
    }
    if (it == IT_CAP && pass == 2) {
        disc(b, NULL, CX + 1.5f, CY + 2.0f, 7.0f, 0, 100, 2.5f, clip, false, 0);
        disc(b, NULL, CX, CY, 6.0f, 0, 255, 1.0f, clip, true, m->hand);
        disc(b, NULL, CX, CY, 2.2f, 0, 255, 1.0f, clip, true, C_SCREW);
    }
}

static rect_t item_box(const esq_t *c, int it)
{
    rect_t none = { 0, 0, 0, 0 };
    if (it == IT_HOUR || it == IT_MIN) {
        bool hr = it == IT_HOUR;
        frame_t f = hframe(CX, CY, st_angle(it, c->st[it]));
        float len = hr ? HOUR_LEN : MIN_LEN, tail = hr ? 16 : 20, w = hr ? 7.5f : 5.8f, wid = hr ? 20 : 24;
        float x[5], y[5];
        hpt(&f, len + 2, 0, &x[0], &y[0]);
        hpt(&f, wid, w + 1.5f, &x[1], &y[1]);
        hpt(&f, wid, -w - 1.5f, &x[2], &y[2]);
        hpt(&f, -tail - 2, w, &x[3], &y[3]);
        hpt(&f, -tail - 2, -w, &x[4], &y[4]);
        rect_t r = r_points(x, y, 5, 2);
        if (c->aod) return r;
        for (int i = 0; i < 5; i++) { x[i] += 3.0f; y[i] += 4.5f; }
        return r_or(r, r_points(x, y, 5, 5));
    }
    if (it == IT_CAP) {
        rect_t r = { CX - 8, CY - 8, CX + 12, CY + 12 };
        return r;
    }
    return none;
}

/* -------------------------------------------------------------------------- */
/* Putting it on the screen                                                   */
/* -------------------------------------------------------------------------- */

static void aod_base(esq_t *c, rect_t r)
{
    for (int y = r.y0; y < r.y1; y++) {
        memset(c->big + y * W + r.x0, 0, (size_t)(r.x1 - r.x0) * sizeof(uint16_t));
    }
    for (int h = 0; h < 12; h++) {
        uint16_t col = h == 0 ? rgb(110, 110, 110) : rgb(70, 70, 70);
        tick(c->big, CX, CY, h * 30.0f, R_RING + 4, R_DIAL - 8, 3.0f, col, 255, r);
    }
    /* the aperture, a faint ring */
    rect_t ab = r_and(r, r_circle(TX, TY, RA + 2));
    for (int y = ab.y0; y < ab.y1; y++) {
        float dy = y + 0.5f - TY;
        for (int x = ab.x0; x < ab.x1; x++) {
            float dx = x + 0.5f - TX;
            float d = fabsf(sqrtf(dx * dx + dy * dy) - RA);
            if (d < 1.2f) {
                c->big[y * W + x] = mix(c->big[y * W + x], rgb(60, 60, 60), (uint32_t)((1.2f - d) / 1.2f * 255));
            }
        }
    }
}

static void render(esq_t *c, rect_t r)
{
    if (r_empty(r)) {
        return;
    }
    if (c->aod) {
        aod_base(c, r);
    } else {
        for (int y = r.y0; y < r.y1; y++) {
            memcpy(c->big + y * W + r.x0, c->still + y * W + r.x0, (size_t)(r.x1 - r.x0) * sizeof(uint16_t));
        }
        if (r_meet(r, CAGE_BOX)) {
            cage_render(c, r, c->big, RA * 16, false);
        }
        for (int y = r.y0; y < r.y1; y++) {
            const uint8_t *ar = c->over_a + y * W;
            const uint16_t *orow = c->over + y * W;
            uint16_t *row = c->big + y * W;
            for (int x = r.x0; x < r.x1; x++) {
                uint32_t a = ar[x];
                if (a) row[x] = mix(row[x], orow[x], a);
            }
        }
    }
    for (int pass = 0; pass < 3; pass++) {
        for (int it = 0; it < IT_N; it++) {
            if (r_meet(c->box[it], r)) {
                item_draw(c, it, r, pass);
            }
        }
    }
}

static void present(esq_t *c, rect_t r)
{
    if (r_empty(r)) {
        return;
    }
    if (c->strip[0] && aos_watchface_can_blit()) {
        int y = r.y0;
        for (; y < r.y1; y += STRIP) {
            int rows = LV_MIN(STRIP, r.y1 - y);
            uint16_t *buf = c->strip[c->flip ^= 1];
            const uint16_t *src = c->big + y * W;
            for (int i = 0; i < rows * W; i++) {
                uint16_t v = src[i];
                buf[i] = (uint16_t)((v >> 8) | (v << 8));
            }
            if (!aos_hal_display_blit(0, y, W, rows, buf)) {
                break;
            }
        }
        if (y >= r.y1) {
            return;
        }
        r.y0 = (int16_t)y;
    }
    lv_area_t a = { r.x0, r.y0, r.x1 - 1, r.y1 - 1 };
    lv_obj_invalidate_area(c->canvas, &a);
}

/* Sends just the box to the panel (columns too, x and width even), or
 * tells LVGL about it. */
static void present_box(esq_t *c, rect_t r)
{
    r.x0 &= ~1;
    r.x1 = (int16_t)((r.x1 + 1) & ~1);
    r = r_and(r, SCREEN);
    if (r_empty(r)) {
        return;
    }
    int w = r.x1 - r.x0;
    if (c->strip[0] && aos_watchface_can_blit()) {
        int per = W * STRIP / w;                    /* rows a strip holds */
        int y = r.y0;
        for (; y < r.y1; y += per) {
            int rows = LV_MIN(per, r.y1 - y);
            uint16_t *buf = c->strip[c->flip ^= 1];
            for (int j = 0; j < rows; j++) {
                const uint16_t *src = c->big + (y + j) * W + r.x0;
                uint16_t *dst = buf + j * w;
                for (int i = 0; i < w; i++) {
                    uint16_t v = src[i];
                    dst[i] = (uint16_t)((v >> 8) | (v << 8));
                }
            }
            if (!aos_hal_display_blit(r.x0, y, w, rows, buf)) {
                break;
            }
        }
        if (y >= r.y1) {
            return;
        }
        r.y0 = (int16_t)y;
    }
    lv_area_t a = { r.x0, r.y0, r.x1 - 1, r.y1 - 1 };
    lv_obj_invalidate_area(c->canvas, &a);
}

static void dirty_add(esq_t *c, rect_t r)
{
    if (r_empty(r)) {
        return;
    }
    for (int i = 0; i < c->ndirty; i++) {
        if (r_meet(c->dirty[i], r)) {
            rect_t m = r_or(c->dirty[i], r);
            c->dirty[i] = c->dirty[--c->ndirty];
            dirty_add(c, m);
            return;
        }
    }
    if (c->ndirty < (int)(sizeof(c->dirty) / sizeof(c->dirty[0]))) {
        c->dirty[c->ndirty++] = r;
    } else {
        c->dirty[0] = r_or(c->dirty[0], r);
    }
}

static void item_set(esq_t *c, int it, int32_t st)
{
    if (c->st[it] == st) {
        return;
    }
    c->st[it] = st;
    if (!c->drawn) {
        return;
    }
    rect_t old = c->box[it];
    c->box[it] = item_box(c, it);
    dirty_add(c, old);
    dirty_add(c, c->box[it]);
}

static void flush(esq_t *c)
{
    if (!c->drawn) {
        c->ndirty = 0;
        return;
    }
#ifdef AOS_SIM_BUILTIN
    uint32_t t0 = part_us();
#endif
    for (int i = 0; i < c->ndirty; i++) {
        render(c, c->dirty[i]);
    }
    /* each box on its own, its columns only */
    for (int i = 0; i < c->ndirty; i++) {
        present_box(c, c->dirty[i]);
    }
#ifdef AOS_SIM_BUILTIN
    if (c->bench && c->ndirty && !c->aod) {
        uint8_t row[H] = { 0 };
        for (int i = 0; i < c->ndirty; i++) {
            memset(row + c->dirty[i].y0, 1, (size_t)(c->dirty[i].y1 - c->dirty[i].y0));
        }
        for (int y = 0; y < H; y++) c->b_rows += row[y];
        c->b_draws++;
        c->b_us += part_us() - t0;
    }
    uint32_t t = up_ms();
    if (c->bench && t - c->b_t0 >= 5000) {
        printf("[esqueleto] %.1f draws/s, %u rows/s sent (%.0f %% of a screen a second), %.0f us a draw\n",
               c->b_draws * 1000.0 / (t - c->b_t0), (unsigned)(c->b_rows * 1000 / (t - c->b_t0)),
               100.0 * c->b_rows * 1000 / (t - c->b_t0) / H, c->b_draws ? (double)c->b_us / c->b_draws : 0.0);
        c->b_t0 = t;
        c->b_draws = c->b_rows = c->b_us = 0;
    }
#endif
    c->ndirty = 0;
}

static void repaint(esq_t *c)
{
    for (int it = 0; it < IT_N; it++) {
        c->box[it] = item_box(c, it);
    }
    c->drawn = true;
    c->drawn_beat = c->beat;
    c->ndirty = 0;
    render(c, SCREEN);
    present(c, SCREEN);
}

/* -------------------------------------------------------------------------- */
/* Drawing it all                                                             */
/* -------------------------------------------------------------------------- */

static void draw_all(esq_t *c)
{
    uint32_t t[9];
    int nt = 0;
    t[nt++] = part_us();
    palette(c);
    int16_t *dist = (int16_t *)c->big;          /* scratch, before the first frame */
    draw_dial(c);
    t[nt++] = part_us();
    draw_plate(c, dist);
    t[nt++] = part_us();
    memset(c->over, 0, W * H * 2);
    memset(c->over_a, 0, W * H);
    draw_bridges(c, dist);
    t[nt++] = part_us();
    still_box(c, SCREEN);
    t[nt++] = part_us();
    build_lo(c);
#ifdef AOS_SIM_BUILTIN
    uint32_t t_lo_us = part_us();
#endif
    build_hi(c);
#ifdef AOS_SIM_BUILTIN
    if (getenv("ESQ_PROF")) printf("[esqueleto] us: cage's lower frame %u, its bridge %u\n",
                                   (unsigned)(t_lo_us - t[nt - 1]), (unsigned)(part_us() - t_lo_us));
#endif
    t[nt++] = part_us();
    /* the escapement's state now; the other five as the beats come to them */
    c->patch_ok = 0;
    patch_need(c);
    t[nt++] = part_us();
    build_balance(c);
    t[nt++] = part_us();
    c->ready = true;
    static const char *const PART[] = { "dial", "plate", "bridges", "wheels", "cage", "escapement", "balance" };
    char parts[160];
    int at = 0;
    for (int i = 0; i < nt - 1 && at < (int)sizeof(parts); i++) {
        at += snprintf(parts + at, sizeof(parts) - at, "%s%s %u", i ? ", " : "", PART[i],
                       (unsigned)((t[i + 1] - t[i]) / 1000));
    }
    aos_hal_log("esqueleto", "movement drawn in %u ms (%s)", (unsigned)((t[nt - 1] - t[0]) / 1000), parts);
#ifdef AOS_SIM_BUILTIN
    if (getenv("ESQ_PROF")) {
        printf("[esqueleto] us:");
        for (int i = 0; i < nt - 1; i++) printf(" %s %u", PART[i], (unsigned)(t[i + 1] - t[i]));
        printf(", all %u\n", (unsigned)(t[nt - 1] - t[0]));
    }
#endif
}

/* -------------------------------------------------------------------------- */
/* Settings                                                                   */
/* -------------------------------------------------------------------------- */

static void cfg_path(char *out, size_t n)
{
    for (int i = 0; i < aos_watchface_count(); i++) {
        const aos_watchface_t *f = aos_watchface_at(i);
        const char *path = aos_watchface_path(i);
        if (f && path && strcmp(f->id, FACE_ID) == 0) {
            const char *slash = strrchr(path, '/');
            snprintf(out, n, "%.*s/" CFG_FILE, (int)(slash - path), path);
            return;
        }
    }
    snprintf(out, n, "%s/" CFG_FILE, aos_hal_path_data());
}

/* Reads the file; true if the look changed. */
static bool cfg_load(esq_t *c)
{
    int metal = 0, fondo = 0;
    bool fluid = false;
    char path[128];
    cfg_path(path, sizeof(path));
    FILE *f = fopen(path, "r");
    if (f) {
        char txt[256];
        size_t got = fread(txt, 1, sizeof(txt) - 1, f);
        fclose(f);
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
                if (strcmp(line, "metal") == 0) {
                    for (int i = 0; i < NMETALS; i++) {
                        if (strcmp(v, METALS[i].key) == 0) metal = i;
                    }
                } else if (strcmp(line, "fondo") == 0) {
                    for (int i = 0; i < NFONDOS; i++) {
                        if (strcmp(v, FONDOS[i].key) == 0) fondo = i;
                    }
                } else if (strcmp(line, "fluida") == 0) {
                    fluid = v[0] == '1';
                }
            }
            line = next;
        }
    }
#ifdef AOS_SIM_BUILTIN
    const char *e = getenv("ESQ_METAL");
    if (e) {
        for (int i = 0; i < NMETALS; i++) {
            if (strcmp(e, METALS[i].key) == 0) metal = i;
        }
    }
    e = getenv("ESQ_FONDO");
    if (e) {
        for (int i = 0; i < NFONDOS; i++) {
            if (strcmp(e, FONDOS[i].key) == 0) fondo = i;
        }
    }
    if (getenv("ESQ_FLUIDA")) fluid = true;
#endif
    c->fluid = fluid;
    bool changed = metal != c->metal || fondo != c->fondo;
    c->metal = metal;
    c->fondo = fondo;
    return changed;
}

static void now_tm(const esq_t *c, const struct tm *in, struct tm *out)
{
    *out = *in;
#ifdef AOS_SIM_BUILTIN
    if (c->shift) {
        struct tm t = *in;
        time_t s = mktime(&t) + c->shift;
        localtime_r(&s, out);
    }
#else
    (void)c;
#endif
}

/* -------------------------------------------------------------------------- */
/* Keeping it going                                                           */
/* -------------------------------------------------------------------------- */

static void wheel_set(esq_t *c, int i, int32_t st)
{
    if (c->wst[i] == st) {
        return;
    }
    rect_t b = wheel_box(i);
    c->wst[i] = st;
    if (!c->drawn || c->aod) {
        return;
    }
    still_box(c, b);
    dirty_add(c, b);
}

/* the hands and the slow wheels, from the clock */
static void update_slow(esq_t *c)
{
    if (!c->have_now) {
        return;
    }
    const struct tm *t = &c->now;
    item_set(c, IT_HOUR, (t->tm_hour % 12) * 60 + t->tm_min);
    int32_t mst = c->aod ? t->tm_min * 6 : (t->tm_min * 60 + t->tm_sec) / 10;
    item_set(c, IT_MIN, mst);
    if (c->aod) {
        return;
    }
    int32_t day_s = (t->tm_hour * 60 + t->tm_min) * 60 + t->tm_sec;
    wheel_set(c, WH_CENTER, (t->tm_min * 60 + t->tm_sec) / 10);
    /* the barrel: a turn in 8 h, a step a minute (0.75 degree) */
    wheel_set(c, WH_BARREL, (day_s / 60) % 480);
}

/* where the balance is, in degrees, at 'ms' into the minute */
static float theta_at(int32_t ms)
{
    ms %= 60000;
    if (ms < 0) ms += 60000;
    int32_t k = ms / BEAT_MS, p = ms % BEAT_MS;
    float th = AMPL_DEG * sinf(PI_F * p / BEAT_MS);
    return (k & 1) ? -th : th;
}

/* the beat and everything on it */
static void update_beats(esq_t *c)
{
    uint32_t now = up_ms();
    int32_t ep = (int32_t)time(NULL) + c->shift;
    if (ep != c->last_epoch) {
        c->last_epoch = ep;
        c->sec_up = now;
    }
    int32_t sec = ep % 60;
    if (sec < 0) sec += 60;
    int32_t into = (int32_t)(now - c->sec_up);
    if (into > 999) into = 999;
    int32_t ms = sec * 1000 + into;
    int32_t beat = ms / BEAT_MS;
    c->beat = beat;
    /* the cage: 0.75 degree a beat, the seconds */
    int cage_b = (int)floorf(beat * 0.75f * NB / 360.0f + 0.5f) & (NB - 1);
    c->cage_b = cage_b;
    /* the balance over the exposure: its range, from three looks */
    float t0 = theta_at(ms), t1 = theta_at(ms - EXPO_MS / 2), t2 = theta_at(ms - EXPO_MS);
    float lo = LV_MIN(t0, LV_MIN(t1, t2)), hi = LV_MAX(t0, LV_MAX(t1, t2));
    float mid = (lo + hi) * 0.5f, half = (hi - lo) * 0.5f * (NB / 360.0f);
    int lv = 0;
    for (int i = 1; i < NBL; i++) {
        if (half >= BAL_BLUR[i] * 0.7f) lv = i;
    }
    c->bal_lv = lv;
    c->bal_b = ((int)floorf((beat * 0.75f + mid) * NB / 360.0f + 0.5f) % NB + NB) & (NB - 1);
    c->spring_t = (int32_t)(mid / 360.0f * 65536.0f);
    c->spring_blur = (int32_t)((hi - lo) / 360.0f * 65536.0f);
    /* the third wheel: 480 steps in 7.5 minutes */
    int64_t day_ms = (int64_t)(c->now.tm_hour * 60 + c->now.tm_min) * 60000 + ms;
    wheel_set(c, WH_THIRD, (int32_t)((day_ms % 450000) * 240 / 450000));
}

/* -------------------------------------------------------------------------- */
/* The callbacks                                                              */
/* -------------------------------------------------------------------------- */

static void destroy(void *ctx);

static void *create(lv_obj_t *root)
{
    esq_t *c = calloc(1, sizeof(*c));
    if (!c) {
        return NULL;
    }
    c->root = root;
    size_t scr = W * H * sizeof(uint16_t);
    c->under = malloc(scr);
    c->still = malloc(scr);
    c->over = malloc(scr);
    c->big = malloc(scr);
    c->over_a = malloc(W * H);
    c->pol = malloc(CB * CB * 4);
    c->t_lo = malloc(CAGE_ROWS4 * NB * 4);
    c->t_hi = malloc(CAGE_ROWS4 * NB * 4);
    geo_init();
    c->t_patch = malloc((size_t)6 * (G.patch_r1 - G.patch_r0) * G.patch_fw * 4);
    bool ok = c->under && c->still && c->over && c->big && c->over_a && c->pol && c->t_lo && c->t_hi && c->t_patch;
    for (int i = 0; i < NBL; i++) {
        c->t_bal[i] = calloc((size_t)BAL_ROWS4 * bal_cols(i), 4);
        ok = ok && c->t_bal[i];
    }
    if (!ok) {
        destroy(c);
        return NULL;
    }
#ifndef AOS_SIM_BUILTIN
    for (int i = 0; i < 2; i++) {
        c->strip[i] = heap_caps_malloc(W * STRIP * sizeof(uint16_t), MALLOC_CAP_SPIRAM);
    }
    if (!c->strip[0] || !c->strip[1]) {
        heap_caps_free(c->strip[0]);
        heap_caps_free(c->strip[1]);
        c->strip[0] = c->strip[1] = NULL;
    }
#endif
    for (int i = 0; i < NB; i++) {
        float a = (i + 0.5f) * (TAU_F / NB);
        SINT[i] = sinf(a);
        COST[i] = cosf(a);
    }
    c->metal = -1;
    c->fondo = -1;
    cfg_load(c);
    c->cfg_ms = up_ms();
#ifdef AOS_SIM_BUILTIN
    c->bench = getenv("ESQ_BENCH") != NULL;
    c->dump = getenv("ESQ_DUMP");
    c->b_t0 = up_ms();
    const char *hora = getenv("ESQ_HORA");
    if (hora) {
        int hh = 0, mm = 0, ss = 0;
        struct tm t;
        aos_hal_time_now(&t);
        if (sscanf(hora, "%d:%d:%d", &hh, &mm, &ss) >= 2) {
            c->shift = ((hh - t.tm_hour) * 60 + (mm - t.tm_min)) * 60 + (ss - t.tm_sec);
        }
    }
#endif
    struct tm t0;
    aos_hal_time_now(&t0);
    now_tm(c, &t0, &c->now);
    c->have_now = true;
    c->last_epoch = (int32_t)time(NULL) + c->shift;
    c->sec_up = up_ms();
    for (int i = 0; i < IT_N; i++) c->st[i] = INT32_MIN;
    for (int i = 0; i < WH_N; i++) c->wst[i] = 0;
    update_slow(c);
    update_beats(c);

    build_polar(c);
    draw_all(c);
    c->canvas = lv_canvas_create(root);
    lv_canvas_set_buffer(c->canvas, c->big, W, H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(c->canvas, 0, 0);
    lv_obj_remove_flag(c->canvas, LV_OBJ_FLAG_CLICKABLE);
    repaint(c);
    return c;
}

static void refresh(void *ctx, const struct tm *now)
{
    esq_t *c = ctx;
    if (!c) {
        return;
    }
    now_tm(c, now, &c->now);
    c->have_now = true;
    if (!c->aod) {
        uint32_t t = up_ms();
        if (t - c->cfg_ms >= CFG_EVERY) {
            c->cfg_ms = t;
            if (cfg_load(c)) {
                draw_all(c);
                repaint(c);
                return;
            }
        }
    }
    update_slow(c);
    flush(c);
}

#ifdef AOS_SIM_BUILTIN
/* ESQ_DUMP=<dir>[,first,count]: the aperture's box of 'count' frames from
 * the 'first', each as <dir>/fNNN.ppm, to look at the movement frame by frame */
static void dump_frame(esq_t *c)
{
    int first = 20, count = 24;
    const char *comma = strchr(c->dump, ',');
    if (comma) sscanf(comma + 1, "%d,%d", &first, &count);
    int n = c->dump_n++;
    if (n < first || n >= first + count) return;
    char path[256];
    snprintf(path, sizeof(path), "%.*s/f%03d.ppm", comma ? (int)(comma - c->dump) : (int)strlen(c->dump), c->dump, n - first);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", CB, CB);
    for (int y = CAGE_BOX.y0; y < CAGE_BOX.y1; y++) {
        for (int x = CAGE_BOX.x0; x < CAGE_BOX.x1; x++) {
            uint16_t v = c->big[y * W + x];
            uint8_t px[3] = { (uint8_t)((v >> 8) & 0xF8), (uint8_t)((v >> 3) & 0xFC), (uint8_t)(v << 3) };
            fwrite(px, 1, 3, f);
        }
    }
    fclose(f);
}
#endif

static void frame(void *ctx, uint32_t dt_ms)
{
    (void)dt_ms;
    esq_t *c = ctx;
    if (!c || c->aod) {
        return;
    }
    /* 12.5 frames a second, or 25: the host's timer is set to it when the
     * face is mounted; a page that asks for less meanwhile is followed here */
    uint32_t now = up_ms();
    if (now - c->last_draw < (c->fluid ? 30u : 60u)) {
        return;
    }
    c->last_draw = now;
    update_beats(c);
    patch_need(c);
    /* Between beats only the balance's disc changes (it, its hairspring);
     * the cage, the escapement and the seconds step on the beat. */
    bool outer = c->beat != c->drawn_beat;
    rect_t box = outer ? CAGE_BOX : (rect_t){ TX - R_IN, TY - R_IN, TX + R_IN, TY + R_IN };
    if (c->ndirty || !c->drawn) {
        /* something else moved too: the full way */
        dirty_add(c, CAGE_BOX);
        flush(c);
    } else {
#ifdef AOS_SIM_BUILTIN
        uint32_t t0 = part_us();
#endif
        cage_render(c, box, c->still, (outer ? RA : R_IN) * 16, true);
        /* where a hand (or its shadow) reaches into the box, that bit again
         * the full way, hands and all */
        for (int it = 0; it < IT_N; it++) {
            rect_t m = r_and(c->box[it], box);
            if (!r_empty(m)) {
                render(c, m);
            }
        }
        present_box(c, box);
#ifdef AOS_SIM_BUILTIN
        if (getenv("ESQ_CHECK")) {
            /* the short way against the long one: the whole box again */
            static uint16_t keep[CB * CB];
            for (int y = 0; y < CB; y++) {
                memcpy(keep + y * CB, c->big + (CAGE_BOX.y0 + y) * W + CAGE_BOX.x0, CB * 2);
            }
            render(c, CAGE_BOX);
            int diff = 0;
            for (int y = 0; y < CB; y++) {
                for (int x = 0; x < CB; x++) {
                    diff += keep[y * CB + x] != c->big[(CAGE_BOX.y0 + y) * W + CAGE_BOX.x0 + x];
                }
            }
            printf("[esqueleto] check %s: %d px differ\n", outer ? "beat" : "between", diff);
        }
        if (c->bench) {
            c->b_draws++;
            c->b_rows += (uint32_t)(box.y1 - box.y0);
            c->b_us += part_us() - t0;
        }
#endif
    }
    c->drawn_beat = c->beat;
#ifdef AOS_SIM_BUILTIN
    if (c->dump) dump_frame(c);
#endif
}

static void set_aod(void *ctx, bool aod)
{
    esq_t *c = ctx;
    if (!c || c->aod == aod) {
        return;
    }
    c->aod = aod;
    if (!aod) {
        if (cfg_load(c)) {
            draw_all(c);
        }
        c->cfg_ms = up_ms();
        struct tm t;
        aos_hal_time_now(&t);
        now_tm(c, &t, &c->now);
    }
    c->drawn = false;
    for (int i = 0; i < IT_N; i++) {
        c->st[i] = INT32_MIN;
    }
    int32_t ws[WH_N];
    memcpy(ws, c->wst, sizeof(ws));
    update_slow(c);
    if (!aod) {
        /* the slow wheels may have moved while it was dark */
        update_beats(c);
        for (int i = 0; i < WH_N; i++) {
            if (ws[i] != c->wst[i]) {
                still_box(c, wheel_box(i));
            }
        }
    }
    c->st[IT_CAP] = 0;
    repaint(c);
}

static void destroy(void *ctx)
{
    esq_t *c = ctx;
    if (!c) {
        return;
    }
#ifndef AOS_SIM_BUILTIN
    if (c->strip[0]) {
        uint32_t t0 = up_ms();
        while (up_ms() - t0 < 3) {
        }
        heap_caps_free(c->strip[0]);
        heap_caps_free(c->strip[1]);
    }
#endif
    free(c->under);
    free(c->still);
    free(c->over);
    free(c->over_a);
    free(c->big);
    free(c->pol);
    free(c->t_lo);
    free(c->t_hi);
    free(c->t_patch);
    for (int i = 0; i < NBL; i++) {
        free(c->t_bal[i]);
    }
    free(c);
}

/* Whether the file asks for 25 frames a second: read when the module is
 * opened, which is when the face is mounted, so the host's timer is set to
 * the rate. (The simulator opens nothing: its timer stays at the default and
 * frame() follows the file.) */
static uint16_t frame_ms_from_cfg(void)
{
#ifdef AOS_SIM_BUILTIN
    return FRAME_FLUID;
#else
    char path[128];
    cfg_path(path, sizeof(path));
    FILE *f = fopen(path, "r");
    if (!f) {
        return FRAME_MS;
    }
    char txt[256];
    size_t got = fread(txt, 1, sizeof(txt) - 1, f);
    fclose(f);
    txt[got] = '\0';
    return strstr(txt, "fluida=1") ? FRAME_FLUID : FRAME_MS;
#endif
}

static bool esqueleto_get(aos_watchface_t *face)
{
    face->id       = FACE_ID;
    face->name     = N_("Esqueleto");
    face->create   = create;
    face->refresh  = refresh;
    face->set_aod  = set_aod;
    face->destroy  = destroy;
    face->frame    = frame;
    face->frame_ms = frame_ms_from_cfg();
    return true;
}

AOS_FACE_ENTRY(esqueleto_get);
