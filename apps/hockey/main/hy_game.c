/*
 * Hockey - a match (see hy_game.h)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

#include "hy_game.h"

#include <math.h>
#include <string.h>

#define RAIL_E     0.86f        /* restitution of the rails */
#define RAIL_MU    0.04f        /* what a rail takes of the speed along it */
#define POST_E     0.70f
#define MALLET_E   0.78f        /* puck against mallet */
#define MALLET_MU  0.12f        /* how much of a mallet's sideways slide the puck takes */
#define DECEL      22.0f        /* mm/s^2: the air bed is almost free */
#define DRAG       0.045f       /* 1/s */
#define V_MAX      2600.0f      /* mm/s, times vscale */
#define SLOW       30.0f        /* mm/s: as good as still */
#define IDLE_S     4.0f         /* a still puck is served again after this */
#define GOAL_S     1.8f         /* the light and the sound, before the next serve */

static float frnd(uint32_t *s)
{
    *s = *s * 1664525u + 1013904223u;
    return (float)(*s >> 8) / 16777216.0f;
}

static float clampf(float v, float a, float b)
{
    return v < a ? a : v > b ? b : v;
}

static void snd(hy_game_t *g, int s, float vol)
{
    if (g->nsnd >= 8) return;
    int v = (int)(vol * 255.0f);
    g->snd[g->nsnd] = (uint8_t)s;
    g->snd_vol[g->nsnd] = (uint8_t)(v < 24 ? 24 : v > 255 ? 255 : v);
    g->nsnd++;
}

void hy_mallet_clamp(const hy_game_t *g, int side, float *x, float *y)
{
    float r = g->m[side].r, d = hy_dir(side);
    float ly = clampf(*y * d, r, g->fy - r);
    float lx = clampf(*x, -(HY_FX - r), HY_FX - r);
    /* the round corners */
    float cx = HY_FX - HY_CORNER_R, cy = g->fy - HY_CORNER_R;
    if (fabsf(lx) > cx && ly > cy) {
        float sx = lx < 0 ? -1.0f : 1.0f;
        float dx = fabsf(lx) - cx, dy = ly - cy;
        float dd = sqrtf(dx * dx + dy * dy), lim = HY_CORNER_R - r;
        if (dd > lim && dd > 1e-4f) {
            lx = sx * (cx + dx / dd * lim);
            ly = cy + dy / dd * lim;
        }
    }
    *x = lx;
    *y = ly * d;
}

static void mallets_home(hy_game_t *g)
{
    for (int s = 0; s < 2; s++) {
        hy_mallet_t *m = &g->m[s];
        m->x = m->tx = 0;
        m->y = m->ty = hy_dir(s) * g->home_y;
        m->vx = m->vy = 0;
        m->hit_t = 10.0f;
    }
}

/* the puck lies still in the half of the side that gets it */
static void serve(hy_game_t *g, int side)
{
    g->state = HY_ST_SERVE;
    g->state_t = 0;
    g->serve_side = side;
    g->px = (frnd(&g->rnd) - 0.5f) * 60.0f;
    g->py = hy_dir(side) * g->fy * 0.40f;
    g->pvx = g->pvy = 0;
    g->puck_in = true;
    g->idle_t = 0;
    g->last_touch = -1;
    /* a mallet sitting there steps back */
    hy_mallet_t *m = &g->m[side];
    float dx = m->x - g->px, dy = m->y - g->py, R = m->r + HY_PUCK_R + 8.0f;
    if (dx * dx + dy * dy < R * R) {
        m->y = g->py + hy_dir(side) * R;
        hy_mallet_clamp(g, side, &m->x, &m->y);
    }
    for (int s = 0; s < 2; s++) {
        g->ai[s].mode = HY_AI_DEFEND;
        g->ai[s].wait = 0;
    }
    snd(g, HY_SND_PLACE, 0.8f);
}

void hy_game_setup(hy_game_t *g, float fy, int goals)
{
    uint32_t seed = g->rnd ? g->rnd : 0x5EEDu;
    memset(g, 0, sizeof *g);
    g->rnd = seed;
    g->fy = fy;
    g->goals = goals;
    /* the solo table is two thirds as long as the link's half... and the
     * puck's and the computer's speeds with it, or it is all over in a blink */
    g->vscale = clampf(0.55f + 0.45f * fy / 520.0f, 0.8f, 1.15f);
    g->home_y = fy - (fy < 500.0f ? 78.0f : 110.0f);
    g->solid[0] = g->solid[1] = true;
    for (int s = 0; s < 2; s++) {
        g->m[s].r = HY_MALLET_R;
        g->m[s].speed = 3000.0f;
    }
    mallets_home(g);
    g->px = g->py = 0;
    g->puck_in = true;
    g->last_touch = -1;
    g->state = HY_ST_SERVE;
}

void hy_game_start(hy_game_t *g, bool ai0, int diff0, bool ai1, int diff1, int first)
{
    g->score[0] = g->score[1] = 0;
    g->t = 0;
    g->shots = g->rescues = 0;
    g->max_speed = 0;
    g->hits[0] = g->hits[1] = 0;
    g->ai_on[0] = ai0;
    g->ai_on[1] = ai1;
    hy_ai_config(&g->ai_cfg[0], diff0);
    hy_ai_config(&g->ai_cfg[1], diff1);
    for (int s = 0; s < 2; s++) {
        memset(&g->ai[s], 0, sizeof g->ai[s]);
        g->ai[s].rnd = g->rnd ^ (0x9E3779B9u * (uint32_t)(s + 1));
    }
    mallets_home(g);
    if (first < 0) first = (int)(frnd(&g->rnd) * 2.0f) & 1;
    serve(g, first);
}

/* ---- the mallets ---------------------------------------------------------------------------- */

static void mallet_aim(hy_game_t *g, int side, const hy_hand_t *h)
{
    hy_mallet_t *m = &g->m[side];
    if (!h || !h->on) {
        m->tx = m->x;
        m->ty = m->y;
        return;
    }
    float x = h->x, y = h->y;
    hy_mallet_clamp(g, side, &x, &y);
    m->tx = x;
    m->ty = y;
    m->speed = h->speed > 50.0f ? h->speed : 50.0f;
}

/* ---- the puck ------------------------------------------------------------------------------- */

static void bounce(hy_game_t *g, float nx, float ny, float e, int sound)
{
    float vn = g->pvx * nx + g->pvy * ny;
    if (vn >= 0) return;
    g->pvx -= (1.0f + e) * vn * nx;
    g->pvy -= (1.0f + e) * vn * ny;
    /* the rail rubs a little of the speed along it */
    float tx = -ny, ty = nx;
    float vt = g->pvx * tx + g->pvy * ty;
    g->pvx -= RAIL_MU * vt * tx;
    g->pvy -= RAIL_MU * vt * ty;
    if (-vn > 120.0f && g->wall_t <= 0) {
        snd(g, sound, -vn / 2600.0f);
        g->wall_t = 0.04f;
        g->walls_n++;
    }
}

/* the rails, the round corners, the posts and the goals' slots */
static void walls(hy_game_t *g)
{
    const float R = HY_PUCK_R, FY = g->fy;
    float ax = fabsf(g->px), ay = fabsf(g->py);
    float sx = g->px < 0 ? -1.0f : 1.0f, sy = g->py < 0 ? -1.0f : 1.0f;
    if (ay > FY - R && ax < HY_GOAL_X) {
        /* in the mouth: past the line only through the slot */
        if (ay > FY && ax > HY_GOAL_X - R) {
            g->px = sx * (HY_GOAL_X - R);
            bounce(g, -sx, 0, 0.3f, HY_SND_POST);
        }
        /* the back of the slot */
        if (ay > FY + 3.0f * R) {
            g->py = sy * (FY + 3.0f * R);
            g->pvx = g->pvy = 0;
        }
    } else {
        if (ax > HY_FX - R) {
            g->px = sx * (HY_FX - R);
            bounce(g, -sx, 0, RAIL_E, HY_SND_WALL);
        }
        if (ay > FY - R) {
            g->py = sy * (FY - R);
            bounce(g, 0, -sy, RAIL_E, HY_SND_WALL);
        }
        float cx = HY_FX - HY_CORNER_R, cy = FY - HY_CORNER_R;
        ax = fabsf(g->px);
        ay = fabsf(g->py);
        if (ax > cx && ay > cy) {
            float dx = ax - cx, dy = ay - cy;
            float d = sqrtf(dx * dx + dy * dy), lim = HY_CORNER_R - R;
            if (d > lim) {
                float nx = dx / d, ny = dy / d;
                g->px = sx * (cx + nx * lim);
                g->py = sy * (cy + ny * lim);
                bounce(g, -nx * sx, -ny * sy, RAIL_E, HY_SND_WALL);
            }
        }
    }
    for (int k = 0; k < 4; k++) {
        float qx = (k & 1) ? HY_GOAL_X : -HY_GOAL_X, qy = (k & 2) ? FY : -FY;
        float dx = g->px - qx, dy = g->py - qy;
        float d2 = dx * dx + dy * dy, lim = R + HY_POST_R;
        if (d2 < lim * lim && d2 > 1e-6f) {
            float d = sqrtf(d2), nx = dx / d, ny = dy / d;
            g->px = qx + nx * lim;
            g->py = qy + ny * lim;
            bounce(g, nx, ny, POST_E, HY_SND_POST);
        }
    }
}

static void hit(hy_game_t *g, int side, float nx, float ny, float mvx, float mvy)
{
    float rx = g->pvx - mvx, ry = g->pvy - mvy;
    float vn = rx * nx + ry * ny;
    hy_mallet_t *m = &g->m[side];
    if (vn < 0) {
        g->pvx -= (1.0f + MALLET_E) * vn * nx;
        g->pvy -= (1.0f + MALLET_E) * vn * ny;
        float tx = -ny, ty = nx;
        float vt = rx * tx + ry * ty;
        g->pvx -= MALLET_MU * vt * tx;
        g->pvy -= MALLET_MU * vt * ty;
        float hard = -vn;
        if (hard > 90.0f && g->hit_t <= 0) {
            snd(g, hard > 1300.0f ? HY_SND_HIT : HY_SND_HIT_SOFT, 0.25f + hard / 3200.0f);
            g->hit_t = 0.035f;
        }
        if (hard > 1500.0f) g->shots++;
        g->hit_x = g->px - nx * HY_PUCK_R;
        g->hit_y = g->py - ny * HY_PUCK_R;
        g->hit_v = hard;
        g->hit_side = side;
    }
    g->hits[side]++;
    m->hit_t = 0;
    g->last_touch = side;
    if (g->state == HY_ST_SERVE) g->state = HY_ST_PLAY;
}

/* One substep of length h: the mallets go from a[] to b[] in it (their
 * speed over the step is mv[]), the puck along its velocity; every contact
 * on the way is found at its time and answered there. */
static void sweep(hy_game_t *g, const float a[2][2], const float b[2][2], const float mv[2][2], float h)
{
    float u = 0;
    for (int it = 0; it < 4 && u < 1.0f; it++) {
        float rest = 1.0f - u;
        float ex = g->px + g->pvx * h * rest, ey = g->py + g->pvy * h * rest;
        float best = 2.0f;
        int who = -1;
        bool inside = false;
        for (int s = 0; s < 2; s++) {
            if (!g->solid[s]) continue;
            float R = g->m[s].r + HY_PUCK_R;
            float max = a[s][0] + (b[s][0] - a[s][0]) * u, may = a[s][1] + (b[s][1] - a[s][1]) * u;
            float d0x = g->px - max, d0y = g->py - may;
            float dvx = (ex - g->px) - (b[s][0] - max), dvy = (ey - g->py) - (b[s][1] - may);
            float A = dvx * dvx + dvy * dvy, B = 2.0f * (d0x * dvx + d0y * dvy);
            float Cc = d0x * d0x + d0y * d0y - R * R;
            if (Cc < 0) {
                if (best > 0) {
                    best = 0;
                    who = s;
                    inside = true;
                }
                continue;
            }
            if (A < 1e-6f || B >= 0) continue;
            float disc = B * B - 4.0f * A * Cc;
            if (disc < 0) continue;
            float t = (-B - sqrtf(disc)) / (2.0f * A);
            if (t >= 0 && t <= 1.0f && t < best) {
                best = t;
                who = s;
                inside = false;
            }
        }
        if (who < 0) {
            g->px = ex;
            g->py = ey;
            return;
        }
        g->px += (ex - g->px) * best;
        g->py += (ey - g->py) * best;
        u += rest * best;
        float mx = a[who][0] + (b[who][0] - a[who][0]) * u, my = a[who][1] + (b[who][1] - a[who][1]) * u;
        float dx = g->px - mx, dy = g->py - my, d = sqrtf(dx * dx + dy * dy);
        float nx, ny;
        if (d < 1e-3f) {
            nx = 0;
            ny = -hy_dir(who);
        } else {
            nx = dx / d;
            ny = dy / d;
        }
        float R = g->m[who].r + HY_PUCK_R;
        if (inside || d < R) {
            g->px = mx + nx * (R + 0.05f);
            g->py = my + ny * (R + 0.05f);
        }
        hit(g, who, nx, ny, mv[who][0], mv[who][1]);
    }
}

static void friction(hy_game_t *g, float h)
{
    float sp = sqrtf(g->pvx * g->pvx + g->pvy * g->pvy);
    if (sp < 1e-3f) return;
    float dec = DECEL * h + DRAG * sp * h;
    float k = sp > dec ? (sp - dec) / sp : 0.0f;
    g->pvx *= k;
    g->pvy *= k;
}

/* a puck squeezed against a rail by a mallet pushes the mallet back */
static void unsqueeze(hy_game_t *g)
{
    for (int s = 0; s < 2; s++) {
        if (!g->solid[s]) continue;
        hy_mallet_t *m = &g->m[s];
        float R = m->r + HY_PUCK_R;
        float dx = g->px - m->x, dy = g->py - m->y, d2 = dx * dx + dy * dy;
        if (d2 >= R * R) continue;
        float d = sqrtf(d2);
        float nx = d > 1e-3f ? dx / d : 0, ny = d > 1e-3f ? dy / d : -hy_dir(s);
        /* the puck first, where the walls allow it ... */
        g->px = m->x + nx * R;
        g->py = m->y + ny * R;
        float vx = g->pvx, vy = g->pvy;
        walls(g);
        g->pvx = vx;
        g->pvy = vy;
        /* ... and what it could not take, the mallet */
        dx = g->px - m->x;
        dy = g->py - m->y;
        d2 = dx * dx + dy * dy;
        if (d2 < R * R) {
            m->x = g->px - nx * R;
            m->y = g->py - ny * R;
            hy_mallet_clamp(g, s, &m->x, &m->y);
        }
    }
}

/* ---- the rules ------------------------------------------------------------------------------ */

static void goal(hy_game_t *g, int scorer)
{
    g->score[scorer]++;
    g->last_goal = scorer;
    g->state = HY_ST_GOAL;
    g->state_t = 0;
    snd(g, HY_SND_GOAL, 1.0f);
}

static void after_goal(hy_game_t *g)
{
    if (g->goals && g->score[g->last_goal] >= g->goals) {
        g->state = HY_ST_END;
        g->state_t = 0;
        snd(g, HY_SND_END, 1.0f);
    } else {
        /* the side that took the goal gets the puck */
        serve(g, g->last_goal ^ 1);
    }
}

int hy_winner(const hy_game_t *g)
{
    return g->score[0] > g->score[1] ? 0 : g->score[1] > g->score[0] ? 1 : -1;
}

void hy_game_set_puck(hy_game_t *g, float x, float y, float vx, float vy)
{
    g->px = x;
    g->py = y;
    g->pvx = vx;
    g->pvy = vy;
    g->puck_in = true;
    g->idle_t = 0;
    g->last_touch = 1;
    if (g->state == HY_ST_PENDING || g->state == HY_ST_SERVE) {
        g->state = HY_ST_PLAY;
        g->state_t = 0;
    }
}

void hy_game_coast(hy_game_t *g, float secs)
{
    if (secs > 0.3f) secs = 0.3f;
    int n = (int)(secs * HY_HZ + 0.5f);
    int keep = g->nsnd;
    float wt = g->wall_t;
    for (int i = 0; i < n; i++) {
        float most = sqrtf(g->pvx * g->pvx + g->pvy * g->pvy) * HY_DT;
        int k = 1 + (int)(most / 5.0f);
        if (k > 16) k = 16;
        float h = HY_DT / (float)k;
        for (int j = 0; j < k; j++) {
            friction(g, h);
            g->px += g->pvx * h;
            g->py += g->pvy * h;
            walls(g);
        }
    }
    /* coasting is not heard: the sounds were the other watch's */
    g->nsnd = keep;
    g->wall_t = wt;
}

static void hist_push(hy_game_t *g)
{
    g->hist_at = (g->hist_at + 1) % HY_HIST;
    g->hist_x[g->hist_at] = g->px;
    g->hist_y[g->hist_at] = g->py;
    g->hist_vx[g->hist_at] = g->pvx;
    g->hist_vy[g->hist_at] = g->pvy;
}

void hy_game_step(hy_game_t *g, const hy_hand_t *hand0, const hy_hand_t *hand1)
{
    g->t += HY_DT;
    g->state_t += HY_DT;
    if (g->wall_t > 0) g->wall_t -= HY_DT;
    if (g->hit_t > 0) g->hit_t -= HY_DT;

    switch (g->state) {
    case HY_ST_GOAL:
        /* the puck drops down the slot */
        if (g->puck_in) {
            g->px += g->pvx * HY_DT;
            g->py += g->pvy * HY_DT;
            if (fabsf(g->py) > g->fy + HY_PUCK_R * 2.5f) g->puck_in = false;
        }
        if (!g->follower && g->state_t > GOAL_S) after_goal(g);
        hist_push(g);
        return;
    case HY_ST_END:
        return;
    default:
        break;
    }

    /* the hands */
    hy_hand_t ai[2];
    const hy_hand_t *h[2] = { hand0, hand1 };
    for (int s = 0; s < 2; s++) {
        if (g->ai_on[s]) {
            hy_ai_hand(g, s, &ai[s]);
            h[s] = &ai[s];
        }
        mallet_aim(g, s, h[s]);
    }

    /* the mallets' moves this step, as fast as their hand allows */
    float a[2][2], b[2][2], mv[2][2];
    float most = sqrtf(g->pvx * g->pvx + g->pvy * g->pvy) * HY_DT;
    for (int s = 0; s < 2; s++) {
        hy_mallet_t *m = &g->m[s];
        float dx = m->tx - m->x, dy = m->ty - m->y, d = sqrtf(dx * dx + dy * dy);
        float lim = m->speed * HY_DT;
        if (d > lim) {
            dx *= lim / d;
            dy *= lim / d;
        }
        float nx = m->x + dx, ny = m->y + dy;
        hy_mallet_clamp(g, s, &nx, &ny);
        a[s][0] = m->x;
        a[s][1] = m->y;
        b[s][0] = nx;
        b[s][1] = ny;
        mv[s][0] = (nx - m->x) / HY_DT;
        mv[s][1] = (ny - m->y) / HY_DT;
        float mm = sqrtf((nx - m->x) * (nx - m->x) + (ny - m->y) * (ny - m->y));
        if (mm > most) most = mm;
        m->hit_t += HY_DT;
    }

    /* substeps: nothing moves more than ~5 mm in one */
    int n = 1 + (int)(most / 5.0f);
    if (n > 16) n = 16;
    float hstep = HY_DT / (float)n;
    for (int k = 1; k <= n; k++) {
        float sa[2][2], sb[2][2];
        for (int s = 0; s < 2; s++) {
            for (int c = 0; c < 2; c++) {
                sa[s][c] = a[s][c] + (b[s][c] - a[s][c]) * (float)(k - 1) / (float)n;
                sb[s][c] = a[s][c] + (b[s][c] - a[s][c]) * (float)k / (float)n;
            }
        }
        friction(g, hstep);
        sweep(g, sa, sb, mv, hstep);
        walls(g);
    }
    for (int s = 0; s < 2; s++) {
        hy_mallet_t *m = &g->m[s];
        m->x = b[s][0];
        m->y = b[s][1];
        m->vx = mv[s][0];
        m->vy = mv[s][1];
    }
    unsqueeze(g);

    float sp = sqrtf(g->pvx * g->pvx + g->pvy * g->pvy);
    float vmax = V_MAX * g->vscale;
    if (sp > vmax) {
        g->pvx *= vmax / sp;
        g->pvy *= vmax / sp;
        sp = vmax;
    }
    if (sp > g->max_speed) g->max_speed = sp;
    hist_push(g);

    if (g->follower) return;

    /* a goal: the puck wholly past the line, down the slot */
    if (fabsf(g->py) > g->fy + HY_PUCK_R && fabsf(g->px) < HY_GOAL_X) {
        int scorer = g->py > 0 ? 1 : 0;
        if (scorer == 0 && g->pending_s > 0) {
            if (g->state != HY_ST_PENDING) {
                g->state = HY_ST_PENDING;
                g->state_t = 0;
            } else if (g->state_t >= g->pending_s) {
                goal(g, 0);
            }
        } else {
            goal(g, scorer);
        }
        return;
    }
    if (g->state == HY_ST_PENDING) {
        g->state = HY_ST_PLAY;      /* it came back out of the slot */
    }

    /* a puck that sits: served again to the side whose half it is in */
    if (sp < SLOW && (g->state == HY_ST_PLAY || g->state_t > 8.0f)) {
        g->idle_t += HY_DT;
        if (g->idle_t > IDLE_S) {
            g->rescues++;
            serve(g, g->py > 0 ? 0 : 1);
        }
    } else {
        g->idle_t = 0;
    }
}

/* ---- the computer's hand ---------------------------------------------------------------------
 *
 * It sees the puck as it was 'react' seconds ago and guesses where it is now
 * as well as its 'predict' allows. While the puck is away, or coming at its
 * goal, it defends: it stands on the line from its goal to the puck, or where
 * a puck coming at it will cross its line, bounces off the rails included if
 * it reads them. When the puck is in its half, within its 'reach' and not
 * shooting at its goal, it goes behind it (round it, if it is on the wrong
 * side), and shoots through it at a spot of the far mouth, or off a rail if
 * its 'aim' allows; then it goes back for a while ('cool'). Its error drifts
 * slowly, as a hand does. */

void hy_ai_config(hy_ai_cfg_t *c, int diff)
{
    /* P4OS's four, tuned there against a finger a fifth of a second late:
     * easy loses to it, normal is about even, hard wins, crack wins big */
    static const hy_ai_cfg_t T[HY_DIFF_N] = {
        /* react  err    speed    strike   aim    predict reach   cool   hesitate */
        { 0.30f, 55.0f, 1000.0f, 1100.0f, 0.0f,  0.0f,  280.0f, 0.75f, 0.65f },
        { 0.20f, 30.0f, 1450.0f, 1550.0f, 0.25f, 0.55f, 380.0f, 0.45f, 0.30f },
        { 0.16f, 24.0f, 1750.0f, 1800.0f, 0.45f, 0.8f,  430.0f, 0.35f, 0.18f },
        { 0.08f, 9.0f,  2600.0f, 2600.0f, 0.8f,  1.0f,  520.0f, 0.20f, 0.04f },
    };
    *c = T[diff < 0 ? 0 : diff >= HY_DIFF_N ? HY_DIFF_N - 1 : diff];
}

/* where a puck at (x, y) going (vx, vy) crosses the line y = line, the side
 * rails bounced if 'rails'; false if it does not come there soon */
static bool cross_at(float x, float y, float vx, float vy, float line, bool rails, float *cx, float *ct)
{
    if (fabsf(vy) < 40.0f) return false;
    float t = (line - y) / vy;
    if (t < 0 || t > 1.6f) return false;
    float xx = x + vx * t;
    float lim = HY_FX - HY_PUCK_R;
    if (rails) {
        for (int i = 0; i < 4; i++) {
            if (xx > lim) xx = 2.0f * lim - xx;
            else if (xx < -lim) xx = -2.0f * lim - xx;
        }
    }
    *cx = clampf(xx, -lim, lim);
    *ct = t;
    return true;
}

void hy_ai_hand(hy_game_t *g, int side, hy_hand_t *h)
{
    const hy_ai_cfg_t *c = &g->ai_cfg[side];
    hy_ai_t *ai = &g->ai[side];
    const hy_mallet_t *m = &g->m[side];
    const float FY = g->fy, vs = g->vscale;
    /* the reach is from its own goal; on the long table of two watches the
     * computer (only there for the harness and HOCKEY_AUTO) reaches as far */
    const float reach = c->reach * FY / 520.0f;
    float d = hy_dir(side);
    memset(h, 0, sizeof *h);
    h->on = true;
    h->speed = c->speed * vs;

    /* what it sees: the puck a moment ago, in its own frame (its goal at +y) */
    int lag = (int)(c->react * HY_HZ);
    if (lag > HY_HIST - 1) lag = HY_HIST - 1;
    int at = (g->hist_at - lag + HY_HIST) % HY_HIST;
    float sx = g->hist_x[at], sy = g->hist_y[at] * d, svx = g->hist_vx[at], svy = g->hist_vy[at] * d;
    /* and where it thinks it is now */
    float k = c->react * c->predict;
    float px = sx + svx * k, py = sy + svy * k;
    float lim = HY_FX - HY_PUCK_R;
    if (px > lim) px = 2.0f * lim - px;
    if (px < -lim) px = -2.0f * lim - px;
    float mx = m->x, my = m->y * d;
    float R = m->r + HY_PUCK_R;

    /* the hand's error drifts */
    ai->err_v += (frnd(&ai->rnd) - 0.5f) * c->err * 30.0f * HY_DT - ai->err_v * 3.0f * HY_DT;
    ai->err_x = clampf(ai->err_x + ai->err_v * HY_DT, -c->err, c->err);
    if (ai->cool > 0) ai->cool -= HY_DT;
    ai->mode_t += HY_DT;

    bool mine = py > 8.0f && g->state != HY_ST_GOAL;
    ai->wait = mine ? ai->wait + HY_DT : 0;
    bool rushing = svy > 700.0f * vs;             /* coming at its goal, fast */
    /* a slow puck anywhere in its half is always its to play */
    bool slow = svx * svx + svy * svy < 250.0f * 250.0f;
    bool can = mine && !rushing && ((FY - py) < reach || slow) && ai->cool <= 0 && ai->wait >= c->hesitate;

    float tx = mx, ty = my;
    if (ai->mode == HY_AI_DEFEND && can) {
        ai->mode = HY_AI_SET;
        ai->mode_t = 0;
        /* where the shot goes: the mouth's middle, its corners, or off a rail */
        float spread = HY_GOAL_X * (0.25f + 0.6f * c->aim);
        ai->aim_x = (frnd(&ai->rnd) * 2.0f - 1.0f) * spread;
        ai->bank = frnd(&ai->rnd) < c->aim * 0.45f;
    }
    if ((ai->mode == HY_AI_SET || ai->mode == HY_AI_SHOT) && (!mine || rushing)) {
        ai->mode = HY_AI_BACK;
        ai->mode_t = 0;
    }

    if (ai->mode == HY_AI_SET || ai->mode == HY_AI_SHOT) {
        /* the shot's line, from the puck to the spot (a bank aims at its mirror) */
        float gx = ai->aim_x + ai->err_x * 0.6f, gy = -FY;
        if (ai->bank) {
            float wall = (px > 0 ? -1.0f : 1.0f) * lim;
            gx = 2.0f * wall - gx;
        }
        float ux = gx - px, uy = gy - py, ul = sqrtf(ux * ux + uy * uy);
        ux /= ul;
        uy /= ul;
        if (ai->mode == HY_AI_SET) {
            float bx = px - ux * (R + 34.0f), by = py - uy * (R + 34.0f);
            /* on the wrong side of the puck: round it first */
            float rel = (mx - px) * ux + (my - py) * uy;
            if (rel > -R * 0.5f) {
                float side_x = mx >= px ? 1.0f : -1.0f;
                if (fabsf(px) > HY_FX - R - 40.0f) side_x = px > 0 ? -1.0f : 1.0f;
                bx = px + side_x * (R + 40.0f);
                by = py + R * 0.9f;
            }
            tx = bx;
            ty = by;
            float dx = mx - bx, dy = my - by;
            if ((dx * dx + dy * dy < 22.0f * 22.0f && rel <= -R * 0.5f) || ai->mode_t > 0.9f) {
                ai->mode = HY_AI_SHOT;
                ai->mode_t = 0;
            }
        } else {
            tx = px + ux * 150.0f;
            ty = py + uy * 150.0f;
            h->speed = c->strike * vs;
            if (m->hit_t < 0.02f || ai->mode_t > 0.32f) {
                ai->mode = HY_AI_BACK;
                ai->mode_t = 0;
                ai->cool = c->cool;
            }
        }
    }
    if (ai->mode == HY_AI_DEFEND || ai->mode == HY_AI_BACK) {
        if (ai->mode == HY_AI_BACK && ai->cool <= 0 && ai->mode_t > 0.2f) ai->mode = HY_AI_DEFEND;
        /* on the line from its goal to the puck, or where it will come */
        float line = g->home_y;
        float cx, ct;
        if (svy > 60.0f && cross_at(px, py, svx, svy, line, c->predict >= 0.5f, &cx, &ct)) {
            tx = cx;
        } else {
            float depth = FY - line, far = FY - py;
            tx = far > depth ? px * depth / far : px;
        }
        tx = clampf(tx + ai->err_x, -(HY_GOAL_X + 40.0f), HY_GOAL_X + 40.0f);
        ty = line;
        /* a slow puck far away: it may come out a little */
        if (py < -100.0f && fabsf(svy) < 300.0f) ty = line - 40.0f * c->predict;
    }
    h->x = tx;
    h->y = ty * d;
}
