/*
 * AmoledOS - Adiviná quién soy: the nod, read from the accelerometer.
 * No LVGL here.
 *
 * The board's axes (measured 2026-08-28, docs/DECISIONES.md): +ax points to
 * the bottom of the screen, +ay to its left, and +az out of the glass, the
 * reading being where gravity pulls. Upright in front of somebody, ax = +1.
 *
 * On the forehead the glass faces the others and stands about vertical.
 * Nodding down turns it to the floor: az grows towards +1. Tilting the head
 * back turns it to the ceiling: az falls towards -1. So the gesture is the
 * pitch of the glass, asin(az / |a|), against the one it had when the round
 * started, and it does not care how the watch is turned in its own plane:
 * held upright, upside down or on its side, a nod is the same. That plane's
 * turn, atan2(ay, ax), is what says which way the word must be drawn for the
 * others to read it.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

enum { AD_TILT_NONE, AD_TILT_DOWN, AD_TILT_UP };

typedef struct {
    /* tuning, in degrees and milliseconds (ad_tilt_init sets the defaults) */
    float    trig_deg;       /* past this from neutral, a nod */
    float    rearm_deg;      /* back within this, ready for the next */
    uint32_t hold_ms;        /* the nod has to last this long (a jolt does not count) */
    uint32_t cool_ms;        /* and after one, nothing for this long */

    /* state */
    float    pitch;          /* filtered, degrees: + glass to the floor */
    float    roll;           /* the turn in the glass's plane, degrees (0 upright) */
    float    neutral;
    float    cal_neutral;    /* the one the round started with */
    float    still_at;       /* the pitch it has been still around... */
    uint32_t still_ms;       /* ...since then */
    float    vertical;       /* |in-plane gravity| / |a|: 1 standing, 0 lying flat */
    bool     have;           /* a first sample came in */
    bool     armed;
    int      pending;        /* the direction past the threshold, while it is held */
    uint32_t pending_ms, fired_ms, back_ms;

    /* calibration: the mean pitch while the countdown runs */
    float    cal_sum;
    int      cal_n;
} ad_tilt_t;

void ad_tilt_init(ad_tilt_t *t);
/* one reading of the accelerometer, in g, at time 'now' */
void ad_tilt_feed(ad_tilt_t *t, float ax, float ay, float az, uint32_t now);
/* the calibration: start collecting, and take the mean as the neutral */
void ad_tilt_cal_begin(ad_tilt_t *t);
void ad_tilt_cal_end(ad_tilt_t *t, uint32_t now);
/* AD_TILT_DOWN (a hit), AD_TILT_UP (a pass) or NONE; call after each feed */
int  ad_tilt_event(ad_tilt_t *t, uint32_t now);
/* the pitch from neutral, degrees */
float ad_tilt_delta(const ad_tilt_t *t);
/* back near neutral and ready for another nod */
bool ad_tilt_ready(const ad_tilt_t *t);

/* Which quarter turn the word needs so that the others read it upright, from
 * the turn of the glass: 0 upright, 1 the watch's left edge down, 2 upside
 * down, 3 its right edge down. 'cur' is the one in use: it only changes past
 * 55 degrees, so it does not flicker between two. */
int  ad_tilt_quarter(const ad_tilt_t *t, int cur);
