/*
 * GECKO - the run (see gk_game.h)
 */
#include "gk_game.h"
#include "gk_gfx.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define PI_F        3.14159265f
#define JUMP_VY     5.6f
#define GRAVITY     16.0f
#define DIVE_VY     -14.0f
#define SLIDE_T     0.75f
#define LANE_SPEED  9.0f            /* m/s across: a lane in 0.13 s         */
#define LOW_TOP     0.62f           /* what the feet must clear              */
#define BODY_HALF   0.28f           /* the gecko's length, half              */

static float lane_d(int lane) { return (float)(lane - 1) * GK_LANE; }

static gk_run_t *cur_run(const gk_game_t *g) { return &g->w->run[g->slot]; }

static void run_pt(const gk_run_t *r, float s, float d, float *x, float *z)
{
    int rh = (r->h + 1) & 3;
    *x = r->ax + gk_hx(r->h) * s + gk_hx(rh) * d;
    *z = r->az + gk_hz(r->h) * s + gk_hz(rh) * d;
}

static float ang_diff(float a, float b)
{
    float d = a - b;
    while (d > PI_F) d -= 2 * PI_F;
    while (d < -PI_F) d += 2 * PI_F;
    return d;
}

void gk_game_init(gk_game_t *g, gk_world_t *w, uint32_t seed, float best)
{
    memset(g, 0, sizeof *g);
    g->w = w;
    g->slot = w->chain[0];
    g->lane = 1;
    g->best = best;
    g->dist = w->s_off;
    g->bot_rng = seed | 1u;
    g->state = GS_READY;
    g->anim = AN_IDLE;
    gk_run_t *r = cur_run(g);
    g->s = 0.0f;
    g->heading = (float)r->h * PI_F * 0.5f;
    g->cam_yaw = g->heading;
    g->theme = r->theme;
    g->speed = gk_world_speed(g->dist);
    gk_world_fill(w, r->s0, 115.0f);
    run_pt(r, g->s, 0, &g->wx, &g->wz);
    g->fol_x = g->wx;
    g->fol_z = g->wz;
    g->cam_x = g->fol_x - sinf(g->cam_yaw) * GK_CAM_BACK;
    g->cam_z = g->fol_z - cosf(g->cam_yaw) * GK_CAM_BACK;
    g->cam_set = true;
}

void gk_game_start(gk_game_t *g)
{
    if (g->state != GS_READY) return;
    g->state = GS_RUN;
    g->t_state = 0;
    g->anim = AN_RUN;
    g->anim_t = 0;
}

void gk_game_input(gk_game_t *g, int in)
{
    if (g->in_n < 8) g->in_q[g->in_n++] = in;
}

int gk_game_corner(const gk_game_t *g)
{
    if (g->state != GS_RUN) return 0;
    const gk_run_t *r = cur_run(g);
    float early = 1.2f + g->speed * 0.24f;
    if (g->s < r->len - GK_HALF - early) return 0;
    if (r->end == END_T && (g->w->alt[0] < 0 || g->w->alt[1] < 0)) return 0;
    if (r->end != END_T && g->w->nchain < 2) return 0;
    return gk_world_turns(g->w);
}

static void take_turn(gk_game_t *g, int side)
{
    gk_run_t *r = cur_run(g);
    float jx, jz;
    run_pt(r, r->len, 0, &jx, &jz);
    float px, pz;
    run_pt(r, g->s, g->d, &px, &pz);
    int next = gk_world_turn(g->w, side);
    if (next < 0) return;
    gk_run_t *n = &g->w->run[next];
    int rh = (n->h + 1) & 3;
    float ex = px - jx, ez = pz - jz;
    float s = ex * gk_hx(n->h) + ez * gk_hz(n->h);
    float d = ex * gk_hx(rh) + ez * gk_hz(rh);
    const float lim = GK_HALF - 0.35f;
    if (d > lim) d = lim;
    if (d < -lim) d = -lim;
    g->slot = next;
    g->s = s;
    g->d = d;
    int lane = (int)floorf(d / GK_LANE + 1.5f);
    g->lane = lane < 0 ? 0 : lane > 2 ? 2 : lane;
    /* where it is now against where it was: eased out on screen */
    float nx, nz;
    run_pt(n, g->s, g->d, &nx, &nz);
    g->vis_x += px - nx;
    g->vis_z += pz - nz;
    g->turns_done++;
    g->events |= EV_TURN;
    g->tilt_buf_t = 0;
}

static void lane_change(gk_game_t *g, int dir)
{
    int l = g->lane + dir;
    if (l < 0 || l > 2) return;
    g->lane = l;
    g->events |= EV_LANE;
}

static void handle_input(gk_game_t *g, int in)
{
    int corner = gk_game_corner(g);
    bool ground = g->y <= 0.001f && g->vy <= 0.0f;
    switch (in) {
    case IN_LEFT:
        if (corner & 1) take_turn(g, -1);
        else lane_change(g, -1);
        break;
    case IN_RIGHT:
        if (corner & 2) take_turn(g, 1);
        else lane_change(g, 1);
        break;
    case IN_TILT_L:
    case IN_TILT_R: {
        int side = in == IN_TILT_L ? -1 : 1;
        if (corner & (side < 0 ? 1 : 2)) take_turn(g, side);
        else {
            g->tilt_buf = side;
            g->tilt_buf_t = 0.4f;
        }
        break;
    }
    case IN_UP:
        if (ground) {
            g->vy = JUMP_VY;
            g->slide_t = 0;
            g->events |= EV_JUMP;
        }
        break;
    case IN_DOWN:
        if (!ground) {
            if (g->vy > DIVE_VY) g->vy = DIVE_VY;
            g->slide_t = SLIDE_T;
        } else {
            g->slide_t = SLIDE_T;
        }
        g->events |= EV_SLIDE;
        break;
    default:
        break;
    }
}

static int lane_of(float d)
{
    int l = (int)floorf(d / GK_LANE + 1.5f);
    return l < 0 ? 0 : l > 2 ? 2 : l;
}

static void crash(gk_game_t *g)
{
    g->state = GS_CRASH;
    g->t_state = 0;
    g->events |= EV_CRASH;
}

static void fall(gk_game_t *g)
{
    g->state = GS_FALL;
    g->t_state = 0;
    float sp = g->speed * 0.55f;
    g->fall_vx = sinf(g->heading) * sp;
    g->fall_vz = cosf(g->heading) * sp;
    if (g->vy > 0) g->vy = 0;
    g->events |= EV_FALL;
}

static void collide(gk_game_t *g)
{
    gk_run_t *r = cur_run(g);
    int lane = lane_of(g->d);
    /* the lanes its body touches, mid-change both */
    int la = lane_of(g->d - 0.25f), lb = lane_of(g->d + 0.25f);
    uint8_t lm = (uint8_t)((1 << la) | (1 << lb));
    for (int k = 0; k < r->nitem; k++) {
        gk_item_t *it = &r->item[k];
        float ds = g->s - it->s;
        switch (it->type) {
        case IT_COIN:
            if (!it->taken && ds > -0.7f && ds < 0.5f && (it->lanes & (1 << lane)) &&
                fabsf(g->y + 0.45f - it->y) < 0.85f) {
                it->taken = 1;
                g->coins++;
                g->events |= EV_COIN;
            }
            break;
        case IT_LOW:
            if (ds > -BODY_HALF && ds < it->len + BODY_HALF && (it->lanes & lm) && g->y < LOW_TOP) crash(g);
            break;
        case IT_HIGH:
            if (ds > -BODY_HALF && ds < it->len + BODY_HALF && g->slide_t <= 0.0f) crash(g);
            break;
        case IT_BLOCK:
            if (ds > -BODY_HALF && ds < it->len + BODY_HALF && (it->lanes & lm)) crash(g);
            break;
        default:
            break;
        }
        if (g->state != GS_RUN) return;
    }
}

static void camera(gk_game_t *g, float dt)
{
    gk_run_t *r = cur_run(g);
    float want = (float)r->h * PI_F * 0.5f;
    float k = dt * 11.0f;
    if (k > 1) k = 1;
    g->cam_yaw += ang_diff(want, g->cam_yaw) * k;
    float kh = dt * 22.0f;
    if (kh > 1) kh = 1;
    g->heading += ang_diff(want, g->heading) * kh;
    if (g->state == GS_RUN || g->state == GS_READY) {
        float tx, tz;
        run_pt(r, g->s, g->d * GK_CAM_LAT, &tx, &tz);
        tx += g->vis_x;
        tz += g->vis_z;
        float kf = dt * 18.0f;
        if (kf > 1) kf = 1;
        g->fol_x += (tx - g->fol_x) * kf;
        g->fol_z += (tz - g->fol_z) * kf;
    }
    g->cam_x = g->fol_x - sinf(g->cam_yaw) * GK_CAM_BACK;
    g->cam_z = g->fol_z - cosf(g->cam_yaw) * GK_CAM_BACK;
}

static void set_anim(gk_game_t *g, int a)
{
    if (g->anim != a) {
        g->anim = a;
        g->anim_t = 0;
    }
}

void gk_game_step(gk_game_t *g, float dt)
{
    g->t_state += dt;
    g->anim_t += dt;
    float kv = dt * 12.0f;
    if (kv > 1) kv = 1;
    g->vis_x -= g->vis_x * kv;
    g->vis_z -= g->vis_z * kv;
    switch (g->state) {
    case GS_READY:
        set_anim(g, AN_IDLE);
        camera(g, dt);
        g->in_n = 0;
        return;
    case GS_FALL:
        g->vy -= GRAVITY * dt;
        g->y += g->vy * dt;
        g->wx += g->fall_vx * dt;
        g->wz += g->fall_vz * dt;
        set_anim(g, AN_FALL);
        camera(g, dt);
        if (g->t_state > 1.5f) {
            g->state = GS_OVER;
            g->events |= EV_OVER;
        }
        g->in_n = 0;
        return;
    case GS_CRASH:
        set_anim(g, AN_CRASH);
        if (g->y > 0 || g->vy > 0) {
            g->vy -= GRAVITY * dt;
            g->y += g->vy * dt;
            if (g->y < 0) g->y = g->vy = 0;
        }
        camera(g, dt);
        if (g->t_state > 1.1f) {
            g->state = GS_OVER;
            g->events |= EV_OVER;
        }
        g->in_n = 0;
        return;
    case GS_OVER:
        g->in_n = 0;
        return;
    default:
        break;
    }

    for (int i = 0; i < g->in_n; i++) handle_input(g, g->in_q[i]);
    g->in_n = 0;
    if (g->tilt_buf_t > 0) {
        g->tilt_buf_t -= dt;
        int c = gk_game_corner(g);
        if (c & (g->tilt_buf < 0 ? 1 : 2)) take_turn(g, g->tilt_buf);
    }

    g->speed = gk_world_speed(g->dist);
    float ds = g->speed * dt;
    g->s += ds;
    g->dist += ds;

    /* across, towards its lane */
    float td = lane_d(g->lane), dd = td - g->d, md = LANE_SPEED * dt;
    g->lean = dd > 0.05f ? 1.0f : dd < -0.05f ? -1.0f : 0.0f;
    g->d += dd > md ? md : dd < -md ? -md : dd;

    /* up and down */
    if (g->y > 0 || g->vy > 0) {
        g->vy -= GRAVITY * dt;
        g->y += g->vy * dt;
        if (g->y <= 0) {
            g->y = 0;
            g->vy = 0;
        }
    }
    if (g->slide_t > 0 && g->y <= 0) g->slide_t -= dt;

    gk_run_t *r = cur_run(g);
    run_pt(r, g->s, g->d, &g->wx, &g->wz);
    if (g->y <= 0.0f && !gk_world_cell(g->w, g->wx, g->wz)) {
        fall(g);
        camera(g, dt);
        return;
    }
    collide(g);

    if (g->best > 0 && g->dist > g->best && !g->record_told) {
        g->record_told = true;
        g->events |= EV_RECORD;
    }
    if (r->theme != g->theme) {
        g->theme = r->theme;
        g->events |= EV_THEME;
    }
    set_anim(g, g->state == GS_CRASH ? AN_CRASH : g->y > 0.02f ? AN_JUMP : g->slide_t > 0 ? AN_SLIDE : AN_RUN);
    camera(g, dt);
    gk_world_fill(g->w, r->s0 + g->s, 115.0f);
    gk_world_tidy(g->w, r->s0 + g->s, dt);
}

void gk_game_bot(gk_game_t *g)
{
    if (g->state == GS_READY) {
        gk_game_start(g);
        return;
    }
    if (g->state != GS_RUN) return;
    int c = gk_game_corner(g);
    if (c) {
        gk_run_t *r = cur_run(g);
        if (g->s > r->len - 1.0f) {
            int side = c == 3 ? ((gk_rand(&g->bot_rng) & 1) ? 1 : -1) : c == 1 ? -1 : 1;
            gk_game_input(g, side < 0 ? IN_TILT_L : IN_TILT_R);
        }
        return;
    }
    gk_run_t *r = cur_run(g);
    float v = g->speed;
    uint8_t blocked[3] = { 0, 0, 0 };
    for (int k = 0; k < r->nitem; k++) {
        const gk_item_t *it = &r->item[k];
        float ahead = it->s - g->s;
        if (ahead < -0.5f || ahead > v * 1.1f) continue;
        switch (it->type) {
        case IT_LOW:
        case IT_GAP:
            if ((it->lanes & (1 << g->lane)) && ahead < v * 0.2f + 0.4f && ahead > 0) gk_game_input(g, IN_UP);
            break;
        case IT_HIGH:
            if (ahead < v * 0.22f + 0.3f && ahead > 0 && g->slide_t <= 0.1f) gk_game_input(g, IN_DOWN);
            break;
        case IT_BLOCK:
            if (ahead < v * 0.9f) {
                for (int l = 0; l < 3; l++) if (it->lanes & (1 << l)) blocked[l] = 1;
            }
            break;
        default:
            break;
        }
    }
    if (blocked[g->lane]) {
        int best = -1;
        for (int l = 0; l < 3; l++) {
            if (blocked[l]) continue;
            if (best < 0 || abs(l - g->lane) < abs(best - g->lane)) best = l;
        }
        if (best >= 0 && best != g->lane) gk_game_input(g, best < g->lane ? IN_LEFT : IN_RIGHT);
    }
}

void gk_game_warp(gk_game_t *g, float dist)
{
    g->dist = dist;
}
