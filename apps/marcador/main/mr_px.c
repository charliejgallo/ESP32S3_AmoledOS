/*
 * Marcador - pixels.
 *
 * Everything on screen is drawn here by the app when a scene opens: no
 * pack, no picture from anywhere. Two kinds of buffer:
 *
 *   mr_img_t  ARGB8888 with straight alpha, the format of an lv_image: a
 *             match, a bean, a flip card's half, a digit of a wheel.
 *   mr_cv_t   RGB565 under an lv_canvas, the size of the root: the felt,
 *             the table, the court, the counter. A second plane (bg) keeps
 *             the bare backdrop, so a piece that lands is written into px
 *             and one that leaves is rubbed out by copying bg back over its
 *             rectangle. Only that rectangle is invalidated.
 *
 * The digits are strokes (centre lines in a unit box) so one drawing is
 * printed on the counter's wheels and painted on the flip cards at any
 * size. They come from the P4OS app this one was ported from.
 */
#include "mr.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

void *mr_alloc(size_t n)
{
    /* 1 KB and up lands in PSRAM by itself; smaller is padded to stay there */
    void *p = malloc(n < 1024 ? 1024 : n);
    if (p) memset(p, 0, n);
    return p;
}

void mr_free(void *p)
{
    free(p);
}

/* --- images ------------------------------------------------------------------- */

bool mr_img_new(mr_img_t *im, int w, int h)
{
    memset(im, 0, sizeof *im);
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    im->px = (uint32_t *)mr_alloc((size_t)w * h * 4);
    if (!im->px) return false;
    im->w = w;
    im->h = h;
    im->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    im->dsc.header.cf = LV_COLOR_FORMAT_ARGB8888;
    im->dsc.header.w = (uint32_t)w;
    im->dsc.header.h = (uint32_t)h;
    im->dsc.header.stride = (uint32_t)w * 4;
    im->dsc.data = (const uint8_t *)im->px;
    im->dsc.data_size = (uint32_t)w * h * 4;
    return true;
}

void mr_img_free(mr_img_t *im)
{
    if (im->px) {
        lv_image_cache_drop(&im->dsc);
        mr_free(im->px);
    }
    memset(im, 0, sizeof *im);
}

void mr_img_clear(mr_img_t *im)
{
    if (!im->px) return;
    memset(im->px, 0, (size_t)im->w * im->h * 4);
    lv_image_cache_drop(&im->dsc);
}

void mr_img_over(mr_img_t *im, int x, int y, uint32_t rgb, float a)
{
    if ((unsigned)x >= (unsigned)im->w || (unsigned)y >= (unsigned)im->h || a <= 0.0f) return;
    if (a > 1.0f) a = 1.0f;
    uint32_t *p = &im->px[y * im->w + x];
    uint32_t d = *p;
    float da = (float)(d >> 24) / 255.0f;
    float oa = a + da * (1.0f - a);
    if (oa <= 0.0f) return;
    float kd = da * (1.0f - a) / oa, ks = a / oa;
    int r = (int)(((rgb >> 16) & 255) * ks + ((d >> 16) & 255) * kd + 0.5f);
    int g = (int)(((rgb >> 8) & 255) * ks + ((d >> 8) & 255) * kd + 0.5f);
    int b = (int)((rgb & 255) * ks + (d & 255) * kd + 0.5f);
    int A = (int)(oa * 255.0f + 0.5f);
    *p = ((uint32_t)A << 24) | ((uint32_t)(r > 255 ? 255 : r) << 16) | ((uint32_t)(g > 255 ? 255 : g) << 8) |
         (uint32_t)(b > 255 ? 255 : b);
}

void mr_img_disc(mr_img_t *im, float cx, float cy, float r, uint32_t rgb, float a)
{
    int x0 = (int)floorf(cx - r - 1), x1 = (int)ceilf(cx + r + 1);
    int y0 = (int)floorf(cy - r - 1), y1 = (int)ceilf(cy + r + 1);
    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            float dx = (float)x + 0.5f - cx, dy = (float)y + 0.5f - cy;
            float c = mr_clampf(r + 0.5f - sqrtf(dx * dx + dy * dy), 0, 1);
            if (c > 0) mr_img_over(im, x, y, rgb, c * a);
        }
    }
}

static float seg_dist(float px, float py, float ax, float ay, float bx, float by)
{
    float vx = bx - ax, vy = by - ay, wx = px - ax, wy = py - ay;
    float l2 = vx * vx + vy * vy;
    float t = l2 > 1e-6f ? (wx * vx + wy * vy) / l2 : 0.0f;
    t = mr_clampf(t, 0.0f, 1.0f);
    float dx = wx - vx * t, dy = wy - vy * t;
    return sqrtf(dx * dx + dy * dy);
}

void mr_img_capsule(mr_img_t *im, float ax, float ay, float bx, float by, float r, uint32_t rgb, float a)
{
    int x0 = (int)floorf(mr_minf(ax, bx) - r - 1), x1 = (int)ceilf(mr_maxf(ax, bx) + r + 1);
    int y0 = (int)floorf(mr_minf(ay, by) - r - 1), y1 = (int)ceilf(mr_maxf(ay, by) + r + 1);
    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            float d = seg_dist((float)x + 0.5f, (float)y + 0.5f, ax, ay, bx, by);
            float c = mr_clampf(r + 0.5f - d, 0, 1);
            if (c > 0) mr_img_over(im, x, y, rgb, c * a);
        }
    }
}

static float rrect_sd(float px, float py, float x, float y, float w, float h, float rad)
{
    float cx = x + w * 0.5f, cy = y + h * 0.5f;
    float qx = fabsf(px - cx) - (w * 0.5f - rad), qy = fabsf(py - cy) - (h * 0.5f - rad);
    float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
    float in = qx > qy ? qx : qy;
    return sqrtf(ox * ox + oy * oy) + (in < 0 ? in : 0) - rad;
}

void mr_img_rrect(mr_img_t *im, float x, float y, float w, float h, float rad, uint32_t rgb, float a)
{
    for (int py = (int)floorf(y) - 1; py <= (int)ceilf(y + h); py++) {
        for (int px = (int)floorf(x) - 1; px <= (int)ceilf(x + w); px++) {
            float d = rrect_sd((float)px + 0.5f, (float)py + 0.5f, x, y, w, h, rad);
            float c = mr_clampf(0.5f - d, 0, 1);
            if (c > 0) mr_img_over(im, px, py, rgb, c * a);
        }
    }
}

/* a box blur of a float plane, twice each way: close enough to a gaussian */
static void blur_plane(float *s, float *t, int w, int h, int blur)
{
    for (int pass = 0; pass < 2 && blur > 0; pass++) {
        float k = 1.0f / (float)(2 * blur + 1);
        for (int y = 0; y < h; y++) {
            float acc = 0;
            for (int x = -blur; x <= blur; x++) acc += (x >= 0 && x < w) ? s[y * w + x] : 0;
            for (int x = 0; x < w; x++) {
                t[y * w + x] = acc * k;
                int xo = x - blur, xi = x + blur + 1;
                if (xo >= 0) acc -= s[y * w + xo];
                if (xi < w) acc += s[y * w + xi];
            }
        }
        for (int x = 0; x < w; x++) {
            float acc = 0;
            for (int y = -blur; y <= blur; y++) acc += (y >= 0 && y < h) ? t[y * w + x] : 0;
            for (int y = 0; y < h; y++) {
                s[y * w + x] = acc * k;
                int yo = y - blur, yi = y + blur + 1;
                if (yo >= 0) acc -= t[yo * w + x];
                if (yi < h) acc += t[yi * w + x];
            }
        }
    }
}

/* a soft drop shadow of the image's own alpha, under it, in the same image */
void mr_img_shadow(mr_img_t *im, int dx, int dy, int blur, float a)
{
    int w = im->w, h = im->h, n = w * h;
    float *s = (float *)mr_alloc((size_t)n * sizeof(float));
    float *t = (float *)mr_alloc((size_t)n * sizeof(float));
    if (!s || !t) {
        mr_free(s);
        mr_free(t);
        return;
    }
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int sx = x - dx, sy = y - dy;
            s[y * w + x] = (sx >= 0 && sy >= 0 && sx < w && sy < h) ? (float)(im->px[sy * w + sx] >> 24) / 255.0f : 0;
        }
    }
    blur_plane(s, t, w, h, blur);
    for (int i = 0; i < n; i++) {
        float sa = s[i] * a;
        uint32_t d = im->px[i];
        float da = (float)(d >> 24) / 255.0f;
        float oa = da + sa * (1.0f - da);
        if (oa <= 0.001f) {
            im->px[i] = 0;
            continue;
        }
        float k = da / oa;
        int r = (int)(((d >> 16) & 255) * k), g = (int)(((d >> 8) & 255) * k), b = (int)((d & 255) * k);
        im->px[i] = ((uint32_t)(oa * 255.0f + 0.5f) << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    }
    mr_free(s);
    mr_free(t);
}

lv_obj_t *mr_img_obj(lv_obj_t *parent, mr_img_t *im)
{
    lv_obj_t *o = lv_image_create(parent);
    lv_image_set_src(o, &im->dsc);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

/* --- the canvas ------------------------------------------------------------------- */

bool mr_cv_init(mr_cv_t *cv, lv_obj_t *parent, int w, int h)
{
    memset(cv, 0, sizeof *cv);
    cv->px = (uint16_t *)mr_alloc((size_t)w * h * 2);
    cv->bg = (uint16_t *)mr_alloc((size_t)w * h * 2);
    if (!cv->px || !cv->bg) {
        mr_cv_done(cv);
        return false;
    }
    cv->w = w;
    cv->h = h;
    cv->obj = lv_canvas_create(parent);
    lv_canvas_set_buffer(cv->obj, cv->px, w, h, LV_COLOR_FORMAT_RGB565);
    lv_obj_remove_flag(cv->obj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(cv->obj, 0, 0);
    return true;
}

void mr_cv_done(mr_cv_t *cv)
{
    mr_free(cv->px);
    mr_free(cv->bg);
    memset(cv, 0, sizeof *cv);
}

void mr_cv_fill(mr_cv_t *cv, uint32_t rgb)
{
    uint16_t c = mr_565(rgb);
    for (int i = 0; i < cv->w * cv->h; i++) cv->px[i] = c;
}

void mr_cv_mix(mr_cv_t *cv, int x, int y, uint32_t rgb, float a)
{
    if ((unsigned)x >= (unsigned)cv->w || (unsigned)y >= (unsigned)cv->h || a <= 0.0f) return;
    uint16_t *p = &cv->px[y * cv->w + x];
    if (a >= 1.0f) {
        *p = mr_565(rgb);
        return;
    }
    *p = mr_565(mr_rgb_mix(mr_888(*p), rgb, a));
}

void mr_cv_keep(mr_cv_t *cv)
{
    memcpy(cv->bg, cv->px, (size_t)cv->w * cv->h * 2);
}

static mr_rect_t clip_to(mr_rect_t r, int w, int h)
{
    if (r.x0 < 0) r.x0 = 0;
    if (r.y0 < 0) r.y0 = 0;
    if (r.x1 > w) r.x1 = w;
    if (r.y1 > h) r.y1 = h;
    return r;
}

void mr_cv_restore(mr_cv_t *cv, mr_rect_t r)
{
    r = clip_to(r, cv->w, cv->h);
    if (r.x1 <= r.x0) return;
    for (int y = r.y0; y < r.y1; y++)
        memcpy(&cv->px[y * cv->w + r.x0], &cv->bg[y * cv->w + r.x0], (size_t)(r.x1 - r.x0) * 2);
}

void mr_cv_put(mr_cv_t *cv, const mr_img_t *im, int x0, int y0, mr_rect_t clip)
{
    clip = clip_to(clip, cv->w, cv->h);
    int ya = y0 > clip.y0 ? y0 : clip.y0, yb = y0 + im->h < clip.y1 ? y0 + im->h : clip.y1;
    int xa = x0 > clip.x0 ? x0 : clip.x0, xb = x0 + im->w < clip.x1 ? x0 + im->w : clip.x1;
    for (int y = ya; y < yb; y++) {
        const uint32_t *s = &im->px[(y - y0) * im->w + (xa - x0)];
        uint16_t *d = &cv->px[y * cv->w + xa];
        for (int x = xa; x < xb; x++, s++, d++) {
            uint32_t a = *s >> 24;
            if (!a) continue;
            if (a == 255) {
                *d = mr_565(*s);
                continue;
            }
            /* integer blend in 888, back to 565 */
            uint32_t b = mr_888(*d), c = *s;
            uint32_t r = (((c >> 16) & 255) * a + ((b >> 16) & 255) * (255 - a)) / 255;
            uint32_t g = (((c >> 8) & 255) * a + ((b >> 8) & 255) * (255 - a)) / 255;
            uint32_t bl = ((c & 255) * a + (b & 255) * (255 - a)) / 255;
            *d = mr_565((r << 16) | (g << 8) | bl);
        }
    }
}

void mr_cv_rrect(mr_cv_t *cv, float x, float y, float w, float h, float rad, uint32_t rgb, float a)
{
    for (int py = (int)floorf(y) - 1; py <= (int)ceilf(y + h); py++) {
        for (int px = (int)floorf(x) - 1; px <= (int)ceilf(x + w); px++) {
            float d = rrect_sd((float)px + 0.5f, (float)py + 0.5f, x, y, w, h, rad);
            float c = mr_clampf(0.5f - d, 0, 1);
            if (c > 0) mr_cv_mix(cv, px, py, rgb, c * a);
        }
    }
}

void mr_cv_dirty(mr_cv_t *cv, mr_rect_t r)
{
    r = clip_to(r, cv->w, cv->h);
    if (r.x1 <= r.x0 || r.y1 <= r.y0 || !cv->obj) return;
    /* lv_obj_invalidate_area wants SCREEN coordinates */
    lv_area_t co, a;
    lv_obj_get_coords(cv->obj, &co);
    a.x1 = co.x1 + r.x0;
    a.y1 = co.y1 + r.y0;
    a.x2 = co.x1 + r.x1 - 1;
    a.y2 = co.y1 + r.y1 - 1;
    lv_obj_invalidate_area(cv->obj, &a);
}

void mr_cv_all(mr_cv_t *cv)
{
    if (cv->obj) lv_obj_invalidate(cv->obj);
}

/* --- colour and noise ------------------------------------------------------------- */

uint32_t mr_rgb_mix(uint32_t a, uint32_t b, float t)
{
    if (t <= 0) return a;
    if (t >= 1) return b;
    int r = (int)(((a >> 16) & 255) + ((float)((b >> 16) & 255) - ((a >> 16) & 255)) * t);
    int g = (int)(((a >> 8) & 255) + ((float)((b >> 8) & 255) - ((a >> 8) & 255)) * t);
    int bl = (int)((a & 255) + ((float)(b & 255) - (a & 255)) * t);
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)bl;
}

uint32_t mr_rgb_scale(uint32_t c, float k)
{
    int r = (int)(((c >> 16) & 255) * k), g = (int)(((c >> 8) & 255) * k), b = (int)((c & 255) * k);
    r = r > 255 ? 255 : r < 0 ? 0 : r;
    g = g > 255 ? 255 : g < 0 ? 0 : g;
    b = b > 255 ? 255 : b < 0 ? 0 : b;
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

uint32_t mr_hash(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

float mr_hashf(int x, int y, uint32_t salt)
{
    return (float)(mr_hash((uint32_t)x * 73856093u ^ (uint32_t)y * 19349663u ^ salt * 83492791u) >> 8) /
           16777216.0f;
}

float mr_vnoise(float x, float y, uint32_t salt)
{
    float fx = floorf(x), fy = floorf(y);
    int ix = (int)fx, iy = (int)fy;
    float tx = x - fx, ty = y - fy;
    tx = tx * tx * (3 - 2 * tx);
    ty = ty * ty * (3 - 2 * ty);
    float a = mr_hashf(ix, iy, salt), b = mr_hashf(ix + 1, iy, salt);
    float c = mr_hashf(ix, iy + 1, salt), d = mr_hashf(ix + 1, iy + 1, salt);
    return (a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * ty;
}

/* --- strokes ---------------------------------------------------------------------- */

#define PTS  40
#define MAXS 3
typedef struct {
    int   n;
    float x[PTS], y[PTS];
} stroke_t;
typedef struct {
    int      ns;
    stroke_t s[MAXS];
} glyph_t;

enum { G_MINUS = 10, G_A, G_D, G_N };
static glyph_t *G;     /* PSRAM, made the first time a digit is drawn */

static stroke_t *st_new(glyph_t *g)
{
    stroke_t *s = &g->s[g->ns++];
    s->n = 0;
    return s;
}

static void pt(stroke_t *s, float x, float y)
{
    if (s->n < PTS) {
        s->x[s->n] = x;
        s->y[s->n] = y;
        s->n++;
    }
}

static void arc(stroke_t *s, float cx, float cy, float rx, float ry, float a0, float a1, int n)
{
    for (int i = 0; i <= n; i++) {
        float a = (a0 + (a1 - a0) * (float)i / (float)n) * 3.14159265f / 180.0f;
        pt(s, cx + rx * cosf(a), cy + ry * sinf(a));
    }
}

static bool glyphs_build(void)
{
    if (G) return true;
    G = (glyph_t *)mr_alloc(sizeof(glyph_t) * G_N);
    if (!G) return false;
    glyph_t *g;
    stroke_t *s;

    arc(st_new(&G[0]), 0.5f, 0.5f, 0.40f, 0.48f, -90, 270, 30);

    s = st_new(&G[1]);
    pt(s, 0.20f, 0.22f);
    pt(s, 0.56f, 0.02f);
    pt(s, 0.56f, 1.0f);

    s = st_new(&G[2]);
    arc(s, 0.5f, 0.29f, 0.38f, 0.27f, 195, 400, 18);
    pt(s, 0.08f, 1.0f);
    pt(s, 0.94f, 1.0f);

    s = st_new(&G[3]);
    arc(s, 0.5f, 0.265f, 0.36f, 0.245f, 205, 450, 16);
    arc(s, 0.5f, 0.745f, 0.40f, 0.255f, 270, 520, 18);

    s = st_new(&G[4]);
    pt(s, 0.72f, 1.0f);
    pt(s, 0.72f, 0.0f);
    pt(s, 0.06f, 0.68f);
    pt(s, 0.96f, 0.68f);

    s = st_new(&G[5]);
    pt(s, 0.86f, 0.02f);
    pt(s, 0.24f, 0.02f);
    pt(s, 0.17f, 0.45f);
    arc(s, 0.5f, 0.68f, 0.40f, 0.31f, 222, 520, 22);

    g = &G[6];
    arc(st_new(g), 0.56f, 0.60f, 0.46f, 0.58f, 295, 172, 12);
    arc(st_new(g), 0.5f, 0.69f, 0.39f, 0.30f, 0, 360, 26);

    s = st_new(&G[7]);
    pt(s, 0.06f, 0.02f);
    pt(s, 0.94f, 0.02f);
    pt(s, 0.38f, 1.0f);

    g = &G[8];
    arc(st_new(g), 0.5f, 0.26f, 0.33f, 0.24f, 0, 360, 24);
    arc(st_new(g), 0.5f, 0.735f, 0.39f, 0.265f, 0, 360, 26);

    /* nine: the six turned over */
    g = &G[9];
    for (int i = 0; i < G[6].ns; i++) {
        stroke_t *d = st_new(g);
        for (int k = 0; k < G[6].s[i].n; k++) pt(d, 1.0f - G[6].s[i].x[k], 1.0f - G[6].s[i].y[k]);
    }

    s = st_new(&G[G_MINUS]);
    pt(s, 0.14f, 0.56f);
    pt(s, 0.86f, 0.56f);

    g = &G[G_A];
    s = st_new(g);
    pt(s, 0.04f, 1.0f);
    pt(s, 0.5f, 0.0f);
    pt(s, 0.96f, 1.0f);
    s = st_new(g);
    pt(s, 0.22f, 0.64f);
    pt(s, 0.78f, 0.64f);

    g = &G[G_D];
    s = st_new(g);
    pt(s, 0.12f, 1.0f);
    pt(s, 0.12f, 0.0f);
    pt(s, 0.45f, 0.0f);
    arc(s, 0.45f, 0.5f, 0.45f, 0.5f, 270, 450, 16);
    pt(s, 0.12f, 1.0f);
    return true;
}

void mr_glyphs_free(void)
{
    mr_free(G);
    G = NULL;
}

void mr_img_glyph(mr_img_t *im, int ch, float x, float y, float w, float h, float lw, uint32_t rgb)
{
    if (!glyphs_build()) return;
    int k = -1;
    if (ch >= '0' && ch <= '9') k = ch - '0';
    else if (ch == '-') k = G_MINUS;
    else if (ch == 'A') k = G_A;
    else if (ch == 'D') k = G_D;
    if (k < 0) return;
    const glyph_t *g = &G[k];
    float r = lw * 0.5f;
    int x0 = (int)floorf(x - r - 1), y0 = (int)floorf(y - r - 1);
    int x1 = (int)ceilf(x + w + r + 1), y1 = (int)ceilf(y + h + r + 1);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > im->w) x1 = im->w;
    if (y1 > im->h) y1 = im->h;
    for (int py = y0; py < y1; py++) {
        for (int px = x0; px < x1; px++) {
            float fx = (float)px + 0.5f, fy = (float)py + 0.5f, d = 1e9f;
            for (int i = 0; i < g->ns; i++) {
                const stroke_t *s = &g->s[i];
                for (int q = 0; q + 1 < s->n; q++) {
                    float e = seg_dist(fx, fy, x + s->x[q] * w, y + s->y[q] * h, x + s->x[q + 1] * w,
                                       y + s->y[q + 1] * h);
                    if (e < d) d = e;
                }
            }
            float c = mr_clampf(r + 0.5f - d, 0.0f, 1.0f);
            if (c > 0) mr_img_over(im, px, py, rgb, c);
        }
    }
}

static float adv(char c, float h)
{
    return (c == '1' ? 0.56f : 0.72f) * h;
}

/* a string of glyphs centred on cx */
void mr_img_text(mr_img_t *im, const char *s, float cx, float y, float h, float lw, uint32_t rgb)
{
    float w = 0;
    for (const char *p = s; *p; p++) w += adv(*p, h);
    float x = cx - w * 0.5f;
    for (; *s; s++) {
        float a = adv(*s, h), gw = 0.56f * h;
        float gx = x + (a - gw) * 0.5f - (*s == '1' ? 0.05f * h : 0.0f);
        mr_img_glyph(im, *s, gx, y, gw, h, lw, rgb);
        x += a;
    }
}
