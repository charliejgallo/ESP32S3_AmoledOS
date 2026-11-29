/*
 * TABLERO - the three games behind one contract (see tab_game.h).
 */
#include "tab_game.h"

#include <string.h>

#ifndef N_
#define N_(s) s
#endif

static const char *const GAME_NAME[TB_GAMES] = { N_("Cuatro en línea"), N_("Reversi"), N_("Damas") };

uint32_t tab_xr(uint32_t *s)
{
    uint32_t x = *s ? *s : 0x9E3779B9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return *s = x;
}

int tab_cols(int game)
{
    return game == TB_C4 ? C4W : 8;
}

int tab_rows(int game)
{
    return game == TB_C4 ? C4H : 8;
}

const char *tab_game_name(int game)
{
    return GAME_NAME[game < 0 || game >= TB_GAMES ? 0 : game];
}

void tab_init(tab_state_t *st, int game)
{
    memset(st, 0, sizeof *st);
    st->game = (uint8_t)game;
    switch (game) {
    case TB_C4: tab_c4_init(&st->u.c4); break;
    case TB_RV: tab_rv_init(&st->u.rv); break;
    default:    st->game = TB_DM; tab_dm_init(&st->u.dm); break;
    }
}

static int result_of(const tab_state_t *st)
{
    switch (st->game) {
    case TB_C4: return st->u.c4.result;
    case TB_RV: return st->u.rv.result;
    default:    return st->u.dm.result;
    }
}

int tab_turn(const tab_state_t *st)
{
    if (result_of(st) != -1) return -1;
    switch (st->game) {
    case TB_C4: return st->u.c4.side;
    case TB_RV: return st->u.rv.side;
    default:    return st->u.dm.side;
    }
}

int tab_result(const tab_state_t *st, const char **why)
{
    int r = result_of(st);
    const char *w = NULL;
    if (r != -1) {
        switch (st->game) {
        case TB_C4: w = r == -2 ? N_("El tablero se llenó") : N_("Cuatro en línea"); break;
        case TB_RV: w = N_("No quedan jugadas"); break;
        default:    w = st->u.dm.why == 2 ? N_("Cincuenta jugadas de damas sin comer") : N_("Sin jugadas"); break;
        }
    }
    if (why) *why = w;
    return r;
}

int tab_moves(const tab_state_t *st, tab_move_t *out, int max)
{
    switch (st->game) {
    case TB_C4: return tab_c4_moves(&st->u.c4, out, max);
    case TB_RV: return tab_rv_moves(&st->u.rv, out, max);
    default:    return tab_dm_moves(&st->u.dm, out, max);
    }
}

bool tab_same_move(const tab_move_t *a, const tab_move_t *b)
{
    return a->n == b->n && (a->n == 0 || memcmp(a->step, b->step, a->n) == 0);
}

bool tab_legal(const tab_state_t *st, const tab_move_t *m)
{
    tab_move_t ms[TB_MAX_MOVES];
    int n = tab_moves(st, ms, TB_MAX_MOVES);
    for (int i = 0; i < n; i++) {
        if (tab_same_move(&ms[i], m)) return true;
    }
    return false;
}

uint32_t tab_apply(tab_state_t *st, const tab_move_t *m)
{
    uint32_t ev;
    switch (st->game) {
    case TB_C4: ev = tab_c4_apply(&st->u.c4, m); break;
    case TB_RV: ev = tab_rv_apply(&st->u.rv, m); break;
    default:    ev = tab_dm_apply(&st->u.dm, m); break;
    }
    st->ply++;
    return ev;
}

int tab_piece(const tab_state_t *st, int cell)
{
    switch (st->game) {
    case TB_C4:
        if (cell < 0 || cell >= C4W * C4H) return TB_EMPTY;
        return st->u.c4.owner[cell] == 1 ? TB_P0 : st->u.c4.owner[cell] == 2 ? TB_P1 : TB_EMPTY;
    case TB_RV:
        if (cell < 0 || cell >= 64) return TB_EMPTY;
        return st->u.rv.b[cell] == 1 ? TB_P0 : st->u.rv.b[cell] == 2 ? TB_P1 : TB_EMPTY;
    default:
        if (cell < 0 || cell >= 64) return TB_EMPTY;
        switch (st->u.dm.b[cell]) {
        case 1:  return TB_P0;
        case 2:  return TB_K0;
        case 3:  return TB_P1;
        case 4:  return TB_K1;
        default: return TB_EMPTY;
        }
    }
}

int tab_count(const tab_state_t *st, int side)
{
    int n = 0, cells = tab_cols(st->game) * tab_rows(st->game);
    for (int i = 0; i < cells; i++) {
        int p = tab_piece(st, i);
        if (p == TB_EMPTY) continue;
        int s = (p == TB_P0 || p == TB_K0) ? 0 : 1;
        if (s == side) n++;
    }
    if (st->game == TB_C4) return 21 - n;
    return n;
}

bool tab_win_cells(const tab_state_t *st, uint8_t out[4])
{
    if (st->game != TB_C4 || st->u.c4.result < 0) return false;
    memcpy(out, st->u.c4.win, 4);
    return true;
}

bool tab_must_take(const tab_state_t *st)
{
    return st->game == TB_DM && st->u.dm.result == -1 && tab_dm_must_take(&st->u.dm);
}

uint32_t tab_hash(const tab_state_t *st)
{
    const uint8_t *p = (const uint8_t *)st;
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < sizeof *st; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

size_t tab_ai_scratch_size(void)
{
    size_t a = tab_c4_scratch(), b = tab_rv_scratch(), c = tab_dm_scratch();
    size_t m = a > b ? a : b;
    return m > c ? m : c;
}

uint32_t tab_ai_budget(int game, int level)
{
    switch (game) {
    case TB_C4: return tab_c4_budget(level);
    case TB_RV: return tab_rv_budget(level);
    default:    return tab_dm_budget(level);
    }
}

int tab_ai_depth(int game, int level)
{
    switch (game) {
    case TB_C4: return tab_c4_depth(level);
    case TB_RV: return tab_rv_depth(level);
    default:    return tab_dm_depth(level);
    }
}

bool tab_ai_move(const tab_state_t *st, int level, tab_ai_t *ai, tab_move_t *out)
{
    ai->nodes = 0;
    ai->depth = 0;
    ai->budget_ms = tab_ai_budget(st->game, level);
    switch (st->game) {
    case TB_C4: return tab_c4_ai(&st->u.c4, level, ai, out);
    case TB_RV: return tab_rv_ai(&st->u.rv, level, ai, out);
    default:    return tab_dm_ai(&st->u.dm, level, ai, out);
    }
}
