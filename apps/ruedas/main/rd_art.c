/*
 * RUEDAS - the art (see rd_art.h)
 *
 * Everything here is per pixel and in floats, which the S3's FPU does in
 * single precision; the only transcendental in the inner loops is a square
 * root, and the wood's waves come from a 256-entry sine table. The board is
 * painted once when a level opens, so it is allowed to cost a few tens of
 * milliseconds; the beads and stars, a few thousand pixels, once per level.
 */
#include "rd_art.h"

#include <math.h>
#include <string.h>

#define PI_F 3.14159265f

static const uint32_t COLORS[RD_NCOLORS] = {
    0xDC2B2B,   /* red    */
    0x1F6FE6,   /* blue   */
    0xF7C51E,   /* yellow */
    0x2BAA4A,   /* green  */
    0x9640CC,   /* violet */
    0xEEE6DA,   /* pearl  */
};

uint32_t rd_art_color(int c)
{
    if (c < 0 || c >= RD_NCOLORS) {
        return 0x808080;
    }
    return COLORS[c];
}

static inline float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline uint16_t rgb565f(float r, float g, float b)
{
    int ri = (int)clampf(r, 0, 255), gi = (int)clampf(g, 0, 255), bi = (int)clampf(b, 0, 255);
    return (uint16_t)(((ri >> 3) << 11) | ((gi >> 2) << 5) | (bi >> 3));
}

#define CR(c) ((float)(((c) >> 16) & 255))
#define CG(c) ((float)(((c) >> 8) & 255))
#define CB(c) ((float)((c) & 255))

/* --------------------------------------------------------------------------
 * The wood
 * -------------------------------------------------------------------------- */

static float *s_sin;      /* the tail of the board buffer (rd_art.h) */

static void lut_init(uint16_t *fb)
{
    s_sin = (float *)(void *)(fb + (size_t)RD_ART_W * RD_ART_H);
    for (int i = 0; i < 256; i++) {
        s_sin[i] = sinf((float)i * (2.0f * PI_F / 256.0f));
    }
}

static inline float fsin(float x)
{
    int i = (int)(x * (256.0f / (2.0f * PI_F)));
    return s_sin[i & 255];
}

/* A hash of the pixel, -1..1: the fibre's grit, the same on every call so a
 * repaint never shows a seam. */
static inline float grit(int x, int y)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (float)((h >> 16) & 1023) / 511.5f - 1.0f;
}

static void wood_at(int x, int y, float *r, float *g, float *b)
{
    /* Grain along the board: thin dark lines where a slow wave crosses its
     * crest, wavering with x, over a broad figure and the grit. */
    float v = (float)y * 0.20f + 1.7f * fsin((float)x * 0.0085f + 0.7f)
            + 0.55f * fsin((float)x * 0.029f + (float)y * 0.013f);
    float w = 0.5f + 0.5f * fsin(v);
    float line = w * w;
    line = line * line * line;                       /* thin, dark streaks */
    float figure = fsin((float)x * 0.004f + (float)y * 0.009f + 0.5f * fsin(v * 0.21f));
    float lum = 1.0f - 0.11f * line + 0.045f * figure + 0.022f * grit(x, y);

    /* A little darker towards the edges, as an oiled board is. */
    float dx = ((float)x - 184.0f) / 184.0f, dy = ((float)y - 224.0f) / 180.0f;
    lum *= 1.0f - 0.10f * (dx * dx + dy * dy);

    *r = 208.0f * lum;
    *g = 152.0f * lum * (1.0f - 0.04f * line);
    *b =  94.0f * lum * (1.0f - 0.10f * line);
}

/* The board: a rounded rectangle, x 4..363, y RD_BOARD_Y0..RD_BOARD_Y1. */
#define BX0 4
#define BX1 364
#define BRAD 24

static float board_inset(int x, int y)
{
    /* Distance inside the rounded rectangle (negative: outside). */
    float fx = (float)x + 0.5f, fy = (float)y + 0.5f;
    float ix = clampf(fx, BX0 + BRAD, BX1 - BRAD);
    float iy = clampf(fy, RD_BOARD_Y0 + BRAD, RD_BOARD_Y1 - BRAD);
    float ddx = fx - ix, ddy = fy - iy;
    if (ddx != 0.0f || ddy != 0.0f) {
        return BRAD - sqrtf(ddx * ddx + ddy * ddy);
    }
    float e = fx - BX0;
    if (BX1 - fx < e) e = BX1 - fx;
    if (fy - RD_BOARD_Y0 < e) e = fy - RD_BOARD_Y0;
    if (RD_BOARD_Y1 - fy < e) e = RD_BOARD_Y1 - fy;
    return e;
}

/* --------------------------------------------------------------------------
 * The board
 * -------------------------------------------------------------------------- */

static const float LX = -0.48f, LY = -0.58f, LZ = 0.66f;   /* the light */

void rd_art_board(uint16_t *fb, const rd_geom_t *g)
{
    lut_init(fb);
    const float R  = (float)g->bead_d * 0.5f;
    const float G  = R + 2.5f;                  /* groove half width      */
    const float I0 = G + 3.0f, I1 = G + 7.0f;   /* the colour stripe      */

    float bx0[RD_MAX_TRACKS], bx1[RD_MAX_TRACKS], by0[RD_MAX_TRACKS], by1[RD_MAX_TRACKS];
    for (int t = 0; t < g->ntracks; t++) {
        const rd_track_t *tr = &g->tr[t];
        float m = tr->rad + I1 + 2.0f;
        bx0[t] = tr->cx - m;  bx1[t] = tr->cx + m;
        by0[t] = tr->cy - tr->len * 0.5f - m;  by1[t] = tr->cy + tr->len * 0.5f + m;
    }

    for (int y = 0; y < RD_ART_H; y++) {
        uint16_t *row = fb + (size_t)y * RD_ART_W;
        for (int x = 0; x < RD_ART_W; x++) {
            float inset = board_inset(x, y);
            if (inset <= 0.0f) {
                row[x] = 0;
                continue;
            }
            float r, gg, b;
            wood_at(x, y, &r, &gg, &b);

            /* The board's own edge: a bevel lit from the upper left. */
            if (inset < 3.0f) {
                float k = 1.0f;
                if (y < RD_BOARD_Y0 + 4 || x < BX0 + 4) k = 1.16f;
                if (y > RD_BOARD_Y1 - 5 || x > BX1 - 5) k = 0.70f;
                r *= k;  gg *= k;  b *= k;
            }
            float cover_board = clampf(inset, 0.0f, 1.0f);

            /* Grooves: the nearest track decides the shading. */
            const float fx = (float)x + 0.5f, fy = (float)y + 0.5f;
            float best = 1e9f, bsig = 0.0f, bsd = 1.0f;
            int   bt = -1;
            float sig[RD_MAX_TRACKS];
            for (int t = 0; t < g->ntracks; t++) {
                sig[t] = 1e9f;
                if (fx < bx0[t] || fx > bx1[t] || fy < by0[t] || fy > by1[t]) continue;
                float sd = rd_track_spine_dist(&g->tr[t], fx, fy);
                sig[t] = sd - g->tr[t].rad;
                float d = fabsf(sig[t]);
                if (d < best) { best = d; bsig = sig[t]; bt = t; bsd = sd; }
            }

            if (bt >= 0 && best < G + 1.0f) {
                const rd_track_t *tr = &g->tr[bt];
                float hl = tr->len * 0.5f;
                float yc = clampf(fy, tr->cy - hl, tr->cy + hl);
                float rx = (fx - tr->cx) / (bsd > 0.01f ? bsd : 1.0f);
                float ry = (fy - yc) / (bsd > 0.01f ? bsd : 1.0f);
                float v  = clampf(bsig / G, -1.0f, 1.0f);
                float nz = sqrtf(1.0f - v * v);
                float dot = -v * rx * LX - v * ry * LY + nz * LZ;
                float lum = 0.50f + 0.62f * clampf(dot, 0.0f, 1.0f);
                uint32_t tc = COLORS[bt];
                float fr = (122.0f * 0.88f + CR(tc) * 0.12f) * lum;
                float fg = ( 80.0f * 0.88f + CG(tc) * 0.12f) * lum;
                float fb2 = (44.0f * 0.88f + CB(tc) * 0.12f) * lum;
                float a = clampf(G + 0.5f - best, 0.0f, 1.0f);
                r  = r  * (1 - a) + fr  * a;
                gg = gg * (1 - a) + fg  * a;
                b  = b  * (1 - a) + fb2 * a;
            } else {
                /* The colour stripe on the inside of each groove, except
                 * where it would run into another track. */
                for (int t = 0; t < g->ntracks; t++) {
                    float s = -sig[t];
                    if (s < I0 - 1.0f || s > I1 + 1.0f) continue;
                    bool clear = true;
                    for (int o = 0; o < g->ntracks; o++) {
                        if (o != t && fabsf(sig[o]) < I1 + 2.0f) { clear = false; break; }
                    }
                    if (!clear) continue;
                    float a = clampf(s - (I0 - 0.5f), 0, 1) * clampf((I1 + 0.5f) - s, 0, 1) * 0.85f;
                    uint32_t tc = COLORS[t];
                    r  = r  * (1 - a) + CR(tc) * a;
                    gg = gg * (1 - a) + CG(tc) * a;
                    b  = b  * (1 - a) + CB(tc) * a;
                }
            }
            row[x] = rgb565f(r * cover_board, gg * cover_board, b * cover_board);
        }
    }

    /* The sockets, a shade darker, and a brass ring round every crossing:
     * the pearls go there. Painted over the grooves, slot by slot. */
    for (int s = 0; s < g->nslots; s++) {
        bool cross = g->owner2[s] >= 0;
        float ro = cross ? R + 3.0f : R + 0.5f;
        int x0 = (int)(g->sx[s] - ro - 2), x1 = (int)(g->sx[s] + ro + 2);
        int y0 = (int)(g->sy[s] - ro - 2), y1 = (int)(g->sy[s] + ro + 2);
        for (int y = y0; y <= y1; y++) {
            if (y < 0 || y >= RD_ART_H) continue;
            for (int x = x0; x <= x1; x++) {
                if (x < 0 || x >= RD_ART_W) continue;
                float dx = (float)x + 0.5f - g->sx[s], dy = (float)y + 0.5f - g->sy[s];
                float d = sqrtf(dx * dx + dy * dy);
                uint16_t c = fb[(size_t)y * RD_ART_W + x];
                float r = (float)((c >> 11) << 3), gg = (float)(((c >> 5) & 63) << 2),
                      b = (float)((c & 31) << 3);
                if (d < R + 0.5f) {
                    float k = 1.0f - 0.16f * clampf(R + 0.5f - d, 0, 1) * (1.0f - 0.5f * d / R);
                    r *= k;  gg *= k;  b *= k;
                }
                if (cross && d > R - 1.0f && d < R + 3.5f) {
                    /* Brass, lit on the side facing the light. */
                    float a = clampf(d - (R - 1.0f), 0, 1) * clampf(R + 3.5f - d, 0, 1);
                    float lit = 0.75f + 0.45f * clampf(-(dx * LX + dy * LY) / (d + 0.01f), -1, 1);
                    r  = r  * (1 - a) + 214.0f * lit * a;
                    gg = gg * (1 - a) + 172.0f * lit * a;
                    b  = b  * (1 - a) +  72.0f * lit * a;
                }
                fb[(size_t)y * RD_ART_W + x] = rgb565f(r, gg, b);
            }
        }
    }

    /* The knobs: a turned wooden dome with the wheel's colour inlaid. */
    for (int t = 0; t < g->ntracks; t++) {
        if (!g->hub[t]) continue;
        const rd_track_t *tr = &g->tr[t];
        float RK = tr->rad - G - 12.0f;
        if (RK > 20.0f) RK = 20.0f;
        if (RK < 9.0f) continue;
        const float RI = RK * 0.58f;
        uint32_t tc = COLORS[t];
        int x0 = (int)(tr->cx - RK - 4), x1 = (int)(tr->cx + RK + 5);
        int y0 = (int)(tr->cy - RK - 4), y1 = (int)(tr->cy + RK + 5);
        for (int y = y0; y <= y1; y++) {
            for (int x = x0; x <= x1; x++) {
                if (x < 0 || x >= RD_ART_W || y < 0 || y >= RD_ART_H) continue;
                float dx = (float)x + 0.5f - tr->cx, dy = (float)y + 0.5f - tr->cy;
                float d = sqrtf(dx * dx + dy * dy);
                uint16_t c = fb[(size_t)y * RD_ART_W + x];
                float r = (float)((c >> 11) << 3), gg = (float)(((c >> 5) & 63) << 2),
                      b = (float)((c & 31) << 3);
                /* Its shadow, down and to the right. */
                float sx = dx - 2.0f, sy = dy - 2.5f;
                float sd = sqrtf(sx * sx + sy * sy);
                float sa = 0.35f * clampf((RK + 2.0f - sd) / 3.0f, 0, 1);
                r *= 1 - sa;  gg *= 1 - sa;  b *= 1 - sa;
                if (d < RK + 0.5f) {
                    float a  = clampf(RK + 0.5f - d, 0, 1);
                    float q  = clampf(d / RK, 0, 1);
                    float nz = sqrtf(1.0f - q * q * 0.85f);
                    float nx = dx / RK, ny = dy / RK;
                    float lum = 0.50f + 0.62f * clampf(nx * LX + ny * LY + nz * LZ, 0, 1);
                    float kr = 224.0f * lum, kg = 170.0f * lum, kb = 110.0f * lum;
                    if (d < RI + 0.5f) {
                        float ai = clampf(RI + 0.5f - d, 0, 1);
                        float qi = d / RI;
                        float nzi = sqrtf(clampf(1.0f - qi * qi, 0, 1));
                        float dot = (dx / RI) * LX + (dy / RI) * LY + nzi * LZ;
                        float li = 0.35f + 0.8f * clampf(dot, 0, 1);
                        float spec = dot > 0.93f ? (dot - 0.93f) / 0.07f : 0.0f;
                        float ir = CR(tc) * li + 255.0f * spec * 0.8f;
                        float ig = CG(tc) * li + 255.0f * spec * 0.8f;
                        float ib = CB(tc) * li + 255.0f * spec * 0.8f;
                        kr = kr * (1 - ai) + ir * ai;
                        kg = kg * (1 - ai) + ig * ai;
                        kb = kb * (1 - ai) + ib * ai;
                    }
                    r  = r  * (1 - a) + kr * a;
                    gg = gg * (1 - a) + kg * a;
                    b  = b  * (1 - a) + kb * a;
                }
                fb[(size_t)y * RD_ART_W + x] = rgb565f(r, gg, b);
            }
        }
    }
}

/* --------------------------------------------------------------------------
 * Beads
 * -------------------------------------------------------------------------- */

int rd_art_bead_size(int d)
{
    return d + RD_ART_SHADOW + 2;
}

float rd_art_bead_center(int d)
{
    return (float)d * 0.5f + 1.0f;
}

static void put565a8(uint8_t *out, int size, int x, int y, float r, float g, float b, float a)
{
    uint16_t c = rgb565f(r, g, b);
    uint8_t *px = out + ((size_t)y * size + x) * 2;
    px[0] = (uint8_t)(c & 255);
    px[1] = (uint8_t)(c >> 8);
    out[(size_t)size * size * 2 + (size_t)y * size + x] = (uint8_t)clampf(a * 255.0f + 0.5f, 0, 255);
}

void rd_art_bead(uint8_t *out, int d, int color)
{
    const int   size = rd_art_bead_size(d);
    const float c    = rd_art_bead_center(d);
    const float R    = (float)d * 0.5f;
    const uint32_t base = COLORS[color < 0 || color >= RD_NCOLORS ? 0 : color];
    const bool  pearl = (color == RD_PEARL);
    /* Half vector for the highlight, light and eye (0,0,1). */
    float hx = LX, hy = LY, hz = LZ + 1.0f;
    float hn = sqrtf(hx * hx + hy * hy + hz * hz);
    hx /= hn;  hy /= hn;  hz /= hn;

    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float dx = (float)x + 0.5f - c, dy = (float)y + 0.5f - c;
            float dist = sqrtf(dx * dx + dy * dy);
            float ab = clampf(R + 0.5f - dist, 0, 1);

            /* The shadow: the same disc, down-right, soft. */
            float sx = dx - 2.0f, sy = dy - 3.0f;
            float sd = sqrtf(sx * sx + sy * sy);
            float as = 0.45f * clampf((R + 1.0f - sd) / 2.5f, 0, 1);

            float r = 0, g = 0, b = 0;
            if (ab > 0.0f) {
                float q  = clampf(dist / R, 0, 0.999f);
                float nx = dx / R, ny = dy / R;
                float nz = sqrtf(1.0f - q * q);
                float diff = clampf(nx * LX + ny * LY + nz * LZ, 0, 1);
                float nh   = clampf(nx * hx + ny * hy + nz * hz, 0, 1);
                float spec = powf(nh, pearl ? 18.0f : 46.0f) * (pearl ? 0.75f : 1.0f);
                /* A second, soft highlight low on the right: the light
                 * bouncing off the wood back into the bead. */
                float bounce = clampf(-(nx * LX + ny * LY) * 0.8f + nz * 0.2f, 0, 1);
                bounce = bounce * bounce * 0.22f;
                float rim = (1.0f - nz);
                rim = rim * rim * rim;

                float k = (pearl ? 0.58f : 0.30f) + (pearl ? 0.50f : 0.85f) * diff;
                r = CR(base) * (k + bounce);
                g = CG(base) * (k + bounce);
                b = CB(base) * (k + bounce);
                if (pearl) {
                    /* Nacre: pink on one side of the light, green-blue on
                     * the other. */
                    float side = nx * 0.8f - ny * 0.6f;
                    r += 18.0f * side + 10.0f;
                    g -= 4.0f * side;
                    b -= 14.0f * side - 6.0f;
                }
                r = r * (1.0f - 0.35f * rim) + 255.0f * spec;
                g = g * (1.0f - 0.35f * rim) + 255.0f * spec;
                b = b * (1.0f - 0.35f * rim) + 255.0f * spec;
            }
            float a = ab + as * (1.0f - ab);
            if (a > 0.0f) {
                float k = ab / a;           /* the shadow is black */
                r *= k;  g *= k;  b *= k;
            }
            put565a8(out, size, x, y, r, g, b, a);
        }
    }
}

/* --------------------------------------------------------------------------
 * Stars
 * -------------------------------------------------------------------------- */

static bool in_star(float x, float y, float cx, float cy, float ro, float ri)
{
    /* Even-odd test against the ten-cornered polygon, point up. */
    float vx[10], vy[10];
    for (int i = 0; i < 10; i++) {
        float ang = -PI_F / 2.0f + (float)i * PI_F / 5.0f;
        float rr  = (i & 1) ? ri : ro;
        vx[i] = cx + rr * cosf(ang);
        vy[i] = cy + rr * sinf(ang);
    }
    bool in = false;
    for (int i = 0, j = 9; i < 10; j = i++) {
        if (((vy[i] > y) != (vy[j] > y)) &&
            (x < (vx[j] - vx[i]) * (y - vy[i]) / (vy[j] - vy[i]) + vx[i])) {
            in = !in;
        }
    }
    return in;
}

void rd_art_star(uint8_t *out, int size, bool lit)
{
    const float cx = (float)size * 0.5f, cy = (float)size * 0.53f;
    const float ro = (float)size * 0.49f, ri = ro * 0.46f;
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            int outer = 0, inner = 0;
            for (int sy = 0; sy < 4; sy++) {
                for (int sx = 0; sx < 4; sx++) {
                    float px = (float)x + (sx + 0.5f) / 4.0f;
                    float py = (float)y + (sy + 0.5f) / 4.0f;
                    if (in_star(px, py, cx, cy, ro, ri)) {
                        outer++;
                        if (in_star(px, py, cx, cy, ro * 0.80f, ri * 0.80f)) inner++;
                    }
                }
            }
            float a = (float)outer / 16.0f, ki = outer ? (float)inner / (float)outer : 0;
            float t = (float)y / (float)size;
            float r, g, b;
            if (lit) {
                float fr = 255.0f, fg = 226.0f - 70.0f * t, fb = 120.0f - 100.0f * t;
                r = 150.0f * (1 - ki) + fr * ki;
                g =  96.0f * (1 - ki) + fg * ki;
                b =  12.0f * (1 - ki) + fb * ki;
            } else {
                r = 44.0f * (1 - ki) + 74.0f * ki;
                g = 44.0f * (1 - ki) + 74.0f * ki;
                b = 48.0f * (1 - ki) + 80.0f * ki;
            }
            put565a8(out, size, x, y, r, g, b, a);
        }
    }
}
