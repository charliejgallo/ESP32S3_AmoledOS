/*
 * Criaturas - the games played with a creature: Duel, Flight and Runes.
 * Each is under a minute. The game builds its objects inside a page the app
 * gives it and runs its own frame timer; the app polls cr_mini_done() and
 * then stops it, so nothing is deleted from inside its own callback.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"
#include "cr_game.h"

enum {
    CR_MINI_DUEL = 0,
    CR_MINI_FLIGHT,
    CR_MINI_RUNES,
    CR_MINI_N
};

typedef struct cr_mini cr_mini_t;

typedef struct {
    bool     won;        /* duel: won; the others: always true */
    uint32_t score;      /* duel: wild HP left 0; flight: stars; runes: rounds */
    uint32_t tenths;     /* the prize, in tenths of a minute of production */
} cr_mini_result_t;

cr_mini_t *cr_mini_start(lv_obj_t *page, int mode, const cr_beast_t *b, int arena);
bool       cr_mini_done(cr_mini_t *m, cr_mini_result_t *out);
void       cr_mini_stop(cr_mini_t *m);
