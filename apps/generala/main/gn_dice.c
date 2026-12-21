/*
 * Generala - the dice and the cloth, drawn by code. See gn_dice.h.
 */
#include "gn_dice.h"

#include <math.h>
#include <string.h>

#define BEVEL       0.22f       /* the rounded edge, in half-faces */
#define PIP_G       0.50f       /* where the pips sit, from the face centre */
#define PIP_R       0.165f
#define ONE_R       0.25f       /* the single pip is bigger, and red */

/* The light comes from the top left of the screen and a little behind; a
 * fill light from the camera keeps the front faces from going black. */
#define LX  (-0.45f)
#define LY  (-0.50f)
#define LZ  ( 0.74f)
#define VX  0.0f
#define VY  GN_TILT_SIN
#define VZ  GN_TILT_COS

#define AMB     0.34f
#define DIF     0.56f
#define FILL    0.24f
#define SPEC    120.0f

static const float IVORY[3] = { 250.0f, 245.0f, 233.0f };
static const float INK[3]   = { 34.0f, 34.0f, 40.0f };
static const float RED[3]   = { 196.0f, 28.0f, 36.0f };

/* face (axis, sign) -> value: opposite faces add up to seven */
static const uint8_t FACE_VALUE[3][2] = { { 4, 3 }, { 5, 2 }, { 6, 1 } };

/* pips in face coordinates, for each value */
static const int8_t PIPS[7][6][2] = {
    { { 0 } },
    { { 0, 0 } },
    { { -1, -1 }, { 1, 1 } },
    { { -1, -1 }, { 0, 0 }, { 1, 1 } },
    { { -1, -1 }, { 1, -1 }, { -1, 1 }, { 1, 1 } },
    { { -1, -1 }, { 1, -1 }, { 0, 0 }, { -1, 1 }, { 1, 1 } },
    { { -1, -1 }, { -1, 0 }, { -1, 1 }, { 1, -1 }, { 1, 0 }, { 1, 1 } },
};

/* -------------------------------------------------------------------------- */
/* Orientation                                                                 */

static void mat_mul(gn_mat3_t *out, const float a[3][3], const float b[3][3])
{
    gn_mat3_t r;
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            r.m[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j];
        }
    }
    *out = r;
}

void gn_mat_face_up(gn_mat3_t *out, int value, float yaw)
{
    /* the rotation that brings the face 'value' to the top */
    static const float BASE[7][3][3] = {
        { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } },
        { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } },          /* 1: +z */
        { { 1, 0, 0 }, { 0, 0, -1 }, { 0, 1, 0 } },         /* 2: +y */
        { { 0, 0, -1 }, { 0, 1, 0 }, { 1, 0, 0 } },         /* 3: +x */
        { { 0, 0, 1 }, { 0, 1, 0 }, { -1, 0, 0 } },         /* 4: -x */
        { { 1, 0, 0 }, { 0, 0, 1 }, { 0, -1, 0 } },         /* 5: -y */
        { { 1, 0, 0 }, { 0, -1, 0 }, { 0, 0, -1 } },        /* 6: -z */
    };
    if (value < 1 || value > 6) {
        value = 1;
    }
    float c = cosf(yaw), s = sinf(yaw);
    const float rz[3][3] = { { c, -s, 0 }, { s, c, 0 }, { 0, 0, 1 } };
    mat_mul(out, rz, BASE[value]);
}

void gn_mat_turn(gn_mat3_t *out, const gn_mat3_t *m, float x, float y, float z, float angle)
{
    float c = cosf(angle), s = sinf(angle), t = 1.0f - c;
    const float r[3][3] = {
        { t * x * x + c,     t * x * y - s * z, t * x * z + s * y },
        { t * x * y + s * z, t * y * y + c,     t * y * z - s * x },
        { t * x * z - s * y, t * y * z + s * x, t * z * z + c     },
    };
    mat_mul(out, r, m->m);
}

int gn_mat_top(const gn_mat3_t *m)
{
    int   axis = 0;
    float best = 0.0f;
    for (int i = 0; i < 3; i++) {
        float z = fabsf(m->m[2][i]);
        if (z > best) {
            best = z;
            axis = i;
        }
    }
    return FACE_VALUE[axis][m->m[2][axis] > 0.0f ? 1 : 0];
}

/* -------------------------------------------------------------------------- */
/* One die                                                                     */

typedef struct {
    float cx, cy;               /* the face centre on the screen, from the die's */
    float i00, i01, i10, i11;   /* screen -> face coordinates */
    float n[3], ta[3], tb[3];   /* world normal and the two face axes */
    float flat[3];              /* the lit colour of the flat part */
    float z0, za, zb;           /* the height across the face, for the shading */
    uint8_t value;
    uint8_t round[4];           /* corner (a<0|a>0, b<0|b>0): rounded? */
} face_t;

static inline float light(const float n[3], float *spec)
{
    float dl = n[0] * LX + n[1] * LY + n[2] * LZ;
    float dv = n[1] * VY + n[2] * VZ;
    float li = AMB + (dl > 0.0f ? DIF * dl : 0.0f) + (dv > 0.0f ? FILL * dv : 0.0f);
    if (spec) {
        /* Blinn: the half vector between the light and the eye */
        const float hx = -0.263f, hy = -0.045f, hz = 0.964f;
        float h = n[0] * hx + n[1] * hy + n[2] * hz;
        if (h > 0.0f) {
            h *= h;  h *= h;  h *= h;  h *= h;  h *= h;  h *= h;     /* ^64 */
            *spec = SPEC * h;
        } else {
            *spec = 0.0f;
        }
    }
    return li;
}

static inline void norm3(float v[3])
{
    float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 0.0f) {
        float k = 1.0f / l;
        v[0] *= k;
        v[1] *= k;
        v[2] *= k;
    }
}

/* One sample: true and its colour if it falls on the die. */
static bool shade(const face_t *faces, int nf, float x, float y, float *rgb)
{
    for (int f = 0; f < nf; f++) {
        const face_t *fc = &faces[f];
        float dx = x - fc->cx, dy = y - fc->cy;
        float a = fc->i00 * dx + fc->i01 * dy;
        float b = fc->i10 * dx + fc->i11 * dy;
        float ea = 1.0f - fabsf(a), eb = 1.0f - fabsf(b);
        if (ea < 0.0f || eb < 0.0f) {
            continue;
        }
        float ka = ea < BEVEL ? 1.0f - ea / BEVEL : 0.0f;
        float kb = eb < BEVEL ? 1.0f - eb / BEVEL : 0.0f;
        float sa = a < 0.0f ? -1.0f : 1.0f, sb = b < 0.0f ? -1.0f : 1.0f;
        if (ka > 0.0f && kb > 0.0f) {
            int corner = (a > 0.0f ? 1 : 0) | (b > 0.0f ? 2 : 0);
            if (fc->round[corner] && ka * ka + kb * kb > 1.0f) {
                return false;       /* outside the rounded corner: nothing here */
            }
        }
        float ao = fc->z0 + fc->za * a + fc->zb * b;
        ao = ao > 1.0f ? 1.0f : (ao < -1.0f ? -1.0f : ao);
        ao = 0.86f + 0.14f * ao;

        if (ka > 0.0f || kb > 0.0f) {
            /* the rounded edge: the normal leans towards the next face */
            float n[3];
            for (int i = 0; i < 3; i++) {
                n[i] = fc->n[i] + ka * sa * fc->ta[i] + kb * sb * fc->tb[i];
            }
            norm3(n);
            float sp;
            float li = light(n, &sp) * ao;
            for (int i = 0; i < 3; i++) {
                rgb[i] = IVORY[i] * li + sp;
            }
            return true;
        }

        /* the pips: a dimple each, its normal pointing at its centre */
        const int8_t (*p)[2] = PIPS[fc->value];
        float r = fc->value == 1 ? ONE_R : PIP_R;
        for (int k = 0; k < fc->value; k++) {
            float ox = (a - p[k][0] * PIP_G) / r;
            float oy = (b - p[k][1] * PIP_G) / r;
            float rr = ox * ox + oy * oy;
            if (rr < 1.0f) {
                float n[3];
                for (int i = 0; i < 3; i++) {
                    n[i] = fc->n[i] - 0.75f * (ox * fc->ta[i] + oy * fc->tb[i]);
                }
                norm3(n);
                float li = light(n, NULL) * ao;
                const float *ink = fc->value == 1 ? RED : INK;
                /* the dimple's lip catches a little of the face's colour */
                float lip = rr > 0.72f ? (rr - 0.72f) / 0.28f * 0.35f : 0.0f;
                for (int i = 0; i < 3; i++) {
                    rgb[i] = (ink[i] * (1.0f - lip) + IVORY[i] * lip) * li;
                }
                return true;
            }
        }
        for (int i = 0; i < 3; i++) {
            rgb[i] = fc->flat[i] * ao;
        }
        return true;
    }
    return false;
}

static inline float minf(float a, float b)
{
    return a < b ? a : b;
}

static inline float maxf(float a, float b)
{
    return a > b ? a : b;
}

static inline float clamp01(float v)
{
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

void gn_shadow_offset(float s, float lift, float *dx, float *dy)
{
    float t = (lift + s) / LZ;
    *dx = -LX * t;
    *dy = -LY * t * GN_TILT_COS + s * GN_TILT_SIN;
}

void gn_die_draw(uint32_t *buf, int w, int h, float ax, float ay, float s,
                 const gn_mat3_t *mm, float lift, int quality, float shade_k,
                 int flags, gn_box_t *dirty)
{
    const float (*m)[3] = mm->m;

    /* ---- the faces we see ---- */
    face_t faces[3];
    int    nf = 0;
    bool   vis[3][2];
    for (int i = 0; i < 3; i++) {
        float vy = m[1][i] * VY + m[2][i] * VZ;
        vis[i][1] = vy > 0.02f;
        vis[i][0] = -vy > 0.02f;
    }
    for (int i = 0; i < 3; i++) {
        for (int sg = 0; sg < 2; sg++) {
            if (!vis[i][sg] || nf == 3) {
                continue;
            }
            face_t *fc = &faces[nf];
            float   sign = sg ? 1.0f : -1.0f;
            int     j = (i + 1) % 3, k = (i + 2) % 3;
            for (int r = 0; r < 3; r++) {
                fc->n[r]  = sign * m[r][i];
                fc->ta[r] = m[r][j];
                fc->tb[r] = m[r][k];
            }
            /* screen projection: (x, y cos - z sin) */
            fc->cx = s * fc->n[0];
            fc->cy = s * (fc->n[1] * GN_TILT_COS - fc->n[2] * GN_TILT_SIN);
            float ux = s * fc->ta[0], uy = s * (fc->ta[1] * GN_TILT_COS - fc->ta[2] * GN_TILT_SIN);
            float vx = s * fc->tb[0], vy = s * (fc->tb[1] * GN_TILT_COS - fc->tb[2] * GN_TILT_SIN);
            float det = ux * vy - vx * uy;
            if (fabsf(det) < 1e-3f) {
                continue;
            }
            float id = 1.0f / det;
            fc->i00 = vy * id;
            fc->i01 = -vx * id;
            fc->i10 = -uy * id;
            fc->i11 = ux * id;
            float sp;
            float li = light(fc->n, &sp);
            for (int r = 0; r < 3; r++) {
                fc->flat[r] = IVORY[r] * li + sp;
            }
            fc->z0 = fc->n[2];
            fc->za = fc->ta[2];
            fc->zb = fc->tb[2];
            fc->value = FACE_VALUE[i][sg];
            /* A corner is rounded unless all three faces meeting there are in
             * view: then it is the near corner and the three faces close it
             * between them. */
            for (int c = 0; c < 4; c++) {
                bool na = vis[j][(c & 1) ? 1 : 0];
                bool nb = vis[k][(c & 2) ? 1 : 0];
                fc->round[c] = !(na && nb);
            }
            nf++;
        }
    }

    /* ---- the shadow on the cloth ---- */
    float t    = (lift + s) / LZ;
    float shx  = -LX * t, shy = -LY * t;           /* on the ground, from the die */
    float blur = 2.5f + lift * 0.12f;
    float sopa = 0.55f - lift * 0.006f;
    if (sopa < 0.2f) {
        sopa = 0.2f;
    }
    if (flags & GN_DRAW_NO_SHADOW) {
        sopa = 0.0f;
    }
    int   flat_axis = 0;
    for (int i = 1; i < 3; i++) {
        if (fabsf(m[2][i]) < fabsf(m[2][flat_axis])) {
            flat_axis = i;
        }
    }
    float yaw = atan2f(m[1][flat_axis], m[0][flat_axis]);
    float yc = cosf(yaw), ys = sinf(yaw);
    const float hs = s * 0.92f, rr = s * 0.35f;

    /* ---- the rectangle to paint ---- */
    float dcy  = -lift * GN_TILT_SIN;
    float dr   = s * 1.75f + 2.0f;
    float scx  = shx, scy = shy * GN_TILT_COS + s * GN_TILT_SIN;
    float sr   = s * 1.42f + blur * 1.5f + 2.0f;
    if (sopa <= 0.0f) {
        scx = 0.0f;
        scy = dcy;
        sr  = dr;
    }
    int x0 = (int)floorf(ax + minf(-dr, scx - sr));
    int x1 = (int)ceilf(ax + maxf(dr, scx + sr));
    int y0 = (int)floorf(ay + minf(dcy - dr, scy - sr));
    int y1 = (int)ceilf(ay + maxf(dcy + dr, scy + sr));
    x0 = x0 < 0 ? 0 : x0;
    y0 = y0 < 0 ? 0 : y0;
    x1 = x1 > w ? w : x1;
    y1 = y1 > h ? h : y1;

    if (dirty && dirty->x0 < dirty->x1) {
        for (int y = dirty->y0; y < dirty->y1; y++) {
            memset(buf + (size_t)y * w + dirty->x0, 0, (size_t)(dirty->x1 - dirty->x0) * 4);
        }
    }

    static const float SS1[1][2] = { { 0.5f, 0.5f } };
    static const float SS2[4][2] = { { 0.25f, 0.25f }, { 0.75f, 0.25f },
                                     { 0.25f, 0.75f }, { 0.75f, 0.75f } };
    const float (*ss)[2] = quality >= 2 ? SS2 : SS1;
    const int    ns      = quality >= 2 ? 4 : 1;
    const float  kn      = shade_k / (float)ns;

    for (int y = y0; y < y1; y++) {
        uint32_t *row = buf + (size_t)y * w;
        for (int x = x0; x < x1; x++) {
            float acc[3] = { 0, 0, 0 };
            int   hits = 0;
            for (int k = 0; k < ns; k++) {
                float rgb[3];
                float px = (float)x + ss[k][0] - ax;
                float py = (float)y + ss[k][1] - ay - dcy;
                if (shade(faces, nf, px, py, rgb)) {
                    acc[0] += rgb[0];
                    acc[1] += rgb[1];
                    acc[2] += rgb[2];
                    hits++;
                }
            }
            float cov = (float)hits / (float)ns;
            float sa  = 0.0f;
            if (hits < ns && sopa > 0.0f) {
                float gx = (float)x + 0.5f - ax - shx;
                float gy = ((float)y + 0.5f - ay - s * GN_TILT_SIN) / GN_TILT_COS - shy;
                float u = yc * gx + ys * gy, v = -ys * gx + yc * gy;
                float qx = fabsf(u) - (hs - rr), qy = fabsf(v) - (hs - rr);
                float ox = qx > 0.0f ? qx : 0.0f, oy = qy > 0.0f ? qy : 0.0f;
                float in = qx > qy ? qx : qy;
                float d = sqrtf(ox * ox + oy * oy) + (in < 0.0f ? in : 0.0f) - rr;
                float tt = clamp01((blur - d) / (2.0f * blur));
                sa = sopa * tt * tt * (3.0f - 2.0f * tt);
            }
            float oa = cov + (1.0f - cov) * sa;
            if (oa < 0.004f) {
                row[x] = 0;
                continue;
            }
            /* the shadow is black: it only adds alpha */
            float inv = kn / oa;
            int r = (int)(acc[0] * inv), g = (int)(acc[1] * inv), b = (int)(acc[2] * inv);
            r = r > 255 ? 255 : r;
            g = g > 255 ? 255 : g;
            b = b > 255 ? 255 : b;
            row[x] = ((uint32_t)(oa * 255.0f + 0.5f) << 24) | ((uint32_t)r << 16) |
                     ((uint32_t)g << 8) | (uint32_t)b;
        }
    }
    if (dirty) {
        dirty->x0 = (int16_t)x0;
        dirty->y0 = (int16_t)y0;
        dirty->x1 = (int16_t)(x1 > x0 ? x1 : x0);
        dirty->y1 = (int16_t)(y1 > y0 ? y1 : y0);
    }
}

void gn_shadow_draw(uint32_t *buf, int w, int h, float s)
{
    const float hs = s * 0.92f, rr = s * 0.35f, blur = 3.5f, opa = 0.55f;
    const float cx = w * 0.5f, cy = h * 0.5f;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            /* on the cloth: the screen's y is the ground's, foreshortened */
            float u = x + 0.5f - cx, v = (y + 0.5f - cy) / GN_TILT_COS;
            float qx = fabsf(u) - (hs - rr), qy = fabsf(v) - (hs - rr);
            float ox = qx > 0.0f ? qx : 0.0f, oy = qy > 0.0f ? qy : 0.0f;
            float in = qx > qy ? qx : qy;
            float d = sqrtf(ox * ox + oy * oy) + (in < 0.0f ? in : 0.0f) - rr;
            float t = clamp01((blur - d) / (2.0f * blur));
            float a = opa * t * t * (3.0f - 2.0f * t);
            buf[(size_t)y * w + x] = (uint32_t)(a * 255.0f + 0.5f) << 24;
        }
    }
}

/* -------------------------------------------------------------------------- */
/* The cloth                                                                   */

static inline uint32_t hash2(int x, int y)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

static float rbox(float px, float py, float cx, float cy, float hw, float hh, float r)
{
    float qx = fabsf(px - cx) - (hw - r), qy = fabsf(py - cy) - (hh - r);
    float ox = qx > 0.0f ? qx : 0.0f, oy = qy > 0.0f ? qy : 0.0f;
    float in = qx > qy ? qx : qy;
    return sqrtf(ox * ox + oy * oy) + (in < 0.0f ? in : 0.0f) - r;
}

void gn_felt_draw(uint16_t *buf, int w, int h, int tx, int ty, int tw, int th)
{
    const float base[3] = { 26.0f, 104.0f, 60.0f };
    const float lcx = w * 0.42f, lcy = h * 0.36f;
    const float rmax = sqrtf((float)(w * w + h * h)) * 0.55f;
    const float tcx = tx + tw * 0.5f, tcy = ty + th * 0.5f;

    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            /* the nap: a fine grain and a coarser, longer weave */
            float grain = (float)(hash2(x, y) & 15) - 7.5f;
            float weave = (float)(hash2(x / 3, y / 2 + 7919) & 15) - 7.5f;
            float dx = (x - lcx) / rmax, dy = (y - lcy) / rmax;
            float k = 1.12f - 0.62f * (dx * dx + dy * dy);

            if (th > 0) {
                float d = rbox(x + 0.5f, y + 0.5f, tcx, tcy, tw * 0.5f, th * 0.5f, 22.0f);
                if (d < 0.0f) {
                    /* sunk: darker, with the upper rim's shadow inside */
                    float ds = rbox(x + 0.5f, y + 0.5f, tcx + 3.0f, tcy + 5.0f,
                                    tw * 0.5f, th * 0.5f, 22.0f);
                    float sh = clamp01((ds + 7.0f) / 9.0f);
                    k *= 0.58f * (1.0f - 0.5f * sh * sh);
                } else if (d < 2.5f) {
                    k *= y > tcy ? 1.28f : 0.72f;     /* the lip catches the light below */
                }
            }
            float r = base[0] * k + grain * 0.6f + weave * 0.4f;
            float g = base[1] * k + grain + weave * 0.8f;
            float b = base[2] * k + grain * 0.7f + weave * 0.5f;
            int ri = r < 0 ? 0 : (r > 255 ? 255 : (int)r);
            int gi = g < 0 ? 0 : (g > 255 ? 255 : (int)g);
            int bi = b < 0 ? 0 : (b > 255 ? 255 : (int)b);
            buf[(size_t)y * w + x] = (uint16_t)(((ri >> 3) << 11) | ((gi >> 2) << 5) | (bi >> 3));
        }
    }
}
