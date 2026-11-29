/*
 * GECKO - what a world looks like: the textures of its causeway, its walls
 * and the ground below, their palettes through the fog, the sky and the
 * scenery.
 *
 * Textures are 8-bit indices into the world's 256 colours, with mips (each
 * level half the last). The palette comes pre-mixed with the fog in
 * GK_FOG steps, and once more darker for the walls that face away from the
 * sun, so a pixel is one look-up. Stage 2 makes all of it in code
 * (gk_tex_make); stage 4 reads the same structure from gecko.pak.
 */
#pragma once

#include "gk_gfx.h"
#include "gk_world.h"

#include <stdbool.h>
#include <stdint.h>

#define GK_TEX          128         /* a causeway texture: 1.2 m a side       */
#define GK_TEX_LG       7
#define GK_GROUND       256         /* the ground's: GK_GROUND_M a side       */
#define GK_GROUND_LG    8
#define GK_GROUND_M     9.6f
#define GK_MIPS         5
#define GK_FOG          24          /* fog steps in a palette                 */
#define GK_SKY_W        1024        /* the backdrop's columns, all round      */
#define GK_SCENERY      3           /* kinds of scenery a world has           */
#define GK_SHADES       5           /* the walls darken towards the ground    */
#define GK_OBST         4

/* the obstacles' sprites */
enum { OB_LOG = 0, OB_ROCK, OB_BEAM, OB_BLOCK };

typedef struct {
    uint8_t  *tex[CL_N][GK_MIPS];   /* by cell class; [0] unused              */
    uint8_t  *face[GK_MIPS];        /* the causeway's side walls              */
    uint8_t  *ground[GK_MIPS];
    uint16_t *pal;                  /* [GK_SHADES][GK_FOG][256]: lit, then darker */
    uint32_t  sky_top, sky_hor;     /* the sky's gradient; the fog is sky_hor  */
    uint32_t  hill_far, hill_near;
    uint8_t  *hills;                /* [2][GK_SKY_W] heights above the horizon */
    float     fog0, fog1;           /* the causeway's fog: from, full          */
    float     gfog0, gfog1;         /* the ground's                            */
    gk_mip_t  scenery[GK_SCENERY];  /* standing on the ground, anchor at foot  */
    float     scen_h[GK_SCENERY];   /* their height, metres                    */
    /* from gecko.pak (stage 4): the horizon all round, the obstacles */
    uint8_t  *pano;                 /* pano_w x pano_h indices, 0 = the sky   */
    int16_t   pano_w, pano_h;
    uint16_t  pano_pal[256];
    gk_mip_t  ob[GK_OBST];          /* OB_*: anchor at the foot, ppm in the mip */
    bool      from_pak;
    bool      ok;
} gk_theme_t;

/* the coins, from the pack: eight frames of a turn */
typedef struct {
    gk_mip_t  f[8];
    bool      ok;
} gk_coins_t;

/* the prototype's worlds, made in code (a few hundred ms on the board) */
bool gk_tex_make(gk_theme_t *t, int theme);
/* a world from the open gecko.pak; false if the pack does not have it */
bool gk_tex_load(gk_theme_t *t, int theme);
void gk_tex_free(gk_theme_t *t);
bool gk_coins_load(gk_coins_t *c);
void gk_coins_free(gk_coins_t *c);
