/*
 * MILA KART - words and numbers inside the frame (Explorador's).
 *
 * The frame is small and the panel shows it two or three times larger, so the words are drawn into it at its own size. LVGL
 * renders each word once, in the language of the moment, into an alpha
 * mask (ktt_build, LVGL's thread); the worker draws the masks with a dark
 * edge (ktt_draw). Numbers are drawn glyph by glyph from masks of
 * "0123456789:.,/+-" made the same way.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

enum { KTT_S = 0, KTT_M, KTT_L, KTT_SIZES };

/* the words */
enum {
    KTT_W_LAP = 0, KTT_W_GO, KTT_W_LAST, KTT_W_END, KTT_W_TIED, KTT_W_WATER, KTT_W_PIT, KTT_W_YUCK, KTT_W_SAVED,
    KTT_W_RECORD, KTT_W_BOARD, KTT_W_BEST,
    KTT_W_SLIDE, KTT_W_THROW, KTT_W_BRAKE, KTT_W_STEER,
    KTT_WORDS
};

#define KTT_DIGITS "0123456789:.,/+-"
#define KTT_NDIG   16

typedef struct {
    uint8_t *a;                 /* the word's cover, 0..32, w x h */
    uint8_t *e;                 /* its dark edge, 0..32, (w + 2) x (h + 2) from (-1, -1) */
    int16_t  w, h;
} ktt_mask_t;

typedef struct {
    ktt_mask_t word[KTT_SIZES][KTT_WORDS];
    ktt_mask_t dig[KTT_SIZES][KTT_NDIG];
    bool      ok;
} ktt_set_t;

/* LVGL's thread: every word, in the present language */
bool ktt_build(ktt_set_t *t);
void ktt_free(ktt_set_t *t);

enum { KTT_LEFT = 0, KTT_CENTER, KTT_RIGHT };

/* A mask at (x, y) (its top; x as align says), colour 565, with a dark
 * edge, on rows Y0..Y1-1 only (each core draws its band); returns its width */
int ktt_draw(uint16_t *out, int W, int Y0, int Y1, const ktt_mask_t *m, int x, int y, uint16_t col, int align);
/* A number or a time ("1:23.4", "120"): only KTT_DIGITS */
int ktt_num(uint16_t *out, int W, int Y0, int Y1, const ktt_set_t *t, int size, const char *s, int x, int y, uint16_t col,
           int align);
int ktt_num_w(const ktt_set_t *t, int size, const char *s);
