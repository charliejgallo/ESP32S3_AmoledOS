/*
 * AmoledOS - what the thumb on a game pad's cross means (Arduboy, Game Boy,
 * NES). Plain C, all in the header, so that a module needs nothing new from
 * the firmware and apps/arduboy/tools/cross_test.c can run it against made-up
 * panels and two real games.
 *
 * The chip measures rows and columns apart (docs/GESTURES.md). With a thumb
 * on the cross and another holding A the columns are right, which is how the
 * pad tells the fingers apart, but the heights are not: it crosses them, or
 * gives both fingers nearly the same one, somewhere between the two. Seen on
 * the watch on 2026-12-29: A held still at 337 was reported at 299 and 289
 * while the other thumb went up. Arduboy's A sits below its cross, so a plain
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

/* The columns are right enough to tell the two fingers apart, not to tell B
 * from A: with a thumb on the cross the other's is reported up to some 40 px
 * nearer to it (A at 236 read as 196..224 while the cross said "right", and
 * 248 while it said "left"). A pad whose cross is held moves the seam between
 * B and A this much towards the cross. */
#define AOS_CROSS_PULL  22

typedef struct {
    bool  had_c, had_b, two;            /* the fingers of the sample before */
    float yc;                           /* the cross's height then */
    float yb, drawn;                    /* where the buttons' thumb rests, on which */
    bool  h_on, v_on;                   /* the directions given last */
} aos_cross_t;

/* The cross thumb's own height, of a sample with it ('c'), with a finger on
 * the buttons ('b') or with both. 'drawn' is the
 * height at which the button under that finger's column is drawn: a thumb that
 * rolls to the other one rests as much higher or lower there, and only its
 * column can be believed. Within a button it wanders sideways at one height. */
static inline float aos_cross_height(aos_cross_t *k, bool c, float yc, bool b, float yb, float drawn)
{
    k->two = c && b;
    if (k->two) {
        if (!k->had_b) {                /* the cross was first: the rest is the button's */
            k->yb = k->had_c ? yc + yb - k->yc : yb;
            k->drawn = drawn;
        }
        yc = yc + yb - k->yb - (drawn - k->drawn);
    } else if (b) {
        k->drawn = drawn;
        k->yb = yb;
    }
    k->had_c = c;
    k->had_b = b;
    if (c) k->yc = yc;
    else k->h_on = k->v_on = false;
    return yc;
}

/* The thumb's offset from the centre to directions, *h and *v being -1, 0 or
 * 1. 'dead' is the centre's radius. With a button held a left thumb plays
 * 'low' px below the centre and wanders 'band' px with no up or down meant.
 * Alone, the lesser of the two joins in past 32 degrees off the plain
 * direction and leaves under 24; with a button held, past 39 and under 31. */
static inline void aos_cross_dirs(aos_cross_t *k, float dx, float dy, float dead,
                                 float low, float band, int *h, int *v)
{
    float in = 0.625f, out = 0.445f;
    if (k->two) {
        dy -= low;
        in = 0.8f;
        out = 0.6f;
    }
    float ax = fabsf(dx), ay = fabsf(dy);
    float t = k->h_on && k->v_on ? out : in;
    bool level = k->two && ay < band;
    bool on = level ? ax >= dead : dx * dx + dy * dy >= dead * dead;
    k->h_on = on && (level || ax >= ay || ax > ay * t);
    k->v_on = on && !level && (ay > ax || ay > ax * t);
    *h = k->h_on ? (dx < 0 ? -1 : 1) : 0;
    *v = k->v_on ? (dy < 0 ? -1 : 1) : 0;
}
