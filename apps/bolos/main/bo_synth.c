/*
 * BOLOS - a synthetic arm that makes IMU samples (see bo_synth.h)
 *
 * World: x to the bowler's right, y down the lane, z up. The shoulder is
 * the origin and the arm hangs along -z. The arm's frame is turned by, in
 * order: the bowler's facing (about z), the sideways sweep (about the
 * forward axis), the swing (about the sideways axis, + brings the hand
 * forward) and the twist (about the arm itself). The watch sits in that
 * frame with its own turn, and what it feels is computed from the motion
 * by finite differences: the turn from the change of orientation, the pull
 * from the second difference of its position plus gravity.
 */
#include "bo_synth.h"

#include <string.h>

#define G 9.81f

void bo_synth_defaults(bo_synth_params_t *p)
{
    memset(p, 0, sizeof(*p));
    p->omega_dps = 170.0f;
    p->back_deg = 60.0f;
    p->hold = BO_HOLD_HAND;
    p->noise = 1.0f;
    p->lift_ms = 20.0f;
    p->seed = 12345;
}

static float frand(bo_synth_t *s)
{
    s->rng ^= s->rng << 13;
    s->rng ^= s->rng >> 17;
    s->rng ^= s->rng << 5;
    return (float)(s->rng & 0xFFFFFF) / 16777216.0f;
}

static float gauss(bo_synth_t *s)
{
    return (frand(s) + frand(s) + frand(s) + frand(s) - 2.0f) * 1.732f;
}

static m3 cols(v3 x, v3 y, v3 z)
{
    m3 r = { { { x.x, y.x, z.x }, { x.y, y.y, z.y }, { x.z, y.z, z.z } } };
    return r;
}

void bo_synth_init(bo_synth_t *s, const bo_synth_params_t *p)
{
    memset(s, 0, sizeof(*s));
    s->p = *p;
    s->rng = p->seed ? p->seed : 1;
    /* the watch's axes (+x the top of the screen, +z into the screen) in the
     * arm's frame, arm hanging, palm towards the body */
    if (p->hold == BO_HOLD_WRIST) {
        s->mount = cols(v3_make(0, 1, 0), v3_make(0, 0, -1), v3_make(-1, 0, 0));
        s->len = 0.58f;
    } else {
        s->mount = cols(v3_make(0, 0, -1), v3_make(1, 0, 0), v3_make(0, -1, 0));
        s->len = 0.72f;
    }
    float ang = v3_len(p->mount);
    if (ang > 1e-6f) {
        m3 e = m3_axis(v3_scale(p->mount, 1.0f / ang), ang);
        s->mount = m3_mul(&s->mount, &e);
    }
    if (p->noise > 0) {
        s->bias = v3_make(gauss(s) * 1.5f * p->noise, gauss(s) * 1.5f * p->noise, gauss(s) * 1.5f * p->noise);
    }
    float B = p->back_deg * BO_DEG;
    float W = bo_maxf(p->omega_dps, 20.0f) * BO_DEG;
    s->t_still = 0.35f;
    s->t_back = B * BO_PI / (2.0f * 0.65f * W);
    s->t_fwd = B * BO_PI / W;
    s->t_rel = s->t_still + s->t_back + s->t_fwd * 0.5f;
    s->t_end = s->t_still + s->t_back + s->t_fwd + 0.35f;
}

float bo_synth_release_t(const bo_synth_t *s) { return s->t_rel; }
float bo_synth_duration(const bo_synth_t *s) { return s->t_end; }

bo_pose_t bo_synth_pose(const bo_synth_t *s, float t)
{
    bo_pose_t q = { 0, 0, 0 };
    float B = s->p.back_deg * BO_DEG;
    float t1 = s->t_still, t2 = t1 + s->t_back, t3 = t2 + s->t_fwd;
    if (t < t1) q.beta = 0;
    else if (t < t2) q.beta = -B * (1 - cosf(BO_PI * (t - t1) / s->t_back)) * 0.5f;
    else if (t < t3) q.beta = -B + B * (1 - cosf(BO_PI * (t - t2) / s->t_fwd));
    else q.beta = B;

    /* sideways: a raised-cosine burst of rate around the bottom */
    const float Wd = 0.15f;
    float lat = s->p.lat_dps * BO_DEG, tau = t - s->t_rel;
    if (tau <= -Wd) q.delta = 0;
    else if (tau >= Wd) q.delta = lat * Wd;
    else q.delta = lat * ((tau + Wd) * 0.5f + Wd / (2 * BO_PI) * sinf(BO_PI * tau / Wd));

    /* the twist, over the last quarter second */
    float x = (t - (s->t_rel - 0.25f)) / 0.29f;
    x = bo_clampf(x, 0, 1);
    q.psi = s->p.twist_deg * BO_DEG * x * x * (3 - 2 * x);
    return q;
}

static m3 arm_rot(const bo_synth_t *s, bo_pose_t q)
{
    m3 yaw = m3_axis(v3_make(0, 0, 1), s->p.yaw_deg * BO_DEG);
    m3 side = m3_axis(v3_make(0, 1, 0), -q.delta);
    m3 swing = m3_axis(v3_make(1, 0, 0), q.beta);
    m3 twist = m3_axis(v3_make(0, 0, 1), -q.psi);
    m3 a = m3_mul(&yaw, &side);
    a = m3_mul(&a, &swing);
    return m3_mul(&a, &twist);
}

static v3 pos_of(const bo_synth_t *s, bo_pose_t q)
{
    m3 r = arm_rot(s, q);
    return m3_mul_v(&r, v3_make(0, 0, -s->len));
}

static m3 dev_of(const bo_synth_t *s, bo_pose_t q)
{
    m3 r = arm_rot(s, q);
    return m3_mul(&r, &s->mount);
}

static float clip(float v, float lim) { return bo_clampf(v, -lim, lim); }

/* the sample, from the poses a little before, at and a little after */
static void kin(bo_synth_t *s, bo_pose_t qm, bo_pose_t q0, bo_pose_t qp, float h, bo_imu_s *out)
{
    m3 R0 = dev_of(s, q0), Rm = dev_of(s, qm), Rp = dev_of(s, qp);
    /* the turn, in the watch's frame: R^T dR/dt is the skew matrix of w */
    m3 dR;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) dR.m[i][j] = (Rp.m[i][j] - Rm.m[i][j]) / (2 * h);
    m3 Rt;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) Rt.m[i][j] = R0.m[j][i];
    m3 W = m3_mul(&Rt, &dR);
    v3 w = v3_make((W.m[2][1] - W.m[1][2]) * 0.5f, (W.m[0][2] - W.m[2][0]) * 0.5f, (W.m[1][0] - W.m[0][1]) * 0.5f);
    /* the pull: acceleration plus gravity's reaction, in the watch's frame */
    v3 pm = pos_of(s, qm), p0 = pos_of(s, q0), pp = pos_of(s, qp);
    v3 acc = v3_scale(v3_add(v3_sub(pp, v3_scale(p0, 2)), pm), 1.0f / (h * h));
    v3 f = m3_tmul_v(&R0, v3_add(acc, v3_make(0, 0, G)));
    float n = s->p.noise;
    out->a[0] = clip(f.x / G + gauss(s) * 0.008f * n, 4.0f);
    out->a[1] = clip(f.y / G + gauss(s) * 0.008f * n, 4.0f);
    out->a[2] = clip(f.z / G + gauss(s) * 0.008f * n, 4.0f);
    out->g[0] = clip(w.x / BO_DEG + s->bias.x + gauss(s) * 0.6f * n, 256.0f);
    out->g[1] = clip(w.y / BO_DEG + s->bias.y + gauss(s) * 0.6f * n, 256.0f);
    out->g[2] = clip(w.z / BO_DEG + s->bias.z + gauss(s) * 0.6f * n, 256.0f);
}

void bo_synth_sample(bo_synth_t *s, float t, bo_imu_s *out)
{
    const float h = 0.002f;
    kin(s, bo_synth_pose(s, t - h), bo_synth_pose(s, t), bo_synth_pose(s, t + h), h, out);
}

void bo_synth_live_target(bo_synth_t *s, float beta, float delta, float psi)
{
    s->live_target.beta = beta;
    s->live_target.delta = delta;
    s->live_target.psi = psi;
}

/* Live: each angle follows its target through a critically damped spring,
 * which turns the mouse's steps into an arm with mass; the pose a moment
 * before and after comes from the spring's own speed and acceleration. */
void bo_synth_live_sample(bo_synth_t *s, float dt, uint32_t t_ms, bo_imu_s *out)
{
    const float wn = 22.0f;
    float *q = &s->live_pose.beta, *v = &s->live_vel.beta;
    const float *tg = &s->live_target.beta;
    float acc[3];
    int steps = (int)(dt / 0.001f) + 1;
    float h = dt / (float)steps;
    for (int k = 0; k < steps; k++) {
        for (int i = 0; i < 3; i++) {
            acc[i] = wn * wn * (tg[i] - q[i]) - 2.0f * wn * v[i];
            v[i] += acc[i] * h;
            q[i] += v[i] * h;
        }
    }
    for (int i = 0; i < 3; i++) acc[i] = wn * wn * (tg[i] - q[i]) - 2.0f * wn * v[i];
    const float e = 0.002f;
    bo_pose_t qm, q0, qp;
    float *pm = &qm.beta, *p0 = &q0.beta, *pp = &qp.beta;
    for (int i = 0; i < 3; i++) {
        p0[i] = q[i];
        pm[i] = q[i] - v[i] * e + 0.5f * acc[i] * e * e;
        pp[i] = q[i] + v[i] * e + 0.5f * acc[i] * e * e;
    }
    kin(s, qm, q0, qp, e, out);
    out->t = t_ms;
}
