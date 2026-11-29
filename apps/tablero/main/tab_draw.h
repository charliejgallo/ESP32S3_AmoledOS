/*
 * TABLERO - the painter: sprites, boards and the blends that put them
 * together, with no knowledge of the games' state.
 *
 * Everything on the board is painted into one RGB565 buffer (tab_fb_t),
 * which LVGL shows as a canvas. A sprite is RGB565A8, the layout LVGL
 * also takes as an image: the colour plane (w*h*2 bytes) and then the
 * alpha plane (w*h), so the same buffer serves the board's compositor and
 * the HUD's lv_image. Sprites and boards are painted once (per app or per
 * game) with floats and supersampling; per frame only copies and blends.
 *
 * Every buffer comes from PSRAM.
 */
#pragma once

#include "lvgl.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    int16_t x0, y0, x1, y1;         /* x1, y1 exclusive */
} tab_rect_t;

typedef struct {
    uint16_t *px;
    int       w, h;
} tab_fb_t;

typedef struct {
    int            w, h;
    uint8_t       *data;            /* w*h*2 colour, then w*h alpha */
    lv_image_dsc_t dsc;
} tab_spr_t;

/* the looks of a piece */
enum {
    TB_LOOK_DISC = 0,               /* a plain disc with its shine (reversi) */
    TB_LOOK_C4,                     /* a disc seen face on, a ring pressed in */
    TB_LOOK_MAN,                    /* a draughtsman: grooved rings          */
    TB_LOOK_KING,                   /* a draughtsman with a crown            */
};

void *tab_alloc(size_t n);           /* PSRAM on the watch */
void  tab_free(void *p);

bool tab_spr_alloc(tab_spr_t *s, int w, int h);
void tab_spr_free(tab_spr_t *s);
static inline uint16_t *tab_spr_px(const tab_spr_t *s) { return (uint16_t *)s->data; }
static inline uint8_t  *tab_spr_a(const tab_spr_t *s)  { return s->data + (size_t)s->w * s->h * 2; }

/* A piece of diameter d, its shadow included: the sprite is d + 2 * margin
 * square (tab_piece_margin()), the piece centred. */
int  tab_piece_margin(int d);
bool tab_paint_piece(tab_spr_t *s, int d, int look, uint32_t base, uint32_t rim);

/* the RGB565 of 0xRRGGBB */
uint16_t tab_565(uint32_t rgb);

/* rectangles */
tab_rect_t tab_rect(int x, int y, int w, int h);
bool      tab_rect_clip(tab_rect_t *r, const tab_rect_t *by);       /* false if empty */
tab_rect_t tab_rect_union(const tab_rect_t *a, const tab_rect_t *b);
bool      tab_rect_empty(const tab_rect_t *r);

/* blends into fb, clipped to clip */
void tab_copy(tab_fb_t *fb, const uint16_t *src, const tab_rect_t *clip);
void tab_blit(tab_fb_t *fb, const tab_rect_t *clip, const tab_spr_t *s, int x, int y, int opa);
/* scaled around its centre, which lands at (cx, cy) */
void tab_blit_scaled(tab_fb_t *fb, const tab_rect_t *clip, const tab_spr_t *s, int cx, int cy, float sx, float sy,
                    int opa);
void tab_blit_565a8(tab_fb_t *fb, const tab_rect_t *clip, const tab_spr_t *s, int x, int y);
void tab_fill(tab_fb_t *fb, const tab_rect_t *clip, const tab_rect_t *r, uint32_t rgb, int opa);
void tab_dot(tab_fb_t *fb, const tab_rect_t *clip, float cx, float cy, float r, uint32_t rgb, int opa);
void tab_ring(tab_fb_t *fb, const tab_rect_t *clip, float cx, float cy, float r, float width, uint32_t rgb, int opa);

/* Boards, painted whole into an RGB565 buffer of w x h:
 *   reversi: the felt and its lines, cells of 'cell' from (ox, oy)
 *   draughts: the squares of wood
 *   four in a row: what is behind the frame; the frame is its own sprite */
void tab_paint_felt(uint16_t *px, int w, int h, int ox, int oy, int cell);
void tab_paint_wood(uint16_t *px, int w, int h, int ox, int oy, int cell, bool flip);
void tab_paint_c4_back(uint16_t *px, int w, int h);
/* the frame over 7 x 6 cells from (ox, oy) with a border of 'border',
 * as a sprite of the whole w x h board (holes transparent) */
bool tab_paint_c4_frame(tab_spr_t *s, int w, int h, int ox, int oy, int cell, int border);
