/*
 * CAUCE - the rules (see cc_game.h)
 *
 * The map legend, one character a cell:
 *
 *   .  the hole              #  plain wood, no channel
 *   -  straight west-east    |  straight north-south
 *   L  bend north-east       F  bend east-south
 *   7  bend south-west       J  bend west-north
 *   +  crossing
 *   >  <  ^  v   the entry, opening the way the arrow points
 *   e  w  n  s   the exit, opening on that side (east, west, north, south)
 *   @  a stone block
 *   h  i  x      metal: straight west-east, north-south, crossing
 *   1  2  3  4   metal bends: north-east, east-south, south-west, west-north
 */
#include "cc_game.h"

#include <string.h>

static const int8_t DX[4] = { 0, 1, 0, -1 };
static const int8_t DY[4] = { -1, 0, 1, 0 };

#define B(d) (1u << (d))

static const uint8_t KIND_MASK[CC_NKINDS] = {
    [CC_HOLE]  = 0,
    [CC_BLANK] = 0,
    [CC_H]     = B(CC_W) | B(CC_E),
    [CC_V]     = B(CC_N) | B(CC_S),
    [CC_NE]    = B(CC_N) | B(CC_E),
    [CC_ES]    = B(CC_E) | B(CC_S),
    [CC_SW]    = B(CC_S) | B(CC_W),
    [CC_WN]    = B(CC_W) | B(CC_N),
    [CC_CROSS] = 0x0F,
};

uint8_t cc_mask(const cc_board_t *b, int cell)
{
    switch (b->mat[cell]) {
    case CC_START:
    case CC_EXIT:
        return (uint8_t)B(b->dir[cell]);
    case CC_STONE:
        return 0;
    default:
        return KIND_MASK[b->kind[cell] < CC_NKINDS ? b->kind[cell] : 0];
    }
}

static bool cell_of(char ch, uint8_t *kind, uint8_t *mat, uint8_t *dir)
{
    *kind = CC_BLANK;
    *mat  = CC_WOOD;
    *dir  = 0;
    switch (ch) {
    case '.': *kind = CC_HOLE;  return true;
    case '#': *kind = CC_BLANK; return true;
    case '-': *kind = CC_H;     return true;
    case '|': *kind = CC_V;     return true;
    case 'L': *kind = CC_NE;    return true;
    case 'F': *kind = CC_ES;    return true;
    case '7': *kind = CC_SW;    return true;
    case 'J': *kind = CC_WN;    return true;
    case '+': *kind = CC_CROSS; return true;
    case '^': *mat = CC_START; *dir = CC_N; return true;
    case '>': *mat = CC_START; *dir = CC_E; return true;
    case 'v': *mat = CC_START; *dir = CC_S; return true;
    case '<': *mat = CC_START; *dir = CC_W; return true;
    case 'n': *mat = CC_EXIT;  *dir = CC_N; return true;
    case 'e': *mat = CC_EXIT;  *dir = CC_E; return true;
    case 's': *mat = CC_EXIT;  *dir = CC_S; return true;
    case 'w': *mat = CC_EXIT;  *dir = CC_W; return true;
    case '@': *mat = CC_STONE; return true;
    case 'h': *mat = CC_METAL; *kind = CC_H;     return true;
    case 'i': *mat = CC_METAL; *kind = CC_V;     return true;
    case 'x': *mat = CC_METAL; *kind = CC_CROSS; return true;
    case '1': *mat = CC_METAL; *kind = CC_NE;    return true;
    case '2': *mat = CC_METAL; *kind = CC_ES;    return true;
    case '3': *mat = CC_METAL; *kind = CC_SW;    return true;
    case '4': *mat = CC_METAL; *kind = CC_WN;    return true;
    default:  return false;
    }
}

bool cc_parse(const char *map, cc_board_t *b)
{
    memset(b, 0, sizeof(*b));
    b->hole = b->start = b->exit = -1;

    int n = 0;
    while (map[n] && map[n] != '/') n++;
    if (n < 2 || n > CC_MAX_N) {
        return false;
    }
    b->n = (uint8_t)n;

    int cell = 0;
    for (const char *p = map; *p; p++) {
        if (*p == '/') {
            if (cell % n != 0) return false;
            continue;
        }
        if (cell >= n * n) return false;
        uint8_t k, m, d;
        if (!cell_of(*p, &k, &m, &d)) return false;
        b->kind[cell] = k;
        b->mat[cell]  = m;
        b->dir[cell]  = d;
        if (k == CC_HOLE) {
            if (b->hole >= 0) return false;
            b->hole = (int8_t)cell;
        }
        if (m == CC_START) {
            if (b->start >= 0) return false;
            b->start = (int8_t)cell;
        }
        if (m == CC_EXIT) {
            if (b->exit >= 0) return false;
            b->exit = (int8_t)cell;
        }
        cell++;
    }
    return cell == n * n && b->hole >= 0 && b->start >= 0 && b->exit >= 0;
}

int cc_neighbour(const cc_board_t *b, int cell, int d)
{
    int x = cell % b->n + DX[d], y = cell / b->n + DY[d];
    if (x < 0 || y < 0 || x >= b->n || y >= b->n) {
        return -1;
    }
    return y * b->n + x;
}

bool cc_can_slide(const cc_board_t *b, int cell, int *dir)
{
    if (cell < 0 || cell >= b->n * b->n || cell == b->hole || b->mat[cell] != CC_WOOD) {
        return false;
    }
    for (int d = 0; d < 4; d++) {
        if (cc_neighbour(b, cell, d) == b->hole) {
            if (dir) *dir = d;
            return true;
        }
    }
    return false;
}

bool cc_slide(cc_board_t *b, int cell)
{
    if (!cc_can_slide(b, cell, NULL)) {
        return false;
    }
    b->kind[b->hole] = b->kind[cell];
    b->kind[cell]    = CC_HOLE;
    b->hole          = (int8_t)cell;
    return true;
}

char cc_way_of(int dir)
{
    static const char W[4] = { 'U', 'R', 'D', 'L' };
    return W[dir & 3];
}

bool cc_slide_dir(cc_board_t *b, char way)
{
    int d;
    switch (way) {
    case 'U': d = CC_N; break;
    case 'R': d = CC_E; break;
    case 'D': d = CC_S; break;
    case 'L': d = CC_W; break;
    default:  return false;
    }
    /* The piece that slides that way sits on the other side of the hole. */
    int cell = cc_neighbour(b, b->hole, d ^ 2);
    return cell >= 0 && cc_slide(b, cell);
}

int cc_trace(const cc_board_t *b, cc_step_t *steps)
{
    int len = 0;
    int cell = b->start;
    int out  = b->dir[cell];
    if (steps) steps[len] = (cc_step_t){ (int8_t)cell, -1, (int8_t)out };
    len++;

    while (len < CC_MAX_STEPS) {
        int next = cc_neighbour(b, cell, out);
        if (next < 0 || next == b->hole) {
            return 0;
        }
        int in = out ^ 2;
        uint8_t m = cc_mask(b, next);
        if (!(m & B(in))) {
            return 0;
        }
        if (b->mat[next] == CC_EXIT) {
            if (steps) steps[len] = (cc_step_t){ (int8_t)next, (int8_t)in, -1 };
            return len + 1;
        }
        if (b->mat[next] == CC_START) {
            return 0;
        }
        int nout;
        if (m == 0x0F) {
            nout = out;                         /* a crossing: straight on */
        } else {
            uint8_t rest = (uint8_t)(m & ~B(in));
            nout = 0;
            while (!(rest & B(nout))) nout++;
        }
        if (steps) steps[len] = (cc_step_t){ (int8_t)next, (int8_t)in, (int8_t)nout };
        len++;
        cell = next;
        out  = nout;
    }
    return 0;
}

int cc_stars(int moves, int min)
{
    if (moves <= min) {
        return 3;
    }
    int slack = min / 2;
    if (slack < 2) slack = 2;
    return moves <= min + slack ? 2 : 1;
}
