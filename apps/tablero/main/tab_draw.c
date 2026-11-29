/*
 * TABLERO - the painter (see tab_draw.h)
 */
#include "tab_draw.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef AOS_SIM
#include "esp_heap_caps.h"
#endif

void *tab_alloc(size_t n)
{
#ifndef AOS_SIM
    void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (p) return p;
#endif
    return malloc(n);
}

void tab_free(void *p)
{
    free(p);
}

uint16_t tab_565(uint32_t rgb)
{
    return (uint16_t)(((rgb >> 8) & 0xF800) | ((rgb >> 5) & 0x07E0) | ((rgb >> 3) & 0x001F));
}

bool tab_spr_alloc(tab_spr_t *s, int w, int h)
{
    memset(s, 0, sizeof *s);
    size_t bytes = (size_t)w * h * 3;
    s->data = tab_alloc(bytes);
    if (!s->data) return false;
    memset(s->data, 0, bytes);
    s->w = w;
    s->h = h;
    s->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    s->dsc.header.cf = LV_COLOR_FORMAT_RGB565A8;
    s->dsc.header.w = (uint32_t)w;
    s->dsc.header.h = (uint32_t)h;
    s->dsc.header.stride = (uint32_t)(w * 2);
    s->dsc.data = s->data;
    s->dsc.data_size = (uint32_t)bytes;
    return true;
}

void tab_spr_free(tab_spr_t *s)
{
    if (s->data) tab_free(s->data);
    memset(s, 0, sizeof *s);
}

/* -------------------------------------------------------------------------- */
/* Rectangles                                                                  */

tab_rect_t tab_rect(int x, int y, int w, int h)
{
    tab_rect_t r = { (int16_t)x, (int16_t)y, (int16_t)(x + w), (int16_t)(y + h) };
    return r;
}

bool tab_rect_empty(const tab_rect_t *r)
{
    return r->x1 <= r->x0 || r->y1 <= r->y0;
}

bool tab_rect_clip(tab_rect_t *r, const tab_rect_t *by)
{
    if (r->x0 < by->x0) r->x0 = by->x0;
    if (r->y0 < by->y0) r->y0 = by->y0;
    if (r->x1 > by->x1) r->x1 = by->x1;
    if (r->y1 > by->y1) r->y1 = by->y1;
    return !tab_rect_empty(r);
}

tab_rect_t tab_rect_union(const tab_rect_t *a, const tab_rect_t *b)
{
    if (tab_rect_empty(a)) return *b;
    if (tab_rect_empty(b)) return *a;
    tab_rect_t r = { a->x0 < b->x0 ? a->x0 : b->x0, a->y0 < b->y0 ? a->y0 : b->y0,
                    a->x1 > b->x1 ? a->x1 : b->x1, a->y1 > b->y1 ? a->y1 : b->y1 };
    return r;
}

/* -------------------------------------------------------------------------- */
/* Blends                                                                      */

static inline uint16_t blend(uint16_t d, uint16_t s, uint32_t a)
{
    uint32_t a5 = (a * 32 + 128) >> 8;
    if (a5 == 0) return d;
    if (a5 >= 32) return s;
    uint32_t dd = (d | ((uint32_t)d << 16)) & 0x07E0F81Fu;
    uint32_t ss = (s | ((uint32_t)s << 16)) & 0x07E0F81Fu;
    uint32_t r = ((((ss - dd) * a5) >> 5) + dd) & 0x07E0F81Fu;
    return (uint16_t)(r | (r >> 16));
}

static bool clip_fb(const tab_fb_t *fb, const tab_rect_t *clip, tab_rect_t *r)
{
    tab_rect_t all = { 0, 0, (int16_t)fb->w, (int16_t)fb->h };
    if (!tab_rect_clip(r, &all)) return false;
    if (clip && !tab_rect_clip(r, clip)) return false;
    return true;
}

void tab_copy(tab_fb_t *fb, const uint16_t *src, const tab_rect_t *clip)
{
    tab_rect_t r = *clip;
    if (!clip_fb(fb, NULL, &r)) return;
    size_t n = (size_t)(r.x1 - r.x0) * 2;
    for (int y = r.y0; y < r.y1; y++) {
        memcpy(fb->px + (size_t)y * fb->w + r.x0, src + (size_t)y * fb->w + r.x0, n);
    }
}

void tab_blit(tab_fb_t *fb, const tab_rect_t *clip, const tab_spr_t *s, int x, int y, int opa)
{
    if (!s->data || opa <= 0) return;
    tab_rect_t r = tab_rect(x, y, s->w, s->h);
    if (!clip_fb(fb, clip, &r)) return;
    const uint16_t *sp = tab_spr_px(s);
    const uint8_t *sa = tab_spr_a(s);
    for (int yy = r.y0; yy < r.y1; yy++) {
        uint16_t *d = fb->px + (size_t)yy * fb->w;
        int row = (yy - y) * s->w - x;
        for (int xx = r.x0; xx < r.x1; xx++) {
            uint32_t a = sa[row + xx];
            if (!a) continue;
            if (opa < 255) a = a * (uint32_t)opa / 255;
            d[xx] = a >= 255 ? sp[row + xx] : blend(d[xx], sp[row + xx], a);
        }
    }
}

void tab_blit_565a8(tab_fb_t *fb, const tab_rect_t *clip, const tab_spr_t *s, int x, int y)
{
    tab_blit(fb, clip, s, x, y, 255);
}

void tab_blit_scaled(tab_fb_t *fb, const tab_rect_t *clip, const tab_spr_t *s, int cx, int cy, float sx, float sy,
                    int opa)
{
    if (!s->data || opa <= 0 || sx <= 0.01f || sy <= 0.01f) return;
    float hw = s->w * 0.5f * sx, hh = s->h * 0.5f * sy;
    tab_rect_t r = { (int16_t)floorf(cx - hw), (int16_t)floorf(cy - hh), (int16_t)ceilf(cx + hw) + 1,
                    (int16_t)ceilf(cy + hh) + 1 };
    if (!clip_fb(fb, clip, &r)) return;
    const uint16_t *sp = tab_spr_px(s);
    const uint8_t *sa = tab_spr_a(s);
    float isx = 1.0f / sx, isy = 1.0f / sy;
    int cols[400];
    int nx = r.x1 - r.x0;
    if (nx > 400) nx = 400;
    for (int i = 0; i < nx; i++) {
        float u = (r.x0 + i + 0.5f - cx) * isx + s->w * 0.5f;
        cols[i] = u < 0 ? -1 : (int)u;
        if (cols[i] >= s->w) cols[i] = -1;
    }
    for (int yy = r.y0; yy < r.y1; yy++) {
        float v = (yy + 0.5f - cy) * isy + s->h * 0.5f;
        if (v < 0) continue;
        int sy_ = (int)v;
        if (sy_ >= s->h) continue;
        uint16_t *d = fb->px + (size_t)yy * fb->w;
        int row = sy_ * s->w;
        for (int i = 0; i < nx; i++) {
            if (cols[i] < 0) continue;
            uint32_t a = sa[row + cols[i]];
            if (!a) continue;
            if (opa < 255) a = a * (uint32_t)opa / 255;
            int xx = r.x0 + i;
            d[xx] = a >= 255 ? sp[row + cols[i]] : blend(d[xx], sp[row + cols[i]], a);
        }
    }
}

void tab_fill(tab_fb_t *fb, const tab_rect_t *clip, const tab_rect_t *rr, uint32_t rgb, int opa)
{
    tab_rect_t r = *rr;
    if (!clip_fb(fb, clip, &r)) return;
    uint16_t c = tab_565(rgb);
    for (int y = r.y0; y < r.y1; y++) {
        uint16_t *d = fb->px + (size_t)y * fb->w;
        for (int x = r.x0; x < r.x1; x++) d[x] = blend(d[x], c, (uint32_t)opa);
    }
}

void tab_dot(tab_fb_t *fb, const tab_rect_t *clip, float cx, float cy, float rad, uint32_t rgb, int opa)
{
    tab_rect_t r = { (int16_t)floorf(cx - rad - 1), (int16_t)floorf(cy - rad - 1), (int16_t)ceilf(cx + rad + 2),
                    (int16_t)ceilf(cy + rad + 2) };
    if (!clip_fb(fb, clip, &r)) return;
    uint16_t c = tab_565(rgb);
    for (int y = r.y0; y < r.y1; y++) {
        uint16_t *d = fb->px + (size_t)y * fb->w;
        float dy = y + 0.5f - cy;
        for (int x = r.x0; x < r.x1; x++) {
            float dx = x + 0.5f - cx;
            float cov = rad - sqrtf(dx * dx + dy * dy) + 0.5f;
            if (cov <= 0) continue;
            if (cov > 1) cov = 1;
            d[x] = blend(d[x], c, (uint32_t)(cov * opa));
        }
    }
}

void tab_ring(tab_fb_t *fb, const tab_rect_t *clip, float cx, float cy, float rad, float width, uint32_t rgb, int opa)
{
    float ro = rad + width * 0.5f, ri = rad - width * 0.5f;
    tab_rect_t r = { (int16_t)floorf(cx - ro - 1), (int16_t)floorf(cy - ro - 1), (int16_t)ceilf(cx + ro + 2),
                    (int16_t)ceilf(cy + ro + 2) };
    if (!clip_fb(fb, clip, &r)) return;
    uint16_t c = tab_565(rgb);
    for (int y = r.y0; y < r.y1; y++) {
        uint16_t *d = fb->px + (size_t)y * fb->w;
        float dy = y + 0.5f - cy;
        for (int x = r.x0; x < r.x1; x++) {
            float dx = x + 0.5f - cx;
            float dist = sqrtf(dx * dx + dy * dy);
            float a = ro - dist + 0.5f, b = dist - ri + 0.5f;
            float cov = a < b ? a : b;
            if (cov <= 0) continue;
            if (cov > 1) cov = 1;
            d[x] = blend(d[x], c, (uint32_t)(cov * opa));
        }
    }
}

/* -------------------------------------------------------------------------- */
/* Painting with floats                                                        */

typedef struct {
    float r, g, b, a;               /* premultiplied */
} px4_t;

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static float minf(float a, float b)
{
    return a < b ? a : b;
}

static void over(px4_t *d, float r, float g, float b, float a)
{
    if (a <= 0) return;
    d->r = r * a + d->r * (1 - a);
    d->g = g * a + d->g * (1 - a);
    d->b = b * a + d->b * (1 - a);
    d->a = a + d->a * (1 - a);
}

static void rgbf(uint32_t c, float *r, float *g, float *b)
{
    *r = ((c >> 16) & 255) / 255.0f;
    *g = ((c >> 8) & 255) / 255.0f;
    *b = (c & 255) / 255.0f;
}

static void to_spr(tab_spr_t *s, const px4_t *p)
{
    uint16_t *sp = tab_spr_px(s);
    uint8_t *sa = tab_spr_a(s);
    for (int i = 0; i < s->w * s->h; i++) {
        float a = p[i].a;
        if (a < 0.002f) {
            sp[i] = 0;
            sa[i] = 0;
            continue;
        }
        float r = clampf(p[i].r / a, 0, 1), g = clampf(p[i].g / a, 0, 1), b = clampf(p[i].b / a, 0, 1);
        uint32_t rgb = ((uint32_t)(r * 255 + 0.5f) << 16) | ((uint32_t)(g * 255 + 0.5f) << 8) | (uint32_t)(b * 255 + 0.5f);
        sp[i] = tab_565(rgb);
        sa[i] = (uint8_t)(clampf(a, 0, 1) * 255 + 0.5f);
    }
}

static bool in_poly(const float *xy, int n, float x, float y)
{
    bool in = false;
    for (int i = 0, j = n - 1; i < n; j = i++) {
        float xi = xy[i * 2], yi = xy[i * 2 + 1], xj = xy[j * 2], yj = xy[j * 2 + 1];
        if ((yi > y) != (yj > y) && x < (xj - xi) * (y - yi) / (yj - yi) + xi) in = !in;
    }
    return in;
}

int tab_piece_margin(int d)
{
    return 3 + d / 10;
}

bool tab_paint_piece(tab_spr_t *s, int d, int look, uint32_t base, uint32_t rim)
{
    int m = tab_piece_margin(d), S = d + 2 * m;
    if (!tab_spr_alloc(s, S, S)) return false;
    px4_t *p = tab_alloc(sizeof(px4_t) * (size_t)S * S);
    if (!p) {
        tab_spr_free(s);
        return false;
    }
    memset(p, 0, sizeof(px4_t) * (size_t)S * S);
    float c = S * 0.5f, R = d * 0.5f;
    float br, bg, bb, rr, rg, rb;
    rgbf(base, &br, &bg, &bb);
    rgbf(rim, &rr, &rg, &rb);
    float lum = 0.3f * br + 0.59f * bg + 0.11f * bb;
    float blur = d * 0.09f + 1.0f;
    /* a crown, in units of R about the centre */
    static const float CROWN[] = { -0.50f, 0.34f, 0.50f, 0.34f, 0.58f, -0.30f, 0.27f, -0.02f,
                                   0.0f,   -0.42f, -0.27f, -0.02f, -0.58f, -0.30f };
    float crown[14];
    for (int i = 0; i < 7; i++) {
        crown[i * 2] = c + CROWN[i * 2] * R * 0.78f;
        crown[i * 2 + 1] = c + (CROWN[i * 2 + 1] * 0.78f + 0.02f) * R;
    }

    for (int y = 0; y < S; y++) {
        for (int x = 0; x < S; x++) {
            px4_t *o = &p[y * S + x];
            float fx = x + 0.5f - c, fy = y + 0.5f - c;
            /* the shadow, soft, down and to the right */
            float sx = fx - d * 0.04f - 0.5f, sy = fy - d * 0.07f - 0.8f;
            float sd = sqrtf(sx * sx + sy * sy);
            float sa = clampf((R + blur - sd) / (2 * blur), 0, 1);
            over(o, 0, 0, 0, sa * sa * (3 - 2 * sa) * 0.55f);

            float dist = sqrtf(fx * fx + fy * fy);
            float cov = clampf(R - dist + 0.5f, 0, 1);
            if (cov <= 0) continue;
            float t = dist / R;
            /* the body: lit from the top left, darker to the rim */
            float k = 1.0f - 0.10f * (fy / R) - 0.05f * (fx / R);
            float r = br * k, g = bg * k, b = bb * k;
            float edge = clampf((t - 0.80f) / 0.20f, 0, 1);
            r = r + (rr - r) * edge;
            g = g + (rg - g) * edge;
            b = b + (rb - b) * edge;
            if (look == TB_LOOK_C4) {
                /* a ring pressed into the face */
                float gr = 1.0f - fabsf(t - 0.66f) / 0.06f;
                if (gr > 0) {
                    float f = 1.0f - 0.32f * gr * (fy < 0 ? 1.0f : 0.4f);
                    r *= f;
                    g *= f;
                    b *= f;
                }
                if (t < 0.62f) {
                    r *= 0.94f;
                    g *= 0.94f;
                    b *= 0.94f;
                }
            } else if (look == TB_LOOK_MAN || look == TB_LOOK_KING) {
                /* two grooves */
                float g1 = 1.0f - fabsf(t - 0.74f) / 0.045f, g2 = 1.0f - fabsf(t - 0.50f) / 0.04f;
                float gr = g1 > 0 ? g1 : g2 > 0 ? g2 * 0.7f : 0;
                if (gr > 0) {
                    float f = 1.0f - (lum > 0.5f ? 0.22f : 0.35f) * gr;
                    float lift = lum > 0.5f ? 0 : 0.10f * gr;
                    r = r * f + lift;
                    g = g * f + lift;
                    b = b * f + lift;
                }
            }
            over(o, clampf(r, 0, 1), clampf(g, 0, 1), clampf(b, 0, 1), cov);

            /* the crown, gold, supersampled */
            if (look == TB_LOOK_KING && t < 0.62f) {
                int hit = 0;
                for (int j = 0; j < 4; j++) {
                    for (int i = 0; i < 4; i++) {
                        float px = x + (i + 0.5f) / 4, py = y + (j + 0.5f) / 4;
                        if (in_poly(crown, 7, px, py)) hit++;
                    }
                }
                /* the dots on the points */
                for (int q = 0; q < 3; q++) {
                    static const int TIP[3] = { 2, 4, 6 };
                    float tx = crown[TIP[q] * 2], ty = crown[TIP[q] * 2 + 1];
                    float dd = sqrtf((x + 0.5f - tx) * (x + 0.5f - tx) + (y + 0.5f - ty) * (y + 0.5f - ty));
                    float cc = clampf(R * 0.11f - dd + 0.5f, 0, 1);
                    if (cc * 16 > hit) hit = (int)(cc * 16);
                }
                if (hit) {
                    float gk = 1.0f - 0.25f * ((fy / R) + 0.3f);
                    over(o, clampf(0.98f * gk, 0, 1), clampf(0.76f * gk, 0, 1), clampf(0.22f * gk, 0, 1), hit / 16.0f);
                }
            }

            /* the shine: a soft ellipse up and to the left */
            float ex = (fx + 0.30f * R) / (0.46f * R), ey = (fy + 0.40f * R) / (0.28f * R);
            float e = 1.0f - (ex * ex + ey * ey);
            if (e > 0) {
                float a = powf(e, 1.6f) * (lum > 0.5f ? 0.55f : 0.42f) * cov;
                over(o, 1, 1, 1, a);
            }
            /* and a rim of light along the bottom right */
            if (t > 0.86f && fx + fy > 0) {
                float a = clampf((t - 0.86f) / 0.1f, 0, 1) * clampf((fx + fy) / (1.2f * R), 0, 1) * 0.18f * cov;
                over(o, 1, 1, 1, a);
            }
        }
    }
    to_spr(s, p);
    tab_free(p);
    return true;
}

/* -------------------------------------------------------------------------- */
/* Boards                                                                      */

static uint32_t hash2(int x, int y)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

static uint16_t mk565(float r, float g, float b)
{
    uint32_t R = (uint32_t)(clampf(r, 0, 1) * 255 + 0.5f), G = (uint32_t)(clampf(g, 0, 1) * 255 + 0.5f),
             B = (uint32_t)(clampf(b, 0, 1) * 255 + 0.5f);
    return tab_565((R << 16) | (G << 8) | B);
}

void tab_paint_felt(uint16_t *px, int w, int h, int ox, int oy, int cell)
{
    float br, bg, bb, lr, lg, lb;
    rgbf(0x1F7D48, &br, &bg, &bb);
    rgbf(0x0E4527, &lr, &lg, &lb);
    int bw = cell * 8, line = cell >= 30 ? 2 : 1;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            float nx = (x - w * 0.5f) / (w * 0.5f), ny = (y - h * 0.5f) / (h * 0.5f);
            float k = 1.0f - 0.16f * (nx * nx + ny * ny) * 0.5f - 0.05f * ny;
            k += ((int)(hash2(x, y) % 9) - 4) * 0.006f;
            float r = br * k, g = bg * k, b = bb * k;
            int cx = x - ox, cy = y - oy;
            bool on = false;
            if (cx >= 0 && cy >= 0 && cx < bw && cy < bw) {
                int mx = cx % cell, my = cy % cell;
                on = mx < line / 2 + (cx < line ? line : 0) || mx >= cell - (line + 1) / 2 ||
                     my < line / 2 + (cy < line ? line : 0) || my >= cell - (line + 1) / 2;
            }
            if (on) {
                r = lr;
                g = lg;
                b = lb;
            }
            px[(size_t)y * w + x] = mk565(r, g, b);
        }
    }
    /* the four points */
    tab_fb_t fb = { px, w, h };
    static const int P[4][2] = { { 2, 2 }, { 6, 2 }, { 2, 6 }, { 6, 6 } };
    for (int i = 0; i < 4; i++) {
        tab_dot(&fb, NULL, ox + P[i][0] * cell, oy + P[i][1] * cell, cell >= 30 ? 3.2f : 1.6f, 0x0E4527, 255);
    }
}

void tab_paint_wood(uint16_t *px, int w, int h, int ox, int oy, int cell, bool flip)
{
    (void)flip;      /* turned half round, a dark square is still dark */
    float lr, lg, lb, dr, dg, db;
    rgbf(0xE8D0A0, &lr, &lg, &lb);
    rgbf(0x7E4A2A, &dr, &dg, &db);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int cx = x - ox, cy = y - oy;
            int col = cx >= 0 ? cx / cell : -1, row = cy >= 0 ? cy / cell : -1;
            if (col < 0 || row < 0 || col > 7 || row > 7) {
                px[(size_t)y * w + x] = tab_565(0x3A2414);
                continue;
            }
            /* screen row 0 is the board's row 7: (row 7 - r) + c even = dark */
            bool darksq = ((7 - row) + col) % 2 == 0;
            uint32_t sq = hash2(col, row);
            float tone = 1.0f + ((int)(sq % 11) - 5) * 0.012f;
            /* the grain: across on the light squares, along on the dark */
            float u = darksq ? (float)x : (float)y, v = darksq ? (float)y : (float)x;
            float wave = sinf(v * 0.045f + (float)(sq % 17)) * 4.0f + sinf(v * 0.13f) * 1.2f;
            float gr = sinf((u + wave) * (darksq ? 0.62f : 0.48f) + (float)(sq % 7));
            float grain = 1.0f + gr * (darksq ? 0.045f : 0.035f) + ((int)(hash2(x, y) % 7) - 3) * 0.006f;
            float r, g, b;
            if (darksq) {
                r = dr;
                g = dg;
                b = db;
            } else {
                r = lr;
                g = lg;
                b = lb;
            }
            float k = tone * grain;
            /* a hair of bevel on each square's edges */
            int mx = cx % cell, my = cy % cell;
            if (mx == 0 || my == 0) k *= 1.06f;
            else if (mx == cell - 1 || my == cell - 1) k *= 0.90f;
            px[(size_t)y * w + x] = mk565(r * k, g * k, b * k);
        }
    }
}

void tab_paint_c4_back(uint16_t *px, int w, int h)
{
    for (int y = 0; y < h; y++) {
        float t = (float)y / (float)h;
        for (int x = 0; x < w; x++) {
            float nx = (x - w * 0.5f) / (w * 0.5f);
            float k = 1.0f - 0.25f * nx * nx;
            float r = (0.05f + 0.02f * (1 - t)) * k, g = (0.08f + 0.03f * (1 - t)) * k, b = (0.17f + 0.06f * (1 - t)) * k;
            k = 1.0f + ((int)(hash2(x, y) % 5) - 2) * 0.01f;
            px[(size_t)y * w + x] = mk565(r * k, g * k, b * k);
        }
    }
}

bool tab_paint_c4_frame(tab_spr_t *s, int w, int h, int ox, int oy, int cell, int border)
{
    if (!tab_spr_alloc(s, w, h)) return false;
    uint16_t *sp = tab_spr_px(s);
    uint8_t *sa = tab_spr_a(s);
    float fx0 = ox - border, fy0 = oy - border, fx1 = ox + 7 * cell + border, fy1 = oy + 6 * cell + border;
    float rad = border + cell * 0.18f;
    float hr = cell * 0.40f;
    float br, bg, bb;
    rgbf(0x2160D8, &br, &bg, &bb);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            size_t i = (size_t)y * w + x;
            float px_ = x + 0.5f, py_ = y + 0.5f;
            /* the rounded outline */
            float qx = px_ < fx0 + rad ? fx0 + rad - px_ : px_ > fx1 - rad ? px_ - (fx1 - rad) : 0;
            float qy = py_ < fy0 + rad ? fy0 + rad - py_ : py_ > fy1 - rad ? py_ - (fy1 - rad) : 0;
            float out;
            if (px_ < fx0 - 1 || px_ > fx1 + 1 || py_ < fy0 - 1 || py_ > fy1 + 1) out = 0;
            else if (qx > 0 && qy > 0) out = clampf(rad - sqrtf(qx * qx + qy * qy) + 0.5f, 0, 1);
            else out = clampf((px_ - fx0 + 0.5f), 0, 1) * clampf((fx1 - px_ + 0.5f), 0, 1) *
                       clampf((py_ - fy0 + 0.5f), 0, 1) * clampf((fy1 - py_ + 0.5f), 0, 1);
            if (out <= 0) {
                sp[i] = 0;
                sa[i] = 0;
                continue;
            }
            /* the nearest hole */
            int col = (int)floorf((px_ - ox) / cell), row = (int)floorf((py_ - oy) / cell);
            if (col < 0) col = 0;
            if (col > 6) col = 6;
            if (row < 0) row = 0;
            if (row > 5) row = 5;
            float hx = px_ - (ox + col * cell + cell * 0.5f), hy = py_ - (oy + row * cell + cell * 0.5f);
            float hd = sqrtf(hx * hx + hy * hy);
            float hole = clampf(hr - hd + 0.5f, 0, 1);
            float a = out * (1 - hole);
            /* the blue: lighter at the top, the holes' edges pressed in
             * (dark at their top, lit at their bottom) */
            float k = 1.08f - 0.22f * ((py_ - fy0) / (fy1 - fy0));
            float bev = hd - hr;
            if (bev >= 0 && bev < 4.0f) {
                float f = 1.0f - bev / 4.0f;
                k *= 1.0f + 0.42f * (hy / (hd + 0.01f)) * f;
            }
            /* the outer edge: a lit lip at the top, darker below */
            float ed = minf(minf(px_ - fx0, fx1 - px_), minf(py_ - fy0, fy1 - py_));
            if (qx > 0 && qy > 0) ed = rad - sqrtf(qx * qx + qy * qy);
            if (ed < 3.0f) {
                /* lit along the top, in shade along the bottom, in between down the sides */
                float ty = (py_ - fy0) / (fy1 - fy0);
                k *= py_ - fy0 < 3.0f ? 1.18f : fy1 - py_ < 3.0f ? 0.80f : 1.12f - 0.30f * ty;
            }
            k += ((int)(hash2(x, y) % 5) - 2) * 0.008f;
            sp[i] = mk565(br * k, bg * k, bb * k);
            sa[i] = (uint8_t)(clampf(a, 0, 1) * 255 + 0.5f);
        }
    }
    return true;
}
