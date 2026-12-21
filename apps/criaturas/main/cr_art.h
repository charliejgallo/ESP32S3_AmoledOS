/*
 * Criaturas - the art: palette maps from tools/gen_art.py, painted into
 * RGB565A8 images at the size they were drawn (never scaled up).
 *
 * A map pixel is one byte: bits 0-4 an index into a 32-entry palette (0
 * transparent, 1..24 the four slots' ramps, 25..28 their outlines, 29..31
 * the eyes) and bits 5-7 its alpha, 0..7, for the anti-aliased edge. Any body
 * can be painted with any element's palette, which is what a rare creature
 * is. The maps are run-length coded: (count, byte) pairs.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

#define CR_SPECIES 10
#define CR_PAL_N   32

typedef struct {
    uint16_t w, h;
    uint32_t off;          /* into CR_RLE */
} cr_map_t;

extern const uint8_t  CR_RLE[];
extern const cr_map_t CR_MAPS[];
extern const uint16_t CR_PAL[CR_SPECIES][CR_PAL_N];
extern const uint32_t CR_PAL_RGB[CR_SPECIES][4];   /* body, second, accent, glow */

/* The two sizes a creature is drawn at. */
enum {
    CR_SZ_S = 0,           /* nests and games: adult 64, young 48 */
    CR_SZ_L,               /* its page, duels, cards: adult 128, young 96 */
};
/* Eggs: 20 x 24, 40 x 48, 80 x 96. Essence: 28, 42, 70. */
enum { CR_EGG_1 = 0, CR_EGG_2, CR_EGG_4 };
enum { CR_ESS_28 = 0, CR_ESS_42, CR_ESS_70 };

/* An image the app paints itself. alpha: RGB565A8, otherwise RGB565. */
typedef struct {
    lv_image_dsc_t dsc;
    uint8_t       *buf;
    int            w, h;
    bool           alpha;
} cr_img_t;

/* How a creature looks in one frame. */
enum {
    CR_LOOK_IDLE = 0,
    CR_LOOK_ACTION,      /* wings up, tail swished... */
    CR_LOOK_BLINK,       /* idle with the eyes shut  */
    CR_LOOK_N
};

#define CR_PAINT_BLINK  1u   /* the eyes shut */
#define CR_PAINT_DARK   2u   /* only the silhouette, in `shade` */
#define CR_PAINT_MIRROR 4u   /* facing left */

bool cr_img_alloc(cr_img_t *im, int w, int h, bool alpha);
void cr_img_free(cr_img_t *im);

int  cr_beast_px(bool adult, int sz);
int  cr_egg_w(int which);
int  cr_egg_h(int which);
int  cr_ess_w(int which);

/* Paint into an image at (x, y). Into an RGB565A8 image the pixels are
 * written with their alpha; into an opaque one they are blended. */
void cr_paint_beast(cr_img_t *im, int x, int y, int sz, int body, int elem, bool adult,
                    int look, bool mirror);
void cr_paint_egg(cr_img_t *im, int x, int y, int which, int elem, unsigned flags,
                  uint16_t shade);
void cr_paint_ess(cr_img_t *im, int x, int y, int which, int elem, unsigned flags,
                  uint16_t shade);
/* An adult at half the small size, 32 x 32, averaged: the bestiary. */
void cr_paint_beast_half(cr_img_t *im, int x, int y, int body, int elem, unsigned flags,
                         uint16_t shade);

uint16_t cr_rgb565(uint32_t rgb);
/* An element's colour darkened to `pct` percent: backgrounds of nests. */
uint32_t cr_elem_tint(int elem, int slot, int pct);
