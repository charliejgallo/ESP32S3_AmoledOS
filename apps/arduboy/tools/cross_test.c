/* The cross against made-up panels that get two fingers' heights wrong in the
 * ways seen on the watch (docs/GESTURES.md), and against samples of a game.
 *   cc -O2 -I../../../components/aos_ui/include cross_test.c -lm -o /tmp/cross_test && /tmp/cross_test */
#include "aos_cross.h"
#include <stdio.h>
#include <stdlib.h>

#define DX 92
#define DY 306
static int old_h, old_v;
static void old_dirs(float dx, float dy)        /* the first version */
{
    float ax = fabsf(dx), ay = fabsf(dy);
    old_h = ax * 12 > ay * 5 ? (dx < 0 ? -1 : 1) : 0;
    old_v = ay * 12 > ax * 5 ? (dy < 0 ? -1 : 1) : 0;
}
static float drawn(float x, float left, float right)    /* the seam is at 288 in all three */
{
    return x <= 283 ? left : x >= 293 ? right : left + (right - left) * (x - 283) / 10;
}
static float r(float a) { return a * (2.0f * (float)rand() / (float)RAND_MAX - 1.0f); }

/* Ardu-Racer on the watch, 2026-12-29, two games, A held and steering: what the panel
 * said when the directions changed. What was meant is read from the columns
 * afterwards, and where A rested from the samples around; those of a thumb
 * passing through the middle, or going up or down, are left out. With h 0 the
 * thumb had come back to the middle. */
static const struct { int xc, yc, xb, yb, rest, h; } GAME[] = {
    { 156, 333, 244, 333, 333,  1 }, { 125, 331, 224, 333, 333,  1 }, {  49, 328, 233, 323, 333, -1 },
    { 106, 309, 233, 322, 322,  1 }, { 110, 330, 228, 332, 335,  1 }, {  36, 329, 248, 336, 335, -1 },
    {  61, 330, 248, 335, 335, -1 }, {  39, 328, 248, 335, 335, -1 }, {  59, 319, 214, 333, 333, -1 },
    {  65, 324, 214, 333, 333, -1 }, { 133, 307, 226, 337, 337,  1 }, {  44, 344, 235, 357, 350, -1 },
    { 112, 333, 214, 339, 339,  1 }, { 107, 331, 196, 335, 334,  1 }, {  59, 344, 241, 344, 347, -1 },
    { 108, 326, 200, 346, 337,  1 }, { 111, 338, 220, 346, 346,  1 }, {  48, 332, 230, 342, 343, -1 },
    {  90, 341, 220, 338, 338,  0 }, {  94, 333, 208, 339, 347,  0 }, {  84, 330, 220, 335, 339,  0 },
    {  91, 334, 230, 348, 351,  0 }, {  87, 331, 230, 337, 337,  0 }, {  85, 328, 235, 334, 336,  0 },
};

int main(void)
{
    static const int D[8][2] = { {1,0},{-1,0},{0,1},{0,-1},{1,1},{1,-1},{-1,1},{-1,-1} };
    static const char *N[4] = { "heights right", "crossed at random", "both the average", "mixed by any amount" };
    int failed = 0, n_game = (int)(sizeof GAME / sizeof *GAME), good = 0, good_old = 0;
    for (int i = 0; i < n_game; i++) {
        aos_cross_t k = { 0 };
        int h, v;
        aos_cross_height(&k, false, 0, true, (float)GAME[i].rest, 0);
        float y = aos_cross_height(&k, true, (float)GAME[i].yc, true, (float)GAME[i].yb, 0);
        aos_cross_dirs(&k, (float)GAME[i].xc - DX, y - DY, 11, 10, 26, &h, &v);
        old_dirs((float)GAME[i].xc - DX, (float)GAME[i].yc - DY);
        good += h == GAME[i].h && !v;
        good_old += old_h == GAME[i].h && !old_v;
        if (h != GAME[i].h || v) printf("  sample %d: %d,%d instead of %d,0\n", i, h, v, GAME[i].h);
    }
    printf("the game's samples: %d of %d plain, %d with the first version\n", good, n_game, good_old);
    failed += good < n_game;

    /* centre, arm, dead centre, how low the thumb plays and its band; where
     * the thumb presses, and at what height the two buttons are drawn */
    static const struct { const char *name; float x, y, arm, dead, low, band, bx, by, by2, left, right; } P[] = {
        { "arduboy", DX, DY, 45, 11, 10, 26, 236, 334, 334, 334, 278 },
        { "gameboy B", 76, 350, 38, 9, 0, 18, 258, 366, 366, 366, 338 },
        { "gameboy A", 76, 350, 38, 9, 0, 18, 328, 338, 338, 366, 338 },
        { "gameboy B>A", 76, 350, 38, 9, 0, 18, 258, 366, 338, 366, 338 },   /* the thumb rolls over */
        { "gameboy flat", 76, 350, 38, 9, 0, 18, 258, 356, 344, 366, 338 },  /* and rises less than drawn */
        { "nes", 66, 340, 38, 12, 0, 18, 280, 340, 340, 340, 340 },
    };
    srand(7);
    for (int g = 0; g < (int)(sizeof P / sizeof *P); g++) for (int panel = 0; panel < 4; panel++) {
        int n[2] = { 0 }, was[2] = { 0 }, now[2] = { 0 };
        for (int t = 0; t < 20000; t++) {
            aos_cross_t k = { 0 };
            float s = P[g].arm / 45, bx = P[g].bx + r(20), by = P[g].by + r(12), cx = 0, cy = 0;
            bool first = t & 1;                 /* the cross before the button */
            if (!first) aos_cross_height(&k, false, 0, true, by, drawn(bx, P[g].left, P[g].right));
            for (int press = 0; press < 5; press++) {
                int d = rand() % 8, h = 0, v = 0;       /* the thumb goes to another arm */
                /* the buttons' thumb rolls to the other one in six samples,
                 * the cross's still where it was */
                for (int i = 0; press == 2 && P[g].by2 != P[g].by && i < 6; i++) {
                    bx += 70.0f / 6;
                    by += (P[g].by2 - P[g].by) / 6;
                    float w = panel == 0 ? 0 : panel == 1 ? (float)(rand() & 1) : panel == 2 ? 0.5f
                            : (float)rand() / (float)RAND_MAX;
                    aos_cross_height(&k, true, cy + (by - cy) * w, true, by + (cy - by) * w,
                                     drawn(bx + r(1), P[g].left, P[g].right));
                }
                cx = P[g].x + (float)D[d][0] * P[g].arm + r(10 * s);
                cy = P[g].y + P[g].low + (float)D[d][1] * P[g].arm + r(10 * s);
                if (first && !press) aos_cross_height(&k, true, cy, false, 0, 0);
                for (int i = 0; i < 3; i++) {
                    float x = cx + r(1), y = cy + r(1), X = bx + r(1), Y = by + r(1);
                    float w = panel == 0 ? 0 : panel == 1 ? (float)(rand() & 1) : panel == 2 ? 0.5f
                            : (float)rand() / (float)RAND_MAX;
                    float ry = y + (Y - y) * w, rY = Y + (y - Y) * w;
                    float hy = aos_cross_height(&k, true, ry, true, rY, drawn(X, P[g].left, P[g].right));
                    aos_cross_dirs(&k, x - P[g].x, hy - P[g].y, P[g].dead, P[g].low, P[g].band, &h, &v);
                    old_dirs(x - P[g].x, ry - P[g].y);
                }
                int kind = d >= 4;
                n[kind]++;
                was[kind] += old_h != D[d][0] || old_v != D[d][1];
                now[kind] += h != D[d][0] || v != D[d][1];
            }
        }
        printf("%-12s %-20s plain wrong %5.1f %% -> %4.1f %%   diagonal wrong %5.1f %% -> %4.1f %%\n", P[g].name,
               N[panel], 100.0 * was[0] / n[0], 100.0 * now[0] / n[0], 100.0 * was[1] / n[1], 100.0 * now[1] / n[1]);
        failed += now[0] > n[0] / (P[g].by2 == 344 ? 16 : 50);
    }
    puts(failed ? "FAILED" : "ok");
    return failed != 0;
}
