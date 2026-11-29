/*
 * FLIPPER - the picture (see fp_draw.h)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
#include "fp_draw.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define PI_F 3.14159265f

static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
static inline int   clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
/* fminf/fmaxf are not in the firmware's symbol table */
static inline float fmn(float a, float b) { return a < b ? a : b; }
static inline float fmx(float a, float b) { return a > b ? a : b; }

static inline float cr(uint32_t c) { return (float)((c >> 16) & 0xFF); }
static inline float cg(uint32_t c) { return (float)((c >> 8) & 0xFF); }
static inline float cb(uint32_t c) { return (float)(c & 0xFF); }

/* ---- pixels in the panel's byte order -------------------------------------
 * Byte by byte on purpose: written as a 16-bit swap gcc may call a libgcc
 * helper the firmware does not lend (__bswapsi2, APP-GUIDE "The build"). */

static inline void px_get(const uint16_t *p, int *r, int *g, int *b)
{
    const uint8_t *q = (const uint8_t *)p;
    int v = ((int)q[0] << 8) | q[1];
    *r = v >> 11;
    *g = (v >> 5) & 63;
    *b = v & 31;
}

static inline void px_put(uint16_t *p, int r, int g, int b)
{
    int v = (r << 11) | (g << 5) | b;
    uint8_t *q = (uint8_t *)p;
    q[0] = (uint8_t)(v >> 8);
    q[1] = (uint8_t)v;
}

static inline uint16_t be_of(int r8, int g8, int b8)
{
    int v = ((r8 >> 3) << 11) | ((g8 >> 2) << 5) | (b8 >> 3);
    uint16_t out;
    uint8_t *q = (uint8_t *)&out;
    q[0] = (uint8_t)(v >> 8);
    q[1] = (uint8_t)v;
    return out;
}

/* adds a native RGB565 value channel by channel, saturating */
static inline void px_add565(uint16_t *p, uint16_t a)
{
    int r, g, b;
    px_get(p, &r, &g, &b);
    r += a >> 11;
    g += (a >> 5) & 63;
    b += a & 31;
    px_put(p, r > 31 ? 31 : r, g > 63 ? 63 : g, b > 31 ? 31 : b);
}

/* adds 0..255 channels, saturating */
static inline void px_add8(uint16_t *p, float r8, float g8, float b8)
{
    int r, g, b;
    px_get(p, &r, &g, &b);
    r += (int)(r8 * (31.0f / 255.0f));
    g += (int)(g8 * (63.0f / 255.0f));
    b += (int)(b8 * (31.0f / 255.0f));
    px_put(p, r > 31 ? 31 : r, g > 63 ? 63 : g, b > 31 ? 31 : b);
}

/* blends towards a 0..255 colour by k 0..1 */
static inline void px_mix8(uint16_t *p, float r8, float g8, float b8, float k)
{
    int r, g, b;
    px_get(p, &r, &g, &b);
    float fr = (float)r * (255.0f / 31.0f), fg = (float)g * (255.0f / 63.0f), fb = (float)b * (255.0f / 31.0f);
    fr += (r8 - fr) * k;
    fg += (g8 - fg) * k;
    fb += (b8 - fb) * k;
    px_put(p, clampi((int)(fr * (31.0f / 255.0f) + 0.5f), 0, 31), clampi((int)(fg * (63.0f / 255.0f) + 0.5f), 0, 63),
           clampi((int)(fb * (31.0f / 255.0f) + 0.5f), 0, 31));
}

/* ---- the painting buffer: 8-bit RGB ---------------------------------------- */

typedef struct {
    uint8_t *p;
    int w, h, ox, oy;           /* ox, oy: the table point at its (0, 0) */
} acc_t;

static bool acc_new(acc_t *c, int ox, int oy, int w, int h)
{
    c->p = (uint8_t *)fp_malloc((size_t)w * h * 3);
    if (!c->p) return false;
    memset(c->p, 0, (size_t)w * h * 3);
    c->w = w;
    c->h = h;
    c->ox = ox;
    c->oy = oy;
    return true;
}

static inline uint8_t *acc_at(acc_t *c, int x, int y)
{
    x -= c->ox;
    y -= c->oy;
    if (x < 0 || y < 0 || x >= c->w || y >= c->h) return NULL;
    return c->p + ((size_t)y * c->w + x) * 3;
}

static inline void acc_add(acc_t *c, int x, int y, float r, float g, float b)
{
    uint8_t *q = acc_at(c, x, y);
    if (!q) return;
    int v;
    v = q[0] + (int)r;
    q[0] = (uint8_t)(v > 255 ? 255 : v);
    v = q[1] + (int)g;
    q[1] = (uint8_t)(v > 255 ? 255 : v);
    v = q[2] + (int)b;
    q[2] = (uint8_t)(v > 255 ? 255 : v);
}

static inline void acc_mix(acc_t *c, int x, int y, float r, float g, float b, float k)
{
    uint8_t *q = acc_at(c, x, y);
    if (!q || k <= 0) return;
    if (k > 1) k = 1;
    q[0] = (uint8_t)clampi((int)((float)q[0] + (r - (float)q[0]) * k), 0, 255);
    q[1] = (uint8_t)clampi((int)((float)q[1] + (g - (float)q[1]) * k), 0, 255);
    q[2] = (uint8_t)clampi((int)((float)q[2] + (b - (float)q[2]) * k), 0, 255);
}

static float seg_dist(float px, float py, float x0, float y0, float x1, float y1)
{
    float dx = x1 - x0, dy = y1 - y0;
    float l2 = dx * dx + dy * dy;
    float u = l2 > 1e-6f ? ((px - x0) * dx + (py - y0) * dy) / l2 : 0;
    u = clampf(u, 0, 1);
    float ex = px - (x0 + dx * u), ey = py - (y0 + dy * u);
    return sqrtf(ex * ex + ey * ey);
}

/* the neon tube's light at distance d from its axis */
static void tube(float d, float core, float glow, float gi, uint32_t col, float *r, float *g, float *b)
{
    float cc = clampf(core - d + 0.5f, 0, 1);
    float gl = 0;
    if (d < glow) {
        float k = d / (glow * 0.22f);
        gl = gi / (1.0f + k * k) * (1.0f - d / glow);
    }
    float w = 0.55f;    /* how white the core burns */
    *r = cr(col) * gl + (255.0f * w + cr(col) * (1 - w)) * cc;
    *g = cg(col) * gl + (255.0f * w + cg(col) * (1 - w)) * cc;
    *b = cb(col) * gl + (255.0f * w + cb(col) * (1 - w)) * cc;
}

static void neon_seg(acc_t *c, float x0, float y0, float x1, float y1, uint32_t col, float core, float glow, float gi)
{
    float m = glow + core + 1;
    int bx0 = (int)floorf(fmn(x0, x1) - m), bx1 = (int)ceilf(fmx(x0, x1) + m);
    int by0 = (int)floorf(fmn(y0, y1) - m), by1 = (int)ceilf(fmx(y0, y1) + m);
    for (int y = by0; y <= by1; y++) {
        for (int x = bx0; x <= bx1; x++) {
            float d = seg_dist((float)x + 0.5f, (float)y + 0.5f, x0, y0, x1, y1);
            if (d >= glow && d > core + 0.5f) continue;
            float r, g, b;
            tube(d, core, glow, gi, col, &r, &g, &b);
            acc_add(c, x, y, r, g, b);
        }
    }
}

/* a ring of radius rad (d measured from the circle) */
static void neon_ring(acc_t *c, float cx, float cy, float rad, uint32_t col, float core, float glow, float gi)
{
    float m = rad + glow + core + 1;
    for (int y = (int)floorf(cy - m); y <= (int)ceilf(cy + m); y++) {
        for (int x = (int)floorf(cx - m); x <= (int)ceilf(cx + m); x++) {
            float dx = (float)x + 0.5f - cx, dy = (float)y + 0.5f - cy;
            float d = fabsf(sqrtf(dx * dx + dy * dy) - rad);
            if (d >= glow && d > core + 0.5f) continue;
            float r, g, b;
            tube(d, core, glow, gi, col, &r, &g, &b);
            acc_add(c, x, y, r, g, b);
        }
    }
}

/* a filled disc, blended (k at the centre falling to kedge at the rim) */
static void fill_disc(acc_t *c, float cx, float cy, float rad, uint32_t col, float k, float kedge)
{
    for (int y = (int)floorf(cy - rad - 1); y <= (int)ceilf(cy + rad + 1); y++) {
        for (int x = (int)floorf(cx - rad - 1); x <= (int)ceilf(cx + rad + 1); x++) {
            float dx = (float)x + 0.5f - cx, dy = (float)y + 0.5f - cy;
            float d = sqrtf(dx * dx + dy * dy);
            float cov = clampf(rad - d + 0.5f, 0, 1);
            if (cov <= 0) continue;
            float kk = k + (kedge - k) * (d / rad);
            acc_mix(c, x, y, cr(col), cg(col), cb(col), kk * cov);
        }
    }
}

/* a filled triangle, blended */
static void fill_tri(acc_t *c, float ax, float ay, float bx, float by, float qx, float qy, uint32_t col, float k)
{
    int x0 = (int)floorf(fmn(ax, fmn(bx, qx))), x1 = (int)ceilf(fmx(ax, fmx(bx, qx)));
    int y0 = (int)floorf(fmn(ay, fmn(by, qy))), y1 = (int)ceilf(fmx(ay, fmx(by, qy)));
    float area = (bx - ax) * (qy - ay) - (by - ay) * (qx - ax);
    float sg = area < 0 ? -1.0f : 1.0f;
    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            float px = (float)x + 0.5f, py = (float)y + 0.5f;
            float e0 = ((bx - ax) * (py - ay) - (by - ay) * (px - ax)) * sg;
            float e1 = ((qx - bx) * (py - by) - (qy - by) * (px - bx)) * sg;
            float e2 = ((ax - qx) * (py - qy) - (ay - qy) * (px - qx)) * sg;
            if (e0 < 0 || e1 < 0 || e2 < 0) continue;
            acc_mix(c, x, y, cr(col), cg(col), cb(col), k);
        }
    }
}

/* a text mask, added in a colour (centred on cx, cy) */
static void acc_mask(acc_t *c, const fp_mask_t *m, int cx, int cy, uint32_t col, float k)
{
    if (!m->a) return;
    int x0 = cx - m->w / 2, y0 = cy - m->h / 2;
    for (int y = 0; y < m->h; y++) {
        for (int x = 0; x < m->w; x++) {
            float a = (float)m->a[y * m->w + x] * (1.0f / 255.0f) * k;
            if (a <= 0.01f) continue;
            acc_add(c, x0 + x, y0 + y, cr(col) * a, cg(col) * a, cb(col) * a);
        }
    }
}

/* ---- lamps ---------------------------------------------------------------- */

/* one lamp; on = false paints the insert switched off (into the table) */
static void lamp_paint(acc_t *c, const fp_lamp_t *l, const fp_art_t *a, bool on)
{
    float k = on ? 1.0f : 0.20f;
    uint32_t col = l->col;
    float s = (float)l->size;
    switch (l->shape) {
    case LS_DOT:
        if (on) {
            neon_ring(c, l->x, l->y, 0, col, s, s + 7, 0.9f);
        } else {
            fill_disc(c, l->x, l->y, s, col, 0.30f, 0.20f);
            neon_ring(c, l->x, l->y, s, col, 0.6f, 3, 0.25f);
        }
        break;
    case LS_RING:
        if (on) {
            neon_ring(c, l->x, l->y, s, col, 1.4f, 9, 1.0f);
            fill_disc(c, l->x, l->y, s - 1.5f, col, 0.0f, 0.0f);
        } else {
            neon_ring(c, l->x, l->y, s, col, 0.8f, 3, 0.25f);
        }
        break;
    case LS_ARROW: {
        float ux = cosf(l->ang), uy = sinf(l->ang);
        float nx = -uy, ny = ux;
        float tx = l->x + ux * s, ty = l->y + uy * s;
        float b0x = l->x - ux * s * 0.6f + nx * s * 0.8f, b0y = l->y - uy * s * 0.6f + ny * s * 0.8f;
        float b1x = l->x - ux * s * 0.6f - nx * s * 0.8f, b1y = l->y - uy * s * 0.6f - ny * s * 0.8f;
        if (on) {
            fill_tri(c, tx, ty, b0x, b0y, b1x, b1y, 0xFFFFFF, 0.55f);
            neon_seg(c, tx, ty, b0x, b0y, col, 1.0f, 8, 0.9f);
            neon_seg(c, b0x, b0y, b1x, b1y, col, 1.0f, 8, 0.9f);
            neon_seg(c, b1x, b1y, tx, ty, col, 1.0f, 8, 0.9f);
        } else {
            fill_tri(c, tx, ty, b0x, b0y, b1x, b1y, col, 0.22f);
            neon_seg(c, tx, ty, b0x, b0y, col, 0.5f, 3, 0.25f);
            neon_seg(c, b0x, b0y, b1x, b1y, col, 0.5f, 3, 0.25f);
            neon_seg(c, b1x, b1y, tx, ty, col, 0.5f, 3, 0.25f);
        }
        break;
    }
    case LS_DIGIT: {
        const fp_mask_t *m = l->digit < 10 ? &a->ldig[l->digit] : NULL;
        if (on) {
            neon_ring(c, l->x, l->y, s, col, 1.4f, 9, 1.0f);
            if (m) acc_mask(c, m, (int)l->x, (int)l->y, 0xFFFFFF, 1.0f);
        } else {
            neon_ring(c, l->x, l->y, s, col, 0.7f, 3, 0.25f);
            if (m) acc_mask(c, m, (int)l->x, (int)l->y, col, 0.45f);
        }
        break;
    }
    default:
        break;
    }
    (void)k;
}

/* ---- sprites from a small painting --------------------------------------- */

static bool spr_from(fp_spr_t *s, acc_t *c)
{
    s->x = (int16_t)c->ox;
    s->y = (int16_t)c->oy;
    s->w = (int16_t)c->w;
    s->h = (int16_t)c->h;
    s->px = (uint16_t *)fp_malloc((size_t)c->w * c->h * 2);
    if (!s->px) return false;
    for (int i = 0; i < c->w * c->h; i++) {
        const uint8_t *q = c->p + (size_t)i * 3;
        s->px[i] = (uint16_t)(((q[0] >> 3) << 11) | ((q[1] >> 2) << 5) | (q[2] >> 3));
    }
    return true;
}

static void spr_free(fp_spr_t *s)
{
    free(s->px);
    s->px = NULL;
}

/* ---- the text's halo ------------------------------------------------------ */

/* box blur, twice, grown by r on each side */
static bool mask_glow(fp_mask_t *dst, const fp_mask_t *src, int r)
{
    if (!src->a) return false;
    int w = src->w + 2 * r, h = src->h + 2 * r;
    uint16_t *t0 = (uint16_t *)fp_malloc((size_t)w * h * 2);
    uint16_t *t1 = (uint16_t *)fp_malloc((size_t)w * h * 2);
    dst->a = (uint8_t *)fp_malloc((size_t)w * h);
    if (!t0 || !t1 || !dst->a) {
        free(t0);
        free(t1);
        free(dst->a);
        dst->a = NULL;
        return false;
    }
    memset(t0, 0, (size_t)w * h * 2);
    for (int y = 0; y < src->h; y++)
        for (int x = 0; x < src->w; x++) t0[(y + r) * w + x + r] = src->a[y * src->w + x];
    const int n = 2 * r + 1;
    for (int pass = 0; pass < 2; pass++) {
        /* rows */
        for (int y = 0; y < h; y++) {
            int sum = 0;
            for (int x = -r; x < w + r; x++) {
                int add = x + r < w ? t0[y * w + x + r] : 0;
                int sub = x - r - 1 >= 0 ? t0[y * w + x - r - 1] : 0;
                sum += add - sub;
                if (x >= 0 && x < w) t1[y * w + x] = (uint16_t)(sum / n);
            }
        }
        /* columns */
        for (int x = 0; x < w; x++) {
            int sum = 0;
            for (int y = -r; y < h + r; y++) {
                int add = y + r < h ? t1[(y + r) * w + x] : 0;
                int sub = y - r - 1 >= 0 ? t1[(y - r - 1) * w + x] : 0;
                sum += add - sub;
                if (y >= 0 && y < h) t0[y * w + x] = (uint16_t)(sum / n);
            }
        }
    }
    for (int i = 0; i < w * h; i++) {
        int v = t0[i] * 2;
        dst->a[i] = (uint8_t)(v > 255 ? 255 : v);
    }
    dst->w = (int16_t)w;
    dst->h = (int16_t)h;
    free(t0);
    free(t1);
    return true;
}

/* ---- the table ------------------------------------------------------------- */

static void paint_base(acc_t *c)
{
    for (int y = 0; y < FP_H; y++) {
        float k = (float)y / FP_H;
        float r = 5 + 5 * k, g = 3 + 1 * k, b = 16 + 2 * (1 - k);
        for (int x = 0; x < FP_W; x++) {
            uint8_t *q = acc_at(c, x, y);
            /* a faint grid, brighter towards the flippers */
            bool line = (x % 23) == 11 || (y % 23) == 5;
            float gl = line ? 4.0f + 6.0f * k : 0;
            q[0] = (uint8_t)(r + gl * 1.2f);
            q[1] = (uint8_t)(g + gl * 0.3f);
            q[2] = (uint8_t)(b + gl * 1.6f);
        }
    }
}

/* black outside the cabinet: beyond the side walls and above the arch */
static void paint_outside(acc_t *c)
{
    const float cx = 185.0f, cy = 185.0f, rr = 177.0f;
    for (int y = 0; y < FP_H; y++) {
        for (int x = 0; x < FP_W; x++) {
            bool out = x < 8 || x > 362;
            if (y < 185) {
                float dx = (float)x + 0.5f - cx, dy = (float)y + 0.5f - cy;
                if (dx * dx + dy * dy > rr * rr) out = true;
            }
            if (out) {
                uint8_t *q = acc_at(c, x, y);
                q[0] = q[1] = q[2] = 0;
            }
        }
    }
    /* the plunger lane: a darker floor */
    for (int y = 200; y < FP_H; y++) {
        for (int x = 339; x < 362; x++) {
            uint8_t *q = acc_at(c, x, y);
            q[0] = (uint8_t)(q[0] / 2);
            q[1] = (uint8_t)(q[1] / 2);
            q[2] = (uint8_t)(q[2] / 2 + 4);
        }
    }
}

static void paint_deco(acc_t *c, const fp_art_t *a)
{
    /* a big faint sun behind the bumpers and the name across the middle */
    neon_ring(c, 177, 200, 92, 0xFF2BD6, 0.6f, 10, 0.18f);
    neon_ring(c, 177, 200, 70, 0x9D5CFF, 0.4f, 6, 0.12f);
    if (a->word[W_LOGO].a) {
        acc_mask(c, &a->word_glow[W_LOGO], 173, 418, 0xFF2BD6, 0.30f);
        acc_mask(c, &a->word[W_LOGO], 173, 418, 0xFF6AD8, 0.28f);
    }
    /* the rollover buttons across the inlanes and outlanes */
    const float lx[4][2] = { { 12, 30 }, { 38, 62 }, { 284, 308 }, { 316, 334 } };
    for (int i = 0; i < 4; i++) neon_seg(c, lx[i][0], 548, lx[i][1], 548, 0x6070A0, 0.5f, 2, 0.3f);
    /* the drain: an apron line under the flippers */
    neon_seg(c, 40, 712, 306, 712, 0x302050, 0.6f, 4, 0.4f);
}

static void paint_ramp(acc_t *c, uint8_t *over, const fp_ramp_t *r)
{
    const float half = 9.0f;
    /* the plastic: the path's band, smoked orange */
    for (int i = 0; i + 1 < r->n; i++) {
        float x0 = r->x[i], y0 = r->y[i], x1 = r->x[i + 1], y1 = r->y[i + 1];
        int bx0 = (int)floorf(fmn(x0, x1) - half - 1), bx1 = (int)ceilf(fmx(x0, x1) + half + 1);
        int by0 = (int)floorf(fmn(y0, y1) - half - 1), by1 = (int)ceilf(fmx(y0, y1) + half + 1);
        for (int y = by0; y <= by1; y++) {
            for (int x = bx0; x <= bx1; x++) {
                float d = seg_dist((float)x + 0.5f, (float)y + 0.5f, x0, y0, x1, y1);
                if (d > half) continue;
                uint8_t *q = acc_at(c, x, y);
                if (!q) continue;
                /* mark it once (the segments overlap at the joints) */
                q[0] = (uint8_t)clampi(q[0] < 40 ? 40 : q[0], 0, 255);
                q[1] = (uint8_t)clampi(q[1] < 14 ? 14 : q[1], 0, 255);
                q[2] = (uint8_t)clampi(q[2] < 10 ? 10 : q[2], 0, 255);
            }
        }
    }
    /* the two rails, offset along the path's normal at each point */
    for (int side = -1; side <= 1; side += 2) {
        float px = 0, py = 0;
        for (int i = 0; i < r->n; i++) {
            int a0 = i > 0 ? i - 1 : 0, a1 = i < r->n - 1 ? i + 1 : r->n - 1;
            float dx = r->x[a1] - r->x[a0], dy = r->y[a1] - r->y[a0];
            float l = sqrtf(dx * dx + dy * dy);
            if (l < 1e-3f) l = 1;
            float nx = -dy / l, ny = dx / l;
            float x = r->x[i] + nx * half * (float)side, y = r->y[i] + ny * half * (float)side;
            if (i > 0) {
                neon_seg(c, px, py, x, y, 0xFF8A1E, 1.1f, 7, 0.7f);
                /* the rail's core goes over a ball rolling under it */
                int bx0 = (int)floorf(fmn(px, x) - 2), bx1 = (int)ceilf(fmx(px, x) + 2);
                int by0 = (int)floorf(fmn(py, y) - 2), by1 = (int)ceilf(fmx(py, y) + 2);
                for (int yy = by0; yy <= by1; yy++) {
                    for (int xx = bx0; xx <= bx1; xx++) {
                        if (xx < 0 || yy < 0 || xx >= FP_W || yy >= FP_H) continue;
                        if (seg_dist((float)xx + 0.5f, (float)yy + 0.5f, px, py, x, y) < 1.6f) {
                            size_t k = (size_t)yy * FP_W + xx;
                            over[k >> 3] |= (uint8_t)(1u << (k & 7));
                        }
                    }
                }
            }
            px = x;
            py = y;
        }
    }
}

static void paint_bumper(acc_t *c, const fp_circ_t *b)
{
    fill_disc(c, b->x, b->y, b->r, b->col, 0.22f, 0.32f);
    fill_disc(c, b->x, b->y, b->r * 0.55f, 0x000000, 0.65f, 0.65f);
    neon_ring(c, b->x, b->y, b->r - 1.0f, b->col, 1.3f, 9, 0.9f);
    neon_ring(c, b->x, b->y, b->r * 0.55f, b->col, 0.9f, 4, 0.5f);
    neon_ring(c, b->x, b->y, 0, 0xFFFFFF, 1.5f, 3, 0.5f);
}

/* the field of the walls: per pixel the nearest tube, so a polyline's
 * joints do not glow twice */
#define FIELD_R 12.0f

typedef struct {
    uint32_t col;
    float    core, gi;
} tube_style_t;

static void paint_walls(acc_t *c, const fp_table_t *t)
{
    uint8_t *dist = (uint8_t *)fp_malloc((size_t)FP_W * FP_H);
    uint8_t *who = (uint8_t *)fp_malloc((size_t)FP_W * FP_H);
    if (!dist || !who) {
        free(dist);
        free(who);
        return;
    }
    memset(dist, 255, (size_t)FP_W * FP_H);
    tube_style_t st[32];
    int nst = 0;
    const int nshape = t->nseg + t->ncirc;
    for (int s = 0; s < nshape; s++) {
        float core, gi;
        uint32_t col;
        bool circle = s >= t->nseg;
        const fp_seg_t *sg = circle ? NULL : &t->seg[s];
        const fp_circ_t *ci = circle ? &t->circ[s - t->nseg] : NULL;
        if (sg) {
            if (sg->vis == VS_RAIL) { core = 1.0f; gi = 0.75f; }
            else if (sg->vis == VS_RUBBER) { core = 1.8f; gi = 1.0f; }
            else continue;
            col = sg->col;
        } else {
            if (ci->vis != 1) continue;
            core = 1.0f;
            gi = 0.8f;
            col = ci->col;
        }
        int k = -1;
        for (int i = 0; i < nst; i++)
            if (st[i].col == col && st[i].core == core) k = i;
        if (k < 0) {
            if (nst >= 32) continue;
            k = nst++;
            st[k].col = col;
            st[k].core = core;
            st[k].gi = gi;
        }
        float bx0, by0, bx1, by1;
        if (sg) {
            bx0 = fmn(sg->x0, sg->x1);
            bx1 = fmx(sg->x0, sg->x1);
            by0 = fmn(sg->y0, sg->y1);
            by1 = fmx(sg->y0, sg->y1);
        } else {
            bx0 = ci->x - ci->r;
            bx1 = ci->x + ci->r;
            by0 = ci->y - ci->r;
            by1 = ci->y + ci->r;
        }
        int x0 = clampi((int)floorf(bx0 - FIELD_R), 0, FP_W - 1), x1 = clampi((int)ceilf(bx1 + FIELD_R), 0, FP_W - 1);
        int y0 = clampi((int)floorf(by0 - FIELD_R), 0, FP_H - 1), y1 = clampi((int)ceilf(by1 + FIELD_R), 0, FP_H - 1);
        for (int y = y0; y <= y1; y++) {
            for (int x = x0; x <= x1; x++) {
                float px = (float)x + 0.5f, py = (float)y + 0.5f, d;
                if (sg) {
                    d = seg_dist(px, py, sg->x0, sg->y0, sg->x1, sg->y1);
                } else {
                    float dx = px - ci->x, dy = py - ci->y;
                    d = fabsf(sqrtf(dx * dx + dy * dy) - ci->r);
                }
                if (d >= FIELD_R) continue;
                int q = (int)(d * 16.0f);
                size_t i = (size_t)y * FP_W + x;
                if (q < dist[i]) {
                    dist[i] = (uint8_t)q;
                    who[i] = (uint8_t)k;
                }
            }
        }
    }
    for (int y = 0; y < FP_H; y++) {
        for (int x = 0; x < FP_W; x++) {
            size_t i = (size_t)y * FP_W + x;
            if (dist[i] == 255) continue;
            const tube_style_t *s = &st[who[i]];
            float r, g, b;
            tube((float)dist[i] / 16.0f, s->core, FIELD_R, s->gi, s->col, &r, &g, &b);
            acc_add(c, x, y, r, g, b);
        }
    }
    free(dist);
    free(who);
}

static void paint_slings(acc_t *c, const fp_table_t *t)
{
    fill_tri(c, 66, 505, 66, 575, 102, 598, 0xFF3D9A, 0.16f);
    fill_tri(c, 280, 505, 280, 575, 244, 598, 0xFF3D9A, 0.16f);
    (void)t;
}

static void paint_saucer(acc_t *c, const fp_table_t *t)
{
    fill_disc(c, t->saucer_x, t->saucer_y, 10, 0x000000, 1.0f, 0.8f);
    neon_ring(c, t->saucer_x, t->saucer_y, 10, 0x3DA0FF, 1.0f, 7, 0.7f);
}

static void paint_drop_slots(acc_t *c, const fp_table_t *t)
{
    for (int i = 0; i < 3; i++) {
        const fp_seg_t *s = &t->seg[t->drop_seg[i]];
        neon_seg(c, s->x0, s->y0, s->x1, s->y1, 0x1E6040, 0.8f, 2, 0.4f);
    }
}

static void to_panel(uint16_t *dst, const acc_t *c)
{
    for (int i = 0; i < c->w * c->h; i++) {
        const uint8_t *q = c->p + (size_t)i * 3;
        dst[i] = be_of(q[0], q[1], q[2]);
    }
}

static bool bake_sprite_lamp(fp_art_t *a, const fp_table_t *t, int i)
{
    const fp_lamp_t *l = &t->lamp[i];
    int m = (int)l->size + 12;
    acc_t c;
    if (!acc_new(&c, (int)l->x - m, (int)l->y - m, 2 * m, 2 * m)) return false;
    lamp_paint(&c, l, a, true);
    bool ok = spr_from(&a->lamp_on[i], &c);
    free(c.p);
    return ok;
}

bool fp_art_bake(fp_art_t *a, const fp_table_t *t)
{
    a->ready = false;
    if (!a->bg) a->bg = (uint16_t *)fp_malloc((size_t)FP_W * FP_H * 2);
    if (!a->over) a->over = (uint8_t *)fp_malloc((size_t)FP_W * FP_H / 8 + 1);
    if (!a->bg || !a->over) return false;
    memset(a->over, 0, (size_t)FP_W * FP_H / 8 + 1);
    for (int i = 0; i < MSG_N; i++)
        if (a->msg[i].a && !a->msg_glow[i].a) mask_glow(&a->msg_glow[i], &a->msg[i], 4);
    for (int i = 0; i < W_N; i++)
        if (a->word[i].a && !a->word_glow[i].a) mask_glow(&a->word_glow[i], &a->word[i], 5);

    acc_t c;
    if (!acc_new(&c, 0, 0, FP_W, FP_H)) return false;
    paint_base(&c);
    paint_deco(&c, a);
    paint_slings(&c, t);
    paint_saucer(&c, t);
    paint_drop_slots(&c, t);
    for (int i = 0; i < LA_N; i++) lamp_paint(&c, &t->lamp[i], a, false);
    paint_walls(&c, t);
    for (int i = 0; i < t->ncirc; i++)
        if (t->circ[i].vis == 2) paint_bumper(&c, &t->circ[i]);
    paint_ramp(&c, a->over, &t->ramp);
    paint_outside(&c);
    to_panel(a->bg, &c);
    free(c.p);

    bool ok = true;
    for (int i = 0; i < LA_N; i++) ok &= bake_sprite_lamp(a, t, i);
    /* the bumpers' flash */
    for (int i = 0, k = 0; i < t->ncirc && k < 3; i++) {
        const fp_circ_t *b = &t->circ[i];
        if (b->vis != 2) continue;
        int m = (int)b->r + 14;
        acc_t s;
        if (!acc_new(&s, (int)b->x - m, (int)b->y - m, 2 * m, 2 * m)) return false;
        neon_ring(&s, b->x, b->y, b->r - 1, 0xFFFFFF, 2.0f, 13, 1.0f);
        neon_ring(&s, b->x, b->y, b->r * 0.55f, b->col, 2.0f, 6, 1.0f);
        ok &= spr_from(&a->bump_flash[b->obj - OB_BUMP0], &s);
        free(s.p);
        k++;
    }
    /* the slings' faces lit */
    for (int i = 0; i < t->nseg; i++) {
        const fp_seg_t *sg = &t->seg[i];
        if (sg->obj != OB_SLING_L && sg->obj != OB_SLING_R) continue;
        int x0 = (int)fmn(sg->x0, sg->x1) - 12, y0 = (int)fmn(sg->y0, sg->y1) - 12;
        int w = (int)fabsf(sg->x1 - sg->x0) + 24, h = (int)fabsf(sg->y1 - sg->y0) + 24;
        acc_t s;
        if (!acc_new(&s, x0, y0, w, h)) return false;
        neon_seg(&s, sg->x0, sg->y0, sg->x1, sg->y1, 0xFF3D9A, 2.5f, 11, 1.0f);
        ok &= spr_from(&a->sling_flash[sg->obj - OB_SLING_L], &s);
        free(s.p);
    }
    /* the drop targets standing */
    for (int i = 0; i < 3; i++) {
        const fp_seg_t *sg = &t->seg[t->drop_seg[i]];
        int x0 = (int)fmn(sg->x0, sg->x1) - 10, y0 = (int)fmn(sg->y0, sg->y1) - 10;
        int w = (int)fabsf(sg->x1 - sg->x0) + 20, h = (int)fabsf(sg->y1 - sg->y0) + 20;
        acc_t s;
        if (!acc_new(&s, x0, y0, w, h)) return false;
        neon_seg(&s, sg->x0, sg->y0, sg->x1, sg->y1, 0x3DFF8E, 3.2f, 9, 1.0f);
        ok &= spr_from(&a->drop_up[i], &s);
        free(s.p);
    }
    a->ready = ok;
    return ok;
}

static void mask_free(fp_mask_t *m)
{
    free(m->a);
    m->a = NULL;
}

void fp_art_free(fp_art_t *a)
{
    free(a->bg);
    free(a->over);
    a->bg = NULL;
    a->over = NULL;
    for (int i = 0; i < LA_N; i++) spr_free(&a->lamp_on[i]);
    for (int i = 0; i < 3; i++) {
        spr_free(&a->bump_flash[i]);
        spr_free(&a->drop_up[i]);
    }
    for (int i = 0; i < 2; i++) spr_free(&a->sling_flash[i]);
    for (int i = 0; i < 10; i++) {
        mask_free(&a->dig[i]);
        mask_free(&a->ldig[i]);
    }
    for (int i = 0; i < 11; i++) mask_free(&a->sdig[i]);
    for (int i = 0; i < MSG_N; i++) {
        mask_free(&a->msg[i]);
        mask_free(&a->msg_glow[i]);
    }
    for (int i = 0; i < W_N; i++) {
        mask_free(&a->word[i]);
        mask_free(&a->word_glow[i]);
    }
    a->ready = false;
}

/* ---- a frame ---------------------------------------------------------------- */

typedef struct {
    uint16_t *fb;
    int ox, oy;                 /* table -> screen: sx = x + ox, sy = y + oy */
} frame_t;

static void draw_spr(frame_t *f, const fp_spr_t *s)
{
    if (!s->px) return;
    int sx0 = s->x + f->ox, sy0 = s->y + f->oy;
    int y0 = sy0 < 0 ? -sy0 : 0, y1 = sy0 + s->h > FP_SCR_H ? FP_SCR_H - sy0 : s->h;
    int x0 = sx0 < 0 ? -sx0 : 0, x1 = sx0 + s->w > FP_SCR_W ? FP_SCR_W - sx0 : s->w;
    for (int y = y0; y < y1; y++) {
        const uint16_t *src = s->px + (size_t)y * s->w;
        uint16_t *dst = f->fb + (size_t)(sy0 + y) * FP_SCR_W + sx0;
        for (int x = x0; x < x1; x++)
            if (src[x]) px_add565(&dst[x], src[x]);
    }
}

static void draw_flipper(frame_t *f, const fp_table_t *t, const fp_phys_t *p, int side, bool dead)
{
    const fp_flipdef_t *d = &t->flip[side];
    float ang = p->flip[side].ang;
    float ex = cosf(ang), ey = sinf(ang);
    float fx = d->x, fy = d->y;
    const float glow = 5.0f;
    uint32_t rim = dead ? 0x505060 : 0x7FF6FF;
    float m = d->len + d->r0 + glow + 1;
    int x0 = (int)(fx - m), x1 = (int)(fx + m), y0 = (int)(fy - m), y1 = (int)(fy + m);
    for (int y = y0; y <= y1; y++) {
        int sy = y + f->oy;
        if (sy < 0 || sy >= FP_SCR_H) continue;
        for (int x = x0; x <= x1; x++) {
            int sx = x + f->ox;
            if (sx < 0 || sx >= FP_SCR_W) continue;
            float qx = (float)x + 0.5f - fx, qy = (float)y + 0.5f - fy;
            float u = qx * ex + qy * ey;
            u = clampf(u, 0, d->len);
            float rr = d->r0 + (d->r1 - d->r0) * (u / d->len);
            float dx = qx - ex * u, dy = qy - ey * u;
            float dist = sqrtf(dx * dx + dy * dy) - rr;
            if (dist > glow) continue;
            uint16_t *px = &f->fb[(size_t)sy * FP_SCR_W + sx];
            if (dist < 0.5f) {
                float cov = clampf(0.5f - dist, 0, 1);
                /* the body: dark glass, the rubber rim lit */
                float rimk = clampf(1.0f - (-dist) / 2.4f, 0, 1);
                float r = 40 + (cr(rim) - 40) * rimk, g = 60 + (cg(rim) - 60) * rimk, b = 110 + (cb(rim) - 110) * rimk;
                if (rimk > 0.5f) {
                    r = r * 0.6f + 255 * 0.4f * rimk;
                    g = g * 0.6f + 255 * 0.4f * rimk;
                    b = b * 0.6f + 255 * 0.4f * rimk;
                }
                px_mix8(px, r, g, b, cov);
            } else {
                float k = (dist - 0.5f) / 1.4f;
                float gl = 0.5f / (1.0f + k * k) * (1.0f - dist / glow);
                px_add8(px, cr(rim) * gl, cg(rim) * gl, cb(rim) * gl);
            }
        }
    }
    /* the pivot */
    for (int y = (int)fy - 3; y <= (int)fy + 3; y++) {
        for (int x = (int)fx - 3; x <= (int)fx + 3; x++) {
            int sx = x + f->ox, sy = y + f->oy;
            if (sx < 0 || sy < 0 || sx >= FP_SCR_W || sy >= FP_SCR_H) continue;
            float dx = (float)x + 0.5f - fx, dy = (float)y + 0.5f - fy;
            float k = clampf(2.6f - sqrtf(dx * dx + dy * dy), 0, 1);
            if (k > 0) px_mix8(&f->fb[(size_t)sy * FP_SCR_W + sx], 255, 255, 255, k * 0.9f);
        }
    }
}

/* a chrome ball: it mirrors the neon round it, lit from the upper left */
static void draw_ball(frame_t *f, const fp_art_t *a, float bx, float by, float rad, float spin, bool under_ramp)
{
    int x0 = (int)floorf(bx - rad - 1), x1 = (int)ceilf(bx + rad + 1);
    int y0 = (int)floorf(by - rad - 1), y1 = (int)ceilf(by + rad + 1);
    const float lx = -0.45f, ly = -0.60f, lz = 0.66f;
    /* the highlight's half vector with the eye straight above */
    float hx = lx, hy = ly, hz = lz + 1.0f;
    float hl = sqrtf(hx * hx + hy * hy + hz * hz);
    hx /= hl;
    hy /= hl;
    hz /= hl;
    float sb = sinf(spin), cbn = cosf(spin);
    for (int y = y0; y <= y1; y++) {
        int sy = y + f->oy;
        if (sy < 0 || sy >= FP_SCR_H) continue;
        for (int x = x0; x <= x1; x++) {
            int sx = x + f->ox;
            if (sx < 0 || sx >= FP_SCR_W) continue;
            float nx = ((float)x + 0.5f - bx) / rad, ny = ((float)y + 0.5f - by) / rad;
            float d2 = nx * nx + ny * ny;
            float cov = clampf((1.0f - sqrtf(d2)) * rad + 0.5f, 0, 1);
            if (cov <= 0) continue;
            size_t k = (size_t)(y)*FP_W + (size_t)x;
            if (under_ramp && x >= 0 && y >= 0 && x < FP_W && y < FP_H && (a->over[k >> 3] >> (k & 7) & 1)) continue;
            float nz = sqrtf(fmx(0, 1.0f - d2));
            float dif = clampf(nx * lx + ny * ly + nz * lz, 0, 1);
            float sp = clampf(nx * hx + ny * hy + nz * hz, 0, 1);
            sp = sp * sp;
            sp = sp * sp;
            sp = sp * sp;
            sp = sp * sp;
            /* the room in the chrome: a magenta floor, a cyan sky, a band
             * of the table between, turning with the ball */
            float ry = ny * cbn + nx * sb;
            float er, eg, eb;
            if (ry < -0.15f) { er = 120; eg = 220; eb = 255; }
            else if (ry < 0.25f) { er = 205; eg = 205; eb = 225; }
            else { er = 235; eg = 90; eb = 200; }
            float base = 0.50f + 0.50f * dif;
            float r = er * base + 255.0f * sp, g = eg * base + 255.0f * sp, b = eb * base + 255.0f * sp;
            /* a darker rim, so it reads on the bright parts of the table */
            float rim = clampf((sqrtf(d2) - 0.75f) * 3.0f, 0, 1);
            r *= 1.0f - 0.55f * rim;
            g *= 1.0f - 0.55f * rim;
            b *= 1.0f - 0.55f * rim;
            px_mix8(&f->fb[(size_t)sy * FP_SCR_W + sx], fmn(r, 255), fmn(g, 255), fmn(b, 255), cov);
        }
    }
}

static void draw_shadow(frame_t *f, float bx, float by, float rad)
{
    for (int y = (int)(by - rad - 1); y <= (int)(by + rad + 1); y++) {
        int sy = y + f->oy;
        if (sy < 0 || sy >= FP_SCR_H) continue;
        for (int x = (int)(bx - rad - 1); x <= (int)(bx + rad + 1); x++) {
            int sx = x + f->ox;
            if (sx < 0 || sx >= FP_SCR_W) continue;
            float dx = (float)x + 0.5f - bx, dy = (float)y + 0.5f - by;
            float k = clampf(rad - sqrtf(dx * dx + dy * dy), 0, 1) * 0.5f;
            if (k > 0) px_mix8(&f->fb[(size_t)sy * FP_SCR_W + sx], 0, 0, 0, k);
        }
    }
}

static void draw_plunger(frame_t *f, const fp_phys_t *p, const fp_table_t *t)
{
    float head = t->plunger_y + 8.0f + p->plunger_pull * 22.0f;
    const float x0 = 341, x1 = 359, bottom = 716;
    for (int i = 0; i < 2; i++) {
        int y = (int)head + i;
        int sy = y + f->oy;
        if (sy < 0 || sy >= FP_SCR_H) continue;
        for (int x = (int)x0; x <= (int)x1; x++) {
            int sx = x + f->ox;
            if (sx >= 0 && sx < FP_SCR_W) px_mix8(&f->fb[(size_t)sy * FP_SCR_W + sx], 255, 200, 120, 0.95f);
        }
    }
    /* the spring: six coils between the head and the bottom */
    float gap = (bottom - head - 3) / 6.0f;
    for (int c = 0; c <= 6; c++) {
        int y = (int)(head + 3 + gap * (float)c);
        int sy = y + f->oy;
        if (sy < 0 || sy >= FP_SCR_H) continue;
        for (int x = (int)x0 + 2; x <= (int)x1 - 2; x++) {
            int sx = x + f->ox;
            if (sx >= 0 && sx < FP_SCR_W) px_add8(&f->fb[(size_t)sy * FP_SCR_W + sx], 200, 90, 20);
        }
    }
    /* the rod */
    for (int y = (int)head + 2; y < (int)bottom; y++) {
        int sy = y + f->oy;
        if (sy < 0 || sy >= FP_SCR_H) continue;
        int sx = 350 + f->ox;
        if (sx >= 0 && sx < FP_SCR_W) px_add8(&f->fb[(size_t)sy * FP_SCR_W + sx], 120, 60, 20);
    }
}

/* a mask straight onto the screen: core colour blended by its alpha */
static void scr_mask(uint16_t *fb, const fp_mask_t *m, int x0, int y0, uint32_t col, float k, bool add)
{
    if (!m->a) return;
    for (int y = 0; y < m->h; y++) {
        int sy = y0 + y;
        if (sy < 0 || sy >= FP_SCR_H) continue;
        for (int x = 0; x < m->w; x++) {
            int sx = x0 + x;
            if (sx < 0 || sx >= FP_SCR_W) continue;
            float a = (float)m->a[y * m->w + x] * (1.0f / 255.0f) * k;
            if (a < 0.02f) continue;
            uint16_t *px = &fb[(size_t)sy * FP_SCR_W + sx];
            if (add) px_add8(px, cr(col) * a, cg(col) * a, cb(col) * a);
            else px_mix8(px, cr(col), cg(col), cb(col), a > 1 ? 1 : a);
        }
    }
}

/* a number from digit masks, centred on cx; groups of three a few px apart */
static int number_w(const fp_mask_t *d, uint32_t v, bool groups, int *nd_out, char *buf)
{
    int n = 0;
    do {
        buf[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v && n < 11);
    int w = 0;
    for (int i = 0; i < n; i++) {
        w += d[buf[i] - '0'].w - 2;
        if (groups && i % 3 == 2 && i + 1 < n) w += 5;
    }
    *nd_out = n;
    return w;
}

static void draw_number(uint16_t *fb, const fp_mask_t *d, uint32_t v, int cx, int y, uint32_t col, uint32_t glow,
                        bool groups, const fp_mask_t *prefix)
{
    char buf[12];
    int n;
    int w = number_w(d, v, groups, &n, buf);
    if (prefix) w += prefix->w;
    int x = cx - w / 2;
    if (prefix) {
        scr_mask(fb, prefix, x - 1, y + 1, glow, 0.6f, false);
        scr_mask(fb, prefix, x, y, col, 1.0f, false);
        x += prefix->w;
    }
    for (int i = n - 1; i >= 0; i--) {
        const fp_mask_t *m = &d[buf[i] - '0'];
        /* a dark outline and a coloured shadow, so it reads over the table */
        scr_mask(fb, m, x + 1, y + 2, 0x000000, 0.8f, false);
        scr_mask(fb, m, x - 1, y + 1, glow, 0.7f, false);
        scr_mask(fb, m, x, y, col, 1.0f, false);
        x += m->w - 2;
        if (groups && i % 3 == 0 && i > 0) x += 5;
    }
}

static uint32_t msg_color(int msg)
{
    switch (msg) {
    case MSG_JACKPOT: case MSG_MULTIBALL: return 0xFF2BD6;
    case MSG_EXTRA_BALL: case MSG_EXTRA_LIT: case MSG_SHOOT_AGAIN: return 0xFF8A1E;
    case MSG_LOCK_LIT: case MSG_LOCKED: return 0x3DA0FF;
    case MSG_TILT: case MSG_WARNING: return 0xFF3030;
    case MSG_SAVED: case MSG_KICKBACK: return 0x3DFF8E;
    default: return 0x22E5FF;
    }
}

static void draw_hud(const fp_art_t *a, const fp_game_t *g, const fp_view_t *v, uint16_t *fb)
{
    /* darken the top strip so the score reads over the arch */
    for (int y = 0; y < 40; y++) {
        int k = y < 30 ? 128 : 128 + (y - 30) * 12;
        for (int x = 0; x < FP_SCR_W; x++) {
            uint16_t *px = &fb[(size_t)y * FP_SCR_W + x];
            int r, gg, b;
            px_get(px, &r, &gg, &b);
            px_put(px, (r * k) >> 8, (gg * k) >> 8, (b * k) >> 8);
        }
    }
    draw_number(fb, a->dig, g->score, FP_SCR_W / 2, 3, 0xFFFFFF, 0x22B8FF, true, NULL);
    /* the ball, left; the multiplier, right (clear of the glass's corners) */
    int bw = a->word[W_BALL].w;
    scr_mask(fb, &a->word[W_BALL], 40, 12, 0x9DA8D0, 1.0f, false);
    if (a->sdig[g->ball % 10].a) scr_mask(fb, &a->sdig[g->ball % 10], 40 + bw + 3, 9, 0xFFFFFF, 1.0f, false);
    if (g->mult > 1 && a->sdig[10].a) {
        int x = FP_SCR_W - 44 - a->sdig[10].w - a->sdig[g->mult].w;
        scr_mask(fb, &a->sdig[10], x, 9, 0x22E5FF, 1.0f, false);
        scr_mask(fb, &a->sdig[g->mult], x + a->sdig[10].w, 9, 0x22E5FF, 1.0f, false);
    }
    /* the message */
    if (g->msg != MSG_NONE && a->msg[g->msg].a) {
        const fp_mask_t *m = &a->msg[g->msg];
        const fp_mask_t *gm = &a->msg_glow[g->msg];
        int cy = 178;
        uint32_t col = msg_color(g->msg);
        bool show = true;
        if ((g->msg == MSG_TILT || g->msg == MSG_WARNING) && fmodf(g->time, 0.3f) > 0.2f) show = false;
        if (show) {
            /* a dark band behind it, so it reads over the lit table */
            int bh = m->h + 16 + (g->msg == MSG_BONUS || g->msg == MSG_JACKPOT || g->msg == MSG_SKILL ||
                                  g->msg == MSG_COMBO || g->msg == MSG_BALL || g->msg == MSG_LOCKED ||
                                  g->msg == MSG_MULT ? a->dig[0].h + 4 : 0);
            int by0 = cy - m->h / 2 - 8;
            for (int y = by0; y < by0 + bh; y++) {
                if (y < 0 || y >= FP_SCR_H) continue;
                int edge = y - by0 < 6 ? y - by0 : (by0 + bh - 1 - y < 6 ? by0 + bh - 1 - y : 6);
                int k = 256 - (150 * (edge + 1)) / 7;
                for (int x = 0; x < FP_SCR_W; x++) {
                    uint16_t *px = &fb[(size_t)y * FP_SCR_W + x];
                    int r, gg, b;
                    px_get(px, &r, &gg, &b);
                    px_put(px, (r * k) >> 8, (gg * k) >> 8, (b * k) >> 8);
                }
            }
            if (gm->a) scr_mask(fb, gm, FP_SCR_W / 2 - gm->w / 2, cy - gm->h / 2, col, 1.2f, true);
            scr_mask(fb, m, FP_SCR_W / 2 - m->w / 2, cy - m->h / 2, 0xFFFFFF, 1.0f, false);
        }
        uint32_t val = g->msg_val;
        bool has = false, x = false;
        switch (g->msg) {
        case MSG_JACKPOT: case MSG_SKILL: case MSG_COMBO: has = true; break;
        case MSG_BONUS: has = true; if (g->state == GS_BALL_END) val = g->bonus_left; break;
        case MSG_BALL: case MSG_LOCKED: has = true; break;
        case MSG_MULT: has = true; x = true; break;
        default: break;
        }
        if (has && show)
            draw_number(fb, x ? a->sdig : a->dig, val, FP_SCR_W / 2, cy + m->h / 2 + 4, 0xFFFFFF, col, !x,
                        x ? &a->sdig[10] : NULL);
    }
    if (v->hint && a->word[W_HINT].a) {
        const fp_mask_t *m = &a->word[W_HINT];
        int cy = 292;
        for (int y = cy - m->h / 2 - 6; y < cy + m->h / 2 + 6; y++) {
            for (int x = 0; x < FP_SCR_W; x++) {
                uint16_t *px = &fb[(size_t)y * FP_SCR_W + x];
                int r, gg, b;
                px_get(px, &r, &gg, &b);
                px_put(px, (r * 90) >> 8, (gg * 90) >> 8, (b * 90) >> 8);
            }
        }
        scr_mask(fb, &a->word_glow[W_HINT], FP_SCR_W / 2 - a->word_glow[W_HINT].w / 2,
                 cy - a->word_glow[W_HINT].h / 2, 0xFF8A1E, 0.8f, true);
        scr_mask(fb, m, FP_SCR_W / 2 - m->w / 2, cy - m->h / 2, 0xFFFFFF, 1.0f, false);
        /* and an arrow down the lane, over the ball, moving */
        float ph = fmodf(g->time, 0.9f) / 0.9f;
        int ay = (int)(g->t->plunger_y - 62.0f + ph * 26.0f - v->cam);
        float k = ph < 0.8f ? 1.0f : (1.0f - ph) * 5.0f;
        for (int i = 0; i < 9; i++) {
            int y = ay + i;
            if (y < 0 || y >= FP_SCR_H) continue;
            for (int x = 350 - (8 - i); x <= 350 + (8 - i); x++)
                px_add8(&fb[(size_t)y * FP_SCR_W + x], 255 * k, 150 * k, 40 * k);
        }
    }
}

void fp_render(const fp_art_t *a, const fp_game_t *g, const fp_view_t *v, uint16_t *fb)
{
    const fp_table_t *t = g->t;
    const fp_phys_t *p = &g->ph;
    int cam = clampi((int)(v->cam + 0.5f), 0, FP_H - FP_SCR_H);
    int camy = clampi(cam - v->shake_y, 0, FP_H - FP_SCR_H);
    if (v->shake_x == 0) {
        memcpy(fb, a->bg + (size_t)camy * FP_W, (size_t)FP_W * FP_SCR_H * 2);
    } else {
        int s = v->shake_x;
        for (int y = 0; y < FP_SCR_H; y++) {
            const uint16_t *src = a->bg + (size_t)(camy + y) * FP_W;
            uint16_t *dst = fb + (size_t)y * FP_SCR_W;
            if (s > 0) {
                memcpy(dst + s, src, (size_t)(FP_W - s) * 2);
                memset(dst, 0, (size_t)s * 2);
            } else {
                memcpy(dst, src - s, (size_t)(FP_W + s) * 2);
                memset(dst + FP_W + s, 0, (size_t)(-s) * 2);
            }
        }
    }
    frame_t f = { fb, v->shake_x, -camy };

    for (int i = 0; i < LA_N; i++)
        if (fp_game_lamp(g, i)) draw_spr(&f, &a->lamp_on[i]);
    for (int i = 0; i < 3; i++) {
        if (!p->down[OB_DROP0 + i]) draw_spr(&f, &a->drop_up[i]);
        if (p->flash[OB_BUMP0 + i] > 0) draw_spr(&f, &a->bump_flash[i]);
    }
    for (int i = 0; i < 2; i++)
        if (p->flash[OB_SLING_L + i] > 0) draw_spr(&f, &a->sling_flash[i]);
    draw_plunger(&f, p, t);
    draw_flipper(&f, t, p, 0, g->tilted);
    draw_flipper(&f, t, p, 1, g->tilted);
    /* the balls on the table, then the ones up on the ramp over everything */
    for (int i = 0; i < FP_MAX_BALLS; i++) {
        const fp_ball_t *b = &p->ball[i];
        if (b->state == BS_OFF || b->state == BS_RAMP) continue;
        draw_ball(&f, a, b->x, b->y, FP_BALL_R, b->roll * 0.05f, true);
    }
    for (int i = 0; i < FP_MAX_BALLS; i++) {
        const fp_ball_t *b = &p->ball[i];
        if (b->state != BS_RAMP) continue;
        float s = 1.0f + b->h / 110.0f;
        draw_shadow(&f, b->x + b->h * 0.18f, b->y + b->h * 0.30f, FP_BALL_R);
        draw_ball(&f, a, b->x, b->y, FP_BALL_R * s, b->roll * 0.05f, false);
    }
    if (v->hud) draw_hud(a, g, v, fb);
}

float fp_cam_target(const fp_game_t *g, float cam)
{
    const fp_phys_t *p = &g->ph;
    bool any = false, plunger = false;
    float by = 0, bvy = 0;
    for (int i = 0; i < FP_MAX_BALLS; i++) {
        const fp_ball_t *b = &p->ball[i];
        if (b->state == BS_OFF) continue;
        if (b->state == BS_PLUNGER) {
            plunger = true;
            continue;
        }
        /* the lowest ball on the table is the one that needs the flippers */
        if (!any || b->y > by) {
            by = b->y;
            bvy = b->vy;
        }
        any = true;
    }
    if (!any) return plunger ? (float)(FP_H - FP_SCR_H) : cam;
    float look = clampf(bvy * 0.12f, -60, 110);
    float target = by + look - FP_SCR_H * 0.52f;
    return clampf(target, 0, (float)(FP_H - FP_SCR_H));
}
