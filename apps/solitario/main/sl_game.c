/*
 * SOLITARIO - the rules. See sl_game.h.
 */
#include "sl_game.h"

#include <stdlib.h>
#include <string.h>

#ifndef N_
#define N_(s) (s)
#endif

const char *const sl_mode_name[SL_NMODES] = {
    N_("TriPeaks"),
    N_("Golf"),
    N_("FreeCell"),
    N_("Pirámide"),
};

/* xorshift32, never zero */
uint32_t sl_rand(uint32_t *s)
{
    uint32_t x = *s ? *s : 0x9E3779B9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

/* --- the log ---------------------------------------------------------------- */

static void log_op(sl_game_t *g, int op, int a, int b, int n)
{
    if (g->nops >= g->ops_cap) {
        uint32_t cap = g->ops_cap ? g->ops_cap * 2 : 1024;     /* 4 KB: PSRAM */
        sl_op_t *o = (sl_op_t *)realloc(g->ops, cap * sizeof *o);
        if (!o) {
            g->oom = true;
            return;
        }
        g->ops = o;
        g->ops_cap = cap;
    }
    g->ops[g->nops++] = (sl_op_t){ (uint8_t)op, (uint8_t)a, (uint8_t)b, (uint8_t)n };
}

static void raw_move(sl_game_t *g, int a, int b, int n)
{
    memmove(&g->pc[b][g->pn[b]], &g->pc[a][g->pn[a] - n], (size_t)n);
    g->pn[a] = (uint8_t)(g->pn[a] - n);
    g->pn[b] = (uint8_t)(g->pn[b] + n);
}

static void op_move(sl_game_t *g, int a, int b, int n)
{
    if (n <= 0 || n > g->pn[a] || g->pn[b] + n > SL_PILE_MAX) {
        return;
    }
    raw_move(g, a, b, n);
    log_op(g, SL_OP_MOVE, a, b, n);
}

static void op_flip(sl_game_t *g, int p)
{
    int c = sl_top(g, p);
    if (c < 0) {
        return;
    }
    g->up[c] ^= 1;
    log_op(g, SL_OP_FLIP, p, 0, 0);
}

/* --- the deal --------------------------------------------------------------- */

static int add_pile(sl_game_t *g, int type)
{
    int p = g->npiles++;
    g->ptype[p] = (uint8_t)type;
    g->pn[p] = 0;
    g->cover[p][0] = g->cover[p][1] = -1;
    return p;
}

static void put(sl_game_t *g, int p, int card, bool up)
{
    g->pc[p][g->pn[p]++] = (uint8_t)card;
    g->up[card] = up;
}

void sl_free(sl_game_t *g)
{
    free(g->ops);
    free(g->recs);
    g->ops = NULL;
    g->recs = NULL;
    g->nops = g->ops_cap = g->nrecs = g->recs_cap = 0;
}

static bool vegas(const sl_game_t *g)
{
    return g->scoring == SL_SC_VEGAS;
}

bool sl_new(sl_game_t *g, int mode, uint32_t seed, const sl_opts_t *o)
{
    sl_op_t  *ops  = g->ops;
    sl_rec_t *recs = g->recs;
    uint32_t  oc = g->ops_cap, rc = g->recs_cap;
    memset(g, 0, sizeof *g);
    g->ops = ops;
    g->recs = recs;
    g->ops_cap = oc;
    g->recs_cap = rc;

    if (mode < 0 || mode >= SL_NMODES) {
        mode = SL_M_TRIPEAKS;
    }
    g->mode = (uint8_t)mode;
    g->seed = seed;
    g->scoring = o ? o->scoring : SL_SC_STANDARD;
    g->stock = g->waste = g->discard = -1;
    g->passes_max = -1;
    if (o && o->limited) {
        g->passes_max = 3;
    }
    g->passes = 1;

    g->ncards = 52;
    for (int i = 0; i < 52; i++) {
        g->suit[i] = (uint8_t)(i / 13);
        g->rank[i] = (uint8_t)(i % 13);
    }
    g->score = vegas(g) ? -52 : 0;

    /* P4OS's shuffle, to the bit: its solved seeds deal the same hands */
    uint8_t deck[SL_MAXCARDS];
    for (int i = 0; i < g->ncards; i++) {
        deck[i] = (uint8_t)i;
    }
    uint32_t s = seed * 2654435761u + 0x6D2B79F5u;
    for (int i = 0; i < 8; i++) {
        sl_rand(&s);
    }
    for (int i = g->ncards - 1; i > 0; i--) {
        int j = (int)(sl_rand(&s) % (uint32_t)(i + 1));
        uint8_t t = deck[i];
        deck[i] = deck[j];
        deck[j] = t;
    }
    int k = 0;

    switch (mode) {
    case SL_M_FREECELL: {
        g->cell0 = (uint8_t)g->npiles;
        g->ncell = 4;
        for (int i = 0; i < 4; i++) add_pile(g, SL_P_CELL);
        g->found0 = (uint8_t)g->npiles;
        g->nfound = 4;
        for (int i = 0; i < 4; i++) add_pile(g, SL_P_FOUND);
        g->tab0 = (uint8_t)g->npiles;
        g->ntab = 8;
        for (int i = 0; i < 8; i++) add_pile(g, SL_P_TABLEAU);
        for (int i = 0; i < 52; i++) put(g, g->tab0 + i % 8, deck[k++], true);
        break;
    }
    case SL_M_PYRAMID: {
        g->stock = (int8_t)add_pile(g, SL_P_STOCK);
        g->waste = (int8_t)add_pile(g, SL_P_WASTE);
        g->discard = (int8_t)add_pile(g, SL_P_DISCARD);
        g->slot0 = (uint8_t)g->npiles;
        g->nslot = 28;
        for (int i = 0; i < 28; i++) add_pile(g, SL_P_SLOT);
        for (int r = 0; r < 7; r++) {
            for (int c = 0; c <= r; c++) {
                int sl = g->slot0 + r * (r + 1) / 2 + c;
                if (r < 6) {
                    g->cover[sl][0] = (int8_t)(g->slot0 + (r + 1) * (r + 2) / 2 + c);
                    g->cover[sl][1] = (int8_t)(g->cover[sl][0] + 1);
                }
                put(g, sl, deck[k++], true);
            }
        }
        while (k < g->ncards) put(g, g->stock, deck[k++], false);
        break;
    }
    case SL_M_TRIPEAKS: {
        g->stock = (int8_t)add_pile(g, SL_P_STOCK);
        g->waste = (int8_t)add_pile(g, SL_P_WASTE);
        g->slot0 = (uint8_t)g->npiles;
        g->nslot = 28;
        for (int i = 0; i < 28; i++) add_pile(g, SL_P_SLOT);
        int s0 = g->slot0;
        for (int p = 0; p < 3; p++) {               /* the peaks */
            g->cover[s0 + p][0] = (int8_t)(s0 + 3 + 2 * p);
            g->cover[s0 + p][1] = (int8_t)(s0 + 4 + 2 * p);
        }
        for (int q = 0; q < 6; q++) {               /* the second row */
            int p = q / 2, j = 3 * p + (q & 1);
            g->cover[s0 + 3 + q][0] = (int8_t)(s0 + 9 + j);
            g->cover[s0 + 3 + q][1] = (int8_t)(s0 + 10 + j);
        }
        for (int j = 0; j < 9; j++) {               /* the third */
            g->cover[s0 + 9 + j][0] = (int8_t)(s0 + 18 + j);
            g->cover[s0 + 9 + j][1] = (int8_t)(s0 + 19 + j);
        }
        for (int i = 0; i < 28; i++) put(g, s0 + i, deck[k++], i >= 18);
        while (k < g->ncards - 1) put(g, g->stock, deck[k++], false);
        put(g, g->waste, deck[k++], true);
        break;
    }
    case SL_M_GOLF: {
        g->stock = (int8_t)add_pile(g, SL_P_STOCK);
        g->waste = (int8_t)add_pile(g, SL_P_WASTE);
        g->tab0 = (uint8_t)g->npiles;
        g->ntab = 7;
        for (int i = 0; i < 7; i++) add_pile(g, SL_P_TABLEAU);
        for (int r = 0; r < 5; r++) {
            for (int c = 0; c < 7; c++) put(g, g->tab0 + c, deck[k++], true);
        }
        while (k < g->ncards - 1) put(g, g->stock, deck[k++], false);
        put(g, g->waste, deck[k++], true);
        break;
    }
    }
    return true;
}

/* --- small rules ------------------------------------------------------------ */

bool sl_slot_free(const sl_game_t *g, int p)
{
    for (int i = 0; i < 2; i++) {
        int c = g->cover[p][i];
        if (c >= 0 && g->pn[c]) {
            return false;
        }
    }
    return true;
}

/* FreeCell: may 'lo' lie on 'hi' in a column */
static bool builds_on(const sl_game_t *g, int lo, int hi)
{
    return g->rank[hi] == g->rank[lo] + 1 && sl_red(g, hi) != sl_red(g, lo);
}

static int count_empty(const sl_game_t *g, int p0, int n, int except)
{
    int e = 0;
    for (int i = 0; i < n; i++) {
        if (p0 + i != except && !g->pn[p0 + i]) {
            e++;
        }
    }
    return e;
}

/* FreeCell: how many cards can move at once onto 'to' */
static int fc_capacity(const sl_game_t *g, int from, int to)
{
    int cells = count_empty(g, g->cell0, g->ncell, -1);
    int cols  = count_empty(g, g->tab0, g->ntab, from);
    if (!g->pn[to]) {
        cols--;
    }
    if (cols < 0) {
        cols = 0;
    }
    return (cells + 1) << cols;
}

bool sl_can_pick(const sl_game_t *g, int p, int idx)
{
    if (p < 0 || p >= g->npiles || idx < 0 || idx >= g->pn[p]) {
        return false;
    }
    int top = g->pn[p] - 1;
    int c = g->pc[p][idx];
    if (!g->up[c]) {
        return false;
    }
    switch (g->ptype[p]) {
    case SL_P_TABLEAU:
        if (g->mode == SL_M_GOLF) {
            return idx == top;
        }
        for (int i = idx; i < top; i++) {
            if (!builds_on(g, g->pc[p][i + 1], g->pc[p][i])) {
                return false;
            }
        }
        return true;
    case SL_P_WASTE:
        return idx == top && g->mode == SL_M_PYRAMID;
    case SL_P_FOUND:
    case SL_P_CELL:
        return idx == top;
    case SL_P_SLOT:
        return sl_slot_free(g, p);
    default:
        return false;
    }
}

static int pair_sum_ok(const sl_game_t *g, int a, int b)
{
    return g->rank[a] + g->rank[b] == 11;
}

bool sl_drop_move(const sl_game_t *g, int p, int idx, int to, sl_move_t *m)
{
    if (p == to || to < 0 || to >= g->npiles || !sl_can_pick(g, p, idx)) {
        return false;
    }
    int n = g->pn[p] - idx;
    int c = g->pc[p][idx];
    int t = sl_top(g, to);
    sl_move_t mv = { SL_MV_MOVE, (uint8_t)p, (uint8_t)to, (uint8_t)n };

    if (g->mode == SL_M_PYRAMID) {
        if (n != 1) {
            return false;
        }
        if (g->rank[c] == 12) {
            if (to != g->discard) {
                return false;
            }
            mv = (sl_move_t){ SL_MV_PAIR, (uint8_t)p, 255, 1 };
        } else {
            bool avail = (g->ptype[to] == SL_P_SLOT && g->pn[to] && sl_slot_free(g, to)) ||
                         (to == g->waste && t >= 0);
            if (!avail || !pair_sum_ok(g, c, t)) {
                return false;
            }
            mv = (sl_move_t){ SL_MV_PAIR, (uint8_t)p, (uint8_t)to, 2 };
        }
        if (m) *m = mv;
        return true;
    }

    switch (g->ptype[to]) {
    case SL_P_TABLEAU:
        if (g->mode == SL_M_GOLF) {
            return false;
        }
        if (t >= 0 && (!g->up[t] || !builds_on(g, c, t))) {
            return false;
        }
        if (n > fc_capacity(g, p, to)) {
            return false;
        }
        break;
    case SL_P_FOUND:
        if (n != 1) {
            return false;
        }
        if (t < 0 ? g->rank[c] != 0 : (g->suit[t] != g->suit[c] || g->rank[c] != g->rank[t] + 1)) {
            return false;
        }
        break;
    case SL_P_CELL:
        if (n != 1 || t >= 0) {
            return false;
        }
        break;
    case SL_P_WASTE:
        if ((g->mode != SL_M_TRIPEAKS && g->mode != SL_M_GOLF) || n != 1 || t < 0) {
            return false;
        } else {
            int d = (int)g->rank[c] - (int)g->rank[t];
            if (d < 0) d = -d;
            if (!(d == 1 || (g->mode == SL_M_TRIPEAKS && d == 12))) {
                return false;
            }
        }
        break;
    default:
        return false;
    }
    if (m) *m = mv;
    return true;
}

bool sl_stock_move(const sl_game_t *g, sl_move_t *m)
{
    if (g->stock < 0) {
        return false;
    }
    if (g->pn[g->stock]) {
        if (m) *m = (sl_move_t){ SL_MV_DRAW, (uint8_t)g->stock, 0, 0 };
        return true;
    }
    if (g->waste >= 0 && g->pn[g->waste] && g->mode == SL_M_PYRAMID &&
        (g->passes_max < 0 || g->passes < g->passes_max)) {
        if (m) *m = (sl_move_t){ SL_MV_REDEAL, (uint8_t)g->waste, (uint8_t)g->stock, 0 };
        return true;
    }
    return false;
}

/* --- every move --------------------------------------------------------------- */

static void push(sl_move_t *out, int *n, int max, sl_move_t m)
{
    if (*n < max) {
        out[(*n)++] = m;
    }
}

int sl_moves(const sl_game_t *g, sl_move_t *out, int max)
{
    int n = 0;
    sl_move_t m;

    if (g->mode == SL_M_PYRAMID) {
        int av[32], na = 0;
        for (int i = 0; i < g->nslot; i++) {
            int p = g->slot0 + i;
            if (g->pn[p] && sl_slot_free(g, p)) av[na++] = p;
        }
        if (g->pn[g->waste]) av[na++] = g->waste;
        for (int i = 0; i < na; i++) {
            int a = sl_top(g, av[i]);
            if (g->rank[a] == 12) {
                push(out, &n, max, (sl_move_t){ SL_MV_PAIR, (uint8_t)av[i], 255, 1 });
                continue;
            }
            for (int j = i + 1; j < na; j++) {
                if (pair_sum_ok(g, a, sl_top(g, av[j]))) {
                    push(out, &n, max, (sl_move_t){ SL_MV_PAIR, (uint8_t)av[i], (uint8_t)av[j], 2 });
                }
            }
        }
        if (sl_stock_move(g, &m)) push(out, &n, max, m);
        return n;
    }

    if (g->mode == SL_M_TRIPEAKS || g->mode == SL_M_GOLF) {
        int p0 = g->mode == SL_M_GOLF ? g->tab0 : g->slot0;
        int np = g->mode == SL_M_GOLF ? g->ntab : g->nslot;
        for (int i = 0; i < np; i++) {
            int p = p0 + i;
            if (g->pn[p] && sl_drop_move(g, p, g->pn[p] - 1, g->waste, &m)) push(out, &n, max, m);
        }
        if (sl_stock_move(g, &m)) push(out, &n, max, m);
        return n;
    }

    /* FreeCell: every source, every start, every target */
    for (int p = 0; p < g->npiles; p++) {
        int t = g->ptype[p];
        if (!g->pn[p]) {
            continue;
        }
        int lo = g->pn[p] - 1;
        if (t == SL_P_TABLEAU) {
            while (lo > 0 && sl_can_pick(g, p, lo - 1)) lo--;
        }
        for (int idx = g->pn[p] - 1; idx >= lo; idx--) {
            if (!sl_can_pick(g, p, idx)) {
                continue;
            }
            for (int q = 0; q < g->npiles; q++) {
                if (sl_drop_move(g, p, idx, q, &m)) {
                    push(out, &n, max, m);
                }
            }
        }
    }
    return n;
}

bool sl_legal(const sl_game_t *g, const sl_move_t *m)
{
    sl_move_t l[256];
    int n = sl_moves(g, l, 256);
    for (int i = 0; i < n; i++) {
        if (l[i].kind == m->kind && l[i].from == m->from && l[i].to == m->to &&
            (m->kind != SL_MV_MOVE || l[i].n == m->n)) {
            return true;
        }
    }
    /* a pair may be named either way round */
    if (m->kind == SL_MV_PAIR && m->to != 255) {
        for (int i = 0; i < n; i++) {
            if (l[i].kind == SL_MV_PAIR && l[i].from == m->to && l[i].to == m->from) {
                return true;
            }
        }
    }
    return false;
}

/* --- playing it --------------------------------------------------------------- */

/* TriPeaks: positions nothing lies on any more turn up */
static void uncover(sl_game_t *g)
{
    for (int i = 0; i < g->nslot; i++) {
        int p = g->slot0 + i;
        if (g->pn[p] && !g->up[sl_top(g, p)] && sl_slot_free(g, p)) {
            op_flip(g, p);
        }
    }
}

void sl_apply(sl_game_t *g, const sl_move_t *m)
{
    if (g->nrecs >= g->recs_cap) {
        uint32_t cap = g->recs_cap ? g->recs_cap * 2 : 256;
        sl_rec_t *r = (sl_rec_t *)realloc(g->recs, cap * sizeof *r);
        if (!r) {
            g->oom = true;
            return;
        }
        g->recs = r;
        g->recs_cap = cap;
    }
    sl_rec_t *r = &g->recs[g->nrecs++];
    r->op0 = g->nops;
    r->score = g->score;
    r->passes = g->passes;
    r->streak = g->streak;
    r->mv = *m;
    g->moves++;

    bool vg = vegas(g);
    int  from = m->from, to = m->to;

    switch (m->kind) {
    case SL_MV_MOVE: {
        int ft = g->ptype[from], tt = g->ptype[to];
        op_move(g, from, to, m->n);
        if (tt == SL_P_FOUND) {
            g->score += vg ? 5 : 10;
        } else if (ft == SL_P_FOUND) {
            g->score -= vg ? 5 : 10;
        }
        if (tt == SL_P_WASTE) {                    /* TriPeaks, Golf */
            g->streak++;
            g->score += vg ? 5 : g->streak;
            if (g->mode == SL_M_TRIPEAKS && from < g->slot0 + 3 && !vg) {
                g->score += 15;                    /* a peak */
            }
        }
        if (g->mode == SL_M_TRIPEAKS) {
            uncover(g);
        }
        break;
    }
    case SL_MV_DRAW:
        op_move(g, g->stock, g->waste, 1);
        op_flip(g, g->waste);
        g->streak = 0;
        break;
    case SL_MV_REDEAL:
        while (g->pn[g->waste]) {
            op_flip(g, g->waste);
            op_move(g, g->waste, g->stock, 1);
        }
        g->passes++;
        break;
    case SL_MV_PAIR:
        op_move(g, from, g->discard, 1);
        if (to != 255) {
            op_move(g, to, g->discard, 1);
        }
        g->score += 5 * (to != 255 ? 2 : 1);
        if (!vg && sl_won(g)) {
            g->score += 25;
        }
        break;
    }
    if (!vg && g->score < 0) {
        g->score = 0;
    }
}

bool sl_undo(sl_game_t *g)
{
    if (!g->nrecs) {
        return false;
    }
    sl_rec_t *r = &g->recs[--g->nrecs];
    while (g->nops > r->op0) {
        sl_op_t *o = &g->ops[--g->nops];
        if (o->op == SL_OP_MOVE) {
            raw_move(g, o->b, o->a, o->n);
        } else {
            g->up[sl_top(g, o->a)] ^= 1;
        }
    }
    g->score = r->score;
    g->passes = r->passes;
    g->streak = r->streak;
    if (g->moves) g->moves--;
    return true;
}

/* --- the end ------------------------------------------------------------------ */

int sl_home_count(const sl_game_t *g)
{
    int n = 0;
    switch (g->mode) {
    case SL_M_PYRAMID:
        for (int i = 0; i < g->nslot; i++) n += !g->pn[g->slot0 + i];
        return n;
    case SL_M_TRIPEAKS:
        for (int i = 0; i < g->nslot; i++) n += !g->pn[g->slot0 + i];
        return n;
    case SL_M_GOLF:
        for (int i = 0; i < g->ntab; i++) n += 5 - g->pn[g->tab0 + i];
        return n;
    default:
        for (int i = 0; i < g->nfound; i++) n += g->pn[g->found0 + i];
        return n;
    }
}

int sl_home_total(const sl_game_t *g)
{
    switch (g->mode) {
    case SL_M_PYRAMID:
    case SL_M_TRIPEAKS: return 28;
    case SL_M_GOLF:     return 35;
    default:            return 52;
    }
}

bool sl_won(const sl_game_t *g)
{
    return sl_home_count(g) == sl_home_total(g);
}

bool sl_stuck(const sl_game_t *g)
{
    sl_move_t m[4];
    return !sl_won(g) && sl_moves(g, m, 4) == 0;
}

/* --- what a move is worth ------------------------------------------------------- */

/* a card may go home without ever being missed below */
static bool safe_home(const sl_game_t *g, int c)
{
    int r = g->rank[c];
    if (r <= 1) {
        return true;
    }
    int lo_opp = 99, lo_same = 99;
    int fr[4] = { -1, -1, -1, -1 };
    for (int f = 0; f < g->nfound; f++) {
        int t = sl_top(g, g->found0 + f);
        if (t >= 0) fr[g->suit[t]] = g->rank[t];
    }
    for (int s = 0; s < 4; s++) {
        if (s == g->suit[c]) continue;
        bool red = s == 1 || s == 2;
        bool opp = red != sl_red(g, c);
        if (opp) {
            if (fr[s] < lo_opp) lo_opp = fr[s];
        } else if (fr[s] < lo_same) {
            lo_same = fr[s];
        }
    }
    return lo_opp >= r - 1 && (lo_same == 99 || lo_same >= r - 2);
}

static bool can_go_home(const sl_game_t *g, int c)
{
    for (int f = 0; f < g->nfound; f++) {
        int t = sl_top(g, g->found0 + f);
        if (t < 0 ? g->rank[c] == 0 : (g->suit[t] == g->suit[c] && g->rank[c] == g->rank[t] + 1)) {
            return true;
        }
    }
    return false;
}

int sl_move_value(const sl_game_t *g, const sl_move_t *m)
{
    if (m->kind == SL_MV_DRAW) {
        return 1;
    }
    if (m->kind == SL_MV_REDEAL) {
        return 0;
    }
    if (m->kind == SL_MV_PAIR) {
        int v = 20;
        for (int i = 0; i < 2; i++) {
            int p = i ? m->to : m->from;
            if (p == 255) continue;
            if (g->ptype[p] == SL_P_SLOT) {
                v += 10 + (p - g->slot0) / 4;          /* lower rows open more */
            }
        }
        return m->to == 255 ? v + 10 : v;
    }

    int from = m->from, to = m->to;
    int ft = g->ptype[from], tt = g->ptype[to];
    int idx = g->pn[from] - m->n;
    int c = g->pc[from][idx];
    int below = idx > 0 ? g->pc[from][idx - 1] : -1;

    if (g->mode == SL_M_TRIPEAKS || g->mode == SL_M_GOLF) {
        int v = 20;
        if (g->mode == SL_M_GOLF) {
            v += g->pn[from] * 3;
        } else {
            for (int i = 0; i < g->nslot; i++) {
                int p = g->slot0 + i;
                if (g->cover[p][0] == from || g->cover[p][1] == from) v += 6;
            }
        }
        return v;
    }

    /* FreeCell */
    if (ft == SL_P_FOUND) {
        return -1;
    }
    if (tt == SL_P_FOUND) {
        return safe_home(g, c) ? 100 : 60;
    }
    if (tt == SL_P_CELL) {
        if (ft == SL_P_CELL) return -1;
        int v = 5;
        if (below >= 0 && can_go_home(g, below)) v += 40;
        if (below >= 0 && builds_on(g, c, below)) v -= 4;
        return v;
    }
    if (ft == SL_P_CELL) {
        return g->pn[to] ? 35 : 12;
    }
    /* column to column */
    if (below >= 0 && builds_on(g, c, below)) return -1;
    if (!g->pn[to]) {
        return idx == 0 ? -1 : 10;
    }
    int v = 30;
    if (below >= 0 && can_go_home(g, below)) v += 20;
    if (idx == 0) v += 10;
    return v;
}

/* --- for the player ----------------------------------------------------------- */

bool sl_tap_move(const sl_game_t *g, int p, int idx, bool home, sl_move_t *m)
{
    if (p == g->stock) {
        return sl_stock_move(g, m);
    }
    if (!sl_can_pick(g, p, idx)) {
        return false;
    }
    sl_move_t mv, best = { 0 };
    int bestv = -1000;
    bool any = false;
    if (g->mode == SL_M_PYRAMID) {
        if (g->rank[g->pc[p][idx]] == 12) {
            return sl_drop_move(g, p, idx, g->discard, m);
        }
        for (int q = 0; q < g->npiles; q++) {
            if (sl_drop_move(g, p, idx, q, &mv)) {
                int v = sl_move_value(g, &mv);
                if (!any || v > bestv) {
                    best = mv;
                    bestv = v;
                    any = true;
                }
            }
        }
        if (any && m) *m = best;
        return any;
    }
    for (int q = 0; q < g->npiles; q++) {
        if (home && g->ptype[q] != SL_P_FOUND) {
            continue;
        }
        if (!sl_drop_move(g, p, idx, q, &mv)) {
            continue;
        }
        int v = sl_move_value(g, &mv);
        /* a tap prefers keeping the card in play unless home is safe; a
         * column is better than a free cell, and a cell than nothing */
        if (g->ptype[q] == SL_P_FOUND && v < 100 && !home) v = 40;
        if (g->ptype[q] == SL_P_TABLEAU && v < 0) v = g->pn[q] ? 3 : 1;
        if (g->ptype[q] == SL_P_CELL && v < 2) v = 2;
        if (!any || v > bestv) {
            best = mv;
            bestv = v;
            any = true;
        }
    }
    if (any && m) *m = best;
    return any;
}

bool sl_can_autocomplete(const sl_game_t *g)
{
    if (g->mode != SL_M_FREECELL || sl_won(g)) {
        return false;
    }
    /* the foundations can eat everything in turn */
    int8_t fr[4] = { -1, -1, -1, -1 };
    for (int f = 0; f < g->nfound; f++) {
        int t = sl_top(g, g->found0 + f);
        if (t >= 0) fr[g->suit[t]] = (int8_t)g->rank[t];
    }
    uint8_t ptr[SL_MAXPILES];
    for (int p = 0; p < g->npiles; p++) {
        ptr[p] = g->pn[p];
    }
    int home = sl_home_count(g);
    bool moved = true;
    while (moved) {
        moved = false;
        for (int p = 0; p < g->npiles; p++) {
            int t = g->ptype[p];
            if (t != SL_P_TABLEAU && t != SL_P_CELL) continue;
            while (ptr[p]) {
                int c = g->pc[p][ptr[p] - 1];
                if (g->rank[c] != fr[g->suit[c]] + 1) break;
                fr[g->suit[c]]++;
                ptr[p]--;
                home++;
                moved = true;
            }
        }
    }
    return home == g->ncards;
}

bool sl_auto_step(const sl_game_t *g, sl_move_t *m)
{
    int best = -1, bestr = 99;
    sl_move_t mv;
    for (int p = 0; p < g->npiles; p++) {
        int t = g->ptype[p];
        if (t != SL_P_TABLEAU && t != SL_P_CELL) continue;
        int c = sl_top(g, p);
        if (c < 0) continue;
        for (int f = 0; f < g->nfound; f++) {
            if (sl_drop_move(g, p, g->pn[p] - 1, g->found0 + f, &mv) && g->rank[c] < bestr) {
                bestr = g->rank[c];
                best = p;
                if (m) *m = mv;
            }
        }
    }
    return best >= 0;
}

bool sl_hint_quick(const sl_game_t *g, sl_move_t *m)
{
    sl_move_t l[256];
    int n = sl_moves(g, l, 256);
    int bi = -1, bv = -1;
    for (int i = 0; i < n; i++) {
        int v = sl_move_value(g, &l[i]);
        if (l[i].kind == SL_MV_DRAW || l[i].kind == SL_MV_REDEAL) {
            v = -1;                         /* only when nothing else */
        }
        if (v > bv) {
            bv = v;
            bi = i;
        }
    }
    if (bi < 0) {
        for (int i = 0; i < n; i++) {
            if (l[i].kind == SL_MV_DRAW || l[i].kind == SL_MV_REDEAL) {
                bi = i;
                break;
            }
        }
    }
    if (bi < 0) {
        return false;
    }
    if (m) *m = l[bi];
    return true;
}

/* --- the hash ------------------------------------------------------------------- */

static inline uint64_t mix64(uint64_t x)
{
    x ^= x >> 33;
    x *= 0xff51afd7ed558ccdULL;
    x ^= x >> 33;
    x *= 0xc4ceb9fe1a85ec53ULL;
    x ^= x >> 33;
    return x;
}

uint64_t sl_hash(const sl_game_t *g)
{
    uint64_t h = 0, comm = 0;
    for (int p = 0; p < g->npiles; p++) {
        uint64_t ph = 1469598103934665603ULL;
        for (int i = 0; i < g->pn[p]; i++) {
            int c = g->pc[p][i];
            ph = (ph ^ (uint64_t)(c * 2 + g->up[c] + 1)) * 1099511628211ULL;
        }
        int t = g->ptype[p];
        if (t == SL_P_TABLEAU || t == SL_P_CELL || t == SL_P_FOUND) {
            comm += mix64(ph + (uint64_t)t);
        } else if (t != SL_P_DISCARD) {
            h = mix64(h ^ ph ^ ((uint64_t)p << 56));
        }
    }
    uint64_t pass = g->passes_max >= 0 ? g->passes : 0;
    return mix64(h + comm + pass * 0x9E3779B97F4A7C15ULL);
}
