/*
 * BOLOS - reading the swing from the IMU
 *
 * The swing is a pendulum: the arm turns about the shoulder's sideways axis
 * and whatever is fixed to the forearm (a watch on the wrist, a watch in the
 * hand) turns with it. In the sensor's frame that gives three directions,
 * all of them found from the data and none from how the watch is held:
 *
 *   u  the swing axis: where the gyro points while the arm swings. A rigid
 *      arm turning about a fixed axis keeps that axis fixed in the sensor's
 *      frame too, whatever the mount.
 *   d  the arm, shoulder to hand: at the bottom of the swing the
 *      accelerometer feels gravity plus the centripetal pull, both along the
 *      arm, so d is minus the accelerometer, without its part along u.
 *   f  forward, u x d: where the hand is going at the bottom.
 *
 * At release the gyro is split along those three: along u is the swing (the
 * ball's speed), along f is the hand moving sideways (its angle off the
 * swing's plane), along d is the wrist turning (the hook). Dot and cross
 * products of vectors measured in one frame do not change if the frame is
 * rotated, which is the whole trick: wrist and hand read the same.
 *
 * Two details. The swing's own plane is the reference for "straight", taken
 * over the backswing and the start of the forward swing; a wrist that turns
 * during the swing turns the sensor about d, so that history is turned back
 * by the twist measured since. And the gyro of this board clips at 256 dps
 * on each axis: near release the samples that touch the range are left out,
 * and the speed also comes from the centripetal pull, which does not clip
 * until 4 g.
 */
#include "bo_swing.h"
#include "bo_vec.h"

#include <string.h>

#define R_ARM       0.65f               /* shoulder to the watch, m */
#define G_CLIP      250.0f              /* dps: at the gyro's range (256) */
#define A_CLIP      3.9f                /* g: at the accelerometer's (4) */
#define V_MIN       4.2f                /* ball, m/s (15 km/h) */
#define V_MAX       9.6f                /* (34.5 km/h) */
#define SWEEP_MIN   20.0f               /* degrees of forward swing */
#define TWIST_DEAD  6.0f                /* degrees of twist that do not hook */

void bo_swing_defaults(bo_swing_cfg_t *c)
{
    c->min_dps = 60.0f;
    c->full_dps = 220.0f;
    c->dir_gain = 0.20f;
    c->spin_gain = 0.040f;
    c->lift_lag_ms = 0.0f;
    c->gyro_sign = 0;
}

float bo_swing_speed_of(const bo_swing_cfg_t *c, float dps)
{
    float k = (dps - c->min_dps) / bo_maxf(c->full_dps - c->min_dps, 1.0f);
    return V_MIN + bo_clampf(k, 0, 1) * (V_MAX - V_MIN);
}

void bo_swing_reset(bo_swing_t *sw, uint32_t t_arm)
{
    bo_swing_cfg_t c = sw->cfg;
    memset(sw, 0, sizeof(*sw));
    sw->cfg = c;
    sw->t_arm = t_arm;
}

void bo_swing_add(bo_swing_t *sw, const bo_imu_s *s)
{
    sw->s[sw->head] = *s;
    sw->head = (sw->head + 1) % BO_SW_N;
    if (sw->count < BO_SW_N) sw->count++;
    sw->total++;
}

/* sample i of the window, 0 the oldest */
static const bo_imu_s *at(const bo_swing_t *sw, int i)
{
    return &sw->s[(sw->head - sw->count + i + 2 * BO_SW_N) % BO_SW_N];
}

static v3 acc(const bo_imu_s *s) { return v3_make(s->a[0], s->a[1], s->a[2]); }

static bool clipped(const bo_imu_s *s)
{
    for (int k = 0; k < 3; k++)
        if (bo_absf(s->g[k]) >= G_CLIP || bo_absf(s->a[k]) >= A_CLIP) return true;
    return false;
}

typedef struct {
    float sign;
    v3 bias;                            /* dps */
} gyro_t;

/* rad/s, bias removed, with the sign in use */
static v3 gyr(const gyro_t *gy, const bo_imu_s *s)
{
    return v3_scale(v3_make(s->g[0] - gy->bias.x, s->g[1] - gy->bias.y, s->g[2] - gy->bias.z), gy->sign * BO_DEG);
}

static float dt_at(const bo_swing_t *sw, int i)
{
    if (i <= 0) return 0.008f;
    float d = (float)(uint32_t)(at(sw, i)->t - at(sw, i - 1)->t) / 1000.0f;
    return bo_clampf(d, 0.001f, 0.05f);
}

static int index_at(const bo_swing_t *sw, int32_t t)
{
    /* the last sample at or before t (0 if none) */
    int best = 0;
    for (int i = 0; i < sw->count; i++) {
        if ((int32_t)(at(sw, i)->t - (uint32_t)t) <= 0) best = i;
        else break;
    }
    return best;
}

/* the still moment before the swing: its mean is the gyro's bias */
static v3 bias_of(const bo_swing_t *sw)
{
    v3 sum = v3_make(0, 0, 0);
    int n = 0;
    for (int i = 0; i < sw->count; i++) {
        const bo_imu_s *s = at(sw, i);
        if ((uint32_t)(s->t - sw->t_arm) > 250) break;
        v3 g = v3_make(s->g[0], s->g[1], s->g[2]);
        if (v3_len(g) > 20.0f) return v3_make(0, 0, 0);
        sum = v3_add(sum, g);
        n++;
    }
    return n >= 5 ? v3_scale(sum, 1.0f / (float)n) : v3_make(0, 0, 0);
}

/* Does this gyro turn the way the accelerometer sees the world turn? At
 * the bottom of a swing the arm hangs straight down and the watch feels
 * gravity and the centripetal pull together, both straight up the arm; so
 * does a watch held still. From the last such moment before release (the
 * backswing's bottom, its fastest point, or the still moment before it)
 * that "up" is carried along by the gyro to the release - seen from a
 * turning watch the world turns the other way, -w x up - once with the
 * gyro's sign and once with the opposite, and compared with the "up" the
 * accelerometer feels at the release's bottom. +1: this sign; -1: the
 * other one, and the caller reads the swing again; 0: no way to tell. */
static float sign_vote(const bo_swing_t *sw, const gyro_t *gy, int p, v3 u)
{
    uint32_t tp = at(sw, p)->t;
    int i0 = -1;
    float best = 40.0f * BO_DEG;
    for (int i = p; i > 0; i--) {
        if ((uint32_t)(tp - at(sw, i)->t) > 1500) break;
        v3 w = gyr(gy, at(sw, i));
        if (v3_dot(w, u) < 0 && v3_len(w) > best && !clipped(at(sw, i))) {
            best = v3_len(w);
            i0 = i;
        }
    }
    if (i0 < 0) {
        /* no backswing: the still moment at the start, if it was still */
        i0 = 0;
        while (i0 < p && (uint32_t)(tp - at(sw, i0)->t) > 1500) i0++;
        if (v3_len(gyr(gy, at(sw, i0))) > 20.0f * BO_DEG) return 0.0f;
    }
    v3 g1 = v3_norm(acc(at(sw, i0))), g2 = g1;
    for (int i = i0 + 1; i <= p; i++) {
        v3 w = gyr(gy, at(sw, i));
        float dt = dt_at(sw, i);
        g1 = v3_norm(v3_madd(g1, v3_cross(w, g1), -dt));
        g2 = v3_norm(v3_madd(g2, v3_cross(w, g2), dt));
    }
    v3 n = v3_norm(acc(at(sw, p)));
    float e1 = v3_len(v3_sub(n, g1)), e2 = v3_len(v3_sub(n, g2));
    return e1 + e2 > 0.05f ? (e2 - e1) / (e1 + e2) : 0.0f;
}

static v3 arm_at(const bo_swing_t *sw, int p);

/* Everything about a swing whose release is at sample p. */
static void read_at(const bo_swing_t *sw, const gyro_t *gy, int p, int lift, int32_t tw_end, bo_throw_t *out)
{
    const bo_imu_s *sp = at(sw, p);
    uint32_t tp = sp->t;
    v3 wp = gyr(gy, sp);

    /* d: the arm, from the accelerometer around the bottom */
    v3 d = arm_at(sw, p);
    v3 u0 = v3_norm(v3_perp(wp, d));

    /* u: the swing's plane, over the backswing and the start of the forward
     * swing, each sample turned back by the wrist's twist since then */
    v3 U = v3_make(0, 0, 0);
    float psi = 0;
    for (int i = p; i >= 0; i--) {
        const bo_imu_s *s = at(sw, i);
        if ((uint32_t)(tp - s->t) > 1000) break;
        if (i < p) psi += v3_dot(gyr(gy, at(sw, i + 1)), d) * dt_at(sw, i + 1);
        v3 w = gyr(gy, s);
        if ((uint32_t)(tp - s->t) <= 180 || v3_len(w) < 30.0f * BO_DEG) continue;
        v3 wr = v3_rot(w, d, -psi);
        float k = clipped(s) ? 0.3f : 1.0f;
        U = v3_madd(U, wr, v3_dot(wr, u0) >= 0 ? k : -k);
    }
    v3 u = v3_perp(U, d);
    if (v3_len(u) < 0.3f) u = v3_perp(wp, d);
    u = v3_norm(u);
    if (v3_dot(u, wp) < 0) u = v3_scale(u, -1.0f);
    v3 f = v3_norm(v3_cross(u, d));

    /* the turn at release: the unclipped samples nearest the peak */
    v3 wr = v3_make(0, 0, 0);
    int nw = 0, nclip = 0;
    for (int i = 0; i < sw->count; i++) {
        int32_t dt = (int32_t)(at(sw, i)->t - tp);
        if (dt < -24 || dt > 24) continue;
        if (clipped(at(sw, i))) {
            nclip++;
            continue;
        }
        wr = v3_add(wr, gyr(gy, at(sw, i)));
        nw++;
    }
    if (!nw) {
        /* all clipped: the nearest clean ones on either side, within 120 ms */
        for (int side = -1; side <= 1; side += 2) {
            for (int i = p; i >= 0 && i < sw->count; i += side) {
                if ((uint32_t)(bo_absf((float)(int32_t)(at(sw, i)->t - tp))) > 120) break;
                if (!clipped(at(sw, i))) {
                    wr = v3_add(wr, gyr(gy, at(sw, i)));
                    nw++;
                    break;
                }
            }
        }
        if (!nw) nclip = 99;
    }
    wr = nw ? v3_scale(wr, 1.0f / (float)nw) : wp;
    float wu = v3_dot(wr, u), wf = v3_dot(wr, f);

    /* speed: the swing's rate, or the centripetal pull if the gyro clipped */
    float sw_dps = sqrtf(wu * wu + wf * wf) / BO_DEG;
    float ag = v3_len(acc(sp));
    if (nclip) {
        float wa = sqrtf(bo_maxf(ag - 1.0f, 0) * 9.81f / R_ARM) / BO_DEG;
        sw_dps = bo_maxf(sw_dps, wa);
    }
    /* the hand let go before the bottom: the ball has what the arm had then */
    if (lift >= 0 && lift < p) {
        v3 wl = gyr(gy, at(sw, lift));
        float l = sqrtf(v3_dot(wl, u) * v3_dot(wl, u) + v3_dot(wl, f) * v3_dot(wl, f)) / BO_DEG;
        sw_dps = bo_minf(sw_dps, l);
    }

    /* the wrist's twist through the release: from a third of a second
     * before the bottom to just after the hand let go. Generous on purpose:
     * near the bottom the swing's rate is flat, and the bottom found can be
     * a tenth of a second off. */
    float tw = 0;
    for (int i = 1; i < sw->count; i++) {
        int32_t dt = (int32_t)(at(sw, i)->t - tp);
        int32_t de = (int32_t)(at(sw, i)->t - (uint32_t)tw_end);
        if (dt > -350 && de <= 0) tw += v3_dot(gyr(gy, at(sw, i)), d) * dt_at(sw, i);
    }

    /* the sweeps: forward back to where the swing turned, and the backswing */
    float fwd = 0, back = 0;
    int i = p;
    for (; i > 0; i--) {
        float r = v3_dot(gyr(gy, at(sw, i)), u);
        if (r <= 0) break;
        fwd += r * dt_at(sw, i);
    }
    for (; i > 0; i--) {
        float r = v3_dot(gyr(gy, at(sw, i)), u);
        if (r > 20.0f * BO_DEG) break;
        if ((uint32_t)(tp - at(sw, i)->t) > 1500) break;
        if (r < 0) back -= r * dt_at(sw, i);
    }

    out->gyro_check = sign_vote(sw, gy, p, u);

    out->peak_dps = sw_dps;
    out->sweep_deg = fwd / BO_DEG;
    out->back_deg = back / BO_DEG;
    out->dir_deg = atan2f(-wf, wu) / BO_DEG;
    out->twist_deg = tw / BO_DEG;
    out->acc_g = ag;
    out->clipped = nclip;
    out->t_peak = tp;

    if (sw_dps < sw->cfg.min_dps) {
        out->why = BO_SW_WEAK;
        return;
    }
    if (out->sweep_deg < SWEEP_MIN) {
        out->why = BO_SW_SHORT;
        return;
    }
    out->why = BO_SW_OK;
    out->speed = bo_swing_speed_of(&sw->cfg, sw_dps);
    float ang = out->dir_deg * sw->cfg.dir_gain;
    if (nclip == 99) ang *= 0.5f;
    out->angle = bo_clampf(ang, -5.0f, 5.0f) * BO_DEG;
    /* a wrist that wobbles a few degrees does not hook: the twist counts
     * past a small dead zone */
    float twe = bo_absf(out->twist_deg) - TWIST_DEAD;
    float spin = twe > 0 ? (out->twist_deg > 0 ? twe : -twe) * sw->cfg.spin_gain : 0.0f;
    out->spin = bo_clampf(spin, -3.2f, 3.2f);
}

static void rate_of(const bo_swing_t *sw, bo_throw_t *out)
{
    out->n = sw->count;
    if (sw->count > 1) {
        float span = (float)(uint32_t)(at(sw, sw->count - 1)->t - at(sw, 0)->t);
        out->hz = span > 0 ? (float)(sw->count - 1) * 1000.0f / span : 0;
    }
}

/* The arm, from the accelerometer around sample p. Near the bottom the
 * watch feels gravity and the centripetal pull, both along the arm; the
 * pull along the path (speeding up, then slowing down) and gravity's tilt
 * (arm behind, then in front) change sign across the bottom, so a mean over
 * a stretch on either side leaves the arm. */
static v3 arm_at(const bo_swing_t *sw, int p)
{
    uint32_t tp = at(sw, p)->t;
    v3 aa = v3_make(0, 0, 0);
    for (int i = 0; i < sw->count; i++) {
        int32_t dt = (int32_t)(at(sw, i)->t - tp);
        if (dt >= -200 && dt <= 200) aa = v3_add(aa, acc(at(sw, i)));
    }
    return v3_scale(v3_norm(aa), -1.0f);
}

/* The bottom of the swing between two times: the fastest swing, not the
 * fastest turn. A wrist twisting hard just before release turns the watch
 * faster than the arm does, so the twist (the turn about the arm) is taken
 * out, with the arm found at the first guess and found again. */
static int peak_between(const bo_swing_t *sw, const gyro_t *gy, int32_t t0, int32_t t1, int32_t anchor, float *mag)
{
    int best = -1;
    v3 d = v3_make(0, 0, 0);
    for (int pass = 0; pass < 3; pass++) {
        float bm = 0;
        int b = -1;
        for (int i = 0; i < sw->count; i++) {
            uint32_t t = at(sw, i)->t;
            if ((int32_t)(t - (uint32_t)t0) < 0 || (int32_t)(t - (uint32_t)t1) > 0) continue;
            float m = v3_len(v3_perp(gyr(gy, at(sw, i)), d));
            if (anchor) {
                /* the hand let go about here: near the bottom, the flat top
                 * of the swing's rate is split by the thumb */
                float off = bo_absf((float)(int32_t)(t - (uint32_t)anchor)) / 600.0f;
                m *= 1.0f - 0.25f * bo_minf(off, 1.0f);
            }
            if (m > bm) {
                bm = m;
                b = i;
            }
        }
        *mag = bm / BO_DEG;
        if (b < 0 || b == best) break;
        best = b;
        d = arm_at(sw, best);
    }
    return best;
}

void bo_swing_eval_hand(bo_swing_t *sw, uint32_t t_lift, bo_throw_t *out)
{
    gyro_t gy = { sw->cfg.gyro_sign < 0 ? -1.0f : 1.0f, bias_of(sw) };
    for (int pass = 0; pass < 2; pass++) {
        memset(out, 0, sizeof(*out));
        rate_of(sw, out);
        out->why = BO_SW_NONE;
        if (sw->count < 10) return;
        int32_t tl = (int32_t)t_lift - (int32_t)sw->cfg.lift_lag_ms;
        float mag;
        int p = peak_between(sw, &gy, tl - 700, tl + 120, tl - 20, &mag);
        if (p < 0 || mag < 15.0f) return;
        int lift = index_at(sw, tl);
        if ((int32_t)(at(sw, p)->t - (uint32_t)tl) < 40) lift = -1;     /* at or after the bottom */
        int32_t tpk = (int32_t)at(sw, p)->t;
        int32_t end = tl + 60 > tpk ? tl + 60 : tpk;
        if (end > tpk + 150) end = tpk + 150;
        read_at(sw, &gy, p, lift, end, out);
        if (sw->cfg.gyro_sign != 0 || out->gyro_check > -0.3f) return;
        gy.sign = -gy.sign;             /* the gyro is the other way round: again */
    }
}

int bo_swing_poll_wrist(bo_swing_t *sw, uint32_t now, uint32_t timeout_ms, bo_throw_t *out)
{
    if ((uint32_t)(now - sw->t_arm) > timeout_ms) {
        memset(out, 0, sizeof(*out));
        out->why = sw->w_phase ? BO_SW_WEAK : BO_SW_TIMEOUT;
        return -1;
    }
    if (sw->count < 2) return 0;
    const bo_imu_s *s = at(sw, sw->count - 1);
    if ((uint32_t)(s->t - sw->t_arm) < 400) return 0;      /* the arm drops into place */
    gyro_t gy = { sw->cfg.gyro_sign < 0 ? -1.0f : 1.0f, v3_make(0, 0, 0) };
    v3 w = gyr(&gy, s);
    float m = v3_len(w) / BO_DEG;
    float dt = dt_at(sw, sw->count - 1);
    v3 u1 = v3_make(sw->w_u1[0], sw->w_u1[1], sw->w_u1[2]);

    switch (sw->w_phase) {
    case 0:
        if (m > 35.0f) {
            v3 n = v3_norm(w);
            sw->w_u1[0] = n.x; sw->w_u1[1] = n.y; sw->w_u1[2] = n.z;
            sw->w_sweep1 = 0;
            sw->w_phase = 1;
        }
        break;
    case 1: {
        float r = v3_dot(w, u1) / BO_DEG;
        if (r > 0) sw->w_sweep1 += r * dt;
        if (r < -40.0f) {
            if (sw->w_sweep1 < 15.0f) {
                /* a wobble, not a backswing: this is the first swing */
                v3 n = v3_norm(w);
                sw->w_u1[0] = n.x; sw->w_u1[1] = n.y; sw->w_u1[2] = n.z;
                sw->w_sweep1 = 0;
            } else {
                sw->w_phase = 2;
                sw->w_sweep2 = 0;
                sw->w_peak2 = 0;
                sw->w_t2 = s->t;
            }
        }
        break;
    }
    case 2: {
        float r = -v3_dot(w, u1) / BO_DEG;
        if (r > 0) sw->w_sweep2 += r * dt;
        if (m > sw->w_peak2) {
            sw->w_peak2 = m;
            sw->w_peak2_idx = (int)sw->total - 1;
            sw->w_peak2_t = s->t;
        }
        /* Over once the arm turns back at the top of the follow-through,
         * or has slowed for a third of a second: the reading wants the
         * samples on both sides of the bottom, so the ball leaves a moment
         * after the hand did. */
        bool over = (r < -20.0f) || ((uint32_t)(s->t - sw->w_peak2_t) > 350 && m < 0.6f * sw->w_peak2);
        if (over && sw->w_peak2 >= sw->cfg.min_dps && sw->w_sweep2 >= SWEEP_MIN) {
            memset(out, 0, sizeof(*out));
            rate_of(sw, out);
            /* the bottom is the fastest swing, not the fastest turn */
            float mag;
            int p = peak_between(sw, &gy, (int32_t)sw->w_t2, (int32_t)s->t - 100, 0, &mag);
            if (p < 0) p = sw->count - 1;
            read_at(sw, &gy, p, -1, (int32_t)at(sw, p)->t + 120, out);
            if (sw->cfg.gyro_sign == 0 && out->gyro_check < -0.3f) {
                gy.sign = -gy.sign;
                rate_of(sw, out);
                read_at(sw, &gy, p, -1, (int32_t)at(sw, p)->t + 120, out);
            }
            if (out->why == BO_SW_OK) return 1;
            /* not a throw after all: wait for the next */
            sw->w_phase = 0;
            break;
        }
        if (r < -40.0f) {
            /* turned back again without a throw: this one was the backswing */
            sw->w_u1[0] = -u1.x; sw->w_u1[1] = -u1.y; sw->w_u1[2] = -u1.z;
            sw->w_sweep1 = sw->w_sweep2;
            sw->w_phase = 2;
            sw->w_sweep2 = 0;
            sw->w_peak2 = 0;
            sw->w_t2 = s->t;
        }
        break;
    }
    default:
        break;
    }
    return 0;
}
