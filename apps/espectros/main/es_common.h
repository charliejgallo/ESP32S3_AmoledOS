/*
 * ESPECTROS - what every file shares: the screen, small vector maths and the
 * PSRAM allocator.
 *
 * The world: X to the right of "forward", Y forward, Z up. A direction is a
 * unit vector; the stars and the nebulae are at infinity, the ghosts at a
 * few metres.
 */
#pragma once

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ES_W      368
#define ES_H      448
#define ES_CX     184
#define ES_CY     224
#define ES_FOCAL  300.0f                /* px: 63 degrees across, 73 high */

#define ES_PI     3.14159265f
#define ES_DEG    (ES_PI / 180.0f)

typedef struct { float x, y, z; } es_v3;

static inline es_v3 es_v3_make(float x, float y, float z) { es_v3 v = { x, y, z }; return v; }
static inline float es_dot(es_v3 a, es_v3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline es_v3 es_add(es_v3 a, es_v3 b) { return es_v3_make(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline es_v3 es_sub(es_v3 a, es_v3 b) { return es_v3_make(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline es_v3 es_scale(es_v3 a, float k) { return es_v3_make(a.x * k, a.y * k, a.z * k); }
static inline es_v3 es_cross(es_v3 a, es_v3 b)
{
    return es_v3_make(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
static inline float es_len(es_v3 a) { return sqrtf(es_dot(a, a)); }
static inline es_v3 es_norm(es_v3 a)
{
    float l = es_len(a);
    return l > 1e-6f ? es_scale(a, 1.0f / l) : es_v3_make(0, 1, 0);
}
static inline float es_clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
static inline int es_clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

/* azimuth (0 forward, + to the right) and elevation, both in radians */
static inline es_v3 es_dir(float az, float el)
{
    float ce = cosf(el);
    return es_v3_make(sinf(az) * ce, cosf(az) * ce, sinf(el));
}
static inline float es_az(es_v3 d) { return atan2f(d.x, d.y); }
static inline float es_el(es_v3 d) { return asinf(es_clampf(d.z, -1.0f, 1.0f)); }

/* the camera: its three axes in the world, and how fast it turns */
typedef struct {
    es_v3 r, u, d;                      /* right, up, into the screen */
    float rate;                         /* degrees a second, smoothed */
} es_view_t;

/* a world direction (or point) into the camera's frame; false behind it */
static inline bool es_project(const es_view_t *v, es_v3 p, float *sx, float *sy, float *zc)
{
    float z = es_dot(p, v->d);
    *zc = z;
    if (z < 0.05f) return false;
    float k = ES_FOCAL / z;
    *sx = (float)ES_CX + es_dot(p, v->r) * k;
    *sy = (float)ES_CY - es_dot(p, v->u) * k;
    return true;
}

void *es_malloc(size_t n);              /* PSRAM on the board */
void *es_calloc(size_t n);

/* xorshift */
static inline uint32_t es_rand(uint32_t *s)
{
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}
static inline float es_randf(uint32_t *s) { return (float)(es_rand(s) >> 8) * (1.0f / 16777216.0f); }
static inline float es_randr(uint32_t *s, float lo, float hi) { return lo + (hi - lo) * es_randf(s); }
