/*
 * ESPECTROS - the game (see es_game.h)
 */
#include "es_game.h"

#include <string.h>

#define RET_ANG      (6.0f * ES_DEG)    /* the reticle's radius as an angle */
#define LOCK_KEEP    (3.0f * RET_ANG)   /* easy: how far the lock stretches */
#define LOCK_GRACE   0.7f               /* easy: and how long it survives beyond */
#define SHY_RANGE    (22.0f * ES_DEG)
#define STILL_DPS    10.0f
#define APPEAR_S     0.6f
#define CAUGHT_S     0.5f
#define ESCAPE_S     1.0f
#define INTRO_S      2.4f
#define CLEAR_S      3.0f
#define BREAK_S      1.2f
#define END_S        2.6f
#define SEAT_AZ      (80.0f * ES_DEG)   /* where they are born, sitting */
#define SEAT_AZ_MAX  (98.0f * ES_DEG)   /* where they may wander to */

static const int VALUE[GT_N] = { 100, 150, 150, 200, 500 };

static void ev(es_game_t *g, int e, int arg)
{
    uint32_t h = g->ev_head;
    g->ev[h % ES_EV_Q] = (uint8_t)e;
    g->ev_arg[h % ES_EV_Q] = (uint8_t)arg;
    g->ev_head = h + 1;
}

static void banner(es_game_t *g, int b, int n)
{
    g->banner = b;
    g->banner_n = n;
    g->banner_t = 0;
}

static void hint(es_game_t *g, int h, bool once)
{
    if (once && g->hinted[h]) return;
    g->hinted[h] = true;
    g->hint = h;
    g->hint_t = 0;
}

float es_hold_time(const es_game_t *g, int type)
{
    if (g->diff == ES_DIFF_EASY) return type == GT_BIG ? 1.5f : 0.0f;
    return type == GT_BIG ? 3.0f : 1.0f;
}

/* -------------------------------------------------------------------------- */
/* The band where they live                                                    */
/* -------------------------------------------------------------------------- */

static float el_lo(const es_game_t *g) { return es_clampf(g->el0 - 25.0f * ES_DEG, -80.0f * ES_DEG, 60.0f * ES_DEG); }
static float el_hi(const es_game_t *g) { return es_clampf(g->el0 + 40.0f * ES_DEG, -50.0f * ES_DEG, 80.0f * ES_DEG); }

/* keeps a ghost inside its band; true if it had to */
static bool keep_in(const es_game_t *g, es_ghost_t *o)
{
    float az = es_az(o->dir), el = es_el(o->dir);
    bool hit = false;
    float lo = el_lo(g), hi = el_hi(g);
    if (el < lo) {
        el = lo;
        hit = true;
    } else if (el > hi) {
        el = hi;
        hit = true;
    }
    if (g->mode == ES_MODE_SEAT && fabsf(az) > SEAT_AZ_MAX) {
        az = az > 0 ? SEAT_AZ_MAX : -SEAT_AZ_MAX;
        hit = true;
    }
    if (hit) o->dir = es_dir(az, el);
    return hit;
}

static es_v3 tangent(es_v3 dir, es_v3 v)
{
    return es_sub(v, es_scale(dir, es_dot(v, dir)));
}

static es_v3 random_tangent(es_game_t *g, es_v3 dir)
{
    es_v3 r = es_v3_make(es_randr(&g->rng, -1, 1), es_randr(&g->rng, -1, 1), es_randr(&g->rng, -0.5f, 0.5f));
    return es_norm(tangent(dir, r));
}

/* -------------------------------------------------------------------------- */
/* Spawning                                                                    */
/* -------------------------------------------------------------------------- */

static int live_count(const es_game_t *g, bool with_big)
{
    int n = 0;
    for (int i = 0; i < ES_MAX_GHOSTS; i++) {
        const es_ghost_t *o = &g->g[i];
        if ((o->state == GS_APPEAR || o->state == GS_LIVE) && (with_big || o->type != GT_BIG)) n++;
    }
    return n;
}

static float speed_scale(const es_game_t *g)
{
    int k = g->kind == ES_KIND_LEVELS ? g->level : g->wave;
    return 1.0f + 0.1f * (float)(k > 12 ? 12 : k - 1);
}

static int new_type(es_game_t *g)
{
    int k = g->kind == ES_KIND_LEVELS ? g->level : g->wave;
    int avail = k < 4 ? k : 4;                      /* common, shy, blink, still */
    /* a level that brings a new kind starts with two of it */
    if (k >= 2 && k <= 4 && g->spawned_round < 2) return k - 1;
    /* the common one thins out as the levels go up */
    int w[4] = { 6 - (k - 1 > 4 ? 4 : k - 1), 3, 3, 3 };
    int tot = 0;
    for (int i = 0; i < avail; i++) tot += w[i];
    int r = (int)(es_rand(&g->rng) % (uint32_t)tot);
    for (int i = 0; i < avail; i++) {
        if (r < w[i]) return i;
        r -= w[i];
    }
    return GT_COMMON;
}

static void spawn(es_game_t *g, int type, const es_view_t *v)
{
    int slot = -1;
    for (int i = 0; i < ES_MAX_GHOSTS; i++)
        if (g->g[i].state == GS_OFF) {
            slot = i;
            break;
        }
    if (slot < 0) return;
    es_ghost_t *o = &g->g[slot];
    memset(o, 0, sizeof(*o));

    /* somewhere away from where the player looks, and from the others */
    es_v3 best = es_dir(0, g->el0);
    float best_score = -1e9f;
    for (int tries = 0; tries < 16; tries++) {
        float az = g->mode == ES_MODE_SEAT ? es_randr(&g->rng, -SEAT_AZ, SEAT_AZ) : es_randr(&g->rng, -ES_PI, ES_PI);
        float el = es_randr(&g->rng, el_lo(g) + 5.0f * ES_DEG, el_hi(g) - 8.0f * ES_DEG);
        if (type == GT_BIG) el = es_clampf(g->el0 + 10.0f * ES_DEG, el_lo(g), el_hi(g));
        es_v3 d = es_dir(az, el);
        float from_view = acosf(es_clampf(es_dot(d, v->d), -1, 1));
        float from_others = ES_PI;
        for (int i = 0; i < ES_MAX_GHOSTS; i++) {
            const es_ghost_t *b = &g->g[i];
            if (i == slot || b->state == GS_OFF) continue;
            float a = acosf(es_clampf(es_dot(d, b->dir), -1, 1));
            if (a < from_others) from_others = a;
        }
        /* not on top of the reticle, not too far either the first times */
        float s = (from_view > 28.0f * ES_DEG ? 1.0f : -2.0f) + (from_others > 22.0f * ES_DEG ? 1.0f : -1.0f) +
                  es_randf(&g->rng) * 0.5f;
        if (s > best_score) {
            best_score = s;
            best = d;
        }
    }
    o->dir = best;
    o->wander = random_tangent(g, o->dir);
    o->state = GS_APPEAR;
    o->type = (uint8_t)type;
    o->dist = type == GT_BIG ? 7.5f : es_randr(&g->rng, 4.5f, 8.5f);
    o->size = type == GT_BIG ? 6.0f : 2.6f;
    o->phase = es_randr(&g->rng, 0, 10);
    o->vis = type == GT_STILL ? 0.0f : 1.0f;
    o->energy = 1.0f;
    if (g->kind == ES_KIND_ENDLESS) {
        float life = 16.0f - 0.9f * (float)(g->wave - 1);
        if (life < 7.0f) life = 7.0f;
        o->life = type == GT_BIG ? 22.0f : life;
        if (type == GT_STILL) o->life += 3.0f;     /* it takes stopping */
    }
    g->spawned_round++;
}

/* -------------------------------------------------------------------------- */
/* Rounds and waves                                                            */
/* -------------------------------------------------------------------------- */

static int level_quota(int level) { return level + 4 > 10 ? 10 : level + 4; }
static float level_time(int level) { float t = 55.0f + 5.0f * (float)level; return t > 90.0f ? 90.0f : t; }
static int level_alive(int level) { int n = 3 + (level - 1) / 2; return n > 5 ? 5 : n; }
static int wave_count(int wave) { return 3 + wave > 12 ? 12 : 3 + wave; }
static float wave_interval(int wave) { float t = 3.4f - 0.3f * (float)(wave - 1); return t < 0.8f ? 0.8f : t; }

static void phase(es_game_t *g, int s)
{
    g->state = s;
    g->t = 0;
}

static void round_start(es_game_t *g)
{
    for (int i = 0; i < ES_MAX_GHOSTS; i++) g->g[i].state = GS_OFF;
    g->lock = -1;
    g->target = -1;
    g->charge = 0;
    g->caught_round = 0;
    g->spawned_round = 0;
    g->big_out = false;
    memset(g->tick_done, 0, sizeof g->tick_done);
    if (g->kind == ES_KIND_LEVELS) {
        g->quota = level_quota(g->level);
        g->time_left = level_time(g->level);
        banner(g, BN_LEVEL, g->level);
    } else {
        g->to_spawn = wave_count(g->wave);
        banner(g, BN_WAVE, g->wave);
    }
    ev(g, EV_ROUND, 0);
    phase(g, GM_INTRO);
}

void es_game_new(es_game_t *g, int kind, int mode, int diff, int first, uint32_t seed)
{
    memset(g, 0, sizeof(*g));
    g->kind = kind;
    g->mode = mode;
    g->diff = diff;
    g->rng = seed ? seed : 0x1234567u;
    g->level = first > 0 ? first : 1;
    g->wave = first > 0 ? first : 1;
    g->escapes_max = 5;
    g->lock = g->target = g->nearest = -1;
    round_start(g);
}

void es_game_demo(es_game_t *g, const es_view_t *v)
{
    memset(g, 0, sizeof(*g));
    g->state = GM_DEMO;
    g->rng = 77;
    g->lock = g->target = g->nearest = -1;
    g->el0 = es_el(v->d);
    /* a few posed in front: three kinds, and the big one further back */
    static const struct { int type; float x, y, dist; } POSE[] = {
        { GT_COMMON, -0.30f, 0.10f, 4.6f },
        { GT_SHY, 0.34f, -0.18f, 5.4f },
        { GT_BLINK, 0.08f, 0.40f, 7.5f },
        { GT_BIG, -0.05f, -0.10f, 15.0f },
    };
    for (int i = 0; i < (int)(sizeof POSE / sizeof POSE[0]); i++) {
        es_ghost_t *o = &g->g[i];
        o->state = GS_LIVE;
        o->type = (uint8_t)POSE[i].type;
        o->dir = es_norm(es_add(v->d, es_add(es_scale(v->r, POSE[i].x), es_scale(v->u, POSE[i].y))));
        o->dist = POSE[i].dist;
        o->size = o->type == GT_BIG ? 6.0f : 2.6f;
        o->phase = (float)i * 1.7f;
        o->vis = 1.0f;
    }
}

/* -------------------------------------------------------------------------- */
/* The ghosts                                                                  */
/* -------------------------------------------------------------------------- */

static float body_ang(const es_ghost_t *o) { return atan2f(o->size * 0.21f, o->dist);   /* the body is ~0.4 of the sprite */ }

static void catch_it(es_game_t *g, int i, const es_view_t *v)
{
    es_ghost_t *o = &g->g[i];
    float sx = ES_CX, sy = ES_CY, z = 1;
    es_v3 p = es_scale(o->dir, o->dist);
    if (!es_project(v, p, &sx, &sy, &z)) {
        sx = ES_CX;
        sy = ES_CY;
    }
    o->csx = sx - ES_CX;
    o->csy = sy - ES_CY;
    o->cs = ES_FOCAL * o->size / (z > 0.5f ? z : 0.5f);
    o->state = GS_CAUGHT;
    o->t = 0;
    g->score += VALUE[o->type];
    g->caught_total++;
    g->caught_round++;
    g->gulp = 1.0f;
    if (g->lock == i) g->lock = -1;
    ev(g, EV_CATCH, o->type);
    if (g->hint == HN_TAP || g->hint == HN_HOLD || g->hint == HN_FINGER) g->hint = HN_NONE;
}

static void ghost_step(es_game_t *g, es_ghost_t *o, const es_view_t *v, float dt, bool frozen)
{
    o->t += dt;
    o->phase += dt;
    if (o->state == GS_CAUGHT) {
        if (o->t >= CAUGHT_S) o->state = GS_OFF;
        return;
    }
    if (o->state == GS_ESCAPE) {
        o->dist += dt * 9.0f;
        if (o->t >= ESCAPE_S) o->state = GS_OFF;
        return;
    }
    if (o->state == GS_APPEAR && o->t >= APPEAR_S) {
        o->state = GS_LIVE;
        o->t = 0;
    }
    o->ang = acosf(es_clampf(es_dot(o->dir, v->d), -1, 1));
    if (frozen) return;

    /* the drift: slow, along a tangent that turns now and then */
    float sp = (o->type == GT_BIG ? 1.5f : 3.0f) * ES_DEG * speed_scale(g);
    es_v3 nudge = random_tangent(g, o->dir);
    o->wander = es_norm(tangent(o->dir, es_add(o->wander, es_scale(nudge, dt * 0.8f))));
    es_v3 move = es_scale(o->wander, sp * dt);

    switch (o->type) {
    case GT_SHY:
        if (o->rest > 0) {
            o->rest -= dt;
            if (o->rest <= 0) o->energy = 1.0f;
        } else if (o->ang < SHY_RANGE && o->state == GS_LIVE) {
            /* away from the middle of the screen, as fast as it can */
            es_v3 away = tangent(o->dir, es_sub(o->dir, es_scale(v->d, es_dot(o->dir, v->d))));
            if (es_len(away) < 1e-4f) away = o->wander;
            away = es_norm(away);
            float fs = (8.0f + 30.0f * o->energy) * ES_DEG * speed_scale(g);
            move = es_add(move, es_scale(away, fs * dt));
            o->energy -= dt / 2.4f;
            if (o->energy <= 0) {
                o->energy = 0;
                o->rest = 2.5f;                     /* tired: it lets you */
            }
            hint(g, HN_SHY, true);
        } else if (o->energy < 1.0f) {
            o->energy += dt / 4.0f;
            if (o->energy > 1.0f) o->energy = 1.0f;
        }
        break;
    case GT_BLINK: {
        float c = fmodf(o->phase, 2.6f);
        o->vis = c < 1.4f ? 1.0f : c < 1.6f ? 1.0f - (c - 1.4f) / 0.2f : c < 2.4f ? 0.0f : (c - 2.4f) / 0.2f;
        break;
    }
    case GT_STILL:
        if (v->rate < STILL_DPS) o->vis += dt * 0.9f;
        else o->vis -= dt * 2.5f;
        /* the first time one is near and the player will not stop */
        if (o->ang < 35.0f * ES_DEG && o->vis < 0.3f && v->rate > STILL_DPS * 2.0f && g->state == GM_PLAY)
            hint(g, HN_STILL, true);
        o->vis = es_clampf(o->vis, 0, 1);
        move = es_scale(move, 0.5f);
        break;
    default:
        break;
    }
    o->dir = es_norm(es_add(o->dir, move));
    if (keep_in(g, o)) o->wander = es_scale(o->wander, -1.0f);

    if (o->life > 0 && g->state == GM_PLAY) {
        o->age += dt;
        if (o->age >= o->life) {
            o->state = GS_ESCAPE;
            o->t = 0;
            g->escaped++;
            ev(g, EV_ESCAPE, o->type);
            hint(g, HN_ESCAPED, false);
            if (g->lock >= 0 && &g->g[g->lock] == o) g->lock = -1;
        }
    }
}

static float shown(const es_ghost_t *o)
{
    float a = o->state == GS_APPEAR ? o->t / APPEAR_S : 1.0f;
    return a * o->vis;
}

static bool catchable(const es_ghost_t *o, float need)
{
    return (o->state == GS_LIVE || (o->state == GS_APPEAR && o->t > APPEAR_S * 0.5f)) && shown(o) >= need;
}

/* -------------------------------------------------------------------------- */
/* Aiming and catching                                                         */
/* -------------------------------------------------------------------------- */

static void aim(es_game_t *g, const es_input_t *in, float dt, uint32_t new_taps)
{
    const es_view_t *v = &in->view;
    /* the ghost under the reticle */
    int t = -1;
    float tb = 1e9f;
    for (int i = 0; i < ES_MAX_GHOSTS; i++) {
        es_ghost_t *o = &g->g[i];
        if (!catchable(o, 0.5f)) continue;
        float ba = body_ang(o);
        if (o->ang < RET_ANG + ba * 0.6f && o->ang - ba < tb) {
            tb = o->ang - ba;
            t = i;
        }
    }
    g->target = t;

    if (g->diff == ES_DIFF_EASY) {
        if (g->lock >= 0) {
            es_ghost_t *o = &g->g[g->lock];
            if (!catchable(o, 0.25f)) {
                g->lock = -1;
            } else if (o->ang < LOCK_KEEP + body_ang(o)) {
                g->lock_grace = LOCK_GRACE;
            } else {
                g->lock_grace -= dt;
                if (g->lock_grace <= 0) g->lock = -1;
            }
        }
        if (t >= 0 && (g->lock < 0 || (t != g->lock && g->lock_grace < LOCK_GRACE))) {
            if (g->lock != t) ev(g, EV_LOCK, 0);
            g->lock = t;
            g->lock_grace = LOCK_GRACE;
            hint(g, g->g[t].type == GT_BIG ? HN_FINGER : HN_TAP, true);
        }
        int L = g->lock;
        for (int i = 0; i < ES_MAX_GHOSTS; i++) {
            es_ghost_t *o = &g->g[i];
            if (i == L && o->type == GT_BIG && in->finger) {
                o->charge += dt / es_hold_time(g, GT_BIG);
            } else {
                o->charge -= dt * 0.5f;
                if (o->charge < 0) o->charge = 0;
            }
        }
        if (L >= 0 && g->g[L].type == GT_BIG && g->g[L].charge >= 1.0f) {
            catch_it(g, L, v);
        } else if (new_taps) {
            if (L >= 0 && g->g[L].type != GT_BIG) catch_it(g, L, v);
            else if (L < 0) ev(g, EV_MISS, 0);
        }
        g->charge = (L >= 0 && g->g[L].type == GT_BIG) ? g->g[L].charge : 0;
        g->hold_need = es_hold_time(g, GT_BIG);
        return;
    }

    /* normal: the reticle charges whatever it holds */
    for (int i = 0; i < ES_MAX_GHOSTS; i++) {
        es_ghost_t *o = &g->g[i];
        if (i == t) {
            float before = o->charge;
            o->charge += dt / es_hold_time(g, o->type);
            if (before == 0) hint(g, HN_HOLD, true);
        } else {
            o->charge -= dt * 0.6f;
            if (o->charge < 0) o->charge = 0;
        }
    }
    g->charge = t >= 0 ? g->g[t].charge : 0;
    g->hold_need = t >= 0 ? es_hold_time(g, g->g[t].type) : 1.0f;
    if (t >= 0 && g->g[t].charge >= 1.0f) catch_it(g, t, v);
}

static void find_nearest(es_game_t *g)
{
    g->nearest = -1;
    g->nearest_ang = ES_PI;
    for (int i = 0; i < ES_MAX_GHOSTS; i++) {
        es_ghost_t *o = &g->g[i];
        if (o->state != GS_LIVE && o->state != GS_APPEAR) continue;
        if (o->ang < g->nearest_ang) {
            g->nearest_ang = o->ang;
            g->nearest = i;
        }
    }
}

/* -------------------------------------------------------------------------- */
/* The step                                                                    */
/* -------------------------------------------------------------------------- */

void es_game_step(es_game_t *g, const es_input_t *in, float dt)
{
    const es_view_t *v = &in->view;
    if (!g->taps_synced) {
        g->taps_seen = in->taps;
        g->recenters_seen = in->recenters;
        g->taps_synced = true;
    }
    if (in->recenters != g->recenters_seen) {
        g->recenters_seen = in->recenters;
        if (g->state != GM_DEMO && g->state != GM_OVER) hint(g, HN_RECENTER, false);
    }
    uint32_t new_taps = in->taps - g->taps_seen;
    g->taps_seen = in->taps;
    if (g->state == GM_DEMO || g->state == GM_OVER) return;

    g->t += dt;
    g->banner_t += dt;
    g->hint_t += dt;
    if (g->gulp > 0) g->gulp -= dt * 2.5f;

    bool frozen = g->state == GM_END;
    for (int i = 0; i < ES_MAX_GHOSTS; i++)
        if (g->g[i].state != GS_OFF) ghost_step(g, &g->g[i], v, dt, frozen);
    find_nearest(g);

    switch (g->state) {
    case GM_INTRO:
        g->lock = g->target = -1;
        g->charge = 0;
        if (g->t >= INTRO_S) {
            /* the band follows how the watch is held now */
            g->el0 = es_clampf(es_el(v->d), -55.0f * ES_DEG, 25.0f * ES_DEG);
            g->spawn_t = 0;
            phase(g, GM_PLAY);
            if (g->level == 1 && g->wave == 1) hint(g, HN_LOOK, true);
        }
        break;

    case GM_PLAY:
        aim(g, in, dt, new_taps);
        g->spawn_t -= dt;
        if (g->kind == ES_KIND_LEVELS) {
            float before = g->time_left;
            g->time_left -= dt;
            for (int s = 10; s >= 1; s--)
                if (before > (float)s && g->time_left <= (float)s && !g->tick_done[s]) {
                    g->tick_done[s] = true;
                    ev(g, EV_TICK, s);
                }
            if (!g->big_out) {
                if (g->caught_round >= g->quota) {
                    spawn(g, GT_BIG, v);
                    g->big_out = true;
                    banner(g, BN_BIG, 0);
                    ev(g, EV_BIG, 0);
                } else if (g->spawn_t <= 0 && live_count(g, false) < level_alive(g->level) &&
                           g->spawned_round < g->quota) {
                    spawn(g, new_type(g), v);
                    g->spawn_t = g->spawned_round < level_alive(g->level) ? 0.5f : es_randr(&g->rng, 0.8f, 2.0f);
                }
            } else {
                bool big_left = false;
                for (int i = 0; i < ES_MAX_GHOSTS; i++)
                    if (g->g[i].type == GT_BIG && (g->g[i].state == GS_LIVE || g->g[i].state == GS_APPEAR))
                        big_left = true;
                if (!big_left) {
                    int bonus = (int)g->time_left * 10;
                    g->score += bonus;
                    banner(g, BN_CLEAR, bonus);
                    ev(g, EV_CLEAR, 0);
                    phase(g, GM_CLEAR);
                    break;
                }
            }
            if (g->time_left <= 0) {
                g->time_left = 0;
                banner(g, BN_TIMEUP, 0);
                ev(g, EV_TIMEUP, 0);
                phase(g, GM_END);
            }
        } else {
            if (g->to_spawn > 0 && g->spawn_t <= 0 && live_count(g, true) < 6) {
                bool big = g->to_spawn == 1 && g->wave % 3 == 0;
                spawn(g, big ? GT_BIG : new_type(g), v);
                if (big) {
                    banner(g, BN_BIG, 0);
                    ev(g, EV_BIG, 0);
                }
                g->to_spawn--;
                g->spawn_t = wave_interval(g->wave) * es_randr(&g->rng, 0.7f, 1.3f);
            }
            if (g->escaped >= g->escapes_max) {
                banner(g, BN_TOOMANY, 0);
                ev(g, EV_TIMEUP, 0);
                phase(g, GM_END);
                break;
            }
            if (g->to_spawn == 0 && live_count(g, true) == 0) {
                g->score += 50 * g->wave;
                phase(g, GM_BREAK);
            }
        }
        break;

    case GM_CLEAR:
        if (g->t >= CLEAR_S) {
            g->level++;
            round_start(g);
        }
        break;

    case GM_BREAK:
        if (g->t >= BREAK_S) {
            g->wave++;
            ev(g, EV_WAVE, g->wave);
            round_start(g);
        }
        break;

    case GM_END:
        if (g->t > 0.6f)
            for (int i = 0; i < ES_MAX_GHOSTS; i++) {
                es_ghost_t *o = &g->g[i];
                if (o->state == GS_LIVE || o->state == GS_APPEAR) {
                    o->state = GS_ESCAPE;
                    o->t = 0;
                }
            }
        if (g->t >= END_S) {
            phase(g, GM_OVER);
            ev(g, EV_OVER, 0);
        }
        break;

    default:
        break;
    }
}
