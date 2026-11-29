/*
 * MATE EN DOS - the puzzles on the card: mate.pak, built by
 * tools/mk_pack.py from the Lichess puzzle database (CC0). The format is
 * written at the top of that script. Only the 64-byte header is kept; a
 * puzzle is read (56 bytes) when it is played.
 */
#pragma once

#include "mate_chess.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

enum { MATE_SET_M1 = 0, MATE_SET_M2, MATE_SET_M3, MATE_SET_TAC, MATE_SET_DAY, MATE_SETS };

#define MATE_PUZ_MOVES 8

/* the themes' bits, as mk_pack.py's THEMES */
enum {
    MATE_TH_MATE = 0, MATE_TH_FORK, MATE_TH_PIN, MATE_TH_SKEWER, MATE_TH_SACRIFICE,
    MATE_TH_DISCOVERED, MATE_TH_PROMOTION, MATE_TH_ENDGAME, MATE_TH_BACKRANK,
    MATE_TH_SMOTHERED, MATE_TH_DEFLECTION, MATE_TH_ATTRACTION, MATE_TH_HANGING,
    MATE_TH_DOUBLECHECK, MATE_TH_ENPASSANT, MATE_TH_CASTLING, MATE_THEMES
};

typedef struct {
    mate_pos_t  start;                  /* before the opponent's move */
    mate_move_t moves[MATE_PUZ_MOVES];  /* moves[0] the opponent's, then the solution */
    int         nmoves;
    int         rating;
    uint16_t    themes;
    char        id[6];                  /* Lichess's */
} mate_puzzle_t;

typedef struct {
    FILE    *f;
    uint32_t first[MATE_SETS], count[MATE_SETS];
} mate_pack_t;

bool mate_pack_open(mate_pack_t *pk, const char *path);
void mate_pack_close(mate_pack_t *pk);
/* puzzle i of a set; false if out of range or unreadable */
bool mate_pack_get(mate_pack_t *pk, int set, int i, mate_puzzle_t *out);
/* the same from 56 bytes of a record */
void mate_puzzle_decode(const uint8_t *rec, mate_puzzle_t *out);
