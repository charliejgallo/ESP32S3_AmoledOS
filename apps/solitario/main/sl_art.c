/*
 * SOLITARIO - the art. See sl_art.h.
 *
 * The primitives (rounded shapes by signed distance, the suits as implicit
 * curves sampled into masks, the stroke font) are Blackjack's (bj_art.c),
 * copied: apps do not share code. The card itself is new, drawn for small
 * sizes: what a fanned column or a covered row shows of a card is a strip at
 * its top, so the rank and the suit are both there, large and side by side;
 * the body has one big pip, or the court's letter in a frame.
 */
#include "sl_art.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* --- palette -------------------------------------------------------------- */

#define C_PAPER_T   0xFFFFFF
#define C_PAPER_B   0xF0ECE2
#define C_EDGE      0x8E877C
#define C_RED       0xD0142C
#define C_BLACK     0x15151A
#define C_BACK      0x1E4FA0
#define C_BACK_L    0x3C70C4
#define C_BACK_D    0x12336E
#define C_GOLD      0xE4BD55
#define C_GOLD_D    0xA67C1E
#define C_FRAME     0xFFF6E2
#define C_HINT      0x6FE3FF
#define C_TARGET    0xFFD23C

/* --- pixels --------------------------------------------------------------- */

/* fminf/fmaxf are not in the firmware's symbol table; these are enough. */
static inline float minf(float a, float b) { return a < b ? a : b; }
static inline float maxf(float a, float b) { return a > b ? a : b; }

static inline float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

/* 'src' over the pixel, with coverage a (0..255). Straight alpha. */
static inline void plot(sl_img_t *m, int x, int y, uint32_t rgb, int a)
{
    if (a <= 0 || x < 0 || y < 0 || x >= m->w || y >= m->h) {
        return;
    }
    uint32_t *p  = &m->px[y * m->w + x];
    uint32_t  d  = *p;
    int       da = (int)(d >> 24);
    if (a >= 255 || da == 0) {
        *p = ((uint32_t)(a > 255 ? 255 : a) << 24) | (rgb & 0xFFFFFF);
        return;
    }
    int k  = da * (255 - a) / 255;          /* what is left of the old one  */
    int oa = a + k;
    int r = ((int)((rgb >> 16) & 0xFF) * a + (int)((d >> 16) & 0xFF) * k) / oa;
    int g = ((int)((rgb >> 8) & 0xFF) * a + (int)((d >> 8) & 0xFF) * k) / oa;
    int b = ((int)(rgb & 0xFF) * a + (int)(d & 0xFF) * k) / oa;
    *p = ((uint32_t)oa << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static uint32_t lerp_rgb(uint32_t a, uint32_t b, float t)
{
    t = clampf(t, 0.f, 1.f);
    int r = (int)(((a >> 16) & 0xFF) + (((int)((b >> 16) & 0xFF) - (int)((a >> 16) & 0xFF)) * t));
    int g = (int)(((a >> 8) & 0xFF) + (((int)((b >> 8) & 0xFF) - (int)((a >> 8) & 0xFF)) * t));
    int c = (int)((a & 0xFF) + (((int)(b & 0xFF) - (int)(a & 0xFF)) * t));
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)c;
}

void sl_img_clear(sl_img_t *img)
{
    memset(img->px, 0, (size_t)img->w * img->h * 4);
}

/* --- the transform --------------------------------------------------------
 * Card coordinates to image pixels, straight or turned 180 degrees. Points
 * are continuous (a pixel's centre is +0.5), so turning maps x to W - x.
 * ------------------------------------------------------------------------- */

typedef struct {
    int ox, oy, w, h;           /* where the card is in the image, its size  */
    bool rot;
} xf_t;

static void xf_pt(const xf_t *t, float x, float y, float *ox, float *oy)
{
    if (t->rot) {
        x = (float)t->w - x;
        y = (float)t->h - y;
    }
    *ox = x + (float)t->ox;
    *oy = y + (float)t->oy;
}

/* --- rounded rectangles, by signed distance ------------------------------ */

static float sd_rrect(float px, float py, float x0, float y0, float w, float h, float r)
{
    float cx = x0 + w * 0.5f, cy = y0 + h * 0.5f;
    float qx = fabsf(px - cx) - (w * 0.5f - r);
    float qy = fabsf(py - cy) - (h * 0.5f - r);
    float mx = qx > 0 ? qx : 0, my = qy > 0 ? qy : 0;
    float out = sqrtf(mx * mx + my * my);
    float in  = qx > qy ? qx : qy;
    return out + (in < 0 ? in : 0) - r;
}

/* Fill, with a vertical gradient from ct to cb. In image pixels. */
static void rrect_fill(sl_img_t *m, float x0, float y0, float w, float h, float r,
                       uint32_t ct, uint32_t cb, int opa)
{
    int ix0 = (int)floorf(x0) - 1, iy0 = (int)floorf(y0) - 1;
    int ix1 = (int)ceilf(x0 + w) + 1, iy1 = (int)ceilf(y0 + h) + 1;
    for (int y = iy0; y < iy1; y++) {
        uint32_t c = ct == cb ? ct : lerp_rgb(ct, cb, ((float)y + 0.5f - y0) / h);
        for (int x = ix0; x < ix1; x++) {
            float d = sd_rrect((float)x + 0.5f, (float)y + 0.5f, x0, y0, w, h, r);
            float cov = clampf(0.5f - d, 0.f, 1.f);
            if (cov > 0) {
                plot(m, x, y, c, (int)(cov * (float)opa + 0.5f));
            }
        }
    }
}

/* A band 'bw' wide just inside the edge. */
static void rrect_stroke(sl_img_t *m, float x0, float y0, float w, float h, float r,
                         float bw, uint32_t c, int opa)
{
    int ix0 = (int)floorf(x0) - 1, iy0 = (int)floorf(y0) - 1;
    int ix1 = (int)ceilf(x0 + w) + 1, iy1 = (int)ceilf(y0 + h) + 1;
    for (int y = iy0; y < iy1; y++) {
        for (int x = ix0; x < ix1; x++) {
            float d  = sd_rrect((float)x + 0.5f, (float)y + 0.5f, x0, y0, w, h, r);
            float c1 = clampf(0.5f - d, 0.f, 1.f);
            float c2 = clampf(d + bw + 0.5f, 0.f, 1.f);
            float cov = c1 < c2 ? c1 : c2;
            if (cov > 0) {
                plot(m, x, y, c, (int)(cov * (float)opa + 0.5f));
            }
        }
    }
}

/* A soft shadow: alpha falls off over 'blur' pixels outside the shape. */
static void rrect_shadow(sl_img_t *m, float x0, float y0, float w, float h, float r,
                         float blur, int opa)
{
    int ix0 = (int)floorf(x0 - blur) - 1, iy0 = (int)floorf(y0 - blur) - 1;
    int ix1 = (int)ceilf(x0 + w + blur) + 1, iy1 = (int)ceilf(y0 + h + blur) + 1;
    for (int y = iy0; y < iy1; y++) {
        for (int x = ix0; x < ix1; x++) {
            float d = sd_rrect((float)x + 0.5f, (float)y + 0.5f, x0, y0, w, h, r);
            float t = clampf(1.f - (d + 0.5f) / blur, 0.f, 1.f);
            if (t > 0) {
                plot(m, x, y, 0x000000, (int)(t * t * (float)opa));
            }
        }
    }
}

/* --- the suits ------------------------------------------------------------
 * Each is a test "is (nx, ny) inside", in a box from -1 to 1 with y down.
 * ------------------------------------------------------------------------- */

static bool in_heart_raw(float nx, float ny)
{
    /* The sextic (x^2 + y^2 - 1)^3 - x^2 y^3 <= 0, y up, fitted to the box. */
    float X = nx * 1.20f;
    float Y = 0.06f - 1.16f * ny;
    float a = X * X + Y * Y - 1.f;
    return a * a * a - X * X * Y * Y * Y <= 0.f;
}

static bool in_stem(float nx, float ny, float top)
{
    if (ny < top || ny > 0.98f) {
        return false;
    }
    float u  = (ny - top) / (0.98f - top);
    float hw = 0.07f + 0.36f * u * u * u;       /* flares at the foot */
    return fabsf(nx) <= hw;
}

static bool in_suit(int suit, float nx, float ny)
{
    switch (suit) {
    case 1:                                     /* hearts */
        return in_heart_raw(nx, ny * 1.03f);
    case 2: {                                   /* diamonds */
        float ax = fabsf(nx) / 0.80f, ay = fabsf(ny);
        return powf(ax, 0.88f) + powf(ay, 0.88f) <= 1.f;
    }
    case 0: {                                   /* spades: a heart upside down */
        float t = (ny + 1.f) / 0.78f - 1.f;     /* the body: ny -1 .. 0.56 */
        if (t <= 1.f && in_heart_raw(nx * 1.02f, -t)) {
            return true;
        }
        return in_stem(nx, ny, 0.30f);
    }
    default: {                                  /* clubs */
        static const float c[3][2] = { { 0.f, -0.50f }, { -0.50f, 0.12f }, { 0.50f, 0.12f } };
        const float r = 0.40f;
        for (int i = 0; i < 3; i++) {
            float dx = nx - c[i][0], dy = ny - c[i][1];
            if (dx * dx + dy * dy <= r * r) {
                return true;
            }
        }
        if (nx * nx + (ny + 0.05f) * (ny + 0.05f) <= 0.26f * 0.26f) {
            return true;
        }
        return in_stem(nx, ny, 0.10f);
    }
    }
}

/* Masks are made once per (suit, size) and kept. 4x4 samples per pixel. */
typedef struct {
    uint8_t *a;
    int      size;
    int      suit;
} mask_t;

#define MAX_MASKS 64
static mask_t s_masks[MAX_MASKS];
static int    s_nmasks;

static const mask_t *suit_mask(int suit, int size)
{
    for (int i = 0; i < s_nmasks; i++) {
        if (s_masks[i].suit == suit && s_masks[i].size == size) {
            return &s_masks[i];
        }
    }
    if (s_nmasks >= MAX_MASKS) {
        return NULL;
    }
    uint8_t *a = (uint8_t *)malloc((size_t)size * size);
    if (!a) {
        return NULL;
    }
    const float inv = 2.f / (float)size;
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            int n = 0;
            for (int sy = 0; sy < 4; sy++) {
                for (int sx = 0; sx < 4; sx++) {
                    float nx = ((float)x + ((float)sx + 0.5f) / 4.f) * inv - 1.f;
                    float ny = ((float)y + ((float)sy + 0.5f) / 4.f) * inv - 1.f;
                    n += in_suit(suit, nx, ny);
                }
            }
            a[y * size + x] = (uint8_t)(n * 255 / 16);
        }
    }
    mask_t *m = &s_masks[s_nmasks++];
    m->a = a;
    m->size = size;
    m->suit = suit;
    return m;
}

static uint32_t suit_color(int suit)
{
    return (suit == 1 || suit == 2) ? C_RED : C_BLACK;
}

/* A pip whose box has its top-left corner at (x, y) in card coordinates. */
static void pip(sl_img_t *m, const xf_t *t, int suit, int size, int x, int y, uint32_t color)
{
    const mask_t *mk = suit_mask(suit, size);
    if (!mk) {
        return;
    }
    int bx = t->rot ? t->w - x - size : x;
    int by = t->rot ? t->h - y - size : y;
    bx += t->ox;
    by += t->oy;
    for (int j = 0; j < size; j++) {
        for (int i = 0; i < size; i++) {
            int sx = t->rot ? size - 1 - i : i;
            int sy = t->rot ? size - 1 - j : j;
            plot(m, bx + i, by + j, color, mk->a[sy * size + sx]);
        }
    }
}

/* --- the stroke font ------------------------------------------------------
 * Glyphs in a 10 x 14 box, y down. M moves with the pen down, P lifts it,
 * L draws a line, A an elliptical arc from a0 to a1 degrees (0 = right,
 * 90 = down), joined to the pen if it is down.
 * ------------------------------------------------------------------------- */

enum { G_M = 1, G_L, G_A, G_P, G_E };
#define M_(x, y)                  G_M, x, y
#define L_(x, y)                  G_L, x, y
#define A_(cx, cy, rx, ry, a, b)  G_A, cx, cy, rx, ry, a, b
#define P_                        G_P
#define E_                        G_E

static const float GL_A[]  = { M_(0.6f, 14.f), L_(5.f, 0.2f), L_(9.4f, 14.f), M_(2.3f, 9.4f), L_(7.7f, 9.4f), E_ };
static const float GL_2[]  = { P_, A_(5.f, 4.3f, 4.2f, 4.1f, 190.f, 395.f), L_(0.8f, 13.8f), L_(9.6f, 13.8f), E_ };
static const float GL_3[]  = { P_, A_(5.f, 3.7f, 3.9f, 3.5f, 200.f, 450.f), P_, A_(5.f, 10.3f, 4.4f, 3.6f, 270.f, 515.f), E_ };
static const float GL_4[]  = { M_(7.3f, 14.f), L_(7.3f, 0.2f), L_(0.5f, 9.8f), L_(9.8f, 9.8f), E_ };
static const float GL_5[]  = { M_(9.f, 0.3f), L_(2.1f, 0.3f), L_(1.5f, 6.4f), A_(5.0f, 9.5f, 4.4f, 4.3f, 226.f, 505.f), E_ };
static const float GL_6[]  = { P_, A_(5.f, 9.6f, 4.3f, 4.3f, 0.f, 360.f), P_, A_(9.4f, 9.6f, 8.7f, 9.4f, 253.f, 180.f), E_ };
static const float GL_7[]  = { M_(0.5f, 0.3f), L_(9.5f, 0.3f), L_(3.7f, 14.f), E_ };
static const float GL_8[]  = { P_, A_(5.f, 3.6f, 3.6f, 3.4f, 0.f, 360.f), P_, A_(5.f, 10.3f, 4.3f, 3.7f, 0.f, 360.f), E_ };
static const float GL_9[]  = { P_, A_(5.f, 4.4f, 4.3f, 4.3f, 0.f, 360.f), P_, A_(0.6f, 4.4f, 8.7f, 9.4f, 73.f, 0.f), E_ };
static const float GL_10[] = { M_(0.2f, 2.8f), L_(2.8f, 0.2f), L_(2.8f, 14.f),
                               P_, A_(8.9f, 7.f, 3.5f, 6.8f, 0.f, 360.f), E_ };
static const float GL_J[]  = { M_(8.2f, 0.2f), L_(8.2f, 9.6f), A_(4.7f, 9.6f, 3.5f, 4.2f, 0.f, 165.f), E_ };
static const float GL_Q[]  = { P_, A_(5.f, 7.f, 4.4f, 6.8f, 0.f, 360.f), M_(5.9f, 9.9f), L_(9.8f, 14.4f), E_ };
static const float GL_K[]  = { M_(1.f, 0.2f), L_(1.f, 14.f), M_(9.3f, 0.2f), L_(1.2f, 8.7f), M_(4.3f, 5.6f), L_(9.6f, 14.f), E_ };

/* by rank: A 2 3 4 5 6 7 8 9 10 J Q K */
static const float *const RANK_GLYPH[13] = {
    GL_A, GL_2, GL_3, GL_4, GL_5, GL_6, GL_7, GL_8, GL_9, GL_10, GL_J, GL_Q, GL_K,
};

#define MAX_SEGS 96
typedef struct { float x0, y0, x1, y1; } seg_t;

/* The glyph's segments, in glyph units. Returns how many. */
static int glyph_segs(const float *g, seg_t *out)
{
    int   n = 0;
    float px = 0, py = 0;
    bool  down = false;
    while (*g != G_E && n < MAX_SEGS) {
        int op = (int)*g++;
        if (op == G_M) {
            px = g[0];
            py = g[1];
            g += 2;
            down = true;
        } else if (op == G_P) {
            down = false;
        } else if (op == G_L) {
            if (down) {
                out[n++] = (seg_t){ px, py, g[0], g[1] };
            }
            px = g[0];
            py = g[1];
            g += 2;
            down = true;
        } else if (op == G_A) {
            float cx = g[0], cy = g[1], rx = g[2], ry = g[3], a0 = g[4], a1 = g[5];
            g += 6;
            int steps = (int)(fabsf(a1 - a0) / 12.f) + 2;
            for (int i = 0; i <= steps && n < MAX_SEGS; i++) {
                float a = (a0 + (a1 - a0) * (float)i / (float)steps) * 3.14159265f / 180.f;
                float x = cx + rx * cosf(a), y = cy + ry * sinf(a);
                if (down) {
                    out[n++] = (seg_t){ px, py, x, y };
                }
                px = x;
                py = y;
                down = true;
            }
        }
    }
    return n;
}

static float seg_dist2(const seg_t *s, float x, float y)
{
    float dx = s->x1 - s->x0, dy = s->y1 - s->y0;
    float l2 = dx * dx + dy * dy;
    float t  = l2 > 0 ? ((x - s->x0) * dx + (y - s->y0) * dy) / l2 : 0;
    t = clampf(t, 0.f, 1.f);
    float ex = s->x0 + dx * t - x, ey = s->y0 + dy * t - y;
    return ex * ex + ey * ey;
}

/* Draws glyph 'g' with its box's top-left at (x, y) card units, 'h' pixels
 * tall, horizontal scale 'sx', stroke 'sw' pixels wide. */
static void glyph(sl_img_t *m, const xf_t *t, const float *g, float x, float y,
                  float h, float sx, float sw, uint32_t color)
{
    seg_t seg[MAX_SEGS];
    int   n = glyph_segs(g, seg);
    float k = h / 14.f;
    float minx = 1e9f, miny = 1e9f, maxx = -1e9f, maxy = -1e9f;
    for (int i = 0; i < n; i++) {
        float ax, ay, bx, by;
        xf_pt(t, x + seg[i].x0 * k * sx, y + seg[i].y0 * k, &ax, &ay);
        xf_pt(t, x + seg[i].x1 * k * sx, y + seg[i].y1 * k, &bx, &by);
        seg[i] = (seg_t){ ax, ay, bx, by };
        minx = minf(minx, minf(ax, bx));
        maxx = maxf(maxx, maxf(ax, bx));
        miny = minf(miny, minf(ay, by));
        maxy = maxf(maxy, maxf(ay, by));
    }
    float hw = sw * 0.5f;
    int   x0 = (int)floorf(minx - hw - 1), x1 = (int)ceilf(maxx + hw + 1);
    int   y0 = (int)floorf(miny - hw - 1), y1 = (int)ceilf(maxy + hw + 1);
    for (int py = y0; py <= y1; py++) {
        for (int px = x0; px <= x1; px++) {
            float cx = (float)px + 0.5f, cy = (float)py + 0.5f;
            float best = 1e9f;
            for (int i = 0; i < n; i++) {
                float d2 = seg_dist2(&seg[i], cx, cy);
                if (d2 < best) {
                    best = d2;
                }
            }
            float cov = clampf(hw + 0.5f - sqrtf(best), 0.f, 1.f);
            if (cov > 0) {
                plot(m, px, py, color, (int)(cov * 255.f + 0.5f));
            }
        }
    }
}


/* --- the card ------------------------------------------------------------- */

sl_size_t sl_card_size(int mode)
{
    switch (mode) {
    case 0:  return (sl_size_t){ 42, 59 };     /* TriPeaks: a row of ten     */
    case 1:  return (sl_size_t){ 48, 67 };     /* Golf: seven columns        */
    case 2:  return (sl_size_t){ 42, 59 };     /* FreeCell: eight columns    */
    default: return (sl_size_t){ 46, 64 };     /* Pyramid: a row of seven    */
    }
}

/* The size of the index glyphs for a card of height h. */
static float index_h(int h)
{
    float ih = (float)h * 0.245f;
    return clampf(ih, 12.f, 17.f);
}

static void draw_index(sl_img_t *m, const xf_t *t, sl_size_t z, int suit, int rank, uint32_t col)
{
    const float *g  = RANK_GLYPH[rank];
    float        h  = index_h(z.h);
    float        sx = rank == 9 ? 0.70f : 0.84f;        /* "10" is narrower   */
    float        sw = h * 0.165f;
    glyph(m, t, g, 3.2f, 3.f, h, sx, sw, col);
    int ps = (int)(h + 0.5f);                           /* the suit, as tall  */
    pip(m, t, suit, ps, z.w - ps - 2, 3, col);
}

/* The court: a frame with the letter, large, and a crown over K and Q. */
static void draw_court(sl_img_t *m, const xf_t *t, sl_size_t z, int rank, uint32_t col,
                       float top)
{
    float fx = (float)t->ox + 4.f, fy = (float)t->oy + top;
    float fw = (float)z.w - 8.f, fh = (float)z.h - top - 4.f;
    rrect_fill(m, fx, fy, fw, fh, 2.f, C_FRAME, 0xF6E6BE, 255);
    rrect_stroke(m, fx, fy, fw, fh, 2.f, 1.f, C_GOLD_D, 255);
    rrect_stroke(m, fx + 2.f, fy + 2.f, fw - 4.f, fh - 4.f, 1.f, 1.f, col, 110);
    /* the letter, large, in the suit's colour */
    float lh = fh * 0.62f;
    if (lh > fw * 1.05f) {
        lh = fw * 1.05f;
    }
    float sx = 0.86f;
    float lw = 10.f * (lh / 14.f) * sx;
    float lx = (float)z.w * 0.5f - lw * 0.5f;
    float ly = top + (fh - lh) * 0.5f + (rank >= 11 ? 1.5f : 0.f);
    glyph(m, t, RANK_GLYPH[rank], lx, ly, lh, sx, lh * 0.14f, col);
    /* a crown over the king and the queen: three points on a band */
    if (rank >= 11) {
        float cx = (float)t->ox + (float)z.w * 0.5f, cy = fy + 3.f;
        float cw = fw * 0.42f;
        rrect_fill(m, cx - cw * 0.5f, cy + 3.f, cw, 2.2f, 0.8f, C_GOLD, C_GOLD_D, 255);
        for (int i = 0; i < 3; i++) {
            float px = cx - cw * 0.5f + cw * (float)i * 0.5f;
            rrect_fill(m, px - 1.3f, cy, 2.6f, 3.6f, 1.2f, C_GOLD, C_GOLD, 255);
        }
    }
}

static void draw_face(sl_img_t *m, sl_size_t z, int card)
{
    int      suit = card / 13, rank = card % 13;
    uint32_t col  = suit_color(suit);
    float    r    = (float)z.w * 0.11f;
    xf_t     up   = { SL_PAD, SL_PAD, z.w, z.h, false };

    rrect_fill(m, SL_PAD, SL_PAD, z.w, z.h, r, C_PAPER_T, C_PAPER_B, 255);
    rrect_stroke(m, SL_PAD, SL_PAD, z.w, z.h, r, 1.f, C_EDGE, 255);

    float top = 3.f + index_h(z.h) + 3.f;      /* the body starts here       */
    float bh  = (float)z.h - top - 3.f;
    if (rank >= 10) {
        draw_court(m, &up, z, rank, col, top);
    } else {
        float k  = rank == 0 ? 0.80f : 0.66f;
        int   bp = (int)minf((float)z.w * k, bh * (rank == 0 ? 0.95f : 0.84f));
        int   bx = (z.w - bp) / 2;
        int   by = (int)(top + (bh - (float)bp) * 0.5f + 0.5f);
        pip(m, &up, suit, bp, bx, by, col);
        if (rank == 0 && suit == 0) {
            /* the ace of spades keeps its flourish: a gold ring */
            float cx = SL_PAD + (float)bx + (float)bp * 0.5f, cy = SL_PAD + (float)by + (float)bp * 0.5f;
            float rr = (float)bp * 0.5f + 2.5f;
            rrect_stroke(m, cx - rr, cy - rr, 2.f * rr, 2.f * rr, rr, 1.1f, C_GOLD_D, 255);
        }
    }
    draw_index(m, &up, z, suit, rank, col);
}

static void draw_back(sl_img_t *m, sl_size_t z)
{
    const float x0 = SL_PAD, y0 = SL_PAD;
    float r = (float)z.w * 0.11f;
    rrect_fill(m, x0, y0, z.w, z.h, r, C_PAPER_T, C_PAPER_B, 255);
    rrect_stroke(m, x0, y0, z.w, z.h, r, 1.f, C_EDGE, 255);

    /* the printed field: a lattice of diagonals, lighter where they cross */
    const float fx = x0 + 3.f, fy = y0 + 3.f, fw = z.w - 6.f, fh = z.h - 6.f;
    for (int y = (int)fy - 1; y <= (int)(fy + fh) + 1; y++) {
        for (int x = (int)fx - 1; x <= (int)(fx + fw) + 1; x++) {
            float d   = sd_rrect((float)x + 0.5f, (float)y + 0.5f, fx, fy, fw, fh, r * 0.6f);
            float cov = clampf(0.5f - d, 0.f, 1.f);
            if (cov <= 0) {
                continue;
            }
            int u = (x + y) & 5, v = (x - y + 64) & 5;
            uint32_t c = C_BACK;
            if (u == 0 && v == 0) {
                c = 0xC8D8F4;
            } else if (u == 0 || v == 0) {
                c = C_BACK_L;
            }
            plot(m, x, y, c, (int)(cov * 255.f));
        }
    }
    rrect_stroke(m, fx + 2.f, fy + 2.f, fw - 4.f, fh - 4.f, 1.5f, 1.f, 0xDCE6F8, 200);

    /* the medallion: a dark oval, a gold ring, a gold spade */
    float cx = x0 + z.w * 0.5f, cy = y0 + z.h * 0.5f;
    float mw = z.w * 0.52f, mh = z.h * 0.44f;
    rrect_fill(m, cx - mw * 0.5f, cy - mh * 0.5f, mw, mh, mw * 0.5f, C_BACK_D, 0x0A1E44, 255);
    rrect_stroke(m, cx - mw * 0.5f, cy - mh * 0.5f, mw, mh, mw * 0.5f, 1.6f, C_GOLD, 255);
    xf_t up = { SL_PAD, SL_PAD, z.w, z.h, false };
    int ps = (int)(mw * 0.56f);
    pip(m, &up, 0, ps, (z.w - ps) / 2, (z.h - ps) / 2, C_GOLD);
}

static void draw_ring(sl_img_t *m, sl_size_t z, uint32_t c)
{
    float r = (float)z.w * 0.11f + 2.f;
    rrect_stroke(m, SL_PAD - 2.f, SL_PAD - 2.f, z.w + 4.f, z.h + 4.f, r, 3.f, c, 255);
    rrect_fill(m, SL_PAD, SL_PAD, z.w, z.h, r - 2.f, c, c, 40);
}

void sl_card_draw(sl_img_t *img, sl_size_t z, int face)
{
    sl_img_clear(img);
    if (face == SL_FACE_HINT) {
        draw_ring(img, z, C_HINT);
        return;
    }
    if (face == SL_FACE_TARGET) {
        draw_ring(img, z, C_TARGET);
        return;
    }
    rrect_shadow(img, SL_PAD + 0.5f, SL_PAD + 1.2f, z.w, z.h, (float)z.w * 0.11f, 2.6f, 120);
    if (face == SL_FACE_BACK) {
        draw_back(img, z);
    } else {
        draw_face(img, z, face);
    }
}

/* --- the felt ------------------------------------------------------------- */

static uint32_t hash2(int x, int y)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

void sl_felt_draw(sl_img_t *img)
{
    const float cx = SL_SCREEN_W * 0.5f, cy = 200.f;
    for (int y = 0; y < img->h; y++) {
        for (int x = 0; x < img->w; x++) {
            int   grain = (int)(hash2(x, y) & 7) - 3;
            float dx = ((float)x - cx) / 290.f, dy = ((float)y - cy) / 340.f;
            float d  = sqrtf(dx * dx + dy * dy);
            uint32_t c = lerp_rgb(0x1E7646, 0x0A3520, d * 1.3f);
            int r = (int)((c >> 16) & 0xFF) + grain, g = (int)((c >> 8) & 0xFF) + grain,
                b = (int)(c & 0xFF) + grain;
            r = r < 0 ? 0 : (r > 255 ? 255 : r);
            g = g < 0 ? 0 : (g > 255 ? 255 : g);
            b = b < 0 ? 0 : (b > 255 ? 255 : b);
            img->px[y * img->w + x] = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
        }
    }
}

void sl_mark_draw(sl_img_t *img, int x, int y, sl_size_t z, int kind)
{
    float r = (float)z.w * 0.11f;
    rrect_fill(img, (float)x, (float)y, z.w, z.h, r, 0x000000, 0x000000, 46);
    rrect_stroke(img, (float)x, (float)y, z.w, z.h, r, 1.4f, 0xFFFFFF, 70);
    xf_t t = { x, y, z.w, z.h, false };
    if (kind == SL_MARK_FOUND) {
        float h = z.h * 0.42f;
        float w = 10.f * (h / 14.f) * 0.86f;
        glyph(img, &t, GL_A, (z.w - w) * 0.5f, (z.h - h) * 0.5f, h, 0.86f, h * 0.13f, 0xFFFFFF);
        /* the glyph is drawn opaque: fade it back to a print on the felt */
        for (int j = y; j < y + z.h; j++) {
            for (int i = x; i < x + z.w; i++) {
                uint32_t *p = &img->px[j * img->w + i];
                uint32_t  o = *p;
                if (((o >> 16) & 0xFF) > 0x80 && ((o >> 8) & 0xFF) > 0x80) {
                    *p = 0xFF000000u | lerp_rgb(o & 0xFFFFFF, 0x2E7A50, 0.72f);
                }
            }
        }
    } else if (kind == SL_MARK_STOCK) {
        float cx = x + z.w * 0.5f, cy = y + z.h * 0.5f, rr = z.w * 0.28f;
        rrect_stroke(img, cx - rr, cy - rr, 2 * rr, 2 * rr, rr, 2.2f, 0xFFFFFF, 90);
    }
}

void sl_to_rgb565(const sl_img_t *src, uint16_t *dst)
{
    static const uint8_t BAYER[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };
    for (int y = 0; y < src->h; y++) {
        for (int x = 0; x < src->w; x++) {
            uint32_t c = src->px[y * src->w + x];
            int      d = BAYER[(y & 3) * 4 + (x & 3)];
            int r = (int)((c >> 16) & 0xFF) + (d >> 1);
            int g = (int)((c >> 8) & 0xFF) + (d >> 2);
            int b = (int)(c & 0xFF) + (d >> 1);
            r = r > 255 ? 255 : r;
            g = g > 255 ? 255 : g;
            b = b > 255 ? 255 : b;
            dst[y * src->w + x] = (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
        }
    }
}

void sl_to_rgb565a8(const sl_img_t *src, uint8_t *dst)
{
    int       n = src->w * src->h;
    uint16_t *c = (uint16_t *)dst;
    uint8_t  *a = dst + (size_t)n * 2;
    for (int i = 0; i < n; i++) {
        uint32_t p = src->px[i];
        int r = (int)((p >> 16) & 0xFF), g = (int)((p >> 8) & 0xFF), b = (int)(p & 0xFF);
        c[i] = (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
        a[i] = (uint8_t)(p >> 24);
    }
}

void sl_art_free(void)
{
    for (int i = 0; i < s_nmasks; i++) {
        free(s_masks[i].a);
    }
    s_nmasks = 0;
}
