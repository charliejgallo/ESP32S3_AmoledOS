/*
 * AmoledOS - the finger tracker (aos_touch_points() in aos_gesture.c) against
 * what the CST820 really sends: nothing at all while the fingers rest
 * (docs/GESTURES.md: "still, 2.5 s: one line, not one change").
 *
 *   sh components/aos_ui/test/fingers_test.sh
 */
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef struct { uint8_t count; int16_t x[2], y[2]; uint32_t seq, t_ms; } aos_touch_frame_t;
typedef struct { bool down; uint8_t id; float x, y; uint32_t t_down; } aos_touch_point_t;

static uint32_t now_ms;
static aos_touch_frame_t ring[16], cur;

static uint64_t aos_hal_uptime_ms(void) { return now_ms; }
static bool aos_hal_touch_frame(aos_touch_frame_t *o) { *o = cur; return cur.seq != 0; }
static uint32_t aos_hal_touch_frames(uint32_t after, aos_touch_frame_t *o, uint32_t max)
{
    uint32_t n = 0;
    for (uint32_t s = after + 1; s <= cur.seq && n < max; s++) o[n++] = ring[s % 16];
    return n;
}
static void aos_ui_touch_map(int x, int y, int32_t *sx, int32_t *sy) { *sx = x; *sy = y; }

#include "tracker.inc"

/* The chip: a sample only when something changed, as the HAL publishes it. */
static void chip(int n, int x1, int y1, int x2, int y2)
{
    aos_touch_frame_t f = { (uint8_t)n, { (int16_t)x1, (int16_t)x2 }, { (int16_t)y1, (int16_t)y2 }, cur.seq + 1, now_ms };
    if (f.count == cur.count && !memcmp(f.x, cur.x, sizeof f.x) && !memcmp(f.y, cur.y, sizeof f.y)) return;
    cur = f;
    ring[f.seq % 16] = f;
}

static aos_touch_point_t p[2];
static void run(int ms) { for (int i = 0; i < ms; i += 8) { now_ms += 8; aos_touch_points(p); } }
static int at(int x) { for (int i = 0; i < 2; i++) if (p[i].down && fabsf(p[i].x - (float)x) < 40) return i; return -1; }

static int bad;
static void check(const char *what, bool ok) { printf("%-62s %s\n", what, ok ? "ok" : "WRONG"); if (!ok) bad++; }

int main(void)
{
    now_ms = 1000;
    /* Mario: right held still, A pressed and held just as still */
    chip(1, 110, 340, 0, 0); run(400);
    chip(2, 110, 340, 316, 342); run(48);
    check("right held, A pressed, both still: two fingers", at(110) >= 0 && at(316) >= 0);
    run(600);
    check("... and they stay", at(110) >= 0 && at(316) >= 0);
    chip(1, 110, 340, 0, 0); run(160);
    check("A lifts: only the cross is left", at(110) >= 0 && at(316) < 0);
    chip(2, 110, 340, 316, 342); run(48);
    check("A again", at(110) >= 0 && at(316) >= 0);

    /* the FIRST finger lifts, the other rests */
    int a = at(316);
    uint8_t id = a >= 0 ? p[a].id : 0;
    chip(1, 316, 342, 0, 0); run(200);
    a = at(316);
    check("the cross lifts, A rests: A stays, the same finger", a >= 0 && p[a].id == id);
    check("... and the cross is released", at(110) < 0);
    chip(0, 0, 0, 0, 0); run(16);
    check("all up", !p[0].down && !p[1].down);

    /* a bogus first point 2 must not press anything */
    chip(1, 110, 340, 0, 0); run(400);
    chip(2, 110, 340, 1, 447); run(16);
    check("a bogus first sample presses nothing", at(1) < 0);
    chip(2, 110, 340, 240, 341); run(48);
    check("... and the true one that follows does", at(240) >= 0 && at(1) < 0);
    chip(0, 0, 0, 0, 0); run(16);

    /* a dropout of one finger shorter than the hold, while it moves */
    chip(1, 110, 340, 0, 0); run(80); chip(2, 110, 340, 240, 340); run(80);
    chip(2, 110, 340, 243, 341); run(16);
    chip(1, 111, 340, 0, 0); run(64);
    check("a 64 ms dropout is ridden out", at(240) >= 0);
    chip(2, 111, 340, 240, 340); run(40);
    check("... and nothing changed hands", at(110) >= 0 && at(240) >= 0);
    printf("%s\n", bad ? "FAILED" : "ok");
    return bad != 0;
}
