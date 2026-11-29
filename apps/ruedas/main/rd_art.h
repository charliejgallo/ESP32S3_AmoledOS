/*
 * RUEDAS - the art, drawn in code into plain buffers (no LVGL, so the bench
 * can draw it too).
 *
 *   the board   a sheet of wood with the tracks carved into it, each groove
 *               with a stripe of its wheel's colour along the inside, a knob
 *               with a coloured inlay where a wheel's centre is free, and a
 *               brass ring round every crossing. RGB565, the whole screen,
 *               painted once per level.
 *   the beads   one sphere per colour, lit from the upper left with a hard
 *               highlight and a soft second one, and its shadow on the wood.
 *               RGB565A8, the format LVGL blends without converting.
 *   the stars   a five-pointed star in gold and in grey, any size.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "rd_model.h"

#ifdef __cplusplus
extern "C" {
#endif

#define RD_ART_W        368
#define RD_ART_H        448
#define RD_BOARD_Y0     50      /* the wood, top and bottom               */
#define RD_BOARD_Y1     398
#define RD_ART_SHADOW   4       /* extra pixels the shadow needs          */

/* The bead colours, by track: red, blue, yellow, green, violet, and the
 * pearl. 0xRRGGBB, for the inlays, the hub and the menu. */
uint32_t rd_art_color(int c);

/* The whole board for a geometry, into W*H RGB565. The buffer has to be
 * RD_ART_BUF_BYTES long: the wood's sine table lives at its tail, so that it
 * is in PSRAM with the board rather than a kilobyte of static data, which the
 * loader would put in internal RAM. */
#define RD_ART_BUF_BYTES ((size_t)RD_ART_W * RD_ART_H * 2 + 256 * sizeof(float))
void rd_art_board(uint16_t *fb, const rd_geom_t *g);

/* A bead: a square sprite of rd_art_bead_size(d) px a side, RGB565A8
 * (size*size*3 bytes). The bead's centre is rd_art_bead_center(d) px from
 * the sprite's top-left corner, on both axes. */
int   rd_art_bead_size(int d);
float rd_art_bead_center(int d);
void  rd_art_bead(uint8_t *out, int d, int color);

/* A star of side 'size', RGB565A8 (size*size*3 bytes). */
void rd_art_star(uint8_t *out, int size, bool lit);

#ifdef __cplusplus
}
#endif
