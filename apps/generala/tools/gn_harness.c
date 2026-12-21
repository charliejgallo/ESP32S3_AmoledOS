/*
 * Generala - the rules and the machine, off the watch.
 *
 *     cc -O2 -I../main gn_harness.c ../main/gn_rules.c -o /tmp/gn_harness
 *     /tmp/gn_harness [games]
 *
 * Checks the scoring against hands worked out by hand, then lets the machine
 * play whole solo games and prints its average, how often it fills each box
 * and how long a decision takes. It is what the box values in gn_rules.c
 * were tuned with.
 */
#include "gn_rules.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int fails;

static void expect(int cat, const char *hand, int served, int16_t gen, int want)
{
    uint8_t d[5];
    for (int i = 0; i < 5; i++) {
        d[i] = (uint8_t)(hand[i] - '0');
    }
    int16_t sheet[GN_NCAT];
    for (int i = 0; i < GN_NCAT; i++) {
        sheet[i] = GN_EMPTY;
    }
    sheet[GN_GENERALA] = gen;
    int got = gn_score(cat, d, served, sheet);
    if (got != want) {
        printf("FAIL cat %d hand %s served %d: %d, want %d\n", cat, hand, served, got, want);
        fails++;
    }
}

static uint32_t rng = 12345;
static int roll(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return (int)(rng % 6) + 1;
}

int main(int argc, char **argv)
{
    expect(GN_C3, "33415", 0, GN_EMPTY, 6);
    expect(GN_C6, "66666", 0, GN_EMPTY, 30);
    expect(GN_ESCALERA, "12345", 0, GN_EMPTY, 20);
    expect(GN_ESCALERA, "54362", 1, GN_EMPTY, 25);
    expect(GN_ESCALERA, "13456", 0, GN_EMPTY, 20);
    expect(GN_ESCALERA, "12456", 0, GN_EMPTY, 0);
    expect(GN_ESCALERA, "12346", 0, GN_EMPTY, 0);
    expect(GN_FULL, "33355", 0, GN_EMPTY, 30);
    expect(GN_FULL, "25252", 1, GN_EMPTY, 35);
    expect(GN_FULL, "33333", 0, GN_EMPTY, 0);
    expect(GN_POKER, "44441", 0, GN_EMPTY, 40);
    expect(GN_POKER, "44444", 1, GN_EMPTY, 45);
    expect(GN_POKER, "44411", 0, GN_EMPTY, 0);
    expect(GN_GENERALA, "22222", 0, GN_EMPTY, 50);
    expect(GN_GENERALA, "22223", 0, GN_EMPTY, 0);
    expect(GN_DOBLE, "55555", 0, GN_EMPTY, 0);
    expect(GN_DOBLE, "55555", 0, 0, 0);
    expect(GN_DOBLE, "55555", 0, 50, 100);
    printf("scoring: %s\n", fails ? "FAILED" : "ok");

    int games = argc > 1 ? atoi(argv[1]) : 200;
    void *mem = malloc(GN_AI_MEM);
    gn_ai_t ai;
    gn_ai_init(&ai, mem);

    long total = 0, filled[GN_NCAT] = { 0 }, sums[GN_NCAT] = { 0 };
    int  best = 0, worst = 1000, servidas = 0;
    clock_t t0 = clock();
    long decisions = 0;
    for (int g = 0; g < games; g++) {
        int16_t sheet[GN_NCAT];
        for (int i = 0; i < GN_NCAT; i++) {
            sheet[i] = GN_EMPTY;
        }
        for (int turn = 0; turn < GN_NCAT; turn++) {
            uint8_t d[5];
            uint8_t keep = 0;
            int rolls = 0;
            bool served = false;
            while (rolls < 3) {
                for (int i = 0; i < 5; i++) {
                    if (!(keep & (1 << i))) {
                        d[i] = (uint8_t)roll();
                    }
                }
                rolls++;
                served = rolls == 1;
                if (served && gn_is_generala(d)) {
                    servidas++;
                }
                if (rolls == 3) {
                    break;
                }
                keep = gn_ai_keep(&ai, d, 3 - rolls, served, sheet);
                decisions++;
                if (keep == 0x1F) {
                    break;
                }
            }
            int box = gn_ai_box(d, served, sheet);
            sheet[box] = (int16_t)gn_score(box, d, served, sheet);
        }
        int t = gn_sheet_total(sheet);
        total += t;
        best  = t > best ? t : best;
        worst = t < worst ? t : worst;
        for (int i = 0; i < GN_NCAT; i++) {
            if (sheet[i] > 0) {
                filled[i]++;
                sums[i] += sheet[i];
            }
        }
    }
    double secs = (double)(clock() - t0) / CLOCKS_PER_SEC;
    static const char *names[GN_NCAT] = { "1", "2", "3", "4", "5", "6",
        "escalera", "full", "poker", "generala", "doble" };
    printf("%d games: average %.1f, best %d, worst %d, served generalas %d\n",
           games, (double)total / games, best, worst, servidas);
    for (int i = 0; i < GN_NCAT; i++) {
        printf("  %-9s scored in %5.1f%% of games, %5.1f on average\n", names[i],
               100.0 * filled[i] / games, (double)sums[i] / games);
    }
    printf("%.3f ms per decision on this machine\n", 1000.0 * secs / (double)decisions);
    free(mem);
    return fails ? 1 : 0;
}
