/*
 * TABLERO - the board on the screen: what is shown, the marks, the
 * animations, and the compositor that repaints only what changed.
 *
 * One RGB565 buffer of 352 x 352 (fb) is the canvas LVGL shows; under it
 * the game's still background (bg: the felt, the wood, or the night behind
 * four in a row's frame), and for four in a row the frame as a sprite that
 * goes over the discs, so a falling disc passes behind it. A change marks
 * a rectangle dirty; each frame every dirty rectangle is rebuilt from bg
 * with everything that touches it, in order (marks under the pieces, the
 * pieces, the moving ones, the frame, marks over the pieces) and handed
 * to lv_obj_invalidate_area().
 *
 * The view holds the state it shows (the game after the last move) and
 * hides the cells an animation is busy with: the disc falling into its
 * place, the discs turning, the piece sliding to its square and the ones
 * it takes, which it keeps drawing until it has passed over them.
 */
#pragma once

#include "tab_draw.h"
#include "tab_game.h"

/* One bit a cell in a uint64_t. A 64-bit shift by a variable is a call
 * (__ashldi3) the firmware does not lend, so the bit is made in the half
 * it belongs to and only ever shifted by the constant 32. */
static inline uint64_t tab_bit(int c)
{
    return c < 32 ? (uint64_t)(1u << c) : (uint64_t)(1u << (c - 32)) << 32;
}

#define TB_BW      352
#define TB_BH      352
#define TB_ANIMS   40
#define TB_DIRTY   24

enum {
    TB_SND_LAND = 1,    /* a disc landed */
    TB_SND_FLIP,        /* a disc turned */
    TB_SND_STEP,        /* a piece set down */
    TB_SND_TAKE,        /* a piece taken off */
    TB_SND_CROWN,       /* a man crowned */
};

typedef struct {
    uint8_t   kind;
    uint8_t   cell;             /* the cell it hides while it runs */
    uint8_t   from, to;         /* pieces (TB_P0...) before and after */
    uint8_t   npath;
    uint8_t   path[TB_MAX_STEPS];
    bool      active, sounded;
    uint32_t  t0;               /* when it starts to move */
    uint16_t  dur;
    tab_rect_t last;             /* where it was drawn last frame */
} tab_anim_t;

typedef struct tab_view {
    int       game;
    int       cell, ox, oy, cols, rows, border;
    bool      flip;             /* turned half round (the black side at the bottom) */
    int       d, m, S;          /* a piece's diameter, its sprite's margin, the sprite's side */
    tab_fb_t   fb;
    uint16_t *bg;
    tab_spr_t  frame;            /* four in a row only */
    tab_spr_t  spr[5];           /* by TB_P0.. TB_K1 */
    bool      ready;

    tab_state_t st;              /* what is shown */
    uint8_t   hidden[TB_MAX_CELLS];

    /* the marks */
    uint8_t   last[TB_MAX_STEPS];
    int       nlast;
    uint64_t  hints;            /* reversi: where the side to move may place */
    uint32_t  hint_rgb;
    uint64_t  targets;          /* draughts: where the lifted piece may land next */
    uint64_t  movable;          /* draughts: the pieces that must take */
    int       sel;              /* draughts: the lifted piece, -1 none */
    uint64_t  path_done;        /* draughts: the landings already tapped */
    int       hover;            /* four in a row: the column above which a disc hangs, -1 none */
    int       hover_piece;
    bool      win;
    uint8_t   win_cells[4];
    uint32_t  win_t0;
    bool      dim_others;

    tab_anim_t anim[TB_ANIMS];
    tab_rect_t dirty[TB_DIRTY];
    int       ndirty;

    lv_obj_t *canvas;
    void    (*sound)(int what);
} tab_view_t;

bool tab_view_init(tab_view_t *v);
void tab_view_free(tab_view_t *v);
/* the background and the pieces for this game; flip turns the board */
bool tab_view_setup(tab_view_t *v, int game, bool flip);
void tab_view_show(tab_view_t *v, const tab_state_t *st);
void tab_view_animate(tab_view_t *v, const tab_state_t *before, const tab_state_t *after, const tab_move_t *m,
                     uint32_t now);
bool tab_view_busy(const tab_view_t *v);
/* development: repaints the whole board apart and compares it with what
 * the dirty rectangles left; the number of pixels that differ */
int  tab_view_check(tab_view_t *v, uint32_t now, int *first_x, int *first_y);
void tab_view_frame(tab_view_t *v, uint32_t now);
void tab_view_dirty_all(tab_view_t *v);
void tab_view_marks_changed(tab_view_t *v);
/* the cell under a point of the canvas, -1 for none; four in a row: the column */
int  tab_view_hit(const tab_view_t *v, int x, int y);
void tab_view_center(const tab_view_t *v, int cell, int *x, int *y);

/* the menu's picture of a game: w x h RGB565 */
void tab_view_thumb(int game, uint16_t *px, int w, int h);
/* a piece by itself, for the HUD */
bool tab_view_piece_sprite(tab_spr_t *s, int game, int piece, int d);
