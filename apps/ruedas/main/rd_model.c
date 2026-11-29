/*
 * RUEDAS - the geometry (see rd_model.h)
 */
#include "rd_model.h"

#include <math.h>
#include <string.h>

#ifndef N_
#define N_(s) s
#endif

#define PI_F 3.14159265f

/* --------------------------------------------------------------------------
 * One track
 * -------------------------------------------------------------------------- */

float rd_track_perimeter(const rd_track_t *t)
{
    return 2.0f * t->len + 2.0f * PI_F * t->rad;
}

float rd_track_spacing(const rd_track_t *t)
{
    return rd_track_perimeter(t) / (float)t->n;
}

/* The perimeter is walked clockwise on screen, starting at the top of the
 * right-hand straight: down the right, round the bottom, up the left, round
 * the top. With len == 0 the straights vanish and it is a circle that starts
 * at angle 0 (the right) and turns towards +y. */
static float arc_of(const rd_track_t *t, float u)
{
    float P = rd_track_perimeter(t);
    float a = fmodf((u + t->phase) * (P / (float)t->n), P);
    if (a < 0.0f) {
        a += P;
    }
    return a;
}

static void point_at_arc(const rd_track_t *t, float a, float *x, float *y,
                         float *nx, float *ny)
{
    const float r  = t->rad;
    const float hl = t->len * 0.5f;
    const float pr = PI_F * r;
    float px, py, ox, oy;

    if (a < t->len) {                                   /* right, going down */
        px = t->cx + r;  py = t->cy - hl + a;  ox = 1.0f;  oy = 0.0f;
    } else if ((a -= t->len) < pr) {                    /* bottom half circle */
        float th = a / r;
        ox = cosf(th);  oy = sinf(th);
        px = t->cx + r * ox;  py = t->cy + hl + r * oy;
    } else if ((a -= pr) < t->len) {                    /* left, going up    */
        px = t->cx - r;  py = t->cy + hl - a;  ox = -1.0f;  oy = 0.0f;
    } else {                                            /* top half circle   */
        a -= t->len;
        float th = PI_F + a / r;
        ox = cosf(th);  oy = sinf(th);
        px = t->cx + r * ox;  py = t->cy - hl + r * oy;
    }
    if (x)  *x  = px;
    if (y)  *y  = py;
    if (nx) *nx = ox;
    if (ny) *ny = oy;
}

void rd_track_point(const rd_track_t *t, float u, float *x, float *y)
{
    point_at_arc(t, arc_of(t, u), x, y, NULL, NULL);
}

void rd_track_normal(const rd_track_t *t, float u, float *nx, float *ny)
{
    point_at_arc(t, arc_of(t, u), NULL, NULL, nx, ny);
}

float rd_track_spine_dist(const rd_track_t *t, float x, float y)
{
    float hl = t->len * 0.5f;
    float yc = y;
    if (yc < t->cy - hl) yc = t->cy - hl;
    if (yc > t->cy + hl) yc = t->cy + hl;
    float dx = x - t->cx, dy = y - yc;
    return sqrtf(dx * dx + dy * dy);
}

float rd_track_project(const rd_track_t *t, float x, float y, float *dist)
{
    const float r  = t->rad;
    const float hl = t->len * 0.5f;
    const float P  = rd_track_perimeter(t);
    float a;

    /* The nearest point of a racetrack is the nearest point of its spine,
     * pushed out by the radius: so it is on a straight when the finger is
     * level with the spine, and on a half circle above or below it. */
    if (y < t->cy - hl) {
        float th = atan2f(y - (t->cy - hl), x - t->cx);    /* -pi..0 */
        if (th > 0.0f) th = (x < t->cx) ? -PI_F : 0.0f;
        a = 2.0f * t->len + PI_F * r + (th + PI_F) * r;
    } else if (y > t->cy + hl) {
        float th = atan2f(y - (t->cy + hl), x - t->cx);    /* 0..pi  */
        if (th < 0.0f) th = (x < t->cx) ? PI_F : 0.0f;
        a = t->len + th * r;
    } else if (x >= t->cx) {
        a = y - (t->cy - hl);
    } else {
        a = t->len + PI_F * r + (t->cy + hl - y);
    }
    if (a >= P) a -= P;
    if (dist) {
        *dist = fabsf(rd_track_spine_dist(t, x, y) - r);
    }
    return a / (P / (float)t->n) - t->phase;
}

/* --------------------------------------------------------------------------
 * The layouts
 *
 * Each one was sized so that the beads never touch a bead of another track,
 * still or turning past, with the bead diameter given; tools/rd_harness.c
 * measures that clearance and complains if a change breaks it. The board is
 * centred on (RD_CX, RD_CY): y 50..398 of the screen, the touch reaching 390.
 * -------------------------------------------------------------------------- */

static const char *const LAYOUT_NAMES[RD_LAY_COUNT] = {
    [RD_LAY_PAR]    = N_("Par"),
    [RD_LAY_CRUCE]  = N_("Cruce"),
    [RD_LAY_OCHO]   = N_("Ocho"),
    [RD_LAY_CADENA] = N_("Cadena"),
    [RD_LAY_FLOR]   = N_("Flor"),
    [RD_LAY_TREBOL] = N_("Trébol"),
    [RD_LAY_CRUZ]   = N_("Cruz"),
};

const char *rd_layout_name(int layout)
{
    if (layout < 0 || layout >= RD_LAY_COUNT) {
        return "";
    }
    return LAYOUT_NAMES[layout];
}

static void circle(rd_geom_t *g, float cx, float cy, float r, int n, float phase)
{
    rd_track_t *t = &g->tr[g->ntracks++];
    t->cx = cx;  t->cy = cy;  t->len = 0.0f;  t->rad = r;  t->n = n;
    t->phase = phase;
}

static void racetrack(rd_geom_t *g, float cx, float cy, float len, float r, int n)
{
    rd_track_t *t = &g->tr[g->ntracks++];
    t->cx = cx;  t->cy = cy;  t->len = len;  t->rad = r;  t->n = n;
    t->phase = 0.0f;
}

/* Polar offset from a point, degrees, y down. */
static void polar(float x0, float y0, float d, float deg, float *x, float *y)
{
    float a = deg * (PI_F / 180.0f);
    *x = x0 + d * cosf(a);
    *y = y0 + d * sinf(a);
}

static void build_tracks(rd_geom_t *g, int layout)
{
    const float CX = RD_CX, CY = RD_CY;
    float x, y;

    switch (layout) {
    case RD_LAY_PAR:
        /* Touching at (CX, CY): slot 0 of the left wheel, slot 4 of the
         * right one. */
        g->bead_d = 30;
        circle(g, CX - 72, CY, 72, 8, 0);
        circle(g, CX + 72, CY, 72, 8, 0);
        break;

    case RD_LAY_CRUCE:
        /* Two rings whose centres are one radius apart: they cross at 60
         * degrees either side of the line between them, which is two slots
         * of a twelve-slot ring. */
        g->bead_d = 30;
        circle(g, CX - 48, CY, 96, 12, 0);
        circle(g, CX + 48, CY, 96, 12, 0);
        break;

    case RD_LAY_OCHO: {
        /* Racetracks with a slot every s px, four slots to a half circle
         * and two along a straight: the right straight of one IS the left
         * straight of the other, three slots shared. The half circles have
         * to be this tight, or the first slots off the shared straight --
         * where both tracks peel away from each other -- would overlap. */
        const float s = 52.0f;
        const float r = 4.0f * s / PI_F;
        g->bead_d = 30;
        racetrack(g, CX - r, CY, 2.0f * s, r, 12);
        racetrack(g, CX + r, CY, 2.0f * s, r, 12);
        break;
    }

    case RD_LAY_CADENA: {
        /* Three wheels in an arch: the middle one on top touches the other
         * two at 45 and 135 degrees, and those two stay apart. */
        const float r = 62.0f;
        const float yb = CY - 44.0f;
        g->bead_d = 30;
        polar(CX, yb, 2 * r, 135, &x, &y);
        circle(g, x, y, r, 8, 0);
        circle(g, CX, yb, r, 8, 0);
        polar(CX, yb, 2 * r, 45, &x, &y);
        circle(g, x, y, r, 8, 0);
        break;
    }

    case RD_LAY_FLOR: {
        /* A big wheel with three smaller ones round it, touching at 90, 210
         * and 330 degrees: nine slots of 40 degrees on the big one, the
         * first at 10. Equal wheels would not do: two wheels that touch
         * have their next slots 2r(1 - cos step) apart, and with three
         * around a nine there is no room for that. */
        const float rc = 70.0f, rs = 50.0f;
        const float yc = CY - 30.0f;
        g->bead_d = 28;
        circle(g, CX, yc, rc, 9, 0.25f);
        static const float DIRS[3]   = { 210, 330, 90 };
        for (int i = 0; i < 3; i++) {
            /* Six slots of 60 degrees, the first at 30: the touching
             * points (270, 30 and 150) are all on it. */
            polar(CX, yc, rc + rs, DIRS[i], &x, &y);
            circle(g, x, y, rs, 6, 0.5f);
        }
        break;
    }

    case RD_LAY_TREBOL: {
        /* Three rings whose centres make a triangle with sides of one
         * radius: each pair crosses at the third ring's centre and at one
         * point outside, so every ring has four crossings. */
        const float r  = 100.0f;
        const float yc = CY - 14.0f;
        const float R  = r / sqrtf(3.0f);
        g->bead_d = 30;
        polar(CX, yc, R, 210, &x, &y);
        circle(g, x, y, r, 12, 0);
        polar(CX, yc, R, 330, &x, &y);
        circle(g, x, y, r, 12, 0);
        polar(CX, yc, R, 90, &x, &y);
        circle(g, x, y, r, 12, 0);
        break;
    }

    case RD_LAY_CRUZ: {
        /* A wheel with one touching it on each side. */
        const float r = 50.0f;
        g->bead_d = 26;
        circle(g, CX, CY, r, 8, 0);
        circle(g, CX, CY - 2 * r, r, 8, 0);
        circle(g, CX + 2 * r, CY, r, 8, 0);
        circle(g, CX, CY + 2 * r, r, 8, 0);
        circle(g, CX - 2 * r, CY, r, 8, 0);
        break;
    }

    default:
        break;
    }
}

bool rd_geom_build(rd_geom_t *g, int layout)
{
    memset(g, 0, sizeof(*g));
    g->layout = layout;
    build_tracks(g, layout);
    if (g->ntracks < 2) {
        return false;
    }

    /* Slots: a point of a track that is (within two pixels) a point of an
     * earlier track is that same slot, a crossing. */
    for (int t = 0; t < g->ntracks; t++) {
        const rd_track_t *tr = &g->tr[t];
        if (tr->n > RD_MAX_N) {
            return false;
        }
        for (int k = 0; k < tr->n; k++) {
            float x, y;
            rd_track_point(tr, (float)k, &x, &y);
            int found = -1;
            for (int s = 0; s < g->nslots; s++) {
                float dx = g->sx[s] - x, dy = g->sy[s] - y;
                if (dx * dx + dy * dy < 4.0f) {
                    found = s;
                    break;
                }
            }
            if (found < 0) {
                if (g->nslots >= RD_MAX_SLOTS) {
                    return false;
                }
                found = g->nslots++;
                g->sx[found]     = x;
                g->sy[found]     = y;
                g->owner[found]  = (int8_t)t;
                g->owner2[found] = -1;
            } else if (g->owner[found] != t) {
                g->owner2[found] = (int8_t)t;
            }
            g->cyc[t][k] = (uint8_t)found;
        }
    }
    for (int s = 0; s < g->nslots; s++) {
        g->goal[s] = (g->owner2[s] >= 0) ? RD_PEARL : (uint8_t)g->owner[s];
    }

    /* A knob in the middle of a track only where nothing else passes: no
     * slot near the centre, and no other track's groove through it. */
    for (int t = 0; t < g->ntracks; t++) {
        const rd_track_t *tr = &g->tr[t];
        bool free_ = true;
        for (int s = 0; s < g->nslots && free_; s++) {
            float dx = g->sx[s] - tr->cx, dy = g->sy[s] - tr->cy;
            if (sqrtf(dx * dx + dy * dy) < (float)g->bead_d) {
                free_ = false;
            }
        }
        for (int o = 0; o < g->ntracks && free_; o++) {
            if (o == t) continue;
            float d = fabsf(rd_track_spine_dist(&g->tr[o], tr->cx, tr->cy) - g->tr[o].rad);
            if (d < (float)g->bead_d) {
                free_ = false;
            }
        }
        g->hub[t] = free_;
    }
    return true;
}

/* --------------------------------------------------------------------------
 * The rules
 * -------------------------------------------------------------------------- */

void rd_rotate(const rd_geom_t *g, uint8_t *col, int track, int k)
{
    if (track < 0 || track >= g->ntracks) {
        return;
    }
    const int n = g->tr[track].n;
    k %= n;
    if (k < 0) k += n;
    if (k == 0) return;

    uint8_t old[RD_MAX_N];
    for (int i = 0; i < n; i++) {
        old[i] = col[g->cyc[track][i]];
    }
    for (int i = 0; i < n; i++) {
        col[g->cyc[track][(i + k) % n]] = old[i];
    }
}

bool rd_solved(const rd_geom_t *g, const uint8_t *col)
{
    for (int s = 0; s < g->nslots; s++) {
        if (col[s] != g->goal[s]) {
            return false;
        }
    }
    return true;
}

void rd_reset(const rd_geom_t *g, uint8_t *col)
{
    memcpy(col, g->goal, (size_t)g->nslots);
}

int rd_parse_scramble(const rd_geom_t *g, const char *s,
                      int *tracks, int *amounts, int max)
{
    int count = 0;
    while (*s) {
        if (*s == ' ') { s++; continue; }
        int t = *s - 'a';
        if (t < 0 || t >= g->ntracks) {
            return -1;
        }
        s++;
        int k = 0, digits = 0;
        while (*s >= '0' && *s <= '9') {
            k = k * 10 + (*s - '0');
            s++;
            digits++;
        }
        if (digits == 0 || k < 1 || k >= g->tr[t].n) {
            return -1;
        }
        if (count < max) {
            tracks[count]  = t;
            amounts[count] = k;
        }
        count++;
    }
    return count;
}

bool rd_apply_scramble(const rd_geom_t *g, uint8_t *col, const char *s)
{
    int tr[64], am[64];
    int n = rd_parse_scramble(g, s, tr, am, 64);
    if (n < 0 || n > 64) {
        return false;
    }
    for (int i = 0; i < n; i++) {
        rd_rotate(g, col, tr[i], am[i]);
    }
    return true;
}

/* --------------------------------------------------------------------------
 * The move count
 * -------------------------------------------------------------------------- */

static int norm_amount(int k, int n)
{
    k %= n;
    if (k < 0) k += n;
    if (k > n / 2) k -= n;      /* (-n/2, n/2] */
    return k;
}

void rd_hist_clear(rd_hist_t *h)
{
    h->len = 0;
}

void rd_hist_push(rd_hist_t *h, const rd_geom_t *g, int track, int k)
{
    const int n = g->tr[track].n;
    k = norm_amount(k, n);
    if (k == 0) {
        return;
    }
    if (h->len > 0 && h->track[h->len - 1] == track) {
        int m = norm_amount(h->amount[h->len - 1] + k, n);
        if (m == 0) {
            h->len--;               /* it undid the previous turn */
        } else {
            h->amount[h->len - 1] = (int8_t)m;
        }
        return;
    }
    if (h->len >= RD_MAX_HIST) {
        /* Past this nobody is counting for stars: drop the oldest so undo
         * still works for the recent ones. */
        memmove(h->track, h->track + 1, RD_MAX_HIST - 1);
        memmove(h->amount, h->amount + 1, RD_MAX_HIST - 1);
        h->len--;
    }
    h->track[h->len]  = (int8_t)track;
    h->amount[h->len] = (int8_t)k;
    h->len++;
}

bool rd_hist_pop(rd_hist_t *h, int *track, int *k)
{
    if (h->len <= 0) {
        return false;
    }
    h->len--;
    *track = h->track[h->len];
    *k     = -h->amount[h->len];
    return true;
}

int rd_two_star_limit(int min)
{
    int extra = (min + 1) / 2;
    if (extra < 2) extra = 2;
    return min + extra;
}

int rd_stars(int moves, int min)
{
    if (moves <= min) return 3;
    if (moves <= rd_two_star_limit(min)) return 2;
    return 1;
}
