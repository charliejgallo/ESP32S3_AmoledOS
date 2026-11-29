/*
 * TABLERO - the rules' bench, on the Mac, no LVGL:
 *
 *   cc -O2 -I apps/tablero/main -o /tmp/tbh apps/tablero/tools/tab_harness.c \
 *      apps/tablero/main/tab_game.c apps/tablero/main/tab_c4.c \
 *      apps/tablero/main/tab_rv.c apps/tablero/main/tab_dm.c
 *
 *   /tmp/tbh random 2000     random games of each game to the end: legal moves only,
 *                            every game ends, the hash of two copies agrees
 *   /tmp/tbh time 6          per game and level, n games of the level against
 *                            itself: how long a move takes (avg, max), how deep, nodes
 *   /tmp/tbh duel 20         each level against the one below, n games a pair,
 *                            colours swapped every game
 *   /tmp/tbh perft           a few fixed counts of the move generators
 */
#include "tab_game.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static uint32_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000u + ts.tv_nsec / 1000000u);
}

typedef struct {
    uint32_t t0, budget;
    double   factor;        /* pretend the clock runs this much faster (the watch is slower) */
} clk_t;

static bool poll_cb(tab_ai_t *ai)
{
    clk_t *c = (clk_t *)ai->user;
    return (double)(now_ms() - c->t0) * c->factor >= c->budget;
}

static void *s_scratch;

static bool think(const tab_state_t *st, int level, tab_move_t *m, uint32_t seed, uint32_t *ms, tab_ai_t *out_ai,
                  double factor)
{
    clk_t c = { now_ms(), tab_ai_budget(st->game, level), factor };
    tab_ai_t ai;
    memset(&ai, 0, sizeof ai);
    ai.poll = poll_cb;
    ai.user = &c;
    ai.scratch = s_scratch;
    ai.seed = seed;
    bool ok = tab_ai_move(st, level, &ai, m);
    if (ms) *ms = now_ms() - c.t0;
    if (out_ai) *out_ai = ai;
    return ok;
}

static int cmd_random(int n)
{
    uint32_t seed = 12345;
    for (int g = 0; g < TB_GAMES; g++) {
        int wins[2] = { 0, 0 }, draws = 0, plies = 0, maxm = 0, maxsteps = 0;
        for (int k = 0; k < n; k++) {
            tab_state_t a, b;
            tab_init(&a, g);
            tab_init(&b, g);
            while (tab_turn(&a) >= 0) {
                tab_move_t ms[TB_MAX_MOVES];
                int nm = tab_moves(&a, ms, TB_MAX_MOVES);
                if (nm <= 0) {
                    printf("game %d: no moves but turn %d\n", g, tab_turn(&a));
                    return 1;
                }
                if (nm > maxm) maxm = nm;
                tab_move_t m = ms[tab_xr(&seed) % (uint32_t)nm];
                if (m.n > maxsteps) maxsteps = m.n;
                if (!tab_legal(&b, &m)) {
                    printf("game %d: move not legal on the copy\n", g);
                    return 1;
                }
                tab_apply(&a, &m);
                tab_apply(&b, &m);
                if (tab_hash(&a) != tab_hash(&b)) {
                    printf("game %d: hashes differ\n", g);
                    return 1;
                }
                plies++;
                if (a.ply > 600) {
                    printf("game %d: too long\n", g);
                    break;
                }
            }
            int r = tab_result(&a, NULL);
            if (r == -2) draws++;
            else if (r >= 0) wins[r]++;
        }
        printf("%-16s %d games: side 0 %d, side 1 %d, draws %d, %.1f plies a game, most moves %d, longest move %d steps\n",
               tab_game_name(g), n, wins[0], wins[1], draws, (double)plies / n, maxm, maxsteps);
    }
    return 0;
}

static int cmd_time(int n, double factor)
{
    for (int g = 0; g < TB_GAMES; g++) {
        for (int lv = 1; lv <= TB_LEVELS; lv++) {
            uint32_t tot = 0, mx = 0, moves = 0, nodes = 0, nmax = 0;
            int depth_sum = 0;
            uint32_t seed = 777u + (uint32_t)lv;
            for (int k = 0; k < n; k++) {
                tab_state_t st;
                tab_init(&st, g);
                while (tab_turn(&st) >= 0 && st.ply < 400) {
                    tab_move_t m;
                    uint32_t ms;
                    tab_ai_t ai;
                    if (!think(&st, lv, &m, tab_xr(&seed), &ms, &ai, factor)) break;
                    tot += ms;
                    if (ms > mx) mx = ms;
                    moves++;
                    nodes += ai.nodes;
                    if (ai.nodes > nmax) nmax = ai.nodes;
                    depth_sum += ai.depth;
                    tab_apply(&st, &m);
                }
            }
            printf("%-16s level %d (depth %2d, %4u ms): %4u moves, avg %4u ms, max %4u ms, avg depth %.1f, nodes avg %u max %u\n",
                   tab_game_name(g), lv, tab_ai_depth(g, lv), (unsigned)tab_ai_budget(g, lv), (unsigned)moves,
                   moves ? (unsigned)(tot / moves) : 0, (unsigned)mx, moves ? (double)depth_sum / moves : 0.0,
                   moves ? (unsigned)(nodes / moves) : 0, (unsigned)nmax);
        }
    }
    return 0;
}

static int cmd_duel(int n, double factor)
{
    for (int g = 0; g < TB_GAMES; g++) {
        for (int lv = 2; lv <= TB_LEVELS; lv++) {
            int w = 0, l = 0, d = 0;
            uint32_t seed = 99u * (uint32_t)lv + (uint32_t)g;
            for (int k = 0; k < n; k++) {
                int strong = k & 1;       /* the side the stronger level plays */
                tab_state_t st;
                tab_init(&st, g);
                while (tab_turn(&st) >= 0 && st.ply < 400) {
                    tab_move_t m;
                    int lvl = tab_turn(&st) == strong ? lv : lv - 1;
                    if (!think(&st, lvl, &m, tab_xr(&seed), NULL, NULL, factor)) break;
                    tab_apply(&st, &m);
                }
                int r = tab_result(&st, NULL);
                if (r == -2 || r == -1) d++;
                else if (r == strong) w++;
                else l++;
            }
            printf("%-16s level %d against %d: %d won, %d drawn, %d lost\n", tab_game_name(g), lv, lv - 1, w, d, l);
        }
    }
    return 0;
}

static int cmd_perft(void)
{
    for (int g = 0; g < TB_GAMES; g++) {
        tab_state_t st;
        tab_init(&st, g);
        tab_move_t ms[TB_MAX_MOVES];
        int n = tab_moves(&st, ms, TB_MAX_MOVES);
        /* two plies */
        long two = 0;
        for (int i = 0; i < n; i++) {
            tab_state_t c = st;
            tab_apply(&c, &ms[i]);
            tab_move_t m2[TB_MAX_MOVES];
            two += tab_moves(&c, m2, TB_MAX_MOVES);
        }
        printf("%-16s opening moves %d, after two plies %ld\n", tab_game_name(g), n, two);
    }
    /* draughts: a forced capture and a king's flight */
    tab_state_t st;
    tab_init(&st, TB_DM);
    memset(st.u.dm.b, 0, 64);
    st.u.dm.b[0] = 2;            /* a white king on a1 */
    st.u.dm.b[27] = 3;           /* a black man on d4 */
    st.u.dm.b[45] = 3;           /* and on f6 */
    st.u.dm.b[63] = 0;
    tab_move_t ms[TB_MAX_MOVES];
    int n = tab_moves(&st, ms, TB_MAX_MOVES);
    printf("draughts: king a1 against d4: %d captures", n);
    for (int i = 0; i < n; i++) {
        printf(" [");
        for (int k = 0; k < ms[i].n; k++) printf("%s%c%d", k ? "-" : "", 'a' + ms[i].step[k] % 8, 1 + ms[i].step[k] / 8);
        printf("]");
    }
    printf("\n");
    return 0;
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    s_scratch = calloc(1, tab_ai_scratch_size());
    printf("scratch %zu bytes, state %zu bytes, move %zu bytes\n", tab_ai_scratch_size(), sizeof(tab_state_t),
           sizeof(tab_move_t));
    const char *cmd = argc > 1 ? argv[1] : "random";
    int n = argc > 2 ? atoi(argv[2]) : 0;
    double f = argc > 3 ? atof(argv[3]) : 1.0;
    if (!strcmp(cmd, "random")) return cmd_random(n ? n : 1000);
    if (!strcmp(cmd, "time")) return cmd_time(n ? n : 4, f);
    if (!strcmp(cmd, "duel")) return cmd_duel(n ? n : 10, f);
    if (!strcmp(cmd, "perft")) return cmd_perft();
    printf("random | time | duel | perft\n");
    return 1;
}
