/*
 * PAREJAS - the rules (see pj_game.h)
 */
#include "pj_game.h"

#include <string.h>

/* what the machine keeps of a card it sees, and what it loses each turn,
 * in 1/1000: Distraída, Atenta, Memoriosa, Infalible */
static const uint16_t LEARN[PJ_LEVELS]  = { 350, 600, 850, 1000 };
static const uint16_t FORGET[PJ_LEVELS] = { 220,  90,  30,    0 };

uint32_t pj_rng(uint32_t *s)
{
    uint32_t x = *s ? *s : 0x9E3779B9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

static uint32_t below(uint32_t *s, uint32_t n)
{
    return n ? pj_rng(s) % n : 0;
}

void pj_new(pj_game_t *g, int cols, int rows, uint32_t seed, bool duel, int first)
{
    memset(g, 0, sizeof *g);
    g->cols = cols;
    g->rows = rows;
    g->n = cols * rows;
    if (g->n > PJ_MAX_CARDS) g->n = PJ_MAX_CARDS;
    g->n &= ~1;
    uint32_t s = seed ^ 0x5A17C0DEu;
    for (int i = 0; i < 4; i++) pj_rng(&s);     /* a close seed, a different deal */

    /* which pictures: a random handful of the theme's sixteen */
    for (int i = 0; i < PJ_PICS; i++) g->pic[i] = (uint8_t)i;
    for (int i = PJ_PICS - 1; i > 0; i--) {
        int j = (int)below(&s, (uint32_t)(i + 1));
        uint8_t t = g->pic[i]; g->pic[i] = g->pic[j]; g->pic[j] = t;
    }
    for (int i = 0; i < g->n; i++) g->c[i].sym = (uint8_t)(i / 2);
    for (int i = g->n - 1; i > 0; i--) {
        int j = (int)below(&s, (uint32_t)(i + 1));
        uint8_t t = g->c[i].sym; g->c[i].sym = g->c[j].sym; g->c[j].sym = t;
    }
    g->state = PJ_PLAY;
    g->pick[0] = g->pick[1] = -1;
    g->duel = duel;
    g->turn = duel ? (first & 1) : 0;
}

int pj_pairs_total(const pj_game_t *g)
{
    return g->n / 2;
}

bool pj_can_pick(const pj_game_t *g, int i)
{
    return g->state == PJ_PLAY && i >= 0 && i < g->n &&
           g->c[i].state == PJ_DOWN && g->npick < 2;
}

bool pj_pick(pj_game_t *g, int i)
{
    if (!pj_can_pick(g, i)) return false;
    g->c[i].state = PJ_UP;
    if (g->c[i].seen < 255) g->c[i].seen++;
    g->pick[g->npick++] = i;
    if (g->npick == 2) {
        g->moves++;
        g->state = PJ_JUDGE;
        g->match = g->c[g->pick[0]].sym == g->c[g->pick[1]].sym;
    }
    return true;
}

int pj_judge(pj_game_t *g)
{
    if (g->state != PJ_JUDGE) return PJ_J_NONE;
    int a = g->pick[0], b = g->pick[1];
    int r;
    if (g->match) {
        g->c[a].state = g->c[b].state = PJ_DONE;
        g->c[a].owner = g->c[b].owner = (uint8_t)g->turn;
        g->pairs[g->turn]++;
        g->found++;
        g->streak++;
        r = g->found == pj_pairs_total(g) ? PJ_J_LAST : PJ_J_PAIR;
    } else {
        g->c[a].state = g->c[b].state = PJ_DOWN;
        g->streak = 0;
        if (g->duel) g->turn ^= 1;
        r = PJ_J_MISS;
    }
    g->npick = 0;
    g->pick[0] = g->pick[1] = -1;
    g->state = r == PJ_J_LAST ? PJ_OVER : PJ_PLAY;
    return r;
}

uint32_t pj_hash(const pj_game_t *g)
{
    uint32_t h = 2166136261u;
#define MIX(v) do { h ^= (uint32_t)(v); h *= 16777619u; } while (0)
    for (int i = 0; i < g->n; i++) {
        MIX(g->c[i].sym);
        MIX(g->c[i].state);
        MIX(g->c[i].owner);
    }
    MIX(g->state);
    MIX(g->turn);
    MIX(g->pairs[0]);
    MIX(g->pairs[1]);
    MIX(g->moves);
#undef MIX
    return h;
}

/* ---- the machine -------------------------------------------------------- */

void pj_bot_reset(pj_bot_t *b, int level, uint32_t seed)
{
    memset(b->mem, -1, sizeof b->mem);
    b->level = level < 0 ? 0 : level >= PJ_LEVELS ? PJ_LEVELS - 1 : level;
    b->rng = seed | 1u;
}

static bool chance(pj_bot_t *b, uint16_t per_mille)
{
    return per_mille >= 1000 || below(&b->rng, 1000) < per_mille;
}

void pj_bot_saw(pj_bot_t *b, const pj_game_t *g, int i)
{
    if (i < 0 || i >= g->n) return;
    if (chance(b, LEARN[b->level])) b->mem[i] = (int8_t)g->c[i].sym;
}

void pj_bot_forget(pj_bot_t *b, const pj_game_t *g)
{
    for (int i = 0; i < g->n; i++) {
        if (b->mem[i] >= 0 && FORGET[b->level] && chance(b, FORGET[b->level])) b->mem[i] = -1;
    }
}

void pj_bot_taken(pj_bot_t *b, const pj_game_t *g, int sym)
{
    for (int i = 0; i < g->n; i++) {
        if (b->mem[i] == sym) b->mem[i] = -1;
    }
}

/* never seen first, then what it does not remember */
static int unknown(pj_bot_t *b, const pj_game_t *g, int not_this)
{
    int cand[PJ_MAX_CARDS], n = 0;
    for (int pass = 0; pass < 3 && !n; pass++) {
        for (int i = 0; i < g->n; i++) {
            if (i == not_this || g->c[i].state != PJ_DOWN) continue;
            if (pass == 0 && (g->c[i].seen || b->mem[i] >= 0)) continue;
            if (pass == 1 && b->mem[i] >= 0) continue;
            cand[n++] = i;
        }
    }
    return n ? cand[below(&b->rng, (uint32_t)n)] : -1;
}

int pj_bot_first(pj_bot_t *b, const pj_game_t *g, int *second)
{
    *second = -1;
    for (int i = 0; i < g->n; i++) {
        if (g->c[i].state != PJ_DOWN || b->mem[i] < 0) continue;
        for (int j = i + 1; j < g->n; j++) {
            if (g->c[j].state == PJ_DOWN && b->mem[j] == b->mem[i]) {
                *second = j;
                return i;
            }
        }
    }
    return unknown(b, g, -1);
}

int pj_bot_second(pj_bot_t *b, const pj_game_t *g, int first)
{
    if (first < 0 || first >= g->n) return -1;
    int8_t want = (int8_t)g->c[first].sym;      /* it has just seen it */
    for (int j = 0; j < g->n; j++) {
        if (j != first && g->c[j].state == PJ_DOWN && b->mem[j] == want) return j;
    }
    return unknown(b, g, first);
}
