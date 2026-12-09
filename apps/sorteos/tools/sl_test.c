/*
 * Sorteos: tests for the lists parser and the wheel, without LVGL.
 *
 *   cc -O2 -Wall -Wextra -I apps/sorteos/main apps/sorteos/tools/sl_test.c \
 *      apps/sorteos/main/so_lists.c apps/sorteos/main/so_wheel.c -lm -o /tmp/sl_test && /tmp/sl_test
 *
 * It also times sw_layout() and sw_paint() on the Mac, as a scale for what
 * they cost on the board (multiply by 20-30, docs/APP-GUIDE.md).
 */
#include "so_lists.h"
#include "so_wheel.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int fails;

#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static sl_lists_t L;

static int parse(const char *t)
{
    return sl_parse(&L, t, strlen(t));
}

static void test_lists(void)
{
    CHECK(parse("") == 0);
    CHECK(parse("\n\n   \n") == 0);

    CHECK(parse("Ana\nBeto\n") == 1);
    CHECK(L.list[0].title[0] == '\0' && L.list[0].count == 2);
    CHECK(strcmp(sl_name(&L, 0, 1), "Beto") == 0);

    /* BOM, CRLF, spaces, blank lines, empty lists dropped */
    CHECK(parse("\xEF\xBB\xBF# Uno \r\n  Ana  \r\n\r\n#Vacia\n#  Dos\nBeto\n\n") == 2);
    CHECK(strcmp(L.list[0].title, "Uno") == 0 && L.list[0].count == 1);
    CHECK(strcmp(sl_name(&L, 0, 0), "Ana") == 0);
    CHECK(strcmp(L.list[1].title, "Dos") == 0 && L.list[1].count == 1);
    CHECK(L.list[1].first == 1);

    /* names before the first title, then a titled list */
    CHECK(parse("x\n# T\ny\nz") == 2);
    CHECK(L.list[1].count == 2 && strcmp(sl_name(&L, 1, 1), "z") == 0);

    /* a long name is cut on a UTF-8 boundary: 46 ASCII + "é" (2 bytes) +
     * "x" = 49 bytes, the limit is 47 plus the NUL */
    char line[80];
    memset(line, 'a', 46);
    strcpy(line + 46, "\xC3\xA9x");
    CHECK(parse(line) == 1);
    CHECK(strlen(sl_name(&L, 0, 0)) == 46);

    /* limits: 13 lists keep 12, 70 names keep 64 */
    char *big = malloc(16000);
    big[0] = '\0';
    for (int i = 0; i < 13; i++) {
        char b[32];
        snprintf(b, sizeof b, "# L%d\nn\n", i);
        strcat(big, b);
    }
    CHECK(parse(big) == SL_MAX_LISTS && L.truncated);
    big[0] = '\0';
    for (int i = 0; i < 70; i++) {
        char b[16];
        snprintf(b, sizeof b, "n%d\n", i);
        strcat(big, b);
    }
    CHECK(parse(big) == 1 && L.list[0].count == SL_MAX_NAMES && L.truncated);
    free(big);
}

static void test_wheel(void)
{
    for (int n = 2; n <= SW_MAX_SLICES; n++) {
        for (int i = 0; i < n; i++) {
            CHECK(sw_slice_at_deg(n, sw_slice_mid_deg(n, i)) == i);
            CHECK(sw_slice_at_deg(n, sw_slice_mid_deg(n, i) + 360.0f * 3) == i);
        }
    }
    CHECK(sw_slice_at_deg(4, -1.0f) == 3);

    const int size = 232;
    uint8_t  *maps = malloc((size_t)size * size * 4);
    uint16_t *px   = malloc((size_t)size * size * 2);
    sw_wheel_t w;
    sw_init(&w, size, maps);

    clock_t t0 = clock();
    sw_layout(&w, 12);
    clock_t t1 = clock();
    for (int k = 0; k < 10; k++) {
        sw_paint(&w, px, k % 12);
    }
    clock_t t2 = clock();

    /* the pixel just right of the top centre, inside the disc, is slice 0;
     * just left of it, the last slice; the corners are outside */
    int c = size / 2;
    CHECK(w.slice[(c - 60) * size + c + 3] == 0);
    CHECK(w.slice[(c - 60) * size + c - 4] == 11);
    CHECK(w.rim[0] == 0 && px[0] == 0);
    CHECK(w.disc[c * size + c] == 255);

    printf("layout %.2f ms, paint %.2f ms (Mac)\n",
           1000.0 * (double)(t1 - t0) / CLOCKS_PER_SEC,
           100.0 * (double)(t2 - t1) / CLOCKS_PER_SEC);
    free(maps);
    free(px);
}

int main(void)
{
    test_lists();
    test_wheel();
    printf(fails ? "%d FAILED\n" : "all ok\n", fails);
    return fails ? 1 : 0;
}
