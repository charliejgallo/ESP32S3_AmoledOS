/*
 * GECKO - the frame
 *
 * Once a frame, gk_render_prepare(): the camera, the causeway's visible
 * side walls in screen space, and the draw list of what stands on it, far
 * to near. Then gk_render_band() for each band of rows, in this order:
 *
 *   sky        the gradient and the hills all round, by the camera's heading
 *   walls      column by column, 1/z linear along each; mask = 2
 *   floor      each row meets the causeway's top (y = 0) and the ground
 *              (y = -GK_DEPTH) at one depth each, so along the row the world
 *              moves by a constant step: the cell map says causeway or not;
 *              causeway wins over everything (mask = 1), the ground fills
 *              what neither covers
 *   sprites    far to near; scenery standing on the ground skips the masked
 *              pixels below the row where its foot meets the causeway's plane
 *
 * The mask is a byte per pixel of the band.
 */
#pragma once

#include "gk_game.h"
#include "gk_gfx.h"
#include "gk_tex.h"

#include <stdint.h>

#define GK_BAND         32

enum {
    GK_PROF_STEP = 0,   /* the game                                 */
    GK_PROF_PREP,
    GK_PROF_SKY,
    GK_PROF_WALL,
    GK_PROF_FLOOR,
    GK_PROF_SPRITE,
    GK_PROF_HUD,
    GK_PROF_COPY,
    GK_PROF_WAIT,
    GK_PROF_N
};

typedef struct gk_render gk_render_t;

/* how the gecko is drawn: the prototype's shapes, or the renders (stage 3) */
typedef void (*gk_gecko_fn)(gk_img_t *im, const gk_game_t *g, float sx, float sy, float scale, void *ctx);

gk_render_t *gk_render_new(void);
void gk_render_free(gk_render_t *r);
void gk_render_themes(gk_render_t *r, const gk_theme_t *themes);   /* TH_N of them */
void gk_render_gecko(gk_render_t *r, gk_gecko_fn fn, void *ctx);
void gk_render_coins(gk_render_t *r, const gk_coins_t *coins);
void gk_render_prepare(gk_render_t *r, const gk_game_t *g);
/* rows [y0, y1) of the frame into im (whose rows are the frame's), the
 * mask's rows likewise (mask points at the band's first row) */
void gk_render_band(gk_render_t *r, gk_img_t *im, uint8_t *mask, int y0, int y1);
uint32_t *gk_render_cycles(gk_render_t *r);
/* the bench: sprites' time by kind (SP_*) and how many were drawn */
uint32_t *gk_render_kind_stats(gk_render_t *r, uint32_t **counts);
/* the prototype's gecko, in shapes */
void gk_render_gecko_shapes(gk_img_t *im, const gk_game_t *g, float sx, float sy, float scale, void *ctx);
