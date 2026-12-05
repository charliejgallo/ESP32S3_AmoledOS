/*
 * PALABRA - the rules' bench, on the Mac:
 *
 *   cc -O2 -I apps/palabra/main -o /tmp/palh apps/palabra/tools/pal_harness.c \
 *      apps/palabra/main/pal_game.c
 *   /tmp/palh apps/palabra/assets/palabra.pak
 *
 * Scores a few words with repeated letters against what Wordle gives, loads
 * each language of the pack, checks that every solution is an accepted
 * guess and that the accepted list is sorted, and plays the streak through
 * a missed day.
 */
#include "pal_game.h"

#include <stdio.h>
#include <string.h>

static int fails;

static void score(const char *sol, const char *guess, const char *want)
{
    uint8_t s[PAL_LEN], g[PAL_LEN], m[PAL_LEN];
    pal_parse(sol, s, PAL_LEN);
    pal_parse(guess, g, PAL_LEN);
    pal_score(s, g, m);
    char got[PAL_LEN + 1];
    for (int i = 0; i < PAL_LEN; i++) got[i] = "?.yg"[m[i]];
    got[PAL_LEN] = 0;
    if (strcmp(got, want) != 0) {
        printf("FAIL score %s %s: %s, want %s\n", sol, guess, got, want);
        fails++;
    }
}

int main(int argc, char **argv)
{
    /* . grey, y yellow, g green */
    score("ABBEY", "BABES", "yygg.");
    score("ABBEY", "KEBAB", ".ygyy");
    score("ABBEY", "ABYSS", "ggy..");
    score("CRANE", "EERIE", "..y.g");
    score("SPEED", "EERIE", "yy...");
    score("LLAMA", "ALLAY", "ygyy.");
    score("ÑANDU", "ÑANDU", "ggggg");
    score("MÜLLS", "MULLS", "g.ggg");

    uint8_t w[PAL_LEN];
    char txt[32];
    pal_parse("arbol", w, PAL_LEN);
    pal_word_text(w, 1, txt, sizeof txt);
    if (strcmp(txt, "ÁRBOL") != 0) printf("FAIL accent: %s\n", txt), fails++;

    pal_stats_t st = { 0 };
    int32_t d = pal_days(2026, 12, 1);
    pal_stats_daily(&st, d, true, 3);
    pal_stats_daily(&st, d, true, 3);           /* counted once */
    pal_stats_daily(&st, d + 1, true, 4);
    if (st.played != 2 || st.streak != 2 || st.best != 2) printf("FAIL streak 1\n"), fails++;
    if (pal_stats_streak(&st, d + 3) != 0) printf("FAIL streak after a missed day\n"), fails++;
    pal_stats_daily(&st, d + 3, true, 2);
    if (st.streak != 1 || st.best != 2) printf("FAIL streak 2\n"), fails++;
    pal_stats_daily(&st, d + 4, false, 6);
    if (st.streak != 0 || st.won != 3) printf("FAIL streak 3\n"), fails++;
    if (pal_days(1970, 1, 1) != 0 || pal_days(2026, 12, 4) - d != 3) printf("FAIL days\n"), fails++;

    if (argc > 1) {
        for (int l = 0; l < PAL_LANGS; l++) {
            pal_dict_t dict = { .lang = -1 };
            if (!pal_dict_load(&dict, argv[1], l)) {
                printf("FAIL load %d\n", l);
                fails++;
                continue;
            }
            int bad = 0, unsorted = 0, acc = 0;
            for (int i = 1; i < dict.nacc; i++) unsorted += dict.acc[i] <= dict.acc[i - 1];
            for (int i = 0; i < dict.nsol; i++) {
                pal_dict_solution(&dict, i, w, &acc);
                bad += !pal_dict_has(&dict, w);
                for (int k = 0; k < PAL_LEN; k++) bad += (w[k] < 1 || w[k] > PAL_LETTERS);
            }
            pal_dict_solution(&dict, 0, w, &acc);
            pal_word_text(w, acc, txt, sizeof txt);
            printf("%d: %d solutions, %d accepted, day #1 %s; %d bad, %d out of order\n", l, dict.nsol,
                   dict.nacc, txt, bad, unsorted);
            fails += bad + unsorted;
            pal_dict_free(&dict);
        }
    }
    printf(fails ? "%d FAILED\n" : "all good\n", fails);
    return fails != 0;
}
