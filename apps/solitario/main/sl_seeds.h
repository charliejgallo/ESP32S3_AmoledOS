/*
 * SOLITARIO - deals the solver has won, per game (sl_seeds.c). The app deals
 * from here for the day's hand, and when the search for a fresh hand with a
 * solution takes too long on the board.
 */
#pragma once

#include <stdint.h>
#include "sl_game.h"

extern const uint32_t *const sl_seed_tab[SL_NMODES];
extern const uint16_t sl_seed_n[SL_NMODES];
