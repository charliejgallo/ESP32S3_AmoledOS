/*
 * MATE EN DOS - the rules. See mate_chess.h.
 *
 * Moves are generated pseudo-legally by walking directions on the 8x8
 * board (a file and a rank step, checked against the edges), then each is
 * played on a copy and kept if its own king is not attacked. A puzzle
 * position has some forty moves; this is never the hot path.
 */
#include "mate_chess.h"

#include <string.h>

static const int8_t KN[8][2] = { {1, 2}, {2, 1}, {2, -1}, {1, -2}, {-1, -2}, {-2, -1}, {-2, 1}, {-1, 2} };
static const int8_t KG[8][2] = { {1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}, {0, -1}, {1, -1} };
static const int8_t DIAG[4][2] = { {1, 1}, {-1, 1}, {-1, -1}, {1, -1} };
static const int8_t ORTH[4][2] = { {1, 0}, {0, 1}, {-1, 0}, {0, -1} };

static inline int on(int f, int r) { return f >= 0 && f < 8 && r >= 0 && r < 8; }

void mate_pos_clear(mate_pos_t *p)
{
    memset(p, 0, sizeof *p);
    p->ep = -1;
}

void mate_pos_fix(mate_pos_t *p)
{
    for (int s = 0; s < 64; s++) {
        if (MATE_TYPE(p->sq[s]) == MATE_K) {
            p->king[MATE_SIDE(p->sq[s])] = (uint8_t)s;
        }
    }
}

bool mate_pos_fen(mate_pos_t *p, const char *fen)
{
    static const char NAMES[] = "pnbrqk";
    mate_pos_clear(p);
    int r = 7, f = 0;
    const char *c = fen;
    for (; *c && *c != ' '; c++) {
        if (*c == '/') {
            r--;
            f = 0;
        } else if (*c >= '1' && *c <= '8') {
            f += *c - '0';
        } else {
            int lower = *c >= 'a';
            const char *n = strchr(NAMES, lower ? *c : *c + 32);
            if (!n || !on(f, r)) {
                return false;
            }
            p->sq[r * 8 + f] = (uint8_t)((n - NAMES + 1) | (lower ? MATE_BLACK : 0));
            f++;
        }
    }
    if (*c != ' ') {
        return false;
    }
    c++;
    p->side = *c == 'b';
    c += 2;
    for (; *c && *c != ' '; c++) {
        if (*c == 'K') p->castle |= MATE_WK;
        if (*c == 'Q') p->castle |= MATE_WQ;
        if (*c == 'k') p->castle |= MATE_BK;
        if (*c == 'q') p->castle |= MATE_BQ;
    }
    if (*c == ' ' && c[1] >= 'a' && c[1] <= 'h') {
        p->ep = (int8_t)((c[1] - 'a') + 8 * (c[2] - '1'));
    }
    mate_pos_fix(p);
    return true;
}

bool mate_attacked(const mate_pos_t *p, int sq, int by)
{
    int f = sq & 7, r = sq >> 3;
    uint8_t col = by ? MATE_BLACK : 0;
    /* pawns: a white pawn attacks upwards, so it sits below */
    int pr = by ? r + 1 : r - 1;
    for (int df = -1; df <= 1; df += 2) {
        if (on(f + df, pr) && p->sq[pr * 8 + f + df] == (MATE_P | col)) {
            return true;
        }
    }
    for (int i = 0; i < 8; i++) {
        int nf = f + KN[i][0], nr = r + KN[i][1];
        if (on(nf, nr) && p->sq[nr * 8 + nf] == (MATE_N | col)) {
            return true;
        }
        nf = f + KG[i][0];
        nr = r + KG[i][1];
        if (on(nf, nr) && p->sq[nr * 8 + nf] == (MATE_K | col)) {
            return true;
        }
    }
    for (int i = 0; i < 4; i++) {
        for (int k = 1;; k++) {
            int nf = f + DIAG[i][0] * k, nr = r + DIAG[i][1] * k;
            if (!on(nf, nr)) break;
            uint8_t q = p->sq[nr * 8 + nf];
            if (q) {
                if (q == (MATE_B | col) || q == (MATE_Q | col)) return true;
                break;
            }
        }
        for (int k = 1;; k++) {
            int nf = f + ORTH[i][0] * k, nr = r + ORTH[i][1] * k;
            if (!on(nf, nr)) break;
            uint8_t q = p->sq[nr * 8 + nf];
            if (q) {
                if (q == (MATE_R | col) || q == (MATE_Q | col)) return true;
                break;
            }
        }
    }
    return false;
}

bool mate_in_check(const mate_pos_t *p)
{
    return mate_attacked(p, p->king[p->side], !p->side);
}

static int add_pawn(mate_move_t *out, int n, int from, int to)
{
    int r = to >> 3;
    if (r == 0 || r == 7) {
        for (int pr = 4; pr >= 1; pr--) {
            out[n++] = MATE_MOVE(from, to, pr);
        }
    } else {
        out[n++] = MATE_MOVE(from, to, 0);
    }
    return n;
}

static int pseudo(const mate_pos_t *p, mate_move_t *out)
{
    int n = 0, me = p->side;
    for (int s = 0; s < 64; s++) {
        uint8_t pc = p->sq[s];
        if (!pc || MATE_SIDE(pc) != me) continue;
        int f = s & 7, r = s >> 3, t = MATE_TYPE(pc);
        if (t == MATE_P) {
            int dir = me ? -1 : 1, start = me ? 6 : 1;
            int r1 = r + dir;
            if (on(f, r1) && !p->sq[r1 * 8 + f]) {
                n = add_pawn(out, n, s, r1 * 8 + f);
                int r2 = r + 2 * dir;
                if (r == start && !p->sq[r2 * 8 + f]) {
                    out[n++] = MATE_MOVE(s, r2 * 8 + f, 0);
                }
            }
            for (int df = -1; df <= 1; df += 2) {
                if (!on(f + df, r1)) continue;
                int to = r1 * 8 + f + df;
                uint8_t q = p->sq[to];
                if ((q && MATE_SIDE(q) != me) || to == p->ep) {
                    n = add_pawn(out, n, s, to);
                }
            }
        } else if (t == MATE_N || t == MATE_K) {
            const int8_t (*d)[2] = t == MATE_N ? KN : KG;
            for (int i = 0; i < 8; i++) {
                int nf = f + d[i][0], nr = r + d[i][1];
                if (!on(nf, nr)) continue;
                uint8_t q = p->sq[nr * 8 + nf];
                if (!q || MATE_SIDE(q) != me) {
                    out[n++] = MATE_MOVE(s, nr * 8 + nf, 0);
                }
            }
            if (t == MATE_K) {
                int home = me ? 60 : 4;
                uint8_t ks = me ? MATE_BK : MATE_WK, qs = me ? MATE_BQ : MATE_WQ;
                if (s == home && !mate_attacked(p, s, !me)) {
                    if ((p->castle & ks) && !p->sq[s + 1] && !p->sq[s + 2]
                        && p->sq[s + 3] == (MATE_R | (me ? MATE_BLACK : 0))
                        && !mate_attacked(p, s + 1, !me)) {
                        out[n++] = MATE_MOVE(s, s + 2, 0);
                    }
                    if ((p->castle & qs) && !p->sq[s - 1] && !p->sq[s - 2] && !p->sq[s - 3]
                        && p->sq[s - 4] == (MATE_R | (me ? MATE_BLACK : 0))
                        && !mate_attacked(p, s - 1, !me)) {
                        out[n++] = MATE_MOVE(s, s - 2, 0);
                    }
                }
            }
        } else {
            for (int i = 0; i < 8; i++) {
                const int8_t *d;
                if (i < 4) {
                    if (t == MATE_R) continue;
                    d = DIAG[i];
                } else {
                    if (t == MATE_B) continue;
                    d = ORTH[i - 4];
                }
                for (int k = 1;; k++) {
                    int nf = f + d[0] * k, nr = r + d[1] * k;
                    if (!on(nf, nr)) break;
                    uint8_t q = p->sq[nr * 8 + nf];
                    if (q && MATE_SIDE(q) == me) break;
                    out[n++] = MATE_MOVE(s, nr * 8 + nf, 0);
                    if (q) break;
                }
            }
        }
    }
    return n;
}

void mate_make(mate_pos_t *p, mate_move_t m)
{
    int from = MATE_FROM(m), to = MATE_TO(m), pr = MATE_PROMO(m);
    uint8_t pc = p->sq[from];
    int t = MATE_TYPE(pc), me = p->side;
    if (t == MATE_P && to == p->ep) {
        p->sq[to + (me ? 8 : -8)] = 0;          /* en passant */
    }
    p->ep = -1;
    if (t == MATE_P && (to - from == 16 || from - to == 16)) {
        p->ep = (int8_t)((from + to) / 2);
    }
    if (t == MATE_K) {
        p->king[me] = (uint8_t)to;
        if (to - from == 2) {                     /* castling: the rook too */
            p->sq[from + 1] = p->sq[from + 3];
            p->sq[from + 3] = 0;
        } else if (from - to == 2) {
            p->sq[from - 1] = p->sq[from - 4];
            p->sq[from - 4] = 0;
        }
        p->castle &= me ? ~(MATE_BK | MATE_BQ) : ~(MATE_WK | MATE_WQ);
    }
    /* a rook that leaves its corner, or is taken in it */
    if (from == 0 || to == 0) p->castle &= ~MATE_WQ;
    if (from == 7 || to == 7) p->castle &= ~MATE_WK;
    if (from == 56 || to == 56) p->castle &= ~MATE_BQ;
    if (from == 63 || to == 63) p->castle &= ~MATE_BK;
    p->sq[to] = pr ? (uint8_t)((pr + 1) | (pc & MATE_BLACK)) : pc;
    p->sq[from] = 0;
    p->side = (uint8_t)!me;
}

int mate_legal(const mate_pos_t *p, mate_move_t *out)
{
    mate_move_t all[MATE_MAX_MOVES];
    int n = pseudo(p, all), k = 0;
    for (int i = 0; i < n; i++) {
        mate_pos_t c = *p;
        mate_make(&c, all[i]);
        if (!mate_attacked(&c, c.king[p->side], c.side)) {
            out[k++] = all[i];
        }
    }
    return k;
}

bool mate_is_legal(const mate_pos_t *p, mate_move_t m)
{
    mate_move_t all[MATE_MAX_MOVES];
    int n = mate_legal(p, all);
    for (int i = 0; i < n; i++) {
        if (all[i] == m) return true;
    }
    return false;
}

int mate_status(const mate_pos_t *p)
{
    mate_move_t all[MATE_MAX_MOVES];
    bool chk = mate_in_check(p);
    if (mate_legal(p, all) == 0) {
        return chk ? MATE_MATE : MATE_STALEMATE;
    }
    return chk ? MATE_CHECK : MATE_PLAYING;
}

mate_move_t mate_norm(const mate_pos_t *p, mate_move_t m)
{
    int from = MATE_FROM(m), to = MATE_TO(m);
    uint8_t pc = p->sq[from], q = p->sq[to];
    if (MATE_TYPE(pc) == MATE_K && MATE_TYPE(q) == MATE_R && MATE_SIDE(q) == MATE_SIDE(pc)) {
        return MATE_MOVE(from, to > from ? from + 2 : from - 2, 0);
    }
    return m;
}

void mate_san(const mate_pos_t *p, mate_move_t m, const char *letters, char *out)
{
    int from = MATE_FROM(m), to = MATE_TO(m), pr = MATE_PROMO(m);
    int t = MATE_TYPE(p->sq[from]);
    char *o = out;
    if (t == MATE_K && (to - from == 2 || from - to == 2)) {
        o += to > from ? (memcpy(o, "O-O", 3), 3) : (memcpy(o, "O-O-O", 5), 5);
    } else {
        bool take = p->sq[to] || (t == MATE_P && to == p->ep);
        if (t == MATE_P) {
            if (take) {
                *o++ = (char)('a' + (from & 7));
            }
        } else {
            *o++ = letters[t - 2];
            /* another of the same kind that may go there too */
            mate_move_t all[MATE_MAX_MOVES];
            int n = mate_legal(p, all);
            bool clash = false, same_f = false, same_r = false;
            for (int i = 0; i < n; i++) {
                int f2 = MATE_FROM(all[i]);
                if (f2 != from && MATE_TO(all[i]) == to && p->sq[f2] == p->sq[from]) {
                    clash = true;
                    if ((f2 & 7) == (from & 7)) same_f = true;
                    if ((f2 >> 3) == (from >> 3)) same_r = true;
                }
            }
            if (clash) {
                if (!same_f) {
                    *o++ = (char)('a' + (from & 7));
                } else if (!same_r) {
                    *o++ = (char)('1' + (from >> 3));
                } else {
                    *o++ = (char)('a' + (from & 7));
                    *o++ = (char)('1' + (from >> 3));
                }
            }
        }
        if (take) {
            *o++ = 'x';
        }
        *o++ = (char)('a' + (to & 7));
        *o++ = (char)('1' + (to >> 3));
        if (pr) {
            *o++ = '=';
            *o++ = letters[pr - 1];
        }
    }
    mate_pos_t c = *p;
    mate_make(&c, m);
    int st = mate_status(&c);
    if (st == MATE_MATE) {
        *o++ = '#';
    } else if (st == MATE_CHECK) {
        *o++ = '+';
    }
    *o = 0;
}

uint64_t mate_perft(const mate_pos_t *p, int depth)
{
    mate_move_t all[MATE_MAX_MOVES];
    int n = mate_legal(p, all);
    if (depth <= 1) {
        return (uint64_t)n;
    }
    uint64_t sum = 0;
    for (int i = 0; i < n; i++) {
        mate_pos_t c = *p;
        mate_make(&c, all[i]);
        sum += mate_perft(&c, depth - 1);
    }
    return sum;
}
