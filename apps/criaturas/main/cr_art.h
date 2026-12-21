/*
 * Criaturas - the art: 3D renders from Blender (tools/blender), packed in
 * criaturas.pak (cr_pak.h), painted here into RGB565A8 images.
 *
 * A creature's frame keeps, per pixel, the shading on grey (`light`) and
 * the region (`id`: body, wings, accent, glow, belly, pupil, catchlight,
 * shell); it is coloured palette[element][id] * light / 196. A rare
 * creature is one species' frames with another element's palette.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

#define CR_SPECIES 10
#define CR_STAGES  4         /* cría, joven, adulta, ascendida */
#define CR_FRAMES  4         /* the idle loop */

/* An image the app paints itself. alpha: RGB565A8, otherwise RGB565. */
typedef struct {
    lv_image_dsc_t dsc;
    uint8_t       *buf;
    int            w, h;
    bool           alpha;
} cr_img_t;

/* A picture with its anchor: the ground point between the feet goes at
 * (x, y) when the image's top-left is at (x - ax, y - ay). */
typedef struct {
    cr_img_t img;
    int      ax, ay;
} cr_pic_t;

#define CR_PAINT_BLINK    1u   /* the eyes shut */
#define CR_PAINT_DARK     2u   /* only the silhouette, in `shade` */
#define CR_PAINT_MIRROR   4u   /* facing the other way */
#define CR_PAINT_NOSHADOW 8u   /* without its shadow on the ground */

enum { CR_SIZE_S = 0, CR_SIZE_M, CR_SIZE_L };

bool cr_art_init(void);        /* opens the pack; false if it is not on the card */
void cr_art_done(void);
bool cr_art_ok(void);
/* where nest i (0..5) lands on the island picture */
void cr_art_nest(int i, int *x, int *y);

bool cr_img_alloc(cr_img_t *im, int w, int h, bool alpha);
void cr_img_free(cr_img_t *im);

/* large: the creature's page (twice the nests' size) */
bool cr_pic_beast(cr_pic_t *p, int body, int elem, int stage, int frame, bool large,
                  unsigned flags);
bool cr_pic_thumb(cr_pic_t *p, int body, int elem, unsigned flags, uint16_t shade);
bool cr_pic_egg(cr_pic_t *p, int elem, int size, unsigned flags, uint16_t shade);
bool cr_pic_ess(cr_pic_t *p, int size);
bool cr_pic_ess_ex(cr_pic_t *p, int size, unsigned flags, uint16_t shade);
/* a frame's box: its anchor and size, without painting it */
bool cr_beast_box(int body, int stage, int frame, bool large, int *ax, int *ay, int *w, int *h);
/* paint a frame into an image, its anchor at (x, y) (mirrored: about x) */
void cr_paint_beast(cr_img_t *im, int x, int y, int body, int elem, int stage, int frame,
                    bool large, unsigned flags);
bool cr_pic_island(cr_pic_t *p);
void cr_pic_free(cr_pic_t *p);

/* paint an adult's thumbnail into an image, its anchor at (x, y) */
void cr_paint_thumb(cr_img_t *im, int x, int y, int body, int elem, unsigned flags,
                    uint16_t shade);

uint16_t cr_rgb565(uint32_t rgb);
/* an element's colour (0 body, 1 second, 2 accent, 3 glow) at pct percent */
uint32_t cr_elem_tint(int elem, int slot, int pct);
