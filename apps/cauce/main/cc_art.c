/*
 * CAUCE - the art (see cc_art.h)
 *
 * Per pixel and in single-precision floats, which the S3's FPU does; the only
 * transcendental in the inner loops is a square root, and the wood's waves
 * come from a 256-entry sine table. The pieces are painted when a level
 * opens (16 to 24 squares of 64 or 80 px), the box once.
 */
#include "cc_art.h"

#include <math.h>
#include <string.h>

#define PI_F 3.14159265f

/* The light, from the upper left and above. */
static const float LX = -0.48f, LY = -0.58f, LZ = 0.66f;

/* The tray under the pieces. */
#define TRAY_R 26.0f
#define TRAY_G 17.0f
#define TRAY_B 10.0f

static float *s_sin;

/* fminf and fmaxf are not in the firmware's symbol table. */
static inline float minf(float a, float b) { return a < b ? a : b; }
static inline float maxf(float a, float b) { return a > b ? a : b; }

static inline float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline uint16_t rgb565f(float r, float g, float b)
{
    int ri = (int)clampf(r, 0, 255), gi = (int)clampf(g, 0, 255), bi = (int)clampf(b, 0, 255);
    return (uint16_t)(((ri >> 3) << 11) | ((gi >> 2) << 5) | (bi >> 3));
}

void cc_art_init(float *lut)
{
    s_sin = lut;
    for (int i = 0; i < 256; i++) {
        lut[i] = sinf((float)i * (2.0f * PI_F / 256.0f));
    }
}

static inline float fsin(float x)
{
    int i = (int)(x * (256.0f / (2.0f * PI_F)) + 65536.0f);
    return s_sin[i & 255];
}

/* A hash of the pixel, -1..1: grit that is the same on every call. */
static inline float grit(int x, int y, uint32_t seed)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (float)((h >> 16) & 1023) / 511.5f - 1.0f;
}

static inline float mixf(float a, float b, float t)
{
    return a + (b - a) * t;
}

/* --------------------------------------------------------------------------
 * Wood
 * -------------------------------------------------------------------------- */

typedef struct {
    float p1, p2, p3;       /* phases                              */
    float lean;             /* how much the grain leans            */
    float tint;             /* each piece a shade lighter or darker */
    bool  across;           /* grain north-south instead of east-west */
} grain_t;

static grain_t grain_of(uint32_t seed)
{
    uint32_t h = seed * 2654435761u + 0x9E3779B9u;
    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    grain_t g;
    g.p1     = (float)(h & 255) * 0.0245f;
    g.p2     = (float)((h >> 8) & 255) * 0.0245f;
    g.p3     = (float)((h >> 16) & 255) * 0.0245f;
    g.lean   = ((float)((h >> 24) & 15) - 7.5f) * 0.012f;
    g.tint   = ((float)((h >> 4) & 7) - 3.5f) * 0.018f;
    g.across = (h >> 28) & 1;
    return g;
}

/* lum around 1 and the dark streaks' weight, 0..1. u runs along the grain;
 * k scales a piece of any size to the look of an 80 px one. */
static void wood(const grain_t *g, float u, float w, float k, int x, int y, uint32_t seed,
                 float *lum, float *line)
{
    u *= k;
    w *= k;
    w += u * g->lean;
    float v = w * 0.46f + 1.6f * fsin(u * 0.034f + g->p1) +
              0.45f * fsin(u * 0.100f + w * 0.05f + g->p2);
    float wv = 0.5f + 0.5f * fsin(v);
    float l = wv * wv;
    l = l * l * l;
    float figure = fsin(u * 0.017f + w * 0.031f + g->p3 + 0.5f * fsin(v * 0.21f));
    *line = l;
    *lum = (1.0f + g->tint) * (1.0f - 0.15f * l + 0.05f * figure + 0.022f * grit(x, y, seed));
}

/* --------------------------------------------------------------------------
 * The box
 * -------------------------------------------------------------------------- */

void cc_art_box(uint16_t *fb, int w, int h, int ix, int iy, int inner)
{
    const float rad = 16.0f;
    const float fw  = (float)ix;
    const uint16_t tray = rgb565f(TRAY_R, TRAY_G, TRAY_B);
    grain_t gr = grain_of(77);
    for (int y = 0; y < h; y++) {
        uint16_t *row = fb + (size_t)y * w;
        for (int x = 0; x < w; x++) {
            float fx = (float)x + 0.5f, fy = (float)y + 0.5f;
            /* Inside the tray. */
            if (x >= ix && y >= iy && x < ix + inner && y < iy + inner) {
                row[x] = tray;
                continue;
            }
            /* The frame's outline, rounded. */
            float qx = fabsf(fx - w * 0.5f) - (w * 0.5f - rad);
            float qy = fabsf(fy - h * 0.5f) - (h * 0.5f - rad);
            float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
            float sd = sqrtf(ox * ox + oy * oy) + minf(maxf(qx, qy), 0.0f) - rad;
            if (sd > 0.5f) {
                row[x] = 0;
                continue;
            }
            float cover = clampf(0.5f - sd, 0, 1);

            /* Walnut, the grain along each side of the frame (mitred). */
            float dl = fx, dr = w - fx, dt = fy, db = h - fy;
            bool horiz = minf(dt, db) < minf(dl, dr);
            float lum, line;
            wood(&gr, horiz ? fx : fy, horiz ? fy : fx, 1.0f, x, y, 77, &lum, &line);
            float r = 128.0f * lum, g = 82.0f * lum * (1 - 0.06f * line),
                  b = 48.0f * lum * (1 - 0.12f * line);

            /* Outer edge lit up-left, the inner lip in shadow. */
            float e_out = -sd;
            if (e_out < 3.0f) {
                float k = (fx < w * 0.5f && fy < h * 0.5f) ? 1.20f : 0.80f;
                if (fy < 4.0f || fx < 4.0f) k = 1.22f;
                if (fy > h - 4.0f || fx > w - 4.0f) k = 0.72f;
                r *= k; g *= k; b *= k;
            }
            float ex = minf(fabsf(fx - ix), fabsf(fx - (ix + inner)));
            float ey = minf(fabsf(fy - iy), fabsf(fy - (iy + inner)));
            bool in_x = fx > ix - fw && fx < ix + inner + fw;
            float e_in = minf(fy >= iy && fy <= iy + inner ? ex : 99.0f,
                               fx >= ix && fx <= ix + inner ? ey : 99.0f);
            if (in_x && e_in < 3.0f) {
                /* The lip going down into the tray: the bottom and right
                 * sides of the opening catch the light, the others not. */
                bool lit = (fy > iy + inner - 0.5f) || (fx > ix + inner - 0.5f);
                float k = lit ? 1.18f : 0.62f;
                r *= k; g *= k; b *= k;
            }
            r *= cover; g *= cover; b *= cover;
            row[x] = rgb565f(r, g, b);
        }
    }
}

/* --------------------------------------------------------------------------
 * A piece
 * -------------------------------------------------------------------------- */

static const int8_t DXF[4] = { 0, 1, 0, -1 };
static const int8_t DYF[4] = { -1, 0, 1, 0 };

/* The channel nearest to a point: its signed distance from the centre line
 * and the direction in which that distance grows. */
typedef struct {
    float d, gx, gy;
} groove_t;

static void near_line(groove_t *best, float d, float gx, float gy)
{
    if (fabsf(d) < fabsf(best->d)) {
        best->d = d;
        best->gx = gx;
        best->gy = gy;
    }
}

/* From the centre out to side 'side', with a round end at the centre. */
static void near_half(groove_t *best, float px, float py, int side)
{
    float dx = (float)DXF[side], dy = (float)DYF[side];
    float a = px * dx + py * dy;
    if (a >= 0) {
        float pxp = -dy, pyp = dx;
        near_line(best, px * pxp + py * pyp, pxp, pyp);
    } else {
        float r = sqrtf(px * px + py * py);
        if (r > 0.001f) near_line(best, r, px / r, py / r);
    }
}

/* A bend: the quarter circle round the corner the two sides share. */
static void near_bend(groove_t *best, float fx, float fy, float s, float kx, float ky)
{
    float dx = fx - kx * s, dy = fy - ky * s;
    float r = sqrtf(dx * dx + dy * dy);
    if (r > 0.001f) near_line(best, r - s * 0.5f, dx / r, dy / r);
}

/* Lit colour of a concave U at v = d / G (-1..1). */
static float u_light(float v, float gx, float gy)
{
    float nz = sqrtf(maxf(0.0f, 1.0f - v * v));
    float dot = -v * gx * LX - v * gy * LY + nz * LZ;
    return 0.26f + 0.82f * clampf(dot, 0, 1);
}

/* The screws: dome heads with a slot, and their shadow. Returns true if the
 * pixel is on a head (r g b replaced), false if not (perhaps shadowed). */
static bool screw(float fx, float fy, float s, uint32_t seed, float *r, float *g, float *b)
{
    const float R = maxf(3.4f, s * 0.062f);
    const float at = s * 0.165f;
    float cx = fx < s * 0.5f ? at : s - at;
    float cy = fy < s * 0.5f ? at : s - at;
    float dx = fx - cx, dy = fy - cy;
    float dist = sqrtf(dx * dx + dy * dy);
    if (dist > R + 2.5f) {
        return false;
    }
    /* Shadow down-right, soft. */
    float sx = dx - 0.9f, sy = dy - 1.1f;
    float sd = sqrtf(sx * sx + sy * sy);
    float sh = 0.5f * clampf((R + 1.2f - sd) / 1.6f, 0, 1);
    *r *= 1 - sh; *g *= 1 - sh; *b *= 1 - sh;

    float a = clampf(R + 0.5f - dist, 0, 1);
    if (a <= 0) return false;
    float q  = clampf(dist / R, 0, 0.999f);
    float nx = dx / R, ny = dy / R, nz = sqrtf(1 - q * q);
    float diff = clampf(nx * LX + ny * LY + nz * LZ, 0, 1);
    float k = 0.30f + 0.85f * diff;
    float hr = 178 * k, hg = 180 * k, hb = 188 * k;
    float spec = powf(clampf(nx * -0.33f + ny * -0.40f + nz * 0.85f, 0, 1), 20.0f);
    hr += 120 * spec; hg += 120 * spec; hb += 120 * spec;
    /* The slot, each screw turned its own way. */
    int corner = (fx < s * 0.5f ? 0 : 1) + (fy < s * 0.5f ? 0 : 2);
    uint32_t hh = (seed + (uint32_t)corner * 97u) * 2654435761u;
    float ang = (float)((hh >> 20) & 255) * (PI_F / 256.0f);
    float ca = fsin(ang + PI_F * 0.5f), sa = fsin(ang);
    float across = fabsf(-sa * dx + ca * dy);
    float along = fabsf(ca * dx + sa * dy);
    if (across < 0.75f && along < R * 0.78f) {
        float t = clampf(0.75f - across + 0.3f, 0, 1);
        hr = mixf(hr, 34, t); hg = mixf(hg, 34, t); hb = mixf(hb, 38, t);
    }
    /* The rim. */
    float rim = clampf(dist - (R - 1.0f), 0, 1);
    hr *= 1 - 0.35f * rim; hg *= 1 - 0.35f * rim; hb *= 1 - 0.35f * rim;
    *r = mixf(*r, hr, a); *g = mixf(*g, hg, a); *b = mixf(*b, hb, a);
    return true;
}

/* The arrow painted on the entry: coverage 0..1 at a point given in the
 * entry's own frame (u towards the opening, w across), in units of s. */
static float arrow_cover(float u, float w)
{
    const float tip = -0.245f, neck = -0.335f, tail = -0.455f;
    const float half_head = 0.095f, half_shaft = 0.034f;
    float aw = fabsf(w);
    if (u > tip || u < tail) return 0;
    if (u >= neck) {
        /* The head: a triangle from the neck to the tip. */
        float lim = half_head * (tip - u) / (tip - neck);
        return aw <= lim ? 1.0f : 0.0f;
    }
    return aw <= half_shaft ? 1.0f : 0.0f;
}

void cc_art_piece(uint16_t *out, int s, const cc_board_t *b, int cell, uint32_t seed)
{
    const float S  = (float)s;
    const float c  = S * 0.5f;
    const float k  = 80.0f / S;
    const float m  = 1.0f;                  /* seam to the next piece    */
    const float rr = S * 0.10f;             /* corner rounding           */
    const float bw = maxf(2.5f, S * 0.045f);   /* bevel                 */
    const float G  = S * 0.175f;            /* half width of the channel */

    const int mat  = b->mat[cell];
    const int dir  = b->dir[cell];
    const uint8_t mask = cc_mask(b, cell);
    const int kind = b->kind[cell];
    const bool fixed = mat != CC_WOOD;
    grain_t gr = grain_of(seed);

    /* Base colours by material. */
    float br, bg, bb;               /* the surface                 */
    float cr, cg, cb;               /* the channel's floor         */
    switch (mat) {
    case CC_START: br = 196; bg = 58;  bb = 42;  cr = 58; cg = 18; cb = 12; break;
    case CC_EXIT:  br = 44;  bg = 98;  bb = 186; cr = 14; cg = 24; cb = 52; break;
    case CC_STONE: br = 136; bg = 134; bb = 130; cr = 0;  cg = 0;  cb = 0;  break;
    case CC_METAL: br = 150; bg = 157; bb = 168; cr = 44; cg = 47; cb = 54; break;
    default:       br = 226; bg = 180; bb = 120; cr = 62; cg = 36; cb = 19; break;
    }

    for (int y = 0; y < s; y++) {
        uint16_t *row = out + (size_t)y * s;
        for (int x = 0; x < s; x++) {
            const float fx = (float)x + 0.5f, fy = (float)y + 0.5f;
            const float px = fx - c, py = fy - c;

            /* The rounded square and its outward normal. */
            const float hx = c - m - rr;
            float qx = fabsf(px) - hx, qy = fabsf(py) - hx;
            float nx, ny, sd;
            if (qx > 0 && qy > 0) {
                float l = sqrtf(qx * qx + qy * qy);
                sd = l - rr;
                nx = (px > 0 ? qx : -qx) / l;
                ny = (py > 0 ? qy : -qy) / l;
            } else if (qx > qy) {
                sd = qx - rr;
                nx = px > 0 ? 1.0f : -1.0f;
                ny = 0;
            } else {
                sd = qy - rr;
                nx = 0;
                ny = py > 0 ? 1.0f : -1.0f;
            }
            if (sd >= 0.5f) {
                row[x] = rgb565f(TRAY_R, TRAY_G, TRAY_B);
                continue;
            }
            const float cover = clampf(0.5f - sd, 0, 1);
            const float e = -sd;            /* distance inside the edge */

            /* The surface. */
            float r, g, bl, line = 0;
            if (mat == CC_STONE) {
                float h = grit(x, y, seed);
                float mott = 0.07f * fsin(fx * 0.19f * k + 2.0f * fsin(fy * 0.13f * k + gr.p1)) +
                             0.05f * fsin((fx + fy) * 0.07f * k + gr.p2);
                float lum = 1.0f + mott + 0.05f * h;
                if (h > 0.90f) lum *= 1.28f;
                if (h < -0.88f) lum *= 0.62f;
                r = br * lum; g = bg * lum; bl = bb * lum;
            } else if (mat == CC_METAL) {
                float rowh = grit(0, y, seed) * 0.05f + grit(x / 7, y, seed + 1) * 0.03f;
                float sheen = 0.10f * fsin((fx - fy) * 0.035f * k + gr.p1);
                float lum = 1.0f + rowh + sheen + 0.015f * grit(x, y, seed);
                r = br * lum; g = bg * lum; bl = bb * lum;
            } else {
                float lum;
                wood(&gr, gr.across ? fy : fx, gr.across ? fx : fy, k, x, y, seed, &lum, &line);
                float stain = (mat == CC_WOOD) ? 1.0f : 1.6f;   /* stain shows the grain */
                float l2 = 1.0f - (1.0f - lum) * stain;
                r  = br * l2;
                g  = bg * l2 * (1 - 0.05f * line);
                bl = bb * l2 * (1 - 0.10f * line);
            }

            /* The bevel: the edges facing the light brighter. */
            if (e < bw) {
                float tilt = 1.0f - e / bw;
                float kk = 1.0f + 0.62f * tilt * (nx * LX + ny * LY) / 0.753f;
                r *= kk; g *= kk; bl *= kk;
            }

            /* The channel. */
            groove_t gv = { 1e9f, 0, 0 };
            if (mat == CC_START || mat == CC_EXIT) {
                near_half(&gv, px, py, dir);
            } else if (kind == CC_H || kind == CC_CROSS) {
                near_line(&gv, py, 0, 1);
            }
            if (mat != CC_START && mat != CC_EXIT && (kind == CC_V || kind == CC_CROSS)) {
                near_line(&gv, px, 1, 0);
            }
            if (mat != CC_START && mat != CC_EXIT && mat != CC_STONE) {
                if (kind == CC_NE) near_bend(&gv, fx, fy, S, 1, 0);
                if (kind == CC_ES) near_bend(&gv, fx, fy, S, 1, 1);
                if (kind == CC_SW) near_bend(&gv, fx, fy, S, 0, 1);
                if (kind == CC_WN) near_bend(&gv, fx, fy, S, 0, 0);
            }
            (void)mask;

            float vdepth = gv.d / G;
            float ggx = gv.gx, ggy = gv.gy;
            /* The entry's well, a bowl a little wider than the channel. */
            if (mat == CC_START) {
                float rw = G * 1.18f;
                float dr = sqrtf(px * px + py * py);
                float v2 = dr / rw;
                if (v2 < fabsf(vdepth) && dr > 0.001f) {
                    vdepth = v2;
                    ggx = px / dr;
                    ggy = py / dr;
                }
            }
            float av = fabsf(vdepth);
            if (av < 1.0f + 1.5f / G) {
                /* A dark line along both edges of the cut. */
                float lip = clampf(1.0f - fabsf(av - 1.0f) * G / 1.4f, 0, 1);
                float kl = 1.0f - 0.30f * lip;
                r *= kl; g *= kl; bl *= kl;
            }
            if (av < 1.0f) {
                float lum = u_light(vdepth, ggx, ggy) * (1.0f - 0.10f * line);
                float a = clampf((1.0f - av) * G + 0.5f, 0, 1);
                r  = mixf(r,  cr * lum * 1.6f, a);
                g  = mixf(g,  cg * lum * 1.6f, a);
                bl = mixf(bl, cb * lum * 1.6f, a);
            }

            /* The exit's drop: a black hole with a brass ring. */
            if (mat == CC_EXIT) {
                float rh = G * 1.22f;
                float dr = sqrtf(px * px + py * py);
                if (dr < rh + 1.0f) {
                    float ring = 2.6f;
                    if (dr > rh - ring) {
                        float t = (dr - (rh - ring)) / ring * 2.0f - 1.0f;   /* -1..1 */
                        float nz = sqrtf(maxf(0, 1 - t * t));
                        float rx = dr > 0.01f ? px / dr : 0, ry = dr > 0.01f ? py / dr : 0;
                        float dot = t * rx * LX + t * ry * LY + nz * LZ;
                        float lum = 0.35f + 0.85f * clampf(dot, 0, 1);
                        float a = clampf(rh + 0.5f - dr, 0, 1);
                        r  = mixf(r,  210 * lum, a);
                        g  = mixf(g,  166 * lum, a);
                        bl = mixf(bl,  84 * lum, a);
                    } else {
                        float t = dr / (rh - ring);
                        float side = (px * 0.55f + py * 0.65f) / (dr + 0.001f);
                        float wall = clampf(side, 0, 1) * t * t * t;
                        r = 8 + 46 * wall; g = 8 + 40 * wall; bl = 12 + 34 * wall;
                    }
                }
            }

            /* The arrow of the entry, painted cream. */
            if (mat == CC_START) {
                float dx = (float)DXF[dir], dy = (float)DYF[dir];
                float cov = 0;
                for (int sy = 0; sy < 2; sy++) {
                    for (int sx = 0; sx < 2; sx++) {
                        float qpx = px - 0.25f + 0.5f * sx, qpy = py - 0.25f + 0.5f * sy;
                        float u = (qpx * dx + qpy * dy) / S;
                        float w = (-qpx * dy + qpy * dx) / S;
                        cov += arrow_cover(u, w);
                    }
                }
                if (cov > 0) {
                    float a = cov * 0.25f * 0.92f;
                    float lum = 1.0f - 0.06f * line;
                    r  = mixf(r,  244 * lum, a);
                    g  = mixf(g,  230 * lum, a);
                    bl = mixf(bl, 200 * lum, a);
                }
            }

            /* Screws on whatever does not move. */
            if (fixed) {
                screw(fx, fy, S, seed, &r, &g, &bl);
            }

            r  = mixf(TRAY_R, r, cover);
            g  = mixf(TRAY_G, g, cover);
            bl = mixf(TRAY_B, bl, cover);
            row[x] = rgb565f(r, g, bl);
        }
    }
}

/* --------------------------------------------------------------------------
 * The ball
 * -------------------------------------------------------------------------- */

int cc_art_ball_d(int s)
{
    return (int)((float)s * 0.30f + 0.5f);
}

int cc_art_ball_size(int s)
{
    return cc_art_ball_d(s) + 6;
}

float cc_art_ball_center(int s)
{
    return (float)cc_art_ball_d(s) * 0.5f + 1.5f;
}

static void put565a8(uint8_t *out, int size, int x, int y, float r, float g, float b, float a)
{
    uint16_t c = rgb565f(r, g, b);
    uint8_t *px = out + ((size_t)y * size + x) * 2;
    px[0] = (uint8_t)(c & 255);
    px[1] = (uint8_t)(c >> 8);
    out[(size_t)size * size * 2 + (size_t)y * size + x] = (uint8_t)clampf(a * 255.0f + 0.5f, 0, 255);
}

void cc_art_ball(uint8_t *out, int s)
{
    const int   size = cc_art_ball_size(s);
    const float c    = cc_art_ball_center(s);
    const float R    = (float)cc_art_ball_d(s) * 0.5f;
    float hx = LX, hy = LY, hz = LZ + 1.0f;
    float hn = sqrtf(hx * hx + hy * hy + hz * hz);
    hx /= hn; hy /= hn; hz /= hn;

    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float dx = (float)x + 0.5f - c, dy = (float)y + 0.5f - c;
            float dist = sqrtf(dx * dx + dy * dy);
            float ab = clampf(R + 0.5f - dist, 0, 1);

            float sx = dx - 2.0f, sy = dy - 2.6f;
            float sd = sqrtf(sx * sx + sy * sy);
            float as = 0.55f * clampf((R + 1.0f - sd) / 2.5f, 0, 1);

            float r = 0, g = 0, b = 0;
            if (ab > 0.0f) {
                float q  = clampf(dist / R, 0, 0.999f);
                float nx = dx / R, ny = dy / R;
                float nz = sqrtf(1.0f - q * q);
                float diff = clampf(nx * LX + ny * LY + nz * LZ, 0, 1);
                float nh   = clampf(nx * hx + ny * hy + nz * hz, 0, 1);
                float spec = powf(nh, 60.0f);
                float soft = powf(nh, 8.0f) * 0.35f;
                /* Steel mirrors its surroundings: the dark channel below,
                 * the warm wood round the horizon. */
                float horizon = clampf(1.0f - fabsf(ny + 0.15f) * 2.2f, 0, 1) * (1 - nz);
                float k = 0.22f + 0.70f * diff;
                r = 190.0f * k + 120.0f * horizon * 0.55f;
                g = 196.0f * k +  86.0f * horizon * 0.55f;
                b = 206.0f * k +  50.0f * horizon * 0.55f;
                if (ny > 0.35f) {           /* the floor of the channel */
                    float t = clampf((ny - 0.35f) * 1.6f, 0, 1) * (1 - nz * 0.5f);
                    r *= 1 - 0.45f * t; g *= 1 - 0.48f * t; b *= 1 - 0.50f * t;
                }
                r += 255.0f * (spec + soft);
                g += 255.0f * (spec + soft);
                b += 255.0f * (spec + soft);
            }
            float a = ab + as * (1.0f - ab);
            if (a > 0.0f) {
                float kk = ab / a;
                r *= kk; g *= kk; b *= kk;
            }
            put565a8(out, size, x, y, r, g, b, a);
        }
    }
}

/* --------------------------------------------------------------------------
 * Stars (the same as Ruedas')
 * -------------------------------------------------------------------------- */

static bool in_star(float x, float y, float cx, float cy, float ro, float ri)
{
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

void cc_art_star(uint8_t *out, int size, bool lit)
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
