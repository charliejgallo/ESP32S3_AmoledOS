/*
 * ESPECTROS - the orientation filter (see es_orient.h)
 */
#include "es_orient.h"

#include <string.h>

#define KP_FAST   4.0f                  /* the first second: settle on gravity */
#define KP        0.8f                  /* then: trust the gyroscope */
#define STILL_DPS 2.5f                  /* below this, and steady: still */
#define BIAS_TAU  8.0f                  /* seconds for the bias to follow: slow, so
                                         * that a slow, deliberate turn (which the
                                         * accelerometer cannot tell from a bias)
                                         * is not learnt away */
#define BIAS_MAX  4.0f                  /* dps: beyond this it is not a bias */

void es_orient_reset(es_orient_t *o)
{
    memset(o, 0, sizeof(*o));
    o->q[0] = 1.0f;
}

static void q_norm(float *q)
{
    float n = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (n < 1e-9f) {
        q[0] = 1.0f;
        q[1] = q[2] = q[3] = 0;
        return;
    }
    n = 1.0f / n;
    for (int i = 0; i < 4; i++) q[i] *= n;
}

/* the rotation matrix (rows) to a quaternion */
static void q_from_rows(float *q, es_v3 r0, es_v3 r1, es_v3 r2)
{
    float m00 = r0.x, m01 = r0.y, m02 = r0.z;
    float m10 = r1.x, m11 = r1.y, m12 = r1.z;
    float m20 = r2.x, m21 = r2.y, m22 = r2.z;
    float tr = m00 + m11 + m22;
    if (tr > 0) {
        float s = sqrtf(tr + 1.0f) * 2.0f;
        q[0] = 0.25f * s;
        q[1] = (m21 - m12) / s;
        q[2] = (m02 - m20) / s;
        q[3] = (m10 - m01) / s;
    } else if (m00 > m11 && m00 > m22) {
        float s = sqrtf(1.0f + m00 - m11 - m22) * 2.0f;
        q[0] = (m21 - m12) / s;
        q[1] = 0.25f * s;
        q[2] = (m01 + m10) / s;
        q[3] = (m02 + m20) / s;
    } else if (m11 > m22) {
        float s = sqrtf(1.0f + m11 - m00 - m22) * 2.0f;
        q[0] = (m02 - m20) / s;
        q[1] = (m01 + m10) / s;
        q[2] = 0.25f * s;
        q[3] = (m12 + m21) / s;
    } else {
        float s = sqrtf(1.0f + m22 - m00 - m11) * 2.0f;
        q[0] = (m10 - m01) / s;
        q[1] = (m02 + m20) / s;
        q[2] = (m12 + m21) / s;
        q[3] = 0.25f * s;
    }
    q_norm(q);
}

/* the first reading: gravity gives up, the view's heading is forward */
static void start(es_orient_t *o, const float acc[3])
{
    es_v3 up = es_norm(es_v3_make(acc[0], acc[1], acc[2]));
    es_v3 view = es_v3_make(0, 0, 1);
    es_v3 fwd = es_sub(view, es_scale(up, es_dot(view, up)));
    if (es_len(fwd) < 0.2f) {
        /* looking straight up or down: the top of the screen is forward */
        es_v3 top = es_v3_make(1, 0, 0);
        fwd = es_sub(top, es_scale(up, es_dot(top, up)));
    }
    fwd = es_norm(fwd);
    es_v3 right = es_cross(fwd, up);
    /* rows of sensor -> world: the world's X, Y and Z seen from the sensor */
    q_from_rows(o->q, right, fwd, up);
    memcpy(o->a_lp, acc, sizeof o->a_lp);
    o->init = true;
}

void es_orient_update(es_orient_t *o, const float acc[3], const float gyro[3], float dt)
{
    if (!o->init) {
        start(o, acc);
        return;
    }
    if (dt <= 0) return;
    if (dt > 0.1f) dt = 0.1f;
    o->age_s += dt;

    float gx = gyro[0] - o->bias[0], gy = gyro[1] - o->bias[1], gz = gyro[2] - o->bias[2];
    float mag = sqrtf(gx * gx + gy * gy + gz * gz);
    o->rate += (mag - o->rate) * es_clampf(dt * 8.0f, 0, 1);

    /* still? then the gyroscope's reading is its bias */
    float da = 0;
    for (int i = 0; i < 3; i++) {
        float d = acc[i] - o->a_lp[i];
        da += d * d;
        o->a_lp[i] += d * es_clampf(dt * 5.0f, 0, 1);
    }
    float an = sqrtf(acc[0] * acc[0] + acc[1] * acc[1] + acc[2] * acc[2]);
    if (mag < STILL_DPS && da < 0.0009f && an > 0.9f && an < 1.1f) o->still_s += dt;
    else o->still_s = 0;
    if (o->still_s > 1.0f) {
        /* the first seconds learn faster: the watch was just picked up */
        float k = dt / (o->age_s < 6.0f ? 1.5f : BIAS_TAU);
        for (int i = 0; i < 3; i++)
            o->bias[i] = es_clampf(o->bias[i] + (gyro[i] - o->bias[i]) * k, -BIAS_MAX, BIAS_MAX);
        o->bias_n++;
    }

    float wx = gx * ES_DEG, wy = gy * ES_DEG, wz = gz * ES_DEG;
    float *q = o->q;

    /* the accelerometer pulls up back to gravity, if it is gravity it reads */
    if (an > 0.75f && an < 1.25f) {
        float ax = acc[0] / an, ay = acc[1] / an, az = acc[2] / an;
        float vx = 2.0f * (q[1] * q[3] - q[0] * q[2]);
        float vy = 2.0f * (q[2] * q[3] + q[0] * q[1]);
        float vz = 1.0f - 2.0f * (q[1] * q[1] + q[2] * q[2]);
        float ex = ay * vz - az * vy, ey = az * vx - ax * vz, ez = ax * vy - ay * vx;
        float kp = o->age_s < 1.0f ? KP_FAST : KP;
        /* less trust while it is being shaken */
        float trust = 1.0f - es_clampf(fabsf(an - 1.0f) * 4.0f, 0, 1);
        wx += kp * trust * ex;
        wy += kp * trust * ey;
        wz += kp * trust * ez;
    }

    float hw = 0.5f * dt;
    float q0 = q[0], q1 = q[1], q2 = q[2], q3 = q[3];
    q[0] += (-q1 * wx - q2 * wy - q3 * wz) * hw;
    q[1] += (q0 * wx + q2 * wz - q3 * wy) * hw;
    q[2] += (q0 * wy - q1 * wz + q3 * wx) * hw;
    q[3] += (q0 * wz + q1 * wy - q2 * wx) * hw;
    q_norm(q);
}

/* the sensor's axes in the world: the columns of the rotation */
void es_orient_view(const es_orient_t *o, es_view_t *v)
{
    const float *q = o->q;
    float w = q[0], x = q[1], y = q[2], z = q[3];
    /* column 0: the screen's up (+x) */
    v->u = es_v3_make(1 - 2 * (y * y + z * z), 2 * (x * y + w * z), 2 * (x * z - w * y));
    /* column 1: its right (+y) */
    v->r = es_v3_make(2 * (x * y - w * z), 1 - 2 * (x * x + z * z), 2 * (y * z + w * x));
    /* column 2: the view (+z) */
    v->d = es_v3_make(2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y));
    v->rate = o->rate;
}

void es_orient_recenter(es_orient_t *o)
{
    if (!o->init) return;
    es_view_t v;
    es_orient_view(o, &v);
    es_v3 h = v.d;
    if (h.x * h.x + h.y * h.y < 0.04f) h = v.u;   /* straight up or down: the top */
    float head = atan2f(h.x, h.y);
    /* turn the world about Z by +head: that heading becomes 0 */
    float c = cosf(head * 0.5f), s = sinf(head * 0.5f);
    float *q = o->q;
    float q0 = q[0], q1 = q[1], q2 = q[2], q3 = q[3];
    /* (c, 0, 0, s) * q */
    q[0] = c * q0 - s * q3;
    q[1] = c * q1 - s * q2;
    q[2] = c * q2 + s * q1;
    q[3] = c * q3 + s * q0;
    q_norm(q);
}
