/*
 * AmoledOS - Arduboy: what the thumb on the cross means. Plain C, so that
 * tools/cross_test.c can run it against made-up panels and a real game.
 *
 * The chip measures rows and columns apart (docs/GESTURES.md). With a thumb
 * on the cross and another holding A the columns are right, which is how the
 * pad tells the fingers apart, but the heights are not: it crosses them, or
 * gives both fingers nearly the same one, somewhere between the two. Seen on
 * the watch on 2026-12-29: A held still at 337 was reported at 299 and 289
 * while the other thumb went up. A sits lower than the cross, so a plain
 * "right" came out as "right and down".
 *
 * Crossed or mixed, their SUM is still the sum of the true ones. The thumb on
 * the buttons rests while it holds, and where it rests was seen when it was
 * alone: the sum less that is the height of the thumb on the cross.
 *
 * It is a rougher figure than a lone finger's, so with a button held a plain
 * direction is given more room, and a thumb that comes back to rest near the
 * middle, some 20 px low in the games seen, presses nothing.
 */
#pragma once

#include <math.h>
#include <stdbool.h>
#include <stdint.h>

#define AB_CROSS_ROLL   24              /* the buttons' thumb moved to the other one */
#define AB_CROSS_LOW    10              /* a left thumb plays below the cross's centre */
#define AB_CROSS_BAND   26              /* and wanders this much with no up or down meant */

typedef struct {
    bool  had_c, had_b, two;            /* the fingers of the sample before */
    float yc;                           /* the cross's height then */
    float xb, yb;                       /* where the buttons' thumb rests */
    bool  h_on, v_on;                   /* the directions given last */
} ab_cross_t;

/* The cross thumb's own height, of a sample with it ('c'), with a finger on
 * the buttons ('b') or with both. */
static inline float ab_cross_height(ab_cross_t *k, bool c, float yc, bool b, float xb, float yb)
{
    k->two = c && b;
    if (k->two) {
        if (!k->had_b) {                /* the cross was first: the rest is the button's */
            k->yb = k->had_c ? yc + yb - k->yc : yb;
            k->xb = xb;
        } else if (fabsf(xb - k->xb) > AB_CROSS_ROLL) {
            k->yb = yb;
            k->xb = xb;
        }
        yc = yc + yb - k->yb;
    } else if (b) {
        k->xb = xb;
        k->yb = yb;
    }
    k->had_c = c;
    k->had_b = b;
    if (c) k->yc = yc;
    else k->h_on = k->v_on = false;
    return yc;
}

/* The thumb's offset from the centre to directions, *h and *v being -1, 0 or
 * 1. Alone, the lesser of the two joins in past 32 degrees off the plain
 * direction and leaves under 24; with a button held, past 39 and under 31. */
static inline void ab_cross_dirs(ab_cross_t *k, float dx, float dy, float dead, int *h, int *v)
{
    float in = 0.625f, out = 0.445f;
    if (k->two) {
        dy -= AB_CROSS_LOW;
        in = 0.8f;
        out = 0.6f;
    }
    float ax = fabsf(dx), ay = fabsf(dy);
    float t = k->h_on && k->v_on ? out : in;
    bool level = k->two && ay < AB_CROSS_BAND;
    bool on = level ? ax >= dead : dx * dx + dy * dy >= dead * dead;
    k->h_on = on && (level || ax >= ay || ax > ay * t);
    k->v_on = on && !level && (ay > ax || ay > ax * t);
    *h = k->h_on ? (dx < 0 ? -1 : 1) : 0;
    *v = k->v_on ? (dy < 0 ? -1 : 1) : 0;
}
