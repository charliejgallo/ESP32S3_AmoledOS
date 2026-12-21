/*
 * ESPECTROS - where the watch points, from the QMI8658 alone
 *
 * A Mahony filter on a quaternion: the gyroscope turns it, the accelerometer
 * pulls its "up" back to gravity (that is the complementary filter for pitch
 * and roll). Nothing corrects the heading, which is the gyroscope integrated
 * and drifts: es_orient_recenter() makes wherever the screen looks the new
 * forward. A slow estimate of the gyroscope's bias, taken whenever the watch
 * is still, keeps that drift small between recentrings.
 *
 * The sensor's axes, measured on the board (docs/DECISIONES.md, 2026-08-28):
 * held upright the accelerometer reads +x, face up it reads -z, and tilting
 * the right edge down gives -y. So, in the sensor's frame, the screen's up is
 * +x, its right +y and the view - into the screen, away from the eye - +z.
 */
#pragma once

#include "es_common.h"

typedef struct {
    float q[4];                         /* w x y z, sensor -> world */
    float bias[3];                      /* dps */
    float a_lp[3];                      /* the accelerometer, low-passed */
    float rate;                         /* |gyro - bias|, smoothed, dps */
    float still_s;                      /* how long it has been still */
    float age_s;                        /* since the filter started */
    bool  init;
    int   bias_n;                       /* updates of the bias, for the log */
} es_orient_t;

void es_orient_reset(es_orient_t *o);
/* acc in g, gyro in dps, dt in seconds */
void es_orient_update(es_orient_t *o, const float acc[3], const float gyro[3], float dt);
/* the current view's heading becomes forward */
void es_orient_recenter(es_orient_t *o);
void es_orient_view(const es_orient_t *o, es_view_t *v);
