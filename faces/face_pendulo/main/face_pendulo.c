/*
 * AmoledOS - Péndulo, a watchface: a pendulum clock whose pendulum is real.
 *
 * The dial at the top tells the time with hands; below it, behind the glass
 * of the case's door, the pendulum swings. It is a damped pendulum worked out
 * every frame, with gravity from the accelerometer, so it always hangs
 * towards the real ground: turn the watch in your hand and the case turns
 * round a pendulum that stays plumb. A small push each time it passes the
 * bottom keeps it going, as the escapement of a real clock does, and settles
 * it on its swing; shake the watch and it is thrown about, knocks against the
 * sides of the case and calms down again over a few seconds.
 *
 * The physics, in the screen's frame (x right, y down):
 *   - the angle 'th' is measured from the screen's down, the bob to the right
 *     positive. Gravity g = (gx, gy) pulls it along its path with
 *     K (gx cos th - gy sin th); K = pi^2 a g, a beat a second standing up.
 *     A watch tilted back has less gravity in its plane, and a slower beat:
 *     flat on the table there is none, and the clock stops, as a real one
 *     would; the pivot's friction holds it where it was (G_HOLD).
 *   - the accelerometer reads gravity plus the watch's own acceleration, and
 *     the pendulum feels exactly that: g is the reading. Its slow part is the
 *     posture; what moves faster than that is a shake, and is made
 *     SHAKE_GAIN times stronger, since a hand shakes a watch far more gently
 *     than it would shake a clock; its size also pumps the swing the
 *     pendulum has (SHAKE_PUMP), as a rattled clock's would grow.
 *   - turning the watch in its plane does not turn the pendulum: it hangs
 *     from a pivot. Most of the turn of the posture is taken off its angle
 *     (ROT_FOLLOW), the little left is what the suspension spring passes on.
 *   - damping DAMP, and the escapement's push at each crossing of the bottom,
 *     sized so they balance at a swing of AMP. Past TH_MAX it hits the case.
 *
 * Drawing, the way Crono does it: everything at the screen's full
 * resolution. The case, the dial with its numerals and the door's frame are
 * drawn ONCE, into 'bg' (368x448 RGB565, PSRAM), when the face is made or its
 * style or colours change. A frame copies back from 'bg' only the box the
 * pendulum covered and the box it covers now, draws it there (shadow, rod,
 * bob, the glass's sheen over it) and sends those rows to the panel; the
 * hands do the same when they move, the seconds once a second. A pendulum
 * swings all the time, so it is drawn every frame: 20 a second, 30 with
 * "more fluid". Lying flat, stopped, nothing is drawn.
 *
 * Three styles: antique wood (walnut, an enamel dial with Roman numerals,
 * spade hands, a brass pendulum), bronze (brushed bronze, a champagne
 * sunburst dial with Arabic numerals, leaf hands, a lyre rod) and modern (black,
 * a thin ring, bars and a flat disc in one colour).
 *
 * Dimmed: black, twelve dots, the hour and minute hands in grey and the
 * pendulum in grey, hanging still.
 *
 * Settings: face_pendulo.cfg beside the face, written by its page
 * (/face_pendulo): estilo=madera|bronce|moderno, caja, esfera, agujas,
 * pendulo (#RRGGBB; missing, the style's own), segundero=1|0, tictac=0|1 (a
 * tick on the speaker at every beat), fluida=0|1.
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

#define FACE_ID     "face.pendulo"
#define CFG_FILE    "face_pendulo.cfg"

#define W           368
#define H           448
#define STRIP       20                  /* rows a blit takes at a time */
#define PI_F        3.14159265f
#define DEG         (PI_F / 180.0f)

#define STEP_MS     50                  /* 20 frames a second */
#define STEP_FLUID  33                  /* 30, with "more fluid" */
#define CFG_EVERY   10000

/* The dial */
#define DCX         184.0f
#define DCY         124.0f
#define D_ENAMEL    102.0f              /* the enamel, inside the bezel */
#define D_BEZEL     114.0f              /* the bezel's outer edge */

/* The door: the window the pendulum swings in */
#define WX0         30
#define WY0         250
#define WX1         338
#define WY1         434
#define WRAD        20.0f
#define WFRAME      10.0f               /* the frame round it */

/* The pendulum */
#define PIV_X       184.0f
#define PIV_Y       266.0f
#define ROD_L       122.0f
#define BOB_R       25.0f
#define SH_DX       6.0f                /* its shadow on the back board */
#define SH_DY       8.0f

/* The physics */
#define K_G         (PI_F * PI_F)       /* rad/s^2 a g: a beat a second upright */
#define DAMP        0.45f               /* 1/s: a shake dies in ~10 s */
#define AMP         (14.0f * DEG)       /* the swing the escapement keeps */
#define TH_MAX      (80.0f * DEG)       /* where the bob meets the case */
#define BOUNCE      0.35f
#define SHAKE_GAIN  2.5f
#define SHAKE_FLOOR 0.10f               /* g: less than this is the sensor's noise */
#define SHAKE_PUMP  7.0f                /* rad/s^2 a g of shaking */
#define ROT_FOLLOW  0.85f
#define G_STOP      0.24f               /* less gravity in the plane: stopped */
#define G_HOLD      0.14f               /* less: the pivot's friction holds it */
#define G_TAU       0.12f               /* s, the posture's low-pass */
#define SUBSTEP     0.004f

/* light: from the upper left, a little in front */
#define LX          (-0.45f)
#define LY          (-0.62f)
#define LZ          0.64f

enum { ST_MADERA = 0, ST_BRONCE, ST_MODERNO, NSTYLES };

static const char *const STYLE_KEY[NSTYLES] = { "madera", "bronce", "moderno" };

typedef struct {
    uint32_t caja, esfera, agujas, pendulo;
} colours_t;

static const colours_t STYLE_COL[NSTYLES] = {
    { 0x6B3A1E, 0xEFE5CF, 0x1A1410, 0xD4A84A },
    { 0x8A5A2C, 0xD8BF86, 0x2A1D10, 0xB98A4A },
    { 0x2E2E2E, 0x000000, 0xF2F2F2, 0xFF6A3D },
};

typedef struct {
    int16_t x0, y0, x1, y1;             /* x1, y1 excluded; empty when x0 >= x1 */
} rect_t;

enum { IT_HOUR = 0, IT_MIN, IT_SEC, IT_PEND, IT_N };

typedef struct {
    int       style;
    colours_t col;
    bool      seconds;
    bool      tick;
    bool      fluid;
} cfg_t;

typedef struct {
    lv_obj_t *root;
    lv_obj_t *canvas;
    uint16_t *bg;               /* the case and the dial, never moves */
    uint16_t *big;              /* the canvas: what is on the screen */
    uint16_t *strip[2];         /* rows on their way to the panel */
    uint8_t   flip;
    uint16_t  metal_lut[256];   /* the pendulum's metal at light 0..2 */
    bool      aod;
    bool      drawn;

    cfg_t     cfg;
    char      cfg_sig[256];
    uint32_t  cfg_ms;

    /* what is drawn: hands in tenths of a degree, the pendulum's angle */
    int32_t   st[IT_N];
    rect_t    box[IT_N];
    float     d_th;             /* the angle the pendulum was drawn at */
    rect_t    dirty[8];
    int       ndirty;

    /* the time */
    struct tm now;
    int32_t   shift;            /* seconds, the simulator's PENDULO_HORA */

    /* the pendulum */
    bool      primed;
    float     th, om;           /* rad, rad/s, the screen's frame */
    float     glx, gly, glz;    /* gravity, low-passed */
    float     phi;              /* where gravity points in the plane */
    float     gp;               /* how much of it is in the plane */
    uint32_t  beats;
#ifdef AOS_SIM_BUILTIN
    bool      fixed;            /* PENDULO_ANG: held still, for screenshots */
    float     fixed_th;
    uint32_t  shake_at;         /* PENDULO_SACUDIDA: a shake at that uptime */
    bool      bench;
    uint32_t  b_t0, b_draws, b_rows, b_beats;
    float     b_amp;
#endif
} pend_t;

static inline uint32_t up_ms(void)
{
    return (uint32_t)aos_hal_uptime_ms();
}

/* -------------------------------------------------------------------------- */
/* Colours                                                                    */
/* -------------------------------------------------------------------------- */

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

static inline int lut_i(float l)
{
    int i = (int)(l * 127.5f);
    return i < 0 ? 0 : i > 255 ? 255 : i;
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

/* polished metal seen along a normal: bright up and to the left, dark
 * below, and the light's highlight */
static float metal_light(float nx, float ny, float nz)
{
    float rx = 2 * nz * nx, ry = 2 * nz * ny;
    float up = -(0.55f * rx + 0.85f * ry);
    float env = 0.32f + 1.0f * clampf(up * 1.3f + 0.45f, 0, 1);
    float d = nx * LX + ny * LY + nz * LZ;
    float rz = 2 * d * nz - LZ;
    float s = rz > 0 ? rz : 0;
    s *= s; s *= s; s *= s; s *= s;
    return env + 0.8f * s;
}

static inline float fast_atan2(float y, float x)
{
    float ax = fabsf(x), ay = fabsf(y);
    float mn = LV_MIN(ax, ay), mx = LV_MAX(ax, ay);
    if (mx < 1e-6f) return 0;
    float a = mn / mx, s = a * a;
    float r = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * a + a;
    if (ay > ax) r = 1.57079637f - r;
    if (x < 0) r = 3.14159274f - r;
    if (y < 0) r = -r;
    return r;
}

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
static const rect_t WINDOW = { WX0, WY0, WX1, WY1 };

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
/* Shapes, at full resolution, clipped to a box                               */
/* -------------------------------------------------------------------------- */

/* A convex polygon (up to 8 points), its edge 'soft' pixels wide. */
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

/* A disc, its edge 'soft' wide. */
static void disc(uint16_t *buf, float cx, float cy, float rad, uint16_t col, uint32_t alpha,
                 float soft, rect_t clip)
{
    rect_t r = { (int16_t)floorf(cx - rad - soft), (int16_t)floorf(cy - rad - soft),
                 (int16_t)ceilf(cx + rad + soft) + 1, (int16_t)ceilf(cy + rad + soft) + 1 };
    r = r_and(r_and(r, SCREEN), clip);
    float inv = 1.0f / soft, out2 = (rad + soft) * (rad + soft);
    float in = rad - soft;
    float in2 = in > 0 ? in * in : 0;
    for (int y = r.y0; y < r.y1; y++) {
        float dy = y + 0.5f - cy;
        uint16_t *row = buf + y * W;
        for (int x = r.x0; x < r.x1; x++) {
            float dx = x + 0.5f - cx;
            float d2 = dx * dx + dy * dy;
            if (d2 >= out2) continue;
            uint32_t a = alpha;
            if (d2 > in2) {
                float cov = (rad - sqrtf(d2)) * inv + 0.5f;
                if (cov <= 0) continue;
                a = cov >= 1 ? alpha : (uint32_t)(cov * alpha);
            }
            row[x] = mix(row[x], col, a);
        }
    }
}

/* A ring at radius rad, 'wd' wide. */
static void ring(uint16_t *buf, float cx, float cy, float rad, float wd, uint16_t col,
                 uint32_t alpha, rect_t clip)
{
    float o = rad + wd * 0.5f + 1;
    rect_t r = { (int16_t)floorf(cx - o), (int16_t)floorf(cy - o),
                 (int16_t)ceilf(cx + o) + 1, (int16_t)ceilf(cy + o) + 1 };
    r = r_and(r_and(r, SCREEN), clip);
    float lo = rad - wd * 0.5f - 1, lo2 = lo > 0 ? lo * lo : 0, hi2 = o * o;
    for (int y = r.y0; y < r.y1; y++) {
        float dy = y + 0.5f - cy;
        uint16_t *row = buf + y * W;
        for (int x = r.x0; x < r.x1; x++) {
            float dx = x + 0.5f - cx;
            float d2 = dx * dx + dy * dy;
            if (d2 < lo2 || d2 > hi2) continue;
            float cov = wd * 0.5f + 0.5f - fabsf(sqrtf(d2) - rad);
            if (cov <= 0) continue;
            row[x] = mix(row[x], col, cov >= 1 ? alpha : (uint32_t)(cov * alpha));
        }
    }
}

/* A line, 'w' wide, as a quad. */
static void seg(uint16_t *buf, float x0, float y0, float x1, float y1, float w,
                uint16_t col, uint32_t alpha, float soft, rect_t clip)
{
    float dx = x1 - x0, dy = y1 - y0;
    float len = sqrtf(dx * dx + dy * dy);
    if (len < 1e-3f) {
        return;
    }
    float nx = -dy / len * w * 0.5f, ny = dx / len * w * 0.5f;
    float px[4] = { x0 + nx, x1 + nx, x1 - nx, x0 - nx };
    float py[4] = { y0 + ny, y1 + ny, y1 - ny, y0 - ny };
    poly(buf, px, py, 4, col, alpha, soft, clip);
}

/* A mark along a radius of the dial, 'a' degrees clockwise from 12. */
static void tick(uint16_t *buf, float a, float r0, float r1, float w, uint16_t col,
                 uint32_t alpha, rect_t clip)
{
    float s = sinf(a * DEG), c = -cosf(a * DEG);
    seg(buf, DCX + s * r0, DCY + c * r0, DCX + s * r1, DCY + c * r1, w, col, alpha, 1.0f, clip);
}

/* Signed distance to the door's rounded rectangle, negative inside. */
static float win_d(float x, float y)
{
    float cx = (WX0 + WX1) * 0.5f, cy = (WY0 + WY1) * 0.5f;
    float hx = (WX1 - WX0) * 0.5f - WRAD, hy = (WY1 - WY0) * 0.5f - WRAD;
    float qx = fabsf(x - cx) - hx, qy = fabsf(y - cy) - hy;
    float ox = LV_MAX(qx, 0.0f), oy = LV_MAX(qy, 0.0f);
    return sqrtf(ox * ox + oy * oy) + LV_MIN(LV_MAX(qx, qy), 0.0f) - WRAD;
}

/* -------------------------------------------------------------------------- */
/* Text, drawn by LVGL once into a scratch canvas, then placed turned          */
/* -------------------------------------------------------------------------- */

typedef struct {
    lv_obj_t      *canvas;
    lv_draw_buf_t *buf;
} scratch_t;

#define SCR_W 96
#define SCR_H 40

static bool scratch_open(scratch_t *s, lv_obj_t *parent)
{
    s->buf = lv_draw_buf_create(SCR_W, SCR_H, LV_COLOR_FORMAT_ARGB8888, 0);
    if (!s->buf) {
        return false;
    }
    s->canvas = lv_canvas_create(parent);
    lv_obj_add_flag(s->canvas, LV_OBJ_FLAG_HIDDEN);
    lv_canvas_set_draw_buf(s->canvas, s->buf);
    return true;
}

static void scratch_close(scratch_t *s)
{
    if (s->canvas) {
        lv_obj_delete(s->canvas);
    }
    if (s->buf) {
        lv_draw_buf_destroy(s->buf);
    }
    s->canvas = NULL;
    s->buf = NULL;
}

/* 'str' centred at (cx, cy), turned 'ang' degrees clockwise, scaled. */
static void text(uint16_t *buf, scratch_t *s, const char *str, const lv_font_t *font,
                 int letter_space, float cx, float cy, float ang, float scale,
                 uint16_t col, uint32_t alpha)
{
    if (!s->buf || !str || !*str) {
        return;
    }
    lv_point_t size;
    lv_text_get_size(&size, str, font, letter_space, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int tw = LV_MIN(SCR_W, size.x + 4), th = LV_MIN(SCR_H, size.y + 2);
    for (int y = 0; y < SCR_H; y++) {
        memset(s->buf->data + y * s->buf->header.stride, 0, (size_t)SCR_W * 4);
    }
    lv_layer_t layer;
    lv_canvas_init_layer(s->canvas, &layer);
    lv_draw_label_dsc_t dsc;
    lv_draw_label_dsc_init(&dsc);
    dsc.font = font;
    dsc.color = lv_color_hex(0xFFFFFF);
    dsc.text = str;
    dsc.letter_space = letter_space;
    lv_area_t area = { 2, 1, tw - 1, th - 1 };
    lv_draw_label(&layer, &dsc, &area);
    lv_canvas_finish_layer(s->canvas, &layer);

    const uint8_t *src = s->buf->data;
    uint32_t stride = s->buf->header.stride;
    float cs = cosf(ang * DEG), sn = sinf(ang * DEG), inv = 1.0f / scale;
    float half = 0.5f * scale * sqrtf((float)(tw * tw + th * th)) + 2;
    rect_t r = { (int16_t)(cx - half), (int16_t)(cy - half), (int16_t)(cx + half + 1), (int16_t)(cy + half + 1) };
    r = r_and(r, SCREEN);
    for (int y = r.y0; y < r.y1; y++) {
        float dy = y + 0.5f - cy;
        for (int x = r.x0; x < r.x1; x++) {
            float dx = x + 0.5f - cx;
            float u = (dx * cs + dy * sn) * inv + tw * 0.5f - 0.5f;
            float v = (-dx * sn + dy * cs) * inv + th * 0.5f - 0.5f;
            if (u < -1 || v < -1 || u >= tw || v >= th) continue;
            int u0 = (int)floorf(u), v0 = (int)floorf(v);
            float fu = u - u0, fv = v - v0;
            float acc = 0;
            for (int j = 0; j < 2; j++) {
                int yy = v0 + j;
                if (yy < 0 || yy >= th) continue;
                float wy = j ? fv : 1 - fv;
                for (int i = 0; i < 2; i++) {
                    int xx = u0 + i;
                    if (xx < 0 || xx >= tw) continue;
                    acc += (i ? fu : 1 - fu) * wy * src[yy * stride + xx * 4 + 3];
                }
            }
            if (acc < 1) continue;
            uint32_t a = (uint32_t)(acc > 255 ? 255 : acc) * alpha / 255;
            uint16_t *p = buf + y * W + x;
            *p = mix(*p, col, a);
        }
    }
}

/* -------------------------------------------------------------------------- */
/* The case and the dial: drawn once into bg                                  */
/* -------------------------------------------------------------------------- */

/* Smooth periodic noise from 'n' random knots. */
static float vnoise(const float *k, int n, float t)
{
    int i = (int)floorf(t);
    float f = t - i;
    f = f * f * (3 - 2 * f);
    i = ((i % n) + n) % n;
    return k[i] + (k[(i + 1) % n] - k[i]) * f;
}

/* Walnut: a grain along the height, from noise at three scales, swaying a
 * little from row to row; lighter at the top, darker at the screen's edge. */
static void case_wood(pend_t *p, uint32_t c24)
{
    enum { GN = 1024 };
    float *grain = malloc(GN * sizeof(float));
    float knots[3][128];
    if (!grain) {
        return;
    }
    uint32_t seed = 0x51ED27u;
    for (int j = 0; j < 3; j++) {
        for (int i = 0; i < 128; i++) {
            seed = hash32(seed + (uint32_t)i * 2654435761u);
            knots[j][i] = (float)(seed & 1023) / 1023.0f;
        }
    }
    for (int i = 0; i < GN; i++) {
        float c = vnoise(knots[0], 24, i * (24.0f / GN));
        float m = vnoise(knots[1], 96, i * (96.0f / GN));
        float f = vnoise(knots[2], 128, i * (128.0f / GN) * 2.3f);
        /* the late wood: thin dark lines where the middle noise peaks */
        float line = m > 0.72f ? (m - 0.72f) * 3.0f : 0;
        grain[i] = 0.50f * c + 0.30f * m + 0.20f * f - line;
    }
    uint16_t lut[64];
    for (int i = 0; i < 64; i++) {
        lut[i] = lit(c24, 0.55f + i * (0.62f / 63));
    }
    for (int y = 0; y < H; y++) {
        float off = 16 * sinf(y * 0.0085f) + 6 * sinf(y * 0.029f + 1.3f) + 1.5f * sinf(y * 0.11f);
        float lamp = 0.12f * (1.0f - (float)y / H);
        float fig = 0.06f * vnoise(knots[0], 24, y * 0.035f);
        uint16_t *row = p->bg + y * W;
        for (int x = 0; x < W; x++) {
            int gi = ((int)(x * 2.1f + off * 2.1f) % GN + GN) % GN;
            float n = (float)(hash32((uint32_t)(y * W + x)) & 255) / 255.0f;
            float edge = LV_MIN(LV_MIN(x, W - 1 - x), LV_MIN(y, H - 1 - y));
            float l = 0.30f + grain[gi] * 0.62f + n * 0.06f + lamp + fig;
            if (edge < 26) {
                l -= 0.30f * (1.0f - edge / 26) * (1.0f - edge / 26);
            }
            int li = (int)(l * 63);
            row[x] = lut[li < 0 ? 0 : li > 63 ? 63 : li];
        }
    }
    free(grain);
}

/* Brushed bronze: long streaks along the width, darker towards the bottom,
 * and a broad diagonal sheen, as polished metal under a lamp. */
static void case_bronze(pend_t *p, uint32_t c24)
{
    uint16_t lut[64];
    for (int i = 0; i < 64; i++) {
        lut[i] = lit(c24, 0.40f + i * (1.10f / 63));
    }
    /* the sheen along u = x - 0.55 y, from -287 to 328: a table, not an
     * expf a pixel */
    enum { SH0 = 290, SHN = 620 };
    float *sh = malloc(SHN * sizeof(float));
    if (!sh) {
        return;
    }
    for (int i = 0; i < SHN; i++) {
        float u = (float)(i - SH0);
        sh[i] = 0.42f * expf(-(u * u) / 5000.0f);
    }
    for (int y = 0; y < H; y++) {
        float rowv = (float)(hash32((uint32_t)y * 7919u) & 255) / 255.0f;
        float base = 0.50f - 0.22f * (float)y / H;
        uint16_t *row = p->bg + y * W;
        for (int x = 0; x < W; x++) {
            uint32_t hs = hash32((uint32_t)(y * 64 + (x + (int)(rowv * 40)) / 29));
            float streak = (float)(hs & 255) / 255.0f;
            int ui = x - (int)(0.55f * y) - 40 + SH0;
            float sheen = sh[ui < 0 ? 0 : ui >= SHN ? SHN - 1 : ui];
            float edge = LV_MIN(LV_MIN(x, W - 1 - x), LV_MIN(y, H - 1 - y));
            float l = base + rowv * 0.10f + streak * 0.07f + sheen;
            if (edge < 22) {
                l -= 0.25f * (1.0f - edge / 22) * (1.0f - edge / 22);
            }
            int li = (int)(l * 63);
            row[x] = lut[li < 0 ? 0 : li > 63 ? 63 : li];
        }
    }
    free(sh);
}

/* The door: its frame, the back board behind the pendulum, and for the two
 * old styles a beat scale under the bob. */
static void draw_door(pend_t *p)
{
    const cfg_t *c = &p->cfg;
    uint32_t caja = c->col.caja;
    for (int y = WY0 - (int)WFRAME - 2; y < WY1 + (int)WFRAME + 2; y++) {
        if (y < 0 || y >= H) continue;
        uint16_t *row = p->bg + y * W;
        for (int x = WX0 - (int)WFRAME - 2; x < WX1 + (int)WFRAME + 2; x++) {
            if (x < 0 || x >= W) continue;
            float fx = x + 0.5f, fy = y + 0.5f;
            float d = win_d(fx, fy);
            if (d > WFRAME + 1) continue;
            uint16_t back;
            if (c->style == ST_MODERNO) {
                back = 0;
                if (d < -1) {
                    row[x] = back;
                } else if (d < 1.5f) {
                    /* a hairline, the case's colour */
                    float cov = 1.0f - fabsf(d - 0.25f) / 1.25f;
                    row[x] = cov > 0 ? mix(back, hex(caja), (uint32_t)(cov * 255)) : row[x];
                    if (d < 0 && cov <= 0) row[x] = back;
                }
                continue;
            }
            if (c->style == ST_MADERA) {
                /* the back board: the same wood, darker */
                uint16_t w = row[x];
                back = mix(w, 0, 140);
            } else {
                float n = (float)(hash32((uint32_t)(y * 977 + x * 131)) & 255) / 255.0f;
                back = lit(caja, 0.20f + 0.05f * n);
            }
            /* inner shadow: the frame stands in front */
            float sh = clampf((d + 14) / 14, 0, 1);
            back = mix(back, 0, (uint32_t)(sh * sh * 150));
            /* the frame's profile: across it, t 0 inside .. 1 outside */
            if (d >= 0) {
                float t = d / WFRAME;
                float gx = win_d(fx + 1, fy) - win_d(fx - 1, fy);
                float gy = win_d(fx, fy + 1) - win_d(fx, fy - 1);
                float gl = sqrtf(gx * gx + gy * gy);
                if (gl > 1e-4f) { gx /= gl; gy /= gl; }
                uint16_t col;
                if (c->style == ST_MADERA && t < 0.28f) {
                    /* a gilt bead along the glass */
                    float s = (t / 0.28f) * 2 - 1;
                    float nx = gx * s * 0.8f, ny = gy * s * 0.8f;
                    col = p->metal_lut[lut_i(metal_light(nx, ny, sqrtf(LV_MAX(0.0f, 1 - nx * nx - ny * ny))))];
                } else {
                    /* the moulding: a round profile, lit from the upper left */
                    float s = c->style == ST_MADERA ? ((t - 0.28f) / 0.72f) * 2 - 1 : t * 2 - 1;
                    float nx = gx * s * 0.7f, ny = gy * s * 0.7f, nz = sqrtf(LV_MAX(0.0f, 1 - nx * nx - ny * ny));
                    if (c->style == ST_MADERA) {
                        float l = 0.55f + 0.9f * clampf(nx * LX + ny * LY + nz * LZ, 0, 1);
                        col = mix(row[x], lit(caja, l), 180);
                    } else {
                        col = lit(caja, metal_light(nx, ny, nz));
                    }
                }
                if (d > WFRAME) {
                    row[x] = mix(row[x], col, (uint32_t)((WFRAME + 1 - d) * 255));
                } else if (d < 1) {
                    row[x] = mix(back, col, (uint32_t)(d * 255));
                } else {
                    row[x] = col;
                }
            } else {
                row[x] = back;
            }
        }
    }
    /* the beat scale: an arc of marks under the bob */
    if (c->style != ST_MODERNO) {
        uint16_t col = p->metal_lut[lut_i(1.05f)];
        float rr = ROD_L + BOB_R + 9;
        for (int i = -6; i <= 6; i++) {
            float a = i * 3.0f * DEG;
            float l = i == 0 ? 8.0f : (i % 2 ? 3.5f : 5.5f);
            seg(p->bg, PIV_X + sinf(a) * rr, PIV_Y + cosf(a) * rr,
                PIV_X + sinf(a) * (rr + l), PIV_Y + cosf(a) * (rr + l),
                i == 0 ? 1.8f : 1.2f, col, 220, 1.0f, WINDOW);
        }
    } else {
        uint16_t col = hex(caja);
        float rr = ROD_L + BOB_R + 10;
        for (int i = -4; i <= 4; i++) {
            float a = i * 4.0f * DEG;
            disc(p->bg, PIV_X + sinf(a) * rr, PIV_Y + cosf(a) * rr, i == 0 ? 2.0f : 1.3f,
                 col, 255, 1.0f, WINDOW);
        }
    }
    /* the suspension: a little plate with the spring down to the pivot */
    if (c->style != ST_MODERNO) {
        float px[4] = { PIV_X - 13, PIV_X + 13, PIV_X + 13, PIV_X - 13 };
        float py[4] = { WY0 + 1, WY0 + 1, WY0 + 8, WY0 + 8 };
        poly(p->bg, px, py, 4, 0, 90, 4.0f, SCREEN);
        py[0] = py[1] = WY0 - 1;
        py[2] = py[3] = WY0 + 6;
        poly(p->bg, px, py, 4, p->metal_lut[lut_i(0.95f)], 255, 1.0f, SCREEN);
        seg(p->bg, PIV_X - 13, WY0 - 0.5f, PIV_X + 13, WY0 - 0.5f, 1.2f, p->metal_lut[lut_i(1.5f)], 255, 1.0f, SCREEN);
        for (int s = -1; s <= 1; s += 2) {
            disc(p->bg, PIV_X + s * 8, WY0 + 2.5f, 1.8f, p->metal_lut[lut_i(0.5f)], 255, 1.0f, SCREEN);
        }
        seg(p->bg, PIV_X, WY0 + 6, PIV_X, PIV_Y, 2.4f, p->metal_lut[lut_i(0.75f)], 255, 1.0f, SCREEN);
    }
}

/* The dial: bezel, enamel, track, numerals. */
static void draw_dial(pend_t *p, scratch_t *s)
{
    const cfg_t *c = &p->cfg;
    uint32_t enamel = c->col.esfera;
    uint16_t ink = hex(c->col.agujas);
    rect_t box = { (int16_t)(DCX - D_BEZEL - 2), (int16_t)(DCY - D_BEZEL - 2),
                   (int16_t)(DCX + D_BEZEL + 3), (int16_t)(DCY + D_BEZEL + 3) };
    box = r_and(box, SCREEN);

    if (c->style == ST_MODERNO) {
        for (int y = box.y0; y < box.y1; y++) {
            for (int x = box.x0; x < box.x1; x++) {
                float dx = x + 0.5f - DCX, dy = y + 0.5f - DCY;
                if (dx * dx + dy * dy < (D_BEZEL - 4) * (D_BEZEL - 4)) {
                    p->bg[y * W + x] = hex(enamel);
                }
            }
        }
        ring(p->bg, DCX, DCY, D_BEZEL - 6, 2.0f, hex(c->col.caja), 255, SCREEN);
        for (int m = 0; m < 60; m++) {
            if (m % 5 == 0) {
                tick(p->bg, m * 6.0f, D_BEZEL - 30, D_BEZEL - 14, m == 0 ? 5.0f : 3.4f, ink, 255, SCREEN);
            } else {
                float a = m * 6.0f * DEG;
                disc(p->bg, DCX + sinf(a) * (D_BEZEL - 16), DCY - cosf(a) * (D_BEZEL - 16), 1.1f,
                     mix(hex(enamel), ink, 110), 255, 1.0f, SCREEN);
            }
        }
        return;
    }

    for (int y = box.y0; y < box.y1; y++) {
        uint16_t *row = p->bg + y * W;
        for (int x = box.x0; x < box.x1; x++) {
            float dx = x + 0.5f - DCX, dy = y + 0.5f - DCY;
            float d2 = dx * dx + dy * dy;
            if (d2 > (D_BEZEL + 1) * (D_BEZEL + 1)) continue;
            float d = sqrtf(d2);
            /* the enamel, a little darker at the rim, a sunburst in bronze */
            float l = 1.04f - 0.10f * (d / D_ENAMEL) * (d / D_ENAMEL) - 0.05f * (dx * LX + dy * LY) / D_ENAMEL;
            if (c->style == ST_BRONCE) {
                float a = fast_atan2(dy, dx);
                l += 0.07f * sinf(a * 72) * clampf(d / 30, 0, 1);
            }
            /* the bezel's shadow on the enamel */
            l -= 0.22f * clampf((d - (D_ENAMEL - 9)) / 9, 0, 1);
            uint16_t en = lit(enamel, l);
            /* the bezel: a round profile across it */
            float t = (d - (D_ENAMEL + D_BEZEL) * 0.5f) / ((D_BEZEL - D_ENAMEL) * 0.5f);
            float nr = clampf(t, -1, 1) * 0.8f;
            float inv = d > 1e-3f ? 1.0f / d : 0;
            float nx = nr * dx * inv, ny = nr * dy * inv;
            uint16_t bz = p->metal_lut[lut_i(metal_light(nx, ny, sqrtf(LV_MAX(0.0f, 1 - nr * nr))))];
            uint16_t col;
            if (d < D_ENAMEL - 0.5f) {
                col = en;
            } else if (d < D_ENAMEL + 0.5f) {
                col = mix(en, bz, (uint32_t)((d - (D_ENAMEL - 0.5f)) * 255));
            } else {
                col = bz;
            }
            if (d > D_BEZEL - 0.5f) {
                col = mix(col, row[x], (uint32_t)(LV_MIN(1.0f, d - (D_BEZEL - 0.5f)) * 255));
            }
            row[x] = col;
        }
    }
    /* the bezel's shadow on the case, down and to the right */
    for (int y = box.y0; y < LV_MIN(H, box.y1 + 10); y++) {
        uint16_t *row = p->bg + y * W;
        for (int x = box.x0; x < LV_MIN(W, box.x1 + 8); x++) {
            float dx = x + 0.5f - DCX - 3, dy = y + 0.5f - DCY - 5;
            float d = sqrtf(dx * dx + dy * dy);
            float dd = sqrtf((x + 0.5f - DCX) * (x + 0.5f - DCX) + (y + 0.5f - DCY) * (y + 0.5f - DCY));
            if (dd < D_BEZEL + 0.5f || d > D_BEZEL + 7) continue;
            float a = clampf((D_BEZEL + 7 - d) / 7, 0, 1);
            row[x] = mix(row[x], 0, (uint32_t)(a * a * 130));
        }
    }
    /* the track */
    uint32_t a_ink = 235;
    if (c->style == ST_MADERA) {
        ring(p->bg, DCX, DCY, D_ENAMEL - 6, 1.2f, ink, a_ink, SCREEN);
        ring(p->bg, DCX, DCY, D_ENAMEL - 14, 1.0f, ink, a_ink, SCREEN);
        ring(p->bg, DCX, DCY, D_ENAMEL - 40, 1.0f, ink, 160, SCREEN);
        for (int m = 0; m < 60; m++) {
            if (m % 5 == 0) {
                tick(p->bg, m * 6.0f, D_ENAMEL - 14, D_ENAMEL - 6, 2.4f, ink, a_ink, SCREEN);
            } else {
                tick(p->bg, m * 6.0f, D_ENAMEL - 14, D_ENAMEL - 6, 0.9f, ink, 200, SCREEN);
            }
        }
        static const char *const ROMAN[12] = {
            "XII", "I", "II", "III", "IIII", "V", "VI", "VII", "VIII", "IX", "X", "XI"
        };
        for (int h = 0; h < 12; h++) {
            float a = h * 30.0f;
            float rr = D_ENAMEL - 27.5f;
            text(p->bg, s, ROMAN[h], aos_font_body, -1, DCX + sinf(a * DEG) * rr,
                 DCY - cosf(a * DEG) * rr, a, 1.02f, ink, 255);
        }
    } else {
        ring(p->bg, DCX, DCY, D_ENAMEL - 8, 1.0f, ink, 200, SCREEN);
        for (int m = 0; m < 60; m++) {
            bool five = m % 5 == 0;
            tick(p->bg, m * 6.0f, D_ENAMEL - (five ? 16 : 12), D_ENAMEL - 8, five ? 2.6f : 1.0f,
                 ink, five ? a_ink : 190, SCREEN);
        }
        for (int h = 0; h < 12; h++) {
            char num[4];
            snprintf(num, sizeof(num), "%d", h ? h : 12);
            float a = h * 30.0f * DEG;
            float rr = D_ENAMEL - 32;
            text(p->bg, s, num, aos_font_title, -1, DCX + sinf(a) * rr, DCY - cosf(a) * rr + 1,
                 0, 0.78f, ink, 255);
        }
    }
}

static void build_metal(pend_t *p)
{
    for (int i = 0; i < 256; i++) {
        p->metal_lut[i] = lit(p->cfg.col.pendulo, i / 127.5f);
    }
}

static void draw_bg(pend_t *p)
{
    build_metal(p);
    /* black under everything, should a case find no memory for its tables */
    memset(p->bg, 0, W * H * sizeof(uint16_t));
    switch (p->cfg.style) {
    case ST_MADERA:
        case_wood(p, p->cfg.col.caja);
        break;
    case ST_BRONCE:
        case_bronze(p, p->cfg.col.caja);
        break;
    default:
        break;                  /* modern: the black */
    }
    scratch_t s = { 0 };
    scratch_open(&s, p->root);
    draw_dial(p, &s);
    scratch_close(&s);
    draw_door(p);
}

/* -------------------------------------------------------------------------- */
/* What moves: the hands and the pendulum                                     */
/* -------------------------------------------------------------------------- */

typedef struct {
    float cx, cy, s, c;
} hframe_t;

static inline hframe_t hframe(float a_deg)
{
    hframe_t f = { DCX, DCY, sinf(a_deg * DEG), -cosf(a_deg * DEG) };
    return f;
}

/* u along the hand, v across it */
static inline void hpt(const hframe_t *f, float u, float v, float *x, float *y)
{
    *x = f->cx + f->s * u - f->c * v;
    *y = f->cy + f->c * u + f->s * v;
}

#define LEN_H   56.0f
#define LEN_M   84.0f
#define LEN_S   88.0f

/* The outline of a hand, in up to two convex pieces; returns the count of
 * points of each in n0, n1. */
static void hand_shape(int style, int it, float ang, float *x0, float *y0, int *n0,
                       float *x1, float *y1, int *n1)
{
    hframe_t f = hframe(ang);
    *n0 = *n1 = 0;
    float L = it == IT_HOUR ? LEN_H : LEN_M;
    if (style == ST_MADERA) {
        /* spade hands: a shaft, and a diamond near the tip */
        float w = it == IT_HOUR ? 1.9f : 1.4f;
        float tail = it == IT_HOUR ? 12.0f : 16.0f;
        float shaft = it == IT_HOUR ? 0.62f : 0.80f;
        hpt(&f, -tail, -w, &x0[0], &y0[0]);
        hpt(&f, -tail, w, &x0[1], &y0[1]);
        hpt(&f, L * shaft + 2, w * 0.7f, &x0[2], &y0[2]);
        hpt(&f, L * shaft + 2, -w * 0.7f, &x0[3], &y0[3]);
        *n0 = 4;
        float dw = it == IT_HOUR ? 7.5f : 4.6f;
        float d0 = it == IT_HOUR ? 0.56f : 0.76f, d1 = it == IT_HOUR ? 0.76f : 0.86f;
        hpt(&f, L * d0, 0, &x1[0], &y1[0]);
        hpt(&f, L * d1, dw, &x1[1], &y1[1]);
        hpt(&f, L, 0, &x1[2], &y1[2]);
        hpt(&f, L * d1, -dw, &x1[3], &y1[3]);
        *n1 = 4;
    } else if (style == ST_BRONCE) {
        /* leaf hands */
        float w = it == IT_HOUR ? 6.0f : 4.4f;
        float tail = it == IT_HOUR ? 12.0f : 16.0f;
        hpt(&f, -tail, -1.8f, &x0[0], &y0[0]);
        hpt(&f, -tail, 1.8f, &x0[1], &y0[1]);
        hpt(&f, L * 0.42f, w, &x0[2], &y0[2]);
        hpt(&f, L, 0, &x0[3], &y0[3]);
        hpt(&f, L * 0.42f, -w, &x0[4], &y0[4]);
        *n0 = 5;
    } else {
        /* batons */
        float w = it == IT_HOUR ? 3.4f : 2.4f;
        hpt(&f, -10, -w, &x0[0], &y0[0]);
        hpt(&f, -10, w, &x0[1], &y0[1]);
        hpt(&f, L, w, &x0[2], &y0[2]);
        hpt(&f, L, -w, &x0[3], &y0[3]);
        *n0 = 4;
    }
}

static float hand_angle(const pend_t *p, int it)
{
    return p->st[it] / 10.0f;
}

static rect_t hand_box(const pend_t *p, int it)
{
    rect_t none = { 0, 0, 0, 0 };
    if (p->st[it] == INT32_MIN) {
        return none;
    }
    float a = hand_angle(p, it);
    float x[2], y[2];
    if (it == IT_SEC) {
        hframe_t f = hframe(a);
        hpt(&f, -24, 0, &x[0], &y[0]);
        hpt(&f, LEN_S, 0, &x[1], &y[1]);
    } else {
        hframe_t f = hframe(a);
        hpt(&f, -18, 0, &x[0], &y[0]);
        hpt(&f, it == IT_HOUR ? LEN_H : LEN_M, 0, &x[1], &y[1]);
    }
    rect_t r = r_points(x, y, 2, 10);
    rect_t sh = { (int16_t)(r.x0 + 3), (int16_t)(r.y0 + 4), (int16_t)(r.x1 + 4), (int16_t)(r.y1 + 5) };
    return r_and(r_or(r, sh), SCREEN);
}

static void draw_hand(pend_t *p, int it, rect_t clip, bool shadow)
{
    if (p->st[it] == INT32_MIN) {
        return;
    }
    int style = p->aod ? ST_MODERNO : p->cfg.style;
    float a = hand_angle(p, it);
    float dx = shadow ? 3.0f : 0, dy = shadow ? 4.0f : 0;
    float soft = shadow ? 3.0f : 1.0f;
    uint16_t col;
    uint32_t alpha = 255;
    if (shadow) {
        col = 0;
        alpha = 80;
    } else if (p->aod) {
        col = it == IT_HOUR ? rgb(150, 150, 150) : rgb(120, 120, 120);
    } else if (it == IT_SEC && style == ST_MODERNO) {
        col = hex(p->cfg.col.pendulo);
    } else {
        col = hex(p->cfg.col.agujas);
    }
    if (it == IT_SEC) {
        hframe_t f = hframe(a);
        float x0, y0, x1, y1;
        hpt(&f, -24, 0, &x0, &y0);
        hpt(&f, LEN_S, 0, &x1, &y1);
        seg(p->big, x0 + dx, y0 + dy, x1 + dx, y1 + dy, 1.4f, col, alpha, soft, clip);
        hpt(&f, -17, 0, &x0, &y0);
        disc(p->big, x0 + dx, y0 + dy, 3.6f, col, alpha, soft, clip);
        return;
    }
    float x0[8], y0[8], x1[8], y1[8];
    int n0, n1;
    hand_shape(style, it, a, x0, y0, &n0, x1, y1, &n1);
    for (int i = 0; i < n0; i++) { x0[i] += dx; y0[i] += dy; }
    for (int i = 0; i < n1; i++) { x1[i] += dx; y1[i] += dy; }
    poly(p->big, x0, y0, n0, col, alpha, soft, clip);
    if (n1) {
        poly(p->big, x1, y1, n1, col, alpha, soft, clip);
        if (style == ST_MADERA && !shadow) {
            /* the spade's eye */
            hframe_t f = hframe(a);
            float L = it == IT_HOUR ? LEN_H : LEN_M;
            float ex, ey;
            hpt(&f, L * (it == IT_HOUR ? 0.68f : 0.82f), 0, &ex, &ey);
            disc(p->big, ex, ey, it == IT_HOUR ? 2.2f : 1.2f, hex(p->cfg.col.esfera), 255, 1.0f, clip);
        }
    }
}

static void draw_cap(pend_t *p, rect_t clip)
{
    if (p->aod) {
        disc(p->big, DCX, DCY, 4.0f, rgb(150, 150, 150), 255, 1.0f, clip);
        return;
    }
    if (p->cfg.style == ST_MODERNO) {
        disc(p->big, DCX, DCY, 5.0f, hex(p->cfg.col.agujas), 255, 1.0f, clip);
        if (p->cfg.seconds) {
            disc(p->big, DCX, DCY, 2.6f, hex(p->cfg.col.pendulo), 255, 1.0f, clip);
        }
        return;
    }
    disc(p->big, DCX, DCY, 5.5f, hex(p->cfg.col.agujas), 255, 1.0f, clip);
    disc(p->big, DCX, DCY, 2.6f, p->metal_lut[lut_i(1.4f)], 255, 1.0f, clip);
}

/* where the bob is for an angle */
static inline void bob_at(float th, float *x, float *y)
{
    *x = PIV_X + sinf(th) * ROD_L;
    *y = PIV_Y + cosf(th) * ROD_L;
}

static rect_t pend_box(float th, bool aod)
{
    float bx, by;
    bob_at(th, &bx, &by);
    float sx = aod ? 0 : SH_DX, sy = aod ? 0 : SH_DY;
    /* the rod, and the bob, each with its shadow */
    float x[2] = { PIV_X, bx }, y[2] = { PIV_Y, by };
    rect_t rod = r_points(x, y, 2, 6);
    x[0] += sx; x[1] += sx; y[0] += sy; y[1] += sy;
    rod = r_or(rod, r_points(x, y, 2, 6));
    float bxs[2] = { bx, bx + sx }, bys[2] = { by, by + sy };
    rect_t bob = r_points(bxs, bys, 2, BOB_R + 6);
    return r_and(r_or(rod, bob), WINDOW);
}

/* The bob: a domed metal lens with an engraved ring, or a flat disc. */
static void draw_bob(pend_t *p, float cx, float cy, rect_t clip)
{
    int style = p->cfg.style;
    rect_t r = { (int16_t)floorf(cx - BOB_R - 1), (int16_t)floorf(cy - BOB_R - 1),
                 (int16_t)ceilf(cx + BOB_R + 1) + 1, (int16_t)ceilf(cy + BOB_R + 1) + 1 };
    r = r_and(r, clip);
    float ir = 1.0f / BOB_R;
    uint16_t flat = hex(p->cfg.col.pendulo), dark = lit(p->cfg.col.pendulo, 0.62f);
    for (int y = r.y0; y < r.y1; y++) {
        float dy = y + 0.5f - cy;
        uint16_t *row = p->big + y * W;
        for (int x = r.x0; x < r.x1; x++) {
            float dx = x + 0.5f - cx;
            float d2 = dx * dx + dy * dy;
            if (d2 >= (BOB_R + 0.5f) * (BOB_R + 0.5f)) continue;
            float d = sqrtf(d2);
            float cov = BOB_R + 0.5f - d;
            uint16_t col;
            if (style == ST_MODERNO) {
                col = fabsf(d - BOB_R * 0.62f) < 0.9f ? dark : flat;
            } else {
                float nx = dx * ir * 0.78f, ny = dy * ir * 0.78f;
                float nz = sqrtf(LV_MAX(0.0f, 1 - nx * nx - ny * ny));
                float l = metal_light(nx, ny, nz);
                /* an engraved ring, and for bronze a second one */
                float e = fabsf(d - BOB_R * 0.72f);
                if (e < 1.2f) l *= 0.62f + 0.3f * e;
                if (style == ST_BRONCE) {
                    float e2 = fabsf(d - BOB_R * 0.42f);
                    if (e2 < 1.0f) l *= 0.7f + 0.3f * e2;
                }
                col = p->metal_lut[lut_i(l)];
            }
            row[x] = mix(row[x], col, cov >= 1 ? 255 : (uint32_t)(cov * 255));
        }
    }
}

static void draw_pendulum(pend_t *p, rect_t clip)
{
    clip = r_and(clip, WINDOW);
    if (r_empty(clip)) {
        return;
    }
    float th = p->aod ? 0 : p->d_th;
    float bx, by;
    bob_at(th, &bx, &by);
    if (p->aod) {
        uint16_t g = rgb(70, 70, 70);
        seg(p->big, PIV_X, PIV_Y, bx, by - BOB_R, 2.0f, g, 255, 1.0f, clip);
        ring(p->big, bx, by, BOB_R - 1, 2.0f, g, 255, clip);
        disc(p->big, PIV_X, PIV_Y, 3.0f, g, 255, 1.0f, clip);
        return;
    }
    int style = p->cfg.style;
    float sn = sinf(th), cs = cosf(th);
    if (style != ST_MODERNO) {
        /* the shadow on the back board */
        seg(p->big, PIV_X + SH_DX, PIV_Y + SH_DY, bx + SH_DX, by + SH_DY, 5.0f, 0, 90, 4.0f, clip);
        disc(p->big, bx + SH_DX, by + SH_DY, BOB_R, 0, 110, 6.0f, clip);
    }
    if (style == ST_MADERA) {
        seg(p->big, PIV_X, PIV_Y, bx, by, 4.2f, p->metal_lut[lut_i(0.8f)], 255, 1.0f, clip);
        /* a highlight along the rod's lit edge */
        seg(p->big, PIV_X - cs * 1.0f, PIV_Y + sn * 1.0f, bx - cs * 1.0f, by + sn * 1.0f, 1.2f,
            p->metal_lut[lut_i(1.45f)], 200, 1.0f, clip);
    } else if (style == ST_BRONCE) {
        /* a lyre: two rods */
        for (int s = -1; s <= 1; s += 2) {
            float ox = cs * 3.2f * s, oy = -sn * 3.2f * s;
            seg(p->big, PIV_X + ox * 0.4f, PIV_Y + oy * 0.4f, bx + ox, by + oy, 2.2f,
                p->metal_lut[lut_i(s < 0 ? 1.25f : 0.75f)], 255, 1.0f, clip);
        }
    } else {
        seg(p->big, PIV_X, PIV_Y, bx, by, 2.2f, hex(p->cfg.col.pendulo), 255, 1.0f, clip);
    }
    draw_bob(p, bx, by, clip);
    if (style != ST_MODERNO) {
        disc(p->big, PIV_X, PIV_Y, 4.2f, p->metal_lut[lut_i(0.55f)], 255, 1.0f, clip);
        disc(p->big, PIV_X - 0.8f, PIV_Y - 0.8f, 2.6f, p->metal_lut[lut_i(1.5f)], 255, 1.0f, clip);
    } else {
        disc(p->big, PIV_X, PIV_Y, 3.4f, hex(p->cfg.col.pendulo), 255, 1.0f, clip);
    }
}

/* The door's glass: two faint diagonal bands of light over the pendulum. */
static void draw_sheen(pend_t *p, rect_t clip)
{
    if (p->aod || p->cfg.style == ST_MODERNO) {
        return;
    }
    clip = r_and(clip, WINDOW);
    for (int y = clip.y0; y < clip.y1; y++) {
        uint16_t *row = p->big + y * W;
        for (int x = clip.x0; x < clip.x1; x++) {
            float u = x + 0.62f * y;
            float a1 = 1.0f - fabsf(u - 300) / 34;
            float a2 = 1.0f - fabsf(u - 372) / 10;
            float a = LV_MAX(a1 * 0.09f, a2 * 0.06f);
            if (a > 0) {
                row[x] = mix(row[x], 0xFFFF, (uint32_t)(a * 255));
            }
        }
    }
}

/* -------------------------------------------------------------------------- */
/* Putting it on the screen                                                   */
/* -------------------------------------------------------------------------- */

static void aod_base(pend_t *p, rect_t r)
{
    for (int y = r.y0; y < r.y1; y++) {
        memset(p->big + y * W + r.x0, 0, (size_t)(r.x1 - r.x0) * sizeof(uint16_t));
    }
    for (int h = 0; h < 12; h++) {
        float a = h * 30.0f * DEG;
        disc(p->big, DCX + sinf(a) * (D_ENAMEL - 6), DCY - cosf(a) * (D_ENAMEL - 6),
             h == 0 ? 2.6f : 1.8f, rgb(80, 80, 80), 255, 1.0f, r);
    }
}

static void render(pend_t *p, rect_t r)
{
    if (r_empty(r)) {
        return;
    }
    if (p->aod) {
        aod_base(p, r);
    } else {
        for (int y = r.y0; y < r.y1; y++) {
            memcpy(p->big + y * W + r.x0, p->bg + y * W + r.x0, (size_t)(r.x1 - r.x0) * sizeof(uint16_t));
        }
    }
    if (r_meet(r, WINDOW)) {
        draw_pendulum(p, r);
        draw_sheen(p, r);
    }
    bool shadows = !p->aod && p->cfg.style != ST_MODERNO;
    if (shadows) {
        for (int it = IT_HOUR; it <= IT_SEC; it++) {
            if (r_meet(p->box[it], r)) draw_hand(p, it, r, true);
        }
    }
    for (int it = IT_HOUR; it <= IT_SEC; it++) {
        if (r_meet(p->box[it], r)) draw_hand(p, it, r, false);
    }
    rect_t cap = { (int16_t)(DCX - 8), (int16_t)(DCY - 8), (int16_t)(DCX + 9), (int16_t)(DCY + 9) };
    if (r_meet(cap, r)) {
        draw_cap(p, r);
    }
}

static void present(pend_t *p, rect_t r)
{
    if (r_empty(r)) {
        return;
    }
    if (p->strip[0] && aos_watchface_can_blit()) {
        int y = r.y0;
        for (; y < r.y1; y += STRIP) {
            int rows = LV_MIN(STRIP, r.y1 - y);
            uint16_t *buf = p->strip[p->flip ^= 1];
            const uint16_t *src = p->big + y * W;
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
    lv_obj_invalidate_area(p->canvas, &a);
}

static void dirty_add(pend_t *p, rect_t r)
{
    if (r_empty(r)) {
        return;
    }
    for (int i = 0; i < p->ndirty; i++) {
        if (r_meet(p->dirty[i], r)) {
            rect_t m = r_or(p->dirty[i], r);
            p->dirty[i] = p->dirty[--p->ndirty];
            dirty_add(p, m);
            return;
        }
    }
    if (p->ndirty < (int)(sizeof(p->dirty) / sizeof(p->dirty[0]))) {
        p->dirty[p->ndirty++] = r;
    } else {
        p->dirty[0] = r_or(p->dirty[0], r);
    }
}

static void flush(pend_t *p)
{
    if (!p->drawn) {
        p->ndirty = 0;
        return;
    }
    for (int i = 0; i < p->ndirty; i++) {
        render(p, p->dirty[i]);
    }
    if (p->strip[0] && aos_watchface_can_blit()) {
        /* the panel takes whole rows: boxes sharing rows go as one band */
        for (int i = 0; i < p->ndirty; i++) {
            for (int j = i + 1; j < p->ndirty; j++) {
                if (p->dirty[j].y0 < p->dirty[i].y1 && p->dirty[i].y0 < p->dirty[j].y1) {
                    p->dirty[i] = r_or(p->dirty[i], p->dirty[j]);
                    p->dirty[j] = p->dirty[--p->ndirty];
                    j = i;
                }
            }
        }
    }
    for (int i = 0; i < p->ndirty; i++) {
        present(p, p->dirty[i]);
    }
#ifdef AOS_SIM_BUILTIN
    if (p->bench && p->ndirty && !p->aod) {
        uint8_t row[H] = { 0 };
        for (int i = 0; i < p->ndirty; i++) {
            memset(row + p->dirty[i].y0, 1, (size_t)(p->dirty[i].y1 - p->dirty[i].y0));
        }
        for (int y = 0; y < H; y++) p->b_rows += row[y];
        p->b_draws++;
    }
    uint32_t t = up_ms();
    if (p->bench && t - p->b_t0 >= 5000) {
        printf("[pendulo] %.1f draws/s, %u rows a draw (%.0f %% of the screen); "
               "swing %.1f deg, %.2f beats/s, g in the plane %.2f, angle %.1f deg\n",
               p->b_draws * 1000.0 / (t - p->b_t0),
               (unsigned)(p->b_draws ? p->b_rows / p->b_draws : 0),
               p->b_draws ? 100.0 * p->b_rows / p->b_draws / H : 0.0,
               p->b_amp / DEG, (p->beats - p->b_beats) * 1000.0 / (t - p->b_t0), p->gp,
               p->phi / DEG);
        p->b_amp = 0;
        p->b_beats = p->beats;
        p->b_t0 = t;
        p->b_draws = p->b_rows = 0;
    }
#endif
    p->ndirty = 0;
}

static void item_set(pend_t *p, int it, int32_t st)
{
    if (p->st[it] == st) {
        return;
    }
    rect_t old = p->box[it];
    p->st[it] = st;
    p->box[it] = hand_box(p, it);
    if (p->drawn) {
        dirty_add(p, old);
        dirty_add(p, p->box[it]);
    }
}

static void pend_set(pend_t *p, float th)
{
    /* a tenth of a pixel at the bob is not worth a frame */
    if (p->drawn && fabsf(th - p->d_th) * ROD_L < 0.1f) {
        return;
    }
    rect_t old = p->box[IT_PEND];
    p->d_th = th;
    p->box[IT_PEND] = pend_box(th, p->aod);
    if (p->drawn) {
        dirty_add(p, old);
        dirty_add(p, p->box[IT_PEND]);
    }
}

static void repaint(pend_t *p)
{
    p->drawn = true;
    p->ndirty = 0;
    p->box[IT_PEND] = pend_box(p->aod ? 0 : p->d_th, p->aod);
    render(p, SCREEN);
    present(p, SCREEN);
}

/* -------------------------------------------------------------------------- */
/* The time                                                                   */
/* -------------------------------------------------------------------------- */

static void now_tm(const pend_t *p, struct tm *out)
{
    time_t t = time(NULL) + p->shift;
    localtime_r(&t, out);
}

static void update_hands(pend_t *p)
{
    struct tm t;
    now_tm(p, &t);
    p->now = t;
    int sec = t.tm_sec % 60;
    item_set(p, IT_HOUR, ((t.tm_hour % 12) * 60 + t.tm_min) * 5);          /* 0.5 deg a minute */
    if (p->aod) {
        item_set(p, IT_MIN, t.tm_min * 60);
        item_set(p, IT_SEC, INT32_MIN);
    } else {
        item_set(p, IT_MIN, t.tm_min * 60 + (sec / 10) * 10);              /* every 10 s */
        item_set(p, IT_SEC, p->cfg.seconds ? sec * 60 : INT32_MIN);
    }
}

/* -------------------------------------------------------------------------- */
/* The pendulum                                                               */
/* -------------------------------------------------------------------------- */

static inline float wrap_pi(float a)
{
    while (a > PI_F) a -= 2 * PI_F;
    while (a < -PI_F) a += 2 * PI_F;
    return a;
}

static void tick_sound(pend_t *p)
{
    if (!p->cfg.tick || aos_hal_audio_is_playing()) {
        return;
    }
    /* tick, tock: a click a little higher, then lower */
    aos_hal_beep((p->beats & 1) ? 1500 : 1900, 6);
}

static void physics(pend_t *p, float dt)
{
    float rx, ry, rz;
    if (!aos_watchface_gravity(&rx, &ry, &rz)) {
        rx = 0; ry = 1; rz = 0;
    }
#ifdef AOS_SIM_BUILTIN
    if (p->shake_at && up_ms() >= p->shake_at && up_ms() < p->shake_at + 1400) {
        /* a hand shaking the watch from side to side, 4 times a second */
        float t = (up_ms() - p->shake_at) / 1000.0f;
        rx += 1.1f * sinf(t * 2 * PI_F * 4.0f);
        ry += 0.4f * sinf(t * 2 * PI_F * 6.0f + 1);
    }
#endif
    if (!p->primed) {
        p->glx = rx; p->gly = ry; p->glz = rz;
        p->gp = sqrtf(rx * rx + ry * ry);
        p->phi = atan2f(rx, ry);
        /* it was swinging all along: start at the end of a swing */
        p->th = p->gp > G_STOP ? clampf(p->phi + AMP, -TH_MAX, TH_MAX) : 0;
        p->om = 0;
        p->primed = true;
        return;
    }
    float k = 1.0f - expf(-dt / G_TAU);
    p->glx += (rx - p->glx) * k;
    p->gly += (ry - p->gly) * k;
    p->glz += (rz - p->glz) * k;
    float gp = sqrtf(p->glx * p->glx + p->gly * p->gly);
    float phi = atan2f(p->glx, p->gly);
    /* the watch turned in its plane: the pendulum did not */
    if (gp > 0.25f && p->gp > 0.25f) {
        p->th += ROT_FOLLOW * wrap_pi(phi - p->phi);
    }
    p->gp = gp;
    p->phi = phi;
    float hx = rx - p->glx, hy = ry - p->gly;
    float ex = p->glx + SHAKE_GAIN * hx;
    float ey = p->gly + SHAKE_GAIN * hy;
    /* A hand shakes a watch at a few times a second, far above the
     * pendulum's own beat, and that alone barely moves it. A real clock
     * shaken that hard rattles: its suspension gives, it knocks the case.
     * So the shaking also feeds the swing it already has. */
    float shake = sqrtf(hx * hx + hy * hy) - SHAKE_FLOOR;
    if (shake > 0 && dt > 0) {
        p->om += (p->om >= 0 ? 1.0f : -1.0f) * SHAKE_PUMP * LV_MIN(shake, 2.0f) * dt;
    }

    /* the escapement's push, sized to balance the damping at AMP */
    float w = sqrtf(K_G * gp);
    float kick = w > 0.1f ? w * AMP * (1.0f - expf(-DAMP * PI_F / (2 * w))) : 0;

    /* Nearly flat, what little gravity is left in the plane is the table's
     * tilt and the sensor's error: the pivot's friction holds the pendulum
     * where it was, as a clock laid down, instead of rolling it to a side. */
    float drive = clampf((gp - G_HOLD) / (G_STOP - G_HOLD), 0, 1);
    float damp = DAMP + (1.0f - drive) * 3.0f;

    int n = (int)ceilf(dt / SUBSTEP);
    if (n < 1) n = 1;
    if (n > 60) n = 60;
    float h = dt / n;
    for (int i = 0; i < n; i++) {
        float rel0 = wrap_pi(p->th - phi);
        float acc = drive * K_G * (ex * cosf(p->th) - ey * sinf(p->th)) - damp * p->om;
        p->om += acc * h;
        p->th += p->om * h;
        float rel1 = wrap_pi(p->th - phi);
        if (gp > G_STOP && fabsf(rel1) < 0.6f && ((rel0 < 0) != (rel1 < 0))) {
            /* past the bottom: the escape wheel lets a tooth go */
            p->om += p->om >= 0 ? kick : -kick;
            p->beats++;
            if (fabsf(p->om) > 0.3f) {
                tick_sound(p);
            }
        }
        if (p->th > TH_MAX) {
            p->th = TH_MAX;
            if (p->om > 0) p->om = -p->om * BOUNCE;
        } else if (p->th < -TH_MAX) {
            p->th = -TH_MAX;
            if (p->om < 0) p->om = -p->om * BOUNCE;
        }
    }
#ifdef AOS_SIM_BUILTIN
    p->b_amp = LV_MAX(p->b_amp, fabsf(wrap_pi(p->th - phi)));
#endif
    /* stopped dead at the bottom with gravity to drive it: started, as a
     * hand starts a clock */
    if (gp > G_STOP && fabsf(wrap_pi(p->th - phi)) < 0.01f && fabsf(p->om) < 0.02f) {
        p->om = w * AMP;
    }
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
            if (slash) {
                snprintf(out, n, "%.*s/" CFG_FILE, (int)(slash - path), path);
                return;
            }
        }
    }
    snprintf(out, n, "%s/" CFG_FILE, aos_hal_path_data());
}

static bool parse_hex(const char *v, uint32_t *out)
{
    if (*v == '#') {
        v++;
    }
    char *end;
    unsigned long x = strtoul(v, &end, 16);
    if (end - v != 6) {
        return false;
    }
    *out = (uint32_t)x;
    return true;
}

static size_t cfg_read(char *txt, size_t n)
{
    char path[128];
    cfg_path(path, sizeof(path));
    txt[0] = '\0';
    FILE *f = fopen(path, "r");
    if (!f) {
        return 0;
    }
    size_t got = fread(txt, 1, n - 1, f);
    fclose(f);
    txt[got] = '\0';
    return got;
}

/* Reads the file; true if what is drawn once (style, colours) changed. */
static bool cfg_load(pend_t *p)
{
    char txt[256];
    cfg_read(txt, sizeof(txt));
#ifdef AOS_SIM_BUILTIN
    const char *e = getenv("PENDULO_ESTILO");
    if (e) {
        size_t n = strlen(txt);
        snprintf(txt + n, sizeof(txt) - n, "\nestilo=%s\n", e);
    }
#endif
    if (p->cfg_sig[0] && strcmp(txt, p->cfg_sig) == 0) {
        return false;
    }
    snprintf(p->cfg_sig, sizeof(p->cfg_sig), "%s", txt[0] ? txt : "-");

    cfg_t old = p->cfg;
    cfg_t *c = &p->cfg;
    c->style = ST_MADERA;
    c->seconds = true;
    c->tick = false;
    c->fluid = false;
    uint32_t col[4];
    bool have[4] = { false, false, false, false };
    static const char *const CKEY[4] = { "caja", "esfera", "agujas", "pendulo" };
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
            if (strcmp(k, "estilo") == 0) {
                for (int i = 0; i < NSTYLES; i++) {
                    if (strcmp(v, STYLE_KEY[i]) == 0) c->style = i;
                }
            } else if (strcmp(k, "segundero") == 0) {
                c->seconds = atoi(v) != 0;
            } else if (strcmp(k, "tictac") == 0) {
                c->tick = atoi(v) != 0;
            } else if (strcmp(k, "fluida") == 0) {
                c->fluid = atoi(v) != 0;
            } else {
                for (int i = 0; i < 4; i++) {
                    if (strcmp(k, CKEY[i]) == 0) have[i] = parse_hex(v, &col[i]);
                }
            }
        }
        line = next;
    }
    c->col = STYLE_COL[c->style];
    if (have[0]) c->col.caja = col[0];
    if (have[1]) c->col.esfera = col[1];
    if (have[2]) c->col.agujas = col[2];
    if (have[3]) c->col.pendulo = col[3];
    return old.style != c->style || memcmp(&old.col, &c->col, sizeof(c->col)) != 0 ||
           old.seconds != c->seconds;
}

static bool cfg_fluid(void)
{
    char txt[256];
    cfg_read(txt, sizeof(txt));
    const char *f = strstr(txt, "fluida=");
    return f && (f == txt || f[-1] == '\n') && f[7] == '1';
}

/* -------------------------------------------------------------------------- */
/* The face's callbacks                                                       */
/* -------------------------------------------------------------------------- */

static void *create(lv_obj_t *root)
{
    pend_t *p = calloc(1, sizeof(*p));
    if (!p) {
        return NULL;
    }
    p->root = root;
    p->bg = malloc(W * H * sizeof(uint16_t));
    p->big = malloc(W * H * sizeof(uint16_t));
    if (!p->bg || !p->big) {
        free(p->bg);
        free(p->big);
        free(p);
        return NULL;
    }
#ifndef AOS_SIM_BUILTIN
    for (int i = 0; i < 2; i++) {
        p->strip[i] = heap_caps_malloc(W * STRIP * sizeof(uint16_t), MALLOC_CAP_SPIRAM);
    }
    if (!p->strip[0] || !p->strip[1]) {
        heap_caps_free(p->strip[0]);
        heap_caps_free(p->strip[1]);
        p->strip[0] = p->strip[1] = NULL;
    }
#endif
    for (int i = 0; i < IT_N; i++) {
        p->st[i] = INT32_MIN;
    }
    cfg_load(p);
    p->cfg_ms = up_ms();
#ifdef AOS_SIM_BUILTIN
    /* PENDULO_HORA="HH:MM:SS": the dial shows that time, going on from it */
    const char *hora = getenv("PENDULO_HORA");
    if (hora) {
        int hh = 0, mm = 0, ss = 0;
        struct tm t;
        time_t now = time(NULL);
        localtime_r(&now, &t);
        if (sscanf(hora, "%d:%d:%d", &hh, &mm, &ss) >= 2) {
            p->shift = ((hh - t.tm_hour) * 60 + (mm - t.tm_min)) * 60 + (ss - t.tm_sec);
        }
    }
    /* PENDULO_ANG=<degrees>: the pendulum held at that angle */
    const char *ang = getenv("PENDULO_ANG");
    if (ang) {
        p->fixed = true;
        p->fixed_th = strtof(ang, NULL) * DEG;
    }
    /* PENDULO_SACUDIDA=<ms>: a shake that long after the face is made */
    const char *sh = getenv("PENDULO_SACUDIDA");
    if (sh) {
        p->shake_at = up_ms() + (uint32_t)strtoul(sh, NULL, 10);
    }
    p->bench = getenv("PENDULO_BENCH") != NULL;
    p->b_t0 = up_ms();
#endif
    draw_bg(p);
    p->canvas = lv_canvas_create(root);
    lv_canvas_set_buffer(p->canvas, p->big, W, H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(p->canvas, 0, 0);
    lv_obj_remove_flag(p->canvas, LV_OBJ_FLAG_CLICKABLE);

    physics(p, 0);
#ifdef AOS_SIM_BUILTIN
    if (p->fixed) p->th = p->fixed_th;
#endif
    p->d_th = p->th;
    update_hands(p);
    repaint(p);
    return p;
}

static void refresh(void *ctx, const struct tm *now)
{
    (void)now;
    pend_t *p = ctx;
    if (!p) {
        return;
    }
    if (!p->aod) {
        uint32_t t = up_ms();
        if (t - p->cfg_ms >= CFG_EVERY) {
            p->cfg_ms = t;
            if (cfg_load(p)) {
                draw_bg(p);
                for (int i = IT_HOUR; i <= IT_SEC; i++) p->st[i] = INT32_MIN;
                p->drawn = false;
                update_hands(p);
                repaint(p);
                return;
            }
        }
    }
    update_hands(p);
    flush(p);
}

static void frame(void *ctx, uint32_t dt_ms)
{
    pend_t *p = ctx;
    if (!p || p->aod) {
        return;
    }
    physics(p, dt_ms / 1000.0f);
#ifdef AOS_SIM_BUILTIN
    if (p->fixed) p->th = p->fixed_th;
#endif
    pend_set(p, p->th);
    update_hands(p);
    flush(p);
}

static void set_aod(void *ctx, bool aod)
{
    pend_t *p = ctx;
    if (!p || p->aod == aod) {
        return;
    }
    p->aod = aod;
    if (!aod) {
        if (cfg_load(p)) {
            draw_bg(p);
        }
        p->cfg_ms = up_ms();
        /* it comes back swinging, wherever "down" is now */
        p->primed = false;
        physics(p, 0);
#ifdef AOS_SIM_BUILTIN
        if (p->fixed) p->th = p->fixed_th;
#endif
        p->d_th = p->th;
    }
    p->drawn = false;
    for (int i = IT_HOUR; i <= IT_SEC; i++) {
        p->st[i] = INT32_MIN;
    }
    update_hands(p);
    repaint(p);
}

/* A tap in the door gives the pendulum a push, away from the finger. */
static bool touch(void *ctx, aos_face_touch_t what, int x, int y)
{
    pend_t *p = ctx;
    if (!p || p->aod || what != AOS_FACE_TOUCH_TAP) {
        return false;
    }
    if (x < WX0 || x >= WX1 || y < WY0 || y >= WY1) {
        return false;
    }
    float bx, by;
    bob_at(p->th, &bx, &by);
    p->om += (x < bx ? 1.0f : -1.0f) * 1.6f;
    return true;
}

static void destroy(void *ctx)
{
    pend_t *p = ctx;
    if (!p) {
        return;
    }
#ifndef AOS_SIM_BUILTIN
    if (p->strip[0]) {
        /* the last strip may still be on its way to the panel */
        uint32_t t0 = up_ms();
        while (up_ms() - t0 < 3) {
        }
        heap_caps_free(p->strip[0]);
        heap_caps_free(p->strip[1]);
    }
#endif
    free(p->bg);
    free(p->big);
    free(p);
}

static bool pendulo_get(aos_watchface_t *face)
{
    face->id       = FACE_ID;
    face->name     = N_("Péndulo");
    face->create   = create;
    face->refresh  = refresh;
    face->set_aod  = set_aod;
    face->destroy  = destroy;
    face->flags    = AOS_FACE_FLAG_TOUCH;
    face->touch    = touch;
    face->frame    = frame;
    face->frame_ms = cfg_fluid() ? STEP_FLUID : STEP_MS;
    return true;
}

AOS_FACE_ENTRY(pendulo_get);
