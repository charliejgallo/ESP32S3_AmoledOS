/*
 * BOLOS - the picture (see bo_draw.h)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
#include "bo_draw.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN) && !defined(BO_BENCH)
#include "esp_heap_caps.h"
#endif

#define TEX_X0   (-1.30f)
#define TEX_DX0  (2.60f / BO_TEX_W0)
#define TEX_Y0   (-1.20f)
#define TEX_DY   0.025f
#define WALL_H   0.62f
#define CURTAIN  0.75f                  /* the masking unit's lower edge */
#define STRIP    0.84f                  /* its lamps */
#define ARROW_Y  4.57f

void *bo_malloc(size_t n)
{
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN) && !defined(BO_BENCH)
    return heap_caps_malloc(n ? n : 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return malloc(n ? n : 1);
#endif
}

const uint32_t bo_ball_col[BO_BALLS][2] = {
    { 0x0A1650, 0x4AB8FF },             /* azul */
    { 0x3A0010, 0xFF3A5C },             /* rubí */
    { 0x002A1C, 0x33E8A0 },             /* esmeralda */
    { 0x0E0E12, 0x9A9AB0 },             /* ónix */
};

/* --------------------------------------------------------------------------
 * Pixels
 * -------------------------------------------------------------------------- */

static inline uint16_t rgb(float r, float g, float b)
{
    int R = (int)(bo_clampf(r, 0, 1) * 31.0f + 0.5f);
    int G = (int)(bo_clampf(g, 0, 1) * 63.0f + 0.5f);
    int B = (int)(bo_clampf(b, 0, 1) * 31.0f + 0.5f);
    return (uint16_t)(R << 11 | G << 5 | B);
}

static inline uint16_t hex565(uint32_t c)
{
    return (uint16_t)(((c >> 19) & 0x1F) << 11 | ((c >> 10) & 0x3F) << 5 | ((c >> 3) & 0x1F));
}

/* a value whose bytes in memory are the panel's: high, then low */
static inline uint16_t be(uint16_t c)
{
    uint16_t v;
    uint8_t b[2] = { (uint8_t)(c >> 8), (uint8_t)(c & 0xFF) };
    memcpy(&v, b, 2);
    return v;
}

static inline uint16_t rd(const uint16_t *p)
{
    const uint8_t *q = (const uint8_t *)p;
    return (uint16_t)(q[0] << 8 | q[1]);
}

static inline void wr(uint16_t *p, uint16_t c)
{
    uint8_t *q = (uint8_t *)p;
    q[0] = (uint8_t)(c >> 8);
    q[1] = (uint8_t)(c & 0xFF);
}

/* d towards s by a/32 */
static inline uint16_t mix(uint16_t d, uint16_t s, int a)
{
    uint32_t dd = (d | ((uint32_t)d << 16)) & 0x07E0F81Fu;
    uint32_t ss = (s | ((uint32_t)s << 16)) & 0x07E0F81Fu;
    uint32_t r = (dd + (((ss - dd) * (uint32_t)a) >> 5)) & 0x07E0F81Fu;
    return (uint16_t)(r | (r >> 16));
}

/* c scaled by k/32 */
static inline uint16_t dim(uint16_t c, int k)
{
    uint32_t cc = (c | ((uint32_t)c << 16)) & 0x07E0F81Fu;
    uint32_t r = ((cc * (uint32_t)k) >> 5) & 0x07E0F81Fu;
    return (uint16_t)(r | (r >> 16));
}

static inline void blend_px(uint16_t *p, uint16_t c, int a)
{
    if (a >= 32) wr(p, c);
    else if (a > 0) wr(p, mix(rd(p), c, a));
}

/* --------------------------------------------------------------------------
 * The camera
 * -------------------------------------------------------------------------- */

bool bo_project(const bo_cam_t *c, float x, float y, float z, float *sx, float *sy, float *sc)
{
    float dz = y - c->cy;
    if (dz < 0.25f) return false;
    float k = c->F / dz;
    *sx = c->ccol + (x - c->cx) * k;
    *sy = c->hz + (c->h - z) * k;
    *sc = k;
    return true;
}

float bo_unproject_x(const bo_cam_t *c, float sx, float y)
{
    return c->cx + (sx - c->ccol) * (y - c->cy) / c->F;
}

void bo_cam_aim(bo_cam_t *c)
{
    c->cx = 0;
    c->cy = -7.0f;
    c->h = 1.55f;
    c->F = 2000.0f;
    c->hz = -24.0f;
    c->ccol = BO_W * 0.5f;
}

void bo_cam_pins(bo_cam_t *c)
{
    c->cx = 0;
    c->cy = BO_HEAD_Y - 4.6f;
    c->h = 0.95f;
    c->F = 860.0f;
    c->hz = 330.0f - 860.0f * 0.95f / 4.6f;
    c->ccol = BO_W * 0.5f;
}

void bo_cam_mix(bo_cam_t *o, const bo_cam_t *a, const bo_cam_t *b, float t)
{
    o->cx = a->cx + (b->cx - a->cx) * t;
    o->cy = a->cy + (b->cy - a->cy) * t;
    o->h = a->h + (b->h - a->h) * t;
    o->F = a->F + (b->F - a->F) * t;
    o->hz = a->hz + (b->hz - a->hz) * t;
    o->ccol = a->ccol + (b->ccol - a->ccol) * t;
}

/* --------------------------------------------------------------------------
 * The floor, baked once
 * -------------------------------------------------------------------------- */

static uint32_t hash32(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

static float h01(int i) { return (float)(hash32((uint32_t)i * 2654435761u + 77u) & 0xFFFF) / 65535.0f; }

static float noise1(float t)
{
    float f = floorf(t);
    int i = (int)f;
    float u = t - f;
    u = u * u * (3 - 2 * u);
    return h01(i) + (h01(i + 1) - h01(i)) * u;
}

/* the light along the lane: the ceiling's rows of lamps, and the masking
 * unit's flood on the pins */
static float light_at(float y)
{
    float l = 0.80f + 0.06f * cosf(y * 6.2832f / 3.6f);
    float d = (y - (BO_HEAD_Y + 0.35f)) / 1.7f;
    l += 0.32f * expf(-d * d);
    if (y > BO_HEAD_Y - 6.0f && y < BO_HEAD_Y) l += 0.04f * (y - (BO_HEAD_Y - 6.0f)) / 6.0f;
    return l;
}

/* inside an arrow: a slim triangle pointing down the lane */
static float arrow_cov(float x, float y)
{
    static const int BOARDS[7] = { 5, 10, 15, 20, 25, 30, 35 };
    static const float FT[7] = { 13, 14, 15, 16, 15, 14, 13 };
    float cov = 0;
    for (int k = 0; k < 7; k++) {
        float xc = BO_LANE_HW - ((float)BOARDS[k] - 0.5f) * 0.02703f;
        float tip = FT[k] * 0.3048f;
        if (y > tip || y < tip - 0.16f) continue;
        float half = 0.0135f * (tip - y) / 0.16f;
        /* four samples across the texel */
        for (int s = 0; s < 4; s++) {
            float xs = x + ((float)s - 1.5f) * TEX_DX0 * 0.25f;
            if (bo_absf(xs - xc) < half) cov += 0.25f;
        }
    }
    return cov;
}

static float dot_cov(float x, float y)
{
    static const int BOARDS[5] = { 3, 5, 8, 11, 14 };
    float dy = y - 2.134f;
    if (bo_absf(dy) > 0.02f) return 0;
    float cov = 0;
    for (int side = 0; side < 2; side++)
        for (int k = 0; k < 5; k++) {
            float xc = BO_LANE_HW - ((float)BOARDS[k] - 0.5f) * 0.02703f;
            if (side) xc = -xc;
            for (int s = 0; s < 4; s++) {
                float xs = x + ((float)s - 1.5f) * TEX_DX0 * 0.25f;
                float d = (xs - xc) * (xs - xc) + dy * dy;
                if (d < 0.011f * 0.011f) cov += 0.25f;
            }
        }
    return cov;
}

static void wood(float x, float y, float bright, float *r, float *g, float *b)
{
    float bw = 0.02703f;
    float fb = (x + 3.0f) / bw;
    int board = (int)fb;
    float e = (fb - (float)board) * bw;             /* from the board's left edge */
    float tone = 0.90f + 0.16f * h01(board);
    float hue = h01(board + 999) - 0.5f;
    float grain = 0.045f * sinf(y * (7.0f + 9.0f * h01(board + 31)) + 4.0f * noise1(y * 0.9f + (float)board * 3.7f)) +
                  0.035f * (noise1(y * 5.0f + (float)board * 17.0f) - 0.5f);
    /* the joints of the boards, every metre or two, staggered */
    float seg = y / (1.2f + 0.9f * h01(board + 5)) + h01(board + 7) * 3.0f;
    float fs = seg - floorf(seg);
    float joint = (fs < 0.012f) ? 0.85f : 1.0f;
    float k = tone * (1.0f + grain) * joint * bright;
    *r = (0.86f + hue * 0.03f) * k;
    *g = 0.65f * k;
    *b = (0.42f - hue * 0.05f) * k;
    /* the seam between boards: a fifth of a texel of dark, spread */
    float seam = e < TEX_DX0 * 0.5f || e > bw - TEX_DX0 * 0.5f ? 0.88f : 1.0f;
    *r *= seam;
    *g *= seam;
    *b *= seam;
}

static uint16_t tex_px(float x, float y)
{
    float r, g, b;
    float L = light_at(y);
    float ax = bo_absf(x);
    if (y > BO_DECK_END) {
        /* the pit: dark, a touch lighter at its lip */
        float k = 0.05f + 0.05f * expf(-(y - BO_DECK_END) * 12.0f);
        return rgb(k, k, k * 1.3f);
    }
    if (ax <= BO_LANE_HW) {
        bool deck = y >= BO_DECK_START;
        wood(x, y, L * (deck ? 1.06f : 1.0f), &r, &g, &b);
        if (y < 0) {
            /* the approach: paler, matt */
            r = r * 0.95f + 0.05f;
            g = g * 0.95f + 0.05f;
            b = b * 0.95f + 0.05f;
        } else if (y < BO_OIL_END) {
            /* the oil: deeper and glossy, the lamps' streaks on it */
            float sheen = 0.07f * expf(-(x * x) / 0.08f) * (0.6f + 0.4f * cosf(y * 6.2832f / 3.6f));
            float fade = y > BO_OIL_END - 2.0f ? (BO_OIL_END - y) / 2.0f : 1.0f;
            r = r * (1.0f - 0.05f * fade) + sheen * fade;
            g = g * (1.0f - 0.08f * fade) + sheen * fade;
            b = b * (1.0f - 0.12f * fade) + sheen * 1.1f * fade;
        }
        if (deck) {
            /* the pin spots: faint rings */
            for (int i = 0; i < 10; i++) {
                float dx = x - bo_pin_spot[i][0], dy = y - bo_pin_spot[i][1];
                float d = sqrtf(dx * dx + dy * dy);
                if (d < 0.045f && d > 0.03f) {
                    r *= 0.88f;
                    g *= 0.88f;
                    b *= 0.9f;
                }
            }
        }
        /* the foul line */
        if (y > -0.012f && y < 0.012f) return rgb(0.08f, 0.07f, 0.08f);
        float ac = arrow_cov(x, y) + dot_cov(x, y);
        if (ac > 0) {
            ac = bo_minf(ac, 1.0f);
            r = r * (1 - ac) + 0.20f * ac * L;
            g = g * (1 - ac) + 0.08f * ac * L;
            b = b * (1 - ac) + 0.05f * ac * L;
        }
        return rgb(r, g, b);
    }
    if (ax <= BO_KICK_X) {
        /* the gutter: a dark round channel with a bright lip */
        float c = (ax - BO_LANE_HW) / BO_GUTTER_W;
        float s = 0.55f + 0.45f * (1.0f - (2 * c - 1) * (2 * c - 1));
        float k = (0.16f + 0.05f * s) * L;
        if (c < 0.05f) k = 0.42f * L;
        if (c > 0.96f) k = 0.30f * L;
        return rgb(k * 0.95f, k, k * 1.15f);
    }
    if (ax <= BO_KICK_X + 0.10f) {
        /* the capping on top of the divider */
        float k = (ax < BO_KICK_X + 0.012f ? 0.55f : 0.30f) * L;
        return rgb(k, k, k * 1.08f);
    }
    if (ax <= BO_KICK_X + 0.10f + BO_GUTTER_W) {
        float k = 0.10f * L;
        return rgb(k, k, k * 1.1f);
    }
    /* the next lane, in the dark */
    wood(x, y, L * 0.42f, &r, &g, &b);
    return rgb(r, g, b);
}

bool bo_art_bake(bo_art_t *a)
{
    a->tw[0] = BO_TEX_W0;
    a->tw[1] = BO_TEX_W0 / 2;
    a->tw[2] = BO_TEX_W0 / 4;
    for (int l = 0; l < 3; l++) {
        if (!a->tex[l]) a->tex[l] = (uint16_t *)bo_malloc((size_t)a->tw[l] * BO_TEX_ROWS * 2);
        if (!a->tex[l]) return false;
    }
    if (!a->bg) a->bg = (uint16_t *)bo_malloc((size_t)BO_W * BO_H * 2);
    if (!a->bg) return false;
    a->bg_ok = false;
    /* level 0 in plain RGB565 first, the narrower ones averaged from it */
    for (int r = 0; r < BO_TEX_ROWS; r++) {
        float y = TEX_Y0 + ((float)r + 0.5f) * TEX_DY;
        uint16_t *row = a->tex[0] + (size_t)r * BO_TEX_W0;
        for (int c = 0; c < BO_TEX_W0; c++) {
            float x = TEX_X0 + ((float)c + 0.5f) * TEX_DX0;
            row[c] = tex_px(x, y);
        }
        for (int l = 1; l < 3; l++) {
            const uint16_t *src = l == 1 ? row : a->tex[1] + (size_t)r * a->tw[1];
            uint16_t *dst = a->tex[l] + (size_t)r * a->tw[l];
            for (int c = 0; c < a->tw[l]; c++) dst[c] = mix(src[2 * c], src[2 * c + 1], 16);
        }
    }
    /* then all of it to the panel's order */
    for (int l = 0; l < 3; l++) {
        size_t n = (size_t)a->tw[l] * BO_TEX_ROWS;
        for (size_t i = 0; i < n; i++) a->tex[l][i] = be(a->tex[l][i]);
    }
    return true;
}

static void mask_free(bo_mask_t *m)
{
    free(m->a);
    m->a = NULL;
}

void bo_art_free(bo_art_t *a)
{
    for (int l = 0; l < 3; l++) {
        free(a->tex[l]);
        a->tex[l] = NULL;
    }
    free(a->bg);
    a->bg = NULL;
    for (int i = 0; i < 13; i++) mask_free(&a->mark[i]);
    for (int i = 0; i < 10; i++) {
        mask_free(&a->tot[i]);
        mask_free(&a->big[i]);
    }
    for (int i = 0; i < BO_MSG_N; i++) mask_free(&a->msg[i]);
    for (int i = 0; i < BO_HINT_N; i++) mask_free(&a->hint[i]);
    for (int i = 0; i < BO_WORD_N; i++) mask_free(&a->word[i]);
}

/* --------------------------------------------------------------------------
 * The background: floor, side walls, pit, curtain, masking unit
 * -------------------------------------------------------------------------- */

/* a kickback wall's six colours at one depth: dark foot, three bands of
 * panel up the height, a brass line and the cap */
static void wall_palette(float y, uint16_t *pal)
{
    float L = light_at(y) * 0.85f;
    pal[0] = be(rgb(0.08f * L, 0.05f * L, 0.03f * L));
    for (int k = 0; k < 3; k++) {
        float f = 0.86f + 0.07f * (float)k;
        pal[1 + k] = be(rgb(0.34f * L * f, 0.19f * L * f, 0.10f * L * f));
    }
    pal[4] = be(rgb(0.55f * L, 0.42f * L, 0.22f * L));
    pal[5] = be(rgb(0.50f * L, 0.47f * L, 0.45f * L));
}

static inline uint16_t wall_px(const uint16_t *pal, float z)
{
    if (z > WALL_H - 0.035f) return pal[5];
    if (z < 0.025f) return pal[0];
    if (z > 0.30f && z < 0.33f) return pal[4];
    return pal[z < 0.2f ? 1 : (z < 0.42f ? 2 : 3)];
}

/* The back plane, past the pit: the curtain, the masking unit's row of
 * lamps, its panel. Every pixel of it is a row's colour (its height) times a
 * column's pattern (folds, bulbs, a wave), so a row is a palette of 16
 * built once and a column is an index into it. */
enum { BK_OURS, BK_GAP, BK_NEXT };

static void back_palette(float z, float k, uint16_t *pal)
{
    for (int i = 0; i < 16; i++) {
        float f = (float)i / 15.0f;
        float r, g, b;
        if (z < CURTAIN) {
            float fold = 0.80f + 0.20f * f;
            float glow = 0.04f + 0.10f * bo_clampf((z - 0.35f) / 0.4f, 0, 1);
            r = glow * 0.55f * fold;
            g = glow * 0.60f * fold;
            b = glow * 1.30f * fold;
        } else if (z < STRIP) {
            float bulb = 0.70f + 0.30f * f;
            r = 1.00f * bulb;
            g = 0.90f * bulb;
            b = 0.70f * bulb;
        } else {
            float u = bo_clampf((z - STRIP) / 1.1f, 0, 1);
            r = (0.10f + 0.10f * f) * (1 - u);
            g = (0.10f + 0.03f * f) * (1 - u);
            b = (0.30f + 0.10f * f) * (1 - u * 0.7f);
        }
        pal[i] = be(rgb(r * k, g * k, b * k));
    }
}

static void render_bg(bo_art_t *a, const bo_cam_t *c, uint16_t *out)
{
    float *X = a->colx, *dzw = a->dzw;
    uint8_t *cls = a->cls, *fold = a->fold, *bulb = a->bulb, *wave = a->wave;
    float dzb = BO_PIT_END - c->cy;
    for (int col = 0; col < BO_W; col++) {
        X[col] = ((float)col + 0.5f - c->ccol) / c->F;
        float x3 = c->cx + X[col] * dzb, ax = bo_absf(x3);
        cls[col] = ax <= BO_KICK_X + 0.06f ? BK_OURS : (ax < BO_KICK_X + 0.14f ? BK_GAP : BK_NEXT);
        fold[col] = (uint8_t)(7.5f + 7.5f * sinf(x3 * 46.0f));
        bulb[col] = (uint8_t)(7.5f + 7.5f * cosf(x3 * 40.0f));
        wave[col] = (uint8_t)(7.5f + 7.5f * sinf(x3 * 3.0f));
        /* where this column's ray meets a kickback wall, if it does */
        float side = X[col] > 0 ? 1.0f : -1.0f;
        float d = bo_absf(X[col]) > 1e-5f ? (side * BO_KICK_X - c->cx) / X[col] : -1;
        float yw = c->cy + d;
        dzw[col] = (d > 0.25f && yw >= BO_KICK_START && yw <= BO_PIT_END) ? d : -1;
        if (dzw[col] > 0) wall_palette(yw, a->wallpal[col]);
    }
    uint16_t pal_ours[16], pal_next[16], gap = be(rgb(0.02f, 0.02f, 0.02f)), next_low = be(rgb(0.02f, 0.02f, 0.03f));
    for (int r = 0; r < BO_H; r++) {
        uint16_t *row = out + (size_t)r * BO_W;
        float t = (float)r + 0.5f - c->hz;
        float dz = t > 0 ? c->F * c->h / t : 1e9f;
        float y = c->cy + dz;
        if (y > BO_PIT_END) {
            /* the back plane: one height per row */
            float z3 = c->h - t * dzb / c->F;
            back_palette(z3, 1.0f, pal_ours);
            back_palette(z3, 0.45f, pal_next);
            const uint8_t *pat = z3 < CURTAIN ? fold : (z3 < STRIP ? bulb : wave);
            bool low = z3 < CURTAIN;
            for (int col = 0; col < BO_W; col++) {
                uint8_t k = cls[col];
                if (k == BK_OURS) row[col] = pal_ours[pat[col]];
                else if (k == BK_GAP || (low && k == BK_NEXT)) row[col] = low ? next_low : gap;
                else row[col] = pal_next[pat[col]];
            }
        } else {
            float px = dz / c->F;                    /* metres a pixel */
            int lv = px < TEX_DX0 * 1.4f ? 0 : (px < TEX_DX0 * 2.8f ? 1 : 2);
            int w = a->tw[lv];
            float dxl = TEX_DX0 * (float)(1 << lv);
            int tr = (int)((y - TEX_Y0) / TEX_DY);
            if (tr < 0) tr = 0;
            if (tr >= BO_TEX_ROWS) tr = BO_TEX_ROWS - 1;
            const uint16_t *tex = a->tex[lv] + (size_t)tr * w;
            float u0f = (c->cx + X[0] * dz - TEX_X0) / dxl;
            float duf = px / dxl;
            int32_t u = (int32_t)(u0f * 65536.0f), du = (int32_t)(duf * 65536.0f);
            /* the columns where the texture is inside its width */
            int c0 = 0, c1 = BO_W - 1;
            if (u < 0) c0 = du > 0 ? (int)((-u + du - 1) / du) : BO_W;
            int32_t umax = (int32_t)(w - 1) << 16;
            int32_t ulast = u + du * (BO_W - 1);
            if (ulast > umax && du > 0) c1 = (int)((umax - u) / du);
            if (c0 > BO_W) c0 = BO_W;
            if (c1 > BO_W - 1) c1 = BO_W - 1;
            uint16_t left = tex[0], right = tex[w - 1];
            for (int col = 0; col < c0 && col < BO_W; col++) row[col] = left;
            int32_t uu = u + du * c0;
            for (int col = c0; col <= c1; col++) {
                row[col] = tex[uu >> 16];
                uu += du;
            }
            for (int col = c1 + 1; col < BO_W; col++) row[col] = right;
        }
        /* the kickback walls, in front of whatever is past them */
        if (t <= 0) continue;
        float kt = t / c->F;
        for (int col = 0; col < BO_W; col++) {
            float d = dzw[col];
            if (d < 0) continue;
            float z3 = c->h - kt * d;
            if (z3 < 0 || z3 > WALL_H) continue;
            row[col] = wall_px(a->wallpal[col], z3);
        }
    }
}

/* --------------------------------------------------------------------------
 * Shapes
 * -------------------------------------------------------------------------- */

typedef struct {
    uint16_t *fb;
    int clip_bottom;                    /* rows at or below this are not drawn */
} surf_t;

/* a soft dark ellipse on the floor */
static void shadow(surf_t *s, float cx, float cy, float rx, float ry, float k)
{
    if (rx < 0.6f || ry < 0.3f || k <= 0) return;
    int y0 = (int)(cy - ry), y1 = (int)(cy + ry + 1);
    int x0 = (int)(cx - rx), x1 = (int)(cx + rx + 1);
    if (y0 < 0) y0 = 0;
    if (y1 > s->clip_bottom) y1 = s->clip_bottom;
    if (x0 < 0) x0 = 0;
    if (x1 > BO_W) x1 = BO_W;
    float irx = 1.0f / rx, iry = 1.0f / ry;
    for (int y = y0; y < y1; y++) {
        float dy = ((float)y + 0.5f - cy) * iry;
        uint16_t *row = s->fb + (size_t)y * BO_W;
        for (int x = x0; x < x1; x++) {
            float dx = ((float)x + 0.5f - cx) * irx;
            float d = dx * dx + dy * dy;
            if (d >= 1) continue;
            int keep = 32 - (int)((1 - d) * k * 32.0f);
            if (keep < 32) wr(row + x, dim(rd(row + x), keep));
        }
    }
}

/* a filled disc, its colour from a shading table by the coordinate across
 * the axis (px, py): a slice of a pin */
static void slice(surf_t *s, float cx, float cy, float R, float px, float py, const uint16_t *pal, const uint8_t *lut,
                  int alpha)
{
    if (R < 0.5f) R = 0.5f;
    int y0 = (int)(cy - R - 1), y1 = (int)(cy + R + 2);
    if (y0 < 0) y0 = 0;
    if (y1 > s->clip_bottom) y1 = s->clip_bottom;
    float iR = 1.0f / R;
    for (int y = y0; y < y1; y++) {
        float dy = (float)y + 0.5f - cy;
        float hw2 = R * R - dy * dy;
        if (hw2 < -R) continue;
        float hw = hw2 > 0 ? sqrtf(hw2) : 0;
        int x0 = (int)(cx - hw - 1), x1 = (int)(cx + hw + 2);
        if (x0 < 0) x0 = 0;
        if (x1 > BO_W) x1 = BO_W;
        uint16_t *row = s->fb + (size_t)y * BO_W;
        for (int x = x0; x < x1; x++) {
            float dx = (float)x + 0.5f - cx;
            float edge = hw + 0.5f - bo_absf(dx);
            if (edge <= 0) continue;
            float ac = (dx * px + dy * py) * iR;
            int li = (int)((ac + 1.0f) * 16.0f);
            if (li < 0) li = 0;
            if (li > 32) li = 32;
            uint16_t col = pal[lut[li]];
            int a = edge >= 1 ? alpha : (int)(edge * (float)alpha);
            blend_px(row + x, col, a);
        }
    }
}

/* the profile of a pin, radius by height, every 1.5 cm */
static const float PROF[27] = {
    0.0258f, 0.0340f, 0.0400f, 0.0455f, 0.0505f, 0.0548f, 0.0580f, 0.0600f, 0.0605f, 0.0600f, 0.0585f, 0.0560f,
    0.0525f, 0.0478f, 0.0420f, 0.0352f, 0.0285f, 0.0240f, 0.0228f, 0.0236f, 0.0262f, 0.0292f, 0.0313f, 0.0318f,
    0.0300f, 0.0250f, 0.0150f,
};

static float prof(float h)
{
    float f = h / 0.015f;
    if (f <= 0) return PROF[0];
    int i = (int)f;
    if (i >= 26) return PROF[26] * bo_clampf(1.0f - (f - 26.0f), 0.2f, 1.0f);
    float u = f - (float)i;
    return PROF[i] + (PROF[i + 1] - PROF[i]) * u;
}

static bool red_band(float h)
{
    return (h > 0.226f && h < 0.240f) || (h > 0.250f && h < 0.264f);
}

/* the light on a cylinder across its axis, for screen axis (ax, ay): an index
 * into a 32-step palette for each of 33 positions across */
static void pin_lut(float ax, float ay, uint8_t *lut)
{
    const float Lx = -0.45f, Ly = -0.55f, Lz = 0.70f;
    float px = -ay, py = ax;
    float k1 = px * Lx + py * Ly;
    for (int i = 0; i <= 32; i++) {
        float ac = (float)i / 16.0f - 1.0f;
        float nz = sqrtf(bo_maxf(0, 1 - ac * ac));
        float d = ac * k1 + nz * Lz;
        float spec = d > 0.88f ? (d - 0.88f) * 5.0f : 0;
        float v = 0.36f + 0.72f * bo_maxf(d, 0) + spec;
        int idx = (int)(v * 24.0f);
        lut[i] = (uint8_t)(idx < 0 ? 0 : (idx > 31 ? 31 : idx));
    }
}

static uint16_t PAL_WHITE[32], PAL_RED[32];
static bool s_pal_ok;

static void palettes(void)
{
    if (s_pal_ok) return;
    for (int i = 0; i < 32; i++) {
        float v = (float)i / 24.0f;
        float w = bo_minf(v, 1.0f), over = bo_maxf(v - 1.0f, 0) * 2.0f;
        PAL_WHITE[i] = rgb(0.90f * w + over + 0.04f, 0.90f * w + over + 0.04f, 0.93f * w + over + 0.07f);
        PAL_RED[i] = rgb(0.85f * w + over, 0.07f * w + over * 0.6f, 0.10f * w + over * 0.6f);
    }
    s_pal_ok = true;
}

/* one pin: its slices, from the end farther from the eye to the nearer */
static void draw_pin(surf_t *s, const bo_cam_t *c, v3 base, v3 axis, int alpha)
{
    float bx, by, bs, tx, ty, ts;
    v3 top = v3_madd(base, axis, BO_PIN_H);
    if (!bo_project(c, base.x, base.y, base.z, &bx, &by, &bs)) return;
    if (!bo_project(c, top.x, top.y, top.z, &tx, &ty, &ts)) return;
    float ax = tx - bx, ay = ty - by;
    float len = sqrtf(ax * ax + ay * ay);
    float sc = (bs + ts) * 0.5f;
    if (by < -40 && ty < -40) return;
    if (bx < -60 && tx < -60) return;
    if (bx > BO_W + 60 && tx > BO_W + 60) return;
    if (len < 0.5f) {
        ax = 0;
        ay = -1;
    } else {
        ax /= len;
        ay /= len;
    }
    uint8_t lut[33];
    pin_lut(ax, ay, lut);
    float px = -ay, py = ax;
    int n = (int)(bo_maxf(len, BO_PIN_H * sc * 0.4f) / 1.3f);
    if (n < 6) n = 6;
    if (n > 60) n = 60;
    /* which end is farther */
    float kb = base.y - base.z * 0.6f, kt = top.y - top.z * 0.6f;
    bool from_top = kt > kb;
    for (int i = 0; i <= n; i++) {
        int k = from_top ? n - i : i;
        float h = BO_PIN_H * (float)k / (float)n;
        v3 p = v3_madd(base, axis, h);
        float sx, sy, ss;
        if (!bo_project(c, p.x, p.y, p.z, &sx, &sy, &ss)) continue;
        float R = prof(h) * ss;
        slice(s, sx, sy, R, px, py, red_band(h) ? PAL_RED : PAL_WHITE, lut, alpha);
    }
}

/* the ball: every pixel's normal turned into the ball's frame */
static void draw_ball(surf_t *s, const bo_cam_t *c, const bo_ball_t *b, int kind, float zoff, int alpha, bool mirror)
{
    float sx, sy, sc;
    float z = mirror ? -b->p.z + 2 * zoff : b->p.z;
    if (!bo_project(c, b->p.x, b->p.y, z, &sx, &sy, &sc)) return;
    float R = BO_BALL_R * sc;
    if (R < 0.6f) R = 0.6f;
    int y0 = (int)(sy - R - 1), y1 = (int)(sy + R + 2);
    if (y0 < 0) y0 = 0;
    if (y1 > s->clip_bottom) y1 = s->clip_bottom;
    int x0 = (int)(sx - R - 1), x1 = (int)(sx + R + 2);
    if (x0 < 0) x0 = 0;
    if (x1 > BO_W) x1 = BO_W;
    float dr = (float)((bo_ball_col[kind] [0] >> 16) & 0xFF) / 255.0f, dg = (float)((bo_ball_col[kind][0] >> 8) & 0xFF) / 255.0f,
          db = (float)(bo_ball_col[kind][0] & 0xFF) / 255.0f;
    float lr = (float)((bo_ball_col[kind][1] >> 16) & 0xFF) / 255.0f, lg = (float)((bo_ball_col[kind][1] >> 8) & 0xFF) / 255.0f,
          lb = (float)(bo_ball_col[kind][1] & 0xFF) / 255.0f;
    const m3 *M = &b->rot;
    /* the holes, in the ball's frame */
    static const float HOLE[3][3] = { { -0.17f, 0.12f, 0.978f }, { 0.17f, 0.12f, 0.978f }, { 0.0f, -0.30f, 0.954f } };
    const float Lx = -0.45f, Ly = -0.55f, Lz = 0.70f;
    const float Hx = -0.24f, Hy = -0.30f, Hz = 0.92f;   /* half-way to the eye */
    float iR = 1.0f / R;
    for (int y = y0; y < y1; y++) {
        float ny = ((float)y + 0.5f - sy) * iR;
        uint16_t *row = s->fb + (size_t)y * BO_W;
        for (int x = x0; x < x1; x++) {
            float nx = ((float)x + 0.5f - sx) * iR;
            float d2 = nx * nx + ny * ny;
            if (d2 >= 1.0f + 2.0f * iR) continue;
            float edge = (1.0f - sqrtf(d2)) * R + 0.5f;
            if (edge <= 0) continue;
            float nz = d2 < 1 ? sqrtf(1 - d2) : 0;
            /* to the world (x right, y down the lane, z up), then the ball's */
            float wx = nx, wy = -nz, wz = -ny;
            if (mirror) wz = -wz;
            float bx = M->m[0][0] * wx + M->m[1][0] * wy + M->m[2][0] * wz;
            float by = M->m[0][1] * wx + M->m[1][1] * wy + M->m[2][1] * wz;
            float bz = M->m[0][2] * wx + M->m[1][2] * wy + M->m[2][2] * wz;
            /* a swirl */
            float t = 3.1f * bx + 2.4f * by * bz + 3.7f * bz + 1.9f * bx * by + 2.6f * by * by * by;
            float f = t - floorf(t);
            float sw = bo_absf(f - 0.5f) * 2.0f;
            sw = sw * sw * sw;
            float r = dr + (lr - dr) * sw, g = dg + (lg - dg) * sw, bb = db + (lb - db) * sw;
            /* the holes */
            for (int k = 0; k < 3; k++) {
                float hd = bx * HOLE[k][0] + by * HOLE[k][1] + bz * HOLE[k][2];
                float lim = k == 2 ? 0.990f : 0.9935f;
                if (hd > lim) {
                    float rim = (hd - lim) / (1.0f - lim);
                    float kk = rim < 0.25f ? 0.45f : 0.05f;
                    r *= kk;
                    g *= kk;
                    bb *= kk;
                }
            }
            float dif = nx * Lx + ny * Ly + nz * Lz;
            float hh = nx * Hx + ny * Hy + nz * Hz;
            float spec = hh > 0.93f ? (hh - 0.93f) * 14.0f : 0;
            spec = spec * spec;
            float lum = 0.28f + 0.85f * bo_maxf(dif, 0);
            float rim = nz < 0.25f ? 0.75f + nz : 1.0f;
            uint16_t col = rgb(r * lum * rim + spec, g * lum * rim + spec, bb * lum * rim + spec);
            int a = edge >= 1 ? alpha : (int)(edge * (float)alpha);
            blend_px(row + x, col, a);
        }
    }
}

/* --------------------------------------------------------------------------
 * The scene
 * -------------------------------------------------------------------------- */

typedef struct {
    float key;
    int   what;                         /* 0..9 a pin, 10 the ball */
} item_t;

static int item_cmp(const void *a, const void *b)
{
    float ka = ((const item_t *)a)->key, kb = ((const item_t *)b)->key;
    return ka < kb ? 1 : (ka > kb ? -1 : 0);
}

static int edge_row(const bo_cam_t *c, float y)
{
    float dz = y - c->cy;
    if (dz <= 0.25f) return BO_H;
    int r = (int)(c->hz + c->h * c->F / dz);
    return r < 0 ? 0 : (r > BO_H ? BO_H : r);
}

static void pin_pose(const bo_pin_t *p, float lift, v3 *base, v3 *axis)
{
    *axis = p->a;
    *base = v3_madd(p->p, p->a, -BO_PIN_COM);
    base->z += lift;
}

static void scene(bo_art_t *a, const bo_view_t *v, uint16_t *fb)
{
    const bo_cam_t *c = &v->cam;
    const bo_phys_t *ph = v->ph;
    surf_t s = { fb, BO_H };
    int deck_row = edge_row(c, BO_DECK_END);

    /* reflections on the lane (the oil shows them best) */
    for (int i = 0; i < 10; i++) {
        const bo_pin_t *p = &ph->pin[i];
        if (p->gone) continue;
        v3 base, axis;
        pin_pose(p, (v->lift_mask >> i) & 1 ? v->lift_z : 0, &base, &axis);
        if (base.y > BO_OIL_END || base.z < -0.02f || base.z > 0.25f) continue;
        v3 mb = v3_make(base.x, base.y, -base.z), ma = v3_make(axis.x, axis.y, -axis.z);
        draw_pin(&s, c, mb, ma, 7);
    }
    if (v->show_ball && !ph->ball.pit && !ph->ball.gutter) draw_ball(&s, c, &ph->ball, v->ball_kind, 0, ph->ball.p.y < BO_OIL_END ? 6 : 4, true);

    /* shadows */
    for (int i = 0; i < 10; i++) {
        const bo_pin_t *p = &ph->pin[i];
        if (p->gone) continue;
        v3 base, axis;
        pin_pose(p, (v->lift_mask >> i) & 1 ? v->lift_z : 0, &base, &axis);
        for (int k = 0; k < 3; k++) {
            static const float HS[3] = { 0.05f, 0.13f, 0.30f }, RS[3] = { 0.050f, 0.070f, 0.035f };
            v3 q = v3_madd(base, axis, HS[k]);
            float fz = bo_floor_z(q.x, q.y);
            if (q.y > BO_DECK_END) continue;
            float sx, sy, sc;
            if (!bo_project(c, q.x, q.y, fz, &sx, &sy, &sc)) continue;
            float hgt = q.z - fz;
            float k2 = 0.42f * bo_clampf(1.0f - hgt / 0.9f, 0, 1);
            float dzq = q.y - c->cy;
            shadow(&s, sx, sy, RS[k] * sc * 1.3f, RS[k] * sc * (c->h - fz) / dzq * 1.3f, k2);
        }
    }
    if (v->show_ball && !ph->ball.pit) {
        const bo_ball_t *b = &ph->ball;
        float fz = bo_floor_z(b->p.x, b->p.y), sx, sy, sc;
        if (bo_project(c, b->p.x, b->p.y, fz, &sx, &sy, &sc)) {
            float dzb = b->p.y - c->cy;
            shadow(&s, sx, sy, 0.11f * sc, 0.11f * sc * (c->h - fz) / dzb, 0.5f);
        }
    }

    /* the pins and the ball, back to front */
    item_t it[11];
    int n = 0;
    for (int i = 0; i < 10; i++) {
        if (ph->pin[i].gone) continue;
        it[n].key = ph->pin[i].p.y;
        it[n].what = i;
        n++;
    }
    if (v->show_ball) {
        it[n].key = ph->ball.p.y;
        it[n].what = 10;
        n++;
    }
    qsort(it, (size_t)n, sizeof it[0], item_cmp);
    for (int k = 0; k < n; k++) {
        if (it[k].what == 10) {
            const bo_ball_t *b = &ph->ball;
            s.clip_bottom = b->p.y > BO_DECK_END && b->p.z < BO_BALL_R ? deck_row : BO_H;
            draw_ball(&s, c, b, v->ball_kind, 0, 32, false);
        } else {
            int i = it[k].what;
            const bo_pin_t *p = &ph->pin[i];
            v3 base, axis;
            pin_pose(p, (v->lift_mask >> i) & 1 ? v->lift_z : 0, &base, &axis);
            s.clip_bottom = p->p.y > BO_DECK_END && base.z < 0.0f ? deck_row : BO_H;
            draw_pin(&s, c, base, axis, 32);
        }
    }
    s.clip_bottom = BO_H;

    /* the pinsetter's sweep bar */
    if (v->sweep_z >= 0) {
        float x0, y0, s0, x1, y1, s1;
        if (bo_project(c, -BO_KICK_X, v->sweep_y, v->sweep_z + 0.10f, &x0, &y0, &s0) &&
            bo_project(c, BO_KICK_X, v->sweep_y, v->sweep_z, &x1, &y1, &s1)) {
            int ya = (int)y0, yb = (int)y1;
            int xa = (int)x0, xb = (int)x1;
            if (ya < 0) ya = 0;
            if (yb > BO_H) yb = BO_H;
            if (xa < 0) xa = 0;
            if (xb > BO_W) xb = BO_W;
            for (int y = ya; y < yb; y++) {
                float u = (float)(y - (int)y0) / bo_maxf((float)((int)y1 - (int)y0), 1);
                uint16_t col = rgb(0.20f + 0.25f * (1 - u), 0.21f + 0.25f * (1 - u), 0.24f + 0.25f * (1 - u));
                if (u > 0.4f && u < 0.55f) col = hex565(0xF5A623);
                for (int x = xa; x < xb; x++) wr(fb + (size_t)y * BO_W + x, col);
            }
        }
    }
}

/* --------------------------------------------------------------------------
 * Overlays
 * -------------------------------------------------------------------------- */

static void fill_rect(uint16_t *fb, int x, int y, int w, int h, uint16_t col, int a)
{
    if (x < 0) {
        w += x;
        x = 0;
    }
    if (y < 0) {
        h += y;
        y = 0;
    }
    if (x + w > BO_W) w = BO_W - x;
    if (y + h > BO_H) h = BO_H - y;
    for (int j = 0; j < h; j++) {
        uint16_t *row = fb + (size_t)(y + j) * BO_W + x;
        if (a >= 32)
            for (int i = 0; i < w; i++) wr(row + i, col);
        else
            for (int i = 0; i < w; i++) wr(row + i, mix(rd(row + i), col, a));
    }
}

static void mask_draw(uint16_t *fb, const bo_mask_t *m, int x, int y, uint16_t col, int alpha)
{
    if (!m->a) return;
    for (int j = 0; j < m->h; j++) {
        int yy = y + j;
        if (yy < 0 || yy >= BO_H) continue;
        const uint8_t *src = m->a + (size_t)j * m->w;
        uint16_t *row = fb + (size_t)yy * BO_W;
        for (int i = 0; i < m->w; i++) {
            int xx = x + i;
            if (xx < 0 || xx >= BO_W || !src[i]) continue;
            int a = (src[i] * alpha) >> 8;
            blend_px(row + xx, col, a);
        }
    }
}

/* a word with a dark edge, so it reads on wood and on black */
static void mask_shadowed(uint16_t *fb, const bo_mask_t *m, int x, int y, uint16_t col, int alpha)
{
    uint16_t k = 0;
    mask_draw(fb, m, x + 1, y + 2, k, alpha * 3 / 4);
    mask_draw(fb, m, x - 1, y + 1, k, alpha / 2);
    mask_draw(fb, m, x, y, col, alpha);
}

/* the big words: a gradient from c1 at the top to c2 at the bottom */
static void mask_grad(uint16_t *fb, const bo_mask_t *m, int x, int y, uint16_t c1, uint16_t c2, int alpha)
{
    if (!m->a) return;
    mask_draw(fb, m, x + 2, y + 3, 0, alpha * 3 / 4);
    for (int j = 0; j < m->h; j++) {
        int yy = y + j;
        if (yy < 0 || yy >= BO_H) continue;
        uint16_t col = mix(c1, c2, j * 32 / (m->h > 1 ? m->h - 1 : 1));
        const uint8_t *src = m->a + (size_t)j * m->w;
        uint16_t *row = fb + (size_t)yy * BO_W;
        for (int i = 0; i < m->w; i++) {
            int xx = x + i;
            if (xx < 0 || xx >= BO_W || !src[i]) continue;
            blend_px(row + xx, col, (src[i] * alpha) >> 8);
        }
    }
}

static void ring(uint16_t *fb, float cx, float cy, float r, float w, uint16_t col, int alpha, float frac)
{
    int y0 = (int)(cy - r - w - 1), y1 = (int)(cy + r + w + 2);
    int x0 = (int)(cx - r - w - 1), x1 = (int)(cx + r + w + 2);
    if (y0 < 0) y0 = 0;
    if (y1 > BO_H) y1 = BO_H;
    if (x0 < 0) x0 = 0;
    if (x1 > BO_W) x1 = BO_W;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            float dx = (float)x + 0.5f - cx, dy = (float)y + 0.5f - cy;
            float d = sqrtf(dx * dx + dy * dy);
            float e = w * 0.5f + 0.5f - bo_absf(d - r);
            if (e <= 0) continue;
            if (frac < 1.0f) {
                /* clockwise from the top */
                float ang = atan2f(dx, -dy);
                if (ang < 0) ang += 2 * BO_PI;
                if (ang > frac * 2 * BO_PI) continue;
            }
            int a = e >= 1 ? alpha : (int)(e * (float)alpha);
            blend_px(fb + (size_t)y * BO_W + x, col, a);
        }
}

static void disc(uint16_t *fb, float cx, float cy, float r, uint16_t col, int alpha)
{
    int y0 = (int)(cy - r - 1), y1 = (int)(cy + r + 2);
    int x0 = (int)(cx - r - 1), x1 = (int)(cx + r + 2);
    if (y0 < 0) y0 = 0;
    if (y1 > BO_H) y1 = BO_H;
    if (x0 < 0) x0 = 0;
    if (x1 > BO_W) x1 = BO_W;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            float dx = (float)x + 0.5f - cx, dy = (float)y + 0.5f - cy;
            float e = r + 0.5f - sqrtf(dx * dx + dy * dy);
            if (e <= 0) continue;
            int a = e >= 1 ? alpha : (int)(e * (float)alpha);
            blend_px(fb + (size_t)y * BO_W + x, col, a);
        }
}

static void tri(uint16_t *fb, float x0, float y0, float x1, float y1, float x2, float y2, uint16_t col, int alpha)
{
    int ya = (int)bo_minf(y0, bo_minf(y1, y2)), yb = (int)bo_maxf(y0, bo_maxf(y1, y2)) + 1;
    int xa = (int)bo_minf(x0, bo_minf(x1, x2)), xb = (int)bo_maxf(x0, bo_maxf(x1, x2)) + 1;
    if (ya < 0) ya = 0;
    if (yb > BO_H) yb = BO_H;
    if (xa < 0) xa = 0;
    if (xb > BO_W) xb = BO_W;
    float d = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);
    if (bo_absf(d) < 1e-3f) return;
    for (int y = ya; y < yb; y++)
        for (int x = xa; x < xb; x++) {
            float px = (float)x + 0.5f, py = (float)y + 0.5f;
            float w0 = ((x1 - px) * (y2 - py) - (x2 - px) * (y1 - py)) / d;
            float w1 = ((x2 - px) * (y0 - py) - (x0 - px) * (y2 - py)) / d;
            float w2 = 1 - w0 - w1;
            if (w0 < 0 || w1 < 0 || w2 < 0) continue;
            blend_px(fb + (size_t)y * BO_W + x, col, alpha);
        }
}

static const bo_mask_t *mark_mask(const bo_art_t *a, char m)
{
    if (m >= '0' && m <= '9') return &a->mark[m - '0'];
    if (m == 'X') return &a->mark[10];
    if (m == '/') return &a->mark[11];
    if (m == '-') return &a->mark[12];
    return NULL;
}

static void number(uint16_t *fb, const bo_mask_t *dig, int value, int cx, int y, uint16_t col, int alpha)
{
    char buf[8];
    int n = 0;
    if (value == 0) buf[n++] = 0;
    while (value > 0 && n < 7) {
        buf[n++] = (char)(value % 10);
        value /= 10;
    }
    int w = 0;
    for (int i = 0; i < n; i++) w += dig[(int)buf[i]].w - 1;
    int x = cx - w / 2;
    for (int i = n - 1; i >= 0; i--) {
        mask_draw(fb, &dig[(int)buf[i]], x, y, col, alpha);
        x += dig[(int)buf[i]].w - 1;
    }
}

/* the scoresheet across the top, over the masking unit */
static void sheet(bo_art_t *a, const bo_view_t *v, uint16_t *fb)
{
    const bo_score_t *sc = v->sc;
    const int X0 = 14, Y0 = 14, FW = 31, F10 = 61, RH1 = 18, RH2 = 24;
    uint16_t line = hex565(0x8A8FA8), bgc = hex565(0x0B0E1C), hl = hex565(0xFFB547), txt = hex565(0xF4F1EA);
    fill_rect(fb, X0, Y0, 9 * FW + F10, RH1 + RH2, bgc, 24);
    for (int f = 0; f < 10; f++) {
        int x = X0 + f * FW, w = f == 9 ? F10 : FW;
        bool cur = f == v->cur_frame && !sc->over;
        if (cur) fill_rect(fb, x + 1, Y0 + 1, w - 1, RH1 + RH2 - 1, hex565(0x3A2A08), 20);
        /* the frame's lines */
        fill_rect(fb, x, Y0, 1, RH1 + RH2, line, 20);
        fill_rect(fb, x, Y0 + RH1, w, 1, line, 12);
        int cells = f == 9 ? 3 : 2;
        int cw = f == 9 ? 20 : 15;
        for (int k = 0; k < cells; k++) {
            int cx0 = x + w - (cells - k) * cw;
            if (k > 0 || f == 9) fill_rect(fb, cx0, Y0, 1, RH1, line, 12);
            char m = bo_score_mark(sc, f, k);
            const bo_mask_t *mm = mark_mask(a, m);
            if (!mm || !mm->a) continue;
            uint16_t col = m == 'X' ? hex565(0xFF5A4E) : (m == '/' ? hex565(0x4FC3FF) : txt);
            mask_draw(fb, mm, cx0 + (cw - mm->w) / 2 + 1, Y0 + (RH1 - mm->h) / 2 + 1, col, 256);
            if (k == 0 && sc->fr_split[f] && m >= '1' && m <= '9')
                ring(fb, (float)cx0 + (float)cw * 0.5f + 0.5f, (float)Y0 + (float)RH1 * 0.5f + 0.5f, 7.5f, 1.2f,
                     hex565(0xFF5A4E), 28, 1.0f);
        }
        int t = bo_score_frame_total(sc, f);
        if (t >= 0) {
            /* three digits do not fit a frame in the bigger size */
            const bo_mask_t *dg = t >= 100 && f < 9 ? a->mark : a->tot;
            number(fb, dg, t, x + w / 2 + 1, Y0 + RH1 + (RH2 - dg[0].h) / 2 + 1, txt, 256);
        }
        if (cur) {
            fill_rect(fb, x, Y0, w + 1, 2, hl, 32);
            fill_rect(fb, x, Y0 + RH1 + RH2 - 2, w + 1, 2, hl, 32);
            fill_rect(fb, x, Y0, 2, RH1 + RH2, hl, 32);
            fill_rect(fb, x + w - 1, Y0, 2, RH1 + RH2, hl, 32);
        }
    }
    fill_rect(fb, X0 + 9 * FW + F10, Y0, 1, RH1 + RH2, line, 20);
    fill_rect(fb, X0, Y0, 9 * FW + F10, 1, line, 20);
    fill_rect(fb, X0, Y0 + RH1 + RH2, 9 * FW + F10, 1, line, 20);
}

/* which pins stand, as seen from behind */
static void pin_map(const bo_view_t *v, uint16_t *fb)
{
    const float cx = 326, cy = 98;
    for (int i = 0; i < 10; i++) {
        float x = cx + bo_pin_spot[i][0] * 52.0f;
        float y = cy - (bo_pin_spot[i][1] - BO_HEAD_Y) * 44.0f;
        if (v->map_mask & (1 << i)) {
            disc(fb, x, y, 4.2f, 0, 20);
            disc(fb, x, y, 3.6f, hex565(0xF4F1EA), 32);
        } else {
            ring(fb, x, y, 3.4f, 1.0f, hex565(0x9AA0B8), 18, 1.0f);
        }
    }
}

static void aim(const bo_view_t *v, uint16_t *fb)
{
    const bo_cam_t *c = &v->cam;
    float x0 = v->aim_x, y0 = 0.25f;
    float dx = v->target_x - x0, dy = ARROW_Y - y0;
    float l = sqrtf(dx * dx + dy * dy);
    dx /= l;
    dy /= l;
    /* a dotted line down the lane, fading out */
    for (int k = 1; k < 40; k++) {
        float d = 0.45f * (float)k + 0.15f;
        float x = x0 + dx * d, y = y0 + dy * d;
        if (y > BO_HEAD_Y - 0.3f) break;
        float sx, sy, sc;
        if (!bo_project(c, x, y, 0.004f, &sx, &sy, &sc)) continue;
        float r = bo_maxf(0.010f * sc, 0.8f);
        int al = (int)(26.0f * (1.0f - y / BO_HEAD_Y)) + 4;
        disc(fb, sx, sy, r, hex565(0xFFF2C8), al);
    }
    /* the mark on the arrows */
    float ax, ay, as, bx, by, bs, tx, ty, ts;
    if (bo_project(c, v->target_x - 0.05f, ARROW_Y - 0.10f, 0.005f, &ax, &ay, &as) &&
        bo_project(c, v->target_x + 0.05f, ARROW_Y - 0.10f, 0.005f, &bx, &by, &bs) &&
        bo_project(c, v->target_x, ARROW_Y + 0.22f, 0.005f, &tx, &ty, &ts)) {
        tri(fb, ax - 2, ay + 2, bx + 2, by + 2, tx, ty - 3, 0, 14);
        tri(fb, ax, ay, bx, by, tx, ty, hex565(0xFF9F0A), 30);
    }
}

void bo_render(bo_art_t *a, const bo_view_t *v, uint16_t *fb)
{
    palettes();
    const bo_cam_t *c = &v->cam;
    if (v->cam_still) {
        if (!a->bg_ok || memcmp(&a->bg_cam, c, sizeof *c) != 0) {
            render_bg(a, c, a->bg);
            a->bg_cam = *c;
            a->bg_ok = true;
        }
        memcpy(fb, a->bg, (size_t)BO_W * BO_H * 2);
    } else {
        render_bg(a, c, fb);
        a->bg_ok = false;
    }

    if (v->show_aim && !v->no_hud) aim(v, fb);
    scene(a, v, fb);

    /* around the ball: holding it (hand), or the wrist's window */
    if (v->armed != BO_ARM_NONE && v->show_ball) {
        const bo_ball_t *b = &v->ph->ball;
        float sx, sy, sc;
        if (bo_project(c, b->p.x, b->p.y, b->p.z, &sx, &sy, &sc)) {
            float R = BO_BALL_R * sc;
            if (v->armed == BO_ARM_HAND) {
                float pulse = 0.5f + 0.5f * sinf(v->arm_t * 9.0f);
                ring(fb, sx, sy, R + 7 + 3 * pulse, 3.0f, hex565(0x30D158), 18 + (int)(12 * pulse), 1.0f);
            } else if (v->armed == BO_ARM_WRIST) {
                ring(fb, sx, sy, R + 8, 2.0f, hex565(0x1B4D2A), 24, 1.0f);
                ring(fb, sx, sy, R + 8, 4.0f, hex565(0xFFB547), 30, v->arm_left);
            } else if (v->armed == BO_ARM_FINGER) {
                ring(fb, sx, sy, R + 6, 2.0f, hex565(0x4FC3FF), 24, 1.0f);
            }
        }
    }

    if (!v->no_hud) sheet(a, v, fb);
    if (v->show_map && !v->no_hud) pin_map(v, fb);

    /* the speed, in the corner, while it rolls */
    if (v->kmh > 0) {
        const bo_mask_t *w = &a->word[BO_WORD_KMH];
        int k = (int)(v->kmh + 0.5f);
        int y = 398;
        int wx = 300 - (w->w > 0 ? w->w : 30) / 2;
        uint16_t col = hex565(0xF4F1EA);
        fill_rect(fb, 248, y - 4, 104, 30, 0, 14);
        number(fb, a->tot, k, 268, y, col, 256);
        mask_shadowed(fb, w, wx + 18, y + 4, hex565(0xB8BCCF), 256);
    }

    /* the big word */
    if (v->msg != BO_MSG_NONE) {
        float t = v->msg_t;
        int alpha = t < 0.12f ? (int)(t / 0.12f * 256) : 256;
        float rise = t < 0.25f ? (1.0f - t / 0.25f) : 0;
        int yb = 66 + (int)(rise * rise * 26);
        if (v->msg == BO_MSG_COUNT) {
            const bo_mask_t *w = &a->word[v->count == 1 ? BO_WORD_ONEPIN : BO_WORD_PINS];
            int cw = 0;
            int n = v->count;
            int dg[2], nd = 0;
            if (n >= 10) dg[nd++] = n / 10;
            dg[nd++] = n % 10;
            for (int i = 0; i < nd; i++) cw += a->big[dg[i]].w;
            int x = BO_W / 2 - cw / 2;
            for (int i = 0; i < nd; i++) {
                mask_grad(fb, &a->big[dg[i]], x, yb, hex565(0xFFFFFF), hex565(0xC9D3FF), alpha);
                x += a->big[dg[i]].w;
            }
            mask_shadowed(fb, w, BO_W / 2 - w->w / 2, yb + a->big[0].h - 2, hex565(0xE8EAF5), alpha);
        } else {
            const bo_mask_t *m = &a->msg[v->msg];
            uint16_t c1 = hex565(0xFFE9A8), c2 = hex565(0xFF7A1A);
            if (v->msg == BO_MSG_SPARE) {
                c1 = hex565(0xC8F1FF);
                c2 = hex565(0x2A9DFF);
            } else if (v->msg == BO_MSG_SPLIT || v->msg == BO_MSG_GUTTER || v->msg == BO_MSG_MISS) {
                c1 = hex565(0xFFD0D0);
                c2 = hex565(0xE0303A);
            }
            mask_grad(fb, m, BO_W / 2 - m->w / 2, yb, c1, c2, alpha);
        }
    }

    /* the line at the bottom */
    if (v->hint != BO_HINT_NONE) {
        const bo_mask_t *m = &a->hint[v->hint];
        int alpha = v->hint_t < 0.2f ? (int)(v->hint_t / 0.2f * 256) : 256;
        int y = 414;
        if (m->a) {
            fill_rect(fb, BO_W / 2 - m->w / 2 - 10, y - 3, m->w + 20, m->h + 6, 0, (alpha * 16) >> 8);
            mask_shadowed(fb, m, BO_W / 2 - m->w / 2, y, hex565(0xF4F1EA), alpha);
        }
    }

    if (v->fade > 0.001f) {
        int k = 32 - (int)(bo_clampf(v->fade, 0, 1) * 32.0f);
        for (int i = 0; i < BO_W * BO_H; i++) wr(fb + i, dim(rd(fb + i), k));
    }
}
