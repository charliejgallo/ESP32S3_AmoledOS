/*
 * CAUCE - the art, drawn in code into plain buffers (no LVGL, so the bench
 * can draw it too).
 *
 *   the box     a walnut frame round a dark tray; the pieces sit on the tray
 *               and the hole shows it. RGB565, painted once.
 *   a piece     one square of RGB565: wood with its grain (each piece its
 *               own), stained red for the entry and blue for the exit, or
 *               stone, or brushed metal; the channel carved into it as a U
 *               lit from the upper left; screws in the corners of whatever
 *               is screwed down, the well and the arrow of the entry, the
 *               drop of the exit. The corners outside its rounding are the
 *               tray's colour, so a piece is opaque and slides as a plain
 *               copy.
 *   the ball    a steel ball with its shadow, RGB565A8.
 *   the stars   a five-pointed star in gold and in grey, RGB565A8.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "cc_game.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The wood's waves come from a sine table that the caller keeps (256
 * floats, in PSRAM with the rest: static data would go to internal RAM). */
#define CC_ART_LUT_BYTES (256 * sizeof(float))
void cc_art_init(float *lut);

/* The box: w x h, with the tray's inside at (ix, iy), side 'inner'. */
void cc_art_box(uint16_t *fb, int w, int h, int ix, int iy, int inner);

/* The piece on 'cell' of b, s x s. 'seed' picks its grain. */
void cc_art_piece(uint16_t *out, int s, const cc_board_t *b, int cell, uint32_t seed);

/* The ball for pieces of side s: a sprite of cc_art_ball_size(s) a side,
 * RGB565A8, the ball's centre cc_art_ball_center(s) from its top-left. */
int   cc_art_ball_d(int s);
int   cc_art_ball_size(int s);
float cc_art_ball_center(int s);
void  cc_art_ball(uint8_t *out, int s);

/* A star of side 'size', RGB565A8 (size*size*3 bytes). */
void cc_art_star(uint8_t *out, int size, bool lit);

#ifdef __cplusplus
}
#endif
