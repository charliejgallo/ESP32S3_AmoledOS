/*
 * Respirar - the flower. See rs_flower.h for the idea.
 *
 * Per quadrant pixel the tables keep two things: s, the pixel's distance from
 * the centre divided by the flower's outline at that angle (so a pixel is
 * inside the flower of radius R exactly when s < R), and a colour index made
 * of the distance and the angle. What a pixel shows is lut[colour][alpha],
 * and alpha depends only on R - s: full inside, a short ramp at the edge, a
 * soft glow just outside, black beyond. Pixels whose s is far from both the
 * old and the new radius cannot change, and those are almost all of them.
 *
 * Memory, all from PSRAM (rf_ps_calloc): s 45 KB, colour 22 KB, the
 * colour table 16 KB. The caller's canvas is another 176 KB.
 */
#include "rs_flower.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

#define Q          RF_HALF                       /* quadrant side            */
#define NALPHA     32
#define NDBIN      32
#define NGBIN      8
#define AA         20                            /* edge ramp, 1.25 px       */
#define HW         (RF_HALO_PX * RF_SUB)         /* glow width               */
#define PETAL_A    0.20f                         /* notch depth, of R        */
#define FMIN       (1.0f - PETAL_A)
#define BAND_ROWS  ((Q + RF_BANDS - 1) / RF_BANDS)
#define JOIN_PX    16                            /* left+right become one    */

struct rf_s {
    uint16_t *fb;
    uint16_t *s;                                 /* Q*Q, 1/16 px             */
    uint8_t  *ci;                                /* Q*Q                      */
    uint16_t *lut;                               /* 256 * NALPHA             */
    uint8_t   alpha[AA + HW + 1];                /* by R - s + HW            */
    int32_t   r;
    uint32_t  last_px;
};

/* The palette along the distance from the centre, 0..1 of the largest
 * radius: deep teal in the heart, lighter towards the rim, lavender at the
 * very edge. Calm, and dark where the count is written. */
static const struct { float p; uint8_t r, g, b; } STOPS[] = {
    { 0.00f, 0x0A, 0x34, 0x40 },
    { 0.35f, 0x13, 0x6A, 0x72 },
    { 0.65f, 0x2E, 0xA8, 0xA0 },
    { 0.86f, 0x79, 0xD2, 0xC2 },
    { 1.00f, 0xAE, 0xA2, 0xEC },
};

static void palette(float p, float *r, float *g, float *b)
{
    const int n = (int)(sizeof STOPS / sizeof STOPS[0]);
    if (p <= 0.0f) { *r = STOPS[0].r; *g = STOPS[0].g; *b = STOPS[0].b; return; }
    for (int i = 1; i < n; i++) {
        if (p <= STOPS[i].p) {
            float u = (p - STOPS[i - 1].p) / (STOPS[i].p - STOPS[i - 1].p);
            *r = STOPS[i - 1].r + u * (STOPS[i].r - STOPS[i - 1].r);
            *g = STOPS[i - 1].g + u * (STOPS[i].g - STOPS[i - 1].g);
            *b = STOPS[i - 1].b + u * (STOPS[i].b - STOPS[i - 1].b);
            return;
        }
    }
    *r = STOPS[n - 1].r; *g = STOPS[n - 1].g; *b = STOPS[n - 1].b;
}

static uint16_t rgb565(float r, float g, float b)
{
    int ri = (int)(r + 0.5f), gi = (int)(g + 0.5f), bi = (int)(b + 0.5f);
    if (ri > 255) ri = 255;
    if (gi > 255) gi = 255;
    if (bi > 255) bi = 255;
    return (uint16_t)(((ri >> 3) << 11) | ((gi >> 2) << 5) | (bi >> 3));
}

static const uint8_t BAYER[4][4] = {
    {  0,  8,  2, 10 },
    { 12,  4, 14,  6 },
    {  3, 11,  1,  9 },
    { 15,  7, 13,  5 },
};

static void build_tables(rf_t *f)
{
    /* the outline: f(theta) = 1 - A + A * sqrt|sin 3 theta|, six petals with
     * a tip straight up and sharp notches between them */
    for (int qy = 0; qy < Q; qy++) {
        float dy = (float)qy + 0.5f;
        for (int qx = 0; qx < Q; qx++) {
            float dx = (float)qx + 0.5f;
            float d  = sqrtf(dx * dx + dy * dy);
            float th = atan2f(dy, dx);
            float g  = sqrtf(fabsf(sinf(3.0f * th)));
            float fo = (1.0f - PETAL_A) + PETAL_A * g;
            float s  = d / fo * (float)RF_SUB;
            f->s[qy * Q + qx] = (uint16_t)(s > 65535.0f ? 65535.0f : s);

            /* the colour bins are dithered (a 4x4 Bayer threshold picks the
             * bin below or above), or the gradient shows its rings */
            float shade = powf(fabsf(sinf(3.0f * th)), 0.6f);
            float tdit  = ((float)BAYER[qy & 3][qx & 3] + 0.5f) / 16.0f;
            int db = (int)(d * (float)NDBIN / ((float)RF_R_MAX / RF_SUB) + tdit);
            if (db >= NDBIN) db = NDBIN - 1;
            int gb = (int)(shade * (float)(NGBIN - 1) + tdit);
            if (gb >= NGBIN) gb = NGBIN - 1;
            f->ci[qy * Q + qx] = (uint8_t)(db * NGBIN + gb);
        }
    }

    for (int db = 0; db < NDBIN; db++) {
        float r, g, b;
        palette(((float)db + 0.5f) / (float)NDBIN, &r, &g, &b);
        for (int gb = 0; gb < NGBIN; gb++) {
            /* the middle of a petal a little brighter than its sides */
            float shade = 0.74f + 0.26f * ((float)gb / (float)(NGBIN - 1));
            uint16_t *row = f->lut + (db * NGBIN + gb) * NALPHA;
            for (int a = 0; a < NALPHA; a++) {
                float k = shade * (float)a / (float)(NALPHA - 1);
                row[a] = rgb565(r * k, g * k, b * k);
            }
        }
    }

    /* alpha by t = R - s: the glow outside rises as a square to 35 %, the
     * edge ramps from there to full over 1.25 px */
    for (int i = 0; i <= AA + HW; i++) {
        int   t = i - HW;
        float a;
        if (t >= AA) {
            a = 1.0f;
        } else if (t >= 0) {
            a = 0.35f + 0.65f * (float)t / (float)AA;
        } else {
            float u = 1.0f + (float)t / (float)HW;
            a = 0.35f * u * u;
        }
        f->alpha[i] = (uint8_t)(a * (NALPHA - 1) + 0.5f);
    }
}

static inline uint16_t pixel_at(const rf_t *f, int q, int32_t r)
{
    int32_t t = r - (int32_t)f->s[q];
    int a;
    if (t >= AA) {
        a = NALPHA - 1;
    } else if (t <= -HW) {
        a = 0;
    } else {
        a = f->alpha[t + HW];
    }
    return f->lut[f->ci[q] * NALPHA + a];
}

void *rf_ps_calloc(size_t n)
{
#ifdef ESP_PLATFORM
    void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!p) {
        p = malloc(n);
    }
#else
    void *p = malloc(n);
#endif
    if (p) {
        memset(p, 0, n);
    }
    return p;
}

rf_t *rf_create(uint16_t *fb)
{
    rf_t *f = rf_ps_calloc(sizeof *f);
    if (!f) {
        return NULL;
    }
    f->fb  = fb;
    f->s   = rf_ps_calloc((size_t)Q * Q * sizeof(uint16_t));
    f->ci  = rf_ps_calloc((size_t)Q * Q);
    f->lut = rf_ps_calloc((size_t)NDBIN * NGBIN * NALPHA * sizeof(uint16_t));
    if (!f->s || !f->ci || !f->lut) {
        rf_destroy(f);
        return NULL;
    }
    build_tables(f);
    memset(fb, 0, (size_t)RF_BOX * RF_BOX * sizeof(uint16_t));
    f->r = 0;
    return f;
}

void rf_destroy(rf_t *f)
{
    if (!f) {
        return;
    }
    free(f->s);
    free(f->ci);
    free(f->lut);
    free(f);
}

static inline void put4(uint16_t *fb, int qx, int qy, uint16_t v)
{
    const int xl = Q - 1 - qx, xr = Q + qx;
    const int yt = Q - 1 - qy, yb = Q + qy;
    fb[yt * RF_BOX + xl] = v;
    fb[yt * RF_BOX + xr] = v;
    fb[yb * RF_BOX + xl] = v;
    fb[yb * RF_BOX + xr] = v;
}

void rf_full(rf_t *f, int32_t r)
{
    for (int qy = 0; qy < Q; qy++) {
        for (int qx = 0; qx < Q; qx++) {
            put4(f->fb, qx, qy, pixel_at(f, qy * Q + qx, r));
        }
    }
    f->r = r;
    f->last_px = (uint32_t)RF_BOX * RF_BOX;
}

int rf_step(rf_t *f, int32_t r, rf_rect_t *rects)
{
    f->last_px = 0;
    if (r == f->r) {
        return 0;
    }

    /* only pixels with R - s inside (-HW, AA) for either radius can change */
    const int32_t lo = (r < f->r ? r : f->r) - AA;
    const int32_t hi = (r > f->r ? r : f->r) + HW;
    const float   lo_d = (float)lo * FMIN;       /* d below this: s < lo     */

    int16_t bx0[RF_BANDS], bx1[RF_BANDS], by0[RF_BANDS], by1[RF_BANDS];
    for (int b = 0; b < RF_BANDS; b++) {
        bx0[b] = by0[b] = Q;
        bx1[b] = by1[b] = -1;
    }

    for (int qy = 0; qy < Q; qy++) {
        const float dy = ((float)qy + 0.5f) * RF_SUB;
        if (dy >= (float)hi) {
            break;                               /* s >= d >= dy             */
        }
        int x0 = 0;
        if (lo_d > dy) {
            x0 = (int)(sqrtf(lo_d * lo_d - dy * dy) / RF_SUB) - 1;
            if (x0 < 0) x0 = 0;
        }
        int x1 = (int)(sqrtf((float)hi * hi - dy * dy) / RF_SUB) + 1;
        if (x1 > Q - 1) x1 = Q - 1;

        const int band = qy / BAND_ROWS;
        int changed_lo = Q, changed_hi = -1;
        const uint16_t *srow = f->s + qy * Q;
        const uint16_t *top  = f->fb + (Q - 1 - qy) * RF_BOX + Q;   /* right half */

        for (int qx = x0; qx <= x1; qx++) {
            const int32_t sv = srow[qx];
            if (sv <= lo || sv >= hi) {
                continue;
            }
            uint16_t v = pixel_at(f, qy * Q + qx, r);
            if (top[qx] == v) {
                continue;
            }
            put4(f->fb, qx, qy, v);
            if (qx < changed_lo) changed_lo = qx;
            if (qx > changed_hi) changed_hi = qx;
        }
        if (changed_hi >= 0) {
            if (changed_lo < bx0[band]) bx0[band] = (int16_t)changed_lo;
            if (changed_hi > bx1[band]) bx1[band] = (int16_t)changed_hi;
            if (qy < by0[band]) by0[band] = (int16_t)qy;
            if (qy > by1[band]) by1[band] = (int16_t)qy;
        }
    }
    f->r = r;

    /* mirror each band into rectangles: one across the middle when the
     * change reaches the axis, two otherwise; and the band at the centre
     * rows joins its top and bottom halves */
    int n = 0;
    for (int b = 0; b < RF_BANDS; b++) {
        if (bx1[b] < 0) {
            continue;
        }
        int ys[2][2];
        int nys = 0;
        if (by0[b] == 0) {
            ys[0][0] = Q - 1 - by1[b];
            ys[0][1] = Q + by1[b];
            nys = 1;
        } else {
            ys[0][0] = Q - 1 - by1[b];
            ys[0][1] = Q - 1 - by0[b];
            ys[1][0] = Q + by0[b];
            ys[1][1] = Q + by1[b];
            nys = 2;
        }
        for (int k = 0; k < nys; k++) {
            if (bx0[b] <= JOIN_PX) {
                rects[n++] = (rf_rect_t){ (int16_t)(Q - 1 - bx1[b]), (int16_t)ys[k][0],
                                          (int16_t)(Q + bx1[b]), (int16_t)ys[k][1] };
            } else {
                rects[n++] = (rf_rect_t){ (int16_t)(Q - 1 - bx1[b]), (int16_t)ys[k][0],
                                          (int16_t)(Q - 1 - bx0[b]), (int16_t)ys[k][1] };
                rects[n++] = (rf_rect_t){ (int16_t)(Q + bx0[b]), (int16_t)ys[k][0],
                                          (int16_t)(Q + bx1[b]), (int16_t)ys[k][1] };
            }
        }
    }
    for (int i = 0; i < n; i++) {
        f->last_px += (uint32_t)(rects[i].x2 - rects[i].x1 + 1) *
                      (uint32_t)(rects[i].y2 - rects[i].y1 + 1);
    }
    return n;
}

uint32_t rf_last_pixels(const rf_t *f)
{
    return f->last_px;
}

int32_t rf_radius(const rf_t *f)
{
    return f->r;
}
