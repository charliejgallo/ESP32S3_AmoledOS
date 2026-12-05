/*
 * BOLOS - small 3D vector helpers, all float and all inline
 *
 * The firmware lends sqrtf, sinf, cosf, atan2f and friends, but not fminf
 * or fmaxf: they are written here.
 */
#pragma once

#include <math.h>

#define BO_PI 3.14159265f
#define BO_DEG (BO_PI / 180.0f)

typedef struct { float x, y, z; } v3;

static inline float bo_minf(float a, float b) { return a < b ? a : b; }
static inline float bo_maxf(float a, float b) { return a > b ? a : b; }
static inline float bo_clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
static inline float bo_absf(float v) { return v < 0 ? -v : v; }

static inline v3 v3_make(float x, float y, float z) { v3 r = { x, y, z }; return r; }
static inline v3 v3_add(v3 a, v3 b) { return v3_make(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline v3 v3_sub(v3 a, v3 b) { return v3_make(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline v3 v3_scale(v3 a, float k) { return v3_make(a.x * k, a.y * k, a.z * k); }
static inline v3 v3_madd(v3 a, v3 b, float k) { return v3_make(a.x + b.x * k, a.y + b.y * k, a.z + b.z * k); }
static inline float v3_dot(v3 a, v3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline v3 v3_cross(v3 a, v3 b)
{
    return v3_make(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
static inline float v3_len(v3 a) { return sqrtf(v3_dot(a, a)); }
static inline v3 v3_norm(v3 a)
{
    float l = v3_len(a);
    return l > 1e-9f ? v3_scale(a, 1.0f / l) : v3_make(0, 0, 0);
}
/* a without its component along the unit vector n */
static inline v3 v3_perp(v3 a, v3 n) { return v3_madd(a, n, -v3_dot(a, n)); }

/* rotate v about the unit axis k by angle t (Rodrigues) */
static inline v3 v3_rot(v3 v, v3 k, float t)
{
    float c = cosf(t), s = sinf(t);
    v3 kxv = v3_cross(k, v);
    float kv = v3_dot(k, v);
    return v3_make(v.x * c + kxv.x * s + k.x * kv * (1 - c),
                   v.y * c + kxv.y * s + k.y * kv * (1 - c),
                   v.z * c + kxv.z * s + k.z * kv * (1 - c));
}

/* 3x3 matrices, row major: m[r][c] */
typedef struct { float m[3][3]; } m3;

static inline m3 m3_id(void)
{
    m3 r = { { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } } };
    return r;
}
static inline v3 m3_mul_v(const m3 *a, v3 v)
{
    return v3_make(a->m[0][0] * v.x + a->m[0][1] * v.y + a->m[0][2] * v.z,
                   a->m[1][0] * v.x + a->m[1][1] * v.y + a->m[1][2] * v.z,
                   a->m[2][0] * v.x + a->m[2][1] * v.y + a->m[2][2] * v.z);
}
/* transpose times v */
static inline v3 m3_tmul_v(const m3 *a, v3 v)
{
    return v3_make(a->m[0][0] * v.x + a->m[1][0] * v.y + a->m[2][0] * v.z,
                   a->m[0][1] * v.x + a->m[1][1] * v.y + a->m[2][1] * v.z,
                   a->m[0][2] * v.x + a->m[1][2] * v.y + a->m[2][2] * v.z);
}
static inline m3 m3_mul(const m3 *a, const m3 *b)
{
    m3 r;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++)
            r.m[i][j] = a->m[i][0] * b->m[0][j] + a->m[i][1] * b->m[1][j] + a->m[i][2] * b->m[2][j];
    return r;
}
/* rotation about a unit axis */
static inline m3 m3_axis(v3 k, float t)
{
    float c = cosf(t), s = sinf(t), C = 1 - c;
    m3 r = { { { c + k.x * k.x * C, k.x * k.y * C - k.z * s, k.x * k.z * C + k.y * s },
               { k.y * k.x * C + k.z * s, c + k.y * k.y * C, k.y * k.z * C - k.x * s },
               { k.z * k.x * C - k.y * s, k.z * k.y * C + k.x * s, c + k.z * k.z * C } } };
    return r;
}
/* Gram-Schmidt on the columns, so a matrix integrated step by step stays a rotation */
static inline void m3_ortho(m3 *a)
{
    v3 c0 = v3_norm(v3_make(a->m[0][0], a->m[1][0], a->m[2][0]));
    v3 c1 = v3_make(a->m[0][1], a->m[1][1], a->m[2][1]);
    c1 = v3_norm(v3_perp(c1, c0));
    v3 c2 = v3_cross(c0, c1);
    a->m[0][0] = c0.x; a->m[1][0] = c0.y; a->m[2][0] = c0.z;
    a->m[0][1] = c1.x; a->m[1][1] = c1.y; a->m[2][1] = c1.z;
    a->m[0][2] = c2.x; a->m[1][2] = c2.y; a->m[2][2] = c2.z;
}
