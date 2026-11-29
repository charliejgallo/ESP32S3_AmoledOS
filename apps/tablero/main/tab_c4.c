/*
 * TABLERO - four in a row: seven columns of six, a disc dropped in a
 * column falls to the lowest free place; four of one colour in a line
 * (across, up or slanting) wins, a full board is a draw. Red first.
 *
 * From P4OS's mesa (g_cuatro.c). The board is two bitboards (a column is
 * seven bits: six places and one spare on top, so a line never wraps),
 * searched by negamax with alpha-beta and a transposition table, the
 * middle columns first and the moves that lose at once left out. When the
 * search reaches the end of the game the move is perfect.
 *
 * Only constant shifts: a 64-bit shift by a variable is a call
 * (__ashldi3) that the firmware's symbol table does not lend.
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

#include "tab_game.h"

#include <string.h>

static uint64_t s_bottom[C4W], s_col[C4W], s_top[C4W], s_board;

static void tables(void)
{
    if (s_col[0]) return;
    uint64_t b = 1;
    for (int c = 0; c < C4W; c++) {
        s_bottom[c] = b;
        uint64_t col = 0, x = b;
        for (int r = 0; r < C4H; r++) {
            col |= x;
            if (r == C4H - 1) s_top[c] = x;
            x <<= 1;
        }
        s_col[c] = col;
        s_board |= col;
        b <<= 7;
    }
}

static bool four(uint64_t p)
{
    uint64_t m = p & (p >> 7);
    if (m & (m >> 14)) return true;
    m = p & (p >> 6);
    if (m & (m >> 12)) return true;
    m = p & (p >> 8);
    if (m & (m >> 16)) return true;
    m = p & (p >> 1);
    if (m & (m >> 2)) return true;
    return false;
}

void tab_c4_init(tab_c4_t *g)
{
    tables();
    memset(g, 0, sizeof *g);
    g->result = -1;
}

int tab_c4_moves(const tab_c4_t *g, tab_move_t *out, int max)
{
    if (g->result != -1) return 0;
    int n = 0;
    for (int c = 0; c < C4W && n < max; c++) {
        if (g->height[c] >= C4H) continue;
        memset(&out[n], 0, sizeof out[n]);
        out[n].n = 1;
        out[n].step[0] = (uint8_t)(g->height[c] * C4W + c);
        n++;
    }
    return n;
}

static void find_win(tab_c4_t *g, int who)
{
    static const int D[4][2] = { { 1, 0 }, { 0, 1 }, { 1, 1 }, { 1, -1 } };
    for (int r = 0; r < C4H; r++) {
        for (int c = 0; c < C4W; c++) {
            for (int d = 0; d < 4; d++) {
                int k = 0;
                for (; k < 4; k++) {
                    int rr = r + D[d][1] * k, cc = c + D[d][0] * k;
                    if (rr < 0 || rr >= C4H || cc < 0 || cc >= C4W || g->owner[rr * C4W + cc] != who) break;
                    g->win[k] = (uint8_t)(rr * C4W + cc);
                }
                if (k == 4) return;
            }
        }
    }
}

uint32_t tab_c4_apply(tab_c4_t *g, const tab_move_t *m)
{
    tables();
    int c = m->step[0] % C4W;
    int r = g->height[c];
    uint64_t bit = (g->mask + s_bottom[c]) & s_col[c];
    g->pos ^= g->mask;                  /* now the other side's, before the disc goes in */
    g->mask |= bit;
    uint64_t mine = g->pos ^ g->mask;   /* the mover's discs, the new one included */
    g->height[c]++;
    g->owner[r * C4W + c] = (uint8_t)(g->side + 1);
    g->moves++;
    uint32_t ev = TB_EV_MOVE;
    if (four(mine)) {
        g->result = (int8_t)g->side;
        find_win(g, g->side + 1);
        ev |= TB_EV_END;
    } else if (g->moves >= C4W * C4H) {
        g->result = -2;
        ev |= TB_EV_END;
    }
    g->side ^= 1;
    return ev;
}

/* ---- the machine's play ------------------------------------------------------------------ */

typedef struct {
    uint32_t key;
    int8_t   val;
    uint8_t  depth, flag, move;
} c4tt_t;

size_t tab_c4_scratch(void)
{
    return sizeof(c4tt_t) * TB_C4_TT_N;
}

typedef struct {
    tab_ai_t *ai;
    c4tt_t  *tt;
    uint32_t nodes;
    bool     abort;
} cs_t;

static const int ORDER[C4W] = { 3, 2, 4, 1, 5, 0, 6 };

/* places that would make four for the discs p */
static uint64_t winning_spots(uint64_t p, uint64_t mask)
{
    uint64_t r = (p << 1) & (p << 2) & (p << 3);
    uint64_t t;
    t = (p << 7) & (p << 14);
    r |= t & (p << 21);
    r |= t & (p >> 7);
    t = (p >> 7) & (p >> 14);
    r |= t & (p << 7);
    r |= t & (p >> 21);
    t = (p << 6) & (p << 12);
    r |= t & (p << 18);
    r |= t & (p >> 6);
    t = (p >> 6) & (p >> 12);
    r |= t & (p << 6);
    r |= t & (p >> 18);
    t = (p << 8) & (p << 16);
    r |= t & (p << 24);
    r |= t & (p >> 8);
    t = (p >> 8) & (p >> 16);
    r |= t & (p << 8);
    r |= t & (p >> 24);
    return r & (s_board ^ mask);
}

static int popcount64(uint64_t x)
{
    uint32_t a = (uint32_t)x, b = (uint32_t)(x >> 32);
    int n = 0;
    while (a) {
        a &= a - 1;
        n++;
    }
    while (b) {
        b &= b - 1;
        n++;
    }
    return n;
}

static int heur(uint64_t pos, uint64_t mask)
{
    uint64_t opp = pos ^ mask;
    int s = popcount64(winning_spots(pos, mask)) * 4 - popcount64(winning_spots(opp, mask)) * 4;
    s += popcount64(pos & s_col[3]) - popcount64(opp & s_col[3]);
    if (s > 40) s = 40;
    if (s < -40) s = -40;
    return s;
}

/* the value for the side to move: +100 - plies for a win, 0 a draw, a guess between */
static int negamax(cs_t *s, uint64_t pos, uint64_t mask, int moves, int depth, int alpha, int beta)
{
    s->nodes++;
    if ((s->nodes & 511) == 0 && s->ai->poll && s->ai->poll(s->ai)) s->abort = true;
    if (s->abort) return 0;
    if (moves >= C4W * C4H) return 0;
    for (int c = 0; c < C4W; c++) {
        if (mask & s_top[c]) continue;
        uint64_t nb = (mask + s_bottom[c]) & s_col[c];
        if (four(pos | nb)) return 100 - moves;
    }
    if (depth <= 0) return heur(pos, mask);
    uint32_t key = (uint32_t)((pos + mask) ^ ((pos + mask) >> 32)) * 2654435761u;
    key ^= (uint32_t)((pos + mask) >> 40);
    c4tt_t *e = &s->tt[(key >> 7) & (TB_C4_TT_N - 1)];
    int ttm = -1;
    if (e->key == key) {
        ttm = e->move;
        if (e->depth >= depth) {
            if (e->flag == 0) return e->val;
            if (e->flag == 1 && e->val >= beta) return e->val;
            if (e->flag == 2 && e->val <= alpha) return e->val;
        }
    }
    int a0 = alpha, best = -1000, bm = -1;
    uint64_t opp_wins = winning_spots(pos ^ mask, mask);
    int order[C4W], no = 0;
    if (ttm >= 0 && ttm < C4W) order[no++] = ttm;
    for (int i = 0; i < C4W; i++) {
        if (ORDER[i] != ttm) order[no++] = ORDER[i];
    }
    for (int i = 0; i < no; i++) {
        int c = order[i];
        if (mask & s_top[c]) continue;
        uint64_t nb = (mask + s_bottom[c]) & s_col[c];
        /* the other side wins on the place right above: losing at once */
        if (opp_wins & (nb << 1)) {
            if (best < -(100 - moves - 2)) {
                best = -(100 - moves - 2);
                if (bm < 0) bm = c;
            }
            continue;
        }
        int v = -negamax(s, pos ^ mask, mask | nb, moves + 1, depth - 1, -beta, -alpha);
        if (s->abort) return 0;
        if (v > best) {
            best = v;
            bm = c;
        }
        if (v > alpha) alpha = v;
        if (alpha >= beta) break;
    }
    if (bm < 0) return best;
    e->key = key;
    e->val = (int8_t)(best > 127 ? 127 : best < -127 ? -127 : best);
    e->depth = (uint8_t)depth;
    e->move = (uint8_t)bm;
    e->flag = best <= a0 ? 2 : best >= beta ? 1 : 0;
    return best;
}

/* depth, time and noise by level: the low ones look shallow and blur the
 * root's values, so they play a plausible move a bit worse, not a random one */
static const struct { int depth, ms, noise; } L[TB_LEVELS] = {
    { 1, 400, 30 }, { 3, 700, 12 }, { 6, 1500, 4 }, { 9, 3000, 0 }, { 14, 6000, 0 },
};

uint32_t tab_c4_budget(int level)
{
    return (uint32_t)L[level < 1 ? 0 : level > TB_LEVELS ? TB_LEVELS - 1 : level - 1].ms;
}

int tab_c4_depth(int level)
{
    return L[level < 1 ? 0 : level > TB_LEVELS ? TB_LEVELS - 1 : level - 1].depth;
}

bool tab_c4_ai(const tab_c4_t *g, int level, tab_ai_t *ai, tab_move_t *out)
{
    if (level < 1) level = 1;
    if (level > TB_LEVELS) level = TB_LEVELS;
    tables();
    if (g->result != -1 || !ai->scratch) return false;
    cs_t s;
    memset(&s, 0, sizeof s);
    s.ai = ai;
    s.tt = (c4tt_t *)ai->scratch;
    memset(s.tt, 0, tab_c4_scratch());
    uint32_t seed = ai->seed;
    int noise[C4W];
    for (int c = 0; c < C4W; c++) {
        noise[c] = L[level - 1].noise ? (int)(tab_xr(&seed) % (uint32_t)(2 * L[level - 1].noise + 1)) - L[level - 1].noise : 0;
    }
    int best = -1;
    int left = C4W * C4H - g->moves;
    for (int d = 1; d <= L[level - 1].depth && d <= left; d++) {
        int bc = -1, bv = -10000;
        for (int i = 0; i < C4W; i++) {
            int c = ORDER[i];
            if (g->height[c] >= C4H) continue;
            uint64_t nb = (g->mask + s_bottom[c]) & s_col[c];
            int v;
            if (four(g->pos | nb)) v = 1000;
            else v = -negamax(&s, g->pos ^ g->mask, g->mask | nb, g->moves + 1, d - 1, -10000, 10000);
            if (s.abort) break;
            if (v > -50 && v < 50) v += noise[c];       /* noise only where nothing is decided */
            if (v > bv) {
                bv = v;
                bc = c;
            }
        }
        if (s.abort) break;
        best = bc;
        ai->depth = d;
        if (bv >= 50 || bv <= -50) break;
    }
    if (best < 0) {
        for (int i = 0; i < C4W; i++) {
            if (g->height[ORDER[i]] < C4H) {
                best = ORDER[i];
                break;
            }
        }
    }
    ai->nodes = s.nodes;
    memset(out, 0, sizeof *out);
    out->n = 1;
    out->step[0] = (uint8_t)(g->height[best] * C4W + best);
    return true;
}
