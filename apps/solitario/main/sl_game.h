/*
 * SOLITARIO - the rules of the four games
 *
 * Ported from P4OS's solitario (so_game.c), cut down to the games that fit
 * a 368 px wide screen with cards you can read: TriPeaks, Golf, FreeCell and
 * Pyramid. Nothing here knows about LVGL or the HAL, so the bench
 * (tools/sl_harness.c) and the solver use exactly the code the app plays
 * with: a hint or a guaranteed deal is a list of moves this engine accepts.
 *
 * One model serves all four: a game is a set of piles (the stock, the waste,
 * foundations, tableau columns, free cells, and for Pyramid and TriPeaks the
 * single positions of the layout, each a pile of zero or one card that up to
 * two other positions may cover). A player's action is a sl_move_t; applying
 * it writes primitive operations (move n cards, turn one over) to a log,
 * which is what undo plays backwards and what the view animates.
 *
 * The shuffle and the deal are P4OS's to the bit, so a seed P4OS's bench
 * solved deals the same hand here (sl_seeds.c holds those seeds).
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define SL_MAXCARDS  52
#define SL_MAXPILES  32
#define SL_PILE_MAX  52

/* The games as the player picks them; each has its own statistics. */
typedef enum {
    SL_M_TRIPEAKS = 0,
    SL_M_GOLF,
    SL_M_FREECELL,
    SL_M_PYRAMID,
    SL_NMODES
} sl_mode_t;

typedef enum {
    SL_P_STOCK = 0,
    SL_P_WASTE,
    SL_P_FOUND,
    SL_P_TABLEAU,
    SL_P_CELL,
    SL_P_SLOT,          /* one position of Pyramid or TriPeaks            */
    SL_P_DISCARD,       /* Pyramid's removed pairs                        */
} sl_ptype_t;

typedef enum {
    SL_SC_STANDARD = 0,
    SL_SC_VEGAS,        /* the hand costs a coin per card, 5 per card won */
    SL_SC_NONE,
    SL_NSCORING
} sl_scoring_t;

typedef enum {
    SL_MV_MOVE = 0,     /* n cards from 'from' onto 'to'                  */
    SL_MV_DRAW,         /* the stock: one to the waste                    */
    SL_MV_REDEAL,       /* Pyramid: the waste back into the stock         */
    SL_MV_PAIR,         /* Pyramid: 'from' and 'to' (or 'from' alone, a king) away */
} sl_mvkind_t;

typedef struct {
    uint8_t kind, from, to, n;
} sl_move_t;

/* primitive operations, as the log keeps them */
enum { SL_OP_MOVE = 0, SL_OP_FLIP };
typedef struct {
    uint8_t op, a, b, n;    /* MOVE: n cards a -> b; FLIP: the top card of a */
} sl_op_t;

/* one player's action in the log */
typedef struct {
    uint32_t op0;           /* its first operation                          */
    int32_t  score;         /* the score before it                          */
    uint8_t  passes;
    uint8_t  streak;
    sl_move_t mv;
} sl_rec_t;

typedef struct {
    uint8_t mode;
    uint8_t ncards, npiles;
    int8_t  passes_max;     /* through the stock; -1 is no limit            */
    uint8_t passes;         /* passes made so far (the first counts)        */
    uint8_t scoring;
    uint8_t streak;         /* TriPeaks and Golf: cards in a row            */

    uint8_t suit[SL_MAXCARDS];  /* 0 spades, 1 hearts, 2 diamonds, 3 clubs  */
    uint8_t rank[SL_MAXCARDS];  /* 0 .. 12: ace first                       */
    uint8_t up[SL_MAXCARDS];

    uint8_t ptype[SL_MAXPILES];
    uint8_t pn[SL_MAXPILES];
    uint8_t pc[SL_MAXPILES][SL_PILE_MAX];
    int8_t  cover[SL_MAXPILES][2];  /* SLOT: the positions lying on it      */

    int8_t  stock, waste, discard;
    uint8_t found0, nfound, tab0, ntab, cell0, ncell, slot0, nslot;

    int32_t  score;
    uint32_t moves;
    uint32_t seed;

    sl_op_t  *ops;
    uint32_t  nops, ops_cap;
    sl_rec_t *recs;
    uint32_t  nrecs, recs_cap;
    bool      oom;
} sl_game_t;

/* Options a new hand is dealt with. */
typedef struct {
    uint8_t scoring;
    bool    limited;        /* Pyramid: three passes through the stock      */
} sl_opts_t;

extern const char *const sl_mode_name[SL_NMODES];   /* N_() keys */

/* Deals 'mode' from 'seed'. Keeps the log's buffers of a game in use (zero
 * a game once before its first deal). */
bool sl_new(sl_game_t *g, int mode, uint32_t seed, const sl_opts_t *o);
void sl_free(sl_game_t *g);

/* Legal moves now, every one; returns how many (at most max). */
int  sl_moves(const sl_game_t *g, sl_move_t *out, int max);
bool sl_legal(const sl_game_t *g, const sl_move_t *m);
/* Plays it (it must be legal) and logs it for undo. */
void sl_apply(sl_game_t *g, const sl_move_t *m);
bool sl_undo(sl_game_t *g);
static inline bool sl_can_undo(const sl_game_t *g) { return g->nrecs > 0; }

bool sl_won(const sl_game_t *g);
/* No move left at all (the stock counts): the hand is lost. */
bool sl_stuck(const sl_game_t *g);

/* What the player touched: can these cards be lifted (pile from index i up)? */
bool sl_can_pick(const sl_game_t *g, int pile, int idx);
/* The move that drops pile[idx..] onto 'to', if legal. */
bool sl_drop_move(const sl_game_t *g, int pile, int idx, int to, sl_move_t *m);
/* A tap on pile[idx]: the best place for it. 'home' asks for the foundation
 * (a double tap). */
bool sl_tap_move(const sl_game_t *g, int pile, int idx, bool home, sl_move_t *m);
/* The stock, tapped. */
bool sl_stock_move(const sl_game_t *g, sl_move_t *m);

/* FreeCell's finish: every card can walk home with no more decisions. Then
 * sl_auto_step() gives the next of those moves. */
bool sl_can_autocomplete(const sl_game_t *g);
bool sl_auto_step(const sl_game_t *g, sl_move_t *m);

/* A heuristic move worth making (no search), or false. */
bool sl_hint_quick(const sl_game_t *g, sl_move_t *m);
/* How much a move is worth to the player and the solver; < 0 is useless. */
int  sl_move_value(const sl_game_t *g, const sl_move_t *m);

/* The state's hash, the same for columns in another order. */
uint64_t sl_hash(const sl_game_t *g);

/* Cards that reached home (cleared from the layout), for the meter. */
int sl_home_count(const sl_game_t *g);
/* ... out of */
int sl_home_total(const sl_game_t *g);

/* top card of a pile, or -1 */
static inline int sl_top(const sl_game_t *g, int p)
{
    return g->pn[p] ? g->pc[p][g->pn[p] - 1] : -1;
}
static inline bool sl_red(const sl_game_t *g, int c)
{
    return g->suit[c] == 1 || g->suit[c] == 2;
}
/* a SLOT is free to play when nothing lies on it */
bool sl_slot_free(const sl_game_t *g, int p);

/* the small PRNG every deal comes from */
uint32_t sl_rand(uint32_t *s);
