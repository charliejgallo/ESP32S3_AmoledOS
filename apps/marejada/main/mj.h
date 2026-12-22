/*
 * MAREJADA - what every file shares: sizes, memory, vectors, the cycle clock
 *
 * The engine (mj_ras, mj_sea, mj_world, mj_view) and the race (mj_game) know
 * nothing of LVGL nor of the HAL, so tools/bench.c runs them on the Mac.
 * The frame is 368 x 448 RGB565 in the PANEL's byte order (big-endian).
 */
#pragma once

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define MJ_W 368
#define MJ_H 448

#define MJ_PI 3.14159265f

/* PSRAM, always: a plain malloc under 1 KB would come out of internal RAM */
void *mj_malloc(size_t n);
void *mj_calloc(size_t n);
/* internal RAM; NULL if there is not enough left after it (see mj_mem.c) */
void *mj_malloc_fast(size_t n);

static inline uint32_t mj_cycles(void)
{
#if defined(__XTENSA__)
    uint32_t c;
    __asm__ volatile("rsr %0, ccount" : "=a"(c));
    return c;
#else
    extern uint32_t mj_host_cycles(void);
    return mj_host_cycles();
#endif
}

/* on the board floorf() is a call; this is two instructions */
static inline int mj_floor(float x)
{
    int i = (int)x;
    return i - (x < (float)i);
}
static inline float mj_clamp(float x, float a, float b) { return x < a ? a : (x > b ? b : x); }
static inline int mj_iclamp(int x, int a, int b) { return x < a ? a : (x > b ? b : x); }
static inline float mj_lerp(float a, float b, float t) { return a + (b - a) * t; }
static inline float mj_abs(float x) { return x < 0 ? -x : x; }
static inline float mj_min(float a, float b) { return a < b ? a : b; }
static inline float mj_max(float a, float b) { return a > b ? a : b; }
static inline float mj_smooth(float a, float b, float x)
{
    x = mj_clamp((x - a) / (b - a), 0, 1);
    return x * x * (3.0f - 2.0f * x);
}
static inline float mj_atan(float x) { return atan2f(x, 1.0f); }  /* the firmware does not export atanf */
static inline float mj_wrap(float a)
{
    while (a > MJ_PI) a -= 2 * MJ_PI;
    while (a < -MJ_PI) a += 2 * MJ_PI;
    return a;
}
/* 1/sqrt without the library: good to 0.2 % after one step, plenty for light */
static inline float mj_rsqrt(float x)
{
    union { float f; uint32_t i; } u = { x };
    u.i = 0x5f3759dfu - (u.i >> 1);
    return u.f * (1.5f - 0.5f * x * u.f * u.f);
}

typedef struct { float x, y, z; } v3;

static inline v3 v3_make(float x, float y, float z) { v3 v = { x, y, z }; return v; }
static inline v3 v3_add(v3 a, v3 b) { return v3_make(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline v3 v3_sub(v3 a, v3 b) { return v3_make(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline v3 v3_mul(v3 a, float s) { return v3_make(a.x * s, a.y * s, a.z * s); }
static inline float v3_dot(v3 a, v3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline v3 v3_norm(v3 a) { return v3_mul(a, mj_rsqrt(v3_dot(a, a) + 1e-12f)); }

/* columns are the body's axes in the world: x right, y up, z forward */
typedef struct { v3 r, u, f; } m3;

static inline v3 m3_apply(const m3 *m, v3 v)
{
    return v3_make(m->r.x * v.x + m->u.x * v.y + m->f.x * v.z,
                   m->r.y * v.x + m->u.y * v.y + m->f.y * v.z,
                   m->r.z * v.x + m->u.z * v.y + m->f.z * v.z);
}
static inline v3 m3_inv(const m3 *m, v3 v)
{
    return v3_make(v3_dot(m->r, v), v3_dot(m->u, v), v3_dot(m->f, v));
}
/* yaw 0 looks along +z and grows to the right (+x); pitch lifts the nose;
 * roll leans to the right */
m3 m3_euler(float yaw, float pitch, float roll);

static inline uint32_t mj_rnd(uint32_t *s)
{
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return *s = x;
}
static inline float mj_frnd(uint32_t *s) { return (float)(mj_rnd(s) >> 8) * (1.0f / 16777216.0f); }

/* colours: the panel's byte order, built from 0..255 channels */
static inline uint16_t mj_swap(uint16_t c) { return (uint16_t)((c >> 8) | (c << 8)); }
static inline uint16_t mj_rgb(int r, int g, int b)
{
    return mj_swap((uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)));
}
typedef struct { float r, g, b; } rgbf;             /* 0..1 */
static inline rgbf rgb_make(float r, float g, float b) { rgbf c = { r, g, b }; return c; }
static inline rgbf rgb_hex(uint32_t h)
{
    return rgb_make((float)((h >> 16) & 255) / 255.0f, (float)((h >> 8) & 255) / 255.0f, (float)(h & 255) / 255.0f);
}
static inline rgbf rgb_mix(rgbf a, rgbf b, float t)
{
    return rgb_make(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t);
}
static inline rgbf rgb_mul(rgbf a, rgbf b) { return rgb_make(a.r * b.r, a.g * b.g, a.b * b.b); }
static inline rgbf rgb_scale(rgbf a, float s) { return rgb_make(a.r * s, a.g * s, a.b * s); }
static inline rgbf rgb_add(rgbf a, rgbf b) { return rgb_make(a.r + b.r, a.g + b.g, a.b + b.b); }
/* rounded to 565 instead of cut: a table of these has no bias to dark */
static inline uint16_t rgb_pack(rgbf c)
{
    int r = (int)(mj_clamp(c.r, 0, 1) * 31.0f + 0.5f);
    int g = (int)(mj_clamp(c.g, 0, 1) * 63.0f + 0.5f);
    int b = (int)(mj_clamp(c.b, 0, 1) * 31.0f + 0.5f);
    return mj_swap((uint16_t)((r << 11) | (g << 5) | b));
}

/* what each part of a frame took, in cycles; one set per core */
enum {
    PF_STEP = 0,    /* the race: physics, rivals                             */
    PF_SEA,         /* this frame's ocean and its ripples                     */
    PF_WAKE,        /* the simulated square                                   */
    PF_LAND,        /* transforming and binning: the land, its outline        */
    PF_TREES,
    PF_THINGS,      /* docks, boats, buoys                                    */
    PF_MESH,        /* the water                                              */
    PF_SKIS,
    PF_T1, PF_T2,
    PF_SKY,
    PF_SOLID,       /* terrain, boats, skis, trees                            */
    PF_WATER,
    PF_FX,          /* spray                                                  */
    PF_HUD,
    PF_COPY,
    PF_PUSH,        /* to the panel                                           */
    PF_WAIT,
    PF_N
};
typedef struct { uint32_t c[PF_N]; } mj_prof_t;
/* building a frame, all on one core: what went by since the last lap is k's */
extern mj_prof_t *mj_lap_to;
extern uint32_t mj_lap_t;
static inline void mj_lap(int k)
{
    uint32_t t = mj_cycles();
    if (mj_lap_to) mj_lap_to->c[k] += t - mj_lap_t;
    mj_lap_t = t;
}
