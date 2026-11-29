/*
 * GECKO - what is written over the run: the distance, the coins, the pause
 * button and the banners
 *
 * The frame goes straight to the panel, so everything is IN the frame. Text
 * is rendered once by LVGL when the app opens (gecko.c) into alpha masks and
 * baked here into sprites with a gradient and a dark outline, as Turbo does.
 */
#pragma once

#include "gk_game.h"
#include "gk_gfx.h"

#include <stdbool.h>
#include <stdint.h>

enum {
    TX_RECORD = 0,      /* "NEW RECORD!"                        */
    TX_TURN,            /* "TURN!" over the arrow, first corners */
    TX_JUNGLE,          /* the worlds' names                    */
    TX_TEMPLE,
    TX_DESERT,
    TX_N
};

#define GK_GLYPHS   11      /* 0-9 then 'm' */
#define GK_PAUSE_R  64      /* the pause corner, for the touch */

typedef struct {
    uint8_t *a;
    int16_t  w, h;
} gk_mask_t;

typedef struct {
    gk_sprite_t big[GK_GLYPHS];     /* the distance (36 px)  */
    gk_sprite_t sml[GK_GLYPHS];     /* the coins (20 px)     */
    gk_sprite_t word[TX_N];
    bool        ok;
} gk_hud_t;

typedef struct {
    char   t_dist[12], t_coins[8];
    int    banner;                  /* TX_* or -1            */
    float  banner_t;
    int    turn;                    /* the corner's sides now, for the arrows */
    bool   hint;                    /* show "TURN!" (the first corners) */
    float  t;
} gk_hud_state_t;

bool gk_hud_bake(gk_sprite_t *out, const gk_mask_t *m, uint32_t top, uint32_t bottom, int outline);
void gk_hud_free(gk_hud_t *h);
void gk_hud_events(gk_hud_state_t *st, const gk_game_t *g, uint32_t ev, float dt);
void gk_hud_prepare(gk_hud_state_t *st, const gk_game_t *g);
void gk_hud_draw(const gk_hud_t *h, gk_img_t *im, const gk_hud_state_t *st);
