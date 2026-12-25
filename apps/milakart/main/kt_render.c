/*
 * MILA KART - the 3D (see kt_render.h)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2", "no-tree-loop-distribute-patterns")   /* a loop of two turns is not worth a call to memset */
#endif
#include "kt_render.h"
#include "kt_mem.h"
#include "kt_tex.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

int   ktr_mode = KTR_SKIP | KTR_NEAR | KTR_PVS | KTR_LOD;
float ktr_sin_tab[1024];

enum { W = KT_W };
#define TRI_CAP   1800              /* the world's; see tools/bench.c for what is used */
#define MTRI_CAP  5200              /* the meshes' */
#define MVTX_CAP  8000
#define SCRATCH   2048              /* vertices of the biggest mesh */

/* A corner on the frame. iz is 1 / depth, 0 if it is behind the near plane */
typedef struct {
    float x, y, iz;
    int   at;                   /* a mesh's: its place among the item's corners, -1 until a triangle needs it */
} pt_t;
/* a world's, with what goes across the triangle */
typedef struct {
    pt_t  p;
    float l, u, v, b;
} sv_t;

/* One step leaves the triangles and the next one draws them. The world's are
 * few and each is in several bands, so theirs are left ready to be drawn:
 * edges, and planes from the frame's corner. */
typedef struct {
    float   px, py;             /* the top corner */
    float   qx, qy;             /* the middle one */
    float   ls, ts, bs;         /* the long edge's step a row, the short one's of the top, of the bottom */
    float   i0, ix, iy;
    float   l0, lx1, ly;        /* the light, and what follows, over the depth */
    float   u0, ux, uy;         /* texels */
    float   v0, vx, vy;
    float   b0, bx1, by;
    float   k;                  /* texels a pixel, squared, at depth 1: times depth cubed */
    int16_t ya, ym, yb;
    uint8_t mat;                /* the texture */
    uint8_t left;               /* the long edge is the left one */
} tri_t;

/* The meshes' are many, small, and hardly ever in two bands: their corners,
 * each once, and three numbers a triangle */
typedef struct {
    float x, y, iz, l;
} mvtx_t;
typedef struct {
    uint16_t a, b, c;           /* from the item's first */
    uint8_t  mat;               /* the colour */
    uint8_t  pad;
} mtri_t;

/* What a band asks of each triangle before it reads it */
typedef struct {
    uint8_t ba, bb;             /* the bands it is in */
    uint8_t ca, cb;             /* the columns of 16 pixels */
    uint16_t zmax;              /* the depth of its nearest corner and a bit more */
} box_t;

/* What is known of each 16 pixels of a band's rows, so what is behind is
 * left before it is worked out */
#define CELLS ((KT_W + 15) / 16)
#define NOTHING 0xFFFF0000u             /* a cell where nothing was drawn */
typedef struct {
    uint32_t cov[KT_BAND][CELLS];       /* low, the pixels covered, a bit each; high, the farthest of them, at the least */
    uint8_t  bit[KT_BAND / 4][CELLS];   /* a mesh may have drawn there, four rows at a time, and cov not know it */
    uint16_t all[CELLS];                /* how near the farthest pixel of the band's whole height is; 0: not covered yet */
    uint16_t low[CELLS];
    uint8_t  full[CELLS];               /* rows covered */
    int      rows;
} cells_t;

typedef struct {
    int32_t first;              /* in the slot's tri or mtri */
    int32_t v0;                 /* a mesh's: in its mvtx */
    int16_t n;
    uint8_t mesh, fog;
    box_t   box;                /* all of its triangles' */
} range_t;

struct ktr_slot {
    kt_scene_t sc;
    tri_t   *tri;
    mtri_t  *mtri;
    mvtx_t  *mvtx;
    box_t   *box, *mbox;        /* each triangle's, apart: a band looks at all of them */
    range_t *range;
    uint16_t *skyx[2];          /* the sky's column of each of the frame's */
    float    time;              /* the sea's */
    int      ntri, nmtri, nmvtx, dropped, verts;
};

struct ktr_work {
    cells_t  cell;
    uint16_t z[KT_BAND * KT_W] __attribute__((aligned(4)));
};

/* the geometry's, which one core does at a time */
typedef union {
    pt_t pt[SCRATCH];           /* a mesh's vertices */
    sv_t sv[256];               /* a piece's */
} scratch_t;

static scratch_t *s_scr;
static uint16_t *s_ang;                 /* the sky: the angle of each column, for the lens s_angf */
static float    s_angf;
static float    s_sun[3] = { 0.4f, 0.3f, 0.86f };
static float    s_rec[17];              /* 1/n */

float ktr_time;                         /* seconds, for the sea (the app sets it) */
float ktr_sea_speed = 1;

bool ktr_init(void)
{
    for (int i = 0; i < 1024; i++) ktr_sin_tab[i] = sinf((float)i * (6.2831853f / 1024));
    for (int i = 1; i <= 16; i++) s_rec[i] = 1.0f / (float)i;
    s_scr = kt_malloc(sizeof *s_scr);
    s_ang = kt_malloc(KT_W * 2 * 2);
    s_angf = 0;
    if (s_scr && s_ang) return true;
    ktr_free();
    return false;
}

void ktr_free(void)
{
    kt_free(s_scr);
    kt_free(s_ang);
    s_scr = NULL;
    s_ang = NULL;
}

ktr_work_t *ktr_work_new(bool *fast) { return kt_malloc_fast(sizeof(ktr_work_t), fast); }
void ktr_work_free(ktr_work_t *w) { kt_free(w); }

static void scene_free(kt_scene_t *s)
{
    kt_free(s->item);
    kt_free(s->flat);
    kt_free(s->disc);
    memset(s, 0, sizeof *s);
}

static bool scene_alloc(kt_scene_t *s)
{
    memset(s, 0, sizeof *s);
    s->item = kt_malloc(sizeof(kt_item_t) * KT_ITEMS);
    s->flat = kt_malloc(sizeof(kt_flat_t) * KT_FLATS);
    s->disc = kt_malloc(sizeof(kt_disc_t) * KT_DISCS);
    if (s->item && s->flat && s->disc) return true;
    scene_free(s);
    return false;
}

ktr_slot_t *ktr_slot_new(void)
{
    ktr_slot_t *s = kt_calloc(sizeof *s);
    if (!s) return NULL;
    s->tri = kt_malloc(sizeof(tri_t) * TRI_CAP);
    s->mtri = kt_malloc(sizeof(mtri_t) * MTRI_CAP);
    s->mvtx = kt_malloc(sizeof(mvtx_t) * MVTX_CAP);
    s->mbox = kt_malloc(sizeof(box_t) * MTRI_CAP);
    s->box = kt_malloc(sizeof(box_t) * TRI_CAP);
    s->range = kt_malloc(sizeof(range_t) * KT_ITEMS);
    s->skyx[0] = kt_malloc(KT_W * 2 * 2);
    s->skyx[1] = s->skyx[0] ? s->skyx[0] + KT_W : NULL;
    if (scene_alloc(&s->sc) && s->tri && s->mtri && s->mvtx && s->box && s->mbox && s->range && s->skyx[0]) return s;
    ktr_slot_free(s);
    return NULL;
}

void ktr_slot_free(ktr_slot_t *s)
{
    if (!s) return;
    kt_free(s->tri);
    kt_free(s->mtri);
    kt_free(s->mvtx);
    kt_free(s->mbox);
    kt_free(s->box);
    kt_free(s->range);
    kt_free(s->skyx[0]);
    scene_free(&s->sc);
    kt_free(s);
}

kt_scene_t *ktr_slot_scene(ktr_slot_t *s) { return &s->sc; }

void ktr_sun(const float dir[3])
{
    memcpy(s_sun, dir, sizeof s_sun);
}

/* --------------------------------------------------------------------------
 * The view
 * -------------------------------------------------------------------------- */
void ktr_view(const kt_cam_t *cam, int x0, int y0, int w, int h, kt_view_t *v)
{
    v->cx = cam->x;
    v->cy = cam->y;
    v->cz = cam->z;
    v->fx = cosf(cam->yaw);
    v->fy = sinf(cam->yaw);
    v->rx = v->fy;
    v->ry = -v->fx;
    v->yaw = cam->yaw;
    v->f = (float)w * 0.5f / cam->tanfov;
    v->hor = (float)y0 + (float)h * 0.5f + v->f * tanf(cam->pitch);
    v->cxo = (float)x0 + (float)w * 0.5f;
    v->x0 = x0;
    v->y0 = y0;
    v->x1 = x0 + w;
    v->y1 = y0 + h;
    v->kx = cam->tanfov * 1.02f;
}

bool ktr_project(const kt_view_t *v, float x, float y, float z, float *sx, float *sy, float *depth)
{
    float dx = x - v->cx, dy = y - v->cy;
    float d = dx * v->fx + dy * v->fy;
    if (d < KT_ZNEAR) return false;
    float iz = 1.0f / d;
    *sx = v->cxo + (dx * v->rx + dy * v->ry) * v->f * iz;
    *sy = v->hor - (z - v->cz) * v->f * iz;
    *depth = d;
    return true;
}

/* two pixels written at once */
typedef uint32_t __attribute__((may_alias)) two_t;

/* v between two numbers, without a jump on the board */
static inline float within(float v, float lo, float hi)
{
    return v > lo ? v < hi ? v : hi : lo;
}

static inline float least(float a, float b)
{
    return a < b ? a : b;
}

static inline float most(float a, float b)
{
    return a > b ? a : b;
}

static inline int fog_step(float d)
{
    int f = (int)((d - KT_FOG0) * ((KX_FOGS - 1) / (KT_FOG1 - KT_FOG0)) + 0.5f);
    return f < 0 ? 0 : f > KX_FOGS - 1 ? KX_FOGS - 1 : f;
}

/* the same with half a step more in every other row: the steps blend */
static inline int fog_row(float d, int y)
{
    return (int)within((d - KT_FOG0) * ((KX_FOGS - 1) / (KT_FOG1 - KT_FOG0)) + ((y & 1) ? 0.75f : 0.25f), 0, KX_FOGS - 1);
}

/* A sliver's planes, taken to the ends of a row, may give any number at all:
 * the nearest integer there is. The board's own instruction does so; in C it
 * is not defined */
static inline int32_t sat(float v)
{
#if defined(__XTENSA__)
    int32_t i;
    __asm__("trunc.s %0, %1, 0" : "=a"(i) : "f"(v));
    return i;
#else
    return v >= 2147483520.0f ? 2147483520 : v <= -2147483520.0f ? -2147483520 : v == v ? (int32_t)v : 0;
#endif
}

static inline int ceil_px(float v)      /* the first pixel whose centre is at or after v */
{
    float c = v - 0.5f;
#if defined(__XTENSA__)
    int32_t x;
    __asm__("ceil.s %0, %1, 0" : "=a"(x) : "f"(c));
    return x;
#else
    int i = c > 1e9f ? 1000000000 : c < -1e9f ? -1000000000 : (int)c;
    return (float)i < c ? i + 1 : i;
#endif
}

/* --------------------------------------------------------------------------
 * The geometry
 * -------------------------------------------------------------------------- */
typedef struct {
    const kt_view_t *v;
    ktr_slot_t *o;
    range_t *r;
    uint8_t  mat;
    const kt_mesh_t *m;
    float    s[3], h[3], u[3], dim;     /* a mesh's: the sun, the half way to the eye and up, in its axes */
} geo_t;

/* across a triangle: what A, B and C at its corners are at the frame's
 * corner, and what they grow a column and a row */
#define PLANE(P0, PX, PY, A, B, C) do { \
        float d1 = (B) - (A), d2 = (C) - (A); \
        PX = (d1 * e2y - d2 * e1y) * inv; \
        PY = (d2 * e1x - d1 * e2x) * inv; \
        P0 = (A) - PX * a->x - PY * a->y; \
    } while (0)

static void boxed(box_t *x, box_t *all, const kt_view_t *v, float mnx, float mxx, int ya, int yb, float zm)
{
    zm = zm * (KT_ZSCALE * 1.004f) + 6.0f;      /* two of them are what fill_built lifts the road */
    x->ba = (uint8_t)((unsigned)(ya - v->y0) / KT_BAND);
    x->bb = (uint8_t)((unsigned)(yb - 1 - v->y0) / KT_BAND);
    x->ca = (uint8_t)((unsigned)(mnx <= (float)v->x0 ? v->x0 : (int)mnx) >> 4);
    x->cb = (uint8_t)((unsigned)(mxx >= (float)v->x1 ? v->x1 - 1 : (int)mxx) >> 4);
    x->zmax = (uint16_t)(zm > 65535.0f ? 65535 : (int)zm);
    if (x->ba < all->ba) all->ba = x->ba;
    if (x->bb > all->bb) all->bb = x->bb;
    if (x->ca < all->ca) all->ca = x->ca;
    if (x->cb > all->cb) all->cb = x->cb;
    if (x->zmax > all->zmax) all->zmax = x->zmax;
}

/* the light of a mesh's vertex */
static float mesh_light(const geo_t *g, const kt_mvtx_t *p)
{
    float nx = (float)p->nx, ny = (float)p->ny, nz = (float)p->nz;
    float n = nx * g->s[0] + ny * g->s[1] + nz * g->s[2];
    float h = nx * g->h[0] + ny * g->h[1] + nz * g->h[2];
    float l = 8.0f + 3.5f * (nx * g->u[0] + ny * g->u[1] + nz * g->u[2]);
    if (n > 0) l += 13.5f * n * g->dim;
    if (h > 0.8f) {
        h *= h;
        h *= h;
        h *= h;
        l += 11.0f * h * h * g->dim;
    }
    return l < 0 ? 0 : l > 31.4f ? 31.4f : l;
}

/* a corner kept for the bands; what it gives is counted from the item's first */
static int mesh_corner(geo_t *g, float x, float y, float iz, float l)
{
    int at = g->o->nmvtx++;
    mvtx_t *o = &g->o->mvtx[at];
    o->x = x;
    o->y = y;
    o->iz = iz;
    o->l = l;
    return at - g->r->v0;
}

/* what is left of a triangle that faces the eye and touches a pixel */
typedef struct {
    float area, mnx, mxx;
    int   ya, yb;
} seen_tri_t;

static inline bool __attribute__((always_inline)) tri_seen(const kt_view_t *v, const pt_t *a, const pt_t *b, const pt_t *c, bool ds, seen_tri_t *o)
{
    float area = (b->x - a->x) * (c->y - a->y) - (c->x - a->x) * (b->y - a->y);
    if (area >= 0) {
        if (!ds || area < 1e-4f) return false;
    } else if (area > -1e-4f) {
        return false;
    }
    float mnx = least(least(a->x, b->x), c->x), mxx = most(most(a->x, b->x), c->x);
    if (mxx <= (float)v->x0 || mnx >= (float)v->x1) return false;
    int ya = ceil_px(within(least(least(a->y, b->y), c->y), (float)v->y0, (float)v->y1));
    int yb = ceil_px(within(most(most(a->y, b->y), c->y), (float)v->y0, (float)v->y1));
    if (ya >= yb) return false;
    /* between two columns of centres there is nothing to draw */
    if (ceil_px(mnx) >= ceil_px(mxx)) return false;
    *o = (seen_tri_t){ area, mnx, mxx, ya, yb };
    return true;
}

static void mesh_tri(geo_t *g, const seen_tri_t *q, int a, int b, int c, float zm)
{
    ktr_slot_t *k = g->o;
    int at = k->nmtri++;
    if (g->r->n++ == 0) g->r->first = at;
    boxed(&k->mbox[at], &g->r->box, g->v, q->mnx, q->mxx, q->ya, q->yb, zm);
    mtri_t *o = &k->mtri[at];
    o->a = (uint16_t)a;
    o->b = (uint16_t)b;
    o->c = (uint16_t)c;
    o->mat = g->mat;
}

static bool mesh_room(ktr_slot_t *k)
{
    if (k->nmtri < MTRI_CAP - 8 && k->nmvtx < MVTX_CAP - 16) return true;
    k->dropped++;
    return false;
}

static void world_tri(geo_t *g, const sv_t *a_, const sv_t *b_, const sv_t *c_)
{
    const pt_t *a = &a_->p, *b = &b_->p, *c = &c_->p;
    seen_tri_t w;
    if (!tri_seen(g->v, a, b, c, false, &w)) return;
    ktr_slot_t *k = g->o;
    if (k->ntri >= TRI_CAP) {
        k->dropped++;
        return;
    }
    int at = k->ntri++;
    if (g->r->n++ == 0) g->r->first = at;
    boxed(&k->box[at], &g->r->box, g->v, w.mnx, w.mxx, w.ya, w.yb, most(most(a->iz, b->iz), c->iz));
    /* the corners by height */
    const pt_t *p = a, *q = b, *r = c, *t;
    if (q->y < p->y) { t = p; p = q; q = t; }
    if (r->y < p->y) { t = p; p = r; r = t; }
    if (r->y < q->y) { t = q; q = r; r = t; }
    tri_t *o = &k->tri[at];
    float ym = q->y;
    o->ya = (int16_t)w.ya;
    o->yb = (int16_t)w.yb;
    o->ym = (int16_t)ceil_px(within(ym, (float)w.ya, (float)w.yb));
    float hl = r->y - p->y, ht = q->y - p->y, hb = r->y - q->y;
    o->px = p->x;
    o->py = p->y;
    o->qx = q->x;
    o->qy = ym;
    o->ls = (r->x - p->x) * kt_rcp(hl);
    o->ts = ht > 0 ? (q->x - p->x) * kt_rcp(ht) : 0;
    o->bs = hb > 0 ? (r->x - q->x) * kt_rcp(hb) : 0;
    /* which side of the long edge the middle corner is */
    o->left = ((r->x - p->x) * ht - (q->x - p->x) * hl) < 0;
    o->mat = g->mat;

    float inv = kt_rcp(w.area);
    float e1x = b->x - a->x, e1y = b->y - a->y, e2x = c->x - a->x, e2y = c->y - a->y;
    PLANE(o->i0, o->ix, o->iy, a->iz, b->iz, c->iz);
    PLANE(o->l0, o->lx1, o->ly, a_->l * a->iz, b_->l * b->iz, c_->l * c->iz);
    float sd = (float)(1 << kx_tex[g->mat].wl);
    PLANE(o->u0, o->ux, o->uy, a_->u * a->iz * sd, b_->u * b->iz * sd, c_->u * c->iz * sd);
    PLANE(o->v0, o->vx, o->vy, a_->v * a->iz * sd, b_->v * b->iz * sd, c_->v * c->iz * sd);
    if (g->mat == KX_GROUND) PLANE(o->b0, o->bx1, o->by, a_->b * a->iz, b_->b * b->iz, c_->b * c->iz);
    /* the texture's area under a pixel is this times the depth cubed: the
     * determinant of the three planes */
    float det = o->i0 * (o->ux * o->vy - o->uy * o->vx) - o->u0 * (o->ix * o->vy - o->iy * o->vx) + o->v0 * (o->ix * o->uy - o->iy * o->ux);
    o->k = det < 0 ? -det : det;
}

/* The point of an edge at the near plane; always from the end that is
 * behind, so the two triangles of an edge get the same one. pin, pout: the
 * side and the height of each end from the eye, and its depth */
static void cut(const kt_view_t *v, const sv_t *in, const float *pin, const sv_t *out, const float *pout, sv_t *o)
{
    float t = (KT_ZNEAR - pout[2]) / (pin[2] - pout[2]);
    float lat = pout[0] + (pin[0] - pout[0]) * t, up = pout[1] + (pin[1] - pout[1]) * t;
    o->p.iz = 1.0f / KT_ZNEAR;
    o->p.x = v->cxo + lat * v->f * o->p.iz;
    o->p.y = v->hor - up * v->f * o->p.iz;
    o->u = out->u + (in->u - out->u) * t;
    o->v = out->v + (in->v - out->v) * t;
    o->l = out->l + (in->l - out->l) * t;
    o->b = out->b + (in->b - out->b) * t;
}

/* a triangle with something behind the near plane: what is ahead of it, of
 * three corners or four */
static int near_cut(const kt_view_t *v, const sv_t *const s[3], const float p[3][3], sv_t o[4])
{
    int n = 0;
    for (int i = 0; i < 3; i++) {
        int j = i == 2 ? 0 : i + 1;
        bool a = p[i][2] >= KT_ZNEAR, b = p[j][2] >= KT_ZNEAR;
        if (a) o[n++] = *s[i];
        if (a && !b) cut(v, s[i], p[i], s[j], p[j], &o[n++]);
        else if (b && !a) cut(v, s[j], p[j], s[i], p[i], &o[n++]);
    }
    return n;
}

static void geo_world(geo_t *g, const kt_item_t *it)
{
    const kt_view_t *v = g->v;
    const kt_wmesh_t *w = it->w;
    sv_t *sv = s_scr->sv;
    bool any = false;
    g->o->verts += w->nv;
    for (int i = 0; i < w->nv; i++) {
        const kt_wvtx_t *p = &w->v[i];
        float dx = p->x - v->cx, dy = p->y - v->cy;
        float dd = dx * v->fx + dy * v->fy;
        sv_t *o = &sv[i];
        o->u = (float)p->u * (1.0f / 256);
        o->v = (float)p->v * (1.0f / 256);
        o->l = (float)p->l;
        o->b = (float)p->b;
        o->p.iz = 0;
        if (dd >= KT_ZNEAR) {
            float iz = kt_rcp(dd);
            o->p.iz = iz;
            iz *= v->f;
            o->p.x = v->cxo + (dx * v->rx + dy * v->ry) * iz;
            o->p.y = v->hor - (p->z - v->cz) * iz;
            any = true;
        }
    }
    if (!any) return;
    for (int i = 0; i < w->nt; i++) {
        const kt_wtri_t *t = &w->t[i];
        const sv_t *const s[3] = { &sv[t->a], &sv[t->b], &sv[t->c] };
        g->mat = t->tex;
        int near = (s[0]->p.iz == 0) + (s[1]->p.iz == 0) + (s[2]->p.iz == 0);
        if (near == 0) {
            world_tri(g, s[0], s[1], s[2]);
        } else if (near < 3) {
            const uint8_t id[3] = { t->a, t->b, t->c };
            float p[3][3];
            sv_t o[4];
            for (int j = 0; j < 3; j++) {
                const kt_wvtx_t *q = &w->v[id[j]];
                float dx = q->x - v->cx, dy = q->y - v->cy;
                p[j][0] = dx * v->rx + dy * v->ry;
                p[j][1] = q->z - v->cz;
                p[j][2] = dx * v->fx + dy * v->fy;
            }
            int n = near_cut(v, s, (const float (*)[3])p, o);
            for (int j = 2; j < n; j++) world_tri(g, &o[0], &o[j - 1], &o[j]);
        }
    }
}

static void geo_mesh(geo_t *g, const kt_item_t *it)
{
    const kt_view_t *v = g->v;
    const kt_mesh_t *m = it->m;
    pt_t *pt = s_scr->pt;
    /* the mesh's axes seen from the eye: depth, side, height */
    const float ox = it->o[0] - v->cx, oy = it->o[1] - v->cy, oz = it->o[2] - v->cz;
    const float Do = ox * v->fx + oy * v->fy, Lo = ox * v->rx + oy * v->ry;
    const float Dx = it->ax[0] * v->fx + it->ax[1] * v->fy, Dy = it->ay[0] * v->fx + it->ay[1] * v->fy, Dz = it->az[0] * v->fx + it->az[1] * v->fy;
    const float Lx = it->ax[0] * v->rx + it->ax[1] * v->ry, Ly = it->ay[0] * v->rx + it->ay[1] * v->ry, Lz = it->az[0] * v->rx + it->az[1] * v->ry;
    const float Hx = it->ax[2], Hy = it->ay[2], Hz = it->az[2], vf = v->f, cxo = v->cxo, hor = v->hor;
    /* the sun and the half way to the eye, in the mesh's own axes */
    float s2 = it->ax[0] * it->ax[0] + it->ax[1] * it->ax[1] + it->ax[2] * it->ax[2];
    float is = 1.0f / (sqrtf(s2) * 127.0f);
    float dist = sqrtf(ox * ox + oy * oy + oz * oz) + 0.01f;
    float H[3] = { s_sun[0] - ox / dist, s_sun[1] - oy / dist, s_sun[2] - oz / dist };
    float hl = 1.0f / (sqrtf(H[0] * H[0] + H[1] * H[1] + H[2] * H[2]) + 1e-4f);
#define DOT(A, B) ((A)[0] * (B)[0] + (A)[1] * (B)[1] + (A)[2] * (B)[2])
    g->s[0] = DOT(it->ax, s_sun) * is;
    g->s[1] = DOT(it->ay, s_sun) * is;
    g->s[2] = DOT(it->az, s_sun) * is;
    g->h[0] = DOT(it->ax, H) * is * hl;
    g->h[1] = DOT(it->ay, H) * is * hl;
    g->h[2] = DOT(it->az, H) * is * hl;
#undef DOT
    g->u[0] = Hx * is;
    g->u[1] = Hy * is;
    g->u[2] = Hz * is;
    g->dim = it->dim;
    bool any = false;
    int nv = m->nv > SCRATCH ? SCRATCH : m->nv;
    g->r->fog = (uint8_t)fog_step(Do);
    g->r->v0 = g->o->nmvtx;
    g->o->verts += nv;
    pt_t *o = pt;
    for (const kt_mvtx_t *p = m->v, *e = p + nv; p < e; p++, o++) {
        float dd = Do + p->x * Dx + p->y * Dy + p->z * Dz;
        o->iz = 0;
        o->at = -1;
        if (dd >= KT_ZNEAR) {
            float iz = kt_rcp(dd);
            float side = Lo + p->x * Lx + p->y * Ly + p->z * Lz, up = oz + p->x * Hx + p->y * Hy + p->z * Hz;
            o->iz = iz;
            iz *= vf;
            o->x = cxo + side * iz;
            o->y = hor - up * iz;
            any = true;
        }
    }
    if (!any) return;
    /* only the corners that a triangle needs get their light, and go on */
#define CORNER(I) (pt[I].at >= 0 ? pt[I].at : (pt[I].at = mesh_corner(g, pt[I].x, pt[I].y, pt[I].iz, mesh_light(g, &m->v[I]))))
    for (int i = 0; i < m->nt; i++) {
        const kt_mtri_t *t = &m->t[i];
        const pt_t *a = &pt[t->a], *b = &pt[t->b], *c = &pt[t->c];
        const bool ds = (t->flags & KT_M_DS) != 0;
        seen_tri_t w;
        int near = (a->iz == 0) + (b->iz == 0) + (c->iz == 0);
        if (near == 0) {
            if (!tri_seen(v, a, b, c, ds, &w) || !mesh_room(g->o)) continue;
            g->mat = t->mat;
            float zm = most(most(a->iz, b->iz), c->iz);
            int ia = CORNER(t->a), ib = CORNER(t->b), ic = CORNER(t->c);
            mesh_tri(g, &w, ia, ib, ic, zm);
        } else if (near < 3) {
            const uint16_t id[3] = { t->a, t->b, t->c };
            sv_t in[3], cu[4];
            const sv_t *const s[3] = { &in[0], &in[1], &in[2] };
            float p[3][3];
            for (int j = 0; j < 3; j++) {
                const kt_mvtx_t *q = &m->v[id[j]];
                in[j] = (sv_t){ .p = pt[id[j]], .l = mesh_light(g, q) };
                p[j][0] = Lo + q->x * Lx + q->y * Ly + q->z * Lz;
                p[j][1] = oz + q->x * Hx + q->y * Hy + q->z * Hz;
                p[j][2] = Do + q->x * Dx + q->y * Dy + q->z * Dz;
            }
            g->mat = t->mat;
            int n = near_cut(v, s, (const float (*)[3])p, cu), at[4];
            if (!mesh_room(g->o)) continue;
            for (int j = 0; j < n; j++) at[j] = mesh_corner(g, cu[j].p.x, cu[j].p.y, cu[j].p.iz, cu[j].l);
            for (int j = 2; j < n; j++)
                if (tri_seen(v, &cu[0].p, &cu[j - 1].p, &cu[j].p, ds, &w)) mesh_tri(g, &w, at[0], at[j - 1], at[j], most(most(cu[0].p.iz, cu[j - 1].p.iz), cu[j].p.iz));
        }
    }
#undef CORNER
}

/* --------------------------------------------------------------------------
 * The pixels
 * -------------------------------------------------------------------------- */
/* A triangle's rows are of two kinds, above its middle corner and below: the
 * sides of one of them */
typedef struct {
    float lx, ly, ls;           /* the left side: a point of it and its step a row */
    float rx, ry, rs;
} sides_t;

static inline void sides(const tri_t *t, bool top, sides_t *s)
{
    float x = top ? t->px : t->qx, y = top ? t->py : t->qy, st = top ? t->ts : t->bs;
    if (t->left) *s = (sides_t){ t->px, t->py, t->ls, x, y, st };
    else *s = (sides_t){ x, y, st, t->px, t->py, t->ls };
}

static inline uint32_t z_fix(float iz)
{
    return (uint32_t)within(iz * (KT_ZSCALE * 65536.0f), 65536.0f, 4294900000.0f);
}

/* whether every pixel of the row from x0 to x1 - 1 has something nearer than
 * z, up to 65535 */
static inline bool behind(const uint32_t *cov, int x0, int x1, uint32_t z)
{
    const uint32_t *p = cov + (x0 >> 4), *e = cov + ((x1 - 1) >> 4);
    uint32_t m = 0xFFFFu << (x0 & 15) & 0xFFFF, last = 0xFFFFu >> (15 - ((x1 - 1) & 15));
    z <<= 16;
    for (;; p++, m = 0xFFFF) {
        if (p == e) m &= last;
        if (*p < z || (~*p & m)) return false;
        if (p == e) return true;
    }
}

/* the pixels b of a cell, that was `old`, are now of something, none of them
 * farther than z */
static inline void cover(cells_t *c, int row, int i, uint32_t old, uint32_t b, uint32_t z)
{
    if ((old & 0xFFFF) == 0xFFFF) return;
    uint32_t lo = old >> 16, now = (old & 0xFFFF) | b;
    if (z < lo) lo = z;
    c->cov[row][i] = lo << 16 | now;
    if (now == 0xFFFF) {
        if (lo < c->low[i]) c->low[i] = (uint16_t)lo;
        if (++c->full[i] == c->rows) c->all[i] = c->low[i];
    }
}

/* whether all of the band's rows have something nearer than it, where it is */
static inline bool hidden(const cells_t *c, const box_t *x)
{
    for (int i = x->ca; i <= x->cb; i++)
        if (c->all[i] < x->zmax) return false;
    return true;
}

/* a mesh's triangles in the band's rows, y0 to y1 */
static void __attribute__((noinline)) fill_mesh(const ktr_slot_t *sl, const range_t *g, int band, const kt_view_t *v, uint16_t *out, uint16_t *zb, int y0, int y1, ktr_work_t *c)
{
    const uint16_t *ramps = km_ramp + (int)g->fog * KM_COUNT * KM_LIGHTS;
    const bool skip = (ktr_mode & KTR_SKIP) != 0;
    const float vx0 = (float)v->x0, vx1 = (float)v->x1, fy0 = (float)y0, fy1 = (float)y1;
    const mvtx_t *base = &sl->mvtx[g->v0];
    const box_t *x = &sl->mbox[g->first];
    const mtri_t *t = &sl->mtri[g->first];
    const ptrdiff_t zout = (char *)(out + y0 * W) - (char *)zb;     /* from a depth to its colour */
    for (int k = g->n; k > 0; k--, x++, t++) {
        if (band < x->ba || band > x->bb || hidden(&c->cell, x)) continue;
        const mvtx_t *a = base + t->a, *b = base + t->b, *e = base + t->c;
        const mvtx_t *p = a, *q = b, *r = e, *s;
        if (q->y < p->y) { s = p; p = q; q = s; }
        if (r->y < p->y) { s = p; p = r; r = s; }
        if (r->y < q->y) { s = q; q = r; r = s; }
        int y = ceil_px(within(p->y, fy0, fy1)) , ym = ceil_px(within(q->y, fy0, fy1)), ye = ceil_px(within(r->y, fy0, fy1));
        if (y >= ye) continue;
        /* the sides: the long one, and the short one of above or below */
        float hl = r->y - p->y, ht = q->y - p->y, dxl = r->x - p->x, dxt = q->x - p->x;
        const bool left = dxl * ht - dxt * hl < 0;
        sides_t w;
        w.lx = w.rx = p->x;
        w.ly = w.ry = p->y;
        w.ls = w.rs = dxl * kt_rcp(hl);
        float *sd = left ? &w.rx : &w.lx;
        if (y < ym) {
            sd[2] = dxt * kt_rcp(ht);
        } else {
            sd[0] = q->x;
            sd[1] = q->y;
            sd[2] = (r->x - q->x) * kt_rcp(r->y - q->y);
            ym = ye;
        }
        float e1x = b->x - a->x, e1y = b->y - a->y, e2x = e->x - a->x, e2y = e->y - a->y;
        float inv = kt_rcp(e1x * e2y - e2x * e1y);
        float i0, ix, iy, l0, lx1, ly;
        PLANE(i0, ix, iy, a->iz, b->iz, e->iz);
        PLANE(l0, lx1, ly, a->l, b->l, e->l);
        const uint32_t dz = (uint32_t)sat(ix * (KT_ZSCALE * 65536.0f)), dl = (uint32_t)sat(lx1 * 65536.0f);
        const uint16_t *ramp = ramps + t->mat * KM_LIGHTS;
        for (int i = (y - y0) >> 2, e4 = (ye - 1 - y0) >> 2; i <= e4; i++)
            for (int j = x->ca; j <= x->cb; j++) c->cell.bit[i][j] = 1;
        float yc = (float)y + 0.5f;
        uint16_t *zr = zb + (y - y0) * W;
        for (;;) {
            const float lx = w.lx, ly_ = w.ly, ls = w.ls, rx = w.rx, ry = w.ry, rs = w.rs;
            for (const uint16_t *ze = zb + (ym - y0) * W; zr < ze; yc += 1.0f, zr += W) {
                int x0 = ceil_px(most(lx + (yc - ly_) * ls, vx0)), x1 = ceil_px(least(rx + (yc - ry) * rs, vx1));
                int n = x1 - x0;
                if (n <= 0) continue;
                float fx = (float)x0 + 0.5f;
                uint32_t z = z_fix(i0 + fx * ix + yc * iy);
                uint32_t l = (uint32_t)sat((l0 + fx * lx1 + yc * ly) * 65536.0f);
                uint16_t *zp = zr + x0, *o = (uint16_t *)((char *)zp + zout);
                if (n >= 8 && skip) {
                    int y = (int)yc;
                    if (behind(c->cell.cov[y - y0], x0, x1, x->zmax)) continue;
                    uint32_t z1 = z + dz * (uint32_t)(n - 1);
                    if (z1 > z) z1 = z;
                    z1 = (z1 >> 16) - (z1 >> 16 != 0);
                    uint32_t *cv = c->cell.cov[y - y0], m = 0xFFFFu << (x0 & 15) & 0xFFFF;
                    int i = x0 >> 4, last = (x1 - 1) >> 4;
                    for (; i < last; i++, m = 0xFFFF) cover(&c->cell, y - y0, i, cv[i], m, z1);
                    cover(&c->cell, y - y0, i, cv[i], m & 0xFFFFu >> (15 - ((x1 - 1) & 15)), z1);
                }
                /* the ends may fall a hair out of the ramp */
                if ((l | (l + dl * (uint32_t)(n - 1))) >> 21) {
                    for (; n > 0; n--, zp++, o++) {
                        if ((z >> 16) > *zp) {
                            int i = (int32_t)l >> 16;
                            *zp = (uint16_t)(z >> 16);
                            *o = ramp[i < 0 ? 0 : i > 31 ? 31 : i];
                        }
                        z += dz;
                        l += dl;
                    }
                    continue;
                }
                const uint16_t *zend = zp + n;
                do {
                    uint32_t i = z >> 16;
                    if (i > *zp) {
                        *zp = (uint16_t)i;
                        *o = ramp[l >> 16];
                    }
                    z += dz;
                    l += dl;
                    zp++;
                    o++;
                } while (zp < zend);
            }
            if (ym >= ye) break;
            ym = ye;
            sd[0] = q->x;
            sd[1] = q->y;
            sd[2] = (r->x - q->x) * kt_rcp(r->y - q->y);
        }
    }
}

/* texels a pixel, squared, to the size of the texture to read */
static inline int mip_of(float k, int nmip)
{
    union { float f; uint32_t i; } u = { k * 1.7f };
    int e = ((int)(u.i >> 23) - 127) >> 1;
    return e < 0 ? 0 : e >= nmip ? nmip - 1 : e;
}

/* the ground's mix, 32 a step: just under the last one's end */
#define BTOP ((float)(KX_BLENDS * 32) - 0.01f)

/* The pixels of a piece of a row of the world */
typedef struct {
    const uint8_t *tex, *tab;
    uint32_t tu, tv, du1, dv1, du2, dv2, z, dz, mv;
    int sh, su;
} seg_t;
/* across, the whole part at the very top of the word: it comes round by
 * itself. A texel is twice its colour's number, the place in a row of the
 * table */
#define TEXEL() tex[((tv >> sh) & mv) | (tu >> su)]
#define COLOUR(T) (*(const uint16_t *)((T) + TEXEL()))
#define PIX(I, T) do { \
        uint32_t zh = z >> 16; \
        if (zh > zp[I]) { \
            zp[I] = (uint16_t)zh; \
            o[I] = COLOUR(T); \
        } \
        z += dz; \
    } while (0)

static inline void __attribute__((always_inline)) seg_test(const seg_t *s, uint16_t *zp, uint16_t *o, int k)
{
    const uint8_t *tex = s->tex, *tab = s->tab;
    uint32_t tu = s->tu, tv = s->tv, z = s->z;
    const uint32_t du1 = s->du1, dv1 = s->dv1, du2 = s->du2, dv2 = s->dv2, dz = s->dz, mv = s->mv;
    const int sh = s->sh, su = s->su;
    const uint16_t *e = zp + (k & ~1);
    while (zp < e) {
        PIX(0, tab);
        tu += du1;
        tv += dv1;
        PIX(1, tab);
        tu += du2;
        tv += dv2;
        zp += 2;
        o += 2;
    }
    if (k & 1) PIX(0, tab);
}

/* the same where there is nothing yet: two at a time */
static inline void __attribute__((always_inline)) seg_new(const seg_t *s, uint16_t *zp, uint16_t *o, int k)
{
    const uint8_t *tex = s->tex, *tab = s->tab;
    uint32_t tu = s->tu, tv = s->tv, z = s->z;
    uint32_t du1 = s->du1, dv1 = s->dv1, du2 = s->du2, dv2 = s->dv2;
    const uint32_t dz = s->dz, mv = s->mv;
    const int sh = s->sh, su = s->su;
    if ((uintptr_t)zp & 2) {
        *zp++ = (uint16_t)(z >> 16);
        *o++ = COLOUR(tab);
        z += dz;
        tu += du1;
        tv += dv1;
        uint32_t t = du1;
        du1 = du2;
        du2 = t;
        t = dv1;
        dv1 = dv2;
        dv2 = t;
        k--;
    }
    const uint16_t *e = zp + (k & ~1);
    while (zp < e) {
        uint32_t za = z >> 16, ca = COLOUR(tab);
        z += dz;
        tu += du1;
        tv += dv1;
        za |= z >> 16 << 16;
        uint32_t cb = COLOUR(tab);
        z += dz;
        tu += du2;
        tv += dv2;
        *(two_t *)(void *)zp = za;
        *(two_t *)(void *)o = ca | cb << 16;
        zp += 2;
        o += 2;
    }
    if (k & 1) {
        *zp = (uint16_t)(z >> 16);
        *o = COLOUR(tab);
    }
}

/* the ground where what covers it changes on the way */
enum { COVER_STEP = KX_LIGHTS * KX_FOGS * 64 * 2 };
static void seg_blend(const seg_t *s, uint16_t *zp, uint16_t *o, int m, int32_t bb, int32_t db)
{
    const uint8_t *tex = s->tex, *tab = s->tab;
    uint32_t tu = s->tu, tv = s->tv, z = s->z;
    const uint32_t dz = s->dz, mv = s->mv;
    const int sh = s->sh, su = s->su;
    for (int k = 0; k < m; k++, zp++, o++) {
        PIX(0, tab + (bb >> 16) * COVER_STEP);
        bb += db;
        tu += k & 1 ? s->du2 : s->du1;
        tv += k & 1 ? s->dv2 : s->dv1;
    }
}
#undef PIX
#undef COLOUR
#undef TEXEL

/* each texture at each of its sizes */
typedef struct {
    const uint8_t *tex;
    float    sc;                /* a texel of the first size, in 16.16 of this one */
    uint32_t mv;                /* the row's bits in a texel's place */
    uint8_t  sh, su;
} mip_t;
static mip_t s_mip[KX_COUNT][KX_MIPS];

void ktr_textures(void)
{
    for (int i = 0; i < KX_COUNT; i++)
        for (int m = 0; m < kx_tex[i].nmip; m++) {
            int wl = kx_tex[i].wl - m;
            s_mip[i][m] = (mip_t){ kx_tex[i].mip[m], (float)(65536 >> m), ((1u << wl) - 1) << wl, (uint8_t)(16 - wl), (uint8_t)(32 - wl) };
        }
}

/* Near, a texel is many pixels: the place read is shaken by less than a
 * texel, in a pattern of 2 x 2, and the edges blur. By the row's and the
 * column's parity: the first pixel's, and what the steps take turns to add,
 * so it costs nothing a pixel */
typedef struct {
    uint32_t u, v, step;
} shake_t;
static const shake_t SHAKE[2][2] = {
    { { 0x6000, (uint32_t)-0x4000, (uint32_t)-0x8000 }, { (uint32_t)-0x2000, 0x4000, 0x8000 } },
    { { (uint32_t)-0x4000, 0x6000, 0x8000 }, { 0x4000, (uint32_t)-0x2000, (uint32_t)-0x8000 } },
};

static inline void __attribute__((always_inline)) world_rows(const tri_t *t, const kt_view_t *v, uint16_t *out, uint16_t *zb, int zy, int y0, int y1,
                                                             ktr_work_t *c, uint32_t zmax, const bool ground, const uint32_t over)
{
    const kt_tex_t *tx = &kx_tex[t->mat];
    const bool skip = (ktr_mode & KTR_SKIP) != 0;
    const float ix = t->ix, adz = (ix < 0 ? -ix : ix) * 200.0f;
    const float vx0 = (float)v->x0, vx1 = (float)v->x1;
    const mip_t *mips = s_mip[t->mat];
    const int nmip = tx->nmip;
    const uint16_t *tab0 = tx->tab;
    const ptrdiff_t zout = (char *)(out + y0 * W) - (char *)(zb + (y0 - zy) * W);   /* from a depth to its colour */
    seg_t sg;
    sg.dz = (uint32_t)sat(ix * (KT_ZSCALE * 65536.0f));
    float yc = (float)y0 + 0.5f;
    uint32_t *cov = c->cell.cov[y0 - zy];
    zb += (y0 - zy) * W;
    for (int y = y0; y < y1;) {
        bool top = y < t->ym;
        int ye = top && t->ym < y1 ? t->ym : y1;
        sides_t s;
        sides(t, top, &s);
        for (; y < ye; y++, yc += 1.0f, zb += W, cov += CELLS) {
            int x = ceil_px(most(s.lx + (yc - s.ly) * s.ls, vx0)), x1 = ceil_px(least(s.rx + (yc - s.ry) * s.rs, vx1));
            int n = x1 - x;
            if (n <= 0 || (skip && behind(cov, x, x1, zmax))) continue;
            float fx = (float)x + 0.5f;
            float iz = t->i0 + fx * ix + yc * t->iy;
            float uz = t->u0 + fx * t->ux + yc * t->uy;
            float vz = t->v0 + fx * t->vx + yc * t->vy;
            float lz = t->l0 + fx * t->lx1 + yc * t->ly;
            float bz = ground ? t->b0 + fx * t->bx1 + yc * t->by : 0, b = 0;
            if (iz < 1e-4f) iz = 1e-4f;
            float w = 0, u = 0, vv = 0;
            bool have = false;              /* w, u, vv and b are this place's */
            /* a wall going away needs its divisions nearer to each other */
            int span = adz > iz ? 8 : 16;
            uint32_t z = z_fix(iz);
            do {
                int m = n < span ? n : span;
                float fm = (float)m;
                float iz2 = iz + ix * fm;
                if (iz2 < 1e-4f) iz2 = 1e-4f;
                uint32_t z2 = z_fix(iz2), hi = z, lo = z2;
                if (z2 > z) hi = z2, lo = z;
                float uz1 = uz, vz1 = vz, bz1 = bz;
                uz += t->ux * fm;
                vz += t->vx * fm;
                lz += t->lx1 * fm;
                if (ground) bz += t->bx1 * fm;
                hi = (hi + over) >> 16;
                const uint32_t bits = ((1u << m) - 1) << (x & 15), b0 = bits & 0xFFFF, b1 = bits >> 16;
                const int ci = x >> 4;
                const uint32_t c0 = cov[ci], c1 = b1 ? cov[ci + 1] : ~0u;
                if (skip && !(~c0 & b0) && !(~c1 & b1) && c0 >> 16 > hi && c1 >> 16 > hi) {
                    have = false;
                    goto next;
                }
                float w2 = kt_rcp(iz2);
                if (!have) {
                    w = kt_rcp(iz);
                    u = uz1 * w;
                    vv = vz1 * w;
                    if (ground) b = within(bz1 * w, 0, BTOP);
                    have = true;
                }
                float u2 = uz * w2, v2 = vz * w2;
                int l = (int)within(lz * w2, 0, KX_LIGHTS * 16 - 1) >> 4;
                int fog = fog_row(w2, y);
                const mip_t *mp = &mips[mip_of(t->k * w * w * w2, nmip)];
                float sc = mp->sc, rs = sc * s_rec[m];
                uint32_t tu = (uint32_t)sat(u * sc), tv = (uint32_t)sat(vv * sc);
                uint32_t du = (uint32_t)sat((u2 - u) * rs), dv = (uint32_t)sat((v2 - vv) * rs);
                uint32_t du1 = du, dv1 = dv, du2 = du, dv2 = dv;
                if (mp == mips) {
                    const shake_t *q = &SHAKE[y & 1][x & 1];
                    tu += q->u;
                    tv += q->v;
                    du1 += q->step;
                    dv1 -= q->step;
                    du2 -= q->step;
                    dv2 += q->step;
                }
                const int sh = mp->sh;
                sg.tex = mp->tex;
                sg.tab = (const uint8_t *)(tab0 + (l * KX_FOGS + fog) * 64);
                sg.tu = tu << sh;
                sg.du1 = du1 << sh;
                sg.du2 = du2 << sh;
                sg.tv = tv;
                sg.dv1 = dv1;
                sg.dv2 = dv2;
                sg.z = z < 0xFFF00000u ? z + over : z;
                sg.mv = mp->mv;
                sg.sh = sh;
                sg.su = mp->su;
                bool empty = false;
                if (skip) {
                    const uint8_t *bit = &c->cell.bit[(y - zy) >> 2][ci];
                    empty = !((c0 & b0) | bit[0]);
                    lo = (lo >> 16) - 1;
                    cover(&c->cell, y - zy, ci, c0, b0, lo);
                    if (b1) {
                        empty = empty && !((c1 & b1) | bit[1]);
                        cover(&c->cell, y - zy, ci + 1, c1, b1, lo);
                    }
                }
                uint16_t *zp = zb + x, *o = (uint16_t *)((char *)zp + zout);
                if (ground) {
                    /* a sliver's may be anything: never out of the tables */
                    float b2 = within(bz * w2, 0, BTOP);
                    int32_t bb = (int32_t)(b * 2048.0f), db = (int32_t)((b2 - b) * 2048.0f * s_rec[m]);
                    b = b2;
                    if ((bb >> 16) != ((bb + db * m) >> 16)) {
                        seg_blend(&sg, zp, o, m, bb, db);
                        goto drawn;
                    }
                    sg.tab += (bb >> 16) * COVER_STEP;
                }
                if (empty) seg_new(&sg, zp, o, m);
                else seg_test(&sg, zp, o, m);
            drawn:
                w = w2;
                u = u2;
                vv = v2;
            next:
                iz = iz2;
                z = z2;
                n -= m;
                x += m;
            } while (n > 0);
        }
    }
}

static void fill_ground(const tri_t *t, const kt_view_t *v, uint16_t *out, uint16_t *zb, int zy, int y0, int y1, ktr_work_t *c, uint32_t zmax)
{
    world_rows(t, v, out, zb, zy, y0, y1, c, zmax, true, 0);
}

static void fill_built(const tri_t *t, const kt_view_t *v, uint16_t *out, uint16_t *zb, int zy, int y0, int y1, ktr_work_t *c, uint32_t zmax)
{
    /* the road over its ground: from high up and far away the depth's steps
     * are more than the hand that separates them */
    world_rows(t, v, out, zb, zy, y0, y1, c, zmax, false, t->mat == KX_ROAD || t->mat == KX_KERB || t->mat == KX_WOOD ? 2u << 16 : 0);
}

static void fill_sky(const ktr_slot_t *sl, const kt_view_t *v, uint16_t *out, const uint16_t *zb, int zy, int y0, int y1, const cells_t *c)
{
    float kr = KX_SKYH / (KX_SKYTAN * v->f);
    for (int y = y0; y < y1 && (float)y < v->hor; y++) {
        float r = (v->hor - (float)y - 0.5f) * kr + ((y & 1) ? 0.5f : 0.0f);
        int row = r < 0 ? 0 : r > KX_SKYH - 1 ? KX_SKYH - 1 : (int)r;
        const uint8_t *s = (const uint8_t *)(kx_sky + row * KX_SKYW);
        const uint16_t *cx = sl->skyx[y & 1], *z = zb + (y - zy) * W;
        const uint32_t *cov = c->cov[y - zy];
        uint16_t *o = out + y * W;
        for (int x = 0; x < W; x += 16) {
            uint32_t w = cov[x >> 4];
            if ((w & 0xFFFF) == 0xFFFF && w >> 16) continue;
            int e = x + 16 < W ? x + 16 : W;
            if (e == x + 16 && !(w & 0xFFFF) && !c->bit[(y - zy) >> 2][x >> 4] && (ktr_mode & KTR_SKIP)) {
                /* nothing in front: two at a time */
                for (int i = x; i < e; i += 2)
                    *(two_t *)(void *)(o + i) = *(const uint16_t *)(s + cx[i]) | (uint32_t)*(const uint16_t *)(s + cx[i + 1]) << 16;
                continue;
            }
            for (int i = x; i < e; i++)
                if (!z[i]) o[i] = *(const uint16_t *)(s + cx[i]);
        }
    }
}

/* the sea is the plane at 0: a row of it has one depth, and what is drawn
 * already says how deep the bottom is. Foam where it touches */
static void fill_sea(float time, const kt_view_t *v, uint16_t *out, uint16_t *zb, int zy, int y0, int y1, const cells_t *c)
{
    float cz = v->cz < 0.3f ? 0.3f : v->cz;
    int first = (int)(v->hor + 0.5f);
    if (first < y0) first = y0;
    int t1 = (int)(time * ktr_sea_speed * 5.0f * 65536.0f) & 0x7FFFFF, t2 = (int)(time * ktr_sea_speed * 3.6f * 65536.0f) & 0x7FFFFF;
    for (int y = first; y < y1; y++) {
        float dy = (float)y + 0.5f - v->hor;
        if (dy < 0.25f) dy = 0.25f;
        float d = cz * v->f / dy;
        uint32_t zs = (uint32_t)(KT_ZSCALE / d);
        if (zs < 1) zs = 1;
        const uint16_t *z = zb + (y - zy) * W;
        uint16_t *o = out + y * W;
        const uint32_t *cov = c->cov[y - zy];
        const uint32_t zc = zs << 16 | 0xFFFF;    /* covered whole, and nearer */
        int x = v->x0;
        while (x < v->x1) {
            if (!(x & 15) && (cov[x >> 4] | 0xFFFF0000u) == ~0u && cov[x >> 4] >= zc) x += 16;
            else if (z[x] >= zs) x++;
            else break;
        }
        if (x >= v->x1) continue;
        const uint16_t *tab = kx_sea_tab + fog_row(d, y) * KX_SEAD * 64;
        /* 10 texels a metre */
        float px = d / v->f;
        float k = 10.0f * px * (d / cz) * 10.0f * px;       /* texels a pixel, squared */
        int mip = mip_of(k, KX_SEAM);
        const uint8_t *tex = kx_sea[mip];
        int wl = 7 - mip, sh = 16 - wl;
        uint32_t mu = (1u << wl) - 1, mv = mu << wl;
        float sc = 10.0f / (float)(1 << mip);
        float wx = v->cx + d * v->fx - (v->cxo - 0.5f - (float)x) * px * v->rx;
        float wy = v->cy + d * v->fy - (v->cxo - 0.5f - (float)x) * px * v->ry;
        int32_t u = (int32_t)(wx * sc * 65536.0f), w = (int32_t)(wy * sc * 65536.0f);
        int32_t du = (int32_t)(px * v->rx * sc * 65536.0f), dw = (int32_t)(px * v->ry * sc * 65536.0f);
        int32_t s1 = t1 >> mip, s2 = t2 >> mip;
        /* the depth of the water, from how much farther the bottom is */
        uint32_t rk = (uint32_t)(65536.0f / (float)zs);
        int32_t hk = (int32_t)(cz * (15.0f / 2.4f) * 256.0f);
        for (; x < v->x1; x++, u += du, w += dw) {
            uint32_t zg = z[x];
            if (zg >= zs) {
                while (!(x & 15) && x + 16 < v->x1 && (cov[x >> 4] | 0xFFFF0000u) == ~0u && cov[x >> 4] >= zc) {
                    x += 16;
                    u += du * 16;
                    w += dw * 16;
                }
                if (z[x] >= zs) continue;
                zg = z[x];
            }
            uint32_t a = tex[(((uint32_t)(w + s2) >> sh) & mv) | (((uint32_t)(u + s1) >> 16) & mu)];
            uint32_t b = tex[(((uint32_t)(u - s2) >> sh) & mv) | (((uint32_t)(w - s1) >> 16) & mu)];
            a += b;
            if (!zg) {
                o[x] = tab[(KX_SEAD - 1) * 64 + a];
                continue;
            }
            int32_t r = (int32_t)(((zs - zg) * rk) >> 8);           /* 0..256: how much of the way */
            int32_t h = (((r * (256 + r)) >> 8) * hk) >> 16;
            /* the waves come and go on the beach */
            if (h > KX_SEAD - 1) h = KX_SEAD - 1;
            int al = kx_sea_alpha[h];
            uint16_t c = tab[h * 64 + a];
            o[x] = al >= 32 ? c : ktr_blend(o[x], c, al);
        }
    }
}

static void fill_flat(const kt_flat_t *f, const kt_view_t *v, uint16_t *out, const uint16_t *zb, int zy, int y0, int y1)
{
    if (y0 < f->ya) y0 = f->ya;
    if (y1 > f->yb) y1 = f->yb;
    if (y0 >= y1) return;
    float area = (f->x[1] - f->x[0]) * (f->y[2] - f->y[0]) - (f->x[2] - f->x[0]) * (f->y[1] - f->y[0]);
    if (area < 1e-3f && area > -1e-3f) return;
    float inv = 1.0f / area;
    float d1 = f->z[1] - f->z[0], d2 = f->z[2] - f->z[0];
    float zx = (d1 * (f->y[2] - f->y[0]) - d2 * (f->y[1] - f->y[0])) * inv;
    float zy1 = (d2 * (f->x[1] - f->x[0]) - d1 * (f->x[2] - f->x[0])) * inv;
    for (int y = y0; y < y1; y++) {
        float yc = (float)y + 0.5f, a = 1e9f, b = -1e9f;
        for (int i = 0; i < 3; i++) {
            int j = i == 2 ? 0 : i + 1;
            float ya = f->y[i], yb = f->y[j];
            if ((ya <= yc) == (yb <= yc)) continue;
            /* always from the higher end: neighbours share the edge exactly */
            float x = ya < yb ? f->x[i] + (yc - ya) * (f->x[j] - f->x[i]) / (yb - ya) : f->x[j] + (yc - yb) * (f->x[i] - f->x[j]) / (ya - yb);
            if (x < a) a = x;
            if (x > b) b = x;
        }
        if (b <= (float)v->x0 || a >= (float)v->x1) continue;
        int x0 = a <= (float)v->x0 ? v->x0 : ceil_px(a), x1 = b >= (float)v->x1 ? v->x1 : ceil_px(b);
        if (x1 > v->x1) x1 = v->x1;
        float z = f->z[0] + ((float)x0 + 0.5f - f->x[0]) * zx + (yc - f->y[0]) * zy1;
        const uint16_t *zp = zb + (y - zy) * W;
        uint16_t *o = out + y * W;
        uint32_t zi = (uint32_t)(kt_clamp(z, 0, 65535) * 512.0f), dz = (uint32_t)sat(zx * 512.0f);
        for (int x = x0; x < x1; x++, zi += dz)
            if (((int32_t)zi >> 9) >= (int32_t)zp[x]) o[x] = ktr_blend(o[x], f->col, f->alpha);
    }
}

static void fill_disc(const kt_disc_t *s, const kt_view_t *v, uint16_t *out, const uint16_t *zb, int zy, int y0, int y1)
{
    int ya = (int)(s->y - s->r), yb = (int)(s->y + s->r) + 1;
    if (ya < y0) ya = y0;
    if (yb > y1) yb = y1;
    float r2 = s->r * s->r, ir2 = 1.0f / r2;
    for (int y = ya; y < yb; y++) {
        float dy = (float)y + 0.5f - s->y, h = r2 - dy * dy;
        if (h <= 0) continue;
        h = sqrtf(h);
        int x0 = (int)(s->x - h + 0.5f), x1 = (int)(s->x + h + 0.5f);
        if (x0 < v->x0) x0 = v->x0;
        if (x1 > v->x1) x1 = v->x1;
        const uint16_t *zp = zb + (y - zy) * W;
        uint16_t *o = out + y * W;
        if (!s->soft) {
            for (int x = x0; x < x1; x++)
                if (s->z >= zp[x]) o[x] = ktr_blend(o[x], s->col, s->alpha);
            continue;
        }
        float a0 = (float)s->alpha * 1.5f;
        for (int x = x0; x < x1; x++) {
            if (s->z < zp[x]) continue;
            float dx = (float)x + 0.5f - s->x;
            int a = (int)(a0 * (1.0f - (dx * dx + dy * dy) * ir2));
            if (a > 0) o[x] = ktr_blend(o[x], s->col, a > s->alpha ? s->alpha : a);
        }
    }
}

static void words(void *at, uint32_t v, int n)
{
    two_t *p = at;
    for (; n >= 8; n -= 8, p += 8) {
        p[0] = v;
        p[1] = v;
        p[2] = v;
        p[3] = v;
        p[4] = v;
        p[5] = v;
        p[6] = v;
        p[7] = v;
        __asm__("" : : : "memory");
    }
    for (; n > 0; n--) *p++ = v;
}

void ktr_band(const ktr_slot_t *sl, int b, ktr_work_t *c, uint16_t *cell)
{
    const kt_scene_t *s = &sl->sc;
    const kt_view_t *v = &s->v;
    const int y0 = b * KT_BAND, y1 = y0 + KT_BAND;
    uint16_t *zb = c->z, *out = cell - y0 * W;          /* rows are counted from the frame's first */
    cells_t *l = &c->cell;
    words(zb, 0, KT_BAND * W / 2);
    words(l->cov, NOTHING, sizeof l->cov / 4);
    /* the last 16 columns are not all in the frame: what is out is covered */
    if (W & 15)
        for (int y = 0; y < KT_BAND; y++) l->cov[y][CELLS - 1] = 0xFFFF0000u | (0xFFFFu << (W & 15) & 0xFFFF);
    words(l->bit, 0, sizeof l->bit / 4);
    memset(l->all, 0, sizeof l->all);
    memset(l->low, 0xFF, sizeof l->low);
    memset(l->full, 0, sizeof l->full);
    l->rows = KT_BAND;
    for (int i = 0; i < s->nitem; i++) {
        const range_t *r = &sl->range[i];
        if (!r->n || b < r->box.ba || b > r->box.bb || hidden(l, &r->box)) continue;
        if (r->mesh) {
            fill_mesh(sl, r, b, v, out, zb, y0, y1, c);
            continue;
        }
        const box_t *x = &sl->box[r->first];
        for (int k = 0; k < r->n; k++, x++) {
            if (b < x->ba || b > x->bb || hidden(l, x)) continue;
            const tri_t *t = &sl->tri[x - sl->box];
            int ya = t->ya > y0 ? t->ya : y0, yb = t->yb < y1 ? t->yb : y1;
            (t->mat == KX_GROUND ? fill_ground : fill_built)(t, v, out, zb, y0, ya, yb, c, x->zmax);
        }
    }
    fill_sky(sl, v, out, zb, y0, y0, y1, l);
    if ((float)y1 > v->hor) fill_sea(sl->time, v, out, zb, y0, y0, y1, l);
    for (int i = 0; i < s->nflat; i++)
        if (s->flat[i].ya < y1 && s->flat[i].yb > y0) fill_flat(&s->flat[i], v, out, zb, y0, y0, y1);
    for (int i = 0; i < s->ndisc; i++) {
        const kt_disc_t *d = &s->disc[i];
        if (d->y - d->r < (float)y1 && d->y + d->r > (float)y0) fill_disc(d, v, out, zb, y0, y0, y1);
    }
}

/* where in a row of the sky each column of the frame reads, in bytes: once a
 * frame. The angle of each is kept while the lens is the same */
static void sky_columns(ktr_slot_t *s)
{
    const kt_view_t *v = &s->sc.v;
    if (s_angf != v->f) {
        s_angf = v->f;
        for (int x = 0; x < W; x++) {
            /* to the right the angle goes down and the column up */
            float a = atan2f((float)x + 0.5f - (float)W * 0.5f, v->f) * (KX_SKYW / 6.2831853f) + KX_SKYW;
            s_ang[x] = (uint16_t)((int)(a * 64 + ((x & 1) ? 32 : 0)) & 0xFFFF);
            s_ang[W + x] = (uint16_t)((int)(a * 64 + ((x & 1) ? 0 : 32)) & 0xFFFF);
        }
    }
    int off = (int)(-v->yaw * (KX_SKYW / 6.2831853f) * 64.0f);
    for (int k = 0; k < 2; k++)
        for (int x = 0; x < W; x++) s->skyx[k][x] = (uint16_t)(((((int)s_ang[k * W + x] + off) >> 6) & (KX_SKYW - 1)) * 2);
}

void ktr_build(ktr_slot_t *s, ktr_info_t *info)
{
    s->time = ktr_time;
    s->ntri = s->nmtri = s->nmvtx = s->dropped = s->verts = 0;
    sky_columns(s);
    for (int i = 0; i < s->sc.nitem; i++) {
        const kt_item_t *it = &s->sc.item[i];
        range_t *r = &s->range[i];
        r->n = 0;
        r->first = 0;
        r->mesh = it->w == NULL;
        r->box = (box_t){ .ba = 255, .ca = 255 };
        geo_t g = { .v = &s->sc.v, .o = s, .r = r };
        if (it->w) geo_world(&g, it);
        else geo_mesh(&g, it);
    }
    if (info) *info = (ktr_info_t){ .items = s->sc.nitem, .tris = s->ntri, .mtris = s->nmtri, .corners = s->nmvtx, .verts = s->verts, .dropped = s->dropped };
}

/* --------------------------------------------------------------------------
 * What lets through
 * -------------------------------------------------------------------------- */
void ktr_flat(kt_scene_t *s, const float a[3], const float b[3], const float c[3], uint16_t col, int alpha, float lift)
{
    if (s->nflat >= KT_FLATS || alpha <= 0) return;
    kt_flat_t *f = &s->flat[s->nflat];
    const float *p[3] = { a, b, c };
    float mn = 1e9f, mx = -1e9f, lx = 1e9f, rx = -1e9f;
    for (int i = 0; i < 3; i++) {
        float d;
        if (!ktr_project(&s->v, p[i][0], p[i][1], p[i][2], &f->x[i], &f->y[i], &d)) return;
        f->z[i] = KT_ZSCALE * lift / d;
        if (f->y[i] < mn) mn = f->y[i];
        if (f->y[i] > mx) mx = f->y[i];
        if (f->x[i] < lx) lx = f->x[i];
        if (f->x[i] > rx) rx = f->x[i];
    }
    if (rx < (float)s->v.x0 || lx > (float)s->v.x1 || mx <= (float)s->v.y0 || mn >= (float)s->v.y1) return;
    int ya = mn <= (float)s->v.y0 ? s->v.y0 : ceil_px(mn), yb = mx >= (float)s->v.y1 ? s->v.y1 : ceil_px(mx);
    if (ya >= yb) return;
    f->ya = (int16_t)ya;
    f->yb = (int16_t)yb;
    f->col = col;
    f->alpha = (uint8_t)(alpha > 32 ? 32 : alpha);
    s->nflat++;
}

void ktr_line(kt_scene_t *s, const float a[3], const float b[3], float half, uint16_t col, int alpha)
{
    /* across it and across the way it is looked at */
    const kt_view_t *v = &s->v;
    float dx = b[0] - a[0], dy = b[1] - a[1], dz = b[2] - a[2];
    float ex = a[0] - v->cx, ey = a[1] - v->cy, ez = a[2] - v->cz;
    float nx = dy * ez - dz * ey, ny = dz * ex - dx * ez, nz = dx * ey - dy * ex;
    float n = sqrtf(nx * nx + ny * ny + nz * nz);
    if (n < 1e-5f) return;
    n = half / n;
    nx *= n;
    ny *= n;
    nz *= n;
    float p[4][3] = { { a[0] + nx, a[1] + ny, a[2] + nz }, { b[0] + nx, b[1] + ny, b[2] + nz },
                      { b[0] - nx, b[1] - ny, b[2] - nz }, { a[0] - nx, a[1] - ny, a[2] - nz } };
    ktr_flat(s, p[0], p[1], p[2], col, alpha, 1.004f);
    ktr_flat(s, p[0], p[2], p[3], col, alpha, 1.004f);
}

void ktr_disc(kt_scene_t *s, const float p[3], float radius, uint16_t col, int alpha, bool soft, float min_px)
{
    if (s->ndisc >= KT_DISCS || alpha <= 0) return;
    kt_disc_t *o = &s->disc[s->ndisc];
    float d;
    if (!ktr_project(&s->v, p[0], p[1], p[2], &o->x, &o->y, &d)) return;
    float r = radius * s->v.f / d;
    if (r < min_px) r = min_px;
    if (r < 0.4f || r > 400) return;
    if (o->x + r < (float)s->v.x0 || o->x - r > (float)s->v.x1 || o->y + r < (float)s->v.y0 || o->y - r > (float)s->v.y1) return;
    o->r = r;
    float z = KT_ZSCALE / (d - radius * 0.4f > KT_ZNEAR ? d - radius * 0.4f : KT_ZNEAR);
    o->z = (uint16_t)(z > 65535 ? 65535 : z);
    o->col = col;
    o->alpha = (uint8_t)(alpha > 32 ? 32 : alpha);
    o->soft = soft;
    s->ndisc++;
}

void ktr_scene_finish(kt_scene_t *s)
{
    /* they come nearly in order: by insertion */
    for (int i = 1; i < s->ndisc; i++) {
        kt_disc_t t = s->disc[i];
        int j = i;
        while (j > 0 && s->disc[j - 1].z > t.z) {
            s->disc[j] = s->disc[j - 1];
            j--;
        }
        s->disc[j] = t;
    }
}

void ktr_fill(uint16_t *out, int W, int y0, int y1, const float *xs, const float *ys, uint16_t col, int alpha)
{
    for (int y = y0; y < y1; y++) {
        float yc = (float)y + 0.5f, a = 1e9f, b = -1e9f;
        for (int i = 0; i < 3; i++) {
            int j = i == 2 ? 0 : i + 1;
            if ((ys[i] <= yc) == (ys[j] <= yc)) continue;
            float x = xs[i] + (yc - ys[i]) * (xs[j] - xs[i]) / (ys[j] - ys[i]);
            if (x < a) a = x;
            if (x > b) b = x;
        }
        if (b <= 0 || a >= (float)W || a > b) continue;
        int x0 = a <= 0 ? 0 : ceil_px(a), x1 = b >= (float)W ? W : ceil_px(b);
        uint16_t *o = out + y * W;
        if (alpha >= 32) for (int x = x0; x < x1; x++) o[x] = col;
        else for (int x = x0; x < x1; x++) o[x] = ktr_blend(o[x], col, alpha);
    }
}

/* --------------------------------------------------------------------------
 * The pieces as numbers
 * -------------------------------------------------------------------------- */
void ktr_id_view(const kt_cam_t *cam, kt_view_t *v)
{
    ktr_view(cam, 0, 0, KT_IDW, KT_IDH, v);
}

void ktr_id_clear(kt_idbuf_t *b)
{
    memset(b, 0, sizeof *b);
}

static void id_tri(kt_idbuf_t *b, const float x[3], const float y[3], const float iz[3], uint16_t id)
{
    float area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
    if (area >= -1e-6f) return;
    float inv = 1.0f / area, d1 = iz[1] - iz[0], d2 = iz[2] - iz[0];
    float zx = (d1 * (y[2] - y[0]) - d2 * (y[1] - y[0])) * inv, zy = (d2 * (x[1] - x[0]) - d1 * (x[2] - x[0])) * inv;
    float mn = y[0], mx = y[0];
    for (int i = 1; i < 3; i++) {
        if (y[i] < mn) mn = y[i];
        if (y[i] > mx) mx = y[i];
    }
    if (mx <= 0 || mn >= KT_IDH) return;
    int y0 = mn <= 0 ? 0 : ceil_px(mn), y1 = mx >= KT_IDH ? KT_IDH : ceil_px(mx);
    for (int r = y0; r < y1; r++) {
        float yc = (float)r + 0.5f, a = 1e9f, e = -1e9f;
        for (int i = 0; i < 3; i++) {
            int j = i == 2 ? 0 : i + 1;
            if ((y[i] <= yc) == (y[j] <= yc)) continue;
            float xx = x[i] + (yc - y[i]) * (x[j] - x[i]) / (y[j] - y[i]);
            if (xx < a) a = xx;
            if (xx > e) e = xx;
        }
        if (e <= 0 || a >= KT_IDW || a > e) continue;
        int x0 = a <= 0 ? 0 : ceil_px(a), x1 = e >= KT_IDW ? KT_IDW : ceil_px(e);
        float z = iz[0] + ((float)x0 + 0.5f - x[0]) * zx + (yc - y[0]) * zy;
        uint16_t *zp = b->z + r * KT_IDW, *ip = b->id + r * KT_IDW;
        for (int xx = x0; xx < x1; xx++, z += zx) {
            int k = (int)(z * KT_ZSCALE);
            if (k > 65535) k = 65535;
            if (k > zp[xx]) {
                zp[xx] = (uint16_t)k;
                ip[xx] = id;
            }
        }
    }
}

void ktr_id_draw(kt_idbuf_t *b, const kt_view_t *v, const kt_wmesh_t *m, uint16_t id)
{
    float p[256][3];
    if (m->nv > 256) return;
    for (int i = 0; i < m->nv; i++) {
        float dx = m->v[i].x - v->cx, dy = m->v[i].y - v->cy;
        p[i][0] = dx * v->fx + dy * v->fy;
        p[i][1] = dx * v->rx + dy * v->ry;
        p[i][2] = m->v[i].z - v->cz;
    }
    for (int i = 0; i < m->nt; i++) {
        const uint8_t id3[3] = { m->t[i].a, m->t[i].b, m->t[i].c };
        float q[4][3];
        int n = 0;
        for (int k = 0; k < 3; k++) {
            const float *a = p[id3[k]], *c = p[id3[k == 2 ? 0 : k + 1]];
            bool ia = a[0] >= KT_ZNEAR, ic = c[0] >= KT_ZNEAR;
            if (ia) memcpy(q[n++], a, sizeof q[0]);
            if (ia != ic) {
                float t = (KT_ZNEAR - a[0]) / (c[0] - a[0]);
                q[n][0] = KT_ZNEAR;
                q[n][1] = a[1] + (c[1] - a[1]) * t;
                q[n][2] = a[2] + (c[2] - a[2]) * t;
                n++;
            }
        }
        if (n < 3) continue;
        float x[4], y[4], z[4];
        for (int k = 0; k < n; k++) {
            z[k] = 1.0f / q[k][0];
            x[k] = v->cxo + q[k][1] * v->f * z[k];
            y[k] = v->hor - q[k][2] * v->f * z[k];
        }
        id_tri(b, x, y, z, id);
        if (n == 4) {
            float x2[3] = { x[0], x[2], x[3] }, y2[3] = { y[0], y[2], y[3] }, z2[3] = { z[0], z[2], z[3] };
            id_tri(b, x2, y2, z2, id);
        }
    }
}

bool ktr_id_box(const kt_idbuf_t *b, const kt_view_t *v, float x, float y, float z0, float z1, float r)
{
    float dx = x - v->cx, dy = y - v->cy;
    float d = dx * v->fx + dy * v->fy - r;
    float lat = dx * v->rx + dy * v->ry;
    if (d < 1.0f) return d > -2 * r - 1.0f && lat < 3 * r + 3 && lat > -3 * r - 3;
    float iz = 1.0f / d, k = v->f * iz;
    float x0 = v->cxo + (lat - r) * k - 1, x1 = v->cxo + (lat + r) * k + 1;
    float ya = v->hor - (z1 - v->cz) * k - 1, yb = v->hor - (z0 - v->cz) * k + 1;
    if (x1 < 0 || x0 >= KT_IDW || yb < 0 || ya >= KT_IDH) return false;
    int xi = x0 < 0 ? 0 : (int)x0, xj = x1 >= KT_IDW ? KT_IDW - 1 : (int)x1;
    int yi = ya < 0 ? 0 : (int)ya, yj = yb >= KT_IDH ? KT_IDH - 1 : (int)yb;
    int z = (int)(KT_ZSCALE * iz);
    for (int j = yi; j <= yj; j++)
        for (int i = xi; i <= xj; i++)
            if (b->z[j * KT_IDW + i] <= z) return true;
    return false;
}
