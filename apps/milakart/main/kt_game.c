/*
 * MILA KART - the race (see kt_game.h)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
#include "kt_game.h"
#include "kt_tex.h"
#include "kt_theme.h"
#include "kt_world.h"

#include <math.h>
#include <string.h>

#define VMAX     27.5f          /* metres a second on the road */
#define VWATER   8.0f
#define VBOOST   37.0f
#define RADIUS   0.78f          /* a kart to the others */
#define YARN_R   0.42f

static float rnd(kg_t *g)
{
    g->seed = g->seed * 1664525u + 1013904223u;
    return (float)(g->seed >> 16) * (1.0f / 65536.0f);
}

/* --------------------------------------------------------------------------
 * Dust, smoke, splashes
 * -------------------------------------------------------------------------- */
static kg_bit_t *bit(kg_t *g, float x, float y, float z, float vx, float vy, float vz, float life, float r, uint32_t rgb, int alpha)
{
    int i = g->nbit;
    if (i >= KG_BITS) {
        /* the oldest place is used again */
        i = 0;
        for (int k = 1; k < KG_BITS; k++)
            if (g->bit[k].life - g->bit[k].t < g->bit[i].life - g->bit[i].t) i = k;
    } else {
        g->nbit++;
    }
    kg_bit_t *b = &g->bit[i];
    *b = (kg_bit_t){ .p = { x, y, z }, .v = { vx, vy, vz }, .life = life, .r = r, .grow = 1.2f, .col = ktr_565(rgb), .alpha = (uint8_t)alpha, .soft = 1 };
    return b;
}

static void bits_step(kg_t *g)
{
    for (int i = 0; i < g->nbit;) {
        kg_bit_t *b = &g->bit[i];
        b->t += KG_DT;
        if (b->t >= b->life) {
            *b = g->bit[--g->nbit];
            continue;
        }
        if (b->fall) b->v[2] -= 12.0f * KG_DT;
        for (int k = 0; k < 3; k++) b->p[k] += b->v[k] * KG_DT;
        b->r += b->grow * KG_DT;
        i++;
    }
}

/* --------------------------------------------------------------------------
 * The ground under a kart
 * -------------------------------------------------------------------------- */
typedef struct {
    float z;
    bool  road, sand, bridge;
} under_t;

static void under(const kg_kart_t *k, under_t *u)
{
    const kt_on_t *o = &k->on;
    float g = kt_ground(k->x, k->y), l = o->lat < 0 ? -o->lat : o->lat;
    u->road = u->bridge = false;
    u->z = g;
    if (!(o->flags & TF_GAP)) {
        bool br = (o->flags & TF_BRIDGE) != 0;
        if (l < o->hw + (br ? 0.5f : 0.0f)) {
            if (!br || k->z > o->z - 1.4f) {
                u->z = o->z + (br ? 0 : 0.05f * (1 - l / o->hw));
                u->road = true;
                u->bridge = br;
            }
        } else if (!br && l < o->hw + 4.2f) {
            /* the slope from the road's edge down to the ground, as it is drawn */
            float e = (o->flags & TF_KERB) ? 1.0f : 0.0f;
            float z = l < o->hw + e ? o->z + 0.08f : o->z + 0.08f * e - 1.25f * (l - o->hw - e) / (4.2f - e);
            if (z > g) u->z = z;
            if (l < o->hw + e) u->road = true;
        }
    }
    u->sand = !u->road;
}

int kg_heat(const kg_kart_t *k)
{
    return k->heat > 2.3f ? KG_WHITE : k->heat > 1.35f ? KG_HOT : k->heat > 0.55f ? KG_WARM : KG_COLD;
}

static void put_back(kg_kart_t *k)
{
    kt_on_t o;
    float s = k->best_s;
    kt_track_at(s, 0, &o, &k->x, &k->y);
    k->on = o;
    k->z = o.z + 0.6f;
    k->yaw = atan2f(o.ty, o.tx);
    k->vx = k->vy = k->vz = k->v = 0;
    k->spin = k->tangle = k->box = k->sunk = k->heat = k->boost = 0;
    k->slide = 0;
    k->ghost = 1.6f;
    k->nx = k->ny = 0;
    k->nz = 1;
    k->mark_d = 0;
}

/* --------------------------------------------------------------------------
 * A kart's step
 * -------------------------------------------------------------------------- */
static void mark(kg_kart_t *k, bool on)
{
    float c = ktr_cos(k->yaw + k->slip), s = ktr_sin(k->yaw + k->slip);
    const kc_model_t *m = &kc_model[k->who];
    int i = k->nmark++ % KG_TRAIL;
    for (int w = 0; w < 2; w++) {
        float a = m->wx[1], b = w ? m->wy[1] : -m->wy[1];
        kg_mark_t *q = &k->mark[w][i];
        q->x = k->x + a * c - b * s;
        q->y = k->y + a * s + b * c;
        q->z = k->z + 0.05f;
        q->heat = on ? 0.4f + (float)kg_heat(k) : -1;
    }
}

/* how the ground leans, for the body and for the slope's pull */
static void leans(kg_kart_t *k, const under_t *u)
{
    float n[3];
    if (u->road) {
        n[0] = -k->on.slope * k->on.tx;
        n[1] = -k->on.slope * k->on.ty;
        n[2] = 1;
    } else {
        kt_ground_n(k->x, k->y, n);
    }
    float r = k->air ? 0.02f : 0.18f;
    k->nx += (n[0] - k->nx) * r;
    k->ny += (n[1] - k->ny) * r;
    k->nz += (n[2] - k->nz) * r;
}

/* the body on its wheels, the marks and the dust; vf along its nose */
static void looks(kg_t *g, kg_kart_t *k, float vf, float brake)
{
    const float c = ktr_cos(k->yaw), s = ktr_sin(k->yaw);
    float want = k->slide ? (float)k->slide * (0.34f + 0.12f * k->steer * (float)k->slide) : 0;
    k->slip += (want - k->slip) * 0.14f;
    k->squash -= k->squash * 7 * KG_DT;
    k->roll += ((k->slide ? (float)k->slide * 0.09f : k->steer * 0.05f * kt_clamp(vf / 20, 0, 1)) - k->roll) * 0.12f;
    k->pitch += (kt_clamp((k->air ? -k->vz * 0.018f : 0) + (k->boost > 0 ? 0.06f : 0) - brake * 0.04f, -0.25f, 0.25f) - k->pitch) * 0.12f;
    k->wheel += vf * KG_DT;
    if (k->wheel > 6283.1853f) k->wheel -= 6283.1853f;
    if (k->spin > 0) k->spin = k->spin > KG_DT * 9 ? k->spin - KG_DT * 9 : 0;
    if (k->ghost > 0) k->ghost -= KG_DT;
    if (k->box > 0) k->box -= KG_DT;
    k->saved += KG_DT;

    /* the marks: glowing by how hot the tyre is */
    bool burn = k->slide && !k->air;
    k->mark_d += (vf < 0 ? -vf : vf) * KG_DT;
    if (k->mark_d > 0.55f) {
        k->mark_d = 0;
        int last = (k->nmark + KG_TRAIL - 1) % KG_TRAIL;
        if (burn || (k->nmark && k->mark[0][last].heat >= 0)) mark(k, burn);
        else if (k->nmark) mark(k, false);
    }
    /* dust behind */
    float sp = vf < 0 ? -vf : vf;
    if (!k->air && sp > 5 && rnd(g) < (k->wet ? 0.8f : k->sand ? 0.5f : k->slide ? 0.45f : 0.0f)) {
        float b = rnd(g) < 0.5f ? -0.62f : 0.62f, bx = k->x - c * 0.8f - s * b, by = k->y - s * 0.8f + c * b;
        if (k->wet) {
            kg_bit_t *q = bit(g, bx, by, 0.1f, k->vx * 0.3f + (rnd(g) - 0.5f) * 3, k->vy * 0.3f + (rnd(g) - 0.5f) * 3, 2.5f + rnd(g) * 2, 0.5f, 0.10f, kt_th->splash, 24);
            q->fall = 1;
        } else if (k->sand) {
            bit(g, bx, by, k->z + 0.12f, k->vx * 0.25f, k->vy * 0.25f, 0.9f + rnd(g), 0.6f, 0.20f, kt_th->dust, 13);
        } else {
            static const uint32_t HC[4] = { 0xE6E4EA, 0xFFC27A, 0xFF7A3C, 0xBFF4FF };
            bit(g, bx, by, k->z + 0.10f, k->vx * 0.35f, k->vy * 0.35f, 0.7f, 0.45f, 0.15f, HC[kg_heat(k)], kg_heat(k) ? 16 : 11);
        }
    }
    if (k->boost > 0 && rnd(g) < 0.75f) {
        const kc_model_t *m = &kc_model[k->who];
        const float *p = m->pipe[rnd(g) < 0.5f ? 0 : 1];
        kg_bit_t *q = bit(g, k->x + p[0] * c - p[1] * s, k->y + p[0] * s + p[1] * c, k->z + p[2], k->vx * 0.72f, k->vy * 0.72f, 0.5f, 0.22f, 0.13f, rnd(g) < 0.5f ? 0xFFE27A : 0xFF8A3C, 26);
        q->grow = -0.3f;
    }
}

/* a kart of the other watch: it goes on as it went when last heard of, and
 * what it really did is caught up with little by little */
static void net_step(kg_t *g, kg_kart_t *k)
{
    kg_net_t *n = &k->to;
    k->net_t += KG_DT;
    if (k->net_t < 1.0f && g->state != KG_COUNT) {
        n->x += n->vx * KG_DT;
        n->y += n->vy * KG_DT;
        n->dist += (n->vx * k->on.tx + n->vy * k->on.ty) * KG_DT;
        k->x += n->vx * KG_DT;
        k->y += n->vy * KG_DT;
    }
    float dx = n->x - k->x, dy = n->y - k->y;
    bool far = dx * dx + dy * dy > 64;
    float q = far ? 1.0f : 0.14f;
    k->x += dx * q;
    k->y += dy * q;
    k->z += (n->z - k->z) * (far ? 1.0f : 0.22f);
    k->yaw = kt_ang(k->yaw + kt_ang(n->yaw - k->yaw) * (far ? 1.0f : 0.18f));
    k->vx = n->vx;
    k->vy = n->vy;
    k->v = n->vx * ktr_cos(k->yaw) + n->vy * ktr_sin(k->yaw);
    k->steer += (n->steer - k->steer) * 0.2f;
    k->dist = n->dist;
    kt_track_find(k->x, k->y, k->on.seg, far ? kt_trk.n / 2 : 9, &k->on);
    if (k->slide) k->heat += KG_DT;
    if (k->boost > 0) k->boost -= KG_DT;
    if (k->tangle > 0) k->tangle -= KG_DT;
    under_t u;
    under(k, &u);
    k->sand = u.sand && !k->air;
    k->wet = u.z < -0.15f && k->z < 0.1f;
    leans(k, &u);
    looks(g, k, k->v, 0);
}

static void kart_step(kg_t *g, kg_kart_t *k, const kg_input_t *in)
{
    float c = ktr_cos(k->yaw), s = ktr_sin(k->yaw);
    float vf = k->vx * c + k->vy * s, vl = -k->vx * s + k->vy * c;
    float gas = in->gas, brake = in->brake, st = kt_clamp(in->steer, -1, 1);
    under_t u;
    under(k, &u);
    bool held = k->tangle > 0;
    if (held) {
        k->tangle -= KG_DT;
        gas *= k->why == KI_HAIR ? 0.5f : 0.25f;
        st *= 0.3f;
        k->slide = 0;
        k->heat = 0;
    }
    k->steer += (st - k->steer) * (st * k->steer < 0 ? 0.24f : 0.16f);

    /* the slide: it begins with a little hop, turning, and holds while the
     * button does; the tyres heat, and letting go gives back what they got */
    if (!k->slide && in->slide && !k->air && !held && vf > 11 && (st > 0.30f || st < -0.30f)) {
        k->slide = st > 0 ? 1 : -1;
        k->heat = 0;
        k->vz = 2.4f;
        k->ev |= KG_EV_HOP;
        k->z += 0.02f;
        k->air = true;
    }
    if (k->slide && (!in->slide || vf < 8.5f)) {
        int h = kg_heat(k);
        static const float PUSH[4] = { 0, 0.55f, 1.05f, 1.75f };
        if (!in->slide && h) {
            if (PUSH[h] > k->boost) k->boost = PUSH[h];
            k->ev |= KG_EV_BOOST;
        }
        k->slide = 0;
        k->heat = 0;
    }

    const kc_ride_t *ride = &kc_ride[k->who];
    float top = VMAX * k->skill * ride->top, acc = 13.5f * ride->acc, grip = 9.0f;
    k->sand = u.sand && !k->air;
    k->wet = u.z < -0.15f && k->z < 0.1f;
    if (k->boost > 0) {
        k->boost -= KG_DT;
        top = VBOOST * k->skill;
        acc = 34;
        gas = 1;
    } else if (k->wet) {
        top = VWATER;
    } else if (k->sand) {
        top = kt_th->slow * ride->grass;
    }
    if (k->air) {
        /* in the air it only keeps going, and turns a little */
        k->yaw += k->steer * 0.7f * KG_DT;
        k->air_t += KG_DT;
        grip = 0.4f;
    } else {
        k->air_t = 0;
        if (gas > 0) {
            float a = acc * gas * (1.0f - vf / top);
            if (a < -11) a = -11;
            vf += a * KG_DT;
        } else {
            vf -= vf * 0.55f * KG_DT;
        }
        if (vf > top) vf -= (vf - top) * 1.6f * KG_DT;
        if (brake > 0) vf -= (vf > 0 ? 25.0f : 9.0f) * brake * KG_DT * (vf < -6 ? 0 : 1);
        float sp = vf < 0 ? -vf : vf, rate = kt_clamp(sp / 7.0f, 0, 1) * (1.55f - 0.016f * sp) * ride->turn;
        if (vf < 0) rate = -rate;
        if (k->slide) {
            /* the wheel opens and closes the slide, it does not undo it */
            float w = 0.62f + 0.48f * k->steer * (float)k->slide;
            k->yaw += (float)k->slide * w * 1.50f * ride->turn * KG_DT;
            grip = 3.4f;
            int was = kg_heat(k);
            k->heat += KG_DT * (0.72f + 0.5f * kt_clamp(k->steer * (float)k->slide, 0, 1));
            if (kg_heat(k) > was) k->ev |= KG_EV_HOTTER;
        } else {
            k->yaw += k->steer * rate * KG_DT;
            /* a hard turn costs */
            vf -= vf * 0.10f * (k->steer < 0 ? -k->steer : k->steer) * KG_DT;
        }
        if (k->sand) grip *= 0.65f;
    }
    /* sideways it is lost little by little; a slide gives most of it back ahead */
    float keep = 1.0f - grip * KG_DT, lost = vl * (1 - keep);
    if (keep < 0) keep = 0;
    vl *= keep;
    if (vf > 4 && !k->air) vf += (lost < 0 ? -lost : lost) * (k->slide ? 0.52f : 0.22f) * ((vl < 0 ? -vl : vl) / (vf + 1));
    c = ktr_cos(k->yaw);
    s = ktr_sin(k->yaw);
    k->vx = vf * c - vl * s;
    k->vy = vf * s + vl * c;
    if (!k->air) {
        /* the slope pulls */
        k->vx += k->nx * 13.0f * KG_DT;
        k->vy += k->ny * 13.0f * KG_DT;
    }
    k->x += k->vx * KG_DT;
    k->y += k->vy * KG_DT;
    k->v = vf;

    /* where on the circuit: near where it was */
    kt_on_t was = k->on;
    kt_track_find(k->x, k->y, was.seg, 9, &k->on);
    float la = k->on.lat < 0 ? -k->on.lat : k->on.lat;
    if (la > k->on.hw + 6 && was.s > kt_cut_a0 && was.s < kt_cut_b0 + 200) {
        /* over the sand: the other end of the cut may be nearer already */
        kt_on_t o;
        kt_track_find(k->x, k->y, kt_seg_wrap((int)((kt_cut_b0 + kt_trk.len + kt_cut_b1) * 0.5f / kt_trk.step)), 50, &o);
        float lb = o.lat < 0 ? -o.lat : o.lat;
        if (lb < la - 1 && kt_s_diff(o.s, was.s) > 0) k->on = o;
    }
    float ds = kt_s_diff(k->on.s, was.s);
    if (ds < 260 && ds > -40) k->dist += ds;

    /* the rails of the bridges and the walls of the tunnel */
    float wall = 0;
    if ((k->on.flags & TF_BRIDGE) && !(k->on.flags & TF_RAMP) && k->z > k->on.z - 1.2f) wall = k->on.hw - 0.45f;
    else if (k->on.flags & TF_TUNNEL) wall = k->on.hw + 0.7f;
    if (wall > 0 && la > wall && la < wall + 3) {
        float side = k->on.lat < 0 ? -1.0f : 1.0f, over = la - wall;
        float nx = -k->on.ty * side, ny = k->on.tx * side;
        k->x -= nx * over;
        k->y -= ny * over;
        float into = k->vx * nx + k->vy * ny;
        if (into > 0) {
            k->vx -= nx * into * 1.35f;
            k->vy -= ny * into * 1.35f;
            if (into > 3) {
                k->ev |= KG_EV_BUMP;
                k->vx *= 0.94f;
                k->vy *= 0.94f;
                for (int i = 0; i < 3; i++) {
                    kg_bit_t *b = bit(g, k->x + nx * 0.7f, k->y + ny * 0.7f, k->z + 0.3f, k->vx * 0.6f + (rnd(g) - 0.5f) * 5, k->vy * 0.6f + (rnd(g) - 0.5f) * 5, 1 + rnd(g) * 3, 0.35f, 0.05f, 0xFFE08A, 30);
                    b->grow = 0;
                    b->fall = 1;
                    b->soft = 0;
                }
            }
        }
        k->on.lat = side * wall;
    }

    /* the ground's height, and leaving it */
    under(k, &u);
    float step = u.z - k->z;
    if (k->air || step < -0.22f) {
        if (!k->air) k->air = true;
        k->vz -= kt_th->gravity * KG_DT;
        k->z += k->vz * KG_DT;
        if (k->z <= u.z) {
            float hit = -k->vz;
            k->z = u.z;
            k->air = false;
            k->vz = 0;
            if (hit > 3) {
                k->squash = kt_clamp(hit * 0.032f, 0, 0.30f);
                k->ev |= KG_EV_LAND;
                for (int i = 0; i < 6; i++)
                    bit(g, k->x + (rnd(g) - 0.5f) * 1.6f, k->y + (rnd(g) - 0.5f) * 1.6f, k->z + 0.15f, k->vx * 0.4f + (rnd(g) - 0.5f) * 4, k->vy * 0.4f + (rnd(g) - 0.5f) * 4, 0.8f, 0.5f, 0.22f, u.sand ? kt_th->dust : 0xD8D6DE, 14);
            }
        }
    } else {
        k->vz = kt_clamp(step / KG_DT, -12, 12);
        k->z = u.z;
    }
    leans(k, &u);

    /* deep water, or lost */
    if (k->wet && u.z < -0.9f) {
        if (k->sunk == 0) {
            k->ev |= KG_EV_SPLASH;
            for (int i = 0; i < 22; i++) {
                float a = rnd(g) * 6.283f, q = 1.5f + rnd(g) * 3.5f;
                kg_bit_t *b = bit(g, k->x, k->y, 0.1f, ktr_cos(a) * q, ktr_sin(a) * q, 3 + rnd(g) * 5, 0.9f, 0.16f, kt_th->splash, 26);
                b->fall = 1;
                b->grow = 0.3f;
            }
        }
        k->sunk += KG_DT;
    } else if (k->sunk > 0) {
        k->sunk -= KG_DT * 0.5f;
        if (k->sunk < 0) k->sunk = 0;
    }
    if (k->sunk > 0.75f || k->z < -6 || la > 75) put_back(k);
    if (u.road && !k->air && !(k->on.flags & (TF_GAP | TF_RAMP)) && la < k->on.hw - 1) k->best_s = k->on.s;
    /* the jump is taken again from before its strip */
    if (k->best_s > kt_jump_at - 58 && k->best_s < kt_jump_at + 4) k->best_s = kt_jump_at - 58;

    looks(g, k, vf, brake);
}

/* --------------------------------------------------------------------------
 * The board's drivers
 * -------------------------------------------------------------------------- */
static void drive(kg_t *g, kg_kart_t *k, kg_input_t *in)
{
    memset(in, 0, sizeof *in);
    float v = k->v < 0 ? 0 : k->v;
    const kt_tp_t *P = kt_trk.p;
    /* where it wants to be across the road: the good line, moved to pass who is ahead */
    k->think -= KG_DT;
    if (k->think <= 0) {
        k->think = 0.35f + rnd(g) * 0.3f;
        k->lat = (float)((k->who * 5) % 7 - 3) * 0.55f;
        for (int i = 0; i < g->karts; i++) {
            const kg_kart_t *o = &g->k[i];
            float d = o->dist - k->dist;
            if (o == k || d < 0.5f || d > 11 || o->v > v + 1.5f) continue;
            float e = o->on.lat - k->on.lat;
            if (e < 2.0f && e > -2.0f) k->lat = (e > 0 ? -2.8f : 2.8f) + o->on.lat - P[k->on.seg].line * 0.7f;
        }
        /* what lies on the road, for who looks */
        if (g->diff != KD_EASY)
            for (int i = 0; i < KG_HAIRS; i++) {
                const kg_hair_t *h = &g->hair[i];
                if (!h->on) continue;
                float d = kt_s_diff(h->s, k->on.s), e = h->lat - k->on.lat;
                if (d > 3 && d < 30 && e < 1.8f && e > -1.8f && rnd(g) < (g->diff == KD_HARD ? 0.9f : 0.6f)) k->lat = h->lat + (h->lat > 0 ? -2.8f : 2.8f) - P[k->on.seg].line * 0.7f;
            }
        /* a capsule ahead is worth it with nothing in hand */
        if (!k->item)
            for (int i = 0; i < kt_ncapsules; i++) {
                float d = kt_s_diff(kt_capsules[i].s, k->on.s);
                if (d > 4 && d < 34 && g->cap_t[i] <= 0 && ((i + k->who) & 1)) k->lat = kt_capsules[i].lat - P[k->on.seg].line * 0.7f;
            }
    }
    float look = 5.5f + 0.46f * v;
    int a = kt_seg_wrap(k->on.seg + (int)(look / kt_trk.step));
    const kt_tp_t *t = &P[a];
    float lat = kt_clamp(t->line * 0.7f + k->lat, -t->hw + 1.6f, t->hw - 1.6f);
    if (t->flags & (TF_RAMP | TF_GAP)) lat *= 0.4f;
    float tx = t->x - t->ty * lat, ty = t->y + t->tx * lat;
    float e = kt_ang(atan2f(ty - k->y, tx - k->x) - k->yaw);
    in->steer = kt_clamp(e * 2.6f, -1, 1);
    /* the bends to come say how fast */
    float lim = 99, c_at = 0;
    for (int i = 0; i < 16; i++) {
        const kt_tp_t *p = &P[kt_seg_wrap(k->on.seg + i)];
        float can = p->vmax + (float)i * 0.75f;
        if (can < lim) lim = can;
        if (i < 6 && fabsf(p->curve) > fabsf(c_at)) c_at = p->curve;
    }
    in->gas = v < lim ? 1 : 0.2f;
    if (v > lim + 3) in->brake = 0.6f;
    if (e > 0.9f || e < -0.9f) in->gas = 0.45f;
    /* a slide where the bend is long enough */
    /* how much road is left at each side of it, with a kart's half: a slide
     * turns more than a wide bend does, and is let go before the grass */
    float room = k->on.hw - fabsf(k->on.lat);
    if (k->slide) in->slide = c_at * (float)k->slide > 0.0075f && room > 1.5f && k->heat < 1.5f + 1.1f * (k->skill - 0.93f) * 10;
    else in->slide = fabsf(c_at) > 0.0165f && v > 17 && e * c_at > 0 && fabsf(e) > 0.10f && room > 3.0f;
    if (in->slide && !k->slide) in->steer = c_at > 0 ? 0.6f : -0.6f;
    /* what is in hand, each thing in its moment */
    if (!k->item || k->item_t < KG_DRAW + 0.4f) return;
    float wait = k->item_t - KG_DRAW, own = 1.0f + 1.6f * (float)((k->who * 3) % 4);
    if (g->diff == KD_EASY) own += 2;
    float near = 1e9f;          /* who comes behind */
    for (int i = 0; i < g->karts; i++) {
        float d = k->dist - g->k[i].dist;
        if (&g->k[i] != k && d > 0 && d < near) near = d;
    }
    bool straight = fabsf(c_at) < 0.006f && e < 0.15f && e > -0.15f && !(P[k->on.seg].flags & (TF_RAMP | TF_GAP));
    switch (k->item) {
    case KI_YARN:
        if (wait > own && k->place > 1) in->item = true;
        else if (wait > 9) in->item = in->back = true;
        break;
    case KI_TUNA: in->item = (wait > own * 0.5f && straight && !k->slide && k->boost <= 0) || wait > 12; break;
    case KI_HAIR: in->item = (wait > 0.5f && near > 3 && near < 16 && !k->air) || wait > 9; break;
    default: in->item = (wait > own * 0.5f && near < 28) || wait > 8; break;
    }
}

/* --------------------------------------------------------------------------
 * The capsules and what comes in them
 * -------------------------------------------------------------------------- */
static void capsule_at(int i, float p[3])
{
    kt_on_t o;
    kt_track_at(kt_capsules[i].s, kt_capsules[i].lat, &o, &p[0], &p[1]);
    p[2] = o.z + 0.95f;
}

/* for the other watch: it throws the same */
static void cast(kg_t *g, int kind, int from, int to, float s, float lat, float v)
{
    if (g->link == KG_ALONE || g->ncast >= KG_CASTS) return;
    g->cast[g->ncast++] = (kg_cast_t){ (uint8_t)kind, (uint8_t)from, (int8_t)to, s, lat, v };
}

static kg_yarn_t *new_yarn(kg_t *g, int who, float s, float lat, float v)
{
    const kg_kart_t *k = &g->k[who];
    for (int i = 0; i < KG_YARNS; i++) {
        kg_yarn_t *y = &g->yarn[i];
        if (y->on) continue;
        memset(y, 0, sizeof *y);
        y->on = true;
        y->from = who;
        y->to = -1;
        y->s = s;
        y->lat = lat;
        y->v = v;
        y->x = k->x;
        y->y = k->y;
        y->z = k->z + 0.6f;
        return y;
    }
    return NULL;
}

static void throw_yarn(kg_t *g, int who, bool back)
{
    kg_kart_t *k = &g->k[who];
    kg_yarn_t *y = new_yarn(g, who, k->on.s + (back ? -2.4f : 2.4f), k->on.lat, back ? -7 : (k->v > 0 ? k->v : 0) + 13);
    if (y) {
        if (!back) {
            float best = 120;
            for (int j = 0; j < g->karts; j++) {
                float d = g->k[j].dist - k->dist;
                if (j != who && d > 0 && d < best && !g->k[j].done) {
                    best = d;
                    y->to = j;
                }
            }
        }
        k->item = KI_NONE;
        k->item_t = 0;
        k->ev |= KG_EV_THROW;
        cast(g, KI_YARN, who, y->to, y->s, y->lat, y->v);
    }
}

static void burst(kg_t *g, const float p[3], float vx, float vy, int n, float speed, uint32_t c0, uint32_t c1)
{
    for (int j = 0; j < n; j++) {
        float a = rnd(g) * 6.283f;
        kg_bit_t *b = bit(g, p[0], p[1], p[2], vx + ktr_cos(a) * speed, vy + ktr_sin(a) * speed, 2 + rnd(g) * 4, 0.7f, 0.09f, j & 1 ? c0 : c1, 30);
        b->fall = 1;
        b->grow = 0;
        b->soft = 0;
    }
}

/* what a ball of yarn or of hair does to whom it finds */
static void struck(kg_t *g, kg_kart_t *k, int why)
{
    if (k->net) return;         /* its own watch says so */
    float p[3] = { k->x, k->y, k->z + 0.6f };
    if (k->box > 0) {
        /* the box takes it, and that is the end of the box */
        k->box = 0;
        k->saved = 0;
        k->ev |= KG_EV_SAVED;
        burst(g, p, k->vx, k->vy, 22, 4.5f, 0xC89A62, 0xE6C48E);
        return;
    }
    k->why = why;
    k->tangle = why == KI_HAIR ? 1.0f : 1.5f;
    k->spin = 6.2831853f * (why == KI_HAIR ? 1 : 2);
    k->boost = 0;
    float keep = why == KI_HAIR ? 0.5f : 0.35f;
    k->vx *= keep;
    k->vy *= keep;
    k->ev |= KG_EV_HIT;
    if (why == KI_HAIR) burst(g, p, k->vx, k->vy, 16, 3.4f, 0x4A4550, 0x6E6876);
    else burst(g, p, k->vx, k->vy, 16, 3.4f, 0xFF5E9C, 0xFFB6D2);
}

static kg_hair_t *new_hair(kg_t *g, int who)
{
    int at = 0;
    for (int i = 0; i < KG_HAIRS; i++) {
        if (!g->hair[i].on) {
            at = i;
            break;
        }
        if (g->hair[i].t > g->hair[at].t) at = i;       /* the oldest goes */
    }
    kg_hair_t *h = &g->hair[at];
    memset(h, 0, sizeof *h);
    h->on = true;
    h->from = who;
    h->vz = 2;
    return h;
}

static void drop_hair(kg_t *g, int who)
{
    kg_kart_t *k = &g->k[who];
    kg_hair_t *h = new_hair(g, who);
    h->x = k->x - ktr_cos(k->yaw) * 1.7f;
    h->y = k->y - ktr_sin(k->yaw) * 1.7f;
    h->z = k->z + 0.7f;
    h->s = k->on.s - 1.7f;
    h->lat = k->on.lat;
    k->item = KI_NONE;
    k->ev |= KG_EV_THROW;
    cast(g, KI_HAIR, who, -1, h->s, h->lat, 0);
}

static void hair_step(kg_t *g, kg_hair_t *h)
{
    h->t += KG_DT;
    /* it falls to where the road is, or the ground: the one it was dropped over */
    kt_on_t o;
    float x, y, z = kt_ground(h->x, h->y);
    kt_track_at(h->s, h->lat, &o, &x, &y);
    if (fabsf(h->lat) < o.hw + 0.5f && !(o.flags & TF_GAP) && (!(o.flags & TF_BRIDGE) || h->z > o.z - 1)) z = o.z;
    h->vz -= kt_th->gravity * KG_DT;
    h->z += h->vz * KG_DT;
    if (h->z < z + 0.40f) {
        h->z = z + 0.40f;
        h->vz = h->vz < -3 ? -h->vz * 0.35f : 0;
    }
    if (h->t > 40 || h->z < -1) {
        h->on = false;
        return;
    }
    for (int i = 0; i < g->karts; i++) {
        kg_kart_t *k = &g->k[i];
        if ((i == h->from && h->t < 1.2f) || k->ghost > 0 || k->tangle > 0) continue;
        float ex = k->x - h->x, ey = k->y - h->y, ez = k->z + 0.4f - h->z;
        if (ex * ex + ey * ey > 1.15f * 1.15f || ez > 1.2f || ez < -1.2f) continue;
        struck(g, k, KI_HAIR);
        h->on = false;
        return;
    }
}

static void use(kg_t *g, int who, bool back)
{
    kg_kart_t *k = &g->k[who];
    switch (k->item) {
    case KI_YARN: throw_yarn(g, who, back); break;
    case KI_HAIR: drop_hair(g, who); break;
    case KI_TUNA:
        k->boost = 1.7f;
        k->item = KI_NONE;
        k->ev |= KG_EV_BOOST;
        break;
    case KI_BOX:
        k->box = 8;
        k->item = KI_NONE;
        k->ev |= KG_EV_BOX;
        break;
    default: break;
    }
}

/* what a capsule had: who is behind gets what brings it nearer, who is
 * first what keeps the others there */
static int draw(kg_t *g, const kg_kart_t *k)
{
    static const uint8_t ODDS[4][4] = {
        /* yarn, tuna, hair, box: of a hundred */
        { 0, 14, 46, 40 },
        { 34, 24, 22, 20 },
        { 44, 34, 11, 11 },
        { 40, 54, 0, 6 },
    };
    int at = g->karts > 1 ? (k->place - 1) * 3 / (g->karts - 1) : 3, q = (int)(rnd(g) * 100);
    for (int i = 0; i < 3; i++) {
        if (q < ODDS[at][i]) return KI_YARN + i;
        q -= ODDS[at][i];
    }
    return KI_BOX;
}

static void yarn_step(kg_t *g, kg_yarn_t *y)
{
    y->t += KG_DT;
    if (y->t > 7) {
        y->on = false;
        return;
    }
    y->s += y->v * KG_DT;
    if (y->v < 0) y->v += 5 * KG_DT;           /* thrown behind it stops and waits */
    kt_on_t o;
    float x, yy;
    if (y->to >= 0) {
        float d = kt_s_diff(g->k[y->to].on.s, y->s), w = g->k[y->to].on.lat - y->lat;
        float turn = d < 30 && d > -4 ? 7.5f : 2.0f;
        y->lat += kt_clamp(w, -turn * KG_DT, turn * KG_DT);
        if (d < -3) y->to = -1;
    }
    kt_track_at(y->s, y->lat, &o, &x, &yy);
    float hw = o.hw - 0.4f;
    if (y->lat > hw) y->lat = hw;
    if (y->lat < -hw) y->lat = -hw;
    float dx = x - y->x, dy = yy - y->y;
    y->roll += sqrtf(dx * dx + dy * dy) / YARN_R;
    y->x = x;
    y->y = yy;
    float bump = ktr_sin(y->t * 11);
    y->z = o.z + YARN_R + 0.22f * (bump < 0 ? -bump : bump);
    y->th_d += sqrtf(dx * dx + dy * dy);
    if (y->nth == 0 || y->th_d > 0.7f) {
        y->th_d = 0;
        memmove(&y->th[1], &y->th[0], sizeof y->th[0] * (KG_THREAD - 1));
        y->th[0][0] = x;
        y->th[0][1] = yy;
        y->th[0][2] = o.z + 0.12f;
        if (y->nth < KG_THREAD) y->nth++;
    }
    for (int i = 0; i < g->karts; i++) {
        kg_kart_t *k = &g->k[i];
        if ((i == y->from && y->t < 0.8f) || k->ghost > 0) continue;
        float ex = k->x - x, ey = k->y - yy, ez = k->z + 0.3f - y->z;
        if (ex * ex + ey * ey > 1.25f * 1.25f || ez > 1.6f || ez < -1.6f) continue;
        struck(g, k, KI_YARN);
        y->on = false;
        return;
    }
}

/* --------------------------------------------------------------------------
 * One against the other, and against what stands
 * -------------------------------------------------------------------------- */
static void against(kg_kart_t *k, float x, float y, float r, float top)
{
    float dx = k->x - x, dy = k->y - y, d2 = dx * dx + dy * dy;
    r += 0.6f;
    if (d2 >= r * r || d2 < 1e-6f || k->z > top) return;
    float d = sqrtf(d2);
    dx /= d;
    dy /= d;
    k->x += dx * (r - d);
    k->y += dy * (r - d);
    float into = -(k->vx * dx + k->vy * dy);
    if (into <= 0) return;
    k->vx += dx * into * 1.4f;
    k->vy += dy * into * 1.4f;
    if (into > 4) {
        k->squash = 0.1f;
        k->ev |= KG_EV_BUMP;
    }
}

static void bumps(kg_t *g)
{
    for (int i = 0; i < g->karts; i++)
        for (int j = i + 1; j < g->karts; j++) {
            kg_kart_t *a = &g->k[i], *b = &g->k[j];
            float dx = b->x - a->x, dy = b->y - a->y, d2 = dx * dx + dy * dy, r = 2 * RADIUS;
            float dz = a->z - b->z;
            if (d2 >= r * r || d2 < 1e-6f || dz > 1.2f || dz < -1.2f || a->ghost > 0 || b->ghost > 0) continue;
            float d = sqrtf(d2), o = (r - d) * 0.5f;
            dx /= d;
            dy /= d;
            /* the heavy one gives way less */
            float ma = kc_ride[a->who].mass, mb = kc_ride[b->who].mass, wa = 2 * mb / (ma + mb), wb = 2 - wa;
            /* the other watch moves its own */
            if (a->net) wa = 0;
            if (b->net) wb = 0;
            a->x -= dx * o * wa;
            a->y -= dy * o * wa;
            b->x += dx * o * wb;
            b->y += dy * o * wb;
            float rel = (a->vx - b->vx) * dx + (a->vy - b->vy) * dy;
            if (rel > 0) {
                float k = rel * 0.62f;
                a->vx -= dx * k * wa;
                a->vy -= dy * k * wa;
                b->vx += dx * k * wb;
                b->vy += dy * k * wb;
                if (rel > 2.5f) {
                    a->ev |= KG_EV_BUMP;
                    b->ev |= KG_EV_BUMP;
                }
            }
        }
    for (int i = 0; i < g->karts; i++) {
        kg_kart_t *k = &g->k[i];
        float l = k->on.lat < 0 ? -k->on.lat : k->on.lat;
        if (k->net || l < k->on.hw + 1.2f) continue;         /* nothing solid stands on the road */
        for (int p = 0; p < kw_nprop; p++) {
            const kw_prop_t *q = &kw_prop[p];
            if (q->solid > 0) against(k, q->x, q->y, q->solid, q->z + q->size);
        }
        for (int p = 0; p < kw_nblock; p++) against(k, kw_block[p].x, kw_block[p].y, kw_block[p].r, kw_block[p].top);
    }
}

/* --------------------------------------------------------------------------
 * The race
 * -------------------------------------------------------------------------- */
void kg_setup(kg_setup_t *u, int link, bool auto_all, const uint8_t who[2], unsigned out)
{
    memset(u, 0, sizeof *u);
    u->link = link;
    u->auto_all = auto_all;
    u->seed = 77;
    u->karts = KG_KARTS;
    u->diff = KD_NORMAL;
    u->laps = kt_th->laps;
    int n = 0, people = link ? 2 : 1;
    for (; n < people; n++) u->who[n] = who[n] < KC_COUNT ? who[n] : 0;
    int skip = (int)(out % (unsigned)(KC_COUNT - people));
    /* two may have chosen the same one: then there is a rival more to choose from */
    for (int c = 0; c < KC_COUNT && n < KG_KARTS; c++) {
        bool in = false;
        for (int i = 0; i < people; i++) in = in || u->who[i] == c;
        if (!in && skip-- != 0) u->who[n++] = (uint8_t)c;
    }
}

/* how good the board's are, by their place in the list and what was asked */
static float skill_of(const kg_t *g, int i)
{
    static const float SKILL[KG_KARTS] = { 1.0f, 0.985f, 0.965f, 0.95f }, BY[KD_COUNT] = { -0.075f, 0, 0.032f };
    return SKILL[i] + BY[g->diff];
}

void kg_start(kg_t *g, const kg_setup_t *u)
{
    memset(g, 0, sizeof *g);
    g->seed = u->seed;
    g->link = u->link;
    int people = u->link ? 2 : 1;
    g->karts = kt_iclamp(u->karts, people, KG_KARTS);
    g->laps = u->laps > 0 ? u->laps : 1;
    g->diff = kt_iclamp(u->diff, 0, KD_COUNT - 1);
    g->trial = u->trial;
    g->best = u->best;
    g->rec = u->rec;
    g->play = u->play && u->play->n > 1 ? u->play : NULL;
    if (g->rec) {
        g->rec->n = 0;
        g->rec->who = u->who[0];
        g->rec->total = g->rec->lap = 0;
    }
    /* who drives comes last on the grid: there is somebody to pass */
    static const int GRID[3][KG_KARTS] = { { 3, 0, 1, 2 }, { 2, 3, 0, 1 }, { 3, 2, 0, 1 } };
    for (int i = 0; i < g->karts; i++) {
        kg_kart_t *k = &g->k[i];
        int at = g->karts < KG_KARTS ? i : GRID[u->link][i];
        k->who = u->who[i] < KC_COUNT ? u->who[i] : 0;
        k->saved = 99;
        k->human = !u->auto_all && i < people;
        k->net = u->link == KG_GUEST ? i > 0 : u->link == KG_HOST && i == 1;
        kt_on_t o;
        float s = KG_START - 5.0f - 4.2f * (float)at;
        kt_track_at(s, at & 1 ? -2.6f : 2.6f, &o, &k->x, &k->y);
        k->on = o;
        k->z = o.z;
        k->yaw = atan2f(o.ty, o.tx);
        k->nz = 1;
        k->dist = s - KG_START;
        k->best_s = s;
        k->skill = k->human ? 1.0f : skill_of(g, i);
        k->place = at + 1;
        for (int w = 0; w < 2; w++)
            for (int m = 0; m < KG_TRAIL; m++) k->mark[w][m].heat = -1;
    }
    for (int i = 0; i < g->karts; i++)
        if (g->k[i].net) kg_net_out(g, i, &g->k[i].to);
    g->cam.fresh = true;
    g->cam.posed = false;
}

/* --------------------------------------------------------------------------
 * The other watch
 * -------------------------------------------------------------------------- */
void kg_net_out(const kg_t *g, int i, kg_net_t *n)
{
    const kg_kart_t *k = &g->k[i];
    *n = (kg_net_t){
        .x = k->x, .y = k->y, .z = k->z, .yaw = k->yaw, .vx = k->vx, .vy = k->vy, .steer = k->steer, .heat = k->heat, .boost = k->boost,
        .tangle = k->tangle, .box = k->box, .sunk = k->sunk, .ghost = k->ghost, .dist = k->dist, .t_end = k->t_end, .t_best = k->t_best,
        .slide = (int8_t)k->slide, .why = (uint8_t)k->why, .item = (uint8_t)(k->item_t > KG_DRAW ? k->item : 0), .air = k->air, .done = k->done,
    };
}

void kg_net_in(kg_t *g, int i, const kg_net_t *n)
{
    if (i < 0 || i >= g->karts || !g->k[i].net) return;
    kg_kart_t *k = &g->k[i];
    k->to = *n;
    k->net_t = 0;
    if (n->tangle > 0 && k->tangle <= 0 && !k->done) {
        const float p[3] = { k->x, k->y, k->z + 0.6f };
        k->spin = 6.2831853f * (n->why == KI_HAIR ? 1 : 2);
        burst(g, p, n->vx, n->vy, 14, 3.4f, n->why == KI_HAIR ? 0x4A4550 : 0xFF5E9C, n->why == KI_HAIR ? 0x6E6876 : 0xFFB6D2);
    }
    k->slide = kt_iclamp(n->slide, -1, 1);
    k->heat = n->heat;
    k->boost = n->boost;
    k->tangle = n->tangle;
    k->why = n->why;
    k->box = n->box;
    k->sunk = n->sunk;
    k->ghost = n->ghost;
    k->item = n->item < KI_COUNT ? n->item : KI_NONE;
    k->item_t = KG_DRAW + 1;
    k->air = n->air;
    k->done = n->done;
    k->t_end = n->t_end;
    k->t_best = n->t_best;
}

void kg_net_cast(kg_t *g, const kg_cast_t *c)
{
    if (c->from >= g->karts || !g->k[c->from].net) return;
    if (c->kind == KI_YARN) {
        kg_yarn_t *y = new_yarn(g, c->from, c->s, c->lat, c->v);
        if (y && c->to >= 0 && c->to < g->karts) y->to = c->to;
    } else if (c->kind == KI_HAIR) {
        kg_hair_t *h = new_hair(g, c->from);
        kt_on_t o;
        h->s = c->s;
        h->lat = c->lat;
        kt_track_at(h->s, h->lat, &o, &h->x, &h->y);
        h->z = g->k[c->from].z + 0.7f;
    }
}

void kg_net_gone(kg_t *g)
{
    g->link = KG_ALONE;
    g->ncast = 0;
    for (int i = 1; i < g->karts; i++) {
        kg_kart_t *k = &g->k[i];
        if (!k->net) continue;
        k->net = k->human = false;
        k->skill = skill_of(g, i);
        k->best_s = k->on.s;
        if (k->done) continue;
        k->lap = k->dist < 0 ? 0 : (int)(k->dist / kt_trk.len) + 1;
        k->t_lap = g->clock;
    }
}

void kg_step(kg_t *g, const kg_input_t *in)
{
    g->t += KG_DT;
    kg_input_t none = { 0 };
    if (g->state == KG_COUNT && g->t >= 3.0f) {
        g->state = KG_RACE;
        g->t = 0;
    }
    if (g->state != KG_COUNT) {
        g->clock += KG_DT;
        /* the run is written down, ten times a second */
        const kg_kart_t *k = &g->k[0];
        if (g->rec && !k->done && g->ticks % 6 == 0 && g->rec->n < KG_GHOST) {
            int16_t *p = g->rec->p[g->rec->n++];
            p[0] = (int16_t)kt_clamp(k->x * 100, -32000, 32000);
            p[1] = (int16_t)kt_clamp(k->y * 100, -32000, 32000);
            p[2] = (int16_t)kt_clamp(k->z * 100, -32000, 32000);
            p[3] = (int16_t)(kt_ang(k->yaw + k->slip) * (32767.0f / 3.1415927f));
        }
        g->ticks++;
    }
    /* the board keeps near who plays: a little faster behind, slower ahead */
    float lead = -1e9f;
    for (int i = 0; i < (g->link ? 2 : 1); i++)
        if (g->k[i].dist > lead) lead = g->k[i].dist;
    for (int i = 0; i < g->karts; i++) {
        kg_kart_t *k = &g->k[i];
        kg_input_t a;
        k->ev = 0;
        if (k->net) {
            net_step(g, k);
            k->lap = kt_iclamp(k->dist < 0 ? 0 : (int)(k->dist / kt_trk.len) + 1, 0, g->laps);
            continue;
        }
        if (k->human && !k->done) {
            a = *in;
        } else {
            drive(g, k, &a);
            if (!k->human) {
                k->skill = skill_of(g, i) + kt_clamp((lead - k->dist) * 0.0011f, -0.06f, g->diff == KD_EASY ? 0.03f : 0.07f);
            }
        }
        if (g->state == KG_COUNT) a = none;
        if (k->item) {
            if (k->item_t < KG_DRAW && k->item_t + KG_DT >= KG_DRAW) k->ev |= KG_EV_DRAWN;
            k->item_t += KG_DT;
        }
        if (a.item && k->item && k->item_t > KG_DRAW && k->tangle <= 0) use(g, i, a.back);
        kart_step(g, k, &a);
        /* the strips that push */
        for (int p = 0; p < kt_npads; p++) {
            float d = kt_s_diff(k->on.s, kt_pads[p].s), l = k->on.lat - kt_pads[p].lat;
            if (d < kt_pads[p].len * 0.5f && d > -kt_pads[p].len * 0.5f && l < kt_pads[p].hw + 0.4f && l > -kt_pads[p].hw - 0.4f && !k->air) {
                if (k->boost < 0.8f) k->ev |= KG_EV_BOOST;
                k->boost = 1.0f;
            }
        }
        /* laps */
        int lap = k->dist < 0 ? 0 : (int)(k->dist / kt_trk.len) + 1;
        if (!k->done && lap > k->lap) {
            if (k->lap > 0) {
                float t = g->clock - k->t_lap;
                if (k->t_best == 0 || t < k->t_best) k->t_best = t;
                k->ev |= KG_EV_LAP;
            }
            k->t_lap = g->clock;
            k->lap = lap;
            if (lap > g->laps) {
                k->lap = g->laps;
                k->done = true;
                k->t_end = g->clock;
                k->ev |= KG_EV_END;
                if (i == 0 && g->rec) {
                    g->rec->total = k->t_end;
                    g->rec->lap = k->t_best;
                    if (g->rec->n >= KG_GHOST) g->rec->n = 0;       /* it did not fit: a very long walk */
                }
            }
        }
    }
    bumps(g);
    for (int i = 0; i < kt_ncapsules && !g->trial; i++) {
        if (g->cap_t[i] > 0) {
            g->cap_t[i] -= KG_DT;
            continue;
        }
        float p[3];
        bool near = false;
        for (int j = 0; j < g->karts && !near; j++) {
            float d = kt_s_diff(kt_capsules[i].s, g->k[j].on.s);
            near = d < 4 && d > -4;
        }
        if (!near) continue;
        capsule_at(i, p);
        for (int j = 0; j < g->karts; j++) {
            kg_kart_t *k = &g->k[j];
            float dx = k->x - p[0], dy = k->y - p[1], dz = k->z - p[2] + 0.5f;
            if (dx * dx + dy * dy > 1.35f * 1.35f || dz > 1.7f || dz < -1.7f) continue;
            g->cap_t[i] = 5;
            if (!k->item && !k->net) {
                k->item = draw(g, k);
                k->item_t = 0;
            }
            k->ev |= KG_EV_PICK;
            for (int q = 0; q < 14; q++) {
                float a = rnd(g) * 6.283f;
                kg_bit_t *b = bit(g, p[0], p[1], p[2], k->vx * 0.6f + ktr_cos(a) * 3, k->vy * 0.6f + ktr_sin(a) * 3, 1 + rnd(g) * 3, 0.5f, 0.08f, q % 3 ? (q & 1 ? 0xFF8A2A : 0xFFFFFF) : 0x35D3EE, 30);
                b->fall = 1;
                b->grow = 0;
                b->soft = 0;
            }
            break;
        }
    }
    for (int i = 0; i < KG_YARNS; i++)
        if (g->yarn[i].on) yarn_step(g, &g->yarn[i]);
    for (int i = 0; i < KG_HAIRS; i++)
        if (g->hair[i].on) hair_step(g, &g->hair[i]);
    bits_step(g);
    /* the places */
    for (int i = 0; i < g->karts; i++) {
        int p = 1;
        for (int j = 0; j < g->karts; j++) {
            const kg_kart_t *a = &g->k[j], *b = &g->k[i];
            if (j == i) continue;
            /* together to the hundredth: the host's first, the same on both watches */
            bool tie = a->done == b->done && (a->done ? a->t_end == b->t_end : a->dist == b->dist);
            int flip = g->link == KG_GUEST && i < 2 && j < 2 ? 1 : 0;
            if (tie ? (j < i) != flip : a->done && b->done ? a->t_end < b->t_end : a->done || (!b->done && a->dist > b->dist)) p++;
        }
        g->k[i].place = p;
    }
    if (g->state == KG_RACE && g->k[0].done) {
        g->state = KG_OVER;
        g->t = 0;
    }
    /* the eye: behind and over, late to turn */
    const kg_kart_t *k = &g->k[0];
    float yaw = k->yaw + k->slip * 0.35f;
    if (g->cam.fresh) g->cam.yaw = yaw;
    g->cam.yaw = kt_ang(g->cam.yaw + kt_ang(yaw - g->cam.yaw) * (k->tangle > 0 ? 0.02f : 0.085f));
    float w = k->boost > 0 ? 1.0f : 0.0f;
    g->cam.wide += (w - g->cam.wide) * 0.06f;
    float back = 5.0f + 0.6f * g->cam.wide, a = g->cam.yaw;
    float x = k->x - ktr_cos(a) * back, y = k->y - ktr_sin(a) * back, z = k->z + 2.35f;
    float gr = kt_ground(x, y) + 0.9f;
    /* the ground behind is the road's when it is over it */
    if (z < gr && !(k->on.flags & TF_BRIDGE)) z = gr;
    if (z < 0.8f) z = 0.8f;
    kt_cam_t *c = &g->cam.c;
    c->z = g->cam.fresh ? z : c->z + (z - c->z) * 0.16f;
    c->x = x;
    c->y = y;
    c->yaw = a;
    g->cam.seg = k->on.seg;
    g->cam.fresh = false;
}

/* --------------------------------------------------------------------------
 * Into the picture
 * -------------------------------------------------------------------------- */
static kt_item_t *put(kt_scene_t *s, const kt_mesh_t *m, const float o[3], const float X[3], const float Y[3], const float Z[3], float dim)
{
    if (!m->nt || s->nitem >= KT_ITEMS) return NULL;
    kt_item_t *it = &s->item[s->nitem++];
    it->w = NULL;
    it->m = m;
    memcpy(it->o, o, sizeof it->o);
    memcpy(it->ax, X, sizeof it->ax);
    memcpy(it->ay, Y, sizeof it->ay);
    memcpy(it->az, Z, sizeof it->az);
    it->dim = dim;
    return it;
}

/* a place in a frame of three axes */
static void in_frame(float r[3], const float o[3], const float X[3], const float Y[3], const float Z[3], float a, float b, float c)
{
    for (int i = 0; i < 3; i++) r[i] = o[i] + X[i] * a + Y[i] * b + Z[i] * c;
}

/* two axes turned one towards the other */
static void turn(float A[3], float B[3], float a)
{
    float c = ktr_cos(a), s = ktr_sin(a);
    for (int i = 0; i < 3; i++) {
        float p = A[i], q = B[i];
        A[i] = p * c + q * s;
        B[i] = q * c - p * s;
    }
}

/* near: up to how many metres it has all its detail */
static void put_kart(kg_t *g, const kg_kart_t *k, kt_scene_t *s, bool own, float near)
{
    const kt_view_t *v = &s->v;
    if (k->ghost > 0 && ((int)(k->ghost * 14) & 1)) return;
    if (!ktr_sees(v, k->x, k->y, 1.6f)) return;
    float dx = k->x - v->cx, dy = k->y - v->cy, d = sqrtf(dx * dx + dy * dy);
    if (d > 240) return;
    float yaw = k->yaw + k->slip + k->spin;
    float X[3] = { ktr_cos(yaw), ktr_sin(yaw), 0 }, Y[3], Z[3];
    /* standing on the ground as it leans */
    float l = 1.0f / sqrtf(k->nx * k->nx + k->ny * k->ny + k->nz * k->nz + 1e-6f);
    Z[0] = k->nx * l;
    Z[1] = k->ny * l;
    Z[2] = k->nz * l;
    l = X[0] * Z[0] + X[1] * Z[1];
    for (int i = 0; i < 3; i++) X[i] -= Z[i] * l;
    l = 1.0f / sqrtf(X[0] * X[0] + X[1] * X[1] + X[2] * X[2]);
    for (int i = 0; i < 3; i++) X[i] *= l;
    Y[0] = Z[1] * X[2] - Z[2] * X[1];
    Y[1] = Z[2] * X[0] - Z[0] * X[2];
    Y[2] = Z[0] * X[1] - Z[1] * X[0];
    float o[3] = { k->x, k->y, k->z };
    const kc_model_t *m = &kc_model[k->who];
    float dim = 1;
    if (k->on.flags & TF_TUNNEL) dim = 0.35f;
    /* the shadow, on the ground below it */
    under_t u;
    under(k, &u);
    float h = k->z - u.z;
    int al = (int)(13.0f - h * 1.6f);
    if (al > 2 && u.z > -0.1f && d < 90) {
        float p[8][3], w = 1.0f + h * 0.04f;
        static const float S[8][2] = { { 1.12f, 0.35f }, { 0.75f, 0.80f }, { -0.75f, 0.86f }, { -1.10f, 0.45f }, { -1.10f, -0.45f }, { -0.75f, -0.86f }, { 0.75f, -0.80f }, { 1.12f, -0.35f } };
        for (int i = 0; i < 8; i++) {
            float a = S[i][0] * w, b = S[i][1] * w;
            in_frame(p[i], o, X, Y, Z, a, b, 0);
            p[i][2] += u.z - k->z + 0.02f;
        }
        for (int i = 2; i < 8; i++) ktr_flat(s, p[0], p[i - 1], p[i], 0x0843, al, 1.012f);
    }
    /* the body leans and gives over the wheels */
    float BX[3], BY[3], BZ[3], bo[3], sq = k->squash;
    memcpy(BX, X, sizeof X);
    memcpy(BY, Y, sizeof Y);
    memcpy(BZ, Z, sizeof Z);
    turn(BX, BZ, k->pitch);
    turn(BY, BZ, -k->roll);
    float shake = k->air ? 0 : 0.010f * ktr_sin(k->wheel * 3.1f + (float)k->who) + (k->v < 2 ? 0.006f * ktr_sin(g->clock * 60 + g->t * 60) : 0);
    in_frame(bo, o, X, Y, Z, 0, 0, shake - sq * 0.30f);
    bool lod = (ktr_mode & KTR_LOD) != 0;
    if (lod && d > 0.06f * v->f) {
        put(s, &m->far, bo, BX, BY, BZ, dim);
        return;
    }
    const kc_parts_t *q = &m->part[lod && d > near ? 1 : 0];
    float SZ[3];
    for (int i = 0; i < 3; i++) SZ[i] = BZ[i] * (1 - sq * 0.7f);
    put(s, &q->body, bo, BX, BY, BZ, dim);
    float p[3];
    in_frame(p, bo, BX, BY, BZ, m->seat[0], m->seat[1], m->seat[2]);
    put(s, &q->driver, p, BX, BY, SZ, dim);
    /* the head looks where it goes, and nods late */
    in_frame(p, bo, BX, BY, SZ, m->neck[0], m->neck[1], m->neck[2]);
    float HX[3], HY[3], HZ[3];
    memcpy(HX, BX, sizeof HX);
    memcpy(HY, BY, sizeof HY);
    memcpy(HZ, BZ, sizeof HZ);
    turn(HX, HY, k->steer * 0.42f + (k->slide ? (float)k->slide * 0.22f : 0));
    turn(HY, HZ, k->steer * 0.10f);
    if (k->tangle > 0) turn(HY, HZ, 0.35f * ktr_sin(g->clock * 14));
    put(s, &q->head, p, HX, HY, HZ, dim);
    if (q->extra.nt) {
        in_frame(p, bo, BX, BY, BZ, m->tail[0], m->tail[1], m->tail[2]);
        memcpy(HX, BX, sizeof HX);
        memcpy(HY, BY, sizeof HY);
        turn(HX, HY, 0.28f * ktr_sin(g->clock * 5.0f + (float)k->who) - k->steer * 0.3f);
        put(s, &q->extra, p, HX, HY, BZ, dim);
    }
    for (int i = 0; i < 4; i++) {
        int r = i >> 1;
        float y = (i & 1) ? m->wy[r] : -m->wy[r];
        in_frame(p, o, X, Y, Z, m->wx[r], y, m->wr[r]);
        float WX[3], WY[3], WZ[3];
        memcpy(WX, X, sizeof WX);
        memcpy(WY, Y, sizeof WY);
        memcpy(WZ, Z, sizeof WZ);
        if (!r) turn(WX, WY, k->steer * 0.42f - k->slip * 0.6f);
        turn(WX, WZ, -k->wheel / m->wr[r]);
        put(s, &q->wheel[r], p, WX, WY, WZ, dim);
    }
    if (k->box > 0 && (k->box > 1.5f || ((int)(k->box * 10) & 1))) {
        /* the box hops about, as a cat in one does */
        in_frame(p, bo, BX, BY, BZ, 0, 0, 0.05f + 0.03f * ktr_sin(g->clock * 17));
        put(s, &kc_item[KI_BOX][lod && !own ? 1 : 0], p, BX, BY, BZ, dim);
    }
    /* hot tyres shine */
    if (k->slide && kg_heat(k)) {
        static const uint32_t C[4] = { 0, 0xFFA040, 0xFF5A20, 0xBFF6FF };
        for (int i = 0; i < 2; i++) {
            in_frame(p, o, X, Y, Z, m->wx[1] - 0.25f, i ? m->wy[1] : -m->wy[1], 0.10f);
            ktr_disc(s, p, 0.36f + 0.05f * (float)kg_heat(k), ktr_565(C[kg_heat(k)]), 20, true, 1);
        }
    }
    /* tied up: turns of yarn round it */
    if (k->tangle > 0 && k->why == KI_YARN)
        for (int r = 0; r < 4; r++) {
            float a0 = g->clock * 5 + (float)r, q[3], w[3];
            for (int i = 0; i <= 10; i++) {
                float a = 6.2831853f * (float)i / 10;
                in_frame(w, bo, BX, BY, BZ, -0.15f + 0.62f * ktr_cos(a), 0.52f * ktr_sin(a), 0.42f + 0.18f * (float)r + 0.14f * ktr_sin(a + a0));
                if (i) ktr_line(s, q, w, 0.028f, r & 1 ? ktr_565(0xFF5E9C) : ktr_565(0xFF9CC4), 32);
                memcpy(q, w, sizeof q);
            }
        }
    if (k->item && k->item_t > KG_DRAW && !own) {
        /* the rivals carry it behind: one can see it coming */
        in_frame(p, bo, BX, BY, BZ, -1.15f, 0, 0.95f);
        for (int i = 0; i < 3; i++) {
            float z = k->item == KI_BOX ? 0.24f : 0.48f;
            HX[i] = BX[i] * z;
            HY[i] = BY[i] * z;
            HZ[i] = BZ[i] * z;
        }
        put(s, &kc_item[k->item][lod ? 1 : 0], p, HX, HY, HZ, dim);
    }
}

static void put_marks(const kg_kart_t *k, kt_scene_t *s)
{
    static const uint32_t C[4] = { 0x3A3844, 0xE86A28, 0xFF4A18, 0xD8FAFF };
    int n = k->nmark < KG_TRAIL ? k->nmark : KG_TRAIL;
    for (int w = 0; w < 2; w++)
        for (int i = 1; i < n; i++) {
            const kg_mark_t *a = &k->mark[w][(k->nmark - i + KG_TRAIL * 2) % KG_TRAIL], *b = &k->mark[w][(k->nmark - i - 1 + KG_TRAIL * 2) % KG_TRAIL];
            if (a->heat < 0 || b->heat < 0) continue;
            float dx = a->x - b->x, dy = a->y - b->y, l2 = dx * dx + dy * dy;
            if (l2 > 9 || l2 < 1e-4f || !ktr_sees(&s->v, a->x, a->y, 1)) continue;
            float l = 0.13f / sqrtf(l2), nx = -dy * l, ny = dx * l;
            float q[4][3] = { { a->x + nx, a->y + ny, a->z }, { b->x + nx, b->y + ny, b->z }, { b->x - nx, b->y - ny, b->z }, { a->x - nx, a->y - ny, a->z } };
            int h = (int)a->heat, al = 22 - i * 22 / KG_TRAIL;
            ktr_flat(s, q[0], q[1], q[2], ktr_565(C[h > 3 ? 3 : h]), al, 1.012f);
            ktr_flat(s, q[0], q[2], q[3], ktr_565(C[h > 3 ? 3 : h]), al, 1.012f);
        }
}

/* the shadows of what stands near */
static void put_shadows(kt_scene_t *s)
{
    const kt_view_t *v = &s->v;
    const float *sun = kt_th->sun;
    for (int i = 0; i < kw_nprop; i++) {
        const kw_prop_t *p = &kw_prop[i];
        float dx = p->x - v->cx, dy = p->y - v->cy, r = p->size * kt_prop_shade(p->kind);
        if (dx * dx + dy * dy > 42 * 42 || r <= 0 || !ktr_sees(v, p->x, p->y, p->size)) continue;
        /* a crown's falls away from the sun, the farther the taller it is */
        bool tall = p->kind == KP_PALM || p->kind == KP_PALM2 || p->kind == KP_MUSH || p->kind == KP_FLOWER, star = tall && p->kind != KP_MUSH;
        float k0 = tall ? 0.86f : 0.48f, ox = -sun[0] * k0 * p->size, oy = -sun[1] * k0 * p->size;
        float lean = p->kind == KP_PALM2 ? 0.34f : p->kind == KP_PALM ? 0.10f : 0;
        ox += lean * p->size * ktr_cos(p->yaw);
        oy += lean * p->size * ktr_sin(p->yaw);
        float q[9][3];
        for (int k = 0; k < 9; k++) {
            float a = (float)k * 0.6981317f + p->yaw, w = star && (k & 1) ? r * 0.62f : r;
            q[k][0] = p->x + ox + ktr_cos(a) * w;
            q[k][1] = p->y + oy + ktr_sin(a) * w;
            q[k][2] = kt_ground(q[k][0], q[k][1]) + 0.08f;
            if (q[k][2] < 0.05f) q[k][2] = 0.05f;
        }
        for (int k = 2; k < 9; k++) ktr_flat(s, q[0], q[k - 1], q[k], 0x0843, 8, 1.02f);
    }
}

/* what gives light: lamps, mushrooms, crystals, the saucers' underside */
static void put_lights(kt_scene_t *s)
{
    const kt_view_t *v = &s->v;
    if (kt_world_id == KW_BAY) return;
    int most = 40;
    for (int i = 0; i < kw_nprop && most > 0; i++) {
        const kw_prop_t *p = &kw_prop[i];
        float dx = p->x - v->cx, dy = p->y - v->cy, d2 = dx * dx + dy * dy, z = p->size;
        if (d2 > 85 * 85 || !ktr_sees(v, p->x, p->y, z)) continue;
        static const uint32_t MUSH[3] = { 0xFF8A70, 0xB08CFF, 0x70FFD0 }, CRY[3] = { 0x60E8FF, 0xC080FF, 0x60FFB0 };
        float q[3] = { p->x, p->y, p->z };
        switch (p->kind) {
        case KP_LAMP:
            q[0] += 0.18f * z * ktr_cos(p->yaw);
            q[1] += 0.18f * z * ktr_sin(p->yaw);
            q[2] += 0.94f * z;
            ktr_disc(s, q, 1.5f, ktr_565(kt_th->lamp), 11, true, 1);
            ktr_disc(s, q, 0.26f, ktr_565(0xFFF6D8), 28, true, 1);
            break;
        case KP_MUSH:
            q[2] += 0.52f * z;
            ktr_disc(s, q, 0.46f * z, ktr_565(MUSH[p->var % 3]), 9, true, 1);
            break;
        case KP_CRYSTAL:
            q[2] += 0.5f * z;
            ktr_disc(s, q, 0.75f * z, ktr_565(CRY[p->var % 3]), 7, true, 1);
            break;
        case KP_SAUCER:
            ktr_disc(s, q, 0.55f * z, ktr_565(0x9CFFE8), 8, true, 1);
            break;
        default: continue;
        }
        most--;
    }
}

/* The best run, beside the one that is made: drawn only with its lines, as
 * if projected. A side of the kart, and what goes round */
static void put_ghost(const kg_t *g, kt_scene_t *s)
{
    const kg_ghost_t *h = g->play;
    if (!h || g->state == KG_COUNT) return;
    float at = g->clock * 10;
    int i = (int)at;
    if (i + 1 >= h->n) return;
    float f = at - (float)i;
    const int16_t *a = h->p[i], *b = h->p[i + 1];
    float o[3], ya = (float)a[3] * (3.1415927f / 32767.0f), yb = (float)b[3] * (3.1415927f / 32767.0f), yaw = ya + kt_ang(yb - ya) * f;
    for (int k = 0; k < 3; k++) o[k] = ((float)a[k] + (float)(b[k] - a[k]) * f) * 0.01f;
    float dx = o[0] - s->v.cx, dy = o[1] - s->v.cy, d2 = dx * dx + dy * dy;
    if (d2 > 120 * 120 || d2 < 2.2f * 2.2f || !ktr_sees(&s->v, o[0], o[1], 2)) return;
    float X[3] = { ktr_cos(yaw), ktr_sin(yaw), 0 }, Y[3] = { -X[1], X[0], 0 };
    static const float Z[3] = { 0, 0, 1 };
    uint16_t c = ktr_565(0x9CF4FF);
    int al = d2 < 16 ? 12 : 22;
    static const float SIDE[][3] = { { 1.15f, 0.30f, 0.22f }, { 1.02f, 0.40f, 0.46f }, { 0.40f, 0.48f, 0.56f }, { -0.10f, 0.50f, 0.42f }, { -0.62f, 0.46f, 0.66f }, { -0.98f, 0.40f, 0.62f }, { -1.02f, 0.40f, 0.22f }, { 1.15f, 0.30f, 0.22f } };
    float p[3], q[3];
    for (int m = -1; m <= 1; m += 2)
        for (int k = 0; k < 8; k++) {
            in_frame(p, o, X, Y, Z, SIDE[k][0], SIDE[k][1] * (float)m, SIDE[k][2]);
            if (k) ktr_line(s, q, p, 0.022f, c, al);
            if (m > 0 && k < 7) {
                float w[3];
                in_frame(w, o, X, Y, Z, SIDE[k][0], -SIDE[k][1], SIDE[k][2]);
                ktr_line(s, w, p, 0.018f, c, al - 6);
            }
            memcpy(q, p, sizeof q);
        }
    for (int w = 0; w < 4; w++)
        for (int k = 0; k <= 8; k++) {
            float t = 0.7853982f * (float)k;
            in_frame(p, o, X, Y, Z, (w & 2 ? -0.66f : 0.72f) + 0.27f * ktr_cos(t), w & 1 ? 0.62f : -0.62f, 0.27f + 0.27f * ktr_sin(t));
            if (k) ktr_line(s, q, p, 0.020f, c, al);
            memcpy(q, p, sizeof q);
        }
    /* the head, with ears if it is the cat's */
    for (int k = 0; k <= 10; k++) {
        float t = 0.6283185f * (float)k;
        in_frame(p, o, X, Y, Z, -0.18f, 0.24f * ktr_cos(t), 1.02f + 0.22f * ktr_sin(t));
        if (k) ktr_line(s, q, p, 0.020f, c, al);
        memcpy(q, p, sizeof q);
    }
    if (h->who == KC_MILA)
        for (int m = -1; m <= 1; m += 2) {
            float e[3];
            in_frame(p, o, X, Y, Z, -0.18f, 0.07f * (float)m, 1.23f);
            in_frame(e, o, X, Y, Z, -0.18f, 0.17f * (float)m, 1.42f);
            in_frame(q, o, X, Y, Z, -0.18f, 0.22f * (float)m, 1.14f);
            ktr_line(s, p, e, 0.020f, c, al);
            ktr_line(s, e, q, 0.020f, c, al);
        }
}

void kg_scene(kg_t *g, kt_scene_t *s)
{
    kt_cam_t c = g->cam.c;
    /* the screen is upright: the lens is by its width, a little closer than
     * on a wide one, and it sees a lot of road and of sky */
    if (!g->cam.posed) {
        c.tanfov = 0.70f + 0.10f * g->cam.wide;
        c.pitch = -0.13f;
    }
    ktr_view(&c, 0, 0, KT_W, KT_H, &s->v);
    s->nitem = s->nflat = s->ndisc = 0;
    /* by their distance: the nearest first */
    int ord[KG_KARTS];
    float key[KG_KARTS];
    for (int i = 0; i < g->karts; i++) {
        float dx = g->k[i].x - c.x, dy = g->k[i].y - c.y, d = dx * dx + dy * dy;
        int j = i;
        while (j > 0 && key[j - 1] > d) {
            key[j] = key[j - 1];
            ord[j] = ord[j - 1];
            j--;
        }
        key[j] = d;
        ord[j] = i;
    }
    put_shadows(s);
    for (int i = 0; i < g->karts; i++) put_marks(&g->k[ord[i]], s);
    for (int i = 0; i < g->karts; i++) put_kart(g, &g->k[ord[i]], s, ord[i] == 0, ord[i] == 0 ? 99.0f : 0.02f * s->v.f);
    /* the capsules turn and bob */
    float t = g->clock + g->t * (g->state == KG_COUNT ? 1.0f : 0.0f);
    for (int i = 0; i < kt_ncapsules && !g->trial; i++) {
        if (g->cap_t[i] > 0.4f) continue;
        float p[3];
        capsule_at(i, p);
        if (!ktr_sees(&s->v, p[0], p[1], 1)) continue;
        float dx = p[0] - c.x, dy = p[1] - c.y;
        if (dx * dx + dy * dy > 150 * 150) continue;
        float k = 1.15f * (g->cap_t[i] > 0 ? 1 - g->cap_t[i] / 0.4f : 1), a = t * 2.2f + (float)i, co = ktr_cos(a) * k, si = ktr_sin(a) * k;
        float gz = p[2] - 0.93f;
        float q[5][3];
        for (int j = 0; j < 5; j++) {
            q[j][0] = p[0] + 0.55f * ktr_cos((float)j * 1.2566f);
            q[j][1] = p[1] + 0.55f * ktr_sin((float)j * 1.2566f);
            q[j][2] = gz;
        }
        for (int j = 2; j < 5; j++) ktr_flat(s, q[0], q[j - 1], q[j], 0x0843, 9, 1.012f);
        p[2] += 0.12f * ktr_sin(t * 3 + (float)i * 1.7f);
        const float X[3] = { co, si, 0 }, Y[3] = { -si, co, 0 }, Z[3] = { 0, 0, k };
        put(s, &kc_capsule[(ktr_mode & KTR_LOD) && dx * dx + dy * dy > 100 ? 1 : 0], p, X, Y, Z, 1);
    }
    for (int i = 0; i < KG_YARNS; i++) {
        const kg_yarn_t *y = &g->yarn[i];
        if (!y->on || !ktr_sees(&s->v, y->x, y->y, 20)) continue;
        kt_on_t o;
        float a, b;
        kt_track_at(y->s, y->lat, &o, &a, &b);
        float k = YARN_R * 2;
        float X[3] = { o.tx * k, o.ty * k, 0 }, Y[3] = { -o.ty * k, o.tx * k, 0 }, Z[3] = { 0, 0, k }, p[3] = { y->x, y->y, y->z };
        turn(X, Z, -y->roll);
        put(s, &kc_yarn[ktr_mode & KTR_LOD ? 1 : 0], p, X, Y, Z, 1);
        float up[3] = { y->x, y->y, y->z };
        const float *q = up;
        for (int j = 0; j < y->nth; j++) {
            ktr_line(s, q, y->th[j], 0.035f, ktr_565(0xFF7FB2), 32 - j);
            q = y->th[j];
        }
    }
    for (int i = 0; i < KG_HAIRS; i++) {
        const kg_hair_t *h = &g->hair[i];
        float dx = h->x - c.x, dy = h->y - c.y;
        if (!h->on || dx * dx + dy * dy > 110 * 110 || !ktr_sees(&s->v, h->x, h->y, 1)) continue;
        float a = (float)i * 1.9f, k = 0.95f + 0.05f * ktr_sin(t * 6 + a), co = ktr_cos(a) * k, si = ktr_sin(a) * k;
        const float X[3] = { co, si, 0 }, Y[3] = { -si, co, 0 }, Z[3] = { 0, 0, k }, p[3] = { h->x, h->y, h->z };
        put(s, &kc_item[KI_HAIR][(ktr_mode & KTR_LOD) && dx * dx + dy * dy > 144 ? 1 : 0], p, X, Y, Z, 1);
    }
    put_ghost(g, s);
    put_lights(s);
    /* the lamps of the tunnel */
    for (int i = 0; i < kt_trk.n; i += 5) {
        const kt_tp_t *p = &kt_trk.p[i];
        if (!(p->flags & TF_TUNNEL) || !ktr_sees(&s->v, p->x, p->y, 6)) continue;
        float q[3] = { p->x, p->y, p->z + 6.0f };
        ktr_disc(s, q, 0.9f, ktr_565(kt_th->lamp), 12, true, 1);
        ktr_disc(s, q, 0.24f, ktr_565(0xFFF4C8), 31, false, 1);
    }
    for (int i = 0; i < g->nbit; i++) {
        const kg_bit_t *b = &g->bit[i];
        if (b->r <= 0) continue;
        float f = 1 - b->t / b->life;
        ktr_disc(s, b->p, b->r, b->col, (int)((float)b->alpha * (b->soft ? f : 1)), b->soft, 0.6f);
    }
    ktr_scene_finish(s);
    /* the island: by the stretch's list if the eye is over the road */
    kt_on_t o;
    kt_track_find(c.x, c.y, g->cam.seg, 10, &o);
    float l = o.lat < 0 ? -o.lat : o.lat, up = c.z - o.z;
    kt_world_view(s, o.seg, l < o.hw + 1.5f && up > -0.5f && up < 6.2f);
}
