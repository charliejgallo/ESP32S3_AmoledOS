/*
 * AmoledOS - Adiviná quién soy: the screen the others read.
 *
 * While the word is up, the whole screen is one RGB565 canvas, drawn in a
 * "logical" buffer upright for the readers and copied onto the screen turned
 * by quarter turns, so the word reads right however the watch is held to the
 * forehead. The word itself is far larger than the biggest font (48 px): it
 * is drawn once at 48 px into a mask, thickened (the font is a Medium, the
 * game wants bold) and scaled up with a filter to fill the screen.
 *
 * Every buffer is malloc'd, so PSRAM on the watch: the screen (330 KB), the
 * logical copy (330 KB) and the mask (~0.6 MB).
 */
#pragma once

#include "lvgl.h"

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    lv_obj_t *scr;            /* the canvas on the screen */
    lv_obj_t *lg;             /* hidden: LVGL draws text into the logical buffer through it */
    lv_obj_t *mk;             /* hidden: the word at 48 px */
    uint16_t *scr_buf, *lg_buf, *mk_buf;
    uint8_t  *a8;             /* the mask as alpha, thickened */
    int       lw, lh;         /* the logical size: 368x448, or 448x368 on its side */
    int       quarter;
    bool      ok;
} ad_draw_t;

bool ad_draw_init(ad_draw_t *d, lv_obj_t *parent);
void ad_draw_free(ad_draw_t *d);
void ad_draw_show(ad_draw_t *d, bool on);

/* a frame: begin with the turn, draw in logical coordinates, end copies it */
void ad_draw_begin(ad_draw_t *d, int quarter, lv_color_t bg);
void ad_draw_end(ad_draw_t *d);

void ad_draw_rect(ad_draw_t *d, int x, int y, int w, int h, int radius, lv_color_t c, lv_opa_t opa);
/* text of a system font, in a box of width w, aligned left/centre/right */
void ad_draw_text(ad_draw_t *d, const char *s, const lv_font_t *f, lv_color_t c,
                  int x, int y, int w, lv_text_align_t align);
/* The word, as large as it fits in the box (up to max_scale times 48 px),
 * broken into up to four lines at spaces and '~' (a '-' where it breaks
 * there), centred. Returns the height of a capital as drawn, in px. */
int  ad_draw_word(ad_draw_t *d, const char *upper, const lv_font_t *f48,
                  int x, int y, int w, int h, lv_color_t c, float max_scale);
