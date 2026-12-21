/*
 * The nod detector (main/ad_tilt.c) against a synthetic head, on the Mac:
 *
 *   cc -O2 -I../main ad_test.c ../main/ad_tilt.c -lm -o /tmp/ad_test && /tmp/ad_test
 *
 * Every case is a head pose over time, sampled at 30 Hz like the app's
 * timer, made into the accelerometer reading the board would give (gravity
 * in the board's axes, see ad_tilt.h) with some hand tremor, and fed after a
 * calibration of 0.7 s. It counts the hits and passes and compares them with
 * what a person would expect.
 */
#include "ad_tilt.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define DT 33

typedef struct {
    const char *name;
    float roll;                         /* the turn of the glass in its plane */
    float (*pitch)(float t);            /* degrees, + to the floor, t in s */
    float len;                          /* s */
    float noise;                        /* degrees of tremor */
    int   hits, passes;                 /* expected */
} case_t;

/* a nod: from 0 to 'amp' in 0.15 s, held 'hold' s, back in 0.2 s */
static float nod(float t, float at, float amp, float hold)
{
    if (t < at) return 0;
    t -= at;
    if (t < 0.15f) return amp * t / 0.15f;
    t -= 0.15f;
    if (t < hold) return amp;
    t -= hold;
    if (t < 0.2f) return amp * (1 - t / 0.2f);
    return 0;
}

static float p_still(float t) { (void)t; return 0; }
static float p_hit(float t) { return nod(t, 1, 55, 0.3f); }
static float p_pass(float t) { return nod(t, 1, -50, 0.3f); }
static float p_three(float t) { return nod(t, 1, 50, 0.2f) + nod(t, 2.5f, 50, 0.2f) + nod(t, 4, -50, 0.2f); }
static float p_jolt(float t) { return nod(t, 1, 60, 0.0f) * (t < 1.2f ? 1 : 0); }
static float p_small(float t) { return nod(t, 1, 28, 0.5f); }
static float p_long_down(float t) { return nod(t, 1, 55, 3.0f); }
static float p_drift(float t) { return 20.0f * t / 20.0f + nod(t, 21, 50, 0.3f); }
static float p_settle(float t) { return (t > 1 ? nod(t, 1, 55, 0.3f) : 0) + (t > 1.6f ? 18 : 0) + nod(t, 4, 55, 0.3f); }
static float p_quick(float t) { return nod(t, 1, 55, 0.1f) + nod(t, 1.6f, 55, 0.1f); }

static float frand(void) { return (float)rand() / (float)RAND_MAX * 2 - 1; }

static int run(const case_t *c)
{
    ad_tilt_t t;
    ad_tilt_init(&t);
    uint32_t now = 1000;
    const float D = 0.0174533f;
    int hits = 0, passes = 0, q = 0;
    /* the countdown: 2.3 s, then 0.7 s of calibration */
    for (int i = 0; i < 90; i++, now += DT) {
        float p = c->pitch(0) + c->noise * frand();
        float r = c->roll + c->noise * frand();
        ad_tilt_feed(&t, cosf(p * D) * cosf(r * D), cosf(p * D) * sinf(r * D), sinf(p * D), now);
        q = ad_tilt_quarter(&t, q);
        if (i == 69) ad_tilt_cal_begin(&t);
    }
    ad_tilt_cal_end(&t, now);
    for (float s = 0; s < c->len; s += DT / 1000.0f, now += DT) {
        float p = c->pitch(s) + c->noise * frand();
        float r = c->roll + c->noise * frand();
        ad_tilt_feed(&t, cosf(p * D) * cosf(r * D), cosf(p * D) * sinf(r * D), sinf(p * D), now);
        int ev = ad_tilt_event(&t, now);
        if (ev == AD_TILT_DOWN) hits++;
        if (ev == AD_TILT_UP) passes++;
    }
    int want_q = (int)lroundf(c->roll / 90.0f) & 3;
    int ok = hits == c->hits && passes == c->passes && q == want_q;
    printf("%-4s %-34s hits %d/%d  passes %d/%d  quarter %d/%d\n", ok ? "ok" : "FAIL", c->name,
           hits, c->hits, passes, c->passes, q, want_q);
    return ok;
}

int main(void)
{
    srand(7);
    const case_t cases[] = {
        { "still, 10 s",                     0, p_still,     10, 3, 0, 0 },
        { "a nod down",                      0, p_hit,        3, 3, 1, 0 },
        { "a tilt back",                     0, p_pass,       3, 3, 0, 1 },
        { "two hits and a pass",             0, p_three,      6, 3, 2, 1 },
        { "a jolt of 60 deg, 50 ms",         0, p_jolt,       3, 2, 0, 0 },
        { "a nod of 28 deg (too little)",    0, p_small,      3, 3, 0, 0 },
        { "bowed for 3 s after a hit",       0, p_long_down,  6, 3, 1, 0 },
        { "20 deg of drift, then a nod",     0, p_drift,     23, 3, 1, 0 },
        { "settles 18 deg lower, then nods", 0, p_settle,     6, 3, 2, 0 },
        { "two quick nods, 0.6 s apart",     0, p_quick,      3, 3, 1, 0 },
        { "upside down: a nod down",       180, p_hit,        3, 3, 1, 0 },
        { "on its side: a tilt back",       90, p_pass,       3, 3, 0, 1 },
        { "other side: a nod down",        -90, p_hit,        3, 3, 1, 0 },
        { "heavy tremor (8 deg), still",     0, p_still,     10, 8, 0, 0 },
    };
    int n = (int)(sizeof cases / sizeof cases[0]), ok = 0;
    for (int i = 0; i < n; i++) ok += run(&cases[i]);
    printf("%d of %d\n", ok, n);
    return ok == n ? 0 : 1;
}
