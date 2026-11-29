/*
 * Hockey - the picture (see hy_draw.h)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

#include "hy_draw.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* ---- colours ------------------------------------------------------------------------------- */

typedef struct { float r, g, b; } rgb_t;

static const rgb_t C_MINE   = { 0.10f, 0.90f, 1.00f };   /* cyan */
static const rgb_t C_THEIRS = { 1.00f, 0.23f, 0.83f };   /* magenta */
static const rgb_t C_RAIL   = { 0.22f, 0.55f, 1.00f };   /* the rails' neon */
static const rgb_t C_CENTRE = { 1.00f, 0.20f, 0.36f };   /* the centre line */
static const rgb_t C_GOLD   = { 1.00f, 0.72f, 0.22f };   /* the puck's glow */

static const uint16_t DARK[4] = { 0xFFFF, 0x7BEF, 0x39E7, 0x18E3 };

static float clampf(float v, float a, float b)
{
    return v < a ? a : v > b ? b : v;
}

static float smooth(float e0, float e1, float x)
{
    float t = clampf((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

static const uint8_t BAYER[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };

static uint16_t pack(float r, float g, float b, int x, int y)
{
    float d = (BAYER[(y & 3) * 4 + (x & 3)] + 0.5f) / 16.0f;
    int R = (int)(clampf(r, 0, 1) * 31.0f + d);
    int G = (int)(clampf(g, 0, 1) * 63.0f + d);
    int B = (int)(clampf(b, 0, 1) * 31.0f + d);
    if (R > 31) R = 31;
    if (G > 63) G = 63;
    if (B > 31) B = 31;
    return (uint16_t)((R << 11) | (G << 5) | B);
}

static uint16_t pack_flat(float r, float g, float b)
{
    int R = (int)(clampf(r, 0, 1) * 31.0f + 0.5f);
    int G = (int)(clampf(g, 0, 1) * 63.0f + 0.5f);
    int B = (int)(clampf(b, 0, 1) * 31.0f + 0.5f);
    return (uint16_t)((R << 11) | (G << 5) | B);
}

static inline uint16_t max565(uint16_t a, uint16_t b)
{
    uint16_t r = (a & 0xF800) > (b & 0xF800) ? (a & 0xF800) : (b & 0xF800);
    uint16_t g = (a & 0x07E0) > (b & 0x07E0) ? (a & 0x07E0) : (b & 0x07E0);
    uint16_t c = (a & 0x001F) > (b & 0x001F) ? (a & 0x001F) : (b & 0x001F);
    return (uint16_t)(r | g | c);
}

/* a neon line at distance d: an antialiased core of half-width w and a
 * glow. The glow's table lives in the view (PSRAM), this points at it. */
static const float *s_glow;

static void glow_table(hy_view_t *v)
{
    for (int i = 0; i <= 128; i++) {
        float d = i * 0.25f;
        v->glow[i] = expf(-d / 4.5f);
    }
    s_glow = v->glow;
}

static inline float glow(float d)
{
    int i = (int)(d * 4.0f);
    return i >= 128 ? 0.0f : s_glow[i];
}

static inline void neon(rgb_t *o, rgb_t c, float d, float w, float k)
{
    float core = clampf(w + 0.5f - d, 0.0f, 1.0f);
    float gl = 0.45f * glow(d > w ? d - w : 0);
    float a = (core + gl) * k;
    o->r += c.r * a + core * k * 0.45f;
    o->g += c.g * a + core * k * 0.45f;
    o->b += c.b * a + core * k * 0.45f;
}

/* ---- the table ----------------------------------------------------------------------------- */

/* the signed distance to the surface's edge: < 0 on the surface */
static float sd_table(const hy_view_t *v, float x, float y)
{
    float qx = fabsf(x - v->cx) - v->hx + v->rc;
    float qy = fabsf(y - v->cy) - v->hy + v->rc;
    float mx = qx > 0 ? qx : 0, my = qy > 0 ? qy : 0;
    float in = qx > qy ? qx : qy;
    return sqrtf(mx * mx + my * my) + (in < 0 ? in : 0) - v->rc;
}

/* the digits, seven segments, in a 40 x 72 box */
#define DIG_W 40.0f
#define DIG_H 72.0f
#define DIG_T 3.0f
static const uint8_t SEGS[10] = { 0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F };

static float seg_dist(float px, float py, float ax, float ay, float bx, float by)
{
    float vx = bx - ax, vy = by - ay, wx = px - ax, wy = py - ay;
    float t = clampf((wx * vx + wy * vy) / (vx * vx + vy * vy), 0.0f, 1.0f);
    float dx = wx - vx * t, dy = wy - vy * t;
    return sqrtf(dx * dx + dy * dy);
}

static float digit_dist(int n, float x, float y)
{
    const float w = DIG_W / 2, h = DIG_H / 2, g = 5.0f;
    float best = 1e9f;
    uint8_t m = SEGS[n % 10];
    /* a b c d e f g */
    const float S[7][4] = {
        { -w + g, -h, w - g, -h }, { w, -h + g, w, -g }, { w, g, w, h - g }, { -w + g, h, w - g, h },
        { -w, g, -w, h - g }, { -w, -h + g, -w, -g }, { -w + g, 0, w - g, 0 },
    };
    for (int i = 0; i < 7; i++) {
        if (!(m & (1 << i))) continue;
        float d = seg_dist(x, y, S[i][0], S[i][1], S[i][2], S[i][3]);
        if (d < best) best = d;
    }
    return best;
}

/* where each side's digit sits */
static void digit_at(const hy_view_t *v, int who, float *x, float *y)
{
    if (v->kind == HY_VIEW_SOLO) {
        *x = v->cx;
        *y = who == 0 ? v->cy + v->hy * 0.5f : v->cy - v->hy * 0.5f;
    } else {
        *x = v->cx + (who == 0 ? -44.0f : 44.0f);
        *y = 210.0f;
    }
}

static void digit_rect(const hy_view_t *v, int who, hy_rect_t *r)
{
    float x, y;
    digit_at(v, who, &x, &y);
    r->x0 = (int16_t)(x - DIG_W / 2 - 22);
    r->x1 = (int16_t)(x + DIG_W / 2 + 23);
    r->y0 = (int16_t)(y - DIG_H / 2 - 22);
    r->y1 = (int16_t)(y + DIG_H / 2 + 23);
}

static uint16_t bg_pixel(const hy_view_t *v, int x, int y)
{
    const float fx = x + 0.5f, fy = y + 0.5f;
    const float sd = sd_table(v, fx, fy);
    const float dxc = fx - v->cx;
    const bool closed_bottom = true, closed_top = v->kind == HY_VIEW_SOLO;
    const float yb = v->cy + v->hy, yt = v->cy - v->hy;
    rgb_t o;

    /* which end is near, and is this its mouth */
    bool near_bottom = fy > v->cy;
    bool closed = near_bottom ? closed_bottom : closed_top;
    float end_y = near_bottom ? yb : yt;
    bool mouth = closed && fabsf(dxc) < v->gw && fabsf(fy - end_y) < 26.0f;
    rgb_t owner = near_bottom ? C_MINE : C_THEIRS;

    if (sd < 0) {
        /* the surface: deep blue, lit from the middle, a sheen across */
        float dx = dxc / 230.0f, dy = (fy - 224.0f) / 280.0f;
        float t = clampf(sqrtf(dx * dx + dy * dy), 0.0f, 1.0f);
        o.r = 0.030f + (0.008f - 0.030f) * t;
        o.g = 0.075f + (0.022f - 0.075f) * t;
        o.b = 0.150f + (0.050f - 0.150f) * t;
        float sh = (fx * 0.62f - fy + 60.0f) / 70.0f;
        float sheen = 0.040f * expf(-sh * sh);
        o.r += sheen * 0.55f;
        o.g += sheen * 0.75f;
        o.b += sheen;
        /* the air holes */
        int hx = (x - 6) % 16, hy = (y - 6) % 16;
        if (hx < 0) hx += 16;
        if (hy < 0) hy += 16;
        if ((hx == 0 || hx == 1) && (hy == 0 || hy == 1)) {
            o.r += 0.020f;
            o.g += 0.035f;
            o.b += 0.055f;
        }
    } else if (mouth && ((near_bottom && fy > end_y - 2) || (!near_bottom && fy < end_y + 2))) {
        /* the slot: dark, the goal's colour deep inside */
        float k = 0.10f * (1.0f - fabsf(dxc) / v->gw);
        o.r = owner.r * k;
        o.g = owner.g * k;
        o.b = owner.b * k;
    } else {
        /* the rail: dark metal with a bevel catching the light */
        float bev = clampf(1.0f - sd / 5.0f, 0.0f, 1.0f);
        float top = clampf(1.0f - (sd - 6.0f) * (sd - 6.0f) / 9.0f, 0.0f, 1.0f) * 0.05f;
        o.r = 0.045f + 0.10f * bev + top;
        o.g = 0.050f + 0.11f * bev + top;
        o.b = 0.065f + 0.14f * bev + top;
    }

    /* the rail's neon line, the goal's own colour across its mouth */
    float ad = fabsf(sd);
    if (ad < 30.0f) {
        if (closed && fabsf(dxc) < v->gw + 2 && fabsf(fy - end_y) < 30.0f) {
            float edge = smooth(v->gw - 6.0f, v->gw + 2.0f, fabsf(dxc));
            rgb_t c = { owner.r + (C_RAIL.r - owner.r) * edge, owner.g + (C_RAIL.g - owner.g) * edge,
                        owner.b + (C_RAIL.b - owner.b) * edge };
            neon(&o, c, ad, 1.3f, 1.0f);
        } else {
            neon(&o, C_RAIL, ad, 1.0f, 0.85f);
        }
    }
    if (sd < 2.0f) {
        /* the centre line and circle */
        float dl = fabsf(fy - v->cy);
        if (dl < 30.0f) neon(&o, C_CENTRE, dl, 1.2f, 0.9f);
        float dcx = fx - v->cx, dcy = fy - v->cy;
        float rr = sqrtf(dcx * dcx + dcy * dcy);
        float dc = fabsf(rr - 52.0f);
        if (dc < 30.0f) neon(&o, C_CENTRE, dc, 0.9f, 0.6f);
        if (rr < 30.0f) neon(&o, C_CENTRE, rr, 2.5f, 0.5f);
        /* the creases round each closed goal */
        for (int e = 0; e < 2; e++) {
            bool cl = e == 0 ? closed_bottom : closed_top;
            if (!cl) continue;
            float ey = e == 0 ? yb : yt;
            float ddy = fy - ey;
            float dd = fabsf(sqrtf(dxc * dxc + ddy * ddy) - 74.0f);
            if (dd < 30.0f) neon(&o, e == 0 ? C_MINE : C_THEIRS, dd, 0.9f, 0.55f);
        }
        /* the score, painted under the ice */
        for (int who = 0; who < 2; who++) {
            float gx, gy;
            digit_at(v, who, &gx, &gy);
            float lx = fx - gx, ly = fy - gy;
            if (fabsf(lx) > DIG_W / 2 + 22 || fabsf(ly) > DIG_H / 2 + 22) continue;
            float dd = digit_dist(v->score[who], lx, ly);
            if (dd < 22.0f) neon(&o, who == 0 ? C_MINE : C_THEIRS, dd, DIG_T, 0.28f);
        }
    }
    return pack(o.r, o.g, o.b, x, y);
}

void hy_view_bg_rect(hy_view_t *v, uint16_t *dst, int x0, int y0, int x1, int y1)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > HY_W) x1 = HY_W;
    if (y1 > HY_H) y1 = HY_H;
    for (int y = y0; y < y1; y++) {
        uint16_t *row = dst + (size_t)y * HY_W;
        for (int x = x0; x < x1; x++) row[x] = bg_pixel(v, x, y);
    }
}

/* ---- sprites ------------------------------------------------------------------------------- */

static bool sprite_alloc(hy_sprite_t *s, int w, int h, bool mask)
{
    s->w = (int16_t)w;
    s->h = (int16_t)h;
    s->px = calloc((size_t)w * h, 2);
    s->mask = mask ? calloc((size_t)w * h, 1) : NULL;
    return s->px && (!mask || s->mask);
}

static void sprite_free(hy_sprite_t *s)
{
    free(s->px);
    free(s->mask);
    s->px = NULL;
    s->mask = NULL;
}

static void make_puck(hy_sprite_t *s, float R)
{
    int hs = (int)(R + 10.0f);
    int n = 2 * hs + 1;
    if (!sprite_alloc(s, n, n, true)) return;
    for (int j = 0; j < n; j++) {
        for (int i = 0; i < n; i++) {
            float dx = i - hs, dy = j - hs, r = sqrtf(dx * dx + dy * dy);
            rgb_t o = { 0, 0, 0 };
            int k = j * n + i;
            if (r < R - 0.5f) {
                /* the face: warm, a bright rim, a ring and a highlight */
                float t = r / R;
                o.r = 0.95f - 0.25f * t;
                o.g = 0.62f - 0.30f * t;
                o.b = 0.18f - 0.10f * t;
                float rim = smooth(R - 4.0f, R - 1.5f, r);
                o.r += rim * 0.05f;
                o.g += rim * 0.35f;
                o.b += rim * 0.45f;
                float ring = 1.0f - clampf(fabsf(r - R * 0.55f) / 1.2f, 0.0f, 1.0f);
                o.r += ring * 0.05f;
                o.g += ring * 0.25f;
                o.b += ring * 0.25f;
                float hx = dx + R * 0.35f, hy = dy + R * 0.35f;
                float hl = expf(-(hx * hx + hy * hy) / (R * R * 0.08f));
                o.r += hl * 0.3f;
                o.g += hl * 0.35f;
                o.b += hl * 0.4f;
                s->mask[k] = 1;
                s->px[k] = pack_flat(o.r, o.g, o.b);
            } else {
                float a = clampf(R + 0.5f - r, 0.0f, 1.0f) + 0.75f * expf(-(r - R) / 4.0f);
                if (r > R + 9.5f) a = 0;
                s->px[k] = pack_flat(C_GOLD.r * a, C_GOLD.g * a * 0.8f, C_GOLD.b * a * 0.5f);
            }
        }
    }
}

/* a soft blob for the trail: radius R, brightness b */
static void make_blob(hy_sprite_t *s, float R, float b, rgb_t c)
{
    int hs = (int)(R + 4.0f);
    int n = 2 * hs + 1;
    if (!sprite_alloc(s, n, n, false)) return;
    for (int j = 0; j < n; j++) {
        for (int i = 0; i < n; i++) {
            float dx = i - hs, dy = j - hs, r = sqrtf(dx * dx + dy * dy);
            float a = (1.0f - smooth(R * 0.2f, R + 3.0f, r)) * b;
            s->px[j * n + i] = pack_flat(c.r * a, c.g * a, c.b * a);
        }
    }
}

static void make_mallet(hy_sprite_t *s, float R, rgb_t c)
{
    int hs = (int)(R + 10.0f);
    int n = 2 * hs + 1;
    if (!sprite_alloc(s, n, n, true)) return;
    for (int j = 0; j < n; j++) {
        for (int i = 0; i < n; i++) {
            float dx = i - hs, dy = j - hs, r = sqrtf(dx * dx + dy * dy);
            int k = j * n + i;
            rgb_t o;
            if (r < R - 0.5f) {
                /* dark glass with a neon ring at the edge, a smaller one, and the knob */
                o.r = c.r * 0.10f + 0.02f;
                o.g = c.g * 0.10f + 0.02f;
                o.b = c.b * 0.10f + 0.03f;
                float ring = 1.0f - clampf(fabsf(r - (R - 2.8f)) / 2.2f, 0.0f, 1.0f);
                float in = 1.0f - clampf(fabsf(r - R * 0.62f) / 1.1f, 0.0f, 1.0f);
                float knob = 1.0f - smooth(R * 0.30f, R * 0.36f, r);
                float kc = 1.0f - smooth(0.0f, R * 0.22f, r);
                float a = ring + in * 0.55f + knob * 0.75f;
                o.r += c.r * a + (ring + kc * 0.6f) * 0.45f;
                o.g += c.g * a + (ring + kc * 0.6f) * 0.45f;
                o.b += c.b * a + (ring + kc * 0.6f) * 0.45f;
                float hx = dx + R * 0.3f, hy = dy + R * 0.4f;
                float hl = expf(-(hx * hx + hy * hy) / (R * R * 0.05f)) * 0.25f;
                o.r += hl;
                o.g += hl;
                o.b += hl;
                s->mask[k] = 1;
                s->px[k] = pack_flat(o.r, o.g, o.b);
            } else {
                float a = clampf(R + 0.5f - r, 0.0f, 1.0f) + 0.7f * expf(-(r - R) / 4.5f);
                if (r > R + 9.5f) a = 0;
                s->px[k] = pack_flat(c.r * a, c.g * a, c.b * a);
            }
        }
    }
}

/* the goal light: a wide fan of light rising from the bottom edge */
static void make_light(hy_sprite_t *s, float gw, rgb_t c)
{
    int w = (int)(2 * gw + 120), h = 110;
    if (!sprite_alloc(s, w, h, false)) return;
    for (int j = 0; j < h; j++) {
        for (int i = 0; i < w; i++) {
            float dx = (i - w / 2) / (gw + 40.0f), dy = (h - 1 - j) / 100.0f;
            float r = sqrtf(dx * dx + dy * dy);
            float a = clampf(1.0f - r, 0.0f, 1.0f);
            a = a * a * 0.9f;
            s->px[j * w + i] = pack_flat(c.r * a + a * 0.15f, c.g * a + a * 0.15f, c.b * a + a * 0.15f);
        }
    }
}

/* a glow at the top edge: where the puck or the other mallet is, beyond it */
static void make_edge(hy_sprite_t *s, float R, rgb_t c)
{
    int w = (int)(2 * R + 20), h = 18;
    if (!sprite_alloc(s, w, h, false)) return;
    for (int j = 0; j < h; j++) {
        for (int i = 0; i < w; i++) {
            float dx = (i - w / 2) / (R + 8.0f), dy = j / 14.0f;
            float r = sqrtf(dx * dx + dy * dy);
            float a = clampf(1.0f - r, 0.0f, 1.0f);
            a *= a;
            s->px[j * w + i] = pack_flat(c.r * a, c.g * a, c.b * a);
        }
    }
}

bool hy_view_init(hy_view_t *v)
{
    memset(v, 0, sizeof *v);
    glow_table(v);
    v->bg = malloc((size_t)HY_W * HY_H * 2);
    v->fb = malloc((size_t)HY_W * HY_H * 2);
    if (!v->bg || !v->fb) return false;
    v->S = 172.0f / 280.0f;
    v->gw = 92.0f * v->S;
    make_puck(&v->puck, 24.0f * v->S);
    for (int i = 0; i < 6; i++) {
        float t = i / 5.0f;
        rgb_t c = { 1.0f, 0.60f - 0.35f * t, 0.15f - 0.1f * t };
        make_blob(&v->trail[i], 24.0f * v->S * (0.80f - 0.42f * t), 0.62f - 0.5f * t, c);
    }
    make_mallet(&v->mallet[0], 40.0f * v->S, C_MINE);
    make_mallet(&v->mallet[1], 40.0f * v->S, C_THEIRS);
    make_blob(&v->spark[0], 2.2f, 1.0f, C_MINE);
    make_blob(&v->spark[1], 2.2f, 1.0f, C_THEIRS);
    make_blob(&v->spark[2], 2.2f, 1.0f, C_GOLD);
    make_light(&v->light[0], v->gw, C_MINE);
    make_light(&v->light[1], v->gw, C_THEIRS);
    make_edge(&v->edge[0], 24.0f * v->S, C_GOLD);
    make_edge(&v->edge[1], 40.0f * v->S, C_THEIRS);
    if (!v->puck.px || !v->mallet[1].px || !v->light[1].px || !v->edge[1].px) return false;
    for (int i = 0; i < 6; i++)
        if (!v->trail[i].px) return false;
    for (int i = 0; i < 3; i++)
        if (!v->spark[i].px) return false;
    return true;
}

void hy_view_free(hy_view_t *v)
{
    free(v->bg);
    free(v->fb);
    v->bg = v->fb = NULL;
    sprite_free(&v->puck);
    for (int i = 0; i < 6; i++) sprite_free(&v->trail[i]);
    for (int i = 0; i < 2; i++) {
        sprite_free(&v->mallet[i]);
        sprite_free(&v->light[i]);
        sprite_free(&v->edge[i]);
    }
    for (int i = 0; i < 3; i++) sprite_free(&v->spark[i]);
}

/* ---- rectangles ----------------------------------------------------------------------------- */

static long area(const hy_rect_t *r)
{
    return (long)(r->x1 - r->x0) * (r->y1 - r->y0);
}

static hy_rect_t unite(const hy_rect_t *a, const hy_rect_t *b)
{
    hy_rect_t u = { a->x0 < b->x0 ? a->x0 : b->x0, a->y0 < b->y0 ? a->y0 : b->y0,
                    a->x1 > b->x1 ? a->x1 : b->x1, a->y1 > b->y1 ? a->y1 : b->y1 };
    return u;
}

static bool clip(hy_rect_t *r)
{
    if (r->x0 < 0) r->x0 = 0;
    if (r->y0 < 0) r->y0 = 0;
    if (r->x1 > HY_W) r->x1 = HY_W;
    if (r->y1 > HY_H) r->y1 = HY_H;
    return r->x1 > r->x0 && r->y1 > r->y0;
}

/* add to a list, merging what overlaps; when the list is full, the pair
 * that costs least to merge */
static void rect_add(hy_rect_t *list, int *n, hy_rect_t r)
{
    if (!clip(&r)) return;
    for (;;) {
        bool merged = false;
        for (int i = 0; i < *n; i++) {
            hy_rect_t u = unite(&list[i], &r);
            if (area(&u) <= area(&list[i]) + area(&r)) {
                r = u;
                list[i] = list[--*n];
                merged = true;
                break;
            }
        }
        if (!merged) break;
    }
    if (*n < HY_RECTS) {
        list[(*n)++] = r;
        return;
    }
    /* full: merge r with the one it costs least to join */
    int best = 0;
    long cost = 0x7FFFFFFF;
    for (int i = 0; i < *n; i++) {
        hy_rect_t u = unite(&list[i], &r);
        long c = area(&u) - area(&list[i]);
        if (c < cost) {
            cost = c;
            best = i;
        }
    }
    hy_rect_t u = unite(&list[best], &r);
    list[best] = list[--*n];
    rect_add(list, n, u);
}

static void restore(hy_view_t *v, const hy_rect_t *r)
{
    int w = r->x1 - r->x0;
    for (int y = r->y0; y < r->y1; y++) {
        memcpy(v->fb + (size_t)y * HY_W + r->x0, v->bg + (size_t)y * HY_W + r->x0, (size_t)w * 2);
    }
}

/* ---- composing ---------------------------------------------------------------------------- */

/* a sprite centred at (cx, cy), darkened by 'shift' (0..3), upside down if
 * 'vflip'; its rectangle into *r (empty if off screen) */
static void blit(uint16_t *dst, const hy_sprite_t *s, int cx, int cy, int shift, bool vflip, hy_rect_t *r)
{
    int x0 = cx - s->w / 2, y0 = cy - s->h / 2;
    hy_rect_t rr = { (int16_t)x0, (int16_t)y0, (int16_t)(x0 + s->w), (int16_t)(y0 + s->h) };
    if (!clip(&rr)) {
        if (r) r->x0 = r->x1 = 0;
        return;
    }
    if (r) *r = rr;
    const uint16_t dm = DARK[shift & 3];
    for (int y = rr.y0; y < rr.y1; y++) {
        int sy = y - y0;
        if (vflip) sy = s->h - 1 - sy;
        const uint16_t *sp = s->px + (size_t)sy * s->w + (rr.x0 - x0);
        const uint8_t *mp = s->mask ? s->mask + (size_t)sy * s->w + (rr.x0 - x0) : NULL;
        uint16_t *dp = dst + (size_t)y * HY_W + rr.x0;
        int w = rr.x1 - rr.x0;
        if (mp) {
            for (int i = 0; i < w; i++) {
                uint16_t c = sp[i];
                if (mp[i]) {
                    dp[i] = c;
                } else if (c) {
                    if (shift) c = (uint16_t)((c >> shift) & dm);
                    dp[i] = max565(dp[i], c);
                }
            }
        } else {
            for (int i = 0; i < w; i++) {
                uint16_t c = sp[i];
                if (!c) continue;
                if (shift) c = (uint16_t)((c >> shift) & dm);
                dp[i] = max565(dp[i], c);
            }
        }
    }
}

static int iround(float f)
{
    return (int)(f < 0 ? f - 0.5f : f + 0.5f);
}

/* the trail, one segment at a time: blobs every few pixels, smaller and
 * dimmer with age; each segment adds its own rectangle */
static void draw_trail(hy_view_t *v, uint16_t *dst, const hy_scene_t *s, hy_rect_t *list, int *n)
{
    for (int i = 0; i + 1 < s->trail_n; i++) {
        float ax = s->tx[i], ay = s->ty[i], bx = s->tx[i + 1], by = s->ty[i + 1];
        float dx = bx - ax, dy = by - ay, len = sqrtf(dx * dx + dy * dy);
        if (len < 0.5f || len > 160.0f) continue;
        int steps = (int)(len / 4.0f) + 1;
        hy_rect_t seg = { 0, 0, 0, 0 };
        bool any = false;
        for (int k = 0; k < steps; k++) {
            float t = (float)k / (float)steps;
            float age = s->tage[i] + (s->tage[i + 1] - (float)s->tage[i]) * t;
            float f = age / (float)HY_TRAIL_MS;
            if (f >= 1.0f) continue;
            int lvl = (int)(f * 6.0f);
            if (lvl > 5) lvl = 5;
            hy_rect_t r;
            blit(dst, &v->trail[lvl], iround(ax + dx * t), iround(ay + dy * t), 0, false, &r);
            if (r.x1 > r.x0) {
                seg = any ? unite(&seg, &r) : r;
                any = true;
            }
        }
        if (any && list) rect_add(list, n, seg);
    }
}

static void draw_scene(hy_view_t *v, uint16_t *dst, const hy_scene_t *s, hy_rect_t *list, int *n)
{
    hy_rect_t r;
    if (s->light > 0.02f) {
        int shift = s->light > 0.75f ? 0 : s->light > 0.5f ? 1 : s->light > 0.25f ? 2 : 3;
        const hy_sprite_t *sp = &v->light[s->light_color & 1];
        int y = s->light_top ? iround(v->cy - v->hy) + sp->h / 2 : iround(v->cy + v->hy) - sp->h / 2;
        blit(dst, sp, iround(v->cx), y, shift, s->light_top, &r);
        if (list) rect_add(list, n, r);
    }
    if (s->edge_puck) {
        int shift = s->edge_puck_b > 0.66f ? 0 : s->edge_puck_b > 0.33f ? 1 : 2;
        blit(dst, &v->edge[0], iround(s->edge_puck_x), v->edge[0].h / 2, shift, false, &r);
        if (list) rect_add(list, n, r);
    }
    if (s->edge_mallet) {
        blit(dst, &v->edge[1], iround(s->edge_mallet_x), v->edge[1].h / 2, 2, false, &r);
        if (list) rect_add(list, n, r);
    }
    draw_trail(v, dst, s, list, n);
    if (s->puck_on) {
        blit(dst, &v->puck, iround(s->px), iround(s->py), 0, false, &r);
        if (list) rect_add(list, n, r);
    }
    for (int i = 0; i < 2; i++) {
        if (!s->mallet_on[i]) continue;
        blit(dst, &v->mallet[i], iround(s->mx[i]), iround(s->my[i]), 0, false, &r);
        if (list) rect_add(list, n, r);
    }
    /* the sparks, each its own rectangle: the list merges the ones close together */
    for (int i = 0; i < HY_SPARKS; i++) {
        const hy_spark_t *p = &v->sparks[i];
        if (p->life <= 0) continue;
        float f = p->life / p->max;
        int shift = f > 0.6f ? 0 : f > 0.3f ? 1 : 2;
        blit(dst, &v->spark[p->kind % 3], iround(p->x), iround(p->y), shift, false, &r);
        if (r.x1 > r.x0 && list) rect_add(list, n, r);
    }
}

void hy_view_frame(hy_view_t *v, const hy_scene_t *s, float dt)
{
    v->nout = 0;
    /* the sparks fly on */
    for (int i = 0; i < HY_SPARKS; i++) {
        hy_spark_t *p = &v->sparks[i];
        if (p->life <= 0) continue;
        p->life -= dt;
        p->x += p->vx * dt;
        p->y += p->vy * dt;
        float k = 1.0f - 2.5f * dt;
        p->vx *= k;
        p->vy *= k;
    }
    /* last frame's pieces off the table: they are what changes too */
    for (int i = 0; i < v->nprev; i++) {
        restore(v, &v->prev[i]);
        rect_add(v->out, &v->nout, v->prev[i]);
    }
    if (v->dim) {
        v->nprev = 0;
    } else {
        int n = 0;
        hy_rect_t now[HY_RECTS];
        draw_scene(v, v->fb, s, now, &n);
        memcpy(v->prev, now, sizeof(hy_rect_t) * (size_t)n);
        v->nprev = n;
        for (int i = 0; i < n; i++) rect_add(v->out, &v->nout, now[i]);
    }
    v->px_out = 0;
    for (int i = 0; i < v->nout; i++) v->px_out += (uint32_t)area(&v->out[i]);
}

void hy_view_reference(hy_view_t *v, const hy_scene_t *s, uint16_t *dst)
{
    memcpy(dst, v->bg, (size_t)HY_W * HY_H * 2);
    if (!v->dim) draw_scene(v, dst, s, NULL, NULL);
}

/* fb = bg (dimmed to a third behind a menu), all of it to be pushed */
static void whole(hy_view_t *v)
{
    if (v->dim) {
        size_t n = (size_t)HY_W * HY_H;
        for (size_t i = 0; i < n; i++) {
            uint16_t c = v->bg[i];
            v->fb[i] = (uint16_t)(((c >> 2) & 0x39E7) + ((c >> 3) & 0x18E3));
        }
    } else {
        memcpy(v->fb, v->bg, (size_t)HY_W * HY_H * 2);
    }
    v->nprev = 0;
    v->nout = 1;
    v->out[0] = (hy_rect_t){ 0, 0, HY_W, HY_H };
    v->px_out = HY_W * HY_H;
}

void hy_view_layout(hy_view_t *v, int kind, float fy_mm)
{
    v->kind = kind;
    v->cx = HY_W / 2.0f;
    v->hx = 172.0f;
    v->hy = fy_mm * v->S;
    v->rc = 60.0f * v->S;
    v->cy = kind == HY_VIEW_SOLO ? HY_H / 2.0f : 0.0f;
    hy_view_bg_rect(v, v->bg, 0, 0, HY_W, HY_H);
    whole(v);
}

void hy_view_set_dim(hy_view_t *v, bool dim)
{
    if (v->dim == dim) return;
    v->dim = dim;
    whole(v);
}

void hy_view_set_score(hy_view_t *v, int mine, int theirs)
{
    int want[2] = { mine, theirs };
    for (int who = 0; who < 2; who++) {
        if (v->score[who] == want[who]) continue;
        v->score[who] = want[who];
        hy_rect_t r;
        digit_rect(v, who, &r);
        if (!clip(&r)) continue;
        hy_view_bg_rect(v, v->bg, r.x0, r.y0, r.x1, r.y1);
        /* restored (and so redrawn) with the next frame */
        rect_add(v->prev, &v->nprev, r);
    }
}

static uint32_t s_spark_rnd = 0x2545F491u;

static float srnd(void)
{
    s_spark_rnd = s_spark_rnd * 1664525u + 1013904223u;
    return (float)(s_spark_rnd >> 8) / 16777216.0f;
}

void hy_view_burst(hy_view_t *v, float x, float y, int n, int kind, float speed, float dir_y)
{
    for (int i = 0; i < HY_SPARKS && n > 0; i++) {
        hy_spark_t *p = &v->sparks[i];
        if (p->life > 0) continue;
        float a = srnd() * 6.2831853f;
        float sp = speed * (0.35f + 0.65f * srnd());
        p->x = x;
        p->y = y;
        p->vx = cosf(a) * sp;
        p->vy = sinf(a) * sp;
        if (dir_y != 0 && p->vy * dir_y < 0) p->vy = -p->vy;
        p->max = p->life = 0.35f + 0.5f * srnd();
        p->kind = (uint8_t)(kind == 3 ? (i & 1 ? 2 : 0) : kind);
        n--;
    }
}
