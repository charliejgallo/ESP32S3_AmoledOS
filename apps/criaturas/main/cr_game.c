/*
 * Criaturas - the sanctuary's rules.
 *
 * The numbers were tuned with a greedy player in Python who opens the app
 * every 30 minutes to 8 hours: the dragon comes within the first sessions,
 * the yeti after one to two weeks, and the crosses (three times the
 * production) and the games make it faster for whoever plays more.
 * Integers only: a uint64 for essence, products of uint32 tables.
 */
#include "cr_game.h"

#include <string.h>

/* essence per hour at level 1 */
static const uint32_t RATE[CR_N_SPECIES] = {
    600, 1500, 4000, 11000, 30000, 80000, 220000, 600000, 1600000, 4400000,
};
static const uint64_t EGG[CR_N_SPECIES] = {
    200ull, 600ull, 6000ull, 50000ull, 400000ull, 3000000ull, 25000000ull,
    200000000ull, 1600000000ull, 13000000000ull,
};
static const int32_t HATCH[CR_N_SPECIES] = {
    60, 300, 900, 1800, 3600, 5400, 7200, 9000, 12000, 14400,
};
/* the third to the sixth nest */
static const uint64_t NEST[CR_NESTS] = { 0, 0, 1500ull, 15000ull, 200000ull, 3000000ull };
/* x1000: production per level (1.6^n) and the price of the next (1.9^n) */
static const uint32_t LVL_MUL[CR_LVL_MAX] = {
    1000, 1600, 2560, 4096, 6554, 10486, 16777, 26844, 42950, 68719,
};
static const uint32_t UP_MUL[CR_LVL_MAX] = {
    1000, 1900, 3610, 6859, 13032, 24761, 47046, 89387, 169836, 322688,
};

static int tier(const cr_beast_t *b)
{
    return b->body > b->elem ? b->body : b->elem;
}

static uint64_t base_rate(const cr_beast_t *b)
{
    if (b->body == b->elem) {
        return RATE[b->body];
    }
    return ((uint64_t)RATE[b->body] + RATE[b->elem]) * 3u / 2u;
}

void cr_new(cr_game_t *g, int32_t now)
{
    memset(g, 0, sizeof *g);
    g->stamp = now;
    g->open = CR_NESTS_FREE;
    g->egg_on = 1;
    g->egg_body = 0;
    g->egg_elem = 0;
    g->egg_ready = now + CR_FIRST_EGG_S;
}

bool cr_is_adult(const cr_beast_t *b)
{
    return b->level >= CR_ADULT_LVL;
}

bool cr_is_rare(const cr_beast_t *b)
{
    return b->body != b->elem;
}

int cr_stage(const cr_beast_t *b)
{
    return b->level >= 8 ? 3 : (b->level >= CR_ADULT_LVL ? 2 : (b->level >= 3 ? 1 : 0));
}

uint64_t cr_beast_rate(const cr_beast_t *b)
{
    if (!b->used || b->level < 1) {
        return 0;
    }
    int l = b->level > CR_LVL_MAX ? CR_LVL_MAX : b->level;
    return base_rate(b) * LVL_MUL[l - 1] / 1000u;
}

uint64_t cr_total_rate(const cr_game_t *g)
{
    uint64_t r = 0;
    for (int i = 0; i < CR_NESTS; i++) {
        r += cr_beast_rate(&g->nest[i]);
    }
    return r;
}

uint64_t cr_egg_cost(int s)
{
    return (s >= 0 && s < CR_N_SPECIES) ? EGG[s] : 0;
}

int32_t cr_hatch_s(int s)
{
    return (s >= 0 && s < CR_N_SPECIES) ? HATCH[s] : 60;
}

bool cr_seen(const cr_game_t *g, int body, int elem)
{
    int i = body * CR_N_SPECIES + elem;
    if (i < 0 || i >= CR_N_SPECIES * CR_N_SPECIES) {
        return false;
    }
    return (g->seen[i >> 5] >> (i & 31)) & 1u;
}

void cr_mark_seen(cr_game_t *g, int body, int elem)
{
    int i = body * CR_N_SPECIES + elem;
    if (i >= 0 && i < CR_N_SPECIES * CR_N_SPECIES) {
        g->seen[i >> 5] |= 1u << (i & 31);
    }
}

int cr_seen_count(const cr_game_t *g)
{
    int n = 0;
    for (int i = 0; i < CR_N_SPECIES * CR_N_SPECIES; i++) {
        n += (g->seen[i >> 5] >> (i & 31)) & 1u;
    }
    return n;
}

bool cr_species_open(const cr_game_t *g, int s)
{
    if (s <= 0) {
        return s == 0;
    }
    return s < CR_N_SPECIES && cr_seen(g, s - 1, s - 1);
}

uint64_t cr_upgrade_cost(const cr_beast_t *b)
{
    if (!b->used || b->level >= CR_LVL_MAX || b->level < 1) {
        return 0;
    }
    return base_rate(b) * UP_MUL[b->level - 1] / 1000u;
}

uint64_t cr_nest_cost(const cr_game_t *g)
{
    return g->open < CR_NESTS ? NEST[g->open] : 0;
}

bool cr_can_cross(const cr_beast_t *a, const cr_beast_t *b)
{
    return a != b && a->used && b->used && cr_is_adult(a) && cr_is_adult(b) &&
           a->elem != b->elem;
}

uint64_t cr_cross_cost(const cr_beast_t *a, const cr_beast_t *b)
{
    int t = tier(a) > tier(b) ? tier(a) : tier(b);
    return EGG[t] * 2u;
}

int32_t cr_cross_s(const cr_beast_t *a, const cr_beast_t *b)
{
    int t = tier(a) > tier(b) ? tier(a) : tier(b);
    return HATCH[t] + 1800;
}

uint64_t cr_release_value(const cr_beast_t *b)
{
    return b->used ? EGG[tier(b)] / 2u : 0;
}

int cr_free_nest(const cr_game_t *g)
{
    for (int i = 0; i < g->open && i < CR_NESTS; i++) {
        if (!g->nest[i].used) {
            return i;
        }
    }
    return -1;
}

static void accrue(cr_game_t *g, uint64_t rate, int32_t secs, uint64_t *gained)
{
    if (secs <= 0 || rate == 0) {
        return;
    }
    uint64_t x = rate * (uint64_t)secs + g->frac;
    uint64_t add = x / 3600u;
    g->frac = (uint32_t)(x - add * 3600u);
    g->essence += add;
    if (gained) {
        *gained += add;
    }
}

static int hatch(cr_game_t *g)
{
    int n = cr_free_nest(g);
    if (n < 0 || !g->egg_on) {
        return -1;
    }
    cr_beast_t *b = &g->nest[n];
    memset(b, 0, sizeof *b);
    b->used = 1;
    b->body = g->egg_body;
    b->elem = g->egg_elem;
    b->level = 1;
    g->egg_on = 0;
    g->hatched++;
    cr_mark_seen(g, b->body, b->elem);
    return n;
}

void cr_advance(cr_game_t *g, int32_t now, cr_away_t *rep)
{
    cr_away_t r;
    memset(&r, 0, sizeof r);
    r.hatched = -1;

    int32_t t0 = g->stamp;
    if (now < t0) {                 /* the clock went back: count nothing */
        g->stamp = now;
        if (rep) {
            *rep = r;
        }
        return;
    }
    int32_t start = now - t0 > CR_AWAY_CAP ? now - CR_AWAY_CAP : t0;
    r.away_s = now - t0;
    r.counted_s = now - start;

    /* the egg splits the time in two: before it, the old production; from
     * the moment it hatched, the new one too */
    int32_t split = now;
    bool hatches = g->egg_on && g->egg_ready <= now && cr_free_nest(g) >= 0;
    if (hatches) {
        split = g->egg_ready > t0 ? g->egg_ready : t0;
    }
    int32_t a0 = start, a1 = split > start ? split : start;
    accrue(g, cr_total_rate(g), a1 - a0, &r.gained);
    if (hatches) {
        r.hatched = (int8_t)hatch(g);
        int32_t b0 = split > start ? split : start;
        accrue(g, cr_total_rate(g), now - b0, &r.gained);
    }
    r.egg_waiting = g->egg_on && g->egg_ready <= now;
    g->stamp = now;
    if (rep) {
        *rep = r;
    }
}

bool cr_buy_egg(cr_game_t *g, int s, int32_t now)
{
    if (g->egg_on || !cr_species_open(g, s) || g->essence < EGG[s]) {
        return false;
    }
    g->essence -= EGG[s];
    g->egg_on = 1;
    g->egg_body = (uint8_t)s;
    g->egg_elem = (uint8_t)s;
    g->egg_ready = now + HATCH[s];
    return true;
}

bool cr_buy_cross(cr_game_t *g, int ia, int ib, int32_t now)
{
    if (ia < 0 || ib < 0 || ia >= CR_NESTS || ib >= CR_NESTS || g->egg_on) {
        return false;
    }
    const cr_beast_t *a = &g->nest[ia], *b = &g->nest[ib];
    if (!cr_can_cross(a, b)) {
        return false;
    }
    uint64_t c = cr_cross_cost(a, b);
    if (g->essence < c) {
        return false;
    }
    g->essence -= c;
    g->egg_on = 1;
    g->egg_body = a->body;
    g->egg_elem = b->elem;
    g->egg_ready = now + cr_cross_s(a, b);
    return true;
}

bool cr_upgrade(cr_game_t *g, int i)
{
    if (i < 0 || i >= CR_NESTS) {
        return false;
    }
    cr_beast_t *b = &g->nest[i];
    uint64_t c = cr_upgrade_cost(b);
    if (c == 0 || g->essence < c) {
        return false;
    }
    g->essence -= c;
    b->level++;
    return true;
}

bool cr_open_nest(cr_game_t *g)
{
    uint64_t c = cr_nest_cost(g);
    if (c == 0 || g->essence < c) {
        return false;
    }
    g->essence -= c;
    g->open++;
    return true;
}

uint64_t cr_release(cr_game_t *g, int i)
{
    if (i < 0 || i >= CR_NESTS || !g->nest[i].used) {
        return 0;
    }
    uint64_t v = cr_release_value(&g->nest[i]);
    memset(&g->nest[i], 0, sizeof g->nest[i]);
    g->essence += v;
    return v;
}

uint64_t cr_reward(const cr_game_t *g, uint32_t tenths)
{
    uint64_t r = cr_total_rate(g) * tenths / 600u;
    uint64_t floor = (uint64_t)tenths * 5u;          /* 50 a minute */
    return r > floor ? r : floor;
}

/* 10 * 1.22^(level-1), with a bonus per tier and for a rare one */
uint32_t cr_power(const cr_beast_t *b)
{
    static const uint16_t P[CR_LVL_MAX] = { 100, 122, 149, 182, 222, 270, 330, 402, 491, 599 };
    int l = b->level < 1 ? 1 : (b->level > CR_LVL_MAX ? CR_LVL_MAX : b->level);
    uint32_t p = P[l - 1] * (100u + 12u * (uint32_t)tier(b)) / 100u;
    if (cr_is_rare(b)) {
        p = p * 13u / 10u;
    }
    return p;
}

/* 10 * 1.15^rank, in the same tenths */
uint32_t cr_wild_power(int rank)
{
    uint32_t p = 90;
    for (int i = 0; i < rank && i < 60; i++) {
        p = p * 115u / 100u;
    }
    return p;
}
