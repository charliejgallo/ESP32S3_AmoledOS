/*
 * PAREJAS - the bench for the rules (pj_game.c), without a screen.
 *
 *   cc -O2 -I apps/parejas/main apps/parejas/tools/pj_harness.c \
 *      apps/parejas/main/pj_game.c -o /tmp/pj_harness && /tmp/pj_harness
 *
 * 1. Thousands of games of each board with random touches: every pair has
 *    exactly two cards, a found pair stays found, the game ends with every
 *    card up, the counters add up.
 * 2. The machine against the infallible machine, by level: the better the
 *    memory, the more it wins (and the infallible one never misses a pair it
 *    has seen).
 * 3. Two watches: two engines from the same seed fed the same touches agree
 *    on pj_hash() after every one; a different seed deals a different table.
 */
#include "pj_game.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const int COLS[4] = { 4, 4, 5, 6 }, ROWS[4] = { 3, 4, 4, 5 };
static int fails;

#define CHECK(c, ...) do { if (!(c)) { fails++; if (fails < 20) { printf("FAIL: " __VA_ARGS__); printf("\n"); } } } while (0)

static void check_board(const pj_game_t *g)
{
    int count[PJ_MAX_CARDS] = { 0 };
    for (int i = 0; i < g->n; i++) count[g->c[i].sym]++;
    for (int s = 0; s < g->n / 2; s++) CHECK(count[s] == 2, "sym %d appears %d times", s, count[s]);
    uint8_t seen[PJ_PICS] = { 0 };
    for (int s = 0; s < g->n / 2; s++) {
        CHECK(g->pic[s] < PJ_PICS && !seen[g->pic[s]], "picture %d repeated", g->pic[s]);
        seen[g->pic[s] & 15] = 1;
    }
}

static int random_down(const pj_game_t *g, uint32_t *r, int not_this)
{
    int c[PJ_MAX_CARDS], n = 0;
    for (int i = 0; i < g->n; i++) {
        if (i != not_this && g->c[i].state == PJ_DOWN) c[n++] = i;
    }
    return n ? c[pj_rng(r) % (uint32_t)n] : -1;
}

static void test_random(void)
{
    uint32_t r = 12345;
    long games = 0, tries = 0;
    for (int s = 0; s < 4; s++) {
        for (int k = 0; k < 5000; k++) {
            pj_game_t g;
            pj_new(&g, COLS[s], ROWS[s], pj_rng(&r), (k & 1) != 0, k & 2 ? 1 : 0);
            check_board(&g);
            int guard = 0;
            while (g.state != PJ_OVER && guard++ < 100000) {
                int a = random_down(&g, &r, -1);
                CHECK(pj_pick(&g, a), "pick %d refused", a);
                CHECK(!pj_pick(&g, a), "the same card twice");
                int b = random_down(&g, &r, -1);
                CHECK(pj_pick(&g, b), "second pick %d refused", b);
                CHECK(g.state == PJ_JUDGE, "not judging after two");
                CHECK(!pj_can_pick(&g, random_down(&g, &r, -1)), "a third card while judging");
                int turn = g.turn;
                bool match = g.c[a].sym == g.c[b].sym;
                int res = pj_judge(&g);
                if (match) {
                    CHECK(res == PJ_J_PAIR || res == PJ_J_LAST, "a pair not taken");
                    CHECK(g.c[a].state == PJ_DONE && g.c[a].owner == turn, "pair not owned");
                    CHECK(g.turn == turn, "the turn passed after a pair");
                } else {
                    CHECK(res == PJ_J_MISS, "a miss not missed");
                    CHECK(g.c[a].state == PJ_DOWN && g.c[b].state == PJ_DOWN, "a miss stayed up");
                    CHECK(g.turn == (g.duel ? turn ^ 1 : 0), "the turn did not pass");
                }
            }
            int done = 0;
            for (int i = 0; i < g.n; i++) done += g.c[i].state == PJ_DONE;
            CHECK(done == g.n, "ended with %d of %d up", done, g.n);
            CHECK(g.found == g.n / 2 && g.pairs[0] + g.pairs[1] == g.found, "counters");
            CHECK(g.moves >= g.n / 2, "fewer tries than pairs");
            games++;
            tries += g.moves;
        }
    }
    printf("random: %ld games, %.1f tries a game, %d failures\n", games, (double)tries / games, fails);
}

/* the machine (seat 0, level L) against the infallible one (seat 1) */
static void play_bots(int level, int size, int n, int *wins, int *ties, double *share)
{
    uint32_t r = 777u + (uint32_t)level * 31u;
    *wins = *ties = 0;
    *share = 0;
    for (int k = 0; k < n; k++) {
        pj_game_t g;
        pj_bot_t b[2];
        pj_new(&g, COLS[size], ROWS[size], pj_rng(&r), true, k & 1);
        pj_bot_reset(&b[0], level, pj_rng(&r));
        pj_bot_reset(&b[1], 3, pj_rng(&r));
        int guard = 0;
        while (g.state != PJ_OVER && guard++ < 10000) {
            pj_bot_t *me = &b[g.turn];
            int second;
            int first = pj_bot_first(me, &g, &second);
            CHECK(first >= 0 && pj_pick(&g, first), "bot first %d", first);
            for (int q = 0; q < 2; q++) pj_bot_saw(&b[q], &g, first);
            if (second < 0) second = pj_bot_second(me, &g, first);
            CHECK(second >= 0 && second != first && pj_pick(&g, second), "bot second %d", second);
            for (int q = 0; q < 2; q++) pj_bot_saw(&b[q], &g, second);
            int sym = g.c[first].sym;
            int res = pj_judge(&g);
            if (res == PJ_J_MISS) {
                for (int q = 0; q < 2; q++) pj_bot_forget(&b[q], &g);
            } else {
                for (int q = 0; q < 2; q++) pj_bot_taken(&b[q], &g, sym);
            }
        }
        CHECK(g.state == PJ_OVER, "bots never finished");
        if (g.pairs[0] > g.pairs[1]) (*wins)++;
        if (g.pairs[0] == g.pairs[1]) (*ties)++;
        *share += (double)g.pairs[0] / (g.n / 2);
    }
    *share /= n;
}

static void test_bots(void)
{
    static const char *NAME[4] = { "Distraida", "Atenta", "Memoriosa", "Infalible" };
    for (int s = 1; s <= 3; s += 2) {
        double last = -1;
        for (int l = 0; l < PJ_LEVELS; l++) {
            int w, t;
            double sh;
            play_bots(l, s, 4000, &w, &t, &sh);
            printf("bots %dx%d: %-9s vs Infalible: wins %4.1f%%, ties %4.1f%%, pairs %4.1f%%\n",
                   COLS[s], ROWS[s], NAME[l], w * 100.0 / 4000, t * 100.0 / 4000, sh * 100);
            CHECK(sh > last, "level %d is not better than the one below", l);
            last = sh;
        }
    }
}

static void test_lockstep(void)
{
    uint32_t r = 4242;
    int diverged = 0, same_deal = 0;
    for (int k = 0; k < 4000; k++) {
        int s = k % 4;
        uint32_t seed = pj_rng(&r);
        pj_game_t host, guest, other;
        pj_new(&host, COLS[s], ROWS[s], seed, true, k & 1);
        pj_new(&guest, COLS[s], ROWS[s], seed, true, k & 1);
        pj_new(&other, COLS[s], ROWS[s], seed + 1, true, k & 1);
        if (memcmp(host.c, other.c, sizeof host.c) == 0) same_deal++;
        while (host.state != PJ_OVER) {
            int i = random_down(&host, &r, -1);
            if (pj_hash(&host) != pj_hash(&guest)) { diverged++; break; }
            pj_pick(&host, i);
            pj_pick(&guest, i);
            if (host.state == PJ_JUDGE) {
                pj_judge(&host);
                pj_judge(&guest);
            }
        }
        if (pj_hash(&host) != pj_hash(&guest)) diverged++;
    }
    CHECK(!diverged, "%d games diverged", diverged);
    CHECK(same_deal < 4, "%d deals equal with the next seed", same_deal);
    printf("lockstep: 4000 games, %d diverged, %d deals equal to the next seed's\n", diverged, same_deal);
}

int main(void)
{
    test_random();
    test_bots();
    test_lockstep();
    printf(fails ? "FAILED: %d\n" : "ok\n", fails);
    return fails ? 1 : 0;
}
