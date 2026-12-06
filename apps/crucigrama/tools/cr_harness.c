/*
 * CRUCIGRAMA - the bench: cr_core.c on the Mac, without the screen.
 *
 *   cc -O2 -I apps/crucigrama/main -o /tmp/crh apps/crucigrama/tools/cr_harness.c \
 *      apps/crucigrama/main/cr_core.c
 *   /tmp/crh pack apps/crucigrama/assets/crucigrama.pak    every puzzle, typed in
 *   /tmp/crh save /tmp/x.dat                                the save and the streak
 *
 * "pack" opens every puzzle of every language and solves it the way a
 * person would with the keyboard: it types the letter of the square under
 * the cursor and lets the cursor move by itself, so it checks the pack
 * (grids, words, clues) and the cursor's walk (it must reach every square)
 * at once. Then a reveal, a check and an erase on each one.
 */
#include "cr_core.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;

#define EXPECT(c, ...) do { if (!(c)) { fails++; printf("FAIL " __VA_ARGS__); printf("\n"); } } while (0)

static void one(cr_pack_t *pk, int li, int i)
{
    cr_play_t g;
    memset(&g, 0, sizeof g);
    EXPECT(cr_pack_get(pk, li, i, &g.p), "%s #%d does not load", pk->lang[li].code, i);
    EXPECT(g.p.nwords >= 4, "%s #%d has %d words", pk->lang[li].code, i, g.p.nwords);
    for (int k = 0; k < g.p.nwords; k++) {
        EXPECT(strlen(g.p.w[k].clue) >= 2, "%s #%d word %d without a clue", pk->lang[li].code, i, k);
    }
    for (int c = 0; c < CR_CELLS; c++) {
        if (g.p.sol[c]) {
            EXPECT(g.p.wa[c] >= 0 && g.p.wd[c] >= 0, "%s #%d square %d not crossed", pk->lang[li].code, i, c);
        }
    }
    cr_play_start(&g);
    int steps = 0;
    while (!cr_play_solved(&g) && steps < 60) {
        cr_play_type(&g, g.p.sol[g.cur]);
        steps++;
    }
    int whites = 0;
    for (int c = 0; c < CR_CELLS; c++) {
        whites += g.p.sol[c] != 0;
    }
    EXPECT(cr_play_solved(&g) && steps == whites, "%s #%d typed in %d steps for %d squares",
           pk->lang[li].code, i, steps, whites);

    /* the hints, on a fresh one */
    memset(&g.r, 0, sizeof g.r);
    cr_play_start(&g);
    EXPECT(cr_play_reveal_word(&g), "%s #%d reveal word", pk->lang[li].code, i);
    EXPECT(cr_play_reveal_letter(&g), "%s #%d reveal letter", pk->lang[li].code, i);
    cr_play_type(&g, 'Q' == g.p.sol[g.cur] ? 'Z' : 'Q');
    int bad = cr_play_check(&g);
    EXPECT(bad <= 1, "%s #%d check says %d", pk->lang[li].code, i, bad);
    for (int k = 0; k < 40; k++) {
        cr_play_erase(&g);
    }
    int n = 0;
    while (!cr_play_solved(&g) && n++ < 200) {
        if (!cr_play_reveal_letter(&g)) {
            break;
        }
    }
    EXPECT(cr_play_solved(&g) && (g.r.flags & CR_F_HELP), "%s #%d reveal all", pk->lang[li].code, i);
}

static int cmd_pack(const char *path)
{
    cr_pack_t pk;
    if (!cr_pack_open(&pk, path)) {
        printf("cannot open %s\n", path);
        return 1;
    }
    for (int li = 0; li < pk.nlang; li++) {
        for (int i = 0; i < pk.lang[li].count; i++) {
            one(&pk, li, i);
        }
        printf("%s: %d puzzles, %u clues, edition %08x\n", pk.lang[li].code, pk.lang[li].count,
               (unsigned)pk.lang[li].nclues, (unsigned)pk.lang[li].edition);
    }
    cr_pack_close(&pk);
    printf(fails ? "%d FAILS\n" : "all good\n", fails);
    return fails != 0;
}

static int cmd_save(const char *path)
{
    remove(path);
    cr_save_t s;
    cr_save_open(&s, path);
    int32_t d0 = cr_days(2026, 12, 4);
    cr_save_edition(&s, 1, 0x1234);
    cr_rec_t r;
    memset(&r, 0, sizeof r);
    r.put[3] = 'A';
    r.flags = CR_F_STARTED;
    r.secs = 77;
    EXPECT(cr_save_put(&s, 1, 17, &r), "put");
    cr_rec_t back;
    EXPECT(cr_save_get(&s, 1, 17, &back) && back.secs == 77 && back.put[3] == 'A', "get");
    cr_save_edition(&s, 1, 0x1234);
    EXPECT(cr_save_get(&s, 1, 17, &back) && back.secs == 77, "same edition keeps it");
    cr_save_edition(&s, 0, 0x9999);
    EXPECT(cr_save_get(&s, 1, 17, &back) && back.secs == 77, "another language's edition keeps it");
    cr_save_edition(&s, 1, 0x4321);
    EXPECT(cr_save_get(&s, 1, 17, &back) && back.secs == 0, "a new edition forgets it");

    cr_save_solved(&s, d0, d0, false);
    cr_save_solved(&s, d0 + 1, d0 + 1, true);
    cr_save_solved(&s, d0 - 5, d0 + 1, false);     /* an old one: no streak */
    EXPECT(s.st.streak == 2 && s.st.best == 2 && s.st.solved == 3 && s.st.clean == 2, "streak 2: %d %d %d %d",
           (int)s.st.streak, (int)s.st.best, (int)s.st.solved, (int)s.st.clean);
    EXPECT(cr_save_streak_now(&s, d0 + 2) == 2, "kept the next day");
    EXPECT(cr_save_streak_now(&s, d0 + 3) == 0, "lost after a missed day");
    cr_save_solved(&s, d0 + 4, d0 + 4, false);
    EXPECT(s.st.streak == 1 && s.st.best == 2, "starts again");
    cr_save_t s2;
    cr_save_open(&s2, path);
    EXPECT(s2.st.streak == 1 && s2.st.best == 2 && s2.st.solved == 4, "read back");

    int y, m, d;
    cr_civil(d0, &y, &m, &d);
    EXPECT(y == 2026 && m == 12 && d == 4, "civil");
    EXPECT(cr_days(2026, 12, 1) == CR_EPOCH_DAY, "epoch");
    EXPECT(cr_daily_index(CR_EPOCH_DAY - 1, 366) == 365, "before the epoch");
    printf(fails ? "%d FAILS\n" : "all good\n", fails);
    return fails != 0;
}

int main(int argc, char **argv)
{
    if (argc == 3 && !strcmp(argv[1], "pack")) {
        return cmd_pack(argv[2]);
    }
    if (argc == 3 && !strcmp(argv[1], "save")) {
        return cmd_save(argv[2]);
    }
    printf("usage: crh pack <crucigrama.pak> | crh save <tmp file>\n");
    return 2;
}
