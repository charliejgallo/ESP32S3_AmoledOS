/*
 * MILA KART - the circuit (see kt_track.h)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
#include "kt_track.h"
#include "kt_mem.h"
#include "kt_render.h"
#include "kt_theme.h"

#include <math.h>
#include <string.h>

kt_track_t kt_trk;
float kt_cut_a0, kt_cut_a1, kt_cut_b0, kt_cut_b1;

/* The knots the line goes through; the flags hold from `f0` to `f1` of the
 * way (0..1) to the next one */
typedef struct {
    float x, y, z, hw;
    uint8_t flags;
    float f0, f1;
} knot_t;

static const knot_t BAY[] = {
    { -70, -155, 2.4f, 7.5f, 0, 0, 0 },         /* the port, along the beach */
    { 0, -158, 2.4f, 7.5f, 0, 0, 0 },
    { 65, -152, 2.6f, 7.2f, 0, 0, 0 },
    { 118, -128, 3.2f, 7.0f, TF_BRIDGE, 0.55f, 1 },
    { 150, -82, 5.0f, 6.5f, TF_BRIDGE, 0, 1 },  /* the bridge over the inlet */
    { 143, -30, 6.4f, 6.5f, TF_BRIDGE, 0, 0.35f },
    { 100, 8, 8.4f, 6.8f, TF_BRIDGE, 0.62f, 1 },
    { 45, 28, 12.0f, 6.5f, TF_BRIDGE, 0, 0.75f },   /* over the other road */
    { -20, 50, 13.4f, 6.8f, 0, 0, 0 },
    { -78, 84, 12.4f, 7.0f, 0, 0, 0 },
    { -112, 128, 10.0f, 7.2f, 0, 0, 0 },
    { -92, 172, 8.4f, 7.2f, TF_TUNNEL, 0.75f, 1 },
    { -38, 186, 7.4f, 7.0f, TF_TUNNEL, 0, 0.70f },
    { 30, 178, 7.0f, 7.0f, 0, 0, 0 },
    { 92, 160, 7.6f, 7.0f, 0, 0, 0 },
    { 136, 122, 9.0f, 7.0f, 0, 0, 0 },
    { 118, 84, 10.0f, 7.0f, 0, 0, 0 },
    { 70, 56, 8.0f, 7.0f, 0, 0, 0 },
    { 24, 30, 4.4f, 7.0f, 0, 0, 0 },            /* under the viaduct */
    { -20, -2, 3.8f, 7.0f, 0, 0, 0 },
    { -74, -22, 3.6f, 7.0f, 0, 0, 0 },
    { -132, -32, 3.2f, 7.2f, 0, 0, 0 },
    { -174, -62, 2.8f, 7.5f, 0, 0, 0 },
    { -178, -110, 2.5f, 7.5f, 0, 0, 0 },
    { -136, -146, 2.4f, 7.5f, 0, 0, 0 },
};
static const kt_pad_t BAY_P[] = { { 345, 2.6f, 9, 2.4f }, { 690, -2.6f, 9, 2.4f }, { 976, 0, 10, 2.8f }, { 1140, -3, 9, 2.4f } };
static const kt_spot_t BAY_C[] = {
    { 150, -4.5f }, { 150, -1.5f }, { 150, 1.5f }, { 150, 4.5f },
    { 440, -3 }, { 440, 0 }, { 440, 3 },
    { 800, -4 }, { 800, -1.3f }, { 800, 1.3f }, { 800, 4 },
    { 1190, -3.6f }, { 1190, 0 }, { 1190, 3.6f },
};

/* Up a mesa, over the road one comes back by, a loop round its far end, a
 * canyon to leap with little weight and an arch of rock */
static const knot_t RUST[] = {
    { -180, -90, 4.0f, 8.0f, 0, 0, 0 },
    { -187, -20, 4.4f, 8.0f, 0, 0, 0 },
    { -172, 55, 5.4f, 7.6f, 0, 0, 0 },
    { -130, 110, 8.4f, 7.4f, 0, 0, 0 },
    { -70, 132, 12.4f, 7.2f, 0, 0, 0 },
    { -20, 110, 16.0f, 7.0f, TF_BRIDGE, 0.10f, 1 },     /* over the other road */
    { 12, 62, 17.6f, 7.0f, TF_BRIDGE, 0, 0.45f },
    { 62, 34, 17.0f, 7.2f, 0, 0, 0 },
    { 118, 30, 15.0f, 7.4f, 0, 0, 0 },
    { 168, 56, 12.6f, 7.4f, 0, 0, 0 },
    { 192, 110, 10.2f, 7.4f, 0, 0, 0 },
    { 168, 164, 8.4f, 7.4f, 0, 0, 0 },
    { 112, 184, 7.0f, 7.4f, 0, 0, 0 },
    { 56, 160, 6.2f, 7.4f, 0, 0, 0 },
    { 14, 106, 5.8f, 7.2f, 0, 0, 0 },
    { -34, 62, 5.8f, 7.2f, 0, 0, 0 },
    { -84, 20, 6.0f, 7.2f, 0, 0, 0 },
    { -78, -40, 6.6f, 7.2f, 0, 0, 0 },
    { -20, -66, 8.6f, 7.4f, 0, 0, 0 },
    { 46, -54, 10.6f, 7.6f, 0, 0, 0 },
    { 108, -66, 8.0f, 7.8f, 0, 0, 0 },
    { 166, -96, 6.4f, 7.4f, 0, 0, 0 },
    { 164, -158, 5.2f, 7.4f, 0, 0, 0 },
    { 100, -186, 4.6f, 7.4f, 0, 0, 0 },
    { 24, -166, 4.4f, 7.4f, 0, 0, 0 },
    { -50, -176, 4.4f, 7.4f, TF_TUNNEL, 0.10f, 0.95f },
    { -120, -174, 4.2f, 7.6f, 0, 0, 0 },
    { -164, -140, 4.0f, 8.0f, 0, 0, 0 },
};
static const kt_pad_t RUST_P[] = { { 150, 2.8f, 9, 2.4f }, { 905, -2.6f, 9, 2.4f }, { 1196, 0, 10, 2.8f }, { 1530, 2.6f, 9, 2.4f } };
static const kt_spot_t RUST_C[] = {
    { 110, -4.5f }, { 110, -1.5f }, { 110, 1.5f }, { 110, 4.5f },
    { 500, -3.6f }, { 500, 0 }, { 500, 3.6f },
    { 850, -4 }, { 850, -1.3f }, { 850, 1.3f }, { 850, 4 },
    { 1140, -3.6f }, { 1140, 0 }, { 1140, 3.6f },
    { 1500, -4 }, { 1500, -1.3f }, { 1500, 1.3f }, { 1500, 4 },
};

/* Tight, between heaps: a gangway, a leap off a ramp of plates and a pipe */
static const knot_t SCRAP[] = {
    { -90, 172, 3.0f, 7.6f, 0, 0, 0 },
    { -10, 176, 3.0f, 7.6f, 0, 0, 0 },
    { 70, 170, 3.2f, 7.4f, 0, 0, 0 },
    { 134, 150, 4.2f, 7.2f, 0, 0, 0 },
    { 172, 100, 6.4f, 7.0f, 0, 0, 0 },
    { 152, 44, 8.6f, 7.0f, 0, 0, 0 },
    { 96, 30, 10.0f, 6.8f, TF_BRIDGE, 0.25f, 1 },
    { 48, 58, 10.4f, 6.8f, TF_BRIDGE, 0, 0.60f },
    { 4, 86, 9.8f, 7.0f, 0, 0, 0 },
    { -46, 62, 8.4f, 7.0f, 0, 0, 0 },
    { -52, 6, 7.0f, 7.0f, 0, 0, 0 },
    { -6, -30, 6.8f, 7.0f, 0, 0, 0 },
    { 58, -34, 8.0f, 7.2f, 0, 0, 0 },
    { 122, -40, 5.6f, 7.4f, 0, 0, 0 },
    { 166, -86, 4.4f, 7.2f, 0, 0, 0 },
    { 142, -150, 3.4f, 7.2f, 0, 0, 0 },
    { 78, -168, 3.2f, 7.2f, TF_TUNNEL, 0.55f, 1 },
    { 22, -132, 4.0f, 7.0f, TF_TUNNEL, 0, 0.40f },
    { -28, -100, 5.0f, 7.0f, 0, 0, 0 },
    { -80, -112, 5.0f, 7.0f, 0, 0, 0 },
    { -122, -160, 4.0f, 7.2f, 0, 0, 0 },
    { -176, -142, 3.2f, 7.2f, 0, 0, 0 },
    { -190, -80, 3.4f, 7.2f, 0, 0, 0 },
    { -152, -34, 4.6f, 7.0f, 0, 0, 0 },
    { -128, 16, 5.4f, 7.0f, 0, 0, 0 },
    { -166, 64, 5.0f, 7.0f, 0, 0, 0 },
    { -186, 120, 4.0f, 7.2f, 0, 0, 0 },
    { -150, 162, 3.2f, 7.4f, 0, 0, 0 },
};
static const kt_pad_t SCRAP_P[] = { { 130, -2.6f, 9, 2.4f }, { 738, 0, 10, 2.8f }, { 1112, 0, 9, 2.4f }, { 1580, 2.4f, 9, 2.4f } };
static const kt_spot_t SCRAP_C[] = {
    { 95, -4.5f }, { 95, -1.5f }, { 95, 1.5f }, { 95, 4.5f },
    { 455, -3 }, { 455, 0 }, { 455, 3 },
    { 830, -4 }, { 830, -1.3f }, { 830, 1.3f }, { 830, 4 },
    { 1180, -3.4f }, { 1180, 0 }, { 1180, 3.4f },
    { 1445, -3.4f }, { 1445, 0 }, { 1445, 3.4f },
};

/* Round a pond and over it, through a hollow log, and a stretch that winds
 * between the mushrooms */
static const knot_t GARDEN[] = {
    { 60, -174, 3.0f, 7.4f, 0, 0, 0 },
    { 0, -176, 3.0f, 7.4f, 0, 0, 0 },
    { -65, -166, 3.4f, 7.2f, 0, 0, 0 },
    { -125, -136, 4.4f, 7.0f, 0, 0, 0 },
    { -150, -80, 5.6f, 7.0f, 0, 0, 0 },
    { -112, -36, 6.2f, 7.0f, 0, 0, 0 },
    { -50, -22, 6.0f, 6.6f, TF_BRIDGE, 0.05f, 1 },      /* over the pond */
    { 12, -12, 6.2f, 6.6f, TF_BRIDGE, 0, 0.95f },
    { 66, 14, 6.8f, 7.0f, 0, 0, 0 },
    { 88, 68, 8.2f, 7.0f, 0, 0, 0 },
    { 50, 114, 9.6f, 7.0f, 0, 0, 0 },
    { -10, 120, 10.6f, 7.0f, TF_TUNNEL, 0.70f, 1 },
    { -56, 86, 11.2f, 7.0f, TF_TUNNEL, 0, 0.72f },
    { -106, 68, 11.4f, 7.0f, 0, 0, 0 },
    { -160, 90, 11.0f, 7.0f, 0, 0, 0 },
    { -184, 144, 10.0f, 7.2f, 0, 0, 0 },
    { -140, 184, 9.4f, 7.2f, 0, 0, 0 },
    { -70, 180, 9.4f, 7.2f, 0, 0, 0 },
    { 0, 166, 8.0f, 7.2f, 0, 0, 0 },
    { 70, 180, 8.0f, 7.2f, 0, 0, 0 },
    { 136, 166, 9.0f, 7.0f, 0, 0, 0 },
    { 178, 118, 9.8f, 7.0f, 0, 0, 0 },
    { 162, 58, 9.4f, 7.0f, 0, 0, 0 },
    { 182, 0, 7.8f, 7.0f, 0, 0, 0 },
    { 150, -52, 6.0f, 7.0f, 0, 0, 0 },
    { 166, -106, 4.6f, 7.0f, 0, 0, 0 },
    { 128, -158, 3.6f, 7.2f, 0, 0, 0 },
};
static const kt_pad_t GARDEN_P[] = { { 120, -2.6f, 9, 2.4f }, { 520, 2.4f, 9, 2.4f }, { 1000, 0, 10, 2.8f }, { 1175, 2.6f, 9, 2.4f } };
static const kt_spot_t GARDEN_C[] = {
    { 150, -4.2f }, { 150, -1.4f }, { 150, 1.4f }, { 150, 4.2f },
    { 440, -3 }, { 440, 0 }, { 440, 3 },
    { 800, -3.6f }, { 800, 0 }, { 800, 3.6f },
    { 1140, -4 }, { 1140, -1.3f }, { 1140, 1.3f }, { 1140, 4 },
    { 1350, -3.4f }, { 1350, 0 }, { 1350, 3.4f },
    { 1590, -3.4f }, { 1590, 0 }, { 1590, 3.4f },
};

/* The jump: the road rises to a lip, is missing for a while and goes on
 * lower. By metres, so it does not depend on the knots. The cut: near which
 * place one leaves the road and near which one comes back */
#define JUMP_UP 16.0f
#define LIST(a) a, (int)(sizeof a / sizeof a[0])
static const struct {
    const knot_t *k;
    int nk;
    const kt_pad_t *p;
    int np;
    const kt_spot_t *c;
    int nc;
    float jump, gap, wet[4], from[2], to[2];
} CIRC[KW_WORLDS] = {
    [KW_BAY] = { LIST(BAY), LIST(BAY_P), LIST(BAY_C), 1008, 14, { 105, 999, -999, 0 }, { -86, -25 }, { -60, -155 } },
    [KW_RUST] = { LIST(RUST), LIST(RUST_P), LIST(RUST_C), 1232, 20, { 1, 0, 0, 0 }, { -34, 62 }, { -20, -66 } },
    [KW_SCRAP] = { LIST(SCRAP), LIST(SCRAP_P), LIST(SCRAP_C), 774, 14, { 1, 0, 0, 0 }, { 110, 32 }, { -6, -30 } },
    [KW_GARDEN] = { LIST(GARDEN), LIST(GARDEN_P), LIST(GARDEN_C), 1034, 14, { -60, 72, -70, 40 }, { 178, 0 }, { 140, -150 } },
};
static int s_c;

const kt_pad_t  *kt_pads;
const kt_spot_t *kt_capsules;
int   kt_npads, kt_ncapsules;
float kt_jump_at, kt_jump_gap, kt_wet[4];

static float cr(float a, float b, float c, float d, float t)
{
    return 0.5f * (2 * b + (c - a) * t + (2 * a - 5 * b + 4 * c - d) * t * t + (3 * b - a - 3 * c + d) * t * t * t);
}

static void at(int c_, float k, float o[4], uint8_t *flags)
{
    const knot_t *K = CIRC[c_].k;
    const int NK = CIRC[c_].nk;
    int i = (int)k;
    float t = k - (float)i;
    i %= NK;
    const knot_t *a = &K[(i + NK - 1) % NK], *b = &K[i], *c = &K[(i + 1) % NK], *d = &K[(i + 2) % NK];
    o[0] = cr(a->x, b->x, c->x, d->x, t);
    o[1] = cr(a->y, b->y, c->y, d->y, t);
    o[2] = cr(a->z, b->z, c->z, d->z, t);
    o[3] = b->hw + (c->hw - b->hw) * t;
    *flags = b->flags && t >= b->f0 && t < b->f1 ? b->flags : 0;
}

void kt_track_shape(int world, float (*xy)[2], int n)
{
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f, p[4];
    uint8_t f;
    for (int i = 0; i < n; i++) {
        at(world, (float)CIRC[world].nk * (float)i / (float)n, p, &f);
        xy[i][0] = p[0];
        xy[i][1] = p[1];
        if (p[0] < x0) x0 = p[0];
        if (p[0] > x1) x1 = p[0];
        if (p[1] < y0) y0 = p[1];
        if (p[1] > y1) y1 = p[1];
    }
    float w = x1 - x0 > y1 - y0 ? x1 - x0 : y1 - y0;
    for (int i = 0; i < n; i++) {
        xy[i][0] = (xy[i][0] - (x0 + x1 - w) * 0.5f) / w;
        xy[i][1] = 1 - (xy[i][1] - (y0 + y1 - w) * 0.5f) / w;
    }
}

bool kt_track_init(int world)
{
    enum { FINE = 24 };
    s_c = world < 0 || world >= KW_WORLDS ? 0 : world;
    const int NK = CIRC[s_c].nk;
    kt_pads = CIRC[s_c].p;
    kt_npads = CIRC[s_c].np;
    kt_capsules = CIRC[s_c].c;
    kt_ncapsules = CIRC[s_c].nc;
    kt_jump_at = CIRC[s_c].jump;
    kt_jump_gap = CIRC[s_c].gap;
    memcpy(kt_wet, CIRC[s_c].wet, sizeof kt_wet);
    int nf = NK * FINE;
    float *len = kt_malloc(sizeof(float) * (size_t)(nf + 1));
    if (!len) return false;
    float p[4], q[4];
    uint8_t f;
    at(s_c, 0, p, &f);
    len[0] = 0;
    for (int i = 1; i <= nf; i++) {
        at(s_c, (float)i / FINE, q, &f);
        float dx = q[0] - p[0], dy = q[1] - p[1];
        len[i] = len[i - 1] + sqrtf(dx * dx + dy * dy);
        memcpy(p, q, sizeof p);
    }
    kt_track_t *t = &kt_trk;
    t->len = len[nf];
    t->n = (int)(t->len / 2.0f + 0.5f);
    t->step = t->len / (float)t->n;
    t->p = kt_calloc(sizeof(kt_tp_t) * (size_t)t->n);
    if (!t->p) {
        kt_free(len);
        return false;
    }
    int j = 0;
    for (int i = 0; i < t->n; i++) {
        float s = (float)i * t->step;
        while (j < nf - 1 && len[j + 1] < s) j++;
        float k = ((float)j + (s - len[j]) / (len[j + 1] - len[j])) / FINE;
        kt_tp_t *o = &t->p[i];
        at(s_c, k, p, &o->flags);
        o->x = p[0];
        o->y = p[1];
        o->z = p[2];
        o->hw = p[3];
    }
    kt_free(len);
    int n = t->n;
    /* the knots' curve bends by jerks: the points are pulled to the mean of
     * their neighbours a few times and the wheel turns once in a bend */
    for (int k = 0; k < 36; k++) {
        float px = t->p[n - 1].x, py = t->p[n - 1].y, x0 = t->p[0].x, y0 = t->p[0].y;
        for (int i = 0; i < n; i++) {
            kt_tp_t *o = &t->p[i];
            float nx = i == n - 1 ? x0 : t->p[i + 1].x, ny = i == n - 1 ? y0 : t->p[i + 1].y;
            float x = o->x, y = o->y;
            o->x = x * 0.5f + (px + nx) * 0.25f;
            o->y = y * 0.5f + (py + ny) * 0.25f;
            px = x;
            py = y;
        }
    }
    for (int i = 0; i < n; i++) {
        float s = (float)i * t->step;
        kt_tp_t *o = &t->p[i];
        if (s >= kt_jump_at - JUMP_UP && s < kt_jump_at + 0.01f) {
            float k = (s - (kt_jump_at - JUMP_UP)) / JUMP_UP;
            o->z += 2.3f * k * k;
            o->flags |= TF_RAMP | TF_BRIDGE;
        }
        if (s > kt_jump_at - t->step * 0.5f && s < kt_jump_at + kt_jump_gap) o->flags = TF_GAP;
        else if (s >= kt_jump_at + kt_jump_gap && s < kt_jump_at + kt_jump_gap + 8) o->flags |= TF_BRIDGE;
    }
    for (int i = 0; i < n; i++) {
        kt_tp_t *o = &t->p[i];
        const kt_tp_t *a = &t->p[kt_seg_wrap(i - 1)], *b = &t->p[kt_seg_wrap(i + 1)];
        float dx = b->x - a->x, dy = b->y - a->y, l = sqrtf(dx * dx + dy * dy);
        o->tx = dx / l;
        o->ty = dy / l;
        o->slope = (b->z - o->z) / t->step;
    }
    for (int i = 0; i < n; i++) {
        kt_tp_t *o = &t->p[i];
        const kt_tp_t *a = &t->p[kt_seg_wrap(i - 3)], *b = &t->p[kt_seg_wrap(i + 3)];
        o->curve = (a->tx * b->ty - a->ty * b->tx) / (6 * t->step);
    }
    /* The good line: towards the inside of the bend, prepared from before,
     * and smooth. The mean of the bends around, wide */
    for (int i = 0; i < n; i++) {
        float m = 0, w = 0, mx = 0;
        for (int k = -14; k <= 14; k++) {
            float c = t->p[kt_seg_wrap(i + k)].curve, g = 15.0f - (float)(k < 0 ? -k : k);
            m += c * g;
            w += g;
            if (k >= -3 && k <= 6 && fabsf(c) > mx) mx = fabsf(c);
        }
        kt_tp_t *o = &t->p[i];
        o->line = kt_clamp(m / w * 150.0f, -0.62f, 0.62f) * o->hw;
        o->vmax = mx > 0.004f ? sqrtf(16.0f / mx) : 60;
        if (fabsf(m / w) > 0.0105f && !(o->flags & (TF_BRIDGE | TF_GAP | TF_TUNNEL))) o->flags |= TF_KERB;
    }
    /* the cut: from where one leaves to where one comes back */
    kt_on_t e;
    const float *fr = CIRC[s_c].from, *to = CIRC[s_c].to;
    kt_track_find(fr[0], fr[1], n * 3 / 4, n, &e);
    kt_cut_a0 = e.s - 10;
    kt_cut_a1 = e.s + 160;
    kt_track_find(to[0], to[1], 4, n, &e);
    kt_cut_b0 = s_c == KW_BAY ? kt_cut_a0 + 90 : e.s - 40;
    kt_cut_b1 = s_c == KW_BAY ? e.s + 20 : e.s + 50 - t->len;       /* its middle is asked for a turn later */
    return true;
}

void kt_track_free(void)
{
    kt_free(kt_trk.p);
    memset(&kt_trk, 0, sizeof kt_trk);
}

void kt_track_find(float x, float y, int seg, int around, kt_on_t *o)
{
    const kt_track_t *t = &kt_trk;
    int best = seg;
    float bd = 1e18f, bt = 0;
    int from = -around, to = around;
    if (2 * around + 1 >= t->n) {
        from = 0;
        to = t->n - 1;
        seg = 0;
    }
    for (int k = from; k <= to; k++) {
        int i = kt_seg_wrap(seg + k);
        const kt_tp_t *a = &t->p[i], *b = &t->p[kt_seg_wrap(i + 1)];
        float dx = b->x - a->x, dy = b->y - a->y;
        float u = ((x - a->x) * dx + (y - a->y) * dy) / (dx * dx + dy * dy);
        u = kt_clamp(u, 0, 1);
        float ex = x - a->x - dx * u, ey = y - a->y - dy * u, d = ex * ex + ey * ey;
        if (d < bd) {
            bd = d;
            best = i;
            bt = u;
        }
    }
    const kt_tp_t *a = &t->p[best], *b = &t->p[kt_seg_wrap(best + 1)];
    float tx = a->tx + (b->tx - a->tx) * bt, ty = a->ty + (b->ty - a->ty) * bt;
    float l = 1.0f / sqrtf(tx * tx + ty * ty);
    o->seg = best;
    o->tx = tx * l;
    o->ty = ty * l;
    o->s = ((float)best + bt) * t->step;
    float cx = a->x + (b->x - a->x) * bt, cy = a->y + (b->y - a->y) * bt;
    o->lat = -(x - cx) * o->ty + (y - cy) * o->tx;
    o->z = a->z + (b->z - a->z) * bt;
    o->slope = a->slope;
    o->hw = a->hw + (b->hw - a->hw) * bt;
    o->flags = a->flags;
}

void kt_track_at(float s, float lat, kt_on_t *o, float *x, float *y)
{
    const kt_track_t *t = &kt_trk;
    while (s < 0) s += t->len;
    while (s >= t->len) s -= t->len;
    float k = s / t->step;
    int i = (int)k;
    if (i >= t->n) i = t->n - 1;
    float u = k - (float)i;
    const kt_tp_t *a = &t->p[i], *b = &t->p[kt_seg_wrap(i + 1)];
    float tx = a->tx + (b->tx - a->tx) * u, ty = a->ty + (b->ty - a->ty) * u;
    float l = 1.0f / sqrtf(tx * tx + ty * ty);
    o->seg = i;
    o->s = s;
    o->lat = lat;
    o->tx = tx * l;
    o->ty = ty * l;
    o->z = a->z + (b->z - a->z) * u;
    o->slope = a->slope;
    o->hw = a->hw + (b->hw - a->hw) * u;
    o->flags = a->flags;
    *x = a->x + (b->x - a->x) * u - o->ty * lat;
    *y = a->y + (b->y - a->y) * u + o->tx * lat;
}
