/*
 * Habitos - checks of hb_core.c without the watch.
 *
 *   cc -std=c11 -Wall -Wextra -I apps/habitos/main apps/habitos/tools/hb_harness.c \
 *      apps/habitos/main/hb_core.c -o /tmp/hb_harness && /tmp/hb_harness
 */
#include "hb_core.h"

#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static const char DEFS[] =
    "\xEF\xBB\xBF# comment\n"
    "caminar|si|Caminar|||1|0\n"
    "agua|cuenta|Agua|vasos|8|1|1\r\n"
    "peso|valor|Peso|kg|70|0.1|2\n"
    "animo|animo|\xC3\x81nimo\n"
    "Mal id|si|x\n"
    "agua|si|duplicate\n"
    "\n";

int main(void)
{
    /* dates */
    CHECK(hb_day(1970, 1, 1) == 0);
    CHECK(hb_wday(hb_day(2026, 12, 20)) == 0);        /* a Sunday */
    for (int32_t d = 18000; d < 22000; d += 37) {
        int y, m, dd;
        hb_civil(d, &y, &m, &dd);
        CHECK(hb_day(y, m, dd) == d);
    }

    /* values */
    CHECK(hb_val_parse("72.4", NULL) == 7240);
    CHECK(hb_val_parse("72,45", NULL) == 7245);
    CHECK(hb_val_parse("8", NULL) == 800);
    CHECK(hb_val_parse("-0.5", NULL) == -50);
    CHECK(hb_val_parse("abc", NULL) == HB_NONE);
    char b[16];
    hb_val_fmt(7240, 1, b, sizeof b);  CHECK(strcmp(b, "72.4") == 0);
    hb_val_fmt(-50, 1, b, sizeof b);   CHECK(strcmp(b, "-0.5") == 0);
    hb_val_fmt(800, 0, b, sizeof b);   CHECK(strcmp(b, "8") == 0);
    hb_val_fmt(7245, 2, b, sizeof b);  CHECK(strcmp(b, "72.45") == 0);

    /* the habits */
    hb_data_t d;
    memset(&d, 0, sizeof d);
    d.ndefs = hb_defs_parse(DEFS, sizeof DEFS - 1, d.defs, HB_MAX_HABITS);
    CHECK(d.ndefs == 4);
    CHECK(d.defs[1].type == HB_COUNT && d.defs[1].goal == 800 && strcmp(d.defs[1].unit, "vasos") == 0);
    CHECK(d.defs[2].type == HB_VALUE && d.defs[2].step == 10 && d.defs[2].dec == 1);
    CHECK(d.defs[3].type == HB_MOOD && d.defs[3].color == 3);
    char out[1024];
    size_t n = hb_defs_write(d.defs, d.ndefs, out, sizeof out);
    hb_def_t again[HB_MAX_HABITS];
    CHECK(n > 0 && hb_defs_parse(out, n, again, HB_MAX_HABITS) == 4);
    CHECK(memcmp(again, d.defs, sizeof again[0] * 4) == 0);

    /* records: the watch and the page disagree, the later stamp wins */
    static const char WATCH[] =
        "2026-12-18 caminar 1 20261218100000\n"
        "2026-12-19 caminar 1 20261219100000\n"
        "2026-12-20 agua 3 20261220090000\n"
        "2026-12-20 agua 5 20261220110000\n"
        "2026-12-20 peso 72.4 20261220070000\n"
        "2026-12-17 caminar 1 20261217100000\n"
        "2026-12-16 borrado 1 20261216100000\n"     /* unknown habit */
        "2026-12-15 caminar 1 2026121510\n";        /* cut short */
    static const char WEB[] =
        "2026-12-20 agua 4 20261220100000\n"        /* older than the watch's 5 */
        "2026-12-20 peso 72.6 20261220080000\n"     /* newer than the watch's 72.4 */
        "2026-12-19 caminar - 20261220120000\n"     /* the page erased it */
        "2026-12-10 peso 73 20261210080000";        /* no newline at the end */
    hb_vec_t w = { 0 }, p = { 0 };
    CHECK(hb_recs_parse(WATCH, sizeof WATCH - 1, d.defs, d.ndefs, HB_SRC_WATCH, &w) == 7);
    CHECK(hb_recs_parse(WEB, sizeof WEB - 1, d.defs, d.ndefs, HB_SRC_WEB, &p) == 4);
    hb_recs_reduce(&w, false);
    hb_recs_reduce(&p, false);
    CHECK(w.n == 5);
    hb_data_build(&d, &w, &p);
    int32_t today = hb_day(2026, 12, 20);
    CHECK(hb_get(&d, 1, today) == 500);
    CHECK(hb_get(&d, 2, today) == 7260);
    CHECK(hb_get(&d, 0, today - 1) == HB_NONE);
    CHECK(hb_get(&d, 0, today - 2) == 100);
    int32_t at = 0;
    CHECK(hb_last_before(&d, 2, today - 1, &at) == 7300 && at == hb_day(2026, 12, 10));

    /* streaks: caminar 17, 18 done, 19 erased -> 0 today (yesterday missing) */
    CHECK(hb_streak(&d, 0, today) == 0);
    CHECK(hb_best(&d, 0) == 2);
    /* mark yesterday on the watch: a later stamp than the page's erase */
    hb_stamp_t now = { 20261220, 110000 }, old;
    CHECK(hb_get_stamp(&d, 0, today - 1, &old));
    hb_set(&d, 0, today - 1, 100, hb_stamp_after(now, &old));
    CHECK(hb_streak(&d, 0, today) == 3);       /* 17,18,19; today not yet */
    hb_set(&d, 0, today, 100, now);
    CHECK(hb_streak(&d, 0, today) == 4 && hb_best(&d, 0) == 4);
    /* water: 5 of 8 does not count; 8 does */
    CHECK(hb_streak(&d, 1, today) == 0);
    hb_set(&d, 1, today, 800, now);
    CHECK(hb_streak(&d, 1, today) == 1);

    /* a clock behind the other side's still wins */
    hb_stamp_t late = { 20261221, 90000 }, behind = { 20261220, 50000 };
    hb_stamp_t s = hb_stamp_after(behind, &late);
    CHECK(hb_stamp_cmp(s, late) > 0);

    /* lines round-trip */
    hb_rec_t r = { .day = today, .habit = 2, .val = 7245, .stamp = { 20261220, 70000 } };
    n = hb_rec_line(&r, d.defs, out, sizeof out);
    CHECK(strcmp(out, "2026-12-20 peso 72.45 20261220070000\n") == 0);
    hb_vec_t one = { 0 };
    CHECK(hb_recs_parse(out, n, d.defs, d.ndefs, HB_SRC_WATCH, &one) == 1 && one.v[0].val == 7245);
    r.val = HB_NONE;
    hb_rec_line(&r, d.defs, out, sizeof out);
    CHECK(strcmp(out, "2026-12-20 peso - 20261220070000\n") == 0);

    hb_vec_free(&w);
    hb_vec_free(&p);
    hb_vec_free(&one);
    hb_data_free(&d);
    printf(fails ? "%d FAILED\n" : "all ok\n", fails);
    return fails != 0;
}
