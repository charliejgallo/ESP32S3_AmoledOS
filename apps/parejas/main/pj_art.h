/*
 * PAREJAS - the themes: sixteen pictures and a back each, painted in code
 * with the shapes of pj_draw.h, and the table they lie on.
 *
 * A picture is described in units of a square box (-0.5 .. 0.5) that the
 * card centres and sizes, so one description serves the 100 px cards of
 * the 4x3 board and the 50 px ones of the 6x5. Pictures are bold on
 * purpose: at 50 px a detail of two pixels is noise, so what tells two
 * cards apart is the silhouette and the colour.
 */
#pragma once

#include "pj_draw.h"

#define PJ_THEMES   3

enum { PJ_TH_SHAPES = 0, PJ_TH_FOOD, PJ_TH_ANIMALS };

/* The theme's name, untranslated (an N_() key) */
const char *pj_theme_name(int theme);

/* A whole card into a canvas of exactly its size: the face of picture
 * 'pic' (0..15), or the back when pic < 0. */
void pj_art_card(pj_cv_t *c, int theme, int pic);

/* The table: the whole screen into an RGB565 image, with a soft shadow
 * under each of the n cards (x, y of their top left; all cw x ch). */
void pj_art_table(pj_img_t *im, int theme, const int16_t *xy, int n, int cw, int ch);

/* A five-pointed star, gold or grey, filling the canvas */
void pj_art_star(pj_cv_t *c, bool lit);
