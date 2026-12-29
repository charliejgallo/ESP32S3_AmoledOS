/* The cross against made-up panels that get two fingers' heights wrong in the
 * ways seen on the watch (docs/GESTURES.md), and against samples of a game.
 *   cc -O2 -I../main cross_test.c -lm -o /tmp/cross_test && /tmp/cross_test */
#include "ab_cross.h"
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
        ab_cross_t k = { 0 };
        int h, v;
        ab_cross_height(&k, false, 0, true, (float)GAME[i].xb, (float)GAME[i].rest);
        float y = ab_cross_height(&k, true, (float)GAME[i].yc, true, (float)GAME[i].xb, (float)GAME[i].yb);
        ab_cross_dirs(&k, (float)GAME[i].xc - DX, y - DY, 11, &h, &v);
        old_dirs((float)GAME[i].xc - DX, (float)GAME[i].yc - DY);
        good += h == GAME[i].h && !v;
        good_old += old_h == GAME[i].h && !old_v;
        if (h != GAME[i].h || v) printf("  sample %d: %d,%d instead of %d,0\n", i, h, v, GAME[i].h);
    }
    printf("the game's samples: %d of %d plain, %d with the first version\n", good, n_game, good_old);
    failed += good < n_game;

    srand(7);
    for (int panel = 0; panel < 4; panel++) {
        for (int first = 0; first < 2; first++) {   /* 0: A held first; 1: the cross first */
            int n[2] = { 0 }, was[2] = { 0 }, now[2] = { 0 };
            for (int t = 0; t < 20000; t++) {
                ab_cross_t k = { 0 };
                float bx = 246 + r(20), by = 334 + r(15), cx = 0, cy = 0;
                int d = rand() % 8;
                if (!first) ab_cross_height(&k, false, 0, true, bx, by);
                for (int press = 0; press < 5; press++) {
                    if (press) d = rand() % 8;      /* the thumb goes to another arm */
                    cx = DX + D[d][0] * 45 + r(10);
                    cy = DY + AB_CROSS_LOW + D[d][1] * 45 + r(10);
                    if (first && !press) ab_cross_height(&k, true, cy, false, 0, 0);
                    int h = 0, v = 0;
                    for (int s = 0; s < 3; s++) {
                        float x = cx + r(1), y = cy + r(1), X = bx + r(1), Y = by + r(1);
                        float w = panel == 0 ? 0 : panel == 1 ? (float)(rand() & 1) : panel == 2 ? 0.5f
                                : (float)rand() / (float)RAND_MAX;
                        float ry = y + (Y - y) * w, rY = Y + (y - Y) * w;
                        float hy = ab_cross_height(&k, true, ry, true, X, rY);
                        ab_cross_dirs(&k, x - DX, hy - DY, 11, &h, &v);
                        old_dirs(x - DX, ry - DY);
                    }
                    int kind = d >= 4;
                    n[kind]++;
                    was[kind] += old_h != D[d][0] || old_v != D[d][1];
                    now[kind] += h != D[d][0] || v != D[d][1];
                }
            }
            printf("%-20s %-12s plain wrong %5.1f %% -> %4.1f %%   diagonal wrong %5.1f %% -> %4.1f %%\n", N[panel],
                   first ? "cross first" : "A first", 100.0 * was[0] / n[0], 100.0 * now[0] / n[0],
                   100.0 * was[1] / n[1], 100.0 * now[1] / n[1]);
            failed += now[0] > n[0] / 50;
        }
    }
    puts(failed ? "FAILED" : "ok");
    return failed != 0;
}
