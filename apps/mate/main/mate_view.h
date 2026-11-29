/*
 * MATE EN DOS - the board on the screen.
 *
 * One RGB565 buffer of 352 x 352 (44 px a square) is the canvas LVGL
 * shows. A square is repainted whole when something on it changes: its
 * colour, the marks (the last move, the lifted piece, where it may go, the
 * hint, a wrong move, the king in check), the coordinates on the edge, its
 * piece. A piece that slides is drawn over the squares it crosses, which
 * are repainted every frame it moves; the one it lands on is hidden until
 * it arrives.
 *
 * The pieces are painted once, when the app opens, from signed distance
 * fields: each is the union of a few circles, boxes and polygons in a unit
 * square, with its outline and a couple of inner lines (mate_view.c,
 * PIECES). No art on the card, and the same code would draw them at any
 * size.
 */
#pragma once

#include "lvgl.h"
#include "mate_chess.h"

#include <stdbool.h>
#include <stdint.h>

#define MATE_CELL   44
#define MATE_BW     (8 * MATE_CELL)
#define MATE_SPR    42          /* a piece's sprite: 1 px of square around it */

typedef struct {
    uint8_t      *data;         /* RGB565 then A8, as LV_COLOR_FORMAT_RGB565A8 */
    int           w, h;
    lv_image_dsc_t dsc;
} mate_spr_t;

typedef struct {
    bool     active;
    uint8_t  piece, from, to;
    uint32_t t0;
    uint16_t dur;
    int      lx, ly;            /* where it was drawn last frame, -1 never */
} mate_anim_t;

enum { MATE_MARK_NONE = 0, MATE_MARK_DOT, MATE_MARK_RING };

typedef struct {
    uint16_t   *fb;
    mate_spr_t  spr[2][7];      /* [black][type] */
    bool        ready;

    mate_pos_t  pos;            /* what is shown */
    bool        flip;           /* black at the bottom */
    int8_t      last_from, last_to;
    int8_t      sel;
    int8_t      hint_from, hint_to;
    int8_t      bad_from, bad_to;
    int8_t      check;          /* the king in check, -1 none */
    uint8_t     target[64];     /* MATE_MARK_* */
    uint8_t     hidden[64];
    mate_anim_t anim[2];
    uint8_t     dirty[64];
    lv_obj_t   *canvas;
} mate_view_t;

void *mate_alloc(size_t n);
void  mate_free(void *p);

bool mate_view_init(mate_view_t *v);
void mate_view_free(mate_view_t *v);
/* a piece by itself (for the promotion chooser and the menu) */
const lv_image_dsc_t *mate_view_piece(const mate_view_t *v, uint8_t piece);
/* shows p with no marks */
void mate_view_set(mate_view_t *v, const mate_pos_t *p);
void mate_view_clear_marks(mate_view_t *v);
/* the marks of a lifted piece: where it may go in p */
void mate_view_select(mate_view_t *v, int sq, const mate_move_t *legal, int n);
/* plays m from what is shown (after = the position it leaves), sliding the
 * piece (and the rook of a castling) for dur ms */
void mate_view_move(mate_view_t *v, mate_move_t m, const mate_pos_t *after, uint32_t now, int dur);
bool mate_view_busy(const mate_view_t *v);
void mate_view_dirty_all(mate_view_t *v);
void mate_view_mark(mate_view_t *v, int sq);       /* that square changed */
/* the frame: moves what slides, repaints what changed, invalidates it */
void mate_view_frame(mate_view_t *v, uint32_t now);
/* the square under a point of the canvas, -1 none */
int  mate_view_hit(const mate_view_t *v, int x, int y);
