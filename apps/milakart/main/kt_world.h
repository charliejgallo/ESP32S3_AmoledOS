/*
 * MILA KART - the land: the ground, the road, the bridges, the tunnel, what
 * stands beside them, and what of it is seen from each stretch of the road.
 *
 * All of it is pieces: small meshes of at most 256 corners, already in the
 * world's space and lit (kt_wmesh_t), each with up to three levels of
 * detail; and things that repeat (palms, rocks), a mesh and many places.
 *
 * The circuit is closed and the eye rides it, so what can be seen from a
 * stretch of KW_STRETCH points is worked out once, as the world is made: the
 * pieces are drawn as numbers, small, in the four directions, from several
 * places of the stretch, and whatever left a pixel goes on the stretch's
 * list, nearest first. That much work is done beforehand (kt_seen.h) and here
 * only if the world is not the one it was done for. A frame takes the list and drops what is outside the
 * view (kt_world_view).
 */
#pragma once

#include "kt_render.h"
#include "kt_track.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define KW_GATE    58.0f            /* metres along: the start */
#define KW_CELL    4.0f             /* metres a cell of the ground */
#define KW_CELLS   128              /* a side */
#define KW_HALF    256.0f
#define KW_CHUNK   8                /* cells a piece */
#define KW_LODS    3
#define KW_STRETCH 6                /* points of the road (2 m) a list serves */
#define KW_LOD1    75.0f            /* metres from which a piece is drawn with half its detail */
#define KW_LOD2    150.0f

typedef struct {
    kt_wmesh_t lod[KW_LODS];        /* the ones it lacks repeat the last */
    float x, y, z, r;               /* its middle and its reach */
    bool  road;                     /* it lies on the ground, which goes after it */
} kw_piece_t;

/* something that repeats */
enum {
    KP_PALM = 0, KP_PALM2, KP_ROCK, KP_BUSH, KP_BOAT, KP_BARREL, KP_CRATE, KP_BUOY,
    KP_SPIRE, KP_CRYSTAL, KP_DISH, KP_SAUCER,           /* the red desert's */
    KP_TYRES, KP_HEAP, KP_LAMP,                         /* the scrapyard's */
    KP_MUSH, KP_FLOWER, KP_BLADES, KP_LILY,             /* the garden's */
    KP_KINDS
};
typedef struct {
    float x, y, z;
    float size, yaw;
    uint8_t kind, var;
    float solid;                    /* the radius a kart cannot enter; 0 none */
} kw_prop_t;

/* what is built and stops a kart: upright, round */
typedef struct {
    float x, y, r, top;
} kw_block_t;
extern kw_block_t kw_block[];
extern int kw_nblock;

static inline bool kw_floats(int kind)      /* it bobs, and leaves no shadow */
{
    return kind == KP_BOAT || kind == KP_BUOY || kind == KP_LILY || kind == KP_SAUCER;
}

extern int kw_npiece, kw_nprop, kw_nstretch;
extern kw_piece_t *kw_piece;
extern kw_prop_t  *kw_prop;

typedef void (*kw_step_fn)(void *arg, int percent);     /* how the making goes */
/* the land of the present world (kt_theme.h), round its circuit, already made */
bool kt_world_init(kt_split_fn split, kw_step_fn step, void *arg);
void kt_world_free(void);

/* the bare ground, metres */
float kt_ground(float x, float y);
/* and its slope */
void  kt_ground_n(float x, float y, float n[3]);

/* The pieces and the props a view sees, into its list. seg: the point of the
 * road the eye is nearest to; on_road false (the eye is far from the road):
 * everything is tried */
void kt_world_view(kt_scene_t *s, int seg, bool on_road);

/* what the lists take, and how full */
typedef struct {
    int pieces, props, tris, stretches;
    int list_max, list_mean;
    bool kept;                      /* what is seen came worked out (kt_seen.h) */
} kw_info_t;
extern kw_info_t kw_info;
