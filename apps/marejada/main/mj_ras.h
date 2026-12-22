/*
 * MAREJADA - the rasteriser
 *
 * A frame is built once (vertices already projected, triangles binned into
 * bands of 16 rows) and then drawn band by band by BOTH cores: whoever is
 * free takes the next band. A band is drawn in the core's own strip of
 * colour and depth and copied out once, so overdraw never touches PSRAM.
 *
 * Depth is 1/z in 16 bits, linear on the screen: nearer is larger.
 */
#pragma once

#include "mj.h"

#define RAS_BAND   16
/* the scene is drawn at half the width and filled in on the way out: on the
 * watch what costs is the pixel, and rows matter more than columns to a sea
 * seen from low down. What is written over it keeps the full width */
#define RAS_W      (MJ_W / 2)
#define RAS_NBAND  (MJ_H / RAS_BAND)    /* at most: half of them at half height */
#define RAS_FOAM0  210              /* the water's tables: foam from here on */
#define RAS_NEAR   0.35f            /* metres; 1/z = 1/RAS_NEAR is 65000      */
#define RAS_ZK     (65000.0f * RAS_NEAR)

/* a vertex on the screen */
typedef struct {
    int16_t  x, y;                  /* 1/16 pixel                            */
    uint16_t z;
    uint16_t s;                     /* 8.8: the shade, or the water's index   */
    int16_t  u, v;                  /* 1/16 texel                            */
    uint8_t  row;                   /* water: which row of its table, 4.4     */
    uint8_t  foam;                  /* water: how much foam                   */
    uint8_t  clip, pad;
} rv_t;

typedef struct { uint16_t a, b, c, st; } rt_t;

enum {
    RK_SHADE = 0,                   /* lut[32 shades]                         */
    RK_TEX,                         /* lut[16 shades][256] over an 8-bit tile */
    RK_TEXKEY,                      /* the same, texel 0 is a hole            */
    RK_WATER,                       /* lut[16 rows][256], two scales of ripple */
    RK_FOAM,                        /* the same with foam                     */
};
#define RF_TWOSIDED 1
#define RF_SOFT     2               /* texture: jitter the sample (dithered
                                     * filtering, for a tile seen up close)   */

/* the camera, and a point through it */
typedef struct {
    v3    pos;
    float yaw, pitch, roll;
    m3    m;
    float f;                        /* pixels at 1 m                          */
    float cx, cy;
    float ky;                       /* rows drawn for each of the screen's: 1, or 0.5 */
} mj_cam_t;

static inline float mj_rcp(float x)                 /* x > 0; good to 1e-5   */
{
    union { float f; uint32_t i; } u = { x };
    u.i = 0x7EF311C3u - u.i;
    float r = u.f;
    r = r * (2.0f - x * r);
    r = r * (2.0f - x * r);
    return r * (2.0f - x * r);
}

enum { CL_LEFT = 1, CL_RIGHT = 2, CL_TOP = 4, CL_BOTTOM = 8, CL_NEAR = 16 };

/* view space (x right, y up, z ahead) to the screen */
static inline void cam_screen(const mj_cam_t *c, float vx, float vy, float vz, rv_t *o)
{
    if (vz < RAS_NEAR) {
        o->clip = CL_NEAR;
        o->x = o->y = 0;
        o->z = 65000;
        return;
    }
    /* one step less than mj_rcp: 2e-4, a sixteenth of a pixel */
    union { float f; uint32_t i; } u = { vz };
    u.i = 0x7EF311C3u - u.i;
    float iz = u.f;
    iz = iz * (2.0f - vz * iz);
    iz = iz * (2.0f - vz * iz);
    float k = c->f * iz;
    float fx = (c->cx + vx * k) * 16.0f, fy = (c->cy - vy * k) * 16.0f * c->ky;
#if defined(__XTENSA__)
    int sx = (int)fx, sy = (int)fy;                     /* the instruction saturates */
#else
    int sx = (int)mj_clamp(fx, -1e6f, 1e6f), sy = (int)mj_clamp(fy, -1e6f, 1e6f);
#endif
    int cl = 0, h = c->ky < 1.0f ? MJ_H * 8 : MJ_H * 16;
    if ((unsigned)sx >= MJ_W * 16) {
        cl = sx < 0 ? CL_LEFT : CL_RIGHT;
        if (sx < -14400) sx = -14400;
        if (sx > 14400) sx = 14400;
    }
    if ((unsigned)sy >= (unsigned)h) {
        cl |= sy < 0 ? CL_TOP : CL_BOTTOM;
        if (sy < -14400) sy = -14400;
        if (sy > 14400) sy = 14400;
    }
    o->clip = (uint8_t)cl;
    o->x = (int16_t)sx;
    o->y = (int16_t)sy;
    o->z = (uint16_t)(int)(RAS_ZK * iz);
}
static inline void cam_project(const mj_cam_t *c, v3 p, rv_t *o)
{
    v3 d = v3_sub(p, c->pos);
    cam_screen(c, v3_dot(c->m.r, d), v3_dot(c->m.u, d), v3_dot(c->m.f, d), o);
}

/* what a run of triangles shares */
typedef struct {
    uint8_t  kind, flags;
    uint8_t  ush, vsh;              /* tile: 1 << ush by 1 << vsh texels      */
    int16_t  w1, w2;                /* water: the weight of each scale, /64   */
    const uint16_t *lut;
    const void     *tex;            /* uint8_t tile, or int8_t ripple         */
    const uint8_t  *tex2;           /* the bubbles                            */
} rs_t;

/* an upright picture: a tree, a splash */
typedef struct {
    int16_t  x0, y0, x1, y1;        /* on the screen, may stick out           */
    uint16_t z;
    uint8_t  kind;                  /* SK_*                                   */
    uint8_t  alpha;                 /* SK_PUFF: 0..255                        */
    uint16_t tw, th;                /* texels                                 */
    const uint8_t  *tex;            /* 8 bits a texel, 0 is a hole            */
    const uint16_t *lut;            /* 256 colours                            */
    int32_t  shear;                 /* 16.16 pixels to the side per row up from
                                     * the foot: the camera's roll            */
} rsp_t;
enum { SK_KEY = 0, SK_KEYFLIP, SK_PUFF };

enum { RC_SOLID = 0, RC_SPRITE, RC_WATER, RC_FX, RC_N };

#define RAS_MAXV   13500
#define RAS_MAXT   7000
#define RAS_MAXN   11000
#define RAS_MAXST  600
#define RAS_MAXSP  520

typedef struct {
    rv_t    *v;
    rt_t    *t;
    rs_t    *st;
    rsp_t   *sp;
    uint16_t *node;                 /* pairs: what, next                      */
    int      nv, nt, nst, nsp, nn;
    uint16_t head[RC_N][RAS_NBAND];
    /* the sky behind: a panorama, walked in a straight line per row */
    const uint16_t *sky;
    int      sky_w, sky_h;
    int32_t  sky_u, sky_v, sky_ux, sky_vx, sky_uy, sky_vy;      /* 16.16      */
    int      rows;                  /* MJ_H, or half: see mj_cam_t.ky         */
    int      vcap;                  /* no more vertices than this, for now    */
    uint8_t  full;                  /* what did not fit: 1 states, 2 nodes, 4 triangles, 8 sprites, 16 vertices */
    void    *user;                  /* the game's own, for the HUD            */
} ras_frame_t;

/* one per core */
typedef struct {
    uint16_t *c;                    /* RAS_W x RAS_BAND                       */
    uint16_t *z;
    mj_prof_t pf;
} ras_core_t;

bool ras_frame_alloc(ras_frame_t *f);
void ras_frame_free(ras_frame_t *f);
void ras_frame_reset(ras_frame_t *f);

bool ras_core_alloc(ras_core_t *c);
void ras_core_free(ras_core_t *c);

static inline int ras_vert(ras_frame_t *f, int n)
{
    if (f->nv + n > f->vcap) {
        f->full |= 16;
        return -1;
    }
    int i = f->nv;
    f->nv += n;
    return i;
}
int  ras_state(ras_frame_t *f, const rs_t *s);
void ras_tri(ras_frame_t *f, int cls, int a, int b, int c, int st);
void ras_sprite(ras_frame_t *f, int cls, const rsp_t *s);

/* draws one band into the core's strip (the HUD is the caller's) */
void ras_band(ras_core_t *c, const ras_frame_t *f, int band);
/* rows of a strip at the screen's width; twice: two rows for each, the first
 * one halfway from the row above (NULL at the top of the picture) */
void ras_out(const uint16_t *in, const uint16_t *above, uint16_t *out, int rows, bool twice);

/* mixes b over a, both in the panel's order; t 0..32 */
static inline uint16_t ras_mix(uint16_t a, uint16_t b, int t)
{
    uint32_t x = mj_swap(a), y = mj_swap(b);
    x = (x | (x << 16)) & 0x07E0F81Fu;
    y = (y | (y << 16)) & 0x07E0F81Fu;
    x = (x + (((y - x) * (uint32_t)t) >> 5)) & 0x07E0F81Fu;
    return mj_swap((uint16_t)(x | (x >> 16)));
}
