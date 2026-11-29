/*
 * TABLERO - the three games' rules and the machine's play, with no LVGL.
 *
 * Four in a row (7 x 6), reversi (8 x 8) and draughts (8 x 8, ours: the
 * flying king, taking compulsory and the most). The rules and the engines
 * come from P4OS's "mesa" (apps/mesa/main/g_cuatro.c, g_reversi.c and
 * g_damas.c), cut down to what this app needs: no ids for a 3D view, no
 * options, no trays. The screen works out what moved by comparing the
 * board before and after a move (tab_piece()).
 *
 * A game is a plain block with no pointers (tab_state_t): it is copied with
 * memcpy to think on a copy, and both watches of a game of two hold the
 * same bytes move after move, which tab_hash() checks. Everything is
 * deterministic from tab_init() and the moves applied.
 *
 * A move is what a finger does: the cells it touches in order (one for a
 * disc, from and each landing for a draughts piece). n == 0 is a pass,
 * which only reversi has. Cells are row * cols + col, row 0 at the bottom
 * (four in a row's floor, the first player's side in draughts).
 *
 * Side 0 moves first: red in four in a row, black in reversi, white in
 * draughts.
 *
 * tab_ai() runs on the app's worker, on a copy of the state. It polls
 * ai->poll() every few hundred nodes, which tells it to stop (the app
 * wants it back, or its time is up) and gives the worker a chance to
 * sleep a millisecond. Its scratch memory (the transposition table, the
 * plies' move lists) is a block the caller hands it (tab_ai_scratch_size()),
 * from PSRAM, so the worker's stack stays small.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { TB_C4 = 0, TB_RV, TB_DM, TB_GAMES };

#define TB_LEVELS     5
#define TB_MAX_STEPS  12
#define TB_MAX_MOVES  96
#define TB_MAX_CELLS  64

/* what tab_piece() says stands on a cell */
enum {
    TB_EMPTY = 0,
    TB_P0,          /* side 0's piece: red, black, a white man */
    TB_P1,          /* side 1's: yellow, white, a black man   */
    TB_K0,          /* draughts: side 0's king                */
    TB_K1,          /* draughts: side 1's king                */
};

/* what tab_apply() says happened */
enum {
    TB_EV_MOVE    = 1u << 0,
    TB_EV_CAPTURE = 1u << 1,
    TB_EV_PROMOTE = 1u << 2,
    TB_EV_FLIP    = 1u << 3,
    TB_EV_PASS    = 1u << 4,
    TB_EV_END     = 1u << 5,
};

typedef struct {
    uint8_t n;                      /* steps; 0 is a pass */
    uint8_t step[TB_MAX_STEPS];
} tab_move_t;

/* ---- the games' own states ---- */

#define C4W 7
#define C4H 6

typedef struct {
    uint64_t pos, mask;             /* the side to move's discs; all discs */
    uint8_t  height[C4W];
    uint8_t  owner[C4W * C4H];      /* 0 none, 1 red, 2 yellow */
    uint8_t  moves;
    uint8_t  side;
    int8_t   result;
    uint8_t  win[4];                /* the four that won */
    uint8_t  pad[2];
} tab_c4_t;

typedef struct {
    uint8_t b[64];                  /* 0 empty, 1 black, 2 white */
    uint8_t side;                   /* 0 black, 1 white */
    int8_t  result;
    uint8_t pad[2];
} tab_rv_t;

typedef struct {
    uint8_t b[64];                  /* E, WM, WK, BM, BK */
    uint8_t side;                   /* 0 white, 1 black */
    uint8_t quiet;                  /* plies of kings without a capture */
    int8_t  result;
    uint8_t why;
} tab_dm_t;

typedef struct {
    uint8_t  game;
    uint8_t  pad[3];
    uint16_t ply;                   /* moves applied, passes included */
    uint16_t pad2;
    union {
        tab_c4_t c4;
        tab_rv_t rv;
        tab_dm_t dm;
    } u;
} tab_state_t;

/* ---- the machine's play ---- */

typedef struct tab_ai {
    /* polled every few hundred nodes: true = stop now */
    bool      (*poll)(struct tab_ai *ai);
    void       *user;
    void       *scratch;            /* tab_ai_scratch_size() bytes */
    uint32_t    seed;               /* for the noise of the low levels */
    uint32_t    nodes;              /* what it looked at, for the log */
    int         depth;              /* how deep it got */
    uint32_t    budget_ms;          /* the level's time, for the caller's clock */
} tab_ai_t;

/* ---- the contract ---- */

int         tab_cols(int game);
int         tab_rows(int game);
const char *tab_game_name(int game);          /* a Spanish key */

void tab_init(tab_state_t *st, int game);
/* whose turn: 0 or 1, or -1 once it is over */
int  tab_turn(const tab_state_t *st);
/* -1 still on, -2 a draw, else the winner; why (a Spanish key) in *why */
int  tab_result(const tab_state_t *st, const char **why);
int  tab_moves(const tab_state_t *st, tab_move_t *out, int max);
bool tab_legal(const tab_state_t *st, const tab_move_t *m);
uint32_t tab_apply(tab_state_t *st, const tab_move_t *m);
int  tab_piece(const tab_state_t *st, int cell);
/* a side's count for the screen: discs on the board (reversi), pieces
 * (draughts), discs still in hand (four in a row) */
int  tab_count(const tab_state_t *st, int side);
/* the four that won, four in a row only; false otherwise */
bool tab_win_cells(const tab_state_t *st, uint8_t out[4]);
/* for draughts: true when the side to move must take */
bool tab_must_take(const tab_state_t *st);
uint32_t tab_hash(const tab_state_t *st);
bool tab_same_move(const tab_move_t *a, const tab_move_t *b);

size_t tab_ai_scratch_size(void);
/* the level's time budget (ms) and search depth, for the menu and the log */
uint32_t tab_ai_budget(int game, int level);
int      tab_ai_depth(int game, int level);
/* level 1..TB_LEVELS; false only if there is no move */
bool tab_ai_move(const tab_state_t *st, int level, tab_ai_t *ai, tab_move_t *out);

/* the games themselves (tab_c4.c, tab_rv.c, tab_dm.c) */
void     tab_c4_init(tab_c4_t *g);
int      tab_c4_moves(const tab_c4_t *g, tab_move_t *out, int max);
uint32_t tab_c4_apply(tab_c4_t *g, const tab_move_t *m);
bool     tab_c4_ai(const tab_c4_t *g, int level, tab_ai_t *ai, tab_move_t *out);
uint32_t tab_c4_budget(int level);
int      tab_c4_depth(int level);

void     tab_rv_init(tab_rv_t *g);
int      tab_rv_moves(const tab_rv_t *g, tab_move_t *out, int max);
uint32_t tab_rv_apply(tab_rv_t *g, const tab_move_t *m);
bool     tab_rv_ai(const tab_rv_t *g, int level, tab_ai_t *ai, tab_move_t *out);
int      tab_rv_flips(const uint8_t *b, int sq, int me, uint8_t *out);
uint32_t tab_rv_budget(int level);
int      tab_rv_depth(int level);

void     tab_dm_init(tab_dm_t *g);
int      tab_dm_moves(const tab_dm_t *g, tab_move_t *out, int max);
uint32_t tab_dm_apply(tab_dm_t *g, const tab_move_t *m);
bool     tab_dm_ai(const tab_dm_t *g, int level, tab_ai_t *ai, tab_move_t *out);
bool     tab_dm_must_take(const tab_dm_t *g);
uint32_t tab_dm_budget(int level);
int      tab_dm_depth(int level);

/* the scratch block's parts */
#define TB_C4_TT_N   (1u << 15)
size_t tab_c4_scratch(void);
size_t tab_rv_scratch(void);
size_t tab_dm_scratch(void);

uint32_t tab_xr(uint32_t *s);

#ifdef __cplusplus
}
#endif
