/*
 * BOLOS - a game: the throw, the camera, the result, the pinsetter
 */
#include "bo_play.h"

#include <string.h>

#define RESULT_T 1.8f
#define SWEEP_T  1.25f
#define FADE_T   0.22f

static void ev(bo_play_t *g, int e)
{
    g->ev[g->ev_head % BO_PE_Q] = (uint8_t)e;
    g->ev_head++;
}

float bo_play_aim_angle(float aim_x, float target_x)
{
    return atan2f(target_x - aim_x, BO_ARROW_Y - BO_BALL_Y0);
}

static void ball_home(bo_play_t *g)
{
    g->ph.ball.p = v3_make(g->aim_x, BO_BALL_Y0, BO_BALL_R);
    g->ph.ball.v = v3_make(0, 0, 0);
    g->ph.ball.rolling = false;
    g->ph.ball.gutter = g->ph.ball.pit = false;
}

void bo_play_new(bo_play_t *g, uint32_t seed)
{
    float ax = g->aim_x, tx = g->target_x;
    uint32_t head = g->ev_head;
    memset(g, 0, sizeof(*g));
    g->ev_head = head;
    g->aim_x = ax;
    g->target_x = tx;
    bo_phys_init(&g->ph, seed);
    bo_score_new(&g->sc);
    g->standing = 0x3FF;
    g->state = PS_AIM;
    g->sweep_z = -1;
    bo_cam_aim(&g->cam);
    g->cam_still = true;
    ball_home(g);
}

void bo_play_throw(bo_play_t *g, float speed, float dangle, float side)
{
    if (g->state != PS_AIM) return;
    float ang = bo_play_aim_angle(g->aim_x, g->target_x) + dangle;
    g->standing = bo_score_standing(&g->sc);
    bo_phys_launch(&g->ph, g->aim_x, ang, speed, side);
    g->ph.ball.p.y = BO_BALL_Y0;
    g->kmh = speed * 3.6f;
    g->state = PS_ROLL;
    g->st_t = 0;
    g->msg = BO_MSG_NONE;
    ev(g, PE_THROW);
}

static void result(bo_play_t *g)
{
    uint16_t down = bo_phys_down_mask(&g->ph, g->standing);
    int n = 0;
    for (int i = 0; i < 10; i++) n += (down >> i) & 1;
    uint16_t left = g->standing & (uint16_t)~down;
    int e = bo_score_add(&g->sc, n, left);
    g->keep = left;
    g->new_rack = (e & BO_EV_NEW_RACK) != 0;
    g->count = n;
    if (e & BO_EV_PERFECT) g->msg = BO_MSG_PERFECT;
    else if (e & BO_EV_TURKEY) g->msg = BO_MSG_TURKEY;
    else if (e & BO_EV_DOUBLE) g->msg = BO_MSG_DOUBLE;
    else if (e & BO_EV_STRIKE) g->msg = BO_MSG_STRIKE;
    else if (e & BO_EV_SPARE) g->msg = BO_MSG_SPARE;
    else if (e & BO_EV_SPLIT) g->msg = BO_MSG_SPLIT;
    else if (n == 0 && g->ph.ball.gutter) g->msg = BO_MSG_GUTTER;
    else if (n == 0) g->msg = BO_MSG_MISS;
    else g->msg = BO_MSG_COUNT;
    g->msg_t = 0;
    if (e & BO_EV_PERFECT) ev(g, PE_PERFECT);
    else if (e & BO_EV_TURKEY) ev(g, PE_TURKEY);
    else if (e & BO_EV_STRIKE) ev(g, PE_STRIKE);
    else if (e & BO_EV_SPARE) ev(g, PE_SPARE);
    else if (e & BO_EV_SPLIT) ev(g, PE_SPLIT);
    else if (g->msg == BO_MSG_GUTTER) ev(g, PE_GUTTER);
    else if (n == 0) ev(g, PE_MISS);
    else ev(g, PE_COUNT);
    g->state = PS_RESULT;
    g->st_t = 0;
}

static float smooth(float x)
{
    x = bo_clampf(x, 0, 1);
    return x * x * (3 - 2 * x);
}

void bo_play_step(bo_play_t *g, float dt)
{
    g->st_t += dt;
    if (g->msg != BO_MSG_NONE) g->msg_t += dt;
    g->roll_speed = 0;
    switch (g->state) {
    case PS_AIM:
        if (g->fade > 0) g->fade = bo_maxf(0, g->fade - dt / FADE_T);
        if (!g->ph.ball.rolling) ball_home(g);
        g->sweep_z = -1;
        break;
    case PS_ROLL:
    case PS_RESULT: {
        int n = (int)(dt / 0.001f + 0.5f);
        if (n < 1) n = 1;
        if (n > 50) n = 50;
        for (int i = 0; i < n; i++) bo_phys_step(&g->ph, dt / (float)n);
        const bo_ball_t *b = &g->ph.ball;
        if (b->rolling && !b->pit) {
            g->roll_speed = sqrtf(b->v.x * b->v.x + b->v.y * b->v.y);
            g->roll_gutter = b->gutter;
        }
        /* the camera rides behind the ball and settles on the pins */
        float s = smooth((b->p.y - 3.0f) / (BO_HEAD_Y - 4.5f - 3.0f));
        if (g->state == PS_RESULT || b->pit) s = 1;
        bo_cam_t a, p;
        bo_cam_aim(&a);
        bo_cam_pins(&p);
        float follow = (b->p.x * 0.35f) * (1 - s);
        a.cx = follow;
        bo_cam_mix(&g->cam, &a, &p, s);
        g->cam_still = s >= 1.0f;
        if (g->state == PS_ROLL && (bo_phys_done(&g->ph) || g->st_t > 14.0f)) result(g);
        else if (g->state == PS_RESULT && g->st_t > RESULT_T + (g->msg == BO_MSG_STRIKE ? 0.5f : 0)) {
            if (g->sc.over) {
                g->state = PS_OVER;
                g->st_t = 0;
                ev(g, PE_OVER);
            } else {
                g->state = PS_SWEEP;
                g->st_t = 0;
                g->racked = false;
                ev(g, PE_SWEEP);
            }
        }
        break;
    }
    case PS_SWEEP: {
        /* the bar comes down, the standing pins go up, the bar sweeps the
         * rest into the pit, and what stood comes back down (or a new rack) */
        float t = g->st_t;
        int n = (int)(dt / 0.002f + 0.5f);
        if (n < 1) n = 1;
        for (int i = 0; i < n; i++) bo_phys_step(&g->ph, dt / (float)n);
        float y0 = BO_HEAD_Y - 0.40f, y1 = BO_DECK_END + 0.25f;
        if (t < 0.30f) {
            g->sweep_y = y0;
            g->sweep_z = 0.9f - 0.88f * smooth(t / 0.30f);
            g->lift_z = 0.45f * smooth(t / 0.30f);
        } else if (t < 0.75f) {
            g->sweep_y = y0 + (y1 - y0) * smooth((t - 0.30f) / 0.45f);
            g->sweep_z = 0.02f;
            g->lift_z = 0.45f;
            for (int i = 0; i < 10; i++) {
                bo_pin_t *p = &g->ph.pin[i];
                if (!(g->keep & (1 << i)) && !p->gone && p->p.y < g->sweep_y + 0.1f) p->gone = true;
            }
        } else {
            if (!g->racked) {
                if (g->new_rack) {
                    bo_phys_rack(&g->ph, 0x3FF);
                    g->keep = 0x3FF;
                } else {
                    bo_phys_keep(&g->ph, g->keep);
                }
                g->racked = true;
                ev(g, PE_RACK);
            }
            g->sweep_y = y1;
            g->sweep_z = 0.02f + 0.88f * smooth((t - 0.75f) / 0.35f);
            g->lift_z = 0.45f * (1 - smooth((t - 0.75f) / 0.35f));
        }
        if (t > SWEEP_T - FADE_T) g->fade = bo_minf(1, (t - (SWEEP_T - FADE_T)) / FADE_T);
        if (t >= SWEEP_T) {
            g->sweep_z = -1;
            g->lift_z = 0;
            g->state = PS_AIM;
            g->st_t = 0;
            g->msg = BO_MSG_NONE;
            g->kmh = 0;
            bo_cam_aim(&g->cam);
            g->cam_still = true;
            ball_home(g);
        }
        break;
    }
    case PS_OVER:
    default:
        break;
    }
}

void bo_play_view(const bo_play_t *g, bo_view_t *v)
{
    v->cam = g->cam;
    v->cam_still = g->cam_still;
    v->ph = &g->ph;
    v->sc = &g->sc;
    v->show_ball = !(g->ph.ball.pit && g->ph.ball.p.z < -0.3f);
    v->show_aim = g->state == PS_AIM;
    v->aim_x = g->aim_x;
    v->target_x = g->target_x;
    v->msg = g->msg;
    v->msg_t = g->msg_t;
    v->count = g->count;
    v->kmh = g->state == PS_ROLL || g->state == PS_RESULT ? g->kmh : 0;
    v->show_map = g->state == PS_AIM && g->sc.standing != 0x3FF;
    v->map_mask = g->sc.standing;
    v->cur_frame = g->sc.frame;
    v->sweep_y = g->sweep_y;
    v->sweep_z = g->state == PS_SWEEP ? g->sweep_z : -1;
    v->lift_z = g->state == PS_SWEEP ? g->lift_z : 0;
    v->lift_mask = g->keep;
    v->fade = g->fade;
}
