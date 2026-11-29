/*
 * SOLITARIO - the solver
 *
 * A depth-first search over the same engine the player uses (sl_game.c):
 * the moves it tries are sl_moves(), ordered by sl_move_value(), with the
 * useless ones (value < 0) left out and a move that is always right (a safe
 * card home) played without branching. A table of the states already seen
 * (sl_hash(), which treats columns in another order as the same state)
 * keeps it from walking in circles.
 *
 * It is not complete - the pruning can miss a solution - and that is fine
 * for what it is for: a deal it solves IS solvable, the moves are right
 * there, and a deal it cannot solve is thrown away. The search runs in
 * slices (sl_solve_run with a node budget), so the app can spread it over
 * frames while the cards are being shuffled.
 */
#pragma once

#include "sl_game.h"

typedef enum {
    SL_SOLVE_RUNNING = 0,
    SL_SOLVE_SOLVED,
    SL_SOLVE_FAILED,        /* searched everything it would, no solution */
    SL_SOLVE_GAVE_UP,       /* the budget ran out                        */
} sl_solve_res_t;

typedef struct sl_solver_s sl_solver_t;

/* tt_bits: the table of seen states has 2^tt_bits entries of 8 bytes. */
sl_solver_t *sl_solver_new(int tt_bits, int max_depth);
void sl_solver_free(sl_solver_t *s);

/* Starts on a copy of 'g' (the game itself is not touched). 'budget' is the
 * total number of states it may visit before giving up. */
void sl_solver_start(sl_solver_t *s, const sl_game_t *g, uint32_t budget);
/* Works for at most 'nodes' more states. */
sl_solve_res_t sl_solver_run(sl_solver_t *s, uint32_t nodes);

/* After SOLVED: the moves from the starting state to the win. */
int sl_solver_path(const sl_solver_t *s, const sl_move_t **path);
uint32_t sl_solver_nodes(const sl_solver_t *s);

/* One call to the end: start and run. */
sl_solve_res_t sl_solve(sl_solver_t *s, const sl_game_t *g, uint32_t budget);
