/*
 * TABLERO - reversi: 8 x 8, black first, a disc is placed so it shuts a
 * line of the other colour, which turns. Whoever cannot place passes;
 * when neither can, the most discs win.
 *
 * From P4OS's mesa (g_reversi.c). The machine plays alpha-beta on a table
 * of what each square is worth (corners much, the squares next to them
 * little) and mobility, and in the last empties plays to the end, exactly.
 * Each ply's board, moves and flips live in the scratch block (PSRAM), not
 * on the worker's stack.
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

#include "tab_game.h"

#include <string.h>

static const int8_t D8[8][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 }, { 1, 1 }, { 1, -1 }, { -1, 1 }, { -1, -1 } };

void tab_rv_init(tab_rv_t *g)
{
    memset(g, 0, sizeof *g);
    /* d4 and e5 white, e4 and d5 black (row 0 at the bottom) */
    g->b[27] = 2;
    g->b[28] = 1;
    g->b[35] = 1;
    g->b[36] = 2;
    g->result = -1;
}

int tab_rv_flips(const uint8_t *b, int sq, int me, uint8_t *out)
{
    if (b[sq]) return 0;
    int them = 3 - me, n = 0, f = sq & 7, r = sq >> 3;
    for (int d = 0; d < 8; d++) {
        int ff = f + D8[d][0], rr = r + D8[d][1], k = 0;
        int start = n;
        while (ff >= 0 && ff < 8 && rr >= 0 && rr < 8 && b[rr * 8 + ff] == them) {
            if (out) out[start + k] = (uint8_t)(rr * 8 + ff);
            k++;
            ff += D8[d][0];
            rr += D8[d][1];
        }
        if (k && ff >= 0 && ff < 8 && rr >= 0 && rr < 8 && b[rr * 8 + ff] == me) n += k;
    }
    return n;
}

static bool can_flip(const uint8_t *b, int sq, int me)
{
    if (b[sq]) return false;
    int them = 3 - me, f = sq & 7, r = sq >> 3;
    for (int d = 0; d < 8; d++) {
        int ff = f + D8[d][0], rr = r + D8[d][1], k = 0;
        while (ff >= 0 && ff < 8 && rr >= 0 && rr < 8 && b[rr * 8 + ff] == them) {
            k++;
            ff += D8[d][0];
            rr += D8[d][1];
        }
        if (k && ff >= 0 && ff < 8 && rr >= 0 && rr < 8 && b[rr * 8 + ff] == me) return true;
    }
    return false;
}

static int legal(const uint8_t *b, int me, uint8_t *sqs)
{
    int n = 0;
    for (int sq = 0; sq < 64; sq++) {
        if (can_flip(b, sq, me)) {
            if (sqs) sqs[n] = (uint8_t)sq;
            n++;
        }
    }
    return n;
}

static void judge(tab_rv_t *g)
{
    g->result = -1;
    if (legal(g->b, g->side + 1, NULL) || legal(g->b, 2 - g->side, NULL)) return;
    int bl = 0, wh = 0;
    for (int i = 0; i < 64; i++) {
        if (g->b[i] == 1) bl++;
        else if (g->b[i] == 2) wh++;
    }
    g->result = (int8_t)(bl > wh ? 0 : wh > bl ? 1 : -2);
}

int tab_rv_moves(const tab_rv_t *g, tab_move_t *out, int max)
{
    if (g->result != -1) return 0;
    uint8_t sq[64];
    int n = legal(g->b, g->side + 1, sq);
    if (!n && max > 0) {
        memset(&out[0], 0, sizeof out[0]);     /* a pass */
        return 1;
    }
    if (n > max) n = max;
    for (int i = 0; i < n; i++) {
        memset(&out[i], 0, sizeof out[i]);
        out[i].n = 1;
        out[i].step[0] = sq[i];
    }
    return n;
}

uint32_t tab_rv_apply(tab_rv_t *g, const tab_move_t *m)
{
    uint32_t ev = TB_EV_MOVE;
    if (m->n) {
        int sq = m->step[0], me = g->side + 1;
        uint8_t f[64];
        int n = tab_rv_flips(g->b, sq, me, f);
        for (int i = 0; i < n; i++) g->b[f[i]] = (uint8_t)me;
        g->b[sq] = (uint8_t)me;
        if (n) ev |= TB_EV_FLIP;
    } else {
        ev |= TB_EV_PASS;
    }
    g->side ^= 1;
    judge(g);
    if (g->result != -1) ev |= TB_EV_END;
    return ev;
}

/* ---- the machine's play ------------------------------------------------------------------ */

static const int16_t W[64] = {
    120, -25, 20, 6, 6, 20, -25, 120,
    -25, -45, -4, -3, -3, -4, -45, -25,
    20, -4, 12, 3, 3, 12, -4, 20,
    6, -3, 3, 2, 2, 3, -3, 6,
    6, -3, 3, 2, 2, 3, -3, 6,
    20, -4, 12, 3, 3, 12, -4, 20,
    -25, -45, -4, -3, -3, -4, -45, -25,
    120, -25, 20, 6, 6, 20, -25, 120,
};

#define RV_PLIES 48

typedef struct {
    uint8_t b[64], sq[64], f[64];
} rv_ply_t;

size_t tab_rv_scratch(void)
{
    return sizeof(rv_ply_t) * RV_PLIES;
}

typedef struct {
    tab_ai_t  *ai;
    rv_ply_t *ply;
    uint32_t  nodes;
    bool      abort;
} rs_t;

static int eval(const uint8_t *b, int me)
{
    int them = 3 - me, s = 0;
    for (int i = 0; i < 64; i++) {
        if (!b[i]) continue;
        int w = W[i];
        /* a corner taken makes its neighbours safe */
        if (w < 0) {
            int f = i & 7, r = i >> 3;
            int cf = f < 4 ? 0 : 7, cr = r < 4 ? 0 : 7;
            if (b[cr * 8 + cf]) w = 4;
        }
        s += b[i] == me ? w : -w;
    }
    int mm = legal(b, me, NULL), mt = legal(b, them, NULL);
    s += (mm - mt) * 8;
    return s;
}

static int search(rs_t *s, int ply, int me, int depth, int alpha, int beta, bool passed)
{
    s->nodes++;
    if ((s->nodes & 255) == 0 && s->ai->poll && s->ai->poll(s->ai)) s->abort = true;
    if (s->abort) return 0;
    const uint8_t *b = s->ply[ply].b;
    if (depth <= 0 || ply >= RV_PLIES - 1) return eval(b, me);
    uint8_t *sq = s->ply[ply].sq;
    int n = legal(b, me, sq);
    if (!n) {
        if (passed) {
            int mine = 0, them = 0;
            for (int i = 0; i < 64; i++) {
                if (b[i] == me) mine++;
                else if (b[i]) them++;
            }
            return (mine - them) * 1000;
        }
        memcpy(s->ply[ply + 1].b, b, 64);
        return -search(s, ply + 1, 3 - me, depth, -beta, -alpha, true);
    }
    /* the best squares first */
    for (int i = 1; i < n; i++) {
        uint8_t t = sq[i];
        int j = i - 1;
        while (j >= 0 && W[sq[j]] < W[t]) {
            sq[j + 1] = sq[j];
            j--;
        }
        sq[j + 1] = t;
    }
    int best = -1000000;
    uint8_t *c = s->ply[ply + 1].b, *f = s->ply[ply].f;
    for (int i = 0; i < n; i++) {
        memcpy(c, b, 64);
        int k = tab_rv_flips(c, sq[i], me, f);
        for (int j = 0; j < k; j++) c[f[j]] = (uint8_t)me;
        c[sq[i]] = (uint8_t)me;
        int v = -search(s, ply + 1, 3 - me, depth - 1, -beta, -alpha, false);
        if (s->abort) return 0;
        if (v > best) best = v;
        if (v > alpha) alpha = v;
        if (alpha >= beta) break;
    }
    return best;
}

/* depth, time, noise, and from how many empties it plays to the end */
static const struct { int depth, ms, noise, exact; } L[TB_LEVELS] = {
    { 1, 400, 40, 0 }, { 2, 700, 16, 0 }, { 4, 1500, 5, 8 }, { 6, 3000, 0, 10 }, { 8, 6000, 0, 12 },
};

uint32_t tab_rv_budget(int level)
{
    return (uint32_t)L[level < 1 ? 0 : level > TB_LEVELS ? TB_LEVELS - 1 : level - 1].ms;
}

int tab_rv_depth(int level)
{
    return L[level < 1 ? 0 : level > TB_LEVELS ? TB_LEVELS - 1 : level - 1].depth;
}

bool tab_rv_ai(const tab_rv_t *g, int level, tab_ai_t *ai, tab_move_t *out)
{
    if (level < 1) level = 1;
    if (level > TB_LEVELS) level = TB_LEVELS;
    if (g->result != -1 || !ai->scratch) return false;
    int me = g->side + 1;
    uint8_t sq[64];
    int n = legal(g->b, me, sq);
    memset(out, 0, sizeof *out);
    if (!n) return true;        /* a pass */
    int empties = 0;
    for (int i = 0; i < 64; i++) empties += g->b[i] == 0;
    rs_t s;
    memset(&s, 0, sizeof s);
    s.ai = ai;
    s.ply = (rv_ply_t *)ai->scratch;
    int maxd = L[level - 1].depth;
    if (empties <= L[level - 1].exact) maxd = empties;     /* to the end */
    uint32_t seed = ai->seed;
    int noise[64];
    for (int i = 0; i < n; i++) {
        noise[i] = L[level - 1].noise ? (int)(tab_xr(&seed) % (uint32_t)(2 * L[level - 1].noise + 1)) - L[level - 1].noise : 0;
    }
    int best = 0;
    for (int d = 1; d <= maxd; d++) {
        int bi = -1, bv = -2000000;
        for (int i = 0; i < n; i++) {
            uint8_t *c = s.ply[0].b, f[64];
            memcpy(c, g->b, 64);
            int k = tab_rv_flips(c, sq[i], me, f);
            for (int j = 0; j < k; j++) c[f[j]] = (uint8_t)me;
            c[sq[i]] = (uint8_t)me;
            int v = -search(&s, 0, 3 - me, d - 1, -2000000, 2000000, false) + noise[i];
            if (s.abort) break;
            if (v > bv) {
                bv = v;
                bi = i;
            }
        }
        if (s.abort) break;
        if (bi >= 0) best = bi;
        ai->depth = d;
        if (n == 1) break;
    }
    ai->nodes = s.nodes;
    out->n = 1;
    out->step[0] = sq[best];
    return true;
}
