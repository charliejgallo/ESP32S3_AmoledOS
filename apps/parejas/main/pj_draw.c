/*
 * PAREJAS - the painter and the flip (see pj_draw.h)
 */
#include "pj_draw.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef AOS_SIM
#include "esp_heap_caps.h"
#endif

/* in LVGL, but not in the headers lvgl.h pulls in */
extern void lv_image_cache_drop(const void *src);

#define DEG 0.017453293f

void *pj_alloc(size_t n)
{
#ifndef AOS_SIM
    void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (p) return p;
#endif
    return malloc(n);
}

/* -------------------------------------------------------------------------- */
/* Canvas                                                                      */

bool pj_cv_init(pj_cv_t *c, int w, int h)
{
    memset(c, 0, sizeof *c);
    c->px = pj_alloc((size_t)w * h * 4);
    if (!c->px) return false;
    c->w = w;
    c->h = h;
    c->opa = 1.0f;
    c->c1 = c->c2 = 0xFFFFFF;
    pj_cv_clear(c);
    return true;
}

void pj_cv_free(pj_cv_t *c)
{
    free(c->px);
    c->px = NULL;
}

void pj_cv_clear(pj_cv_t *c)
{
    if (c->px) memset(c->px, 0, (size_t)c->w * c->h * 4);
}

void pj_col(pj_cv_t *c, uint32_t rgb)
{
    c->c1 = c->c2 = rgb;
    c->grad = false;
}

void pj_grad(pj_cv_t *c, uint32_t top, uint32_t bottom, float y0, float y1)
{
    c->c1 = top;
    c->c2 = bottom;
    c->gy0 = y0;
    c->gy1 = y1 > y0 ? y1 : y0 + 1;
    c->grad = true;
}

void pj_opa(pj_cv_t *c, float opa)
{
    c->opa = opa < 0 ? 0 : opa > 1 ? 1 : opa;
}

/* -------------------------------------------------------------------------- */
/* Filling a distance field                                                    */

typedef struct {
    int   kind;
    float a, b, c, d, e, f, g;  /* the shape's numbers, by kind */
    float cs, sn;               /* rotation */
    const float *xy;
    int   n;
    float blur;
} shape_t;

enum { S_CIRCLE, S_RING, S_ELLIPSE, S_RRECT, S_RRECT_LINE, S_LINE, S_ARC, S_POLY, S_HEART, S_CRESCENT };

static inline float mnf(float a, float b) { return a < b ? a : b; }
static inline float mxf(float a, float b) { return a > b ? a : b; }

static inline float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static inline float rrect_sd(float px, float py, float hw, float hh, float r)
{
    float qx = fabsf(px) - (hw - r), qy = fabsf(py) - (hh - r);
    float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
    float in = qx > qy ? qx : qy;
    return sqrtf(ox * ox + oy * oy) + (in < 0 ? in : 0) - r;
}

static float poly_sd(const float *v, int n, float px, float py)
{
    float dx = px - v[0], dy = py - v[1];
    float d = dx * dx + dy * dy;
    float s = 1.0f;
    for (int i = 0, j = n - 1; i < n; j = i, i++) {
        float ex = v[j * 2] - v[i * 2], ey = v[j * 2 + 1] - v[i * 2 + 1];
        float wx = px - v[i * 2], wy = py - v[i * 2 + 1];
        float ee = ex * ex + ey * ey;
        float t = ee > 0 ? clampf((wx * ex + wy * ey) / ee, 0, 1) : 0;
        float bx = wx - ex * t, by = wy - ey * t;
        float bb = bx * bx + by * by;
        if (bb < d) d = bb;
        bool c1 = py >= v[i * 2 + 1], c2 = py < v[j * 2 + 1], c3 = ex * wy > ey * wx;
        if ((c1 && c2 && c3) || (!c1 && !c2 && !c3)) s = -s;
    }
    return s * sqrtf(d);
}

static float shape_sd(const shape_t *s, float x, float y)
{
    switch (s->kind) {
    case S_CIRCLE: {
        float dx = x - s->a, dy = y - s->b;
        return sqrtf(dx * dx + dy * dy) - s->c;
    }
    case S_RING: {
        float dx = x - s->a, dy = y - s->b;
        return fabsf(sqrtf(dx * dx + dy * dy) - s->c) - s->d * 0.5f;
    }
    case S_ELLIPSE: {
        float dx = x - s->a, dy = y - s->b;
        float lx = dx * s->cs + dy * s->sn, ly = -dx * s->sn + dy * s->cs;
        float rx = s->c, ry = s->d;
        float k0 = sqrtf((lx / rx) * (lx / rx) + (ly / ry) * (ly / ry));
        float k1 = sqrtf((lx / (rx * rx)) * (lx / (rx * rx)) + (ly / (ry * ry)) * (ly / (ry * ry)));
        return k1 > 0 ? k0 * (k0 - 1.0f) / k1 : -(rx < ry ? rx : ry);
    }
    case S_RRECT:
    case S_RRECT_LINE: {
        float dx = x - s->a, dy = y - s->b;
        float lx = dx * s->cs + dy * s->sn, ly = -dx * s->sn + dy * s->cs;
        float d = rrect_sd(lx, ly, s->c * 0.5f, s->d * 0.5f, s->e);
        return s->kind == S_RRECT ? d : fabsf(d + s->f * 0.5f) - s->f * 0.5f;
    }
    case S_LINE: {
        float pax = x - s->a, pay = y - s->b;
        float bax = s->c - s->a, bay = s->d - s->b;
        float bb = bax * bax + bay * bay;
        float h = bb > 0 ? clampf((pax * bax + pay * bay) / bb, 0, 1) : 0;
        float qx = pax - bax * h, qy = pay - bay * h;
        return sqrtf(qx * qx + qy * qy) - s->e * 0.5f;
    }
    case S_ARC: {
        float dx = x - s->a, dy = y - s->b;
        float ang = atan2f(dy, dx) / DEG;
        float a0 = s->e, a1 = s->f;
        while (ang < a0) ang += 360.0f;
        while (ang >= a0 + 360.0f) ang -= 360.0f;
        if (ang <= a1) return fabsf(sqrtf(dx * dx + dy * dy) - s->c) - s->d * 0.5f;
        float e0x = s->a + s->c * cosf(a0 * DEG), e0y = s->b + s->c * sinf(a0 * DEG);
        float e1x = s->a + s->c * cosf(a1 * DEG), e1y = s->b + s->c * sinf(a1 * DEG);
        float d0 = sqrtf((x - e0x) * (x - e0x) + (y - e0y) * (y - e0y));
        float d1 = sqrtf((x - e1x) * (x - e1x) + (y - e1y) * (y - e1y));
        return (d0 < d1 ? d0 : d1) - s->d * 0.5f;
    }
    case S_POLY:
        return poly_sd(s->xy, s->n, x, y);
    case S_HEART: {
        /* Inigo Quilez's heart, tip down: 1 unit tall */
        float S = s->c;
        float px = fabsf(x - s->a) / S, py = (s->b - y) / S + 0.55f;
        float d;
        if (py + px > 1.0f) {
            float ax = px - 0.25f, ay = py - 0.75f;
            d = sqrtf(ax * ax + ay * ay) - 0.35355339f;
        } else {
            float ax = px, ay = py - 1.0f;
            float m = 0.5f * (px + py > 0 ? px + py : 0);
            float bx = px - m, by = py - m;
            float d1 = ax * ax + ay * ay, d2 = bx * bx + by * by;
            d = sqrtf(d1 < d2 ? d1 : d2) * (px - py > 0 ? 1.0f : -1.0f);
        }
        return d * S;
    }
    case S_CRESCENT: {
        float dx = x - s->a, dy = y - s->b;
        float d1 = sqrtf(dx * dx + dy * dy) - s->c;
        float ex = x - (s->a + s->d), ey = y - (s->b + s->e);
        float d2 = sqrtf(ex * ex + ey * ey) - s->f;
        return d1 > -d2 ? d1 : -d2;
    }
    }
    return 1e9f;
}

static inline uint32_t brush_at(const pj_cv_t *c, float y)
{
    if (!c->grad) return c->c1;
    float t = clampf((y - c->gy0) / (c->gy1 - c->gy0), 0, 1);
    int k = (int)(t * 256.0f);
    uint32_t a = c->c1, b = c->c2;
    int r = (int)((a >> 16) & 255) + ((((int)((b >> 16) & 255) - (int)((a >> 16) & 255)) * k) >> 8);
    int g = (int)((a >> 8) & 255) + ((((int)((b >> 8) & 255) - (int)((a >> 8) & 255)) * k) >> 8);
    int bl = (int)(a & 255) + ((((int)(b & 255) - (int)(a & 255)) * k) >> 8);
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)bl;
}

static inline void blend(pj_cv_t *c, uint8_t *p, uint32_t rgb, int a)
{
    if (a <= 0) return;
    int r = (rgb >> 16) & 255, g = (rgb >> 8) & 255, b = rgb & 255;
    if (c->inside) {
        if (!p[3]) return;
        p[0] = (uint8_t)(p[0] + (((r - p[0]) * a + 127) / 255));
        p[1] = (uint8_t)(p[1] + (((g - p[1]) * a + 127) / 255));
        p[2] = (uint8_t)(p[2] + (((b - p[2]) * a + 127) / 255));
        return;
    }
    int da = p[3];
    int oa = a + da * (255 - a) / 255;
    if (oa <= 0) return;
    int wd = da * (255 - a) / 255;
    p[0] = (uint8_t)((r * a + p[0] * wd) / oa);
    p[1] = (uint8_t)((g * a + p[1] * wd) / oa);
    p[2] = (uint8_t)((b * a + p[2] * wd) / oa);
    p[3] = (uint8_t)oa;
}

static void fill(pj_cv_t *c, const shape_t *s, float x0, float y0, float x1, float y1)
{
    if (!c->px || c->opa <= 0) return;
    int ix0 = (int)floorf(x0) - 1, iy0 = (int)floorf(y0) - 1;
    int ix1 = (int)ceilf(x1) + 1, iy1 = (int)ceilf(y1) + 1;
    if (ix0 < 0) ix0 = 0;
    if (iy0 < 0) iy0 = 0;
    if (ix1 > c->w) ix1 = c->w;
    if (iy1 > c->h) iy1 = c->h;
    float opa = c->opa * 255.0f;
    for (int y = iy0; y < iy1; y++) {
        float fy = (float)y + 0.5f;
        uint32_t rgb = brush_at(c, fy);
        uint8_t *row = c->px + ((size_t)y * c->w) * 4;
        for (int x = ix0; x < ix1; x++) {
            float d = shape_sd(s, (float)x + 0.5f, fy);
            float cov;
            if (s->blur > 0) {
                cov = clampf(0.5f - d / s->blur, 0, 1);
                cov = cov * cov * (3 - 2 * cov);
            } else {
                cov = clampf(0.5f - d, 0, 1);
            }
            if (cov <= 0) continue;
            blend(c, row + x * 4, rgb, (int)(cov * opa + 0.5f));
        }
    }
}

static void rot_of(shape_t *s, float rot)
{
    s->cs = cosf(rot * DEG);
    s->sn = sinf(rot * DEG);
}

void pj_circle(pj_cv_t *c, float cx, float cy, float r)
{
    shape_t s = { .kind = S_CIRCLE, .a = cx, .b = cy, .c = r };
    fill(c, &s, cx - r, cy - r, cx + r, cy + r);
}

void pj_ring(pj_cv_t *c, float cx, float cy, float r, float width)
{
    shape_t s = { .kind = S_RING, .a = cx, .b = cy, .c = r, .d = width };
    float o = r + width;
    fill(c, &s, cx - o, cy - o, cx + o, cy + o);
}

void pj_ellipse(pj_cv_t *c, float cx, float cy, float rx, float ry, float rot)
{
    shape_t s = { .kind = S_ELLIPSE, .a = cx, .b = cy, .c = rx, .d = ry };
    rot_of(&s, rot);
    float o = rx > ry ? rx : ry;
    fill(c, &s, cx - o, cy - o, cx + o, cy + o);
}

void pj_rrect(pj_cv_t *c, float cx, float cy, float w, float h, float r, float rot)
{
    float m = (w < h ? w : h) * 0.5f;
    shape_t s = { .kind = S_RRECT, .a = cx, .b = cy, .c = w, .d = h, .e = r > m ? m : r };
    rot_of(&s, rot);
    float o = rot != 0 ? sqrtf(w * w + h * h) * 0.5f : 0;
    if (rot != 0) fill(c, &s, cx - o, cy - o, cx + o, cy + o);
    else fill(c, &s, cx - w * 0.5f, cy - h * 0.5f, cx + w * 0.5f, cy + h * 0.5f);
}

void pj_rrect_line(pj_cv_t *c, float cx, float cy, float w, float h, float r, float width)
{
    float m = (w < h ? w : h) * 0.5f;
    shape_t s = { .kind = S_RRECT_LINE, .a = cx, .b = cy, .c = w, .d = h,
                  .e = r > m ? m : r, .f = width };
    rot_of(&s, 0);
    fill(c, &s, cx - w * 0.5f, cy - h * 0.5f, cx + w * 0.5f, cy + h * 0.5f);
}

void pj_line(pj_cv_t *c, float x1, float y1, float x2, float y2, float width)
{
    shape_t s = { .kind = S_LINE, .a = x1, .b = y1, .c = x2, .d = y2, .e = width };
    float o = width * 0.5f;
    fill(c, &s, mnf(x1, x2) - o, mnf(y1, y2) - o, mxf(x1, x2) + o, mxf(y1, y2) + o);
}

void pj_arc(pj_cv_t *c, float cx, float cy, float r, float width, float a0, float a1)
{
    while (a1 < a0) a1 += 360.0f;
    shape_t s = { .kind = S_ARC, .a = cx, .b = cy, .c = r, .d = width, .e = a0, .f = a1 };
    float o = r + width;
    fill(c, &s, cx - o, cy - o, cx + o, cy + o);
}

void pj_poly(pj_cv_t *c, const float *xy, int n)
{
    if (n < 3) return;
    float x0 = xy[0], y0 = xy[1], x1 = xy[0], y1 = xy[1];
    for (int i = 1; i < n; i++) {
        x0 = mnf(x0, xy[i * 2]);
        x1 = mxf(x1, xy[i * 2]);
        y0 = mnf(y0, xy[i * 2 + 1]);
        y1 = mxf(y1, xy[i * 2 + 1]);
    }
    shape_t s = { .kind = S_POLY, .xy = xy, .n = n };
    fill(c, &s, x0, y0, x1, y1);
}

void pj_tri(pj_cv_t *c, float x1, float y1, float x2, float y2, float x3, float y3)
{
    float v[6] = { x1, y1, x2, y2, x3, y3 };
    pj_poly(c, v, 3);
}

void pj_star(pj_cv_t *c, float cx, float cy, float ro, float ri, int points, float rot)
{
    float v[2 * 2 * 12];
    if (points > 12) points = 12;
    int n = points * 2;
    for (int i = 0; i < n; i++) {
        float a = (rot - 90.0f + 180.0f * (float)i / (float)points) * DEG;
        float r = (i & 1) ? ri : ro;
        v[i * 2] = cx + r * cosf(a);
        v[i * 2 + 1] = cy + r * sinf(a);
    }
    pj_poly(c, v, n);
}

void pj_heart(pj_cv_t *c, float cx, float cy, float size)
{
    shape_t s = { .kind = S_HEART, .a = cx, .b = cy, .c = size };
    float o = size * 0.7f;
    fill(c, &s, cx - o, cy - size * 0.6f, cx + o, cy + size * 0.6f);
}

void pj_crescent(pj_cv_t *c, float cx, float cy, float r, float ox, float oy, float r2)
{
    shape_t s = { .kind = S_CRESCENT, .a = cx, .b = cy, .c = r, .d = ox, .e = oy, .f = r2 };
    fill(c, &s, cx - r, cy - r, cx + r, cy + r);
}

void pj_soft_rrect(pj_cv_t *c, float cx, float cy, float w, float h, float r, float blur)
{
    float m = (w < h ? w : h) * 0.5f;
    shape_t s = { .kind = S_RRECT, .a = cx, .b = cy, .c = w, .d = h, .e = r > m ? m : r, .blur = blur };
    rot_of(&s, 0);
    fill(c, &s, cx - w * 0.5f - blur, cy - h * 0.5f - blur, cx + w * 0.5f + blur, cy + h * 0.5f + blur);
}

/* -------------------------------------------------------------------------- */
/* Images                                                                      */

bool pj_img_alloc(pj_img_t *im, int w, int h)
{
    memset(im, 0, sizeof *im);
    size_t bytes = (size_t)w * h * 3;
    im->data = pj_alloc(bytes);
    if (!im->data) return false;
    memset(im->data, 0, bytes);
    im->w = w;
    im->h = h;
    im->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    im->dsc.header.cf = LV_COLOR_FORMAT_RGB565A8;
    im->dsc.header.w = (uint32_t)w;
    im->dsc.header.h = (uint32_t)h;
    im->dsc.header.stride = (uint32_t)(w * 2);
    im->dsc.data = im->data;
    im->dsc.data_size = (uint32_t)bytes;
    return true;
}

bool pj_img565_alloc(pj_img_t *im, int w, int h)
{
    memset(im, 0, sizeof *im);
    size_t bytes = (size_t)w * h * 2;
    im->data = pj_alloc(bytes);
    if (!im->data) return false;
    memset(im->data, 0, bytes);
    im->w = w;
    im->h = h;
    im->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    im->dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    im->dsc.header.w = (uint32_t)w;
    im->dsc.header.h = (uint32_t)h;
    im->dsc.header.stride = (uint32_t)(w * 2);
    im->dsc.data = im->data;
    im->dsc.data_size = (uint32_t)bytes;
    return true;
}

void pj_img_free(pj_img_t *im)
{
    if (im->data) {
        lv_image_cache_drop(&im->dsc);
        free(im->data);
    }
    memset(im, 0, sizeof *im);
}

void pj_img_touch(pj_img_t *im)
{
    if (im->data) lv_image_cache_drop(&im->dsc);
}

static inline uint16_t rgb565(int r, int g, int b)
{
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

void pj_img_from_cv(pj_img_t *im, const pj_cv_t *c)
{
    if (!im->data || c->w != im->w || c->h != im->h) return;
    int n = im->w * im->h;
    uint16_t *col = (uint16_t *)im->data;
    uint8_t *alpha = im->data + (size_t)n * 2;
    const uint8_t *p = c->px;
    for (int i = 0; i < n; i++, p += 4) {
        col[i] = rgb565(p[0], p[1], p[2]);
        alpha[i] = p[3];
    }
    pj_img_touch(im);
}

/* -------------------------------------------------------------------------- */
/* The flip                                                                    */

static inline uint16_t shade565(uint16_t c, int k)
{
    if (k >= 256) return c;
    int r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
    return (uint16_t)(((r * k >> 8) << 11) | ((g * k >> 8) << 5) | (b * k >> 8));
}

/*
 * The card is a plane of cw x ch turned 'theta' around its vertical axis and
 * seen from a camera D away. For each column of the slot we solve which
 * column u of the card lands there, how tall it looks at that depth, and
 * copy it; past the quarter turn the back of the plane shows, mirrored.
 * Top and bottom edges get their fractional coverage so the card does not
 * shimmer while its height changes.
 */
void pj_warp(pj_img_t *dst, const pj_img_t *a, const pj_img_t *b, float theta, float scale)
{
    if (!dst->data || !a->data || !b->data) return;
    int sw = dst->w, sh = dst->h;
    int cw = a->w, ch = a->h;
    uint16_t *dcol = (uint16_t *)dst->data;
    uint8_t *dal = dst->data + (size_t)sw * sh * 2;
    memset(dal, 0, (size_t)sw * sh);

    float cs = cosf(theta), sn = sinf(theta);
    bool back = cs < 0;
    const pj_img_t *src = back ? b : a;
    const uint16_t *scol = (const uint16_t *)src->data;
    const uint8_t *sal = src->data + (size_t)cw * ch * 2;
    float hw = cw * 0.5f, hh = ch * 0.5f;
    float D = cw * 3.0f;
    int shade = 180 + (int)(76.0f * fabsf(cs));

    for (int dx = 0; dx < sw; dx++) {
        float xp = ((float)dx + 0.5f - sw * 0.5f) / scale;
        float den = D * cs - xp * sn;
        if (fabsf(den) < 1e-4f) continue;
        float u = xp * D / den;
        if (u < -hw || u >= hw) continue;
        float f = D / (D + u * sn) * scale;
        if (f <= 0) continue;
        int sx = (int)(u + hw);
        if (sx < 0) sx = 0;
        if (sx >= cw) sx = cw - 1;
        if (back) sx = cw - 1 - sx;
        float top = sh * 0.5f - hh * f, bot = sh * 0.5f + hh * f;
        int y0 = (int)floorf(top), y1 = (int)ceilf(bot);
        if (y0 < 0) y0 = 0;
        if (y1 > sh) y1 = sh;
        float inv = 1.0f / f;
        for (int dy = y0; dy < y1; dy++) {
            float v = ((float)dy + 0.5f - sh * 0.5f) * inv + hh;
            int sy = (int)v;
            if (sy < 0) sy = 0;
            if (sy >= ch) sy = ch - 1;
            int k = sy * cw + sx;
            int al = sal[k];
            if (!al) continue;
            float cov = 1.0f;
            if (dy < top) cov = (float)(dy + 1) - top;
            if (dy + 1 > bot) cov -= (float)(dy + 1) - bot;
            if (cov < 1.0f) al = (int)(al * (cov < 0 ? 0 : cov));
            int o = dy * sw + dx;
            dcol[o] = shade565(scol[k], shade);
            dal[o] = (uint8_t)al;
        }
    }
    pj_img_touch(dst);
}
