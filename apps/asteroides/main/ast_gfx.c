/*
 * ASTEROIDES - the picture (see ast_gfx.h). The list, the hashes and the
 * neon stroke come from P4OS's Deriva (Metegol's and Bastion's compositor);
 * what is new here is one screen, one core, and the packets for the panel.
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

#include "ast_gfx.h"

#if defined(AST_HARNESS)
/* tools/: the one the compositor needs, from the tool itself */
void aos_hal_log(const char *tag, const char *fmt, ...);
#else
#include "aos_hal.h"
#endif

#include <math.h>
#include <stdlib.h>
#include <string.h>

#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN) && !defined(AST_HARNESS)
#include "esp_heap_caps.h"
#endif

enum { IT_LINE, IT_GLOW, IT_RING, IT_DISC, IT_RECT };

#define M565 0x07E0F81Fu
#define EXP(c) ((((uint32_t)(c)) | (((uint32_t)(c)) << 16)) & M565)
#define GLOW_R 6.0f         /* a stroke's halo reaches this far, times its width (P4OS: 8;
                             * past 6 it is under 1/32 and RGB565 shows nothing) */
#define PIECE  40.0f        /* longer strokes go in pieces                        */

/* ---- memory ---------------------------------------------------------------------------- */

static size_t s_used;

void *ast_malloc(size_t n)
{
    size_t total = n + 16;
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN) && !defined(AST_HARNESS)
    /* PSRAM or nothing: internal RAM is the system's */
    uint32_t *b = (uint32_t *)heap_caps_malloc(total, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    uint32_t *b = (uint32_t *)malloc(total);
#endif
    if (!b) return NULL;
    b[0] = (uint32_t)n;
    b[1] = 0xA57EA57Eu;
    s_used += n;
    return (uint8_t *)b + 16;
}

void *ast_calloc(size_t n)
{
    void *p = ast_malloc(n);
    if (p) memset(p, 0, n);
    return p;
}

void ast_free(void *p)
{
    if (!p) return;
    uint32_t *b = (uint32_t *)((uint8_t *)p - 16);
    if (b[1] == 0xA57EA57Eu) {
        s_used -= b[0];
        b[1] = 0;
    }
    free(b);
}

size_t ast_mem_used(void)
{
    return s_used;
}

static inline int rnd(float v)
{
    return (int)floorf(v + 0.5f);
}

/* floor and ceil in two instructions: on the S3 floorf and ceilf are calls */
static inline int ffloor(float v)
{
    int i = (int)v;
    return i - (v < (float)i);
}

static inline int fceil(float v)
{
    int i = (int)v;
    return i + (v > (float)i);
}

/* ---- pixels ---------------------------------------------------------------------------- */

static inline uint16_t blend5(uint16_t bg, uint32_t fg_e, uint32_t a5)
{
    uint32_t b = EXP(bg);
    b = (b + (((fg_e - b) * a5) >> 5)) & M565;
    return (uint16_t)(b | (b >> 16));
}

static inline uint16_t add_sat(uint16_t bg, uint32_t add_e)
{
    uint32_t s = EXP(bg) + add_e;
    uint32_t o = s & 0x08010020u;
    s = (s | (o - (o >> 5))) & M565;
    return (uint16_t)(s | (s >> 16));
}

/* ---- set up ---------------------------------------------------------------------------- */

bool ast_gfx_init(ast_gfx_t *g)
{
    memset(g, 0, sizeof *g);
    g->item = (ast_item_t *)ast_malloc(sizeof(ast_item_t) * AST_MAX_ITEMS);
    g->cur = (uint32_t *)ast_malloc(sizeof(uint32_t) * AST_NT);
    g->need = (uint8_t *)ast_malloc(AST_NT);
    g->band_cap = AST_MAX_ITEMS * 6;
    g->band_ix = (uint16_t *)ast_malloc(sizeof(uint16_t) * (size_t)g->band_cap);
    if (!g->item || !g->cur || !g->need || !g->band_ix) {
        ast_gfx_free(g);
        return false;
    }
    for (int y = 0; y < 64; y++) {
        for (int x = 0; x < 64; x++) {
            float dx = (x - 31.5f) / 32.0f, dy = (y - 31.5f) / 32.0f;
            float d = dx * dx + dy * dy;
            float v = d >= 1.0f ? 0.0f : (1.0f - d);
            v = v * v * (0.55f + 0.45f * v);
            g->glow[y * 64 + x] = (uint8_t)(v * 255.0f);
        }
    }
    /* a stroke across: a white-hot core about 3 px wide and a halo that
     * fades over 7; the two never add past full */
    for (int i = 0; i < 256; i++) {
        /* i is 4 d^2 with d in widths: up to 8 */
        float d = sqrtf((float)i / 4.0f);
        float c = 1.0f - (d - 0.7f) / 1.1f;
        c = c < 0 ? 0 : c > 1 ? 1 : c;
        c = c * c * (3.0f - 2.0f * c);
        float h = expf(-d / 2.6f) * (1.0f - d / 8.0f);
        if (h < 0) h = 0;
        float cc = 0.6f * c, hh = 0.62f * h;
        if (cc + hh > 1.0f) hh = 1.0f - cc;
        g->lut_c[i] = (uint8_t)(cc * 255.0f + 0.5f);
        g->lut_h[i] = (uint8_t)(hh * 255.0f + 0.5f);
    }
    g->W = AST_SW;
    g->H = AST_SH;
    g->TW = AST_TW;
    g->TH = AST_THN;
    g->wk = 1.0f;
    return true;
}

void ast_gfx_free(ast_gfx_t *g)
{
    ast_free(g->item);
    ast_free(g->cur);
    ast_free(g->need);
    ast_free(g->band_ix);
    memset(g, 0, sizeof *g);
}

void ast_gfx_world(ast_gfx_t *g, const uint16_t *bg)
{
    g->bg = bg;
}

/* ---- the list ------------------------------------------------------------------------------ */

void ast_gfx_begin(ast_gfx_t *g)
{
    g->nitem = 0;
    g->overflow = false;
}

static uint32_t mix(uint32_t h, uint32_t v)
{
    h ^= v;
    h *= 0x01000193u;
    h ^= h >> 15;
    return h;
}

void ast_gfx_clip(ast_gfx_t *g, bool on, int x0, int y0, int x1, int y1)
{
    g->clip_on = on;
    /* off keeps the rectangle: the things already listed are drawn with it */
    if (!on) return;
    g->clip.x0 = (int16_t)x0;
    g->clip.y0 = (int16_t)y0;
    g->clip.x1 = (int16_t)x1;
    g->clip.y1 = (int16_t)y1;
}

#define KIND_CLIP 0x80

static ast_item_t *push(ast_gfx_t *g, int kind, int x0, int y0, int x1, int y1)
{
    if (g->clip_on) {
        if (x0 < g->clip.x0) x0 = g->clip.x0;
        if (y0 < g->clip.y0) y0 = g->clip.y0;
        if (x1 > g->clip.x1) x1 = g->clip.x1;
        if (y1 > g->clip.y1) y1 = g->clip.y1;
        kind |= KIND_CLIP;
    }
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > g->W) x1 = g->W;
    if (y1 > g->H) y1 = g->H;
    if (x1 <= x0 || y1 <= y0) return NULL;
    if (g->nitem >= AST_MAX_ITEMS) {
        g->overflow = true;
        return NULL;
    }
    ast_item_t *it = &g->item[g->nitem++];
    memset(it, 0, sizeof *it);
    it->kind = (uint8_t)kind;
    it->x0 = (int16_t)x0;
    it->y0 = (int16_t)y0;
    it->x1 = (int16_t)x1;
    it->y1 = (int16_t)y1;
    return it;
}

static void seal(ast_item_t *it)
{
    uint32_t h = 0x811C9DC5u;
    h = mix(h, (uint32_t)it->kind | ((uint32_t)it->flags << 8) | ((uint32_t)it->a << 16) | ((uint32_t)it->aux << 24));
    h = mix(h, (uint32_t)(uint16_t)it->p[0] | ((uint32_t)(uint16_t)it->p[1] << 16));
    h = mix(h, (uint32_t)(uint16_t)it->p[2] | ((uint32_t)(uint16_t)it->p[3] << 16));
    h = mix(h, (uint32_t)(uint16_t)it->p[4] | ((uint32_t)(uint16_t)it->p[5] << 16));
    h = mix(h, (uint32_t)it->color | ((uint32_t)it->color2 << 16));
    it->hash = h ? h : 1;
}

static uint16_t hot_of(uint32_t rgb)
{
    /* the core: the colour well on its way to white */
    uint32_t r = (rgb >> 16) & 255, gg = (rgb >> 8) & 255, b = rgb & 255;
    r += (255 - r) * 3 / 5;
    gg += (255 - gg) * 3 / 5;
    b += (255 - b) * 3 / 5;
    return ast_rgb((r << 16) | (gg << 8) | b);
}

static void piece(ast_gfx_t *g, float ax, float ay, float bx, float by, uint16_t c, uint16_t hot, float w, int k, int caps)
{
    float r = GLOW_R * w + 1.0f;
    float mnx = ax < bx ? ax : bx, mxx = ax < bx ? bx : ax;
    float mny = ay < by ? ay : by, mxy = ay < by ? by : ay;
    ast_item_t *it = push(g, IT_LINE, (int)floorf(mnx - r), (int)floorf(mny - r), (int)ceilf(mxx + r) + 1,
                          (int)ceilf(mxy + r) + 1);
    if (!it) return;
    it->flags = (uint8_t)caps;
    it->a = (uint8_t)k;
    int wq = (int)(w * 16.0f + 0.5f);
    it->aux = (uint8_t)(wq < 4 ? 4 : wq > 255 ? 255 : wq);
    it->p[0] = (int16_t)rnd(ax * 8.0f);
    it->p[1] = (int16_t)rnd(ay * 8.0f);
    it->p[2] = (int16_t)rnd(bx * 8.0f);
    it->p[3] = (int16_t)rnd(by * 8.0f);
    it->color = c;
    it->color2 = hot;
    seal(it);
}

static void line_c(ast_gfx_t *g, float ax, float ay, float bx, float by, uint16_t c, uint16_t hot, float w, int k, int caps)
{
    if (k <= 0) return;
    if (k > 255) k = 255;
    /* wholly off the screen: nothing (the halo may still reach in) */
    float r = GLOW_R * w + 1.0f;
    if ((ax < -r && bx < -r) || (ay < -r && by < -r) || (ax > g->W + r && bx > g->W + r) ||
        (ay > g->H + r && by > g->H + r))
        return;
    float dx = bx - ax, dy = by - ay;
    float len = sqrtf(dx * dx + dy * dy);
    int n = len > PIECE ? (int)ceilf(len / (PIECE * 0.9f)) : 1;
    if (n > 64) n = 64;
    for (int i = 0; i < n; i++) {
        float t0 = (float)i / (float)n, t1 = (float)(i + 1) / (float)n;
        int cp = 0;
        if (i == 0) cp |= caps & AST_F_CAP0;
        if (i == n - 1) cp |= caps & AST_F_CAP1;
        piece(g, ax + dx * t0, ay + dy * t0, ax + dx * t1, ay + dy * t1, c, hot, w, k, cp);
    }
}

void ast_line(ast_gfx_t *g, float ax, float ay, float bx, float by, uint32_t rgb, float w, int k, int caps)
{
    line_c(g, ax, ay, bx, by, ast_rgb(rgb), hot_of(rgb), w * g->wk, k, caps);
}

void ast_poly(ast_gfx_t *g, const float *xy, int n, uint32_t rgb, float w, int k)
{
    uint16_t c = ast_rgb(rgb), hot = hot_of(rgb);
    for (int i = 0; i < n; i++) {
        int j = i + 1 == n ? 0 : i + 1;
        line_c(g, xy[i * 2], xy[i * 2 + 1], xy[j * 2], xy[j * 2 + 1], c, hot, w * g->wk, k, AST_F_CAP0);
    }
}

void ast_glow(ast_gfx_t *g, float x, float y, int r, uint32_t rgb, int k)
{
    if (r < 1 || k <= 0) return;
    int xi = (int)rnd(x), yi = (int)rnd(y);
    ast_item_t *it = push(g, IT_GLOW, xi - r, yi - r, xi + r + 1, yi + r + 1);
    if (!it) return;
    it->p[0] = (int16_t)xi;
    it->p[1] = (int16_t)yi;
    it->p[2] = (int16_t)r;
    it->color = ast_rgb(rgb);
    it->a = (uint8_t)(k > 255 ? 255 : k);
    seal(it);
}

void ast_ring(ast_gfx_t *g, int cx, int cy, int rx, int ry, int thick, uint32_t rgb, int a, int flags)
{
    if (rx < 1 || ry < 1 || a <= 0) return;
    ast_item_t *it = push(g, IT_RING, cx - rx, cy - ry, cx + rx + 1, cy + ry + 1);
    if (!it) return;
    it->p[0] = (int16_t)cx;
    it->p[1] = (int16_t)cy;
    it->p[2] = (int16_t)rx;
    it->p[3] = (int16_t)ry;
    it->p[4] = (int16_t)thick;
    it->color = ast_rgb(rgb);
    it->a = (uint8_t)(a > 255 ? 255 : a);
    it->flags = (uint8_t)flags;
    seal(it);
}

void ast_disc(ast_gfx_t *g, int cx, int cy, int rx, int ry, uint32_t rgb, int a, int flags)
{
    if (rx < 1 || ry < 1 || a <= 0) return;
    ast_item_t *it = push(g, IT_DISC, cx - rx, cy - ry, cx + rx + 1, cy + ry + 1);
    if (!it) return;
    it->p[0] = (int16_t)cx;
    it->p[1] = (int16_t)cy;
    it->p[2] = (int16_t)rx;
    it->p[3] = (int16_t)ry;
    it->color = ast_rgb(rgb);
    it->a = (uint8_t)(a > 255 ? 255 : a);
    it->flags = (uint8_t)flags;
    seal(it);
}

void ast_rect(ast_gfx_t *g, int x, int y, int w, int h, uint32_t rgb, int a, int flags)
{
    if (a <= 0) return;
    ast_item_t *it = push(g, IT_RECT, x, y, x + w, y + h);
    if (!it) return;
    it->color = ast_rgb(rgb);
    it->a = (uint8_t)(a > 255 ? 255 : a);
    it->flags = (uint8_t)flags;
    seal(it);
}

/* ---- drawing, clipped to c ------------------------------------------------------------------ */

#define ROW(fb, y) ((fb) + (size_t)(y) * (size_t)g->W)

#if defined(AOS_SIM_BUILTIN)
uint32_t ast_px_count;          /* the simulator's: pixels a stroke looked at */
#define COUNT_PX() (ast_px_count++)
#else
#define COUNT_PX() ((void)0)
#endif

static inline void stroke_px4(uint16_t *p, const ast_gfx_t *g, float i4, uint32_t ce, uint32_t he, uint32_t k)
{
    COUNT_PX();
    if (i4 >= 144.0f) return;           /* 6 widths: nothing shows past it */
    int i = (int)i4;
    uint32_t ah = ((uint32_t)g->lut_h[i] * k) >> 11;    /* 0..31 */
    uint32_t ac = ((uint32_t)g->lut_c[i] * k) >> 11;
    if (!(ah | ac)) return;
    *p = add_sat(*p, (((ce * ah) >> 5) & M565) + (((he * ac) >> 5) & M565));
}

static void draw_line(const ast_gfx_t *g, uint16_t *fb, const ast_item_t *it, const ast_rect_t *c)
{
    int xa = it->x0 < c->x0 ? c->x0 : it->x0, xb = it->x1 > c->x1 ? c->x1 : it->x1;
    int ya = it->y0 < c->y0 ? c->y0 : it->y0, yb = it->y1 > c->y1 ? c->y1 : it->y1;
    if (xa >= xb || ya >= yb) return;
    float ax = it->p[0] * 0.125f, ay = it->p[1] * 0.125f;
    float dx = it->p[2] * 0.125f - ax, dy = it->p[3] * 0.125f - ay;
    float l2 = dx * dx + dy * dy;
    float inv = l2 > 1e-4f ? 1.0f / l2 : 0.0f;
    float w = (float)it->aux / 16.0f;
    float inv_w2 = 1.0f / (w * w);
    float R = GLOW_R * w;
    bool cap0 = (it->flags & AST_F_CAP0) != 0, cap1 = (it->flags & AST_F_CAP1) != 0;
    uint32_t ce = EXP(it->color), he = EXP(it->color2), k = it->a;
    if (l2 <= 1e-4f) {
        if (!cap0 && !cap1) return;
        /* a point: a dot */
        for (int y = ya; y < yb; y++) {
            uint16_t *row = ROW(fb, y);
            float qy = (float)y + 0.5f - ay;
            for (int x = xa; x < xb; x++) {
                float qx = (float)x + 0.5f - ax;
                stroke_px4(row + x, g, (qx * qx + qy * qy) * inv_w2 * 4.0f, ce, he, k);
            }
        }
        return;
    }
    float adx = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy;
    /* d^2 in widths, times 4, is the table's index: along a row (or a
     * column) the projection t and the cross product grow by constants,
     * so a pixel costs two adds and two multiplies */
    float s4 = inv * inv_w2 * 4.0f;
    float c4 = inv_w2 * 4.0f;
    if (ady >= adx) {
        /* steep: along the rows, a span of the strip's width around its middle */
        float idy = 1.0f / dy;
        float sx = dx * idy;
        float hw = R * sqrtf(1.0f + sx * sx) + 1.5f;
        float dtt = dx * inv;
        for (int y = ya; y < yb; y++) {
            float py = (float)y + 0.5f;
            float t = (py - ay) * idy;
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            float xc = ax + t * dx;
            int x0 = ffloor(xc - hw), x1 = fceil(xc + hw);
            if (x0 < xa) x0 = xa;
            if (x1 > xb) x1 = xb;
            if (x0 >= x1) continue;
            uint16_t *row = ROW(fb, y);
            float qy = py - ay;
            float qx = (float)x0 + 0.5f - ax;
            float tt = (qx * dx + qy * dy) * inv;
            float cr = qx * dy - qy * dx;
            for (int x = x0; x < x1; x++, qx += 1.0f, tt += dtt, cr += dy) {
                float i4;
                if (tt < 0) {
                    if (!cap0) continue;
                    i4 = (qx * qx + qy * qy) * c4;
                } else if (tt > 1) {
                    if (!cap1) continue;
                    float ex = qx - dx, ey = qy - dy;
                    i4 = (ex * ex + ey * ey) * c4;
                } else {
                    i4 = cr * cr * s4;
                }
                stroke_px4(row + x, g, i4, ce, he, k);
            }
        }
    } else {
        /* flat: along the columns */
        float idx = 1.0f / dx;
        float sy = dy * idx;
        float hh = R * sqrtf(1.0f + sy * sy) + 1.5f;
        float dtt = dy * inv;
        for (int x = xa; x < xb; x++) {
            float px = (float)x + 0.5f;
            float t = (px - ax) * idx;
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            float yc = ay + t * dy;
            int y0 = ffloor(yc - hh), y1 = fceil(yc + hh);
            if (y0 < ya) y0 = ya;
            if (y1 > yb) y1 = yb;
            if (y0 >= y1) continue;
            float qx = px - ax;
            float qy = (float)y0 + 0.5f - ay;
            float tt = (qx * dx + qy * dy) * inv;
            float cr = qx * dy - qy * dx;
            uint16_t *p = ROW(fb, y0) + x;
            for (int y = y0; y < y1; y++, qy += 1.0f, tt += dtt, cr -= dx, p += g->W) {
                float i4;
                if (tt < 0) {
                    if (!cap0) continue;
                    i4 = (qx * qx + qy * qy) * c4;
                } else if (tt > 1) {
                    if (!cap1) continue;
                    float ex = qx - dx, ey = qy - dy;
                    i4 = (ex * ex + ey * ey) * c4;
                } else {
                    i4 = cr * cr * s4;
                }
                stroke_px4(p, g, i4, ce, he, k);
            }
        }
    }
}

static void draw_glow(const ast_gfx_t *g, uint16_t *fb, const ast_item_t *it, const ast_rect_t *c)
{
    int r = it->p[2];
    int xa = it->x0 < c->x0 ? c->x0 : it->x0, xb = it->x1 > c->x1 ? c->x1 : it->x1;
    int ya = it->y0 < c->y0 ? c->y0 : it->y0, yb = it->y1 > c->y1 ? c->y1 : it->y1;
    uint32_t step = (64u << 16) / (uint32_t)(2 * r + 1);
    uint32_t ce = EXP(it->color);
    int ox = it->p[0] - r, oy = it->p[1] - r;
    for (int y = ya; y < yb; y++) {
        const uint8_t *t = g->glow + (((uint32_t)(y - oy) * step) >> 16) * 64;
        uint16_t *dst = ROW(fb, y);
        uint32_t u = (uint32_t)(xa - ox) * step;
        for (int x = xa; x < xb; x++, u += step) {
            uint32_t a = ((uint32_t)t[u >> 16] * it->a) >> 11;
            if (a) dst[x] = add_sat(dst[x], ((ce * a) >> 5) & M565);
        }
    }
}

static inline void span(uint16_t *dst, int xa, int xb, const ast_rect_t *c, uint32_t ce, uint32_t a5, bool add, uint16_t color)
{
    if (xa < c->x0) xa = c->x0;
    if (xb > c->x1) xb = c->x1;
    if (add) {
        uint32_t e = ((ce * a5) >> 5) & M565;
        for (int x = xa; x < xb; x++) dst[x] = add_sat(dst[x], e);
    } else if (a5 >= 31) {
        for (int x = xa; x < xb; x++) dst[x] = color;
    } else {
        for (int x = xa; x < xb; x++) dst[x] = blend5(dst[x], ce, a5);
    }
}

static void draw_ring(const ast_gfx_t *g, uint16_t *fb, const ast_item_t *it, const ast_rect_t *c, bool fill)
{
    int cx = it->p[0], cy = it->p[1], rx = it->p[2], ry = it->p[3], th = it->p[4];
    int ya = it->y0 < c->y0 ? c->y0 : it->y0, yb = it->y1 > c->y1 ? c->y1 : it->y1;
    uint32_t ce = EXP(it->color);
    uint32_t a5 = (uint32_t)(it->a + 4) >> 3;
    bool add = (it->flags & AST_F_ADD) != 0;
    int rxi = rx - th, ryi = ry - (th * ry + rx / 2) / rx;
    if (ryi < 1) ryi = 1;
    for (int y = ya; y < yb; y++) {
        float d = ((float)(y - cy)) / (float)ry;
        float q = 1.0f - d * d;
        if (q < 0) continue;
        int xo = (int)((float)rx * sqrtf(q) + 0.5f);
        uint16_t *dst = ROW(fb, y);
        if (fill) {
            span(dst, cx - xo, cx + xo + 1, c, ce, a5, add, it->color);
            continue;
        }
        int xi = -1;
        if (rxi > 0) {
            float di = ((float)(y - cy)) / (float)ryi;
            float qi = 1.0f - di * di;
            if (qi > 0) xi = (int)((float)rxi * sqrtf(qi) + 0.5f);
        }
        if (xi < 0) {
            span(dst, cx - xo, cx + xo + 1, c, ce, a5, add, it->color);
        } else {
            span(dst, cx - xo, cx - xi, c, ce, a5, add, it->color);
            span(dst, cx + xi + 1, cx + xo + 1, c, ce, a5, add, it->color);
        }
    }
}

static void draw_rect(const ast_gfx_t *g, uint16_t *fb, const ast_item_t *it, const ast_rect_t *c)
{
    int xa = it->x0 < c->x0 ? c->x0 : it->x0, xb = it->x1 > c->x1 ? c->x1 : it->x1;
    int ya = it->y0 < c->y0 ? c->y0 : it->y0, yb = it->y1 > c->y1 ? c->y1 : it->y1;
    uint32_t ce = EXP(it->color);
    uint32_t a5 = (uint32_t)(it->a + 4) >> 3;
    bool add = (it->flags & AST_F_ADD) != 0;
    for (int y = ya; y < yb; y++) span(ROW(fb, y), xa, xb, c, ce, a5, add, it->color);
}

static void draw_item(const ast_gfx_t *g, uint16_t *fb, const ast_item_t *it, const ast_rect_t *c)
{
    ast_rect_t cc;
    if (it->kind & KIND_CLIP) {
        cc = *c;
        if (cc.x0 < g->clip.x0) cc.x0 = g->clip.x0;
        if (cc.y0 < g->clip.y0) cc.y0 = g->clip.y0;
        if (cc.x1 > g->clip.x1) cc.x1 = g->clip.x1;
        if (cc.y1 > g->clip.y1) cc.y1 = g->clip.y1;
        if (cc.x0 >= cc.x1 || cc.y0 >= cc.y1) return;
        c = &cc;
    }
    switch (it->kind & 0x7F) {
    case IT_LINE: draw_line(g, fb, it, c); break;
    case IT_GLOW: draw_glow(g, fb, it, c); break;
    case IT_RING: draw_ring(g, fb, it, c, false); break;
    case IT_DISC: draw_ring(g, fb, it, c, true); break;
    case IT_RECT: draw_rect(g, fb, it, c); break;
    default: break;
    }
}

/* ---- the frame ------------------------------------------------------------------------------- */

static void band(const ast_gfx_t *g, int ty)
{
    const uint8_t *need = g->need + ty * g->TW;
    const uint16_t *ix = g->band_ix + g->band_at[ty];
    int n = g->band_at[ty + 1] - g->band_at[ty];
    int y0 = ty * AST_TILE;
    uint16_t *fb = g->fb;
    for (int tx = 0; tx < g->TW;) {
        if (!need[tx]) {
            tx++;
            continue;
        }
        int t0 = tx;
        while (tx < g->TW && need[tx]) tx++;
        ast_rect_t c = { (int16_t)(t0 * AST_TILE), (int16_t)y0, (int16_t)(tx * AST_TILE), (int16_t)(y0 + AST_TILE) };
        size_t bytes = (size_t)(c.x1 - c.x0) * 2;
        for (int y = c.y0; y < c.y1; y++) {
            if (!g->bg) memset(ROW(fb, y) + c.x0, 0, bytes);
            else memcpy(ROW(fb, y) + c.x0, g->bg + (size_t)y * g->W + c.x0, bytes);
        }
        for (int i = 0; i < n; i++) {
            const ast_item_t *it = &g->item[ix[i]];
            if (it->x1 <= c.x0 || it->x0 >= c.x1) continue;
            draw_item(g, fb, it, &c);
        }
    }
}

int ast_gfx_end(ast_gfx_t *g, uint16_t *fb, uint32_t *shown, bool full)
{
    int TW = g->TW, TH = g->TH, NT = TW * TH;
    memset(g->cur, 0, sizeof(uint32_t) * (size_t)NT);
    int counts[AST_THN];
    memset(counts, 0, sizeof counts);
    for (int i = 0; i < g->nitem; i++) {
        const ast_item_t *it = &g->item[i];
        int tx0 = it->x0 / AST_TILE, tx1 = (it->x1 - 1) / AST_TILE;
        int ty0 = it->y0 / AST_TILE, ty1 = (it->y1 - 1) / AST_TILE;
        for (int ty = ty0; ty <= ty1; ty++) {
            uint32_t *h = g->cur + ty * TW;
            for (int tx = tx0; tx <= tx1; tx++) h[tx] = mix(h[tx], it->hash);
            counts[ty]++;
        }
    }
    uint32_t salt = g->salt | 1u;
    for (int t = 0; t < NT; t++) g->cur[t] = mix(g->cur[t], salt) | 1u;   /* never 0: 0 is "unknown" */
    int at = 0;
    for (int ty = 0; ty < TH; ty++) {
        g->band_at[ty] = at;
        at += counts[ty];
    }
    g->band_at[TH] = at;
    if (at > g->band_cap) {
        aos_hal_log("asteroides", "gfx: %d band entries, %d fit", at, g->band_cap);
        return 0;
    }
    int fill[AST_THN];
    memcpy(fill, g->band_at, sizeof(int) * (size_t)TH);
    for (int i = 0; i < g->nitem; i++) {
        const ast_item_t *it = &g->item[i];
        int ty0 = it->y0 / AST_TILE, ty1 = (it->y1 - 1) / AST_TILE;
        for (int ty = ty0; ty <= ty1; ty++) g->band_ix[fill[ty]++] = (uint16_t)i;
    }
    int drawn = 0;
    for (int t = 0; t < NT; t++) {
        bool d = full || g->cur[t] != shown[t];
        g->need[t] = d;
        drawn += d;
    }
    g->drawn_tiles = drawn;
    if (!drawn) return 0;
    g->fb = fb;
    for (int ty = 0; ty < TH; ty++) band(g, ty);
    memcpy(shown, g->cur, sizeof(uint32_t) * (size_t)NT);
    return drawn;
}

/* ---- the packets for the panel ------------------------------------------------------------------ */

static inline void copy_swap(uint16_t *dst, const uint16_t *src, int n)
{
    /* two pixels a word, each one's bytes swapped (no 32-bit byte swap:
     * the firmware does not lend __bswapsi2) */
    int i = 0;
    if (((uintptr_t)dst & 3) == 0 && ((uintptr_t)src & 3) == 0) {
        const uint32_t *s = (const uint32_t *)(const void *)src;
        uint32_t *d = (uint32_t *)(void *)dst;
        int w = n >> 1;
        for (int k = 0; k < w; k++) {
            uint32_t v = s[k];
            d[k] = ((v & 0x00FF00FFu) << 8) | ((v >> 8) & 0x00FF00FFu);
        }
        i = w << 1;
    }
    for (; i < n; i++) dst[i] = (uint16_t)((src[i] << 8) | (src[i] >> 8));
}

int ast_gfx_pack(const uint16_t *fb, const uint32_t *shown, uint32_t *panel, uint16_t *px, uint32_t cap, bool swap,
                 int bridge, ast_blit_t *out, int max_out, uint32_t *pixels)
{
    int n = 0;
    uint32_t used = 0;
    for (int ty = 0; ty < AST_THN; ty++) {
        const uint32_t *sh = shown + ty * AST_TW;
        uint32_t *pn = panel + ty * AST_TW;
        for (int tx = 0; tx < AST_TW;) {
            if (sh[tx] == pn[tx]) {
                tx++;
                continue;
            }
            /* a run: the tiles that differ, and gaps of up to 'bridge' that do not */
            int t0 = tx, t1 = tx + 1;
            for (int k = t1; k < AST_TW; k++) {
                if (sh[k] != pn[k]) {
                    t1 = k + 1;
                } else if (k - t1 + 1 > bridge) {
                    break;
                }
            }
            tx = t1;
            int x = t0 * AST_TILE, w = (t1 - t0) * AST_TILE, y = ty * AST_TILE;
            uint32_t need = (uint32_t)w * AST_TILE;
            if (px && used + need > cap) goto done;
            ast_blit_t *b = n ? &out[n - 1] : NULL;
            if (b && b->x == x && b->w == w && b->y + b->h == y && b->off + (uint32_t)b->w * (uint32_t)b->h == used) {
                /* the same columns as the run just above: one transfer for both */
                b->h = (int16_t)(b->h + AST_TILE);
            } else {
                if (n >= max_out) goto done;
                b = &out[n++];
                b->x = (int16_t)x;
                b->y = (int16_t)y;
                b->w = (int16_t)w;
                b->h = AST_TILE;
                b->off = used;
            }
            if (px) {
                uint16_t *d = px + used;
                for (int r = 0; r < AST_TILE; r++) {
                    const uint16_t *s = fb + (size_t)(y + r) * AST_SW + x;
                    if (swap) copy_swap(d, s, w);
                    else memcpy(d, s, (size_t)w * 2);
                    d += w;
                }
            }
            used += need;
            for (int k = t0; k < t1; k++) pn[k] = sh[k];
        }
    }
done:
    if (pixels) *pixels = used;
    return n;
}
