/*
 * MAREJADA - meshes: from the pack to the screen
 *
 * Lit by the vertex: the sun, the sky from above, the occlusion Blender's
 * rays measured, and a highlight. The light is a number from 0 to 31, and a
 * table a material (and a level of fog) turns it into a colour.
 */
#pragma once

#include "mj.h"
#include "mj_ras.h"
#include "mj_sea.h"

#define MAT_N     64
#define MAT_FOG   8
#define MAT_OWN   8                 /* the first eight are each racer's own   */

/* the first eight, the ones a racer paints */
enum { C_PAINT1 = 0, C_PAINT2, C_PAINT3, C_SUIT1, C_SUIT2, C_HELMET, C_NUMBER, C_TRIM };

typedef struct { int16_t x, y, z; int8_t nx, ny, nz; uint8_t ao, tag, pad; } mv_t;
typedef struct { uint16_t a, b, c; uint8_t mat, pad; } mt_t;

typedef struct {
    uint8_t *blob;
    const mv_t *v;
    const mt_t *t;
    const int8_t *pose;             /* (npose - 1) x nv x 3, 1/128 m          */
    int   nv, nt, npose;
    float unit;                     /* metres a unit                          */
    float radius;
} mesh_t;

typedef struct {
    rgbf     col[MAT_N];
    uint8_t  shine[MAT_N];
    uint16_t *lut;                  /* [mat][fog][32]                         */
    int      n;
} mats_t;

bool mesh_load(mesh_t *m, const char *name);
void mesh_free(mesh_t *m);

bool mats_load(mats_t *m);
void mats_free(mats_t *m);
void mats_light(mats_t *m, const mj_light_t *l);
/* a racer's own eight: out is [MAT_OWN][MAT_FOG][32] */
#define OWN_LUT (MAT_OWN * MAT_FOG * 32)
void mats_own(uint16_t *out, const rgbf col[MAT_OWN], const uint8_t shine[MAT_OWN], const mj_light_t *l);

/* the states of a frame, so that equal materials share one */
typedef struct {
    int16_t std[MAT_FOG][MAT_N];
    int16_t own[16][MAT_FOG][MAT_OWN];
} stcache_t;
void stcache_reset(stcache_t *c);

typedef struct {
    const mesh_t *mesh;
    v3    pos;
    m3    rot;
    float scale;
    int   racer;                    /* -1, or whose colours (0..15)           */
    const uint16_t *own;
    float steer;                    /* the handlebar, radians                 */
    float lean, stand, tuck;        /* the poses                              */
    float dim;                      /* 1: full light; less, in shadow         */
    float flap;                     /* the wings, how far up                  */
} draw_t;

int  fog_level(const mj_light_t *l, float dist);
/* whether any of it may be on the screen */
bool mesh_seen(const mesh_t *m, const mj_cam_t *cam, v3 pos, float scale);
void mesh_draw(ras_frame_t *f, stcache_t *sc, const mats_t *mats, const mj_light_t *l, const mj_cam_t *cam, const draw_t *d);
