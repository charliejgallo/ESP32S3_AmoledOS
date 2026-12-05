/*
 * BOLOS - the lane, the ball and the ten pins (see bo_phys.h)
 *
 * The pins are impulse-based rigid bodies. A pin is symmetric about its
 * axis, so its orientation for everything here is the axis alone, and its
 * inertia is two numbers (about the axis, across it). Each step: gravity,
 * then the contacts solved as impulses a few times over (ball and pins,
 * pins and pins, pins and the floor and the walls), then positions. A
 * contact pushes along the normal with the pair's restitution and drags
 * along the surface with its friction, at the contact point, so a ball
 * catching a pin low kicks its base out and tips it back, and a pin that
 * lands on its head bounces and turns.
 *
 * Standing pins sleep: nothing about them is integrated until something
 * touches them, which is what keeps the rack still and the step cheap.
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
#include "bo_phys.h"

#include <stdlib.h>
#include <string.h>

#define G           9.81f
#define BALL_M      6.8f
#define PIN_M       1.53f
#define PIN_IP      0.0135f             /* across the axis, at the centre */
#define PIN_IA      0.0017f             /* about the axis */
#define BASE_R      0.026f              /* the base's flat rim */
#define E_BALL_PIN  0.65f
#define E_PIN_PIN   0.45f
#define E_FLOOR     0.30f
#define E_WALL      0.45f
#define MU_PIN      0.20f               /* pin on wood */
#define MU_PP       0.15f
#define MU_OIL      0.012f
#define MU_DRY      0.19f
#define MU_DECK     0.22f
#define PIT_FLOOR   (-0.42f)

#define SP(i) (1 << (i))

const float bo_pin_spot[10][2] = {
    { 0.0f,     BO_HEAD_Y },
    { -0.1524f, BO_HEAD_Y + 0.2640f }, { 0.1524f, BO_HEAD_Y + 0.2640f },
    { -0.3048f, BO_HEAD_Y + 0.5280f }, { 0.0f, BO_HEAD_Y + 0.5280f }, { 0.3048f, BO_HEAD_Y + 0.5280f },
    { -0.4572f, BO_HEAD_Y + 0.7920f }, { -0.1524f, BO_HEAD_Y + 0.7920f },
    { 0.1524f, BO_HEAD_Y + 0.7920f },  { 0.4572f, BO_HEAD_Y + 0.7920f },
};

/* along the axis from the base, and the sphere's radius: base, belly, neck,
 * the neck's top, head */
const float bo_pin_sph[BO_PIN_NS][2] = {
    { 0.040f, 0.040f }, { 0.112f, 0.0605f }, { 0.190f, 0.046f }, { 0.262f, 0.024f }, { 0.334f, 0.032f },
};

static float frand(bo_phys_t *ph)
{
    ph->rng ^= ph->rng << 13;
    ph->rng ^= ph->rng >> 17;
    ph->rng ^= ph->rng << 5;
    return (float)(ph->rng & 0xFFFFFF) / 16777216.0f;
}

float bo_floor_z(float x, float y)
{
    if (y > BO_DECK_END) return PIT_FLOOR;
    float ax = bo_absf(x);
    if (ax <= BO_LANE_HW) return 0.0f;
    if (ax <= BO_KICK_X) {
        /* the gutter: a round channel 5 cm deep */
        float c = (ax - BO_LANE_HW) / BO_GUTTER_W * 2.0f - 1.0f;
        return -0.05f * (1.0f - c * c * 0.6f);
    }
    return 0.0f;
}

float bo_lane_mu(float y)
{
    if (y < BO_OIL_END - 1.5f) return MU_OIL;
    if (y < BO_OIL_END) return MU_OIL + (MU_DRY - MU_OIL) * (y - (BO_OIL_END - 1.5f)) / 1.5f;
    if (y < BO_DECK_START) return MU_DRY;
    return MU_DECK;
}

static void snd(bo_phys_t *ph, int kind, float v, int pin)
{
    if (pin >= 0) {
        if (ph->snd_cool[pin] > 0 && v < 2.0f) return;
        ph->snd_cool[pin] = 0.05f;
    }
    ph->snd[ph->snd_head % BO_SND_Q] = (uint8_t)kind;
    ph->snd_v[ph->snd_head % BO_SND_Q] = v;
    ph->snd_head++;
}

void bo_phys_init(bo_phys_t *ph, uint32_t seed)
{
    memset(ph, 0, sizeof(*ph));
    ph->rng = seed ? seed : 1;
    ph->ball.rot = m3_id();
    bo_phys_rack(ph, 0x3FF);
}

static void pin_upright(bo_pin_t *p, float x, float y)
{
    memset(p, 0, sizeof(*p));
    p->p = v3_make(x, y, BO_PIN_COM);
    p->a = v3_make(0, 0, 1);
    p->asleep = true;
}

static void ball_reset(bo_phys_t *ph)
{
    bo_ball_t *b = &ph->ball;
    m3 r = b->rot;
    memset(b, 0, sizeof(*b));
    b->rot = r;
    b->p = v3_make(0, 0.3f, BO_BALL_R);
    ph->t_deck = -1;
    ph->hit_x_set = false;
}

void bo_phys_rack(bo_phys_t *ph, uint16_t standing)
{
    for (int i = 0; i < 10; i++) {
        pin_upright(&ph->pin[i], bo_pin_spot[i][0], bo_pin_spot[i][1]);
        if (!(standing & SP(i))) ph->pin[i].gone = true;
    }
    ball_reset(ph);
}

void bo_phys_keep(bo_phys_t *ph, uint16_t standing)
{
    for (int i = 0; i < 10; i++) {
        bo_pin_t *p = &ph->pin[i];
        if (standing & SP(i)) {
            float x = p->p.x - p->a.x * BO_PIN_COM, y = p->p.y - p->a.y * BO_PIN_COM;
            pin_upright(p, x, y);
        } else {
            p->gone = true;
        }
    }
    ball_reset(ph);
}

void bo_phys_launch(bo_phys_t *ph, float x, float angle, float speed, float side)
{
    bo_ball_t *b = &ph->ball;
    ball_reset(ph);
    b->p = v3_make(x, 0.3f, BO_BALL_R);
    b->v = v3_make(speed * sinf(angle), speed * cosf(angle), 0);
    b->side = b->v.x + side;
    b->rolling = true;
    for (int i = 0; i < 10; i++) ph->pin[i].hit = false;
}

/* --------------------------------------------------------------------------
 * Rigid bodies
 * -------------------------------------------------------------------------- */

/* the inverse inertia of a pin, applied to x */
static v3 inv_i(const bo_pin_t *p, v3 x)
{
    float k = v3_dot(x, p->a);
    v3 along = v3_scale(p->a, k);
    return v3_add(v3_scale(v3_sub(x, along), 1.0f / PIN_IP), v3_scale(along, 1.0f / PIN_IA));
}

static void wake(bo_pin_t *p)
{
    p->asleep = false;
    p->still = 0;
}

/* how a unit impulse along n at r (from the centre) moves the point */
static float eff(const bo_pin_t *p, v3 r, v3 n)
{
    v3 rn = v3_cross(r, n);
    return 1.0f / PIN_M + v3_dot(n, v3_cross(inv_i(p, rn), r));
}

static void apply(bo_pin_t *p, v3 r, v3 j)
{
    p->v = v3_madd(p->v, j, 1.0f / PIN_M);
    p->w = v3_add(p->w, inv_i(p, v3_cross(r, j)));
}

/* a pin against something fixed, at the world point c with normal n */
static float contact_fixed(bo_pin_t *p, v3 c, v3 n, float e, float mu)
{
    v3 r = v3_sub(c, p->p);
    v3 vc = v3_add(p->v, v3_cross(p->w, r));
    float vn = v3_dot(vc, n);
    if (vn >= 0) return 0;
    float ee = vn < -0.6f ? e : 0.0f;
    float jn = -(1 + ee) * vn / eff(p, r, n);
    apply(p, r, v3_scale(n, jn));
    /* friction, up to mu of the push */
    vc = v3_add(p->v, v3_cross(p->w, r));
    v3 vt = v3_perp(vc, n);
    float lt = v3_len(vt);
    if (lt > 1e-5f) {
        v3 t = v3_scale(vt, 1.0f / lt);
        float jt = lt / eff(p, r, t);
        if (jt > mu * jn) jt = mu * jn;
        apply(p, r, v3_scale(t, -jt));
    }
    return -vn;
}

static v3 sph_c(const bo_pin_t *p, int s)
{
    return v3_madd(p->p, p->a, bo_pin_sph[s][0] - BO_PIN_COM);
}

/* the floor, the side walls, the pit's back and the masking's roof */
static void pin_world(bo_phys_t *ph, int i, float *pen_up)
{
    bo_pin_t *p = &ph->pin[i];
    float pen = 0;
    /* the base's rim: six points round the flat bottom */
    v3 base = v3_madd(p->p, p->a, -BO_PIN_COM);
    v3 e1 = v3_norm(v3_perp(bo_absf(p->a.x) < 0.9f ? v3_make(1, 0, 0) : v3_make(0, 1, 0), p->a));
    v3 e2 = v3_cross(p->a, e1);
    static const float CS[6][2] = { { 1, 0 }, { 0.5f, 0.866f }, { -0.5f, 0.866f }, { -1, 0 }, { -0.5f, -0.866f },
                                    { 0.5f, -0.866f } };
    for (int k = 0; k < 6; k++) {
        v3 c = v3_add(base, v3_add(v3_scale(e1, CS[k][0] * BASE_R), v3_scale(e2, CS[k][1] * BASE_R)));
        float fz = bo_floor_z(c.x, c.y);
        if (c.z < fz) {
            float v = contact_fixed(p, c, v3_make(0, 0, 1), E_FLOOR, MU_PIN);
            if (v > 1.2f) snd(ph, BO_SND_FLOOR, v, i);
            if (fz - c.z > pen) pen = fz - c.z;
        }
    }
    for (int s = 0; s < BO_PIN_NS; s++) {
        v3 c = sph_c(p, s);
        float r = bo_pin_sph[s][1];
        float fz = bo_floor_z(c.x, c.y);
        if (c.z - r < fz) {
            float v = contact_fixed(p, v3_make(c.x, c.y, c.z - r), v3_make(0, 0, 1), E_FLOOR, MU_PIN);
            if (v > 1.2f) snd(ph, BO_SND_FLOOR, v, i);
            if (fz - (c.z - r) > pen) pen = fz - (c.z - r);
        }
        if (c.x + r > BO_KICK_X) {
            float v = contact_fixed(p, v3_make(BO_KICK_X, c.y, c.z), v3_make(-1, 0, 0), E_WALL, 0.2f);
            if (v > 1.0f) snd(ph, BO_SND_WALL, v, i);
            p->p.x -= (c.x + r - BO_KICK_X) * 0.8f;
        }
        if (c.x - r < -BO_KICK_X) {
            float v = contact_fixed(p, v3_make(-BO_KICK_X, c.y, c.z), v3_make(1, 0, 0), E_WALL, 0.2f);
            if (v > 1.0f) snd(ph, BO_SND_WALL, v, i);
            p->p.x += (-BO_KICK_X - (c.x - r)) * 0.8f;
        }
        if (c.y + r > BO_PIT_END) {
            /* the pit's curtain swallows the speed */
            contact_fixed(p, v3_make(c.x, BO_PIT_END, c.z), v3_make(0, -1, 0), 0.05f, 0.5f);
            p->p.y -= (c.y + r - BO_PIT_END) * 0.8f;
        }
        if (c.z + r > 1.4f) {
            contact_fixed(p, v3_make(c.x, c.y, 1.4f), v3_make(0, 0, -1), 0.2f, 0.2f);
        }
    }
    *pen_up = pen;
}

/* two spheres of two pins */
static void pin_pin(bo_phys_t *ph, int i, int j)
{
    bo_pin_t *A = &ph->pin[i], *B = &ph->pin[j];
    for (int s = 0; s < BO_PIN_NS; s++) {
        v3 ca = sph_c(A, s);
        float ra = bo_pin_sph[s][1];
        for (int t = 0; t < BO_PIN_NS; t++) {
            v3 cb = sph_c(B, t);
            float rb = bo_pin_sph[t][1];
            v3 d = v3_sub(ca, cb);
            float dd = v3_dot(d, d), rr = ra + rb;
            if (dd >= rr * rr || dd < 1e-10f) continue;
            float dl = sqrtf(dd);
            v3 n = v3_scale(d, 1.0f / dl);           /* from B to A */
            v3 cp = v3_madd(cb, n, rb);
            v3 r1 = v3_sub(cp, A->p), r2 = v3_sub(cp, B->p);
            v3 va = v3_add(A->v, v3_cross(A->w, r1)), vb = v3_add(B->v, v3_cross(B->w, r2));
            float vn = v3_dot(v3_sub(va, vb), n);
            /* push apart, half each */
            float pen = rr - dl;
            A->p = v3_madd(A->p, n, pen * 0.4f);
            B->p = v3_madd(B->p, n, -pen * 0.4f);
            if (vn >= 0) continue;
            if (A->asleep) wake(A);
            if (B->asleep) wake(B);
            float e = vn < -0.5f ? E_PIN_PIN : 0.0f;
            float k = eff(A, r1, n) + eff(B, r2, n);
            float jn = -(1 + e) * vn / k;
            apply(A, r1, v3_scale(n, jn));
            apply(B, r2, v3_scale(n, -jn));
            va = v3_add(A->v, v3_cross(A->w, r1));
            vb = v3_add(B->v, v3_cross(B->w, r2));
            v3 vt = v3_perp(v3_sub(va, vb), n);
            float lt = v3_len(vt);
            if (lt > 1e-5f) {
                v3 tt = v3_scale(vt, 1.0f / lt);
                float jt = lt / (eff(A, r1, tt) + eff(B, r2, tt));
                if (jt > MU_PP * jn) jt = MU_PP * jn;
                apply(A, r1, v3_scale(tt, -jt));
                apply(B, r2, v3_scale(tt, jt));
            }
            if (-vn > 0.4f) snd(ph, BO_SND_PINPIN, -vn, i);
            A->hit = B->hit = true;
        }
    }
}

/* the ball and a pin: the ball is heavy and stays on the floor */
static void ball_pin(bo_phys_t *ph, int i)
{
    bo_ball_t *b = &ph->ball;
    bo_pin_t *P = &ph->pin[i];
    for (int s = 0; s < BO_PIN_NS; s++) {
        v3 c = sph_c(P, s);
        float r = bo_pin_sph[s][1];
        v3 d = v3_sub(c, b->p);
        float dd = v3_dot(d, d), rr = r + BO_BALL_R;
        if (dd >= rr * rr || dd < 1e-10f) continue;
        float dl = sqrtf(dd);
        v3 n = v3_scale(d, 1.0f / dl);               /* ball to pin */
        v3 cp = v3_madd(b->p, n, BO_BALL_R);
        v3 r1 = v3_sub(cp, P->p);
        v3 vp = v3_add(P->v, v3_cross(P->w, r1));
        float vn = v3_dot(v3_sub(vp, b->v), n);
        P->p = v3_madd(P->p, n, (rr - dl) * 0.8f);
        if (vn >= 0) continue;
        if (P->asleep) wake(P);
        float k = eff(P, r1, n) + 1.0f / BALL_M;
        float jn = -(1 + E_BALL_PIN) * vn / k;
        apply(P, r1, v3_scale(n, jn));
        /* the ball only feels the horizontal part */
        v3 jb = v3_scale(n, -jn / BALL_M);
        b->v.x += jb.x;
        b->v.y += jb.y;
        b->side += jb.x;                             /* the roll goes where the ball goes */
        if (!P->hit) snd(ph, BO_SND_PIN, -vn, -1);
        P->hit = true;
    }
}

/* --------------------------------------------------------------------------
 * The ball on the lane
 * -------------------------------------------------------------------------- */

static void ball_step(bo_phys_t *ph, float dt)
{
    bo_ball_t *b = &ph->ball;
    if (!b->rolling) return;
    b->t += dt;
    if (b->pit) {
        /* down into the pit and against its back */
        b->v.z -= G * dt;
        b->p = v3_madd(b->p, b->v, dt);
        if (b->p.z < PIT_FLOOR + BO_BALL_R) {
            b->p.z = PIT_FLOOR + BO_BALL_R;
            b->v.z = 0;
            b->v.y *= 0.96f;
            b->v.x *= 0.96f;
        }
        if (b->p.y > BO_PIT_END - BO_BALL_R) {
            b->p.y = BO_PIT_END - BO_BALL_R;
            b->v.y = -b->v.y * 0.1f;
        }
        if (bo_absf(b->v.y) < 0.2f && b->p.z <= PIT_FLOOR + BO_BALL_R + 0.01f) b->rolling = false;
    } else if (b->gutter) {
        /* in the channel: no hook, just along */
        float cx = (b->p.x > 0 ? 1.0f : -1.0f) * (BO_LANE_HW + BO_GUTTER_W * 0.5f);
        b->v.x += (cx - b->p.x) * 30.0f * dt - b->v.x * 6.0f * dt;
        float tz = BO_BALL_R - 0.045f;
        b->p.z += (tz - b->p.z) * bo_minf(1.0f, 12.0f * dt);
        b->v.y -= 0.15f * dt;
        b->p.x += b->v.x * dt;
        b->p.y += b->v.y * dt;
    } else {
        /* the hook: friction pulls the sideways speed towards the roll's,
         * and the roll the other way, 5/2 as fast (a solid sphere) */
        float mu = bo_lane_mu(b->p.y);
        float slip = b->side - b->v.x;
        float dv = mu * G * dt;
        if (bo_absf(slip) <= dv * 3.5f) {
            float vx = b->v.x + slip / 3.5f;
            b->v.x = vx;
            b->side = vx;
        } else {
            float s = slip > 0 ? 1.0f : -1.0f;
            b->v.x += s * dv;
            b->side -= s * dv * 2.5f;
        }
        b->v.y -= (0.05f + mu * 0.6f) * dt;
        b->p.x += b->v.x * dt;
        b->p.y += b->v.y * dt;
        if (bo_absf(b->p.x) > BO_LANE_HW && b->p.y < BO_DECK_END) {
            b->gutter = true;
            snd(ph, BO_SND_GUTTER, b->v.y, -1);
        }
    }
    if (!b->pit && b->p.y > BO_DECK_END + 0.05f) {
        b->pit = true;
        snd(ph, BO_SND_PIT, b->v.y, -1);
    }
    if (!ph->hit_x_set && b->p.y >= BO_HEAD_Y) {
        ph->hit_x = b->p.x;
        ph->hit_x_set = true;
    }
    /* turn the picture's ball: rolling forward, and its side roll */
    float r = BO_BALL_R;
    v3 w = v3_make(-b->v.y / r, b->side / r * 0.6f, 0);
    float wl = v3_len(w);
    if (wl > 1e-4f) {
        m3 d = m3_axis(v3_scale(w, 1.0f / wl), wl * dt);
        b->rot = m3_mul(&d, &b->rot);
    }
}

/* --------------------------------------------------------------------------
 * The step
 * -------------------------------------------------------------------------- */

void bo_phys_step(bo_phys_t *ph, float dt)
{
    bo_ball_t *b = &ph->ball;
    ball_step(ph, dt);
    if (b->rolling && ph->t_deck < 0 && b->p.y > BO_DECK_START - 0.3f) ph->t_deck = 0;
    if (ph->t_deck >= 0) ph->t_deck += dt;

    bool any = false;
    for (int i = 0; i < 10; i++) {
        bo_pin_t *p = &ph->pin[i];
        if (ph->snd_cool[i] > 0) ph->snd_cool[i] -= dt;
        if (p->gone) continue;
        if (!p->asleep) {
            p->v.z -= G * dt;
            any = true;
        }
    }
    /* the ball against the pins near it */
    if (b->rolling && !b->pit && !b->gutter && b->p.y > BO_HEAD_Y - 0.6f) {
        for (int i = 0; i < 10; i++) {
            bo_pin_t *p = &ph->pin[i];
            if (p->gone) continue;
            float dx = p->p.x - b->p.x, dy = p->p.y - b->p.y;
            if (dx * dx + dy * dy < 0.36f * 0.36f) ball_pin(ph, i);
        }
    }
    if (any || (b->rolling && b->p.y > BO_HEAD_Y - 0.6f)) {
        for (int it = 0; it < 2; it++) {
            for (int i = 0; i < 10; i++) {
                bo_pin_t *A = &ph->pin[i];
                if (A->gone) continue;
                for (int j = i + 1; j < 10; j++) {
                    bo_pin_t *B = &ph->pin[j];
                    if (B->gone || (A->asleep && B->asleep)) continue;
                    v3 d = v3_sub(A->p, B->p);
                    if (v3_dot(d, d) < 0.44f * 0.44f) pin_pin(ph, i, j);
                }
            }
            for (int i = 0; i < 10; i++) {
                bo_pin_t *p = &ph->pin[i];
                if (p->gone || p->asleep) continue;
                float pen;
                pin_world(ph, i, &pen);
                if (it == 1 && pen > 0) p->p.z += pen * 0.8f;
            }
        }
    }
    for (int i = 0; i < 10; i++) {
        bo_pin_t *p = &ph->pin[i];
        if (p->gone || p->asleep) continue;
        p->p = v3_madd(p->p, p->v, dt);
        p->a = v3_norm(v3_madd(p->a, v3_cross(p->w, p->a), dt));
        p->w = v3_scale(p->w, 1.0f - 0.4f * dt);
        /* in the pit for good */
        if (p->p.z < PIT_FLOOR + 0.15f || p->p.y > BO_PIT_END + 0.2f) {
            p->gone = true;
            continue;
        }
        /* rest: slow for a while sends it to sleep (upright ones stand) */
        float sp = v3_len(p->v) + v3_len(p->w) * 0.1f;
        if (sp < 0.06f) p->still += dt;
        else p->still = 0;
        if (p->still > 0.4f) {
            p->asleep = true;
            p->v = p->w = v3_make(0, 0, 0);
            if (p->a.z > 0.995f) {
                p->a = v3_make(0, 0, 1);
                p->p.z = BO_PIN_COM + bo_floor_z(p->p.x, p->p.y);
            }
        }
    }
    (void)frand;
}

bool bo_phys_done(const bo_phys_t *ph)
{
    const bo_ball_t *b = &ph->ball;
    if (b->rolling && !b->pit) return false;
    if (b->rolling && b->t < 0) return false;
    if (ph->t_deck < 0) return !b->rolling;
    if (ph->t_deck > 5.5f) return true;
    if (ph->t_deck < 1.2f) return false;
    for (int i = 0; i < 10; i++) {
        const bo_pin_t *p = &ph->pin[i];
        if (!p->gone && !p->asleep) return false;
    }
    return true;
}

static bool pin_down(const bo_pin_t *p)
{
    if (p->gone) return true;
    if (p->a.z < 0.86f) return true;            /* tilted past 30 degrees */
    float bx = p->p.x - p->a.x * BO_PIN_COM, by = p->p.y - p->a.y * BO_PIN_COM;
    if (bo_absf(bx) > BO_LANE_HW || by > BO_DECK_END) return true;
    return false;
}

uint16_t bo_phys_down_mask(const bo_phys_t *ph, uint16_t standing)
{
    uint16_t m = 0;
    for (int i = 0; i < 10; i++)
        if ((standing & SP(i)) && pin_down(&ph->pin[i])) m |= (uint16_t)SP(i);
    return m;
}

int bo_phys_count_down(const bo_phys_t *ph, uint16_t standing)
{
    uint16_t m = bo_phys_down_mask(ph, standing);
    int n = 0;
    for (int i = 0; i < 10; i++) n += (m >> i) & 1;
    return n;
}

float bo_phys_predict(float x, float angle, float speed, float side)
{
    /* only the ball: a lane of its own on the heap, the caller's stack is small */
    bo_phys_t *t = (bo_phys_t *)calloc(1, sizeof(bo_phys_t));
    if (!t) return x;
    t->ball.rot = m3_id();
    t->rng = 1;
    for (int i = 0; i < 10; i++) t->pin[i].gone = true;
    bo_phys_launch(t, x, angle, speed, side);
    for (int i = 0; i < 6000 && t->ball.p.y < BO_HEAD_Y && t->ball.rolling; i++) ball_step(t, 0.002f);
    float r = t->ball.gutter ? (t->ball.p.x > 0 ? 1.0f : -1.0f) : t->ball.p.x;
    free(t);
    return r;
}

float bo_phys_aim(float x, float target_x, float speed, float side)
{
    float lo = -6.0f * BO_DEG, hi = 6.0f * BO_DEG;
    for (int k = 0; k < 22; k++) {
        float m = (lo + hi) * 0.5f;
        if (bo_phys_predict(x, m, speed, side) < target_x) lo = m;
        else hi = m;
    }
    return (lo + hi) * 0.5f;
}
