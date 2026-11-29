/*
 * Respirar - bench for the flower and the timeline, without LVGL.
 *
 *   cc -O2 -I../main rs_harness.c ../main/rs_flower.c ../main/rs_core.c -lm -o /tmp/rs_harness
 *   /tmp/rs_harness
 *
 * 1. Every incremental frame of whole sessions, at several frame rates, is
 *    compared with a full repaint at the same radius: a pixel the step forgot
 *    shows up with its coordinates. Every changed pixel must also lie inside
 *    one of the rectangles the step reported.
 * 2. For each frame rate it prints what the canvas costs: frames that drew
 *    something, pixels pushed per frame and per second, as a share of the
 *    368x448 screen. That is the number to pick the rate with.
 * 3. The day arithmetic and the streak.
 */
#include "rs_core.h"
#include "rs_flower.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SCREEN_PX (368 * 448)
#define R_MIN     (58 * RF_SUB)

static int check_frame(const uint16_t *inc, const uint16_t *full, const uint16_t *before,
                       const rf_rect_t *rects, int n, int32_t r)
{
    for (int y = 0; y < RF_BOX; y++) {
        for (int x = 0; x < RF_BOX; x++) {
            int i = y * RF_BOX + x;
            if (inc[i] != full[i]) {
                printf("MISMATCH r=%d at %d,%d: %04x vs %04x\n", r, x, y, inc[i], full[i]);
                return 1;
            }
            if (inc[i] != before[i]) {
                int in = 0;
                for (int k = 0; k < n && !in; k++) {
                    in = x >= rects[k].x1 && x <= rects[k].x2 &&
                         y >= rects[k].y1 && y <= rects[k].y2;
                }
                if (!in) {
                    printf("OUTSIDE r=%d at %d,%d\n", r, x, y);
                    return 1;
                }
            }
        }
    }
    return 0;
}

int main(void)
{
    size_t bytes = (size_t)RF_BOX * RF_BOX * 2;
    uint16_t *fa = malloc(bytes), *fb = malloc(bytes), *prev = malloc(bytes);
    rf_t *inc  = rf_create(fa);
    rf_t *full = rf_create(fb);
    if (!inc || !full || !prev) {
        return 1;
    }

    static const char *NAMES[] = { "4-7-8", "caja", "coherencia" };
    static const int FPS[] = { 10, 15, 20, 25, 30 };
    int errors = 0;

    printf("rate  pattern      frames drawn  px/frame  max px  px/s     %%screen/frame  max rects\n");
    for (int pi = 0; pi < 3; pi++) {
        rs_pattern_t pat = rs_pattern(pi, NULL);
        rs_plan_t plan;
        rs_plan(&plan, &pat, 1);
        for (size_t fi = 0; fi < sizeof FPS / sizeof FPS[0]; fi++) {
            int period = 1000 / FPS[fi];
            rf_full(inc, 0);
            uint64_t px = 0;
            uint32_t maxpx = 0;
            int frames = 0, drawn = 0, maxr = 0;
            for (uint32_t ms = 0; ms <= RS_LEAD_MS + plan.total_ms + 500; ms += (uint32_t)period) {
                rs_moment_t m;
                rs_at(&plan, ms, &m);
                int32_t r = rs_radius(&m, ms, R_MIN, RF_R_MAX);
                rf_rect_t rects[RF_MAX_RECTS];
                memcpy(prev, fa, bytes);
                int n = rf_step(inc, r, rects);
                frames++;
                if (n) {
                    drawn++;
                    px += rf_last_pixels(inc);
                    if (rf_last_pixels(inc) > maxpx) maxpx = rf_last_pixels(inc);
                    if (n > maxr) maxr = n;
                }
                rf_full(full, r);
                if (check_frame(fa, fb, prev, rects, n, r)) {
                    errors++;
                    break;
                }
            }
            double secs = (double)(RS_LEAD_MS + plan.total_ms) / 1000.0;
            printf("%3d   %-11s  %4d %4d   %7.0f  %6u  %7.0f  %5.2f %%        %d\n",
                   FPS[fi], NAMES[pi], frames, drawn,
                   drawn ? (double)px / drawn : 0.0, maxpx, (double)px / secs,
                   drawn ? 100.0 * (double)px / drawn / SCREEN_PX : 0.0, maxr);
        }
    }

    /* drawing by distance: a 33 ms timer (LVGL's refresh period) that draws only once the edge has
     * moved 'step' since the last frame, so the edge always moves the same
     * small amount and the slow ends of a breath cost little */
    printf("\nstep px  pattern      drawn/s  peak fps  px/s     max step px\n");
    static const int STEPS[] = { 16, 20, 24, 32 };
    for (int pi = 0; pi < 3; pi++) {
        rs_pattern_t pat = rs_pattern(pi, NULL);
        rs_plan_t plan;
        rs_plan(&plan, &pat, 1);
        for (size_t si = 0; si < sizeof STEPS / sizeof STEPS[0]; si++) {
            rf_full(inc, 0);
            uint64_t px = 0;
            int drawn = 0, win = 0, peak = 0, maxstep = 0;
            uint32_t win_start = 0;
            for (uint32_t ms = 0; ms <= RS_LEAD_MS + plan.total_ms; ms += 33) {
                rs_moment_t m;
                rs_at(&plan, ms, &m);
                int32_t r = rs_radius(&m, ms, R_MIN, RF_R_MAX);
                int32_t d = r - rf_radius(inc);
                if (d < 0) d = -d;
                bool settle = m.phase != RS_IN && m.phase != RS_OUT && m.phase >= 0;
                if (d >= STEPS[si] || (settle && d > 0)) {
                    rf_rect_t rects[RF_MAX_RECTS];
                    rf_step(inc, r, rects);
                    px += rf_last_pixels(inc);
                    drawn++;
                    win++;
                    if (d > maxstep) maxstep = d;
                }
                if (ms - win_start >= 1000) {
                    if (win > peak) peak = win;
                    win = 0;
                    win_start = ms;
                }
            }
            double secs = (double)(RS_LEAD_MS + plan.total_ms) / 1000.0;
            printf("%5.1f    %-11s  %6.1f   %4d     %7.0f  %4.1f\n", STEPS[si] / 16.0, NAMES[pi],
                   drawn / secs, peak, (double)px / secs, maxstep / 16.0);
        }
    }

    /* the timeline */
    {
        rs_pattern_t pat = rs_pattern(RS_PAT_478, NULL);
        rs_plan_t plan;
        int mins[] = { 1, 3, 5 };
        for (int i = 0; i < 3; i++) {
            rs_plan(&plan, &pat, mins[i]);
            printf("4-7-8 %d min: %d breaths, %u ms\n", mins[i], plan.cycles, plan.total_ms);
        }
        pat = rs_pattern(RS_PAT_BOX, NULL);
        for (int i = 0; i < 3; i++) {
            rs_plan(&plan, &pat, mins[i]);
            printf("caja  %d min: %d breaths, %u ms\n", mins[i], plan.cycles, plan.total_ms);
        }
    }

    /* the days */
    if (rs_day_number(1970, 1, 1) != 0 || rs_day_number(2000, 3, 1) != 11017 ||
        rs_day_number(2026, 11, 29) != 20786 || rs_day_number(2024, 2, 29) + 1 != rs_day_number(2024, 3, 1)) {
        printf("DAYS wrong: %d %d %d\n", rs_day_number(1970, 1, 1), rs_day_number(2000, 3, 1),
               rs_day_number(2026, 11, 29));
        errors++;
    }
    rs_streak_t s = { -1, 0, 0, 0 };
    rs_streak_count(&s, 100);
    rs_streak_count(&s, 100);
    rs_streak_count(&s, 101);
    rs_streak_count(&s, 102);
    if (s.streak != 3 || s.today_n != 1 || rs_streak_now(&s, 103) != 3 || rs_streak_now(&s, 104) != 0) {
        printf("STREAK wrong: %d %d\n", s.streak, s.today_n);
        errors++;
    }
    rs_streak_count(&s, 105);
    if (s.streak != 1 || s.best != 3) {
        printf("STREAK reset wrong: %d %d\n", s.streak, s.best);
        errors++;
    }

    printf(errors ? "FAILED\n" : "all frames match\n");
    rf_destroy(inc);
    rf_destroy(full);
    free(fa);
    free(fb);
    free(prev);
    return errors != 0;
}
