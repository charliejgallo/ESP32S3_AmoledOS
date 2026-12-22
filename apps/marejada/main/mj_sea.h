/*
 * MAREJADA - the sea
 *
 * The waves are a real ocean spectrum, computed on the Mac and played as a
 * looping table (tools/gen/sea.py), sampled at two scales. The same function
 * lifts the skis and the mesh. On top of it a square of water around the
 * player is SIMULATED (the wave equation on a grid of 0.5 m): the wakes
 * spread, cross and rock whoever rides over them.
 *
 * The colour is one number, the angle between the eye's ray and the water:
 * it decides both how much the surface reflects and which part of the sky
 * it reflects. A table a ring of distance turns that angle into a colour, so
 * a ripple's slope only has to be ADDED to it.
 */
#pragma once

#include "mj.h"
#include "mj_ras.h"

#define SEA_WN      128             /* the foam's square: cells a side        */
#define SEA_VN      64              /* the simulated waves', in the middle    */
#define SEA_WCELL   0.5f            /* metres                                 */
#define SEA_LEVELS  20              /* tables along the distance              */

typedef struct {
    v3    sun;                      /* towards it                             */
    float sun_az, sun_el;
    rgbf  sun_c, amb_c;             /* light on things: the sun's, the sky's  */
    rgbf  fog_c;
    float fog_far;                  /* metres to half fog                     */
    rgbf  deep_c, shallow_c;        /* the water's own colour                 */
    float glint;                    /* the sun's path on the water, 0..1      */
    rgbf  sky_c[32];                /* the sky by elevation, 0..90 degrees    */
} mj_light_t;

typedef struct {
    const int8_t  *swell;           /* 32 x 64 x 64 x (h, sx, sz, foam)       */
    const int8_t  *ripple;          /* 16 x 128 x 128 x (sx, sz)              */
    const uint8_t *bubbles;
    int8_t   *cur[2];               /* now, at the two scales                 */
    /* the ripples now, in internal RAM if there is room. One table for the two
     * frames in flight: the older one ends with ripples 30 ms younger */
    uint8_t  *rip;                  /* 128 is flat                            */
    bool      rip_fast;
    uint16_t *lut;                  /* [level][open, shallow][16 rows][256]   */
    /* the ground, for the depth: 8 bits, 1/8 m, 160 is sea level */
    const uint8_t *hm;
    int       hm_n;                 /* cells a side (a power of two)          */
    float     hm_cell, hm_org;      /* metres; the corner's x and z           */
    float     t;
    float     amp;                  /* the state of the sea: sigma, metres    */
    float     a1, a2;
    float     foamk;
    /* the simulated square */
    int16_t  *wh, *wv;              /* height 1/1024 m, and its speed         */
    uint8_t  *wf;                   /* foam                                   */
    int       ox, oz;               /* the foam's corner, in cells            */
    int       vx, vz;               /* the waves': a smaller square in it     */
    int       fade;                 /* which quarter of the foam thins next   */
    int       weave;                /* which rows of the ripples move next    */
    bool      wset;
    float     wacc;
} sea_t;

bool  sea_init(sea_t *s);           /* the tables come from the pack          */
void  sea_free(sea_t *s);
void  sea_light(sea_t *s, const mj_light_t *l);
void  sea_state(sea_t *s, float sigma);

/* the clock moves; (cx, cz): who the square follows; heading: the camera's */
void  sea_step(sea_t *s, float dt, float cx, float cz);
void  sea_ripples(sea_t *s, float heading);

float sea_ground(const sea_t *s, float x, float z);    /* metres, < 0 under water */
/* the surface at a point; slopes and foam if asked for */
float sea_height(const sea_t *s, float x, float z, float *sx, float *sz);
float sea_height_full(const sea_t *s, float x, float z, float *sx, float *sz, float *foam);

/* something pushes the water: dv in m/s at the centre, r in metres */
void  sea_push(sea_t *s, float x, float z, float r, float dv);
void  sea_foam(sea_t *s, float x, float z, float r, int amount);

/* sil: how high (tangent) the land stands over the horizon by column of the
 * view, and how far: what the water reflects instead of the sky */
#define SEA_SIL 32
typedef struct { float tan_h[SEA_SIL], dist[SEA_SIL]; } sea_sil_t;
void  sea_mesh(sea_t *s, ras_frame_t *f, const mj_cam_t *cam, const mj_light_t *l, const sea_sil_t *sil);
