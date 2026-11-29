/*
 * SOLITARIO - the bench, with plain cc (no LVGL, no HAL)
 *
 *   cc -O2 -I apps/solitario/main apps/solitario/tools/sl_harness.c \
 *      apps/solitario/main/sl_game.c apps/solitario/main/sl_solve.c \
 *      apps/solitario/main/sl_seeds.c apps/solitario/main/sl_art.c -lm -o /tmp/slh
 *
 *   /tmp/slh fuzz 300           random and greedy play on every game: undo
 *                               restores the hash and the score, every card
 *                               is in one pile once
 *   /tmp/slh verify 1000000     every seed of sl_seeds.c is solved again here
 *                               and its solution replayed on a fresh deal
 *   /tmp/slh solve 100 60000    how many random deals the solver wins with
 *                               that budget, and how fast
 *   /tmp/slh sheet out.ppm      every card face at each game's size
 */
#include "sl_art.h"
#include "sl_game.h"
#include "sl_seeds.h"
#include "sl_solve.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static double now_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}

static int check_cards(const sl_game_t *g)
{
    int seen[SL_MAXCARDS] = { 0 };
    for (int p = 0; p < g->npiles; p++) {
        for (int i = 0; i < g->pn[p]; i++) {
            seen[g->pc[p][i]]++;
        }
    }
    for (int c = 0; c < g->ncards; c++) {
        if (seen[c] != 1) {
            return 0;
        }
    }
    return 1;
}

static int fuzz(int hands)
{
    int bad = 0;
    uint32_t r = 12345;
    for (int mode = 0; mode < SL_NMODES; mode++) {
        int won = 0;
        long moves = 0;
        for (int h = 0; h < hands; h++) {
            sl_game_t g;
            memset(&g, 0, sizeof g);
            sl_opts_t o = { (uint8_t)(h % SL_NSCORING), (h & 1) != 0 };
            sl_new(&g, mode, sl_rand(&r), &o);
            for (int step = 0; step < 2000; step++) {
                sl_move_t l[256];
                int n = sl_moves(&g, l, 256);
                if (!n) {
                    break;
                }
                sl_move_t m;
                if (sl_rand(&r) % 3 == 0 || !sl_hint_quick(&g, &m)) {
                    m = l[sl_rand(&r) % (uint32_t)n];
                }
                uint64_t h0 = sl_hash(&g);
                int32_t s0 = g.score;
                sl_apply(&g, &m);
                moves++;
                if (!check_cards(&g)) {
                    printf("mode %d: a card lost or doubled\n", mode);
                    bad++;
                }
                if (sl_rand(&r) % 7 == 0) {
                    sl_undo(&g);
                    if (sl_hash(&g) != h0 || g.score != s0) {
                        printf("mode %d: undo does not restore\n", mode);
                        bad++;
                    }
                    sl_apply(&g, &m);
                }
                if (sl_won(&g)) {
                    won++;
                    break;
                }
                while (sl_can_autocomplete(&g)) {
                    sl_move_t a;
                    if (!sl_auto_step(&g, &a)) {
                        printf("mode %d: autocomplete stuck\n", mode);
                        bad++;
                        break;
                    }
                    sl_apply(&g, &a);
                }
            }
            /* all the way back */
            while (sl_undo(&g)) {
            }
            sl_game_t f;
            memset(&f, 0, sizeof f);
            sl_new(&f, mode, g.seed, &o);
            if (sl_hash(&f) != sl_hash(&g)) {
                printf("mode %d: full undo is not the deal\n", mode);
                bad++;
            }
            sl_free(&f);
            sl_free(&g);
        }
        printf("%-10s %d hands, %ld moves, %d won at random\n", sl_mode_name[mode], hands, moves, won);
    }
    printf(bad ? "FAILED: %d\n" : "ok\n", bad);
    return bad != 0;
}

static int replay(int mode, uint32_t seed, const sl_opts_t *o, const sl_move_t *path, int n)
{
    sl_game_t g;
    memset(&g, 0, sizeof g);
    sl_new(&g, mode, seed, o);
    for (int i = 0; i < n; i++) {
        if (!sl_legal(&g, &path[i])) {
            sl_free(&g);
            return 0;
        }
        sl_apply(&g, &path[i]);
    }
    int ok = sl_won(&g);
    sl_free(&g);
    return ok;
}

static int verify(uint32_t budget)
{
    /* the table and depth P4OS's bench solved them with */
    sl_solver_t *s = sl_solver_new(22, 1500);
    int bad = 0;
    for (int mode = 0; mode < SL_NMODES; mode++) {
        int ok = 0;
        double t0 = now_s();
        for (int i = 0; i < sl_seed_n[mode]; i++) {
            sl_opts_t o = { SL_SC_STANDARD, true };
            sl_game_t g;
            memset(&g, 0, sizeof g);
            sl_new(&g, mode, sl_seed_tab[mode][i], &o);
            sl_solve_res_t r = sl_solve(s, &g, budget);
            const sl_move_t *path;
            int n = sl_solver_path(s, &path);
            if (r == SL_SOLVE_SOLVED && replay(mode, g.seed, &o, path, n)) {
                ok++;
            } else {
                printf("%s seed 0x%08x: not solved (%d)\n", sl_mode_name[mode], (unsigned)g.seed, (int)r);
                bad++;
            }
            sl_free(&g);
        }
        printf("%-10s %d/%d seeds solved again, %.2f s\n", sl_mode_name[mode], ok, sl_seed_n[mode],
               now_s() - t0);
    }
    sl_solver_free(s);
    return bad != 0;
}

static int solve(int deals, uint32_t budget)
{
    sl_solver_t *s = sl_solver_new(17, 600);
    uint32_t r = 777;
    for (int mode = 0; mode < SL_NMODES; mode++) {
        int ok = 0;
        uint64_t nodes = 0;
        double t0 = now_s();
        for (int i = 0; i < deals; i++) {
            sl_opts_t o = { SL_SC_STANDARD, false };
            sl_game_t g;
            memset(&g, 0, sizeof g);
            sl_new(&g, mode, sl_rand(&r), &o);
            sl_solve_res_t res = sl_solve(s, &g, budget);
            nodes += sl_solver_nodes(s);
            if (res == SL_SOLVE_SOLVED) {
                const sl_move_t *path;
                int n = sl_solver_path(s, &path);
                if (!replay(mode, g.seed, &o, path, n)) {
                    printf("%s: a solution that does not replay\n", sl_mode_name[mode]);
                } else {
                    ok++;
                }
            }
            sl_free(&g);
        }
        double t = now_s() - t0;
        printf("%-10s %3d/%d solved, %.1f ms a deal, %.0f nodes a deal\n", sl_mode_name[mode], ok,
               deals, t * 1000.0 / deals, (double)nodes / deals);
    }
    sl_solver_free(s);
    return 0;
}

static void sheet(const char *path)
{
    int W = 0, H = 0;
    for (int mode = 0; mode < SL_NMODES; mode++) {
        sl_size_t z = sl_card_size(mode);
        int iw = z.w + 2 * SL_PAD, ih = z.h + 2 * SL_PAD;
        if (14 * iw > W) W = 14 * iw;
        H += 4 * ih + 6;
    }
    uint32_t *px = (uint32_t *)calloc((size_t)W * H, 4);
    for (int i = 0; i < W * H; i++) px[i] = 0xFF1E5C38;
    sl_art_init();
    int y0 = 0;
    for (int mode = 0; mode < SL_NMODES; mode++) {
        sl_size_t z = sl_card_size(mode);
        int iw = z.w + 2 * SL_PAD, ih = z.h + 2 * SL_PAD;
        sl_img_t im = { (uint32_t *)malloc((size_t)iw * ih * 4), iw, ih };
        for (int c = -3; c < 52; c++) {
            static const int SPECIAL[3] = { SL_FACE_BACK, SL_FACE_HINT, SL_FACE_TARGET };
            int col = c < 0 ? 13 : c % 13, row = c < 0 ? -1 - c : c / 13;
            sl_card_draw(&im, z, c < 0 ? SPECIAL[-1 - c] : c);
            for (int y = 0; y < ih; y++) {
                for (int x = 0; x < iw; x++) {
                    uint32_t s = im.px[y * iw + x];
                    int a = (int)(s >> 24);
                    uint32_t *d = &px[(y0 + row * ih + y) * W + col * iw + x];
                    int rr = ((int)((s >> 16) & 255) * a + (int)((*d >> 16) & 255) * (255 - a)) / 255;
                    int gg = ((int)((s >> 8) & 255) * a + (int)((*d >> 8) & 255) * (255 - a)) / 255;
                    int bb = ((int)(s & 255) * a + (int)(*d & 255) * (255 - a)) / 255;
                    *d = 0xFF000000u | (uint32_t)(rr << 16) | (uint32_t)(gg << 8) | (uint32_t)bb;
                }
            }
        }
        free(im.px);
        y0 += 4 * ih + 6;
    }
    FILE *f = fopen(path, "wb");
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (int i = 0; i < W * H; i++) {
        uint8_t rgb[3] = { (uint8_t)(px[i] >> 16), (uint8_t)(px[i] >> 8), (uint8_t)px[i] };
        fwrite(rgb, 3, 1, f);
    }
    fclose(f);
    free(px);
    printf("%s: %d x %d\n", path, W, H);
}

int main(int argc, char **argv)
{
    if (argc >= 2 && !strcmp(argv[1], "fuzz")) {
        return fuzz(argc > 2 ? atoi(argv[2]) : 200);
    }
    if (argc >= 2 && !strcmp(argv[1], "verify")) {
        return verify(argc > 2 ? (uint32_t)atoi(argv[2]) : 1000000);
    }
    if (argc >= 2 && !strcmp(argv[1], "solve")) {
        return solve(argc > 2 ? atoi(argv[2]) : 100, argc > 3 ? (uint32_t)atoi(argv[3]) : 60000);
    }
    if (argc >= 3 && !strcmp(argv[1], "sheet")) {
        sheet(argv[2]);
        return 0;
    }
    fprintf(stderr, "fuzz [n] | verify [budget] | solve [deals] [budget] | sheet out.ppm\n");
    return 2;
}
