/*
 * TABLERO - draughts, ours (de acá): 8 x 8, twelve men a side on the dark
 * squares, white first; a man steps forward diagonally and takes by
 * jumping, forward only; the king flies (any distance along a diagonal,
 * and takes from afar, landing on any empty square past the piece).
 * Taking is compulsory, and the capture that takes the most must be
 * chosen (then, among those, the one that takes the most kings).
 *
 * From P4OS's mesa (g_damas.c) with its default options and without the
 * international board. A piece taken stays on the board until the move
 * ends (it may not be jumped twice), and a man becomes a king only if it
 * ends its move on the last row. The side that cannot move loses; fifty
 * moves each of kings alone without a capture is a draw.
 *
 * The machine: alpha-beta with captures searched out past the horizon.
 * Each ply's move list lives in the scratch block (PSRAM): a list is
 * 96 moves of 15 bytes, far too much for the worker's stack twenty plies
 * deep.
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

#include "tab_game.h"

#include <string.h>

#ifndef N_
#define N_(s) s
#endif

enum { E = 0, WM = 1, WK = 2, BM = 3, BK = 4 };
#define WHITE(p) ((p) == WM || (p) == WK)
#define BLACK(p) ((p) == BM || (p) == BK)
#define KING(p) ((p) == WK || (p) == BK)
#define N 8

static bool dark(int sq)
{
    return ((sq / N) + (sq % N)) % 2 == 0;
}

void tab_dm_init(tab_dm_t *g)
{
    memset(g, 0, sizeof *g);
    for (int sq = 0; sq < N * N; sq++) {
        if (!dark(sq)) continue;
        int r = sq / N;
        g->b[sq] = r < 3 ? WM : r >= N - 3 ? BM : E;
    }
    g->result = -1;
}

/* ---- moves ------------------------------------------------------------------------- */

typedef struct {
    uint8_t path[TB_MAX_STEPS];
    uint8_t n;
    uint8_t taken, kings;
} dmv_t;

static const int DF[4] = { 1, -1, 1, -1 }, DR[4] = { 1, 1, -1, -1 };

static bool mine(const tab_dm_t *g, int p)
{
    return g->side ? BLACK(p) : WHITE(p);
}

static bool theirs(const tab_dm_t *g, int p)
{
    return g->side ? WHITE(p) : BLACK(p);
}

/* every capture sequence from sq, recursively; 'gone' marks pieces taken
 * (1) and the moving piece's own square (2) */
static void jumps(const tab_dm_t *g, int piece, int sq, uint8_t *gone, dmv_t *cur, dmv_t *out, int *nout, int max)
{
    int f = sq % N, r = sq / N;
    bool king = KING(piece);
    int fwd = g->side ? -1 : 1;
    for (int d = 0; d < 4; d++) {
        if (!king && DR[d] != fwd) continue;
        int ff = f + DF[d], rr = r + DR[d];
        if (king) {
            while (ff >= 0 && ff < N && rr >= 0 && rr < N && (g->b[rr * N + ff] == E || gone[rr * N + ff] == 2)) {
                ff += DF[d];
                rr += DR[d];
            }
        }
        if (ff < 0 || ff >= N || rr < 0 || rr >= N) continue;
        int over = rr * N + ff;
        if (!theirs(g, g->b[over]) || gone[over]) continue;
        int lf = ff + DF[d], lr = rr + DR[d];
        while (lf >= 0 && lf < N && lr >= 0 && lr < N) {
            int land = lr * N + lf;
            if (g->b[land] != E && gone[land] != 2) break;
            if (cur->n >= TB_MAX_STEPS) break;
            gone[over] = 1;
            cur->path[cur->n++] = (uint8_t)land;
            cur->taken++;
            if (KING(g->b[over])) cur->kings++;
            int before = *nout;
            jumps(g, piece, land, gone, cur, out, nout, max);
            if (*nout == before && *nout < max) out[(*nout)++] = *cur;
            if (KING(g->b[over])) cur->kings--;
            cur->taken--;
            cur->n--;
            gone[over] = 0;
            if (!king) break;
            lf += DF[d];
            lr += DR[d];
        }
    }
}

static int gen(const tab_dm_t *g, dmv_t *out, int max)
{
    int k = 0;
    uint8_t gone[N * N];
    memset(gone, 0, sizeof gone);
    for (int sq = 0; sq < N * N; sq++) {
        if (!mine(g, g->b[sq])) continue;
        dmv_t cur;
        memset(&cur, 0, sizeof cur);
        cur.path[0] = (uint8_t)sq;
        cur.n = 1;
        gone[sq] = 2;
        jumps(g, g->b[sq], sq, gone, &cur, out, &k, max);
        gone[sq] = 0;
    }
    if (k) {
        /* the most, then the most kings */
        int best = 0, bk = 0;
        for (int i = 0; i < k; i++) {
            if (out[i].taken > best) best = out[i].taken;
        }
        for (int i = 0; i < k; i++) {
            if (out[i].taken == best && out[i].kings > bk) bk = out[i].kings;
        }
        int m = 0;
        for (int i = 0; i < k; i++) {
            if (out[i].taken == best && out[i].kings == bk) out[m++] = out[i];
        }
        k = m;
        /* the same landings twice (a king's routes): once */
        m = 0;
        for (int i = 0; i < k; i++) {
            bool dup = false;
            for (int j = 0; j < m && !dup; j++) {
                dup = out[j].n == out[i].n && !memcmp(out[j].path, out[i].path, out[i].n);
            }
            if (!dup) out[m++] = out[i];
        }
        return m;
    }
    int fwd = g->side ? -1 : 1;
    for (int sq = 0; sq < N * N && k < max; sq++) {
        int p = g->b[sq];
        if (!mine(g, p)) continue;
        int f = sq % N, r = sq / N;
        for (int d = 0; d < 4; d++) {
            if (!KING(p) && DR[d] != fwd) continue;
            int ff = f + DF[d], rr = r + DR[d];
            while (ff >= 0 && ff < N && rr >= 0 && rr < N && g->b[rr * N + ff] == E && k < max) {
                dmv_t *o = &out[k++];
                memset(o, 0, sizeof *o);
                o->path[0] = (uint8_t)sq;
                o->path[1] = (uint8_t)(rr * N + ff);
                o->n = 2;
                if (!KING(p)) break;
                ff += DF[d];
                rr += DR[d];
            }
        }
    }
    return k;
}

static void make(tab_dm_t *g, const uint8_t *path, int np)
{
    int from = path[0], sq = from;
    int p = g->b[from];
    bool took = false;
    for (int i = 1; i < np; i++) {
        int to = path[i];
        int df = (to % N) > (sq % N) ? 1 : -1, dr = (to / N) > (sq / N) ? 1 : -1;
        for (int c = sq + dr * N + df; c != to; c += dr * N + df) {
            if (g->b[c] != E) {
                g->b[c] = E;
                took = true;
            }
        }
        sq = to;
    }
    g->b[from] = E;
    int last = g->side ? 0 : N - 1;
    if (!KING(p) && sq / N == last) p = g->side ? BK : WK;
    g->b[sq] = (uint8_t)p;
    g->quiet = took || !KING(g->b[sq]) ? 0 : (uint8_t)(g->quiet < 250 ? g->quiet + 1 : 250);
    g->side ^= 1;
}

static void judge(tab_dm_t *g)
{
    dmv_t ms[2];
    g->result = -1;
    g->why = 0;
    if (!gen(g, ms, 1)) {
        g->result = (int8_t)(g->side ^ 1);
        g->why = 1;
    } else if (g->quiet >= 100) {
        g->result = -2;
        g->why = 2;
    }
}

bool tab_dm_must_take(const tab_dm_t *g)
{
    dmv_t ms[1];
    return gen(g, ms, 1) && ms[0].taken > 0;
}

int tab_dm_moves(const tab_dm_t *g, tab_move_t *out, int max)
{
    if (g->result != -1) return 0;
    dmv_t ms[TB_MAX_MOVES];
    int n = gen(g, ms, max < TB_MAX_MOVES ? max : TB_MAX_MOVES);
    for (int i = 0; i < n; i++) {
        memset(&out[i], 0, sizeof out[i]);
        out[i].n = ms[i].n;
        memcpy(out[i].step, ms[i].path, ms[i].n);
    }
    return n;
}

uint32_t tab_dm_apply(tab_dm_t *g, const tab_move_t *m)
{
    int before = 0, after = 0;
    for (int i = 0; i < N * N; i++) before += g->b[i] != E;
    int p = g->b[m->step[0]];
    make(g, m->step, m->n);
    for (int i = 0; i < N * N; i++) after += g->b[i] != E;
    uint32_t ev = TB_EV_MOVE;
    if (after < before) ev |= TB_EV_CAPTURE;
    if (!KING(p) && KING(g->b[m->step[m->n - 1]])) ev |= TB_EV_PROMOTE;
    judge(g);
    if (g->result != -1) ev |= TB_EV_END;
    return ev;
}

/* ---- the machine's play ------------------------------------------------------------------- */

#define DM_PLIES 32
#define DM_LIST  80

size_t tab_dm_scratch(void)
{
    return sizeof(dmv_t) * DM_LIST * DM_PLIES;
}

typedef struct {
    tab_ai_t *ai;
    dmv_t   *ms;            /* DM_LIST moves for each ply */
    uint32_t nodes;
    bool     abort;
} dsr_t;

static int eval(const tab_dm_t *g)
{
    int s = 0;
    for (int sq = 0; sq < N * N; sq++) {
        int p = g->b[sq];
        if (p == E) continue;
        int r = sq / N, f = sq % N;
        int c = (f > 0 && f < N - 1 ? 4 : 0) + (r > 1 && r < N - 2 ? 3 : 0);
        int v;
        if (p == WM) v = 100 + r * 6 + c + (r == 0 ? 8 : 0);
        else if (p == BM) v = 100 + (N - 1 - r) * 6 + c + (r == N - 1 ? 8 : 0);
        else v = 280 + c * 2;
        s += WHITE(p) ? v : -v;
    }
    return g->side ? -s : s;
}

static int search(dsr_t *s, const tab_dm_t *g, int depth, int alpha, int beta, int ply)
{
    s->nodes++;
    if ((s->nodes & 255) == 0 && s->ai->poll && s->ai->poll(s->ai)) s->abort = true;
    if (s->abort) return 0;
    if (ply >= DM_PLIES) return eval(g);
    dmv_t *ms = s->ms + ply * DM_LIST;
    int n = gen(g, ms, DM_LIST);
    if (!n) return -20000 + ply;
    bool capture = ms[0].taken > 0;
    /* captures go on whatever the depth: the position is not quiet */
    if (depth <= 0 && !capture) return eval(g);
    if (depth <= -6) return eval(g);
    if (g->quiet >= 100) return 0;
    int best = -30000;
    for (int i = 0; i < n; i++) {
        tab_dm_t c = *g;
        make(&c, ms[i].path, ms[i].n);
        int v = -search(s, &c, depth - 1, -beta, -alpha, ply + 1);
        if (s->abort) return 0;
        if (v > best) best = v;
        if (v > alpha) alpha = v;
        if (alpha >= beta) break;
    }
    return best;
}

static const struct { int depth, ms, noise; } L[TB_LEVELS] = {
    { 1, 400, 90 }, { 2, 700, 40 }, { 4, 1500, 12 }, { 7, 3000, 0 }, { 10, 6000, 0 },
};

uint32_t tab_dm_budget(int level)
{
    return (uint32_t)L[level < 1 ? 0 : level > TB_LEVELS ? TB_LEVELS - 1 : level - 1].ms;
}

int tab_dm_depth(int level)
{
    return L[level < 1 ? 0 : level > TB_LEVELS ? TB_LEVELS - 1 : level - 1].depth;
}

bool tab_dm_ai(const tab_dm_t *g, int level, tab_ai_t *ai, tab_move_t *out)
{
    if (level < 1) level = 1;
    if (level > TB_LEVELS) level = TB_LEVELS;
    if (g->result != -1 || !ai->scratch) return false;
    dsr_t s;
    memset(&s, 0, sizeof s);
    s.ai = ai;
    s.ms = (dmv_t *)ai->scratch;
    /* the root's list is ply 0's; the search starts at ply 1 */
    dmv_t *ms = s.ms;
    int n = gen(g, ms, DM_LIST);
    if (!n) return false;
    uint32_t seed = ai->seed;
    int noise[DM_LIST];
    for (int i = 0; i < n; i++) {
        noise[i] = L[level - 1].noise ? (int)(tab_xr(&seed) % (uint32_t)(2 * L[level - 1].noise + 1)) - L[level - 1].noise
                                      : (int)(tab_xr(&seed) % 3);
    }
    int best = 0, depth_done = 0;
    for (int d = 1; d <= L[level - 1].depth; d++) {
        int bi = -1, bv = -40000;
        for (int i = 0; i < n; i++) {
            tab_dm_t c = *g;
            make(&c, ms[i].path, ms[i].n);
            int v = -search(&s, &c, d - 1, -30000, 30000, 1);
            if (s.abort) break;
            v += noise[i];
            if (v > bv) {
                bv = v;
                bi = i;
            }
        }
        if (s.abort) break;
        if (bi >= 0) best = bi;
        depth_done = d;
        if (n == 1) break;
    }
    ai->nodes = s.nodes;
    ai->depth = depth_done;
    memset(out, 0, sizeof *out);
    out->n = ms[best].n;
    memcpy(out->step, ms[best].path, ms[best].n);
    return true;
}
