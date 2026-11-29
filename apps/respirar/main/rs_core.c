/*
 * Respirar - patterns, the timeline of a session and the streak of days.
 */
#include "rs_core.h"

#include <math.h>

static const rs_pattern_t BUILTIN[RS_NPATS - 1] = {
    [RS_PAT_478]   = { { 4, 7, 8, 0 } },    /* relaxing: in 4, hold 7, out 8 */
    [RS_PAT_BOX]   = { { 4, 4, 4, 4 } },    /* box: four sides of four       */
    [RS_PAT_COHER] = { { 5, 0, 5, 0 } },    /* coherence: six breaths a min  */
};

rs_pattern_t rs_pattern(int which, const rs_pattern_t *own)
{
    if (which >= 0 && which < RS_PAT_OWN) {
        return BUILTIN[which];
    }
    rs_pattern_t p = *own;
    if (p.sec[RS_IN] < 1)  p.sec[RS_IN] = 1;  /* a breath needs both halves */
    if (p.sec[RS_OUT] < 1) p.sec[RS_OUT] = 1;
    return p;
}

void rs_plan(rs_plan_t *p, const rs_pattern_t *pat, int minutes)
{
    p->pat = *pat;
    p->cycle_ms = 0;
    for (int i = 0; i < RS_NPHASES; i++) {
        p->cycle_ms += (uint32_t)pat->sec[i] * 1000u;
    }
    if (p->cycle_ms == 0) {
        p->cycle_ms = 1000;
    }
    uint32_t want = (uint32_t)minutes * 60000u;
    p->cycles = (int)((want + p->cycle_ms / 2) / p->cycle_ms);
    if (p->cycles < 1) {
        p->cycles = 1;
    }
    p->total_ms = (uint32_t)p->cycles * p->cycle_ms - (uint32_t)pat->sec[RS_HOLD2] * 1000u;
}

static float ease(float u)
{
    if (u <= 0.0f) return 0.0f;
    if (u >= 1.0f) return 1.0f;
    return 0.5f - 0.5f * cosf(3.14159265f * u);
}

void rs_at(const rs_plan_t *p, uint32_t ms, rs_moment_t *m)
{
    m->done = false;
    m->cycle = 0;
    if (ms < RS_LEAD_MS) {
        m->phase   = -1;
        m->count   = (int)((RS_LEAD_MS - ms + 999) / 1000);
        m->level   = 0.0f;
        m->left_ms = p->total_ms;
        return;
    }
    uint32_t t = ms - RS_LEAD_MS;
    if (t >= p->total_ms) {
        m->phase   = RS_NPHASES;
        m->count   = 0;
        m->level   = 0.0f;
        m->left_ms = 0;
        m->cycle   = p->cycles;
        m->done    = true;
        return;
    }
    m->left_ms = p->total_ms - t;
    m->cycle   = (int)(t / p->cycle_ms);
    uint32_t in = t % p->cycle_ms;

    for (int i = 0; i < RS_NPHASES; i++) {
        uint32_t dur = (uint32_t)p->pat.sec[i] * 1000u;
        if (dur == 0) {
            continue;
        }
        if (in < dur) {
            float u = (float)in / (float)dur;
            m->phase = i;
            m->count = (int)(in / 1000u) + 1;
            switch (i) {
            case RS_IN:   m->level = ease(u);        break;
            case RS_HOLD: m->level = 1.0f;           break;
            case RS_OUT:  m->level = 1.0f - ease(u); break;
            default:      m->level = 0.0f;           break;
            }
            return;
        }
        in -= dur;
    }
    /* not reached: the phases add up to the cycle */
    m->phase = RS_HOLD2;
    m->count = 1;
    m->level = 0.0f;
}

int32_t rs_radius(const rs_moment_t *m, uint32_t ms, int32_t r_min, int32_t r_max)
{
    if (m->phase < 0) {
        return (int32_t)((float)r_min * ease((float)ms / (float)RS_SEED_MS));
    }
    if (m->done) {
        return r_min;
    }
    return r_min + (int32_t)((float)(r_max - r_min) * m->level + 0.5f);
}

int32_t rs_day_number(int year, int month, int day)
{
    /* Howard Hinnant's days_from_civil, in 32 bits */
    int32_t y = year - (month <= 2);
    int32_t era = (y >= 0 ? y : y - 399) / 400;
    int32_t yoe = y - era * 400;
    int32_t mp  = (month + 9) % 12;
    int32_t doy = (153 * mp + 2) / 5 + day - 1;
    int32_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

void rs_streak_count(rs_streak_t *s, int32_t today)
{
    if (s->last_day == today) {
        s->today_n++;
    } else {
        if (s->last_day == today - 1) {
            s->streak++;
        } else {
            s->streak = 1;
        }
        s->today_n  = 1;
        s->last_day = today;
    }
    if (s->streak < 1) {
        s->streak = 1;
    }
    if (s->streak > s->best) {
        s->best = s->streak;
    }
}

int32_t rs_streak_now(const rs_streak_t *s, int32_t today)
{
    if (s->last_day < 0 || s->last_day < today - 1 || s->last_day > today) {
        return 0;
    }
    return s->streak;
}
