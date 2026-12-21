/*
 * Generala - the rules and the machine's player. See gn_rules.h.
 *
 * The rules are the Argentine ones: the straight is 1-2-3-4-5, 2-3-4-5-6 or
 * 3-4-5-6-1 (the one goes after the six), "served" means on the first roll
 * of the turn and is worth 5 more in the straight, the full house and the
 * four of a kind, and the double generala needs the generala written first.
 */
#include "gn_rules.h"

#include <string.h>

static void count(const uint8_t d[GN_DICE], int c[7])
{
    memset(c, 0, 7 * sizeof(int));
    for (int i = 0; i < GN_DICE; i++) {
        if (d[i] >= 1 && d[i] <= 6) {
            c[d[i]]++;
        }
    }
}

static bool is_straight(const int c[7])
{
    int missing = 0, n = 0;
    for (int v = 1; v <= 6; v++) {
        if (c[v] > 1) {
            return false;
        }
        if (c[v] == 0) {
            missing = v;
        } else {
            n++;
        }
    }
    /* five different faces: the one left out says which straight it is */
    return n == 5 && (missing == 6 || missing == 1 || missing == 2);
}

bool gn_is_generala(const uint8_t d[GN_DICE])
{
    for (int i = 1; i < GN_DICE; i++) {
        if (d[i] != d[0]) {
            return false;
        }
    }
    return d[0] >= 1 && d[0] <= 6;
}

int gn_score(int cat, const uint8_t d[GN_DICE], bool served, const int16_t sheet[GN_NCAT])
{
    int c[7];
    count(d, c);
    int most = 0, three = 0, two = 0;
    for (int v = 1; v <= 6; v++) {
        if (c[v] > most) {
            most = c[v];
        }
        if (c[v] == 3) {
            three = 1;
        }
        if (c[v] == 2) {
            two = 1;
        }
    }
    const int bonus = served ? 5 : 0;

    switch (cat) {
    case GN_ESCALERA: return is_straight(c) ? 20 + bonus : 0;
    case GN_FULL:     return (three && two) ? 30 + bonus : 0;
    case GN_POKER:    return most >= 4 ? 40 + bonus : 0;
    case GN_GENERALA: return most == 5 ? 50 : 0;
    case GN_DOBLE:    return (most == 5 && sheet && sheet[GN_GENERALA] == 50) ? 100 : 0;
    default:
        if (cat >= GN_C1 && cat <= GN_C6) {
            return c[cat + 1] * (cat + 1);
        }
        return 0;
    }
}

int gn_sheet_total(const int16_t sheet[GN_NCAT])
{
    int t = 0;
    for (int i = 0; i < GN_NCAT; i++) {
        if (sheet[i] > 0) {
            t += sheet[i];
        }
    }
    return t;
}

int gn_sheet_filled(const int16_t sheet[GN_NCAT])
{
    int n = 0;
    for (int i = 0; i < GN_NCAT; i++) {
        if (sheet[i] != GN_EMPTY) {
            n++;
        }
    }
    return n;
}

/* -------------------------------------------------------------------------- */
/* The machine                                                                 */

/* What a box is worth while it stays open, roughly what it ends up scoring
 * over a game. Writing a hand in a box gains its points minus this: three
 * sixes in the sixes are good (18 against 12.6), crossing the generala out
 * is expensive, and crossing the double out costs little - nothing once the
 * generala has been crossed, because then it can never pay. */
static float box_worth(int cat, const int16_t sheet[GN_NCAT])
{
    switch (cat) {
    case GN_ESCALERA: return 16.0f;
    case GN_FULL:     return 22.0f;
    case GN_POKER:    return 22.0f;
    case GN_GENERALA: return 15.0f;
    case GN_DOBLE:
        if (sheet[GN_GENERALA] == 50) {
            return 7.0f;
        }
        return sheet[GN_GENERALA] == GN_EMPTY ? 2.5f : 0.0f;
    default:
        return 2.1f * (float)(cat + 1);
    }
}

/* The best a hand can be written as, against the sheet. */
static float best_now(const uint8_t d[GN_DICE], bool served, const int16_t sheet[GN_NCAT])
{
    float best = -1000.0f;
    for (int cat = 0; cat < GN_NCAT; cat++) {
        if (sheet[cat] != GN_EMPTY) {
            continue;
        }
        float v = (float)gn_score(cat, d, served, sheet) - box_worth(cat, sheet);
        if (v > best) {
            best = v;
        }
    }
    return best;
}

int gn_ai_box(const uint8_t d[GN_DICE], bool served, const int16_t sheet[GN_NCAT])
{
    int   best_cat = -1;
    float best = -1000.0f;
    int   best_pts = -1;
    for (int cat = 0; cat < GN_NCAT; cat++) {
        if (sheet[cat] != GN_EMPTY) {
            continue;
        }
        int   pts = gn_score(cat, d, served, sheet);
        float v   = (float)pts - box_worth(cat, sheet);
        if (v > best + 0.001f || (v > best - 0.001f && pts > best_pts)) {
            best = v;
            best_cat = cat;
            best_pts = pts;
        }
    }
    return best_cat;
}

/* A multiset of up to five dice as a number: sorted, base 7. */
static void sort5(uint8_t *v, int n)
{
    for (int i = 1; i < n; i++) {
        uint8_t x = v[i];
        int j = i - 1;
        while (j >= 0 && v[j] > x) {
            v[j + 1] = v[j];
            j--;
        }
        v[j + 1] = x;
    }
}

static int key_of(const uint8_t *v, int n)
{
    uint8_t s[GN_DICE];
    memcpy(s, v, (size_t)n);
    sort5(s, n);
    int k = 0, p = 1;
    for (int i = 0; i < n; i++) {
        k += s[i] * p;
        p *= 7;
    }
    return k;
}

void gn_ai_init(gn_ai_t *ai, void *mem)
{
    uint8_t *m = (uint8_t *)mem;
    ai->ev1  = (float *)m;
    ai->ev2  = (float *)(m + GN_AI_KEYS * sizeof(float));
    ai->has1 = m + GN_AI_KEYS * 2 * sizeof(float);
    ai->has2 = ai->has1 + GN_AI_KEYS;
    ai->sheet = NULL;
}

static const float FACT[6] = { 1, 1, 2, 6, 24, 120 };
static const float POW6[6] = { 1, 6, 36, 216, 1296, 7776 };

static float ev1(gn_ai_t *ai, const uint8_t *kept, int n);
static float v1(gn_ai_t *ai, const uint8_t hand[GN_DICE]);

/* Over every way the last k dice of 'hand' (after the n kept) can fall, as
 * non-decreasing runs weighted by how many orders give each. */
static void walk(gn_ai_t *ai, uint8_t hand[GN_DICE], int n, int i, int from,
                 int depth, float *acc)
{
    if (i == GN_DICE) {
        int k = GN_DICE - n;
        int c[7] = { 0 };
        for (int j = n; j < GN_DICE; j++) {
            c[hand[j]]++;
        }
        float w = FACT[k];
        for (int v = 1; v <= 6; v++) {
            w /= FACT[c[v]];
        }
        float val = depth == 1 ? best_now(hand, false, ai->sheet) : v1(ai, hand);
        *acc += w * val;
        return;
    }
    for (int v = from; v <= 6; v++) {
        hand[i] = (uint8_t)v;
        walk(ai, hand, n, i + 1, v, depth, acc);
    }
}

static float roll_rest(gn_ai_t *ai, const uint8_t *kept, int n, int depth)
{
    uint8_t hand[GN_DICE];
    memcpy(hand, kept, (size_t)n);
    float acc = 0.0f;
    walk(ai, hand, n, n, 1, depth, &acc);
    return acc / POW6[GN_DICE - n];
}

/* Keeping these n dice with one roll to come. */
static float ev1(gn_ai_t *ai, const uint8_t *kept, int n)
{
    int k = key_of(kept, n);
    if (ai->has1[k]) {
        return ai->ev1[k];
    }
    float v = n == GN_DICE ? best_now(kept, false, ai->sheet) : roll_rest(ai, kept, n, 1);
    ai->ev1[k]  = v;
    ai->has1[k] = 1;
    return v;
}

/* A fresh hand with one roll left: the best of keeping any part of it. */
static float v1(gn_ai_t *ai, const uint8_t hand[GN_DICE])
{
    float best = -1000.0f;
    for (int mask = 0; mask < 32; mask++) {
        uint8_t kept[GN_DICE];
        int n = 0;
        for (int i = 0; i < GN_DICE; i++) {
            if (mask & (1 << i)) {
                kept[n++] = hand[i];
            }
        }
        float v = ev1(ai, kept, n);
        if (v > best) {
            best = v;
        }
    }
    return best;
}

/* Keeping these n dice with two rolls to come. */
static float ev2(gn_ai_t *ai, const uint8_t *kept, int n)
{
    int k = key_of(kept, n);
    if (ai->has2[k]) {
        return ai->ev2[k];
    }
    float v = roll_rest(ai, kept, n, 2);
    ai->ev2[k]  = v;
    ai->has2[k] = 1;
    return v;
}

uint8_t gn_ai_keep(gn_ai_t *ai, const uint8_t d[GN_DICE], int rolls_left, bool served,
                   const int16_t sheet[GN_NCAT])
{
    if (rolls_left <= 0) {
        return 0x1F;
    }
    memset(ai->has1, 0, GN_AI_KEYS);
    memset(ai->has2, 0, GN_AI_KEYS);
    ai->sheet = sheet;

    uint8_t best_mask = 0x1F;
    float   best      = best_now(d, served, sheet);    /* stopping here */
    for (int mask = 0; mask < 31; mask++) {
        uint8_t kept[GN_DICE];
        int n = 0;
        for (int i = 0; i < GN_DICE; i++) {
            if (mask & (1 << i)) {
                kept[n++] = d[i];
            }
        }
        float v = rolls_left >= 2 ? ev2(ai, kept, n) : ev1(ai, kept, n);
        if (v > best + 0.0001f) {
            best      = v;
            best_mask = (uint8_t)mask;
        }
    }
    return best_mask;
}
