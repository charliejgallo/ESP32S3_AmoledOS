/*
 * MAREJADA - the race (see mj_game.h)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
#include "mj_game.h"

#define G        9.8f
#define SUB      (1.0f / 60.0f)
#define PSTEP    4.0f               /* metres between points of the course    */
#define SHORE    (-0.45f)           /* less water than this and it is aground */

const craft_t g_craft[CR_N] = {
    /*            vmax   acc    turn   grip  mass  half  bow */
    [CR_AGIL]    = { 26.0f, 10.5f, 1.55f, 4.2f, 0.9f, 0.60f, 1.45f },
    [CR_CLASICA] = { 27.5f, 9.5f, 1.35f, 3.6f, 1.0f, 0.65f, 1.60f },
    [CR_POTENTE] = { 30.0f, 8.6f, 1.15f, 3.0f, 1.2f, 0.72f, 1.75f },
    [CR_LANCHA]  = { 29.0f, 7.4f, 1.00f, 2.6f, 2.2f, 1.15f, 2.80f },
};

/* ---- the course ---- */

static inline int wrapi(int i, int n)
{
    i %= n;
    return i < 0 ? i + n : i;
}

void game_path(const game_t *g, int i, float *x, float *z)
{
    int n = g->w->npath;
    i = wrapi(g->reverse ? -i : i, n);
    *x = (float)g->w->path[i * 2] * (1.0f / 16.0f);
    *z = (float)g->w->path[i * 2 + 1] * (1.0f / 16.0f);
}

static void path_dir(const game_t *g, int i, float *dx, float *dz)
{
    float ax, az, bx, bz;
    game_path(g, i - 1, &ax, &az);
    game_path(g, i + 1, &bx, &bz);
    ax = bx - ax;
    az = bz - az;
    float k = mj_rsqrt(ax * ax + az * az + 1e-6f);
    *dx = ax * k;
    *dz = az * k;
}

buoy_t game_buoy(const game_t *g, int k)
{
    int n = g->w->nbuoy;
    k = wrapi(k, n);
    int i = g->reverse ? n - 1 - k : k;
    const wbuoy_t *b = &g->w->buoy[i];
    buoy_t o;
    o.x = (float)b->x * (1.0f / 16.0f);
    o.z = (float)b->z * (1.0f / 16.0f);
    o.at = g->reverse ? wrapi(-(int)b->at, g->w->npath) : b->at;
    o.side = g->reverse ? -b->side : b->side;
    o.idx = i;
    return o;
}

/* how much the course bends around point i, 1/m, > 0 to the right */
static float bend(const game_t *g, int i)
{
    float ax, az, bx, bz;
    path_dir(g, i - 2, &ax, &az);
    path_dir(g, i + 2, &bx, &bz);
    return (az * bx - ax * bz) * (1.0f / (4.0f * PSTEP));
}

/* ---- the start ---- */

static void place_at(game_t *g, racer_t *r, int i, float side)
{
    float x, z, dx, dz;
    game_path(g, i, &x, &z);
    path_dir(g, i, &dx, &dz);
    r->pos = v3_make(x + dz * side, 0, z - dx * side);
    r->vel = v3_make(0, 0, 0);
    r->yaw = atan2f(dx, dz);
    r->pitch = r->roll = r->yawv = r->pitchv = r->rollv = 0;
    r->at = wrapi(i, g->w->npath);
    r->speed = r->slip = 0;
    r->pos.y = sea_height(g->sea, r->pos.x, r->pos.z, NULL, NULL);
}

void game_start(game_t *g, const world_t *w, sea_t *sea, int mode, int diff, int laps, bool reverse, int craft, const int team[GM_LEGS], uint32_t seed)
{
    ghost_s *rec = g->rec, *gh = g->ghost;
    int ng = g->nghost;
    memset(g, 0, sizeof *g);
    g->rec = rec;
    g->ghost = gh;
    g->nghost = ng;
    g->w = w;
    g->sea = sea;
    g->mode = mode;
    g->diff = diff;
    g->laps = laps;
    g->reverse = reverse;
    g->rng = seed | 1u;
    g->t = -3.6f;
    g->count = 4;
    g->len = (float)w->npath * PSTEP;
    g->tleft = 24.0f;
    for (int i = 0; i < GM_LEGS; i++) g->team_craft[i] = team ? team[i] : craft;
    static const float SK[DF_N] = { 0.80f, 0.90f, 0.985f };
    switch (mode) {
    case GM_RACE:  g->n = 6; break;
    case GM_RELAY: g->n = GM_TEAMS * 2; g->laps = GM_LEGS; break;
    case GM_LINK:  g->n = 2; break;
    default:       g->n = 1; break;
    }
    if (mode == GM_FREE || mode == GM_GATES) g->laps = 9999;
    if (mode == GM_FREE) g->t = 0;
    for (int i = 0; i < g->n; i++) {
        racer_t *r = &g->r[i];
        r->on = true;
        r->rng = (seed * 2654435761u) ^ ((uint32_t)i * 0x9E3779B9u) ^ 0x5A5Au;
        r->rng |= 1u;
        r->turbo = 0.35f;
        r->best_lap = 0;
        r->look = i;
        r->ai = i != 0;
        r->craft = i ? (int)(mj_rnd(&r->rng) % 3) : craft;
        r->skill = SK[diff] + (mj_frnd(&r->rng) - 0.5f) * 0.05f - (float)i * 0.006f;
        r->lane = (mj_frnd(&r->rng) - 0.5f) * 5.0f;
        if (mode == GM_RELAY) {
            r->team = i / 2;
            r->look = r->team;
            r->ai = i > 1;
            r->craft = g->team_craft[i & 1];
            r->skill = SK[diff] + (mj_frnd(&r->rng) - 0.5f) * 0.05f;
            r->waiting = i & 1;
            place_at(g, r, r->waiting ? -1 : -3, -9.0f + (float)r->team * 5.0f + (r->waiting ? 1.7f : 0));
        } else if (mode == GM_LINK) {
            r->remote = i == 1;
            r->ai = false;
            place_at(g, r, -3, i ? 3.0f : -3.0f);
        } else {
            /* the player at the back, in the middle: there is something to pass */
            /* three in front, and one on each side of the player */
            int slot = i == 0 ? 4 : (i < 5 ? i - 1 : i);
            float side = ((float)(slot % 3) - 1.0f) * 6.0f;
            place_at(g, r, -3 - (slot / 3) * 3, side);
        }
        r->net_pos = r->pos;
        r->net_yaw = r->yaw;
        r->prog = -(float)(w->npath - r->at) * PSTEP;
        r->lap = -1;                /* the line is crossed right after GO */
        if (mode == GM_RELAY && r->waiting) r->lap = 0;
    }
}

/* ---- the course under a ski ---- */

/* moves r->at to the nearest point; says how many it advanced */
static int track(game_t *g, racer_t *r)
{
    int n = g->w->npath, best = 0;
    float bd = 1e12f, dcur = 0;
    for (int k = -3; k <= 8; k++) {
        float x, z;
        game_path(g, r->at + k, &x, &z);
        float dx = r->pos.x - x, dz = r->pos.z - z, d = dx * dx + dz * dz;
        if (k == 0) dcur = d;
        if (d < bd) bd = d, best = k;
    }
    if (dcur > 45.0f * 45.0f) {
        /* well off the course: look further, but not across half of it */
        for (int k = -n / 12; k <= n / 5; k += 3) {
            float x, z;
            game_path(g, r->at + k, &x, &z);
            float dx = r->pos.x - x, dz = r->pos.z - z, d = dx * dx + dz * dz;
            if (d < bd * 0.6f) bd = d, best = k;
        }
    }
    if (r->lap < 0 && r->at + best < n / 2) best = 0;       /* before the line, never back past it */
    r->at += best;
    int laps = 0;
    if (r->at >= n) {
        r->at -= n;
        laps = 1;
    } else if (r->at < 0) {
        r->at += n;
        laps = -1;
    }
    float x, z, dx, dz;
    game_path(g, r->at, &x, &z);
    path_dir(g, r->at, &dx, &dz);
    r->along = (r->pos.x - x) * dx + (r->pos.z - z) * dz;
    return laps;
}

static void hand_over(game_t *g, int i)
{
    racer_t *r = &g->r[i], *o = &g->r[i ^ 1];
    int leg = ++g->leg[r->team];
    if (leg >= GM_LEGS) {
        r->done = true;
        return;
    }
    /* the mate leaves; this one lets go and will wait for the next */
    o->waiting = false;
    o->fresh = true;
    o->lap = r->lap - 1;
    o->at = g->w->npath - 1;
    o->nextb = 0;
    o->turbo = r->turbo;
    o->time = r->time;
    o->missed = r->missed;
    o->lap_t0 = r->lap_t0;
    o->best_lap = r->best_lap;
    o->craft = g->team_craft[leg];
    o->ai = r->ai;
    o->vel = v3_add(o->vel, v3_make(sinf(o->yaw) * 7.0f, 0, cosf(o->yaw) * 7.0f));
    r->ai = true;
    r->coast = 0.01f;
    if (g->me == i) {
        g->me = i ^ 1;
        g->ev |= EV_RELAY;
    }
}

static void race_rules(game_t *g, int i, float dt)
{
    racer_t *r = &g->r[i];
    bool mine = i == g->me;
    int n = g->w->npath, nb = g->w->nbuoy;
    int was = r->at;
    int d = track(g, r);
    if (d) {
        r->lap += d;
        if (d > 0 && r->fresh) {
            r->fresh = false;
            r->nextb = 0;
        } else if (d > 0 && r->lap > 0) {
            /* every buoy left behind was missed */
            while (r->nextb < nb) {
                r->nextb++;
                r->missed++;
            }
            float lt = g->t - r->lap_t0;
            r->lap_t0 = g->t;
            if (r->best_lap <= 0 || lt < r->best_lap) {
                r->best_lap = lt;
                if (mine && r->lap > 1) g->ev |= EV_BEST;
            }
            r->nextb = 0;
            if (r->lap >= g->laps && g->mode != GM_RELAY) {
                r->done = true;
            } else if (mine) {
                g->ev |= r->lap == g->laps - 1 ? EV_LAST : EV_LAP;
            }
            if (g->mode == GM_RELAY) hand_over(g, i);
        } else if (d > 0) {
            r->nextb = 0;
        }
        if (d < 0) r->nextb = nb;
        if (r->done && mine) g->ev |= EV_FINISH;
        if (r->done) r->time = g->t;
    }
    r->prog = (float)r->lap * g->len + (float)r->at * PSTEP + r->along;
    if (!r->done) r->time = g->t;
    (void)was;
    /* the buoys: judged when the ski goes past their point of the course */
    while (r->lap >= 0 && !r->fresh && r->nextb < nb && !r->done) {
        buoy_t b = game_buoy(g, r->nextb);
        float dx, dz;
        path_dir(g, b.at, &dx, &dz);
        float ax = r->pos.x - b.x, az = r->pos.z - b.z;
        int ahead = r->at - b.at;
        if (ahead < -2 || (ahead <= 2 && ax * dx + az * dz < 0)) break;
        float lat = ax * dz - az * dx;              /* metres to its right */
        bool ok = (b.side < 0 ? lat > -0.4f : lat < 0.4f) && mj_abs(lat) < 40.0f && ahead < 12;
        r->nextb++;
        if (ok) {
            r->turbo = mj_min(r->turbo + 0.09f, 1.0f);
            if (mine) g->ev |= EV_BUOY;
            if (g->mode == GM_GATES && mine) {
                g->gates++;
                buoy_t c = game_buoy(g, r->nextb);
                float len = (float)wrapi(c.at - b.at, n) * PSTEP;
                /* generous at first; it tightens with each one until nobody keeps up */
                float pace = 13.0f + mj_min((float)g->gates * 0.15f, 22.0f) + (float)g->diff * 1.6f;
                g->tleft = mj_min(g->tleft + len / pace, 30.0f);
            }
        } else {
            r->missed++;
            if (g->mode != GM_FREE) r->weak = 2.4f;
            if (mine && g->mode != GM_FREE) g->ev |= EV_MISS;
        }
    }
    /* aground, or against something: a hand back to the course */
    if (g->t > 2.0f && r->gas > 0.3f && mj_abs(r->speed) < 2.2f && g->mode != GM_FREE) r->stuck += dt;
    else r->stuck = mj_max(r->stuck - dt * 2.0f, 0);
    if (r->stuck > 3.0f && !r->done) {
        int lap = r->lap;
        float turbo = r->turbo;
        place_at(g, r, r->at, 0);
        r->lap = lap;
        r->turbo = turbo;
        r->stuck = 0;
        r->vel = v3_make(sinf(r->yaw) * 5.0f, 0, cosf(r->yaw) * 5.0f);
        if (mine) g->ev |= EV_RESCUE;
    }
    /* the other way round? */
    float dx, dz;
    path_dir(g, r->at, &dx, &dz);
    float go = sinf(r->yaw) * dx + cosf(r->yaw) * dz;
    if (go < -0.45f && r->speed > 4.0f && !r->done) {
        r->wrong += dt;
        if (mine && r->wrong > 1.2f && r->wrong - dt <= 1.2f && g->mode != GM_FREE) g->ev |= EV_WRONG;
    } else if (go > 0) {
        r->wrong = 0;
    }
}

/* ---- the pilot ---- */

void game_pilot(game_t *g, int i, float dt)
{
    racer_t *r = &g->r[i];
    r->in_brake = 0;
    r->in_turbo = false;
    if (r->waiting) {
        r->in_gas = 0;
        r->in_steer = 0;
        return;
    }
    r->wobt -= dt;
    if (r->wobt <= 0) {
        r->wobt = 1.0f + mj_frnd(&r->rng) * 2.0f;
        r->wob = (mj_frnd(&r->rng) - 0.5f) * 3.2f;
    }
    float look = 9.0f + r->speed * 0.62f;
    int k = r->at + (int)((look + r->along) / PSTEP) + 1;
    float lane = r->lane + r->wob;
    if (r->coast > 0) lane = -20.0f;                /* out of the way */
    if (r->done) lane = 11.0f + (float)i * 3.0f;
    /* the next buoy decides how far it may stray to its side */
    buoy_t b = game_buoy(g, r->nextb);
    int db = wrapi(b.at - r->at, g->w->npath);
    if (db < 9 && !r->done && r->coast <= 0) lane = b.side < 0 ? mj_max(lane, -3.4f) : mj_min(lane, 3.4f);
    /* someone just ahead: go round */
    float fx = sinf(r->yaw), fz = cosf(r->yaw);
    for (int j = 0; j < g->n; j++) {
        const racer_t *o = &g->r[j];
        if (j == i || !o->on) continue;
        float dx = o->pos.x - r->pos.x, dz = o->pos.z - r->pos.z;
        float ah = dx * fx + dz * fz, la = dx * fz - dz * fx;
        if (ah > 0 && ah < 11.0f && mj_abs(la) < 2.4f && o->speed < r->speed + 1.5f) lane += la > 0 ? -3.4f : 3.4f;
    }
    float x, z, dx, dz;
    game_path(g, k, &x, &z);
    path_dir(g, k, &dx, &dz);
    x += dz * lane;
    z -= dx * lane;
    float want = atan2f(x - r->pos.x, z - r->pos.z);
    float e = mj_wrap(want - r->yaw);
    r->in_steer = mj_clamp(e * 2.6f - r->yawv * 0.25f, -1, 1);
    /* the bends ahead set the speed */
    float cv = 0;
    for (int q = 2; q <= 11; q += 3) cv = mj_max(cv, mj_abs(bend(g, r->at + q)));
    float v = cv > 0.004f ? sqrtf(17.0f * r->skill * r->skill / cv) : 99.0f;
    const craft_t *c = &g_craft[r->craft];
    v = mj_min(v, c->vmax * r->skill);
    /* the field stays together, a little: who leads eases, who trails pushes */
    if (g->mode == GM_RACE || g->mode == GM_RELAY) {
        float gap = r->prog - g->r[g->me].prog;
        v *= 1.0f - mj_clamp(gap / 700.0f, -0.07f, 0.09f);
    }
    if (r->done || r->coast > 0) v = 8.0f;
    r->in_gas = mj_clamp((v - r->speed) * 0.45f + 0.55f, 0, 1);
    if (r->speed > v + 4.0f) r->in_brake = 0.6f;
    if (mj_abs(e) > 1.2f) r->in_gas = mj_min(r->in_gas, 0.55f);
    r->in_turbo = !r->done && r->coast <= 0 && cv < 0.008f && r->turbo > 0.5f && v > r->speed + 1.0f;
}

/* ---- the body ---- */

/* a floating ramp: true if (x, z) is over one; its height, the way up it, and
 * where on it: along and across */
static bool ramp_at(const game_t *g, float x, float z, float *h, float *ux, float *uz, float *along, float *across)
{
    for (int i = 0; i < g->w->nobj; i++) {
        const wobj_t *o = &g->w->obj[i];
        if (o->kind != OB_RAMP) continue;
        float dx = x - (float)o->x * (1.0f / 16.0f), dz = z - (float)o->z * (1.0f / 16.0f);
        if (dx * dx + dz * dz > 32.0f) continue;
        float yaw = (float)o->yaw * (1.0f / 8192.0f) + (g->reverse ? MJ_PI : 0), s = sinf(yaw), c = cosf(yaw);
        float f = dx * s + dz * c, l = dx * c - dz * s;
        if (mj_abs(l) > 3.2f || f < -4.5f || f > 4.5f) continue;
        *h = -0.10f + (f + 4.5f) * (2.0f / 9.0f) + sea_height(g->sea, x - dx, z - dz, NULL, NULL) * 0.85f;
        *ux = s;
        *uz = c;
        *along = f;
        *across = l;
        return true;
    }
    return false;
}

static void hit(game_t *g, int i, float nx, float nz, float deep, float bounce)
{
    /* the normal points out of what it hit */
    racer_t *r = &g->r[i];
    r->pos.x += nx * deep;
    r->pos.z += nz * deep;
    float vn = r->vel.x * nx + r->vel.z * nz;
    if (vn >= 0) return;
    r->vel.x -= nx * vn * (1.0f + bounce);
    r->vel.z -= nz * vn * (1.0f + bounce);
    float k = mj_clamp(1.0f + vn * 0.035f, 0.35f, 1.0f);
    r->vel.x *= k;
    r->vel.z *= k;
    if (vn < -3.0f) {
        /* the nose is thrown off the wall */
        float s = sinf(r->yaw) * nz - cosf(r->yaw) * nx;
        r->yawv += (s > 0 ? -1.0f : 1.0f) * mj_min(-vn * 0.12f, 1.8f);
        r->rollv += (s > 0 ? 1.0f : -1.0f) * 2.0f;
        r->stun = mj_max(r->stun, mj_min(-vn * 0.045f, 0.9f));
        if (i == g->me) g->ev |= vn < -8.0f ? EV_CRASH : EV_BUMP;
    }
}

static void walls(game_t *g, int i)
{
    racer_t *r = &g->r[i];
    const craft_t *c = &g_craft[r->craft];
    /* the shore */
    float gr = world_height(g->w, r->pos.x, r->pos.z);
    if (gr > SHORE) {
        const float e = 2.0f;
        float gx = world_height(g->w, r->pos.x + e, r->pos.z) - world_height(g->w, r->pos.x - e, r->pos.z);
        float gz = world_height(g->w, r->pos.x, r->pos.z + e) - world_height(g->w, r->pos.x, r->pos.z - e);
        float len = gx * gx + gz * gz;
        if (len > 1e-6f) {
            float k = mj_rsqrt(len);
            float slope = len * k / (2 * e);
            hit(g, i, -gx * k, -gz * k, mj_clamp((gr - SHORE) / mj_max(slope, 0.12f), 0, 0.6f), slope > 0.5f ? 0.35f : 0.05f);
            /* sand brakes */
            r->vel.x *= 0.96f;
            r->vel.z *= 0.96f;
        }
    }
    for (int k = 0; k < g->w->ncol; k++) {
        const wcol_t *o = &g->w->col[k];
        float x0 = (float)o->x0 * (1.0f / 16.0f), z0 = (float)o->z0 * (1.0f / 16.0f);
        float dx = (float)(o->x1 - o->x0) * (1.0f / 16.0f), dz = (float)(o->z1 - o->z0) * (1.0f / 16.0f);
        float px = r->pos.x - x0, pz = r->pos.z - z0;
        float rad = (float)o->r * (1.0f / 16.0f) + c->half;
        /* far from both ends: out at once */
        float reach = rad + mj_abs(dx) + mj_abs(dz);
        if (px > reach || px < -reach || pz > reach || pz < -reach) continue;
        float l2 = dx * dx + dz * dz;
        float t = l2 > 0.01f ? mj_clamp((px * dx + pz * dz) / l2, 0, 1) : 0;
        px -= dx * t;
        pz -= dz * t;
        float d2 = px * px + pz * pz;
        if (d2 >= rad * rad || r->pos.y > (float)o->top * (1.0f / 16.0f) + 0.1f) continue;
        float id = mj_rsqrt(d2 + 1e-6f), d = d2 * id;
        hit(g, i, px * id, pz * id, rad - d, 0.35f);
    }
    /* the buoys are soft */
    for (int k = 0; k < g->w->nbuoy; k++) {
        float px = r->pos.x - (float)g->w->buoy[k].x * (1.0f / 16.0f), pz = r->pos.z - (float)g->w->buoy[k].z * (1.0f / 16.0f);
        float rad = 0.8f + c->half, d2 = px * px + pz * pz;
        if (d2 >= rad * rad || r->pos.y > 1.5f) continue;
        float id = mj_rsqrt(d2 + 1e-6f);
        hit(g, i, px * id, pz * id, (rad - d2 * id) * 0.5f, 0);
    }
    /* the end of the world: the open sea turns one round */
    const float lim = 496.0f;
    if (r->pos.x > lim) hit(g, i, -1, 0, r->pos.x - lim, 0);
    if (r->pos.x < -lim) hit(g, i, 1, 0, -lim - r->pos.x, 0);
    if (r->pos.z > lim) hit(g, i, 0, -1, r->pos.z - lim, 0);
    if (r->pos.z < -lim) hit(g, i, 0, 1, -lim - r->pos.z, 0);
}

static void body(game_t *g, int i, float dt)
{
    racer_t *r = &g->r[i];
    const craft_t *c = &g_craft[r->craft];
    float fx = sinf(r->yaw), fz = cosf(r->yaw), rx = fz, rz = -fx;
    float sx, sz;
    float hc = sea_height(g->sea, r->pos.x, r->pos.z, &sx, &sz);
    /* the hull reads the water at its bow and stern: short waves average out */
    float hb = sea_height(g->sea, r->pos.x + fx * c->bow, r->pos.z + fz * c->bow, NULL, NULL);
    float hs = sea_height(g->sea, r->pos.x - fx * c->bow, r->pos.z - fz * c->bow, NULL, NULL);
    float h = hc * 0.4f + (hb + hs) * 0.3f;
    float wp = (hb - hs) / (2.0f * c->bow), wr = -(sx * rx + sz * rz);
    float rh, ux, uz, ra, rl;
    bool ramp = ramp_at(g, r->pos.x, r->pos.z, &rh, &ux, &uz, &ra, &rl);
    if (ramp && r->pos.y < rh - 1.0f) {
        /* under its deck: out by the nearer way, its side or its tall end,
         * losing only the speed that went into it */
        float nx = ux, nz = uz, deep = 4.5f - ra;
        if (3.2f - mj_abs(rl) < deep) {
            float k = rl < 0 ? -1.0f : 1.0f;
            nx = uz * k;
            nz = -ux * k;
            deep = 3.2f - mj_abs(rl);
        }
        float into = r->vel.x * nx + r->vel.z * nz;
        if (into < 0) {
            r->vel.x -= nx * into * 1.2f;
            r->vel.z -= nz * into * 1.2f;
        }
        r->pos.x += nx * mj_min(deep, 14.0f * dt);
        r->pos.z += nz * mj_min(deep, 14.0f * dt);
        ramp = false;
    }
    r->wy = h;

    float vf = r->vel.x * fx + r->vel.z * fz, vl = r->vel.x * rx + r->vel.z * rz;
    float v01 = mj_clamp(mj_abs(vf) / c->vmax, 0, 1.3f);
    /* the faster, the higher it rides */
    float draft = 0.10f - 0.13f * v01;
    float sink = (h - draft) - r->pos.y;            /* > 0: deeper than it floats */
    bool wet = sink > -0.16f;
    r->splash = 0;
    if (ramp) {
        if (r->pos.y < rh + 0.03f) {
            float up = (r->vel.x * ux + r->vel.z * uz) * (2.0f / 9.0f);
            r->pos.y = rh;
            r->vel.y = mj_max(r->vel.y, up);
            r->vel.x -= ux * G * 0.2f * dt;         /* and it slides back down */
            r->vel.z -= uz * G * 0.2f * dt;
            wp = (2.0f / 9.0f) * (ux * fx + uz * fz);
            wr = -(2.0f / 9.0f) * (ux * rx + uz * rz);
            wet = true;
            sink = 0;
        }
    }
    if (wet && !ramp) {
        float vh = (hb - hs) * 0.5f / c->bow * vf;  /* the water rises under who runs into it */
        float rel = r->vel.y - vh;
        if (r->air > 0.28f && r->vel.y < -1.5f) {
            r->splash = -rel;
            if (i == g->me) g->ev |= EV_LAND | (rel < -5.0f ? EV_SPLASH : 0);
            /* landing flat keeps the speed; nose first does not */
            float bad = mj_clamp(mj_abs(r->pitch - wp) * 0.9f + mj_abs(r->roll) * 0.5f, 0, 0.6f);
            r->vel.x *= 1.0f - bad * 0.7f;
            r->vel.z *= 1.0f - bad * 0.7f;
        }
        float a = sink > 0 ? sink * 60.0f : sink * 34.0f;
        if (a > 42.0f) a = 42.0f;
        r->vel.y += (a - rel * (rel < 0 ? 7.5f : 4.5f)) * dt;
        r->wet = mj_clamp(0.55f + sink * 2.0f, 0.15f, 1.0f);
        r->air = 0;
    } else if (!wet) {
        r->vel.y -= G * dt;
        if (r->air == 0 && i == g->me && r->vel.y > 1.8f && r->speed > 9.0f) g->ev |= EV_JUMP;
        r->air += dt;
        r->wet = 0;
        if (i == g->me && r->air > g->air_best) g->air_best = r->air;
        if (r->air > 0.35f) r->turbo = mj_min(r->turbo + 0.10f * dt, 1.0f);
    } else {
        r->air = 0;
        r->wet = 0.3f;
    }
    float bite = wet ? 1.0f : 0.06f;

    /* the controls */
    if (r->stun > 0) r->stun -= dt;
    if (r->weak > 0) r->weak -= dt;
    float gas = r->in_gas, steer = r->in_steer;
    if (g->t < 0 || r->waiting) gas = 0;
    if (r->stun > 0) gas *= 0.25f;
    r->steer += (steer - r->steer) * mj_min(dt * 9.0f, 1.0f);
    r->gas += (gas - r->gas) * mj_min(dt * 6.0f, 1.0f);
    r->boosting = r->in_turbo && r->turbo > 0.01f && r->gas > 0.3f && r->weak <= 0;
    if (r->boosting) {
        r->turbo -= dt * 0.24f;
        if (r->turbo < 0) r->turbo = 0;
    }
    if (g->mode == GM_FREE) r->turbo = mj_min(r->turbo + dt * 0.05f, 1.0f);
    float vmax = c->vmax * (r->boosting ? 1.24f : 1.0f) * (r->weak > 0 ? 0.62f : 1.0f);
    float push = c->acc * (r->boosting ? 1.6f : 1.0f);
    /* thrust falls and drag grows with the speed: they meet at vmax */
    float q = vf / vmax;
    float acc = r->gas * push * (1.0f - 0.35f * mj_clamp(q, 0, 1)) - (vf > 0 ? 0.65f : -0.65f) * push * q * q;
    acc -= vf * 0.10f * (1.0f - r->gas);
    acc -= wp * G * 0.35f;
    if (r->in_brake > 0) acc -= r->in_brake * (vf > -4.0f ? 9.0f : 0);
    vf += acc * bite * dt;
    /* the grip of the hull: it slides when asked to turn a lot, fast */
    float grip = c->grip * (1.0f - 0.55f * mj_abs(r->steer) * v01) * (0.6f + 0.4f * r->gas);
    float lose = vl * mj_min(grip * bite * dt, 1.0f);
    vl -= lose;
    vf += mj_abs(lose) * 0.30f * (vf > 0 ? 1 : -1);  /* part of the slide becomes way */
    /* the jet steers: without gas there is little to steer with */
    float auth = (0.42f + 0.58f * r->gas) * mj_smooth(0, 5.0f, mj_abs(vf) + r->gas * 3.0f);
    float want = r->steer * c->turn * auth * (1.0f - 0.32f * mj_clamp(v01, 0, 1)) * (vf < -0.5f ? -0.6f : 1.0f);
    if (r->in_brake > 0 && vf > 6.0f) want *= 1.25f;
    r->yawv += (want - r->yawv) * mj_min((wet ? 5.5f : 0.5f) * dt, 1.0f);
    r->yaw = mj_wrap(r->yaw + r->yawv * dt);
    r->vel.x = fx * vf + rx * vl;
    r->vel.z = fz * vf + rz * vl;
    r->speed = vf;
    r->slip = vl;

    /* attitude */
    float tp = wet ? wp + 0.03f + 0.09f * r->gas * (1.0f - mj_clamp(v01, 0, 1) * 0.6f) + (r->boosting ? 0.05f : 0) - r->in_brake * 0.05f
                   : mj_clamp(r->vel.y / (mj_abs(vf) + 6.0f), -0.5f, 0.45f);
    float tr = r->steer * 0.52f * mj_clamp(v01 * 1.5f, 0.15f, 1.0f) + (wet ? wr * 0.8f : 0);
    float ks = wet ? 60.0f : 9.0f, kd = wet ? 9.0f : 3.5f;
    r->pitchv += ((tp - r->pitch) * ks - r->pitchv * kd) * dt;
    r->rollv += ((tr - r->roll) * ks - r->rollv * kd) * dt;
    r->pitch = mj_clamp(r->pitch + r->pitchv * dt, -0.8f, 0.8f);
    r->roll = mj_clamp(r->roll + r->rollv * dt, -0.9f, 0.9f);

    r->pos = v3_add(r->pos, v3_mul(r->vel, dt));
    walls(g, i);

    /* the rider: into the bend, up on the jumps, down at full speed */
    float k = mj_min(dt * 7.0f, 1.0f);
    r->lean += (r->steer * mj_clamp(0.35f + v01, 0, 1) - r->lean) * k;
    float st = r->air > 0.12f || (ramp && vf > 8.0f) ? 1.0f : mj_clamp(mj_abs(wp) * 1.3f * v01, 0, 0.4f);
    r->stand += (st - r->stand) * k;
    float tu = r->boosting ? 1.0f : (v01 > 0.85f ? 0.45f : 0);
    r->tuck += (tu * (1.0f - r->stand) - r->tuck) * k * 0.6f;
}

/* the other watch's ski: it goes on as it was going, pulled to where it said */
static void remote(game_t *g, racer_t *r, float dt)
{
    r->net_age += dt;
    v3 p = v3_add(r->net_pos, v3_mul(r->net_vel, mj_min(r->net_age, 0.6f)));
    float k = mj_min(dt * 6.0f, 1.0f);
    float dx = p.x - r->pos.x, dz = p.z - r->pos.z;
    if (dx * dx + dz * dz > 900.0f) k = 1;
    r->pos.x += r->net_vel.x * dt + dx * k;
    r->pos.z += r->net_vel.z * dt + dz * k;
    r->vel = r->net_vel;
    float ey = mj_wrap(r->net_yaw - r->yaw);
    r->yaw = mj_wrap(r->yaw + ey * k);
    r->speed = sqrtf(r->vel.x * r->vel.x + r->vel.z * r->vel.z);
    float sx, sz, h = sea_height(g->sea, r->pos.x, r->pos.z, &sx, &sz);
    float fx = sinf(r->yaw), fz = cosf(r->yaw);
    float y = mj_max(p.y, h);                       /* its waves are its own: over ours */
    r->air = y > h + 0.5f ? r->air + dt : 0;
    r->pos.y += (y - r->pos.y) * mj_min(dt * 10.0f, 1.0f);
    r->pitch += ((sx * fx + sz * fz) * 0.7f + 0.05f - r->pitch) * k;
    r->roll += (mj_clamp(ey * 2.0f, -0.5f, 0.5f) + r->steer * 0.4f - r->roll) * k;
    r->lean += (r->steer - r->lean) * k;
    r->wet = r->air > 0 ? 0 : 0.6f;
}

static void contacts(game_t *g)
{
    for (int i = 0; i < g->n; i++) {
        for (int j = i + 1; j < g->n; j++) {
            racer_t *a = &g->r[i], *b = &g->r[j];
            if (!a->on || !b->on) continue;
            if (a->waiting || b->waiting) continue;
            float dx = b->pos.x - a->pos.x, dz = b->pos.z - a->pos.z;
            float rad = (g_craft[a->craft].bow + g_craft[b->craft].bow) * 0.58f;
            float d2 = dx * dx + dz * dz;
            if (d2 > rad * rad || mj_abs(a->pos.y - b->pos.y) > 1.1f) continue;
            float id = mj_rsqrt(d2 + 1e-6f), nx = dx * id, nz = dz * id, deep = rad - d2 * id;
            float ma = g_craft[a->craft].mass, mb = g_craft[b->craft].mass, im = 1.0f / (ma + mb);
            float ka = b->remote ? 1.0f : mb * im, kb = a->remote ? 1.0f : ma * im;
            if (!a->remote) a->pos.x -= nx * deep * ka, a->pos.z -= nz * deep * ka;
            if (!b->remote) b->pos.x += nx * deep * kb, b->pos.z += nz * deep * kb;
            float vn = (b->vel.x - a->vel.x) * nx + (b->vel.z - a->vel.z) * nz;
            if (vn >= 0) continue;
            float p = -vn * 1.25f;
            if (!a->remote) a->vel.x -= nx * p * ka, a->vel.z -= nz * p * ka;
            if (!b->remote) b->vel.x += nx * p * kb, b->vel.z += nz * p * kb;
            if ((i == g->me || j == g->me) && vn < -1.5f) g->ev |= EV_BUMP;
        }
    }
}

/* ---- what each hull does to the water ---- */

static void wakes(game_t *g, float dt)
{
    for (int i = 0; i < g->n; i++) {
        racer_t *r = &g->r[i];
        if (!r->on) continue;
        float fx = sinf(r->yaw), fz = cosf(r->yaw);
        float v = mj_abs(r->speed);
        const craft_t *c = &g_craft[r->craft];
        if (r->splash > 1.5f) {
            sea_push(g->sea, r->pos.x, r->pos.z, 1.7f, -mj_min(r->splash, 9.0f) * 0.55f);
            sea_foam(g->sea, r->pos.x, r->pos.z, 1.2f + r->splash * 0.12f, 255);
        }
        if (r->wet <= 0 || v < 1.0f) continue;
        float k = mj_min(v * (1.0f / 14.0f), 1.0f);
        /* the hull digs a trough at the stern and lifts the water by its bow */
        sea_push(g->sea, r->pos.x - fx * c->bow * 0.7f, r->pos.z - fz * c->bow * 0.7f, 1.1f, -dt * 11.0f * k * r->wet * c->mass);
        sea_push(g->sea, r->pos.x + fx * c->bow * 0.9f, r->pos.z + fz * c->bow * 0.9f, 0.9f, dt * 5.0f * k * r->wet);
        int f = (int)(110.0f + 145.0f * k * (0.4f + 0.6f * r->gas));
        /* between two frames it moves more than a cell: a mark every half metre */
        float step = v * dt;
        int m = (int)(step * 1.6f) + 1;
        for (int q = 0; q < m; q++) {
            float b = c->bow + step * (float)q / (float)m;
            sea_foam(g->sea, r->pos.x - fx * b, r->pos.z - fz * b, 0.55f + 0.25f * k, f > 255 ? 255 : f);
        }
        if (mj_abs(r->slip) > 2.0f) {
            float s = r->slip > 0 ? 1.0f : -1.0f;
            sea_foam(g->sea, r->pos.x + fz * s * 0.8f, r->pos.z - fx * s * 0.8f, 0.8f, 210);
        }
    }
}

/* ---- the whole ---- */

static void record(game_t *g, float dt)
{
    if (g->mode != GM_TRIAL || !g->rec || g->t < 0 || g->over) return;
    g->rec_acc += dt;
    while (g->rec_acc >= 0.1f && g->nrec < GHOST_MAX) {
        g->rec_acc -= 0.1f;
        const racer_t *r = &g->r[g->me];
        ghost_s *s = &g->rec[g->nrec++];
        s->x = (int16_t)(int)(r->pos.x * 32.0f);
        s->z = (int16_t)(int)(r->pos.z * 32.0f);
        s->yaw = (int16_t)(int)(r->yaw * 8192.0f);
        s->roll = (int8_t)(int)(r->roll * 100.0f);
        s->pitch = (int8_t)(int)(r->pitch * 100.0f);
    }
}

bool game_ghost_at(const game_t *g, v3 *pos, float *yaw, float *pitch, float *roll)
{
    if (g->mode != GM_TRIAL || !g->ghost_on || !g->ghost || g->nghost < 2) return false;
    float t = mj_max(g->t, 0) * 10.0f;
    int i = (int)t;
    if (i >= g->nghost - 1) return false;
    float k = t - (float)i;
    const ghost_s *a = &g->ghost[i], *b = a + 1;
    pos->x = mj_lerp(a->x, b->x, k) * (1.0f / 32.0f);
    pos->z = mj_lerp(a->z, b->z, k) * (1.0f / 32.0f);
    pos->y = sea_height(g->sea, pos->x, pos->z, NULL, NULL);
    float y0 = (float)a->yaw * (1.0f / 8192.0f);
    *yaw = y0 + mj_wrap((float)b->yaw * (1.0f / 8192.0f) - y0) * k;
    *roll = mj_lerp(a->roll, b->roll, k) * 0.01f;
    *pitch = mj_lerp(a->pitch, b->pitch, k) * 0.01f;
    return true;
}

int game_place(const game_t *g, int *of)
{
    const racer_t *m = &g->r[g->me];
    int p = 1, n = 0;
    for (int i = 0; i < g->n; i++) {
        const racer_t *r = &g->r[i];
        if (!r->on || r->waiting || r->coast > 0) continue;
        n++;
        if (i == g->me) continue;
        if (r->done && m->done ? r->time < m->time : (r->done || (!m->done && r->prog > m->prog))) p++;
    }
    if (of) *of = n;
    return p;
}

void game_step(game_t *g, float dt)
{
    float left = mj_min(dt, 0.12f);
    racer_t *m = &g->r[g->me];
    sea_step(g->sea, left, m->pos.x + m->vel.x * 0.5f, m->pos.z + m->vel.z * 0.5f);
    float whole = left;
    float splash[GM_MAXR] = { 0 };
    int was = game_place(g, NULL);
    while (left > 1e-4f) {
        float h = left > SUB * 1.5f ? SUB : left;
        left -= h;
        g->t += h;
        if (g->t < 0 && g->mode != GM_FREE) {
            int c = (int)(-g->t) + 1;
            if (c < g->count) {
                g->count = c;
                if (c <= 3) g->ev |= EV_COUNT;
            }
        } else if (g->count) {
            g->count = 0;
            if (g->mode != GM_FREE) g->ev |= EV_GO;
            for (int i = 0; i < g->n; i++) g->r[i].lap_t0 = 0;
        }
        bool turbo = g->r[g->me].boosting;
        for (int i = 0; i < g->n; i++) {
            racer_t *r = &g->r[i];
            if (!r->on) continue;
            if (r->remote) {
                remote(g, r, h);
            } else {
                if (r->ai || r->done || (i == g->me && g->over)) game_pilot(g, i, h);
                body(g, i, h);
                if (r->splash > splash[i]) splash[i] = r->splash;
            }
            if (r->waiting) {
                /* it holds its place against the waves */
                r->vel.x *= 0.9f;
                r->vel.z *= 0.9f;
                continue;
            }
            if (r->coast > 0) {
                r->coast += h;
                if (r->coast > 7.0f) {
                    if (g->leg[r->team] + 1 < GM_LEGS) {
                        r->coast = 0;
                        r->waiting = true;
                        r->ai = r->team != 0;
                        place_at(g, r, -1, -9.0f + (float)r->team * 5.0f + 1.7f);
                    } else {
                        r->on = false;
                    }
                }
                continue;
            }
            if (g->t >= 0) race_rules(g, i, h);
        }
        if (g->r[g->me].boosting && !turbo) g->ev |= EV_TURBO;
        contacts(g);
        if (g->mode == GM_GATES && g->t > 0 && !g->over) {
            float b = g->tleft;
            g->tleft -= h;
            if (b > 5.0f && g->tleft <= 5.0f) g->ev |= EV_LOW;
            if (g->tleft <= 0) {
                g->tleft = 0;
                g->ev |= EV_TIMEUP;
                g->over = true;
            }
        }
        if (g->r[g->me].done) g->over = true;
        if (g->over) g->over_t += h;
    }
    for (int i = 0; i < g->n; i++) g->r[i].splash = splash[i];
    if (g->mode == GM_RACE || g->mode == GM_RELAY) {
        int now = game_place(g, NULL);
        if (now < was && g->t > 4.0f && !g->over) g->ev |= EV_PASS;
    }
    wakes(g, whole);
    record(g, whole);
}
