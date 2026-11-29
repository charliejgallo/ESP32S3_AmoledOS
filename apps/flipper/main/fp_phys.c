/*
 * FLIPPER - the ball and what it meets (see fp_phys.h)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
#include "fp_phys.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN) && !defined(FP_HARNESS)
#include "esp_heap_caps.h"
#endif

#define PI_F        3.14159265f
#define CELL        32
#define VMAX        2600.0f     /* px/s                                       */
#define G_UP        8400.0f     /* the ramp's own climb, px/s^2 per unit slope */
#define FLIP_UP     38.0f       /* rad/s: the stroke (~1 rad) in ~27 ms       */
#define FLIP_DOWN   18.0f
#define FLIP_ACC    3800.0f     /* rad/s^2 while the coil builds up           */
#define REST_E_MIN  60.0f       /* slower than this into a wall: no bounce    */
#define SAUCER_GRAB 850.0f      /* faster than this, it rolls over the saucer */

/* restitution and friction per material */
static const float MAT_E[MAT_N] = { 0.45f, 0.80f, 0.62f, 0.38f, 0.55f, 0.40f };
static const float MAT_F[MAT_N] = { 0.05f, 0.08f, 0.05f, 0.03f, 0.10f, 0.05f };

void *fp_malloc(size_t n)
{
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN) && !defined(FP_HARNESS)
    void *p = heap_caps_malloc(n ? n : 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : malloc(n ? n : 1);
#else
    return malloc(n ? n : 1);
#endif
}

/* fminf/fmaxf are not in the firmware's symbol table */
static inline float fmn(float a, float b) { return a < b ? a : b; }
static inline float fmx(float a, float b) { return a > b ? a : b; }

static uint32_t rnd(fp_phys_t *p)
{
    p->rng ^= p->rng << 13;
    p->rng ^= p->rng >> 17;
    p->rng ^= p->rng << 5;
    return p->rng;
}

static float frand(fp_phys_t *p)
{
    return (float)(rnd(p) & 0xFFFF) / 65536.0f;
}

static void event(fp_phys_t *p, int kind, int ball, int obj, float speed)
{
    if (p->nev >= FP_MAX_EV) return;
    fp_event_t *e = &p->ev[p->nev++];
    e->kind = (uint8_t)kind;
    e->ball = (int8_t)ball;
    e->obj = (int8_t)obj;
    e->speed = speed;
}

/* ---- the grid ------------------------------------------------------------ */

static void cells_of(const fp_phys_t *p, float x0, float y0, float x1, float y1, int *c0, int *r0, int *c1, int *r1)
{
    const float m = FP_BALL_R + 2.0f;
    *c0 = (int)floorf((x0 - m) / CELL);
    *r0 = (int)floorf((y0 - m) / CELL);
    *c1 = (int)floorf((x1 + m) / CELL);
    *r1 = (int)floorf((y1 + m) / CELL);
    if (*c0 < 0) *c0 = 0;
    if (*r0 < 0) *r0 = 0;
    if (*c1 >= p->gw) *c1 = p->gw - 1;
    if (*r1 >= p->gh) *r1 = p->gh - 1;
}

static void shape_box(const fp_table_t *t, int k, float *x0, float *y0, float *x1, float *y1)
{
    if (k & 0x8000) {
        const fp_circ_t *c = &t->circ[k & 0x7FFF];
        *x0 = c->x - c->r;
        *x1 = c->x + c->r;
        *y0 = c->y - c->r;
        *y1 = c->y + c->r;
    } else {
        const fp_seg_t *s = &t->seg[k];
        *x0 = fmn(s->x0, s->x1);
        *x1 = fmx(s->x0, s->x1);
        *y0 = fmn(s->y0, s->y1);
        *y1 = fmx(s->y0, s->y1);
    }
}

static bool grid_build(fp_phys_t *p)
{
    const fp_table_t *t = p->t;
    p->gw = (FP_W + CELL - 1) / CELL;
    p->gh = (FP_H + 40 + CELL - 1) / CELL;
    int ncell = p->gw * p->gh;
    p->cell_at = (uint16_t *)fp_malloc(sizeof(uint16_t) * (size_t)(ncell + 1));
    if (!p->cell_at) return false;
    memset(p->cell_at, 0, sizeof(uint16_t) * (size_t)(ncell + 1));
    int nshape = t->nseg + t->ncirc;
    /* count, then fill */
    for (int pass = 0; pass < 2; pass++) {
        int total = 0;
        if (pass == 1) {
            for (int i = 0; i < ncell; i++) {
                int n = p->cell_at[i];
                p->cell_at[i] = (uint16_t)total;
                total += n;
            }
            p->cell_at[ncell] = (uint16_t)total;
            p->cell_ref = (uint16_t *)fp_malloc(sizeof(uint16_t) * (size_t)(total ? total : 1));
            if (!p->cell_ref) return false;
        }
        uint16_t *fill = NULL;
        if (pass == 1) {
            fill = (uint16_t *)fp_malloc(sizeof(uint16_t) * (size_t)ncell);
            if (!fill) return false;
            for (int i = 0; i < ncell; i++) fill[i] = p->cell_at[i];
        }
        for (int s = 0; s < nshape; s++) {
            int k = s < t->nseg ? s : (0x8000 | (s - t->nseg));
            float x0, y0, x1, y1;
            shape_box(t, k, &x0, &y0, &x1, &y1);
            int c0, r0, c1, r1;
            cells_of(p, x0, y0, x1, y1, &c0, &r0, &c1, &r1);
            for (int r = r0; r <= r1; r++) {
                for (int c = c0; c <= c1; c++) {
                    int cell = r * p->gw + c;
                    if (pass == 0) p->cell_at[cell]++;
                    else p->cell_ref[fill[cell]++] = (uint16_t)k;
                }
            }
        }
        free(fill);
    }
    return true;
}

bool fp_phys_init(fp_phys_t *p, const fp_table_t *t)
{
    memset(p, 0, sizeof(*p));
    p->t = t;
    p->rng = 0x2545F491u;
    if (!grid_build(p)) {
        fp_phys_free(p);
        return false;
    }
    fp_phys_reset(p);
    return true;
}

void fp_phys_free(fp_phys_t *p)
{
    free(p->cell_at);
    free(p->cell_ref);
    p->cell_at = NULL;
    p->cell_ref = NULL;
}

void fp_phys_reset(fp_phys_t *p)
{
    for (int i = 0; i < FP_MAX_BALLS; i++) {
        memset(&p->ball[i], 0, sizeof(p->ball[i]));
        p->ball[i].state = BS_OFF;
    }
    for (int s = 0; s < 2; s++) {
        p->flip[s].ang = p->t->flip[s].rest;
        p->flip[s].omega = 0;
        p->flip[s].held = false;
    }
    memset(p->down, 0, sizeof(p->down));
    memset(p->cool, 0, sizeof(p->cool));
    memset(p->flash, 0, sizeof(p->flash));
    p->tilted = false;
    p->kickback = false;
    p->saucer_keep = false;
    p->saucer_hold = 1.0f;
    p->plunger_pull = 0;
    p->nev = 0;
    p->acc = 0;
}

int fp_phys_on_plunger(const fp_phys_t *p)
{
    for (int i = 0; i < FP_MAX_BALLS; i++) {
        if (p->ball[i].state == BS_PLUNGER) return i;
    }
    return -1;
}

int fp_phys_in_play(const fp_phys_t *p)
{
    int n = 0;
    for (int i = 0; i < FP_MAX_BALLS; i++) {
        if (p->ball[i].state != BS_OFF) n++;
    }
    return n;
}

int fp_phys_serve(fp_phys_t *p)
{
    if (fp_phys_on_plunger(p) >= 0) return -1;
    for (int i = 0; i < FP_MAX_BALLS; i++) {
        fp_ball_t *b = &p->ball[i];
        if (b->state != BS_OFF) continue;
        memset(b, 0, sizeof(*b));
        b->state = BS_PLUNGER;
        b->x = b->px = p->t->plunger_x;
        b->y = b->py = p->t->plunger_y;
        return i;
    }
    return -1;
}

bool fp_phys_launch(fp_phys_t *p, float power)
{
    int i = fp_phys_on_plunger(p);
    if (i < 0) return false;
    if (power < 0) power = 0;
    if (power > 1) power = 1;
    fp_ball_t *b = &p->ball[i];
    b->state = BS_FREE;
    b->vx = 0;
    b->vy = -(650.0f + 1850.0f * power);
    /* from wherever the plunger had drawn it back to: on the head */
    b->y = b->py = p->t->plunger_y - 1.0f;
    p->plunger_pull = 0;
    event(p, EV_LAUNCH, i, -1, power);
    return true;
}

void fp_phys_flipper(fp_phys_t *p, int side, bool held)
{
    if (p->tilted) held = false;
    if (held && !p->flip[side].held) event(p, EV_FLIP, -1, side, 0);
    p->flip[side].held = held;
}

void fp_phys_nudge(fp_phys_t *p, float dvx, float dvy)
{
    for (int i = 0; i < FP_MAX_BALLS; i++) {
        fp_ball_t *b = &p->ball[i];
        if (b->state != BS_FREE) continue;
        b->vx += dvx;
        b->vy += dvy;
    }
}

bool fp_phys_drops_up(fp_phys_t *p)
{
    const fp_table_t *t = p->t;
    const float R = FP_BALL_R + 2.0f;
    for (int i = 0; i < FP_MAX_BALLS; i++) {
        const fp_ball_t *b = &p->ball[i];
        if (b->state != BS_FREE) continue;
        for (int k = 0; k < 3; k++) {
            const fp_seg_t *s = &t->seg[t->drop_seg[k]];
            float qx = b->x - s->x0, qy = b->y - s->y0;
            float u = qx * s->dx + qy * s->dy;
            if (u < 0) u = 0;
            if (u > s->len) u = s->len;
            float dx = b->x - (s->x0 + s->dx * u), dy = b->y - (s->y0 + s->dy * u);
            if (dx * dx + dy * dy < R * R) return false;
        }
    }
    for (int i = OB_DROP0; i <= OB_DROP2; i++) p->down[i] = 0;
    return true;
}

float fp_phys_flip_t(const fp_phys_t *p, int side)
{
    const fp_flipdef_t *d = &p->t->flip[side];
    float t = (p->flip[side].ang - d->rest) / (d->up - d->rest);
    return t < 0 ? 0 : (t > 1 ? 1 : t);
}

static void eject(fp_phys_t *p, int bi)
{
    fp_ball_t *b = &p->ball[bi];
    float a = (-115.0f + (frand(p) - 0.5f) * 12.0f) * PI_F / 180.0f;
    const float v = 640.0f;
    b->state = BS_FREE;
    b->vx = cosf(a) * v;
    b->vy = sinf(a) * v;
    b->saucer_skip = 1;
    event(p, EV_EJECT, bi, -1, v);
}

void fp_phys_saucer_release(fp_phys_t *p)
{
    p->saucer_keep = false;
    for (int i = 0; i < FP_MAX_BALLS; i++) {
        if (p->ball[i].state == BS_SAUCER) p->ball[i].hold = 0;
    }
}

/* ---- contacts ------------------------------------------------------------ */

/* the ball against a surface at normal (nx, ny) moving at (sx, sy): bounce
 * with restitution e and friction f; returns the speed into it (0: none) */
static float bounce(fp_ball_t *b, float nx, float ny, float sx, float sy, float e, float f)
{
    float rvx = b->vx - sx, rvy = b->vy - sy;
    float vn = rvx * nx + rvy * ny;
    if (vn >= 0) return 0;
    if (-vn < REST_E_MIN) e = 0;
    /* friction takes from the tangent only in a knock: a ball rolling
     * along a wall or resting on a flipper touches it every substep */
    float k = -vn / 320.0f;
    f *= k > 1.0f ? 1.0f : k;
    float tx = rvx - vn * nx, ty = rvy - vn * ny;
    rvx = tx * (1.0f - f) - e * vn * nx;
    rvy = ty * (1.0f - f) - e * vn * ny;
    b->vx = rvx + sx;
    b->vy = rvy + sy;
    return -vn;
}

static void obj_hit(fp_phys_t *p, int bi, int obj, float nx, float ny, float vn)
{
    fp_ball_t *b = &p->ball[bi];
    if (obj < 0) {
        if (vn > 600) event(p, EV_WALL, bi, -1, vn);
        return;
    }
    if (obj <= OB_BUMP2) {
        if (p->tilted || p->cool[obj] > 0) return;
        /* the skirt slams the ball away whatever it came in at */
        const float k = 920.0f;
        float v2 = b->vx * nx + b->vy * ny;
        if (v2 < k) {
            b->vx += (k - v2) * nx;
            b->vy += (k - v2) * ny;
        }
        p->cool[obj] = 0.05f;
        p->flash[obj] = 0.12f;
        event(p, EV_HIT, bi, obj, vn);
    } else if (obj == OB_SLING_L || obj == OB_SLING_R) {
        if (vn < 90 || p->tilted || p->cool[obj] > 0) return;
        /* the kick leans up the table, or it would send the ball straight
         * across into the other outlane */
        const float k = 640.0f;
        float kx = nx, ky = ny - 0.40f;
        float kl = sqrtf(kx * kx + ky * ky);
        b->vx += k * kx / kl;
        b->vy += k * ky / kl;
        p->cool[obj] = 0.12f;
        p->flash[obj] = 0.12f;
        event(p, EV_HIT, bi, obj, vn);
    } else if (OB_IS_DROP(obj)) {
        if (vn > 80 && !p->down[obj]) {
            p->down[obj] = 1;
            event(p, EV_HIT, bi, obj, vn);
        }
    }
}

static void collide_seg(fp_phys_t *p, int bi, const fp_seg_t *s)
{
    fp_ball_t *b = &p->ball[bi];
    const float R = FP_BALL_R;
    if (s->obj >= 0 && OB_IS_DROP(s->obj) && p->down[s->obj]) return;
    float qx = b->x - s->x0, qy = b->y - s->y0;
    float u = qx * s->dx + qy * s->dy;
    if (u < 0) u = 0;
    else if (u > s->len) u = s->len;
    float cx = s->x0 + s->dx * u, cy = s->y0 + s->dy * u;
    float dx = b->x - cx, dy = b->y - cy;
    float d2 = dx * dx + dy * dy;
    if (s->oneway) {
        /* passes going out (ball on the right of a -> b); while a ball is
         * going through it is ignored until it is clear of it */
        float side = s->dx * qy - s->dy * qx;
        if (d2 >= R * R) {
            b->gate_pass = 0;
            return;
        }
        if (side < 0) b->gate_pass = 1;
        if (b->gate_pass) return;
    }
    if (d2 >= R * R) return;
    float d = sqrtf(d2);
    float nx, ny;
    if (d < 1e-4f) {
        nx = -s->dy;
        ny = s->dx;
        d = 0;
    } else {
        nx = dx / d;
        ny = dy / d;
    }
    b->x += nx * (R - d);
    b->y += ny * (R - d);
    float vn = bounce(b, nx, ny, 0, 0, MAT_E[s->mat], MAT_F[s->mat]);
    if (vn > 0) obj_hit(p, bi, s->obj, nx, ny, vn);
}

static void collide_circ(fp_phys_t *p, int bi, const fp_circ_t *c)
{
    fp_ball_t *b = &p->ball[bi];
    const float R = FP_BALL_R + c->r;
    float dx = b->x - c->x, dy = b->y - c->y;
    float d2 = dx * dx + dy * dy;
    if (d2 >= R * R) return;
    float d = sqrtf(d2);
    float nx = d > 1e-4f ? dx / d : 0, ny = d > 1e-4f ? dy / d : -1;
    b->x = c->x + nx * R;
    b->y = c->y + ny * R;
    float vn = bounce(b, nx, ny, 0, 0, MAT_E[c->mat], MAT_F[c->mat]);
    /* a bumper fires on a touch, even a slow one */
    if (vn > 0 || (c->obj >= 0 && c->obj <= OB_BUMP2)) obj_hit(p, bi, c->obj, nx, ny, vn);
}

static void collide_flipper(fp_phys_t *p, int bi, int side)
{
    fp_ball_t *b = &p->ball[bi];
    const fp_flipdef_t *f = &p->t->flip[side];
    const fp_flip_t *fs = &p->flip[side];
    const float R = FP_BALL_R;
    float qx = b->x - f->x, qy = b->y - f->y;
    float reach = f->len + f->r0 + R;
    if (qx * qx + qy * qy > reach * reach) return;
    float ex = cosf(fs->ang), ey = sinf(fs->ang);
    float u = qx * ex + qy * ey;
    if (u < 0) u = 0;
    else if (u > f->len) u = f->len;
    float rr = f->r0 + (f->r1 - f->r0) * (u / f->len);
    float cx = f->x + ex * u, cy = f->y + ey * u;
    float dx = b->x - cx, dy = b->y - cy;
    float d2 = dx * dx + dy * dy;
    float lim = R + rr;
    if (d2 >= lim * lim) return;
    float d = sqrtf(d2);
    float nx = d > 1e-4f ? dx / d : ey, ny = d > 1e-4f ? dy / d : -ex;
    b->x = cx + nx * lim;
    b->y = cy + ny * lim;
    /* the surface under the ball moves with the flipper: omega x r */
    float px = cx + nx * rr - f->x, py = cy + ny * rr - f->y;
    float sx = -fs->omega * py, sy = fs->omega * px;
    bounce(b, nx, ny, sx, sy, MAT_E[MAT_FLIP], MAT_F[MAT_FLIP]);
}

static void collide_balls(fp_phys_t *p)
{
    const float R2 = FP_BALL_R * 2;
    for (int i = 0; i < FP_MAX_BALLS; i++) {
        fp_ball_t *a = &p->ball[i];
        if (a->state != BS_FREE) continue;
        for (int j = i + 1; j < FP_MAX_BALLS; j++) {
            fp_ball_t *b = &p->ball[j];
            if (b->state != BS_FREE && b->state != BS_PLUNGER && b->state != BS_SAUCER) continue;
            float dx = b->x - a->x, dy = b->y - a->y;
            float d2 = dx * dx + dy * dy;
            if (d2 >= R2 * R2 || d2 < 1e-6f) continue;
            float d = sqrtf(d2);
            float nx = dx / d, ny = dy / d;
            float over = R2 - d;
            bool bfixed = b->state != BS_FREE;
            if (bfixed) {
                a->x -= nx * over;
                a->y -= ny * over;
            } else {
                a->x -= nx * over * 0.5f;
                a->y -= ny * over * 0.5f;
                b->x += nx * over * 0.5f;
                b->y += ny * over * 0.5f;
            }
            float vb = bfixed ? 0 : b->vx * nx + b->vy * ny;
            float rel = (a->vx * nx + a->vy * ny) - vb;
            if (rel <= 0) continue;
            const float e = 0.9f;
            if (bfixed) {
                a->vx -= (1 + e) * rel * nx;
                a->vy -= (1 + e) * rel * ny;
            } else {
                float j2 = (1 + e) * rel * 0.5f;
                a->vx -= j2 * nx;
                a->vy -= j2 * ny;
                b->vx += j2 * nx;
                b->vy += j2 * ny;
            }
        }
    }
}

/* ---- the ramp ------------------------------------------------------------ */

static void ramp_pos(const fp_ramp_t *r, float s, float *x, float *y, float *h, float *dx, float *dy, float *dh)
{
    int i = 0;
    while (i < r->n - 2 && r->s[i + 1] < s) i++;
    float l = r->s[i + 1] - r->s[i];
    if (l < 1e-3f) l = 1e-3f;
    float k = (s - r->s[i]) / l;
    if (k < 0) k = 0;
    if (k > 1) k = 1;
    *x = r->x[i] + (r->x[i + 1] - r->x[i]) * k;
    *y = r->y[i] + (r->y[i + 1] - r->y[i]) * k;
    *h = r->h[i] + (r->h[i + 1] - r->h[i]) * k;
    *dx = (r->x[i + 1] - r->x[i]) / l;
    *dy = (r->y[i + 1] - r->y[i]) / l;
    *dh = (r->h[i + 1] - r->h[i]) / l;
}

static void step_ramp(fp_phys_t *p, int bi)
{
    const fp_ramp_t *r = &p->t->ramp;
    fp_ball_t *b = &p->ball[bi];
    float x, y, h, dx, dy, dh;
    ramp_pos(r, b->rs, &x, &y, &h, &dx, &dy, &dh);
    float a = p->t->grav * dy - G_UP * dh - (b->rv > 0 ? 160.0f : -160.0f);
    b->rv += a * FP_STEP;
    b->rs += b->rv * FP_STEP;
    if (b->rs >= r->total) {
        ramp_pos(r, r->total, &x, &y, &h, &dx, &dy, &dh);
        b->state = BS_FREE;
        b->x = b->px = x;
        b->y = b->py = y;
        b->h = 0;
        b->vx = dx * r->exit_speed;
        b->vy = dy * r->exit_speed;
        event(p, EV_RAMP_DONE, bi, -1, b->rv);
        return;
    }
    if (b->rs <= 0) {
        /* not enough: back down out of the mouth */
        ramp_pos(r, 0, &x, &y, &h, &dx, &dy, &dh);
        float v = -b->rv;
        if (v < 60) v = 60;
        b->state = BS_FREE;
        b->x = b->px = x - dx * 2.0f;
        b->y = b->py = y - dy * 2.0f;
        b->h = 0;
        b->vx = -dx * v;
        b->vy = -dy * v;
        event(p, EV_RAMP_FAIL, bi, -1, v);
        return;
    }
    ramp_pos(r, b->rs, &x, &y, &h, &dx, &dy, &dh);
    b->x = b->px = x;
    b->y = b->py = y;
    b->h = h;
    b->vx = dx * b->rv;
    b->vy = dy * b->rv;
    b->roll += fabsf(b->rv) * FP_STEP;
}

/* ---- triggers ------------------------------------------------------------ */

static void triggers(fp_phys_t *p, int bi)
{
    const fp_table_t *t = p->t;
    fp_ball_t *b = &p->ball[bi];
    for (int i = 0; i < TR_N; i++) {
        const fp_trig_t *g = &t->trig[i];
        bool down = b->py < g->y && b->y >= g->y;
        bool up = b->py >= g->y && b->y < g->y;
        if (!down && !up) continue;
        float x = (b->px + b->x) * 0.5f;
        if (x < g->x0 || x > g->x1) continue;
        if (i == TR_RAMP) {
            if (up) {
                b->state = BS_RAMP;
                b->rs = 1.0f;
                b->rv = -b->vy;
                b->h = 0;
                event(p, EV_RAMP_IN, bi, -1, b->rv);
                return;
            }
            continue;
        }
        if (i == TR_KICKBACK) {
            if (down && p->kickback && !p->tilted) {
                b->vy = -1500.0f - frand(p) * 120.0f;
                b->vx = 30.0f;
                p->kickback = false;
                event(p, EV_KICKBACK, bi, -1, 0);
            }
            continue;
        }
        event(p, EV_ROLL, bi, i, b->vy);
    }
}

/* ---- a ball, one substep -------------------------------------------------- */

static void step_ball(fp_phys_t *p, int bi)
{
    const fp_table_t *t = p->t;
    fp_ball_t *b = &p->ball[bi];
    switch (b->state) {
    case BS_PLUNGER:
        b->x = b->px = t->plunger_x;
        b->y = b->py = t->plunger_y + p->plunger_pull * 22.0f;
        b->vx = b->vy = 0;
        return;
    case BS_SAUCER:
        b->x = b->px = t->saucer_x;
        b->y = b->py = t->saucer_y;
        b->vx = b->vy = 0;
        if (p->saucer_keep) return;
        b->hold -= FP_STEP;
        if (b->hold <= 0) eject(p, bi);
        return;
    case BS_RAMP:
        step_ramp(p, bi);
        return;
    case BS_FREE:
        break;
    default:
        return;
    }
    if (b->y < 170 || b->x < 330) b->gate_pass = 0;
    b->px = b->x;
    b->py = b->y;
    b->vy += t->grav * FP_STEP;
    b->vx *= 1.0f - 0.12f * FP_STEP;
    b->vy *= 1.0f - 0.12f * FP_STEP;
    float sp2 = b->vx * b->vx + b->vy * b->vy;
    if (sp2 > VMAX * VMAX) {
        float k = VMAX / sqrtf(sp2);
        b->vx *= k;
        b->vy *= k;
    }
    b->x += b->vx * FP_STEP;
    b->y += b->vy * FP_STEP;
    b->roll += sqrtf(sp2) * FP_STEP;

    for (int it = 0; it < 2; it++) {
        int cx = (int)(b->x / CELL), cy = (int)(b->y / CELL);
        if (cx >= 0 && cy >= 0 && cx < p->gw && cy < p->gh) {
            int k = cy * p->gw + cx;
            for (int j = p->cell_at[k]; j < p->cell_at[k + 1]; j++) {
                uint16_t r = p->cell_ref[j];
                if (r & 0x8000) collide_circ(p, bi, &t->circ[r & 0x7FFF]);
                else collide_seg(p, bi, &t->seg[r]);
            }
        }
        collide_flipper(p, bi, 0);
        collide_flipper(p, bi, 1);
    }
    triggers(p, bi);
    if (b->state != BS_FREE) return;

    /* the saucer */
    {
        float dx = b->x - t->saucer_x, dy = b->y - t->saucer_y;
        float d2 = dx * dx + dy * dy;
        if (b->saucer_skip) {
            if (d2 > 22.0f * 22.0f) b->saucer_skip = 0;
        } else if (d2 < 8.0f * 8.0f && sp2 < SAUCER_GRAB * SAUCER_GRAB) {
            b->state = BS_SAUCER;
            b->hold = p->saucer_hold;
            b->vx = b->vy = 0;
            event(p, EV_SAUCER, bi, -1, sqrtf(sp2));
            return;
        }
    }
    /* back onto the plunger after a launch too weak to leave the lane */
    if (b->x > 338 && b->y > t->plunger_y - 4 && sp2 < 90.0f * 90.0f) {
        b->state = BS_PLUNGER;
        return;
    }
    if (b->y > FP_H + 18 || b->x < -30 || b->x > FP_W + 30 || b->y < -40) {
        b->state = BS_OFF;
        event(p, EV_DRAIN, bi, -1, 0);
        return;
    }
    /* stuck somewhere (a ball resting on a raised flipper is not) */
    bool cradled = (p->flip[0].held || p->flip[1].held) && b->y > 590;
    if (sp2 < 18.0f * 18.0f && b->x < 338 && !cradled) {
        b->still += FP_STEP;
        if (b->still > 3.0f) {
            b->still = 0;
            p->kicks++;
            b->vx += (frand(p) - 0.5f) * 400.0f;
            b->vy -= 200.0f + frand(p) * 200.0f;
        }
    } else {
        b->still = 0;
    }
}

void fp_phys_step(fp_phys_t *p, float dt)
{
    const fp_table_t *t = p->t;
    if (dt > 0.05f) dt = 0.05f;
    p->acc += dt;
    while (p->acc >= FP_STEP) {
        p->acc -= FP_STEP;
        for (int s = 0; s < 2; s++) {
            fp_flip_t *f = &p->flip[s];
            const fp_flipdef_t *d = &t->flip[s];
            float target = f->held ? d->up : d->rest;
            float dir = target > f->ang ? 1.0f : -1.0f;
            /* the coil pulls the flipper up from standing still: its speed
             * builds over the first ~10 ms of the stroke, so where the ball
             * sits on it sets the angle it leaves at */
            float sp;
            if (f->held) {
                float cur = fabsf(f->omega);
                sp = cur + FLIP_ACC * FP_STEP;
                if (sp > FLIP_UP) sp = FLIP_UP;
            } else {
                sp = FLIP_DOWN;
            }
            float na = f->ang + dir * sp * FP_STEP;
            if ((dir > 0 && na >= target) || (dir < 0 && na <= target)) {
                na = target;
                f->omega = 0;
            } else {
                f->omega = dir * sp;
            }
            f->ang = na;
        }
        for (int i = 0; i < OB_N; i++) {
            if (p->cool[i] > 0) p->cool[i] -= FP_STEP;
            if (p->flash[i] > 0) p->flash[i] -= FP_STEP;
        }
        for (int i = 0; i < FP_MAX_BALLS; i++) {
            if (p->ball[i].state != BS_OFF) step_ball(p, i);
        }
        collide_balls(p);
    }
}
