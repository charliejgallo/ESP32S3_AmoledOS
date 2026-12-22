/*
 * MAREJADA - a place: the land, what grows and stands on it, what floats,
 * and the course (tools/gen/world.py makes them)
 */
#pragma once

#include "mj.h"
#include "mj_model.h"
#include "mj_ras.h"
#include "mj_sea.h"

enum { PL_CORAL = 0, PL_PUERTO, PL_FIORDO, PL_N };

#define WD_N      256               /* cells a side                           */
#define WD_CELL   4.0f
#define WD_ORG    (-512.0f)
#define WD_FOG    16
#define WD_SPR    9
#define WD_SFOG   8

/* tools/gen/world.py's OBJ, in its order */
enum {
    OB_BOYAR = 0, OB_BOYAA, OB_MARK, OB_ARCH, OB_RAMP, OB_DOCK, OB_HUT, OB_CASA1, OB_CASA2, OB_CASA3, OB_CABIN, OB_WAREHOUSE,
    OB_CONTAINERS, OB_CRANE, OB_FARO, OB_VELERO, OB_PESQUERO, OB_CARGUERO, OB_ROCK1, OB_ROCK2, OB_ICE1, OB_ICE2, OB_UMBRELLA,
    OB_GULL, OB_PONTOON, OB_TOWER, OB_LANCHA, OB_N
};
#define OF_FLOAT 1
#define OF_PATH  2

typedef struct { int16_t x, z, y; uint8_t kind, size; } wtree_t;
typedef struct { int16_t x, z, y, yaw; uint8_t kind, flags, size, pad; int16_t rad, speed; } wobj_t;
typedef struct { int16_t x0, z0, x1, z1, r, top; } wcol_t;
typedef struct { int16_t x, z; uint16_t at; int8_t side; uint8_t pad; } wbuoy_t;

typedef struct {
    const uint8_t *tex;             /* three sizes, one after another         */
    int   w, h;
    float mw, mh;                   /* metres                                 */
} wspr_t;

typedef struct {
    int       id;
    int16_t  *h;                    /* 257 x 257, 1/16 m                      */
    uint8_t  *shade;                /* 257 x 257, the light on each vertex    */
    uint8_t  *hm;                   /* 256 x 256 for the sea (see sea_t)      */
    uint16_t *ci;
    int16_t  *cmax;                 /* the highest of each square, 1/16 m     */
    uint8_t (*box)[4];              /* the cells of each square with land over
                                     * the water: x0, z0, x1, z1, by eights   */
    uint8_t  *tex;
    uint8_t  *pal;
    uint16_t *lut;                  /* [WD_FOG][16 shades][256]               */
    wtree_t  *tree;
    int       ntree;
    uint16_t  tfirst[257];          /* the trees, by square                   */
    wobj_t   *obj;
    int       nobj;
    wcol_t   *col;
    int       ncol;
    int16_t  *path;                 /* pairs                                  */
    int       npath;
    wbuoy_t  *buoy;
    int       nbuoy;
    mesh_t    mesh[OB_N][2];
    wspr_t    spr[WD_SPR];
    uint8_t  *sprpal;
    uint16_t *sprlut;               /* [WD_SFOG][256]                         */
    float    *scr;                  /* a square's vertices in view            */
    sea_sil_t sil;
    float     t;
    bool      reverse;              /* the course is run the other way: the ramps turn */
} world_t;

/* false: something is missing, or there is no memory; free it anyway */
bool  world_load(world_t *w, int id);
void  world_free(world_t *w);
void  world_light(world_t *w, const mj_light_t *l);
/* the sea needs the ground under it */
void  world_to_sea(const world_t *w, sea_t *s);

float world_height(const world_t *w, float x, float z);

/* where a thing is now (it may float, or go round) */
void  world_obj_at(const world_t *w, const sea_t *s, const wobj_t *o, v3 *pos, m3 *rot);

/* the land, the plants and the things into the frame; fills w->sil. Far
 * detail falls with `cut` (1: all of it, 0.5: half the distance); `keep` is
 * how many vertices are left free for what is drawn after */
void  world_draw(world_t *w, ras_frame_t *f, stcache_t *sc, const mats_t *mats, const mj_light_t *l, const sea_t *s, const mj_cam_t *cam, float cut, int keep);
