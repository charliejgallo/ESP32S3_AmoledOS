/*
 * Respirar - the flower, drawn without LVGL.
 *
 * A six-petal flower on black whose size is the breath. The trick that makes
 * it cheap: the colour of every pixel is a fixed function of where the pixel
 * is, never of how big the flower is. Growing only uncovers pixels at the
 * rim and shrinking only covers them, so a frame touches the thin ring
 * between the old edge and the new one and nothing inside it. The ring is
 * reported as a handful of rectangles for the caller to invalidate.
 *
 * Everything is mirrored about both axes, so the tables hold one quadrant.
 * Radii are in 1/16 px.
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define RF_BOX       300                 /* the canvas is RF_BOX x RF_BOX   */
#define RF_HALF      (RF_BOX / 2)
#define RF_SUB       16                  /* radius units per pixel          */
#ifndef RF_HALO_PX
#define RF_HALO_PX   6                   /* glow outside the edge           */
#endif
#define RF_R_MAX     ((RF_HALF - RF_HALO_PX - 2) * RF_SUB)
#define RF_BANDS     6                   /* row bands per half, for rects   */
#define RF_MAX_RECTS (RF_BANDS * 2 * 2)  /* top/bottom x left/right         */

typedef struct {
    int16_t x1, y1, x2, y2;              /* canvas pixels, inclusive        */
} rf_rect_t;

typedef struct rf_s rf_t;

/* Builds the tables and paints the flower at radius 0 (all black) into
 * fb, an RF_BOX x RF_BOX RGB565 buffer the caller owns. NULL on no memory. */
rf_t *rf_create(uint16_t *fb);
void  rf_destroy(rf_t *f);

/* Repaints the whole box at radius r. */
void  rf_full(rf_t *f, int32_t r);

/* Moves the edge to radius r, touching only what changes. Returns how many
 * rectangles it left in rects (0 = nothing changed). */
int   rf_step(rf_t *f, int32_t r, rf_rect_t *rects);

/* A zeroed block from PSRAM on the board, whatever its size: plain malloc
 * sends anything under 1 KB to the scarce internal RAM. free() releases it. */
void *rf_ps_calloc(size_t n);

/* What the last call wrote, for the measurements. */
uint32_t rf_last_pixels(const rf_t *f);  /* area of the rectangles      */
int32_t  rf_radius(const rf_t *f);
