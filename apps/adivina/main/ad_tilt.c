/*
 * AmoledOS - Adiviná quién soy: the nod, read from the accelerometer.
 * See ad_tilt.h for the axes.
 */
#include "ad_tilt.h"

#include <math.h>
#include <string.h>

#define RAD2DEG 57.29578f

void ad_tilt_init(ad_tilt_t *t)
{
    memset(t, 0, sizeof *t);
    t->trig_deg = 35.0f;
    t->rearm_deg = 15.0f;
    t->hold_ms = 70;
    t->cool_ms = 600;
    t->armed = true;
    t->cal_n = -1;
}

void ad_tilt_feed(ad_tilt_t *t, float ax, float ay, float az, uint32_t now)
{
    (void)now;
    float plane = sqrtf(ax * ax + ay * ay);
    float mag = sqrtf(plane * plane + az * az);
    if (mag < 0.2f) {
        return;                     /* free fall, or a broken reading */
    }
    float p = atan2f(az, plane) * RAD2DEG;
    float vert = plane / mag;
    if (!t->have) {
        t->pitch = p;
        t->vertical = vert;
        t->have = true;
    } else {
        /* about 30 readings a second: this follows a nod in ~70 ms and
         * smooths the hand's shake */
        t->pitch += (p - t->pitch) * 0.45f;
        t->vertical += (vert - t->vertical) * 0.2f;
    }
    if (plane > 0.25f) {
        /* the turn only means something with the glass standing */
        t->roll = atan2f(ay, ax) * RAD2DEG;
    }
    if (t->cal_n >= 0) {
        t->cal_sum += p;
        t->cal_n++;
    }
}

void ad_tilt_cal_begin(ad_tilt_t *t)
{
    t->cal_sum = 0.0f;
    t->cal_n = 0;
}

void ad_tilt_cal_end(ad_tilt_t *t, uint32_t now)
{
    t->neutral = t->cal_n > 0 ? t->cal_sum / (float)t->cal_n : t->pitch;
    t->cal_neutral = t->neutral;
    t->still_at = t->pitch;
    t->still_ms = now;
    t->cal_n = -1;
    t->armed = true;
    t->pending = AD_TILT_NONE;
    t->fired_ms = now;
    t->back_ms = now;
}

float ad_tilt_delta(const ad_tilt_t *t)
{
    return t->pitch - t->neutral;
}

bool ad_tilt_ready(const ad_tilt_t *t)
{
    return t->armed;
}

int ad_tilt_event(ad_tilt_t *t, uint32_t now)
{
    float d = ad_tilt_delta(t);
    /* how long the head has been still (within 6 degrees) */
    if (fabsf(t->pitch - t->still_at) > 6.0f) {
        t->still_at = t->pitch;
        t->still_ms = now;
    }
    if (!t->armed && now - t->fired_ms > 1500 && now - t->still_ms > 1000 &&
        fabsf(t->pitch - t->cal_neutral) < 25.0f) {
        /* still for a second but not quite where it started: the head has
         * settled a little further off. That is the new neutral. Not when it
         * is still bowed (or back) past 25 degrees from the start, which
         * would turn the way back into a nod. */
        t->neutral = t->pitch;
        t->armed = true;
        return AD_TILT_NONE;
    }
    if (!t->armed) {
        /* back near neutral, held a moment, and the cool-down over */
        if (fabsf(d) < t->rearm_deg) {
            if (!t->back_ms) {
                t->back_ms = now ? now : 1;
            }
            if (now - t->back_ms >= 120 && now - t->fired_ms >= t->cool_ms) {
                t->armed = true;
            }
        } else {
            t->back_ms = 0;
        }
        return AD_TILT_NONE;
    }
    int dir = d > t->trig_deg ? AD_TILT_DOWN : d < -t->trig_deg ? AD_TILT_UP : AD_TILT_NONE;
    if (dir == AD_TILT_NONE) {
        t->pending = AD_TILT_NONE;
        if (fabsf(d) < 8.0f) {
            /* the head drifts during a round: the neutral follows it, slowly
             * (about three seconds), while nobody is nodding */
            t->neutral += d * 0.01f;
        }
        return AD_TILT_NONE;
    }
    if (dir != t->pending) {
        t->pending = dir;
        t->pending_ms = now;
        return AD_TILT_NONE;
    }
    if (now - t->pending_ms < t->hold_ms) {
        return AD_TILT_NONE;
    }
    t->pending = AD_TILT_NONE;
    t->armed = false;
    t->fired_ms = now;
    t->back_ms = 0;
    return dir;
}

int ad_tilt_quarter(const ad_tilt_t *t, int cur)
{
    if (t->vertical < 0.45f) {
        return cur;                 /* lying flat: no way to tell */
    }
    float a = t->roll;              /* 0 upright, +90 left edge down */
    float off = a - (float)cur * 90.0f;
    while (off > 180.0f) off -= 360.0f;
    while (off < -180.0f) off += 360.0f;
    if (fabsf(off) <= 55.0f) {
        return cur;
    }
    float qf = a / 90.0f;
    int q = (int)(qf < 0 ? qf - 0.5f : qf + 0.5f);   /* nearest, without lroundf */
    return ((q % 4) + 4) % 4;
}
