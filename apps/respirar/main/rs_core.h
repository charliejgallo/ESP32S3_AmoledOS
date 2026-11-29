/*
 * Respirar - patterns, the timeline of a session and the streak of days.
 * Pure arithmetic, no LVGL and no HAL, so the harness in tools/ runs it.
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>

enum { RS_IN, RS_HOLD, RS_OUT, RS_HOLD2, RS_NPHASES };
enum { RS_PAT_478, RS_PAT_BOX, RS_PAT_COHER, RS_PAT_OWN, RS_NPATS };

#define RS_LEAD_MS     3000      /* "Preparate": the seed opens            */
#define RS_SEED_MS     2000      /* of which this long, growing             */
#define RS_MIN_COUNTED 60        /* seconds breathed for the streak         */

typedef struct {
    uint8_t sec[RS_NPHASES];     /* seconds of each phase, 0 = skipped      */
} rs_pattern_t;

/* Where a session is at a given moment. */
typedef struct {
    int      phase;              /* RS_IN.., or -1 in the lead-in, RS_NPHASES at the end */
    int      count;              /* 1.. seconds into the phase              */
    int      cycle;              /* 0-based                                  */
    float    level;              /* 0 = empty lungs .. 1 = full             */
    uint32_t left_ms;            /* to the end of the session               */
    bool     done;
} rs_moment_t;

typedef struct {
    rs_pattern_t pat;
    int          cycles;         /* how many whole breaths                  */
    uint32_t     cycle_ms;
    uint32_t     total_ms;       /* without the lead-in                     */
} rs_plan_t;

/* The built-in patterns, and the own one passed in. */
rs_pattern_t rs_pattern(int which, const rs_pattern_t *own);

/* A session of about 'minutes': a whole number of breaths, the nearest to
 * the time asked, ending on an exhale (the last empty hold is left out). */
void rs_plan(rs_plan_t *p, const rs_pattern_t *pat, int minutes);

/* The moment at 'ms' since the start, lead-in included. */
void rs_at(const rs_plan_t *p, uint32_t ms, rs_moment_t *m);

/* The flower's size for a fullness 0..1 in the session (eased in time by
 * rs_at already), and during the lead-in. Radii in rs_flower units. */
int32_t rs_radius(const rs_moment_t *m, uint32_t ms, int32_t r_min, int32_t r_max);

/* Days since 1970-01-01 for a civil date (month 1..12). */
int32_t rs_day_number(int year, int month, int day);

/* The streak after a session counted on 'today'. */
typedef struct {
    int32_t last_day;            /* last day that counted, -1 never         */
    int32_t streak;
    int32_t best;
    int32_t today_n;             /* sessions counted on last_day            */
} rs_streak_t;

void rs_streak_count(rs_streak_t *s, int32_t today);

/* The streak as it stands on 'today' without counting anything: 0 if the
 * last session was before yesterday. */
int32_t rs_streak_now(const rs_streak_t *s, int32_t today);
