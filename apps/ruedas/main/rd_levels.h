/*
 * RUEDAS - the levels.
 *
 * A level is a layout and the turns that scramble it from the solved state,
 * so every level is solvable by construction: playing those turns backwards
 * solves it. The minimum is NOT that length: tools/rd_harness.c finds the
 * true least number of moves with a two-sided breadth-first search and
 * checks it against the number written here, every time it runs.
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int         layout;     /* rd_layout_t                         */
    const char *scramble;   /* "a3b5a1": see rd_parse_scramble()   */
    int         min;        /* least moves, measured by the solver */
} rd_level_t;

int               rd_level_count(void);
const rd_level_t *rd_level_get(int index);

#ifdef __cplusplus
}
#endif
