/*
 * PAREJAS - the rules, without a screen.
 *
 * Nothing here knows about LVGL, the clock or the link: a board, two cards
 * turned over at a time, and whose turn it is. The board comes out of a seed
 * through a generator of our own (pj_rng), so two watches given the same
 * seed deal the same table, card for card, and then only need to tell each
 * other which card was touched. Nothing reads that generator after the deal.
 *
 * The machine that plays against you (pj_bot_t) has a generator of its own
 * and a memory that sees every card turned over, keeps it with a chance and
 * loses it with another, by level. It never looks at a card it has not seen.
 *
 * tools/pj_harness.c plays thousands of games with this file alone.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define PJ_MAX_CARDS    30      /* the 6 x 5 board */
#define PJ_PICS         16      /* pictures in a theme; a game uses n / 2 */

enum { PJ_DOWN = 0, PJ_UP, PJ_DONE };
enum { PJ_PLAY = 0, PJ_JUDGE, PJ_OVER };
enum { PJ_J_NONE = 0, PJ_J_PAIR, PJ_J_MISS, PJ_J_LAST };

typedef struct {
    uint8_t sym;        /* 0 .. n/2 - 1: the pair it belongs to */
    uint8_t state;      /* PJ_DOWN, PJ_UP, PJ_DONE */
    uint8_t owner;      /* who took it (0 or 1), once PJ_DONE */
    uint8_t seen;       /* times it was turned over */
} pj_card_t;

typedef struct {
    int       cols, rows, n;
    pj_card_t c[PJ_MAX_CARDS];
    uint8_t   pic[PJ_PICS];     /* the theme's picture shown for each sym */
    int       state;
    int       pick[2], npick;
    bool      match;            /* while PJ_JUDGE: the two picks are a pair */
    bool      duel;             /* two players taking turns */
    int       turn;             /* 0 or 1; always 0 alone */
    int       pairs[2];
    int       moves;            /* tries: two cards turned over */
    int       found;
    int       streak;           /* pairs in a row, for the sound */
} pj_game_t;

/* xorshift32: the same numbers on the Mac and on the watch */
uint32_t pj_rng(uint32_t *s);

/* A new game of cols x rows (an even number of cards, at most PJ_MAX_CARDS)
 * from 'seed'. 'duel': two players, 'first' plays first (0 or 1). */
void pj_new(pj_game_t *g, int cols, int rows, uint32_t seed, bool duel, int first);

/* Can card i be turned over now? */
bool pj_can_pick(const pj_game_t *g, int i);
/* Turns card i over. After the second one the game waits in PJ_JUDGE until
 * pj_judge() (the screen gives the player time to look). */
bool pj_pick(pj_game_t *g, int i);
/* Settles the two cards that are up: PJ_J_PAIR (they stay up, the same
 * player goes on), PJ_J_MISS (both go down, the turn passes) or PJ_J_LAST
 * (the pair that ends the game). */
int  pj_judge(pj_game_t *g);
int  pj_pairs_total(const pj_game_t *g);
/* A digest of everything both watches must agree on. */
uint32_t pj_hash(const pj_game_t *g);

/* ---- the machine -------------------------------------------------------- */

#define PJ_LEVELS 4

typedef struct {
    int8_t   mem[PJ_MAX_CARDS];     /* the sym it believes card i has, or -1 */
    int      level;
    uint32_t rng;
} pj_bot_t;

void pj_bot_reset(pj_bot_t *b, int level, uint32_t seed);
/* Card i was turned over (by anybody): it may keep it. */
void pj_bot_saw(pj_bot_t *b, const pj_game_t *g, int i);
/* A turn ended: each card it remembers may slip away. */
void pj_bot_forget(pj_bot_t *b, const pj_game_t *g);
/* A pair was taken: nothing left to remember about it. */
void pj_bot_taken(pj_bot_t *b, const pj_game_t *g, int sym);
/* Its first card: one of a pair it remembers, or one it has not seen.
 * '*second' gets the other of the pair, or -1 if it has to look. */
int  pj_bot_first(pj_bot_t *b, const pj_game_t *g, int *second);
/* Its second card, once the first is up. */
int  pj_bot_second(pj_bot_t *b, const pj_game_t *g, int first);
