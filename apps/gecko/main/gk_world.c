/*
 * GECKO - the causeway's generator (see gk_world.h)
 */
#include "gk_world.h"
#include "gk_gfx.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define FREE_MARGIN     4.2f        /* a new run keeps this clear of the old  */
#define LEN_MIN         30.0f
#define LEN_MAX         96.0f
#define FIRST_CLEAR     44.0f       /* the first run starts with no obstacles */

float gk_world_speed(float s)
{
    return 8.5f + 9.5f * (1.0f - expf(-s * (1.0f / 2400.0f)));
}

static float frand(gk_world_t *w) { return gk_randf(&w->rng); }
static int irand(gk_world_t *w, int n) { return (int)(gk_rand(&w->rng) % (uint32_t)n); }

static int slot_new(gk_world_t *w)
{
    for (int i = 0; i < GK_RUNS; i++) {
        if (!w->run[i].used) {
            memset(&w->run[i], 0, sizeof(gk_run_t));
            w->run[i].used = 1;
            return i;
        }
    }
    return -1;
}

gk_run_t *gk_world_chain(gk_world_t *w, int k)
{
    return k >= 0 && k < w->nchain ? &w->run[w->chain[k]] : NULL;
}

/* (s, d) on a run to the world */
static void run_point(const gk_run_t *r, float s, float d, float *x, float *z)
{
    int rh = (r->h + 1) & 3;
    *x = r->ax + gk_hx(r->h) * s + gk_hx(rh) * d;
    *z = r->az + gk_hz(r->h) * s + gk_hz(rh) * d;
}

static gk_rect_t run_rect(const gk_run_t *r, float sa, float sb, float half)
{
    float x0, z0, x1, z1;
    run_point(r, sa, -half, &x0, &z0);
    run_point(r, sb, half, &x1, &z1);
    gk_rect_t q = { x0 < x1 ? x0 : x1, z0 < z1 ? z0 : z1, x0 < x1 ? x1 : x0, z0 < z1 ? z1 : z0 };
    return q;
}

static inline int cell_i(float v) { return (int)floorf(v * (1.0f / GK_CELL) + 0.5f); }

/* ---------------------------------------------------------------------------
 * The map
 * ------------------------------------------------------------------------- */

static inline uint8_t *cellp(gk_world_t *w, int i, int j)
{
    return &w->map[((j & (GK_MAP - 1)) << GK_MAP_SH) | (i & (GK_MAP - 1))];
}

/* Every cell of a piece: the outer ring of cells is curb, the rest paving;
 * paving overwrites curb (where two runs overlap, the one's lanes run into
 * the other's), curb writes only on void. The rows at a piece's ends are
 * curb where the piece ends (a gap, the far side of the last square), not
 * where it goes on into its neighbour. */
static void stamp_piece(gk_world_t *w, const gk_run_t *r, const gk_rect_t *p, float sa, float sb,
                        bool curb_a, bool curb_b)
{
    int i0 = cell_i(p->x0), i1 = cell_i(p->x1), j0 = cell_i(p->z0), j1 = cell_i(p->z1);
    int ns = (r->h & 1) == 0;
    uint8_t curb = GK_CELL_VAL(r->theme, ns ? CL_CURB_NS : CL_CURB_EW);
    uint8_t pave = GK_CELL_VAL(r->theme, CL_PAVE);
    uint8_t junc = GK_CELL_VAL(r->theme, CL_JUNC);
    float hx = gk_hx(r->h), hz = gk_hz(r->h);
    int rh = (r->h + 1) & 3;
    float rx = gk_hx(rh), rz = gk_hz(rh);
    for (int j = j0; j < j1; j++) {
        for (int i = i0; i < i1; i++) {
            float cx = ((float)i + 0.5f) * GK_CELL - r->ax, cz = ((float)j + 0.5f) * GK_CELL - r->az;
            float s = cx * hx + cz * hz, d = cx * rx + cz * rz;
            bool edge = fabsf(d) > GK_HALF - GK_CELL;
            if (curb_a && s < sa + GK_CELL) edge = true;
            if (curb_b && s > sb - GK_CELL) edge = true;
            uint8_t *c = cellp(w, i, j);
            if (edge) {
                if (*c == 0) *c = curb;
            } else {
                bool sq = s < GK_HALF || s > r->len - GK_HALF;
                if (sq) *c = junc;
                else if ((*c & 7) != CL_JUNC) *c = pave;
            }
        }
    }
}

static void stamp_run(gk_world_t *w, gk_run_t *r)
{
    /* the pieces run along s; the cuts between them are the gaps */
    for (int k = 0; k < r->npiece; k++) {
        const gk_rect_t *p = &r->piece[k];
        /* the piece's own along-range, back from its rectangle */
        float sa, sb;
        float x0 = p->x0 - r->ax, x1 = p->x1 - r->ax, z0 = p->z0 - r->az, z1 = p->z1 - r->az;
        switch (r->h) {
        case 0: sa = z0; sb = z1; break;
        case 1: sa = x0; sb = x1; break;
        case 2: sa = -z1; sb = -z0; break;
        default: sa = -x1; sb = -x0; break;
        }
        stamp_piece(w, r, p, sa, sb, true, true);
    }
    r->stamped = 1;
}

static void clear_rect(gk_world_t *w, const gk_rect_t *p)
{
    int i0 = cell_i(p->x0), i1 = cell_i(p->x1), j0 = cell_i(p->z0), j1 = cell_i(p->z1);
    for (int j = j0; j < j1; j++)
        for (int i = i0; i < i1; i++) *cellp(w, i, j) = 0;
}

static bool rects_touch(const gk_rect_t *a, const gk_rect_t *b)
{
    return a->x0 < b->x1 + 0.01f && b->x0 < a->x1 + 0.01f && a->z0 < b->z1 + 0.01f && b->z0 < a->z1 + 0.01f;
}

/* takes a run out of the map, and stamps back whatever shared its cells */
static void unstamp_run(gk_world_t *w, int slot)
{
    gk_run_t *r = &w->run[slot];
    if (!r->stamped) return;
    for (int k = 0; k < r->npiece; k++) clear_rect(w, &r->piece[k]);
    r->stamped = 0;
    for (int i = 0; i < GK_RUNS; i++) {
        gk_run_t *o = &w->run[i];
        if (i == slot || !o->used || !o->stamped) continue;
        bool touch = false;
        for (int a = 0; a < r->npiece && !touch; a++)
            for (int b = 0; b < o->npiece && !touch; b++) touch = rects_touch(&r->piece[a], &o->piece[b]);
        if (touch) stamp_run(w, o);
    }
}

static void free_slot(gk_world_t *w, int slot)
{
    if (slot < 0) return;
    unstamp_run(w, slot);
    w->run[slot].used = 0;
}

/* is the ground clear for a run from B along heading h for len metres? (its
 * first square is the corner it starts at, already causeway) */
static bool clear_for(gk_world_t *w, float bx, float bz, int h, float len)
{
    gk_run_t t;
    memset(&t, 0, sizeof t);
    t.ax = bx;
    t.az = bz;
    t.h = (uint8_t)h;
    gk_rect_t q = run_rect(&t, GK_HALF + 0.3f, len + GK_HALF + FREE_MARGIN, GK_HALF + FREE_MARGIN);
    int i0 = cell_i(q.x0), i1 = cell_i(q.x1), j0 = cell_i(q.z0), j1 = cell_i(q.z1);
    for (int j = j0; j < j1; j++)
        for (int i = i0; i < i1; i++)
            if (*cellp(w, i, j)) return false;
    return true;
}

/* ---------------------------------------------------------------------------
 * What a run carries
 * ------------------------------------------------------------------------- */

static gk_item_t *item_add(gk_run_t *r, int type, float s, float d, float y)
{
    if (r->nitem >= GK_ITEMS) return NULL;
    gk_item_t *it = &r->item[r->nitem++];
    memset(it, 0, sizeof *it);
    it->type = (uint8_t)type;
    it->s = s;
    it->y = y;
    run_point(r, s, d, &it->x, &it->z);
    return it;
}

static float lane_d(int lane) { return (float)(lane - 1) * GK_LANE; }

static void coin_line(gk_run_t *r, int lane, float s, float s_end)
{
    for (; s < s_end; s += 1.6f) {
        gk_item_t *c = item_add(r, IT_COIN, s, lane_d(lane), 0.55f);
        if (c) c->lanes = (uint8_t)(1 << lane);
    }
}

/* an arc of coins over something to jump, the jump's own curve */
static void coin_arc(gk_run_t *r, int lane, float s_mid, float v)
{
    const float vy = 5.6f, g = 16.0f, air = 2.0f * vy / g;
    for (int k = 0; k < 5; k++) {
        float t = air * (0.12f + 0.19f * (float)k);
        float y = vy * t - 0.5f * g * t * t;
        gk_item_t *c = item_add(r, IT_COIN, s_mid + v * (t - air * 0.5f), lane_d(lane), 0.55f + y);
        if (c) c->lanes = (uint8_t)(1 << lane);
    }
}

static void fill_items(gk_world_t *w, gk_run_t *r, float gaps[][2], int *ngap)
{
    *ngap = 0;
    float s = r->s0 <= 0.0f ? FIRST_CLEAR : GK_HALF + 10.0f;
    float s_end = r->len - GK_HALF - 9.0f;
    while (s < s_end) {
        float sg = w->s_off + r->s0 + s;
        float v = gk_world_speed(sg);
        float diff = (sg - 150.0f) * (1.0f / 2600.0f);
        if (diff < 0) diff = 0;
        if (diff > 1) diff = 1;
        float gap_t = 1.35f - 0.55f * diff;
        int roll = irand(w, 100);
        int type = roll < 26 ? IT_LOW : roll < 46 ? IT_HIGH : roll < 82 ? IT_BLOCK : IT_GAP;
        if (type == IT_GAP && (sg < 260.0f || s > s_end - 6.0f || *ngap >= GK_PIECES - 1)) type = IT_LOW;
        gk_item_t *it = NULL;
        int free_lane = irand(w, 3);
        switch (type) {
        case IT_LOW: {
            bool one = irand(w, 100) < 35;
            it = item_add(r, IT_LOW, s, one ? lane_d(free_lane) : 0.0f, 0);
            if (it) {
                it->len = 0.6f;
                it->lanes = one ? (uint8_t)(1 << free_lane) : 7;
                it->var = (uint8_t)(one ? 1 : 0);
            }
            if (irand(w, 100) < 55) coin_arc(r, one ? free_lane : irand(w, 3), s + 0.3f, v);
            break;
        }
        case IT_HIGH:
            it = item_add(r, IT_HIGH, s, 0.0f, 0);
            if (it) {
                it->len = 0.5f;
                it->lanes = 7;
            }
            break;
        case IT_BLOCK: {
            bool two = diff > 0.15f && irand(w, 100) < 45;
            uint8_t lanes = (uint8_t)(two ? (7 & ~(1 << free_lane)) : (1 << ((free_lane + 1 + irand(w, 2)) % 3)));
            for (int l = 0; l < 3; l++) {
                if (!(lanes & (1 << l))) continue;
                it = item_add(r, IT_BLOCK, s, lane_d(l), 0);
                if (it) {
                    it->len = 1.0f;
                    it->lanes = (uint8_t)(1 << l);
                    it->var = (uint8_t)irand(w, 4);
                }
            }
            int cl = two ? free_lane : -1;
            if (!two) {
                for (int l = 0; l < 3; l++) if (!(lanes & (1 << l))) cl = l;
            }
            if (cl >= 0 && irand(w, 100) < 60) coin_line(r, cl, s - 6.0f, s + 2.5f);
            break;
        }
        case IT_GAP: {
            float gl = 2.4f + 0.6f * (float)irand(w, 2);
            it = item_add(r, IT_GAP, s, 0.0f, 0);
            if (it) {
                it->len = gl;
                it->lanes = 7;
            }
            gaps[*ngap][0] = s;
            gaps[*ngap][1] = s + gl;
            (*ngap)++;
            if (irand(w, 100) < 70) coin_arc(r, irand(w, 3), s + gl * 0.5f, v);
            break;
        }
        }
        float step = v * gap_t * (0.85f + 0.4f * frand(w));
        /* coins on the way to the next one, now and then */
        if (step > 14.0f && irand(w, 100) < 55) {
            int l = irand(w, 3);
            coin_line(r, l, s + 4.0f, s + step - 5.0f);
        }
        s += step;
    }
    /* coins into the corner, on the centre lane */
    if (irand(w, 100) < 50) coin_line(r, 1, r->len - GK_HALF - 7.0f, r->len - 1.0f);

    /* scenery on the ground below, on both sides */
    for (int side = -1; side <= 1; side += 2) {
        float t = 2.0f + frand(w) * 6.0f;
        while (t < r->len + 4.0f) {
            float off = GK_HALF + 7.0f + frand(w) * 9.0f;
            float x, z;
            run_point(r, t, (float)side * off, &x, &z);
            bool clear = true;
            for (int dj = -3; dj <= 3 && clear; dj += 3)
                for (int di = -3; di <= 3 && clear; di += 3)
                    if (gk_world_cell(w, x + (float)di * GK_CELL, z + (float)dj * GK_CELL)) clear = false;
            if (clear) {
                gk_item_t *it = item_add(r, IT_SCENERY, t, (float)side * off, -GK_DEPTH);
                if (it) it->var = (uint8_t)irand(w, 3);
            }
            t += 20.0f + frand(w) * 16.0f;     /* fewer: they were most of the frame's time */
        }
    }
}

/* scenery of other runs standing where a new run goes is taken out */
static void clear_scenery(gk_world_t *w, const gk_run_t *nr)
{
    gk_rect_t q = run_rect(nr, -GK_HALF, nr->len + GK_HALF, GK_HALF + 2.0f);
    for (int i = 0; i < GK_RUNS; i++) {
        gk_run_t *o = &w->run[i];
        if (!o->used || o == nr) continue;
        for (int k = 0; k < o->nitem; k++) {
            gk_item_t *it = &o->item[k];
            if (it->type == IT_SCENERY && it->x > q.x0 && it->x < q.x1 && it->z > q.z0 && it->z < q.z1)
                it->type = IT_N;      /* gone */
        }
    }
}

/* the way the run starting at (bx, bz) heading h can end: which corners have
 * room for at least a short run */
static int pick_end(gk_world_t *w, float bx, float bz, int h)
{
    bool l = clear_for(w, bx, bz, (h + 3) & 3, LEN_MIN);
    bool r = clear_for(w, bx, bz, (h + 1) & 3, LEN_MIN);
    if (l && r) {
        int roll = irand(w, 100);
        return w->corners < 2 ? (roll < 50 ? END_L : END_R) : roll < 34 ? END_L : roll < 68 ? END_R : END_T;
    }
    if (l) return END_L;
    if (r) return END_R;
    return irand(w, 2) ? END_L : END_R;     /* boxed in: it will be short */
}

/* a run from (ax, az) heading h, starting at path distance s0 */
static int make_run(gk_world_t *w, float ax, float az, int h, float s0, bool first)
{
    int slot = slot_new(w);
    if (slot < 0) return -1;
    gk_run_t *r = &w->run[slot];
    r->ax = ax;
    r->az = az;
    r->h = (uint8_t)h;
    r->s0 = s0;
    r->theme = (uint8_t)((int)((w->s_off + s0) / 750.0f) % TH_N);
    /* the length: as long as there is room, in whole lanes */
    float len = first ? 90.0f : LEN_MIN + frand(w) * (LEN_MAX - LEN_MIN);
    len = floorf(len / GK_LANE) * GK_LANE;
    while (len > LEN_MIN && !first && !clear_for(w, ax, az, h, len)) len -= 6.0f;
    if (len < LEN_MIN) len = LEN_MIN;
    r->len = len;
    float bx, bz;
    run_point(r, len, 0, &bx, &bz);
    r->end = (uint8_t)pick_end(w, bx, bz, h);
    w->corners++;

    float gaps[GK_PIECES][2];
    int ngap = 0;
    fill_items(w, r, gaps, &ngap);
    /* the pieces between the gaps */
    float sa = first ? -GK_HALF - 6.0f : -GK_HALF;
    r->npiece = 0;
    for (int k = 0; k <= ngap; k++) {
        float sb = k < ngap ? gaps[k][0] : len + GK_HALF;
        r->piece[r->npiece++] = run_rect(r, sa, sb, GK_HALF);
        if (k < ngap) sa = gaps[k][1];
    }
    clear_scenery(w, r);
    stamp_run(w, r);
    return slot;
}

static void run_end_point(const gk_run_t *r, float *x, float *z) { run_point(r, r->len, 0, x, z); }

/* ---------------------------------------------------------------------------
 * The chain
 * ------------------------------------------------------------------------- */

bool gk_world_init(gk_world_t *w, uint32_t seed, float s_off)
{
    uint8_t *map = w->map;
    memset(w, 0, sizeof *w);
    w->map = map ? map : (uint8_t *)gk_malloc(GK_MAP * GK_MAP);
    if (!w->map) return false;
    memset(w->map, 0, GK_MAP * GK_MAP);
    w->rng = seed ? seed : 0x12345u;
    w->alt[0] = w->alt[1] = -1;
    w->dead[0] = w->dead[1] = -1;
    w->back = -1;
    w->s_off = s_off;
    int s = make_run(w, 0.0f, 0.0f, 0, 0.0f, true);
    if (s < 0) return false;
    w->chain[0] = s;
    w->nchain = 1;
    return true;
}

void gk_world_free(gk_world_t *w)
{
    free(w->map);
    w->map = NULL;
}

void gk_world_fill(gk_world_t *w, float s, float ahead)
{
    for (int guard = 0; guard < 8; guard++) {
        gk_run_t *last = &w->run[w->chain[w->nchain - 1]];
        if (last->s0 + last->len > s + ahead) return;
        if (w->alt[0] >= 0 || w->alt[1] >= 0) return;   /* waiting at a T */
        if (w->nchain >= GK_RUNS - 4) return;
        float bx, bz;
        run_end_point(last, &bx, &bz);
        float s1 = last->s0 + last->len;
        if (last->end == END_T) {
            w->alt[0] = make_run(w, bx, bz, (last->h + 3) & 3, s1, false);
            w->alt[1] = make_run(w, bx, bz, (last->h + 1) & 3, s1, false);
            return;
        }
        int h = last->end == END_L ? (last->h + 3) & 3 : (last->h + 1) & 3;
        int n = make_run(w, bx, bz, h, s1, false);
        if (n < 0) return;
        w->chain[w->nchain++] = n;
    }
}

int gk_world_turns(const gk_world_t *w)
{
    const gk_run_t *r = &w->run[w->chain[0]];
    return r->end == END_L ? 1 : r->end == END_R ? 2 : 3;
}

int gk_world_turn(gk_world_t *w, int side)
{
    gk_run_t *r = &w->run[w->chain[0]];
    int want = side < 0 ? 1 : 2;
    if (!(gk_world_turns(w) & want)) return -1;
    int next;
    if (r->end == END_T) {
        if (w->alt[0] < 0 || w->alt[1] < 0) return -1;
        next = w->alt[side < 0 ? 0 : 1];
        w->dead[0] = w->alt[side < 0 ? 1 : 0];
        w->dead[1] = -1;
        w->dead_t = 0.6f;
        w->alt[0] = w->alt[1] = -1;
        w->chain[1] = next;
        w->nchain = 2;
    } else {
        if (w->nchain < 2) return -1;
        next = w->chain[1];
    }
    /* the run left behind stays a moment (the camera swings past it) */
    if (w->back >= 0) free_slot(w, w->back);
    w->back = w->chain[0];
    for (int i = 1; i < w->nchain; i++) w->chain[i - 1] = w->chain[i];
    w->nchain--;
    return next;
}

void gk_world_tidy(gk_world_t *w, float s_gecko, float dt)
{
    if (w->dead[0] >= 0 || w->dead[1] >= 0) {
        w->dead_t -= dt;
        if (w->dead_t <= 0) {
            for (int k = 0; k < 2; k++) {
                free_slot(w, w->dead[k]);
                w->dead[k] = -1;
            }
        }
    }
    /* the run behind goes once the gecko is well into its own */
    if (w->back >= 0) {
        const gk_run_t *r = &w->run[w->chain[0]];
        if (s_gecko - r->s0 > 14.0f) {
            free_slot(w, w->back);
            w->back = -1;
        }
    }
}
