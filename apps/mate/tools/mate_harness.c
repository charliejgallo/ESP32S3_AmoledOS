/*
 * MATE EN DOS - the rules' bench, on the Mac.
 *
 *   cc -O2 -I apps/mate/main -o /tmp/mth apps/mate/tools/mate_harness.c \
 *      apps/mate/main/mate_chess.c apps/mate/main/mate_pack.c
 *   /tmp/mth perft                 the standard perft positions (castling,
 *                                  en passant, promotion, checks, pins)
 *   /tmp/mth pack sim/sim_fs/apps/mate.pak
 *                                  every puzzle: each move legal in turn, a
 *                                  mate puzzle ends in mate in its number
 *   /tmp/mth show <pak> <set> <i>  one puzzle in algebraic notation
 */
#include "mate_chess.h"
#include "mate_pack.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const struct { const char *fen; int depth; uint64_t want; } PERFT[] = {
    { "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1", 4, 197281 },
    { "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1", 3, 97862 },
    { "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1", 5, 674624 },
    { "r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq - 0 1", 4, 422333 },
    { "rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/RNBQK2R w KQ - 1 8", 3, 62379 },
    { "r4rk1/1pp1qppp/p1np1n2/2b1p1B1/2B1P1b1/P1NP1N2/1PP1QPPP/R4RK1 w - - 0 10", 3, 89890 },
};

static int perft(void)
{
    int bad = 0;
    for (size_t i = 0; i < sizeof PERFT / sizeof PERFT[0]; i++) {
        mate_pos_t p;
        if (!mate_pos_fen(&p, PERFT[i].fen)) {
            printf("FEN %zu does not parse\n", i);
            bad++;
            continue;
        }
        uint64_t n = mate_perft(&p, PERFT[i].depth);
        printf("perft %zu depth %d: %llu %s\n", i + 1, PERFT[i].depth, (unsigned long long)n,
               n == PERFT[i].want ? "ok" : "WRONG");
        bad += n != PERFT[i].want;
    }
    return bad;
}

static void line(const mate_puzzle_t *z, char *out)
{
    mate_pos_t p = z->start;
    out[0] = 0;
    for (int i = 0; i < z->nmoves; i++) {
        char s[16];
        mate_move_t m = mate_norm(&p, z->moves[i]);
        mate_san(&p, m, "NBRQK", s);
        strcat(out, s);
        strcat(out, " ");
        mate_make(&p, m);
    }
}

static int check_pack(const char *path)
{
    mate_pack_t pk;
    if (!mate_pack_open(&pk, path)) {
        printf("cannot open %s\n", path);
        return 1;
    }
    int bad = 0, alt = 0, total = 0;
    for (int s = 0; s < MATE_SETS; s++) {
        int mates = s == MATE_SET_M1 ? 1 : s == MATE_SET_M2 ? 2 : s == MATE_SET_M3 ? 3 : s == MATE_SET_DAY ? 2 : 0;
        int lo = 9999, hi = 0;
        for (uint32_t i = 0; i < pk.count[s]; i++) {
            mate_puzzle_t z;
            total++;
            if (!mate_pack_get(&pk, s, (int)i, &z)) {
                printf("set %d #%u: unreadable\n", s, i);
                bad++;
                continue;
            }
            if (z.rating < lo) lo = z.rating;
            if (z.rating > hi) hi = z.rating;
            mate_pos_t p = z.start;
            bool ok = true;
            for (int k = 0; k < z.nmoves && ok; k++) {
                mate_move_t m = mate_norm(&p, z.moves[k]);
                if (!mate_is_legal(&p, m)) {
                    printf("set %d #%u (%s): move %d illegal\n", s, i, z.id, k);
                    ok = false;
                    break;
                }
                /* the player's last move: are there other mates? */
                if (mates && k == z.nmoves - 1) {
                    mate_move_t all[MATE_MAX_MOVES];
                    int n = mate_legal(&p, all), nm = 0;
                    for (int j = 0; j < n; j++) {
                        mate_pos_t c = p;
                        mate_make(&c, all[j]);
                        nm += mate_status(&c) == MATE_MATE;
                    }
                    alt += nm > 1;
                }
                mate_make(&p, m);
            }
            if (ok && mates && (mate_status(&p) != MATE_MATE || z.nmoves != 2 * mates)) {
                printf("set %d #%u (%s): does not end in mate in %d\n", s, i, z.id, mates);
                ok = false;
            }
            bad += !ok;
        }
        printf("set %d: %u puzzles, rating %d..%d\n", s, pk.count[s], lo, hi);
    }
    printf("%d puzzles, %d wrong, %d with more than one mating last move\n", total, bad, alt);
    mate_pack_close(&pk);
    return bad;
}

int main(int argc, char **argv)
{
    if (argc >= 2 && !strcmp(argv[1], "perft")) {
        return perft();
    }
    if (argc >= 3 && !strcmp(argv[1], "pack")) {
        return check_pack(argv[2]);
    }
    if (argc >= 5 && !strcmp(argv[1], "show")) {
        mate_pack_t pk;
        mate_puzzle_t z;
        if (!mate_pack_open(&pk, argv[2]) || !mate_pack_get(&pk, atoi(argv[3]), atoi(argv[4]), &z)) {
            printf("no such puzzle\n");
            return 1;
        }
        char l[256];
        line(&z, l);
        printf("%s rating %d themes %04x: %s\n", z.id, z.rating, z.themes, l);
        return 0;
    }
    printf("usage: mth perft | pack <mate.pak> | show <mate.pak> <set> <i>\n");
    return 2;
}
