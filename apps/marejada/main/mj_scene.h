/*
 * MAREJADA - a frame of the race: the camera and everything that is drawn
 */
#pragma once

#include "mj.h"
#include "mj_fx.h"
#include "mj_game.h"
#include "mj_model.h"
#include "mj_ras.h"
#include "mj_sea.h"
#include "mj_view.h"
#include "mj_world.h"

enum { CAM_NEAR = 0, CAM_FAR, CAM_FIRST, CAM_N };

/* how a racer looks */
typedef struct { uint32_t paint[3], suit[2], helmet, number, trim; } look_t;
#define PAL_N 12
extern const uint32_t g_paints[PAL_N];

typedef struct {
    int craft, paint, paint2, suit, helmet, number;     /* paints: into g_paints */
} style_t;
void look_of(look_t *o, const style_t *s);
/* the rivals' and the relay teams' */
void look_rival(look_t *o, int i, uint32_t seed);

typedef struct {
    sea_t    sea;
    view_t   view;
    world_t  world;
    bool     world_ok;
    int      place;
    mats_t   mats;
    stcache_t *sc;
    mesh_t   craft[CR_N][3], rider[3];
    uint16_t *own;                  /* GM_MAXR + 1 of OWN_LUT: the last is the ghost's */
    fx_t     fx;
    mj_cam_t cam;
    /* the camera's own state */
    int      cam_mode;
    float    cyaw, cdist, cy, croll, cf, shake;
    v3       cpos, look;
    bool     cam_set;
    int      cam_of;                /* whom it follows                        */
    float    orbit;                 /* the menu: it goes round                */
    bool     low;                   /* half the rows, filled in on the way out */
    float    detail;                /* 1 all .. 0.5: how far detail reaches   */
    float    spray;
} scene_t;

/* what stays while the app is open; the pack has to be open */
bool scene_init(scene_t *s);
void scene_free(scene_t *s);
/* a place, a sky and a sea; false: no memory */
bool scene_place(scene_t *s, int place, int sky, float sigma);
void scene_place_free(scene_t *s);
void scene_look(scene_t *s, int slot, const look_t *l);
void scene_cam_reset(scene_t *s);
/* after game_step: the camera, the spray, the geometry of one frame */
void scene_step(scene_t *s, const game_t *g, float dt);
void scene_build(scene_t *s, const game_t *g, ras_frame_t *f);
