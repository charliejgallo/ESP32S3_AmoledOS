/*
 * GECKO - the gecko from gecko.pak: its cycles rendered in Blender from the
 * game's camera (tools/blender/game_renders.py), a region id and a light per
 * pixel. A skin is a palette: the 16 region colours through 32 light steps
 * make a table, and a pixel is one look-up.
 *
 * The frames stay compressed in PSRAM (~0.5 MB for all of them); the one on
 * screen is decoded when the frame changes, into one buffer.
 */
#pragma once

#include "gk_game.h"
#include "gk_gfx.h"

#include <stdbool.h>
#include <stdint.h>

enum { GA_RUN_C = 0, GA_RUN_L, GA_RUN_R, GA_JUMP, GA_SLIDE, GA_FALL, GA_CRASH, GA_CHEER, GA_IDLE, GA_N };
#define GA_FRAMES   8
#define GA_SKINS    8

typedef struct {
    uint8_t *lz;                /* the frame, compressed                     */
    uint32_t clen;
    int16_t  w, h, ax, ay;      /* (ax, ay): where the feet are              */
} gk_gframe_t;

typedef struct {
    gk_gframe_t f[GA_N][GA_FRAMES];
    uint8_t     n[GA_N];
    uint8_t    *cur;            /* the decoded frame                          */
    int         cur_a, cur_i;
    uint32_t    cur_cap;
    int         nskin, skin;
    char        skin_name[GA_SKINS][9];
    uint8_t     pal[GA_SKINS][16][3];
    uint16_t    lut[16][32];    /* the skin's colours through the light       */
    bool        ok;
} gk_art_t;

/* reads the gecko from the open pack; false if it is not there */
bool gk_art_load(gk_art_t *a);
void gk_art_free(gk_art_t *a);
void gk_art_skin(gk_art_t *a, int skin);
/* the gk_gecko_fn for the renderer (ctx = the gk_art_t) */
void gk_art_draw_gecko(gk_img_t *im, const gk_game_t *g, float sx, float sy, float scale, void *ctx);
