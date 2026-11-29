/*
 * SOLITARIO - the art, drawn in code
 *
 * Nothing here knows about LVGL or the HAL: it paints into ARGB8888 buffers
 * (0xAARRGGBB, straight alpha), so tools/sl_harness.c lays the deck out on a
 * sheet with plain cc. The app turns each card into RGB565 + an alpha plane
 * (LVGL's RGB565A8), which it both stamps onto the table and shows as an
 * image while the card flies.
 *
 * The cards are drawn for this screen, one size per game: a column of eight
 * (FreeCell) or a row of ten (TriPeaks) has to fit 368 px. What a fanned or
 * covered card shows is a strip at its top, so the rank and the suit are
 * both there, large, side by side; the body has one big pip, or the court's
 * letter in a frame.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define SL_PAD      3           /* room around a card: its shadow, a ring  */

#define SL_SCREEN_W 368
#define SL_SCREEN_H 448

typedef struct {
    uint32_t *px;
    int       w, h;
} sl_img_t;

typedef struct {
    int16_t w, h;
} sl_size_t;

/* what sl_card_draw() can draw: 0..51 a card (suit * 13 + rank), then */
enum {
    SL_FACE_BACK = 52,
    SL_FACE_HINT,               /* a ring around a card: the hint          */
    SL_FACE_TARGET,             /* ... where a card being dragged may land */
    SL_NFACES
};

/* the empty places printed on the felt */
enum {
    SL_MARK_PLAIN = 0,
    SL_MARK_FOUND,              /* a foundation: an A                      */
    SL_MARK_CELL,               /* a free cell                             */
    SL_MARK_STOCK,              /* an empty stock that can be turned again */
};

/* The card's size in each game (sl_game.h's modes). */
sl_size_t sl_card_size(int mode);

/* A card in an image of (w + 2 SL_PAD) x (h + 2 SL_PAD), shadow included. */
void sl_card_draw(sl_img_t *img, sl_size_t z, int face);

/* The felt, opaque, full screen; the marks go on it before it is kept. */
void sl_felt_draw(sl_img_t *img);
void sl_mark_draw(sl_img_t *img, int x, int y, sl_size_t z, int kind);

void sl_img_clear(sl_img_t *img);

/* ARGB8888 -> RGB565 with an ordered dither (the felt's gradient). */
void sl_to_rgb565(const sl_img_t *src, uint16_t *dst);
/* ARGB8888 -> RGB565A8: the colour plane, then the alpha plane. */
void sl_to_rgb565a8(const sl_img_t *src, uint8_t *dst);

/* The suit masks are made the first time a size is asked for; this frees
 * them (after a deck is drawn). */
void sl_art_free(void);
static inline bool sl_art_init(void) { return true; }
