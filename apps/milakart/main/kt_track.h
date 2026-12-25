/*
 * MILA KART - the circuit: a closed line through the island, cut in points every
 * two metres, with its height, its width and what is under the wheels at
 * each. Everything else asks it: the world is laid around it, the karts ride
 * it, the rivals follow it, and progress in the race is metres along it.
 *
 * Whoever rides keeps which stretch of the line they are on, and is only
 * looked for near it: that is what lets the road pass over itself.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

enum {
    TF_BRIDGE = 1,          /* planks in the air: the ground does not follow it */
    TF_TUNNEL = 2,
    TF_GAP    = 4,          /* no road at all: a jump */
    TF_KERB   = 8,          /* a bend: kerbs */
    TF_RAMP   = 16,
};

typedef struct {
    float x, y, z;
    float tx, ty;           /* along, unit, on the ground */
    float slope;            /* rise a metre */
    float hw;               /* half its width */
    float curve;            /* 1 / radius, left positive */
    float line;             /* where the good line goes, metres to the left of the middle */
    float vmax;             /* metres a second the bend takes without sliding */
    uint8_t flags;          /* of the stretch from here to the next point */
} kt_tp_t;

typedef struct {
    kt_tp_t *p;
    int      n;
    float    len, step;     /* metres round, and from a point to the next */
} kt_track_t;

/* things laid on the road */
typedef struct {
    float s, lat;           /* metres along, metres to the left of the middle */
    float len, hw;
} kt_pad_t;

typedef struct {
    float s, lat;
} kt_spot_t;

extern kt_track_t kt_trk;
/* the present circuit's */
#define KT_CAPSULES 24
extern const kt_pad_t  *kt_pads;
extern int              kt_npads;
extern const kt_spot_t *kt_capsules;        /* where the capsules wait */
extern int              kt_ncapsules;       /* up to KT_CAPSULES */
extern float kt_jump_at, kt_jump_gap;       /* the lip of the jump, metres along, and how long it is */
/* the box where what passes under a bridge is water (or dust), not ground */
extern float kt_wet[4];                     /* x0, x1, y0, y1 */

/* the short cut over the ground: leaving the road between a0 and a1 one may
 * come back between b0 and b1 */
extern float kt_cut_a0, kt_cut_a1, kt_cut_b0, kt_cut_b1;

bool kt_track_init(int world);              /* KW_* (kt_theme.h) */
void kt_track_free(void);
/* a circuit's outline for its card, any of them, made or not: n points in
 * 0..1 of a square, y down */
void kt_track_shape(int world, float (*xy)[2], int n);

/* Where on the line x, y is, looking `ahead` points around *seg: the point's
 * number, metres along and metres to the left. false: nothing near */
typedef struct {
    int   seg;
    float s, lat, z, slope, hw;
    float tx, ty;
    uint8_t flags;
} kt_on_t;
void kt_track_find(float x, float y, int seg, int around, kt_on_t *o);
/* the point at s metres and lat to the left */
void kt_track_at(float s, float lat, kt_on_t *o, float *x, float *y);

static inline int kt_seg_wrap(int i)
{
    return i < 0 ? i + kt_trk.n : i >= kt_trk.n ? i - kt_trk.n : i;
}
/* the shortest way round from a to b, metres */
static inline float kt_s_diff(float b, float a)
{
    float d = b - a;
    while (d > kt_trk.len * 0.5f) d -= kt_trk.len;
    while (d < -kt_trk.len * 0.5f) d += kt_trk.len;
    return d;
}
