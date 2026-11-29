/*
 * CAUCE - the rules, with neither LVGL nor the HAL (tools/cc_harness.c
 * builds them with plain cc).
 *
 * A square board of N x N cells (4 or 5). Every cell but one holds a piece;
 * the empty one is the hole. A piece carries a stretch of channel: straight,
 * a quarter bend, a crossing, or none at all. Most pieces are wooden and
 * slide into the hole when they are next to it; the rest are screwed down:
 * the entry (the ball waits in its well), the exit (the hole the ball drops
 * into), stone blocks with no channel and metal pieces with one.
 *
 * Pieces never turn. The level is solved when the channel runs unbroken from
 * the entry's opening to the exit's: then the ball rolls.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CC_MAX_N     5
#define CC_MAX_CELLS (CC_MAX_N * CC_MAX_N)
#define CC_MAX_STEPS (2 * CC_MAX_CELLS)

/* Sides, clockwise from the top. The opposite side is d ^ 2. */
enum { CC_N = 0, CC_E = 1, CC_S = 2, CC_W = 3 };

/* What a cell carries. The four bends are named by the sides they join. */
typedef enum {
    CC_HOLE = 0,
    CC_BLANK,       /* no channel                                  */
    CC_H,           /* west - east                                 */
    CC_V,           /* north - south                               */
    CC_NE,
    CC_ES,
    CC_SW,
    CC_WN,
    CC_CROSS,       /* both straights; the ball goes straight on   */
    CC_NKINDS
} cc_kind_t;

/* What it is made of. Only wood moves. */
typedef enum {
    CC_WOOD = 0,
    CC_START,       /* entry: the well and an opening on side dir  */
    CC_EXIT,        /* exit: the drop and an opening on side dir   */
    CC_STONE,       /* a block, no channel                         */
    CC_METAL,       /* screwed down, with a channel of its kind    */
} cc_mat_t;

typedef struct {
    uint8_t n;                      /* 4 or 5                          */
    uint8_t kind[CC_MAX_CELLS];     /* cc_kind_t                       */
    uint8_t mat[CC_MAX_CELLS];      /* cc_mat_t                        */
    uint8_t dir[CC_MAX_CELLS];      /* the opening of START and EXIT   */
    int8_t  hole;                   /* the empty cell                  */
    int8_t  start, exit;
} cc_board_t;

/* One cell of the ball's way: where it comes in and where it leaves (-1 at
 * the well and at the drop). */
typedef struct {
    int8_t cell;
    int8_t in;
    int8_t out;
} cc_step_t;

/* The sides a cell's channel opens on, as bits 1 << side. */
uint8_t cc_mask(const cc_board_t *b, int cell);

/* A level's map: rows of N characters separated by '/', one character a
 * cell (the legend is in cc_game.c). Returns false on a malformed map. */
bool cc_parse(const char *map, cc_board_t *b);

/* The cell next to 'cell' on side d, or -1 off the board. */
int  cc_neighbour(const cc_board_t *b, int cell, int d);

/* Whether the piece on 'cell' can slide into the hole, and the side of the
 * piece the hole is on (the way it would move). */
bool cc_can_slide(const cc_board_t *b, int cell, int *dir);

/* Slides the piece on 'cell' into the hole. */
bool cc_slide(cc_board_t *b, int cell);

/* A move written as the way a piece slides: 'U', 'R', 'D', 'L'. The piece
 * is the one on the far side of the hole from that way. */
bool cc_slide_dir(cc_board_t *b, char way);
char cc_way_of(int dir);

/* Follows the channel from the entry. Returns the number of steps written
 * (entry and exit included) when it reaches the exit, or 0 when it does not;
 * 'steps' may be NULL. */
int  cc_trace(const cc_board_t *b, cc_step_t *steps);

/* Stars for a number of moves against the least. */
int  cc_stars(int moves, int min);

#ifdef __cplusplus
}
#endif
