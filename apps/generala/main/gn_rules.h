/*
 * Generala - the rules and the machine's player.
 *
 * Plain C, no LVGL and no HAL, so tools/gn_harness.c builds it with cc and
 * plays thousands of games to check the scores and tune the machine.
 */
#ifndef GN_RULES_H
#define GN_RULES_H

#include <stdbool.h>
#include <stdint.h>

#define GN_DICE     5

/* The eleven boxes of the sheet, in the order they are printed. */
enum {
    GN_C1, GN_C2, GN_C3, GN_C4, GN_C5, GN_C6,
    GN_ESCALERA, GN_FULL, GN_POKER, GN_GENERALA, GN_DOBLE,
    GN_NCAT
};

#define GN_EMPTY    (-1)        /* a box not yet written; 0 is a crossed one */

/* Points the dice give in a box. 'served' is "on the first roll of the turn",
 * which adds 5 to the straight, the full house and the four of a kind. The
 * double generala only pays if the generala box already holds its 50. */
int  gn_score(int cat, const uint8_t d[GN_DICE], bool served, const int16_t sheet[GN_NCAT]);
bool gn_is_generala(const uint8_t d[GN_DICE]);
int  gn_sheet_total(const int16_t sheet[GN_NCAT]);
int  gn_sheet_filled(const int16_t sheet[GN_NCAT]);

/* ---- the machine ---------------------------------------------------------
 *
 * It values a box as "points now minus what the box is worth if kept open"
 * and looks ahead exactly: for every set of dice it could keep it adds up
 * every way the rest can fall, one roll or two deep. The tables it memoises
 * live in a buffer the caller gives it (GN_AI_MEM bytes, PSRAM on the board). */

#define GN_AI_KEYS  16807       /* 7^5: a sorted hand of up to five dice */
#define GN_AI_MEM   (GN_AI_KEYS * (2 * sizeof(float) + 2))

typedef struct {
    float   *ev1;               /* expected value keeping a multiset, one roll left  */
    float   *ev2;               /* the same with two rolls left                      */
    uint8_t *has1, *has2;
    const int16_t *sheet;
} gn_ai_t;

void gn_ai_init(gn_ai_t *ai, void *mem);

/* Which dice to keep (bit i = die i) with 'rolls_left' rolls still to come (1
 * or 2). All five kept means "stop and write it down". */
uint8_t gn_ai_keep(gn_ai_t *ai, const uint8_t d[GN_DICE], int rolls_left, bool served,
                   const int16_t sheet[GN_NCAT]);

/* The box to write the dice in. */
int gn_ai_box(const uint8_t d[GN_DICE], bool served, const int16_t sheet[GN_NCAT]);

#endif
