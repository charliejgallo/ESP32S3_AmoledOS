/*
 * VUELOS - pixels: what the radar draws by hand into its RGB565 frame.
 *
 * The rings, the compass and the labels go through LVGL's drawing (once for
 * the background, the labels every frame); what moves is drawn here, with
 * coverage worked out per pixel so it is smooth without a layer:
 *
 *  - an aircraft is an A8 mask of its shape turned to its track in steps of
 *    15 degrees, made the first time that shape and turn are needed (3x3
 *    samples a pixel against the shape's polygons and circles; ~2 ms for a
 *    26-pixel jet on the board) and blended in its altitude's colour;
 *  - the vector ahead of it is a line with Wu's two-pixel coverage;
 *  - the trail is dots, the selection and an emergency are rings.
 *
 * Every mask together (24 turns of the six kinds that turn, one of each of
 * the three that do not) is 86 KB, in PSRAM; a screen needs a dozen of them.
 */
#include "vuelos.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define PI_F    3.14159265f
#define TURNS   24

uint16_t vl_rgb565(uint32_t rgb)
{
    return (uint16_t)(((rgb >> 8) & 0xF800) | ((rgb >> 5) & 0x07E0) | ((rgb >> 3) & 0x001F));
}

static inline uint16_t mix(uint16_t d, uint16_t s, int a)
{
    uint32_t a5 = (uint32_t)(a + 4) >> 3;
    uint32_t fg = (s | ((uint32_t)s << 16)) & 0x07E0F81Fu;
    uint32_t bg = (d | ((uint32_t)d << 16)) & 0x07E0F81Fu;
    bg += ((fg - bg) * a5) >> 5;
    bg &= 0x07E0F81Fu;
    return (uint16_t)(bg | (bg >> 16));
}

void vl_blend_px(vl_fb_t *fb, int x, int y, uint16_t c, int a)
{
    if (a <= 0 || x < 0 || y < 0 || x >= fb->w || y >= fb->clip_y1) return;
    uint16_t *p = &fb->px[y * fb->w + x];
    *p = a >= 255 ? c : mix(*p, c, a);
}

void vl_dot(vl_fb_t *fb, float x, float y, float r, uint32_t rgb, int alpha)
{
    uint16_t c = vl_rgb565(rgb);
    int x0 = (int)floorf(x - r - 1), x1 = (int)ceilf(x + r + 1);
    int y0 = (int)floorf(y - r - 1), y1 = (int)ceilf(y + r + 1);
    for (int py = y0; py <= y1; py++)
        for (int px = x0; px <= x1; px++) {
            float dx = (float)px + 0.5f - x, dy = (float)py + 0.5f - y;
            float cov = r + 0.5f - sqrtf(dx * dx + dy * dy);
            if (cov <= 0) continue;
            vl_blend_px(fb, px, py, c, cov >= 1 ? alpha : (int)(cov * (float)alpha));
        }
}

void vl_ring(vl_fb_t *fb, float cx, float cy, float r, float w, uint32_t rgb, int alpha)
{
    uint16_t c = vl_rgb565(rgb);
    float o = r + w * 0.5f + 1;
    int x0 = (int)floorf(cx - o), x1 = (int)ceilf(cx + o);
    int y0 = (int)floorf(cy - o), y1 = (int)ceilf(cy + o);
    for (int py = y0; py <= y1; py++)
        for (int px = x0; px <= x1; px++) {
            float dx = (float)px + 0.5f - cx, dy = (float)py + 0.5f - cy;
            float cov = w * 0.5f + 0.5f - fabsf(sqrtf(dx * dx + dy * dy) - r);
            if (cov <= 0) continue;
            vl_blend_px(fb, px, py, c, cov >= 1 ? alpha : (int)(cov * (float)alpha));
        }
}

/* Wu's line: along the longer axis, the two pixels the line passes between,
 * each by how close it is. */
void vl_line(vl_fb_t *fb, float x0, float y0, float x1, float y1, uint32_t rgb, int alpha)
{
    uint16_t c = vl_rgb565(rgb);
    bool steep = fabsf(y1 - y0) > fabsf(x1 - x0);
    if (steep) {
        float t = x0; x0 = y0; y0 = t;
        t = x1; x1 = y1; y1 = t;
    }
    if (x0 > x1) {
        float t = x0; x0 = x1; x1 = t;
        t = y0; y0 = y1; y1 = t;
    }
    float dx = x1 - x0, g = dx > 0.01f ? (y1 - y0) / dx : 0;
    int xa = (int)floorf(x0 + 0.5f), xb = (int)floorf(x1 + 0.5f);
    float y = y0 + g * ((float)xa - x0);
    for (int x = xa; x <= xb; x++, y += g) {
        float fy = y - 0.5f;
        int iy = (int)floorf(fy);
        float f = fy - (float)iy;
        int a0 = (int)((1 - f) * (float)alpha), a1 = (int)(f * (float)alpha);
        if (steep) {
            vl_blend_px(fb, iy, x, c, a0);
            vl_blend_px(fb, iy + 1, x, c, a1);
        } else {
            vl_blend_px(fb, x, iy, c, a0);
            vl_blend_px(fb, x, iy + 1, c, a1);
        }
    }
}

/* ---------------------------------------------------------------------------
 * The shapes, pointing up (north), in a square from -1 to 1, y down
 * ------------------------------------------------------------------------- */

enum { SH_JET = 0, SH_LIGHT, SH_GLIDER, SH_HELI, SH_BALLOON, SH_DRONE, SH_GROUND, SH_N };

/* right halves, nose to tail; mirrored into the whole polygon */
static const float JET_HALF[] = {
    0.00f, -1.00f, 0.08f, -0.90f, 0.11f, -0.72f, 0.11f, -0.30f, 0.95f, 0.12f, 0.95f, 0.27f,
    0.11f, 0.06f, 0.09f, 0.58f, 0.40f, 0.80f, 0.40f, 0.93f, 0.06f, 0.86f, 0.00f, 0.96f,
};
static const float LIGHT_HALF[] = {
    0.00f, -0.92f, 0.11f, -0.84f, 0.11f, -0.48f, 1.00f, -0.48f, 1.00f, -0.24f, 0.10f, -0.24f,
    0.06f, 0.58f, 0.40f, 0.62f, 0.40f, 0.80f, 0.05f, 0.80f, 0.00f, 0.88f,
};
static const float GLIDER_HALF[] = {
    0.00f, -0.70f, 0.07f, -0.60f, 0.07f, -0.27f, 1.00f, -0.22f, 1.00f, -0.10f, 0.07f, -0.08f,
    0.04f, 0.70f, 0.28f, 0.72f, 0.28f, 0.84f, 0.00f, 0.86f,
};
/* the helicopter's tail boom and fin, and its rotor, whole */
static const float HELI_TAIL[] = {
    -0.07f, 0.10f, 0.07f, 0.10f, 0.06f, 0.78f, 0.28f, 0.78f, 0.28f, 0.92f, -0.28f, 0.92f, -0.28f, 0.78f,
    -0.06f, 0.78f,
};
static const float BALLOON_BASKET[] = { -0.16f, 0.62f, 0.16f, 0.62f, 0.16f, 0.88f, -0.16f, 0.88f };
static const float SQUARE[] = { -0.65f, -0.65f, 0.65f, -0.65f, 0.65f, 0.65f, -0.65f, 0.65f };

typedef struct {
    float pt[32][2];
    int   n;
} poly_t;

static poly_t P_JET, P_LIGHT, P_GLIDER, P_TAIL, P_BASKET, P_SQUARE, P_ROTOR1, P_ROTOR2;

static void mirror(poly_t *p, const float *half, int n)
{
    p->n = 0;
    for (int i = 0; i < n; i++) {
        p->pt[p->n][0] = half[i * 2];
        p->pt[p->n][1] = half[i * 2 + 1];
        p->n++;
    }
    for (int i = n - 2; i >= 1; i--) {
        p->pt[p->n][0] = -half[i * 2];
        p->pt[p->n][1] = half[i * 2 + 1];
        p->n++;
    }
}

static void whole(poly_t *p, const float *pts, int n)
{
    p->n = n;
    for (int i = 0; i < n; i++) {
        p->pt[i][0] = pts[i * 2];
        p->pt[i][1] = pts[i * 2 + 1];
    }
}

/* a thin bar through (cx, cy), turned 'deg' */
static void bar(poly_t *p, float cx, float cy, float len, float w, float deg)
{
    float c = cosf(deg * PI_F / 180), s = sinf(deg * PI_F / 180);
    const float q[4][2] = { { -len, -w }, { len, -w }, { len, w }, { -len, w } };
    p->n = 4;
    for (int i = 0; i < 4; i++) {
        p->pt[i][0] = cx + q[i][0] * c - q[i][1] * s;
        p->pt[i][1] = cy + q[i][0] * s + q[i][1] * c;
    }
}

static bool in_poly(const poly_t *p, float x, float y)
{
    bool in = false;
    for (int i = 0, j = p->n - 1; i < p->n; j = i++) {
        float xi = p->pt[i][0], yi = p->pt[i][1], xj = p->pt[j][0], yj = p->pt[j][1];
        if ((yi > y) != (yj > y) && x < (xj - xi) * (y - yi) / (yj - yi) + xi) in = !in;
    }
    return in;
}

static bool in_disc(float x, float y, float cx, float cy, float r)
{
    return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r;
}

static bool inside(int sh, float x, float y)
{
    switch (sh) {
    case SH_JET: return in_poly(&P_JET, x, y);
    case SH_LIGHT: return in_poly(&P_LIGHT, x, y);
    case SH_GLIDER: return in_poly(&P_GLIDER, x, y);
    case SH_HELI:
        return in_disc(x, y, 0, -0.12f, 0.36f) || in_poly(&P_TAIL, x, y) || in_poly(&P_ROTOR1, x, y) ||
               in_poly(&P_ROTOR2, x, y);
    case SH_BALLOON: return in_disc(x, y, 0, -0.12f, 0.72f) || in_poly(&P_BASKET, x, y);
    case SH_DRONE:
        return in_disc(x, y, 0, 0, 0.3f) || in_disc(x, y, 0.62f, 0.62f, 0.3f) || in_disc(x, y, -0.62f, 0.62f, 0.3f) ||
               in_disc(x, y, 0.62f, -0.62f, 0.3f) || in_disc(x, y, -0.62f, -0.62f, 0.3f) ||
               (fabsf(fabsf(x) - fabsf(y)) < 0.12f && fabsf(x) < 0.7f);
    case SH_GROUND: return in_poly(&P_SQUARE, x, y);
    default: return false;
    }
}

static const uint8_t KIND_SHAPE[K_N] = { SH_JET, SH_JET, SH_JET, SH_LIGHT, SH_HELI, SH_GLIDER, SH_BALLOON, SH_DRONE, SH_GROUND };
static const uint8_t KIND_SIZE[K_N] = { 26, 32, 22, 20, 22, 24, 14, 14, 10 };
/* shapes that look the same whichever way they go */
static const bool KIND_STILL[K_N] = { false, false, false, false, false, false, true, true, true };

static uint8_t *s_mask[K_N][TURNS];
static bool s_ready;

int vl_shape_size(int kind)
{
    return kind >= 0 && kind < K_N ? KIND_SIZE[kind] : KIND_SIZE[K_JET];
}

bool vl_shapes_init(void)
{
    mirror(&P_JET, JET_HALF, (int)(sizeof JET_HALF / sizeof(float) / 2));
    mirror(&P_LIGHT, LIGHT_HALF, (int)(sizeof LIGHT_HALF / sizeof(float) / 2));
    mirror(&P_GLIDER, GLIDER_HALF, (int)(sizeof GLIDER_HALF / sizeof(float) / 2));
    whole(&P_TAIL, HELI_TAIL, 8);
    whole(&P_BASKET, BALLOON_BASKET, 4);
    whole(&P_SQUARE, SQUARE, 4);
    bar(&P_ROTOR1, 0, -0.12f, 0.95f, 0.055f, 45);
    bar(&P_ROTOR2, 0, -0.12f, 0.95f, 0.055f, -45);
    memset(s_mask, 0, sizeof s_mask);
    s_ready = true;
    return true;
}

void vl_shapes_free(void)
{
    for (int k = 0; k < K_N; k++)
        for (int t = 0; t < TURNS; t++) {
            free(s_mask[k][t]);
            s_mask[k][t] = NULL;
        }
    s_ready = false;
}

static const uint8_t *mask_of(int kind, int turn)
{
    if (s_mask[kind][turn]) return s_mask[kind][turn];
    int n = KIND_SIZE[kind], sh = KIND_SHAPE[kind];
    uint8_t *m = (uint8_t *)malloc((size_t)n * n);
    if (!m) return NULL;
    float a = (float)turn * (360.0f / TURNS) * PI_F / 180.0f;
    float c = cosf(a), s = sinf(a), half = (float)n * 0.5f;
    for (int py = 0; py < n; py++)
        for (int px = 0; px < n; px++) {
            int hits = 0;
            for (int j = 0; j < 3; j++)
                for (int i = 0; i < 3; i++) {
                    float sx = ((float)px + ((float)i + 0.5f) / 3.0f - half) / half;
                    float sy = ((float)py + ((float)j + 0.5f) / 3.0f - half) / half;
                    /* back from the screen's turn to the shape's own frame */
                    float u = c * sx + s * sy, v = -s * sx + c * sy;
                    hits += inside(sh, u, v);
                }
            m[py * n + px] = (uint8_t)(hits * 255 / 9);
        }
    s_mask[kind][turn] = m;
    return m;
}

void vl_shape_draw(vl_fb_t *fb, int kind, float trk, float cx, float cy, uint32_t rgb)
{
    if (!s_ready) return;
    if (kind < 0 || kind >= K_N) kind = K_JET;
    int turn = 0;
    if (!KIND_STILL[kind]) {
        float t = fmodf(trk, 360.0f);
        if (t < 0) t += 360.0f;
        turn = (int)(t / (360.0f / TURNS) + 0.5f) % TURNS;
    }
    const uint8_t *m = mask_of(kind, turn);
    if (!m) return;
    uint16_t c = vl_rgb565(rgb);
    int n = KIND_SIZE[kind];
    int x0 = (int)floorf(cx - (float)n * 0.5f + 0.5f), y0 = (int)floorf(cy - (float)n * 0.5f + 0.5f);
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) vl_blend_px(fb, x0 + x, y0 + y, c, m[y * n + x]);
}

/* ---------------------------------------------------------------------------
 * The colour of an altitude
 * ------------------------------------------------------------------------- */

uint32_t vl_alt_rgb(const vl_ac_t *ac)
{
    static const struct {
        int32_t  ft;
        uint32_t rgb;
    } STOP[] = {
        { 0, 0xFF7A3C }, { 2000, 0xFFA626 }, { 6000, 0xFFDD44 }, { 12000, 0x8FE36A },
        { 20000, 0x3ED6C6 }, { 30000, 0x5EA4FF }, { 40000, 0xB48CFF },
    };
    if (ac->ground) return 0x8E8E93;
    if (!ac->has_alt) return 0xC8C8C8;
    int32_t a = ac->alt_ft;
    const int n = (int)(sizeof STOP / sizeof STOP[0]);
    if (a <= STOP[0].ft) return STOP[0].rgb;
    if (a >= STOP[n - 1].ft) return STOP[n - 1].rgb;
    int i = 1;
    while (STOP[i].ft < a) i++;
    float t = (float)(a - STOP[i - 1].ft) / (float)(STOP[i].ft - STOP[i - 1].ft);
    uint32_t p = STOP[i - 1].rgb, q = STOP[i].rgb, out = 0;
    for (int sh = 0; sh <= 16; sh += 8) {
        float u = (float)((p >> sh) & 0xFF), v = (float)((q >> sh) & 0xFF);
        out |= (uint32_t)(u + (v - u) * t + 0.5f) << sh;
    }
    return out;
}
