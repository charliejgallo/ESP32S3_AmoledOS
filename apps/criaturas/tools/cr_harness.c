/*
 * Criaturas - the rules on the Mac: time away, the cap, an egg hatching in
 * the middle of an absence, the clock going back, and a long game played by
 * a greedy player.
 *
 *     cc -O1 -Wall -I apps/criaturas/main apps/criaturas/tools/cr_harness.c \
 *        apps/criaturas/main/cr_game.c -o /tmp/cr_harness && /tmp/cr_harness
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cr_game.h"

static int fails;

#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
    printf(__VA_ARGS__); printf("\n"); } } while (0)

int main(void)
{
    cr_game_t g;
    cr_away_t r;
    int32_t t = 1800000000;

    cr_new(&g, t);
    cr_advance(&g, t + 10, &r);
    CHECK(r.hatched == -1 && g.egg_on, "the first egg is not due at 10 s");
    cr_advance(&g, t + 30, &r);
    CHECK(r.hatched == 0 && g.nest[0].used && g.nest[0].body == 0, "the phoenix hatches");
    CHECK(r.gained == 1, "10 s of a phoenix at 600/h is 1 essence (got %llu)",
          (unsigned long long)r.gained);
    CHECK(cr_seen(&g, 0, 0) && cr_species_open(&g, 1) && !cr_species_open(&g, 2),
          "the phoenix opens the dragon");

    /* an hour away */
    uint64_t e0 = g.essence;
    cr_advance(&g, t + 30 + 3600, &r);
    CHECK(g.essence - e0 == 600, "an hour is 600 (got %llu)", (unsigned long long)(g.essence - e0));

    /* twenty hours away count twelve */
    e0 = g.essence;
    cr_advance(&g, t + 30 + 3600 + 20 * 3600, &r);
    CHECK(r.away_s == 20 * 3600 && r.counted_s == 12 * 3600, "the cap");
    CHECK(g.essence - e0 == 600 * 12, "twelve hours of production (got %llu)",
          (unsigned long long)(g.essence - e0));

    /* an egg that hatches two hours into a five-hour absence */
    int32_t now = g.stamp;
    g.essence = 1000;
    CHECK(cr_buy_egg(&g, 1, now), "buy a dragon");
    g.egg_ready = now + 2 * 3600;
    e0 = g.essence;
    cr_advance(&g, now + 5 * 3600, &r);
    CHECK(r.hatched == 1 && g.nest[1].body == 1, "the dragon hatched in nest 1");
    CHECK(r.gained == 600 * 5 + 1500 * 3, "2 h of phoenix, then 3 h of both (got %llu)",
          (unsigned long long)r.gained);

    /* the clock goes back */
    now = g.stamp;
    e0 = g.essence;
    cr_advance(&g, now - 3600, &r);
    CHECK(g.essence == e0 && g.stamp == now - 3600, "a clock that went back gives nothing");

    /* a full house: the egg waits */
    g.open = 2;
    g.essence = 100000;
    now = g.stamp;
    CHECK(cr_buy_egg(&g, 2, now), "buy a kitsune");
    cr_advance(&g, now + 3600, &r);
    CHECK(r.hatched == -1 && r.egg_waiting, "no free nest: it waits");
    g.essence += 2000;
    CHECK(cr_open_nest(&g), "open the third nest");
    cr_advance(&g, now + 3601, &r);
    CHECK(r.hatched == 2, "and it hatches in the new nest");

    /* crosses */
    g.nest[0].level = CR_ADULT_LVL;
    g.nest[1].level = CR_ADULT_LVL;
    CHECK(cr_can_cross(&g.nest[0], &g.nest[1]), "two adults of two elements cross");
    g.essence = 10000;
    now = g.stamp;
    CHECK(cr_buy_cross(&g, 0, 1, now), "buy the cross");
    CHECK(g.egg_body == 0 && g.egg_elem == 1, "phoenix of jade");
    g.essence += 5000;
    cr_release(&g, 2);
    cr_advance(&g, now + cr_cross_s(&g.nest[0], &g.nest[1]), &r);
    CHECK(r.hatched == 2 && cr_is_rare(&g.nest[2]) && cr_seen(&g, 0, 1), "a rare one");
    CHECK(cr_beast_rate(&g.nest[2]) == (600 + 1500) * 3 / 2, "rare production");

    /* a greedy player, opening every two hours for sixty days */
    cr_new(&g, t);
    now = t;
    int first_day[CR_N_SPECIES];
    for (int i = 0; i < CR_N_SPECIES; i++) {
        first_day[i] = -1;
    }
    for (int step = 0; step < 60 * 12; step++) {
        now += 2 * 3600;
        cr_advance(&g, now, NULL);
        for (int s = 0; s < CR_N_SPECIES; s++) {
            if (first_day[s] < 0 && cr_seen(&g, s, s)) {
                first_day[s] = (now - t) / 3600;
            }
        }
        bool again = true;
        while (again) {
            again = false;
            int next = 0;
            while (next < CR_N_SPECIES && cr_seen(&g, next, next)) {
                next++;
            }
            if (!g.egg_on && next < CR_N_SPECIES && cr_free_nest(&g) >= 0 &&
                cr_buy_egg(&g, next, now)) {
                again = true;
                continue;
            }
            if (cr_free_nest(&g) < 0 && cr_open_nest(&g)) {
                again = true;
                continue;
            }
            int best = -1;
            uint64_t bc = 0;
            for (int i = 0; i < CR_NESTS; i++) {
                uint64_t c = cr_upgrade_cost(&g.nest[i]);
                if (c && (best < 0 || c < bc)) {
                    best = i;
                    bc = c;
                }
            }
            if (best >= 0 && cr_upgrade(&g, best)) {
                again = true;
            }
            if (cr_free_nest(&g) < 0 && !g.egg_on && next < CR_N_SPECIES &&
                g.essence >= cr_egg_cost(next) + cr_egg_cost(next) / 4) {
                int weak = 0;
                for (int i = 1; i < CR_NESTS; i++) {
                    if (cr_beast_rate(&g.nest[i]) < cr_beast_rate(&g.nest[weak])) {
                        weak = i;
                    }
                }
                cr_release(&g, weak);
                again = cr_buy_egg(&g, next, now);
            }
        }
    }
    printf("first of each species, in hours (a visit every 2 h, no games, no crosses):\n");
    for (int s = 0; s < CR_N_SPECIES; s++) {
        printf("  %d: %d\n", s, first_day[s]);
    }
    printf("%s (%d failures)\n", fails ? "FAILED" : "ok", fails);
    return fails ? 1 : 0;
}
