/*
 * PAREJAS - a small painter and the card's flip.
 *
 * The cards are painted in code when a game starts: there is no image file.
 * A shape is filled by measuring, for each pixel of its box, the signed
 * distance to its edge; the pixel of transition is the anti-aliasing and a
 * wider band is a soft shadow. The canvas is RGBA (straight alpha, 4 bytes
 * a pixel, PSRAM) and a finished one becomes an RGB565A8 image: colour and
 * alpha in two planes, which is what LVGL blends onto the 16-bit screen
 * without converting anything.
 *
 * The flip (pj_warp) is done by hand, column by column, into a "slot" image
 * a little bigger than the card: the card turns around its vertical axis in
 * perspective and lifts a little at the half turn. A card is 50 to 80 px
 * wide, so a frame of it is a few thousand pixels copied: no LVGL transform,
 * no layer.
 */
#pragma once

#include "lvgl.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t *px;            /* RGBA, 4 bytes a pixel, straight alpha */
    int      w, h;
    uint32_t c1, c2;        /* the brush: a colour, or a vertical gradient */
    float    gy0, gy1;
    bool     grad;
    float    opa;           /* 0..1 */
    bool     inside;        /* paint only over what is there (keeps alpha) */
} pj_cv_t;

/* malloc from PSRAM on the watch (plain malloc in the simulator) */
void *pj_alloc(size_t n);

bool pj_cv_init(pj_cv_t *c, int w, int h);
void pj_cv_free(pj_cv_t *c);
void pj_cv_clear(pj_cv_t *c);

void pj_col(pj_cv_t *c, uint32_t rgb);
void pj_grad(pj_cv_t *c, uint32_t top, uint32_t bottom, float y0, float y1);
void pj_opa(pj_cv_t *c, float opa);

/* Shapes, in pixels (floats). Angles in degrees, clockwise from three
 * o'clock (the screen's y grows downwards). */
void pj_circle(pj_cv_t *c, float cx, float cy, float r);
void pj_ring(pj_cv_t *c, float cx, float cy, float r, float width);
void pj_ellipse(pj_cv_t *c, float cx, float cy, float rx, float ry, float rot);
void pj_rrect(pj_cv_t *c, float cx, float cy, float w, float h, float r, float rot);
void pj_rrect_line(pj_cv_t *c, float cx, float cy, float w, float h, float r, float width);
void pj_line(pj_cv_t *c, float x1, float y1, float x2, float y2, float width);
void pj_arc(pj_cv_t *c, float cx, float cy, float r, float width, float a0, float a1);
void pj_poly(pj_cv_t *c, const float *xy, int n);
void pj_tri(pj_cv_t *c, float x1, float y1, float x2, float y2, float x3, float y3);
void pj_star(pj_cv_t *c, float cx, float cy, float ro, float ri, int points, float rot);
void pj_heart(pj_cv_t *c, float cx, float cy, float size);
/* a disc with another disc, offset (ox, oy), taken out of it */
void pj_crescent(pj_cv_t *c, float cx, float cy, float r, float ox, float oy, float r2);
/* a rounded rectangle whose edge fades over 'blur' px: shadows */
void pj_soft_rrect(pj_cv_t *c, float cx, float cy, float w, float h, float r, float blur);

/* ---- images ------------------------------------------------------------- */

typedef struct {
    lv_image_dsc_t dsc;
    uint8_t       *data;    /* w*h*2 of colour, then w*h of alpha */
    int            w, h;
} pj_img_t;

bool pj_img_alloc(pj_img_t *im, int w, int h);
void pj_img_free(pj_img_t *im);
void pj_img_from_cv(pj_img_t *im, const pj_cv_t *c);
void pj_img_touch(pj_img_t *im);        /* the pixels changed */

/* An opaque RGB565 image (the table behind everything) */
bool pj_img565_alloc(pj_img_t *im, int w, int h);

/* ---- the flip ----------------------------------------------------------- */

/* Draws into 'dst' the card 'a' (theta 0) / 'b' (theta pi) turned 'theta'
 * radians around its vertical axis, scaled by 'scale', centred in 'dst'.
 * 'a' and 'b' are the same size (the card). */
void pj_warp(pj_img_t *dst, const pj_img_t *a, const pj_img_t *b, float theta, float scale);
