/*
 * ESPECTROS - the picture
 *
 * Everything is light added onto black, as neon on an AMOLED: the nebulae,
 * the stars, the ghosts (sprites baked by code that always face the camera
 * and shrink with distance), the reticle, the arrow. Text is the one thing
 * laid over: LVGL renders each string once into a mask, the frame bakes it
 * in. The frame is RGB565 in the panel's byte order, for
 * aos_hal_display_blit().
 */
#pragma once

#include "es_common.h"
#include "es_game.h"

#define ES_SPR       128                /* a ghost's sprite, square */
#define ES_SKIRT     4                  /* frames of the skirt's wave */
#define ES_NEB       5
#define ES_NEB_S     176
#define ES_STARS     700
#define ES_RET       96                 /* the reticle's sprite */

typedef struct {
    uint8_t *a;
    int16_t  w, h;
} es_mask_t;

/* the words of the picture, by size */
enum { W_LEVEL, W_WAVE, W_CATCH, W_N };

typedef struct {
    uint8_t  *spr[GT_N][ES_SKIRT];
    uint16_t  lut[GT_N][256];           /* intensity -> RGB565, native order */
    uint8_t  *neb[ES_NEB];
    int16_t  *neb_span;                 /* per nebula and row: first, last+1 */
    uint16_t  neb_lut[ES_NEB][256];
    es_v3     neb_dir[ES_NEB];
    es_v3    *star;
    uint8_t  *star_b, *star_t;
    uint16_t  star_lut[3][256];
    uint8_t  *ret;
    uint16_t  ret_lut[256];
    bool      ok;

    /* baked by the interface, on LVGL's thread */
    es_mask_t d20[10], d36[10];
    es_mask_t colon20, slash20, plus36;
    es_mask_t word[W_N];
    es_mask_t banner[BN_N];
    es_mask_t hint[HN_N];
} es_art_t;

typedef struct {
    float time;                         /* seconds, for what only shimmers */
    bool  hud;                          /* the counters and the words */
    bool  reticle;
} es_frame_opts_t;

bool es_art_bake(es_art_t *a);          /* sprites, nebulae, stars: the worker */
void es_art_free(es_art_t *a);
void es_mask_free(es_mask_t *m);
uint32_t es_type_rgb(int type);

void es_render(const es_art_t *a, const es_game_t *g, const es_view_t *v, const es_frame_opts_t *o,
               uint16_t *fb);
