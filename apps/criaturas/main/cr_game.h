/*
 * Criaturas - the sanctuary's rules: essence, nests, eggs, crosses and the
 * time spent away. Plain C with no LVGL or HAL, so tools/cr_harness.c can
 * play it on the Mac.
 *
 * Time is epoch seconds (int32: good until 2038). Nothing runs in the
 * background: everything comes from the stamp of the last accrual and the
 * time now.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define CR_N_SPECIES  10
#define CR_NESTS      6
#define CR_NESTS_FREE 2          /* open from the start */
#define CR_LVL_MAX    10
#define CR_ADULT_LVL  5
#define CR_AWAY_CAP   (12 * 3600) /* the most time away that counts */
#define CR_REST_S     600         /* a creature rests after a game  */
#define CR_FIRST_EGG_S 20         /* the first egg, a phoenix, hatches quickly */

typedef struct {
    uint8_t used;
    uint8_t body;       /* species: the drawing */
    uint8_t elem;       /* element: the palette; == body for a pure one */
    uint8_t level;      /* 1..CR_LVL_MAX */
    int32_t rest_until; /* epoch: no games until then */
} cr_beast_t;

typedef struct {
    uint64_t   essence;
    uint32_t   frac;          /* the part of an essence earned, in 1/3600 */
    int32_t    stamp;         /* epoch of the last accrual */
    uint8_t    open;          /* nests open, CR_NESTS_FREE..CR_NESTS */
    cr_beast_t nest[CR_NESTS];
    uint8_t    egg_on;
    uint8_t    egg_body;
    uint8_t    egg_elem;
    int32_t    egg_ready;     /* epoch it hatches */
    uint32_t   seen[4];       /* the bestiary: bit body * 10 + elem */
    uint16_t   arena;         /* duels won in a row of ranks */
    uint32_t   hatched;       /* how many were born, ever */
} cr_game_t;

/* What happened between the last stamp and now. */
typedef struct {
    int32_t  away_s;          /* real seconds */
    int32_t  counted_s;       /* of those, the ones that produced (capped) */
    uint64_t gained;
    int8_t   hatched;         /* the nest where the egg hatched, or -1 */
    bool     egg_waiting;     /* the egg is ready but there is no free nest */
} cr_away_t;

void     cr_new(cr_game_t *g, int32_t now);

/* Advance the sanctuary to `now`: accrue essence (at most CR_AWAY_CAP of it)
 * and hatch the egg if it is due and a nest is free, from the moment it was
 * due. rep may be NULL. */
void     cr_advance(cr_game_t *g, int32_t now, cr_away_t *rep);

uint64_t cr_beast_rate(const cr_beast_t *b);     /* essence per hour */
uint64_t cr_total_rate(const cr_game_t *g);
bool     cr_is_adult(const cr_beast_t *b);
bool     cr_is_rare(const cr_beast_t *b);
/* The form it has: 0 cría (levels 1-2), 1 joven (3-4), 2 adulta (5-7),
 * 3 ascendida (8-10). It crosses from adulta on. */
int      cr_stage(const cr_beast_t *b);

uint64_t cr_egg_cost(int species);
int32_t  cr_hatch_s(int species);
bool     cr_species_open(const cr_game_t *g, int species);
uint64_t cr_upgrade_cost(const cr_beast_t *b);   /* 0 at the top level */
uint64_t cr_nest_cost(const cr_game_t *g);       /* the next nest; 0 if all open */
uint64_t cr_cross_cost(const cr_beast_t *a, const cr_beast_t *b);
int32_t  cr_cross_s(const cr_beast_t *a, const cr_beast_t *b);
bool     cr_can_cross(const cr_beast_t *a, const cr_beast_t *b);
uint64_t cr_release_value(const cr_beast_t *b);

int      cr_free_nest(const cr_game_t *g);       /* -1 if none */
bool     cr_buy_egg(cr_game_t *g, int species, int32_t now);
bool     cr_buy_cross(cr_game_t *g, int a, int b, int32_t now);
bool     cr_upgrade(cr_game_t *g, int nest);
bool     cr_open_nest(cr_game_t *g);
uint64_t cr_release(cr_game_t *g, int nest);

bool     cr_seen(const cr_game_t *g, int body, int elem);
void     cr_mark_seen(cr_game_t *g, int body, int elem);
int      cr_seen_count(const cr_game_t *g);

/* A game's prize: `tenths` tenths of a minute of the sanctuary's production,
 * with a floor so that it counts at the start too. */
uint64_t cr_reward(const cr_game_t *g, uint32_t tenths);

/* Duels: a creature's strength and the wild one's at an arena rank. */
uint32_t cr_power(const cr_beast_t *b);
uint32_t cr_wild_power(int rank);
