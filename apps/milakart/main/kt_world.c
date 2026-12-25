/*
 * MILA KART - the land (see kt_world.h)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
#include "kt_world.h"
#include "kt_mem.h"
#include "kt_models.h"
#include "kt_tex.h"
#include "kt_theme.h"
#include "kt_seen.h"

#include <math.h>
#include <string.h>

int kw_npiece, kw_nprop, kw_nstretch;
kw_piece_t *kw_piece;
kw_prop_t  *kw_prop;
kw_info_t   kw_info;

#define PIECE_CAP 460
#define PROP_CAP  440
#define NV        (KW_CELLS + 1)

static float   *s_h;                    /* NV * NV metres */
static uint8_t *s_near;                 /* 1: under the road or beside it */
static float    s_sun[3];

/* the pieces' corners and triangles, one after the other in big blocks */
#define POOL_V (4096)
#define POOL_T (6144)
typedef struct pool {
    struct pool *next;
    int nv, nt;
    kt_wvtx_t v[POOL_V];
    kt_wtri_t t[POOL_T];
} pool_t;
static pool_t *s_pool;

/* the stretches' lists: a number (the pieces first, then the props) */
static uint16_t *s_list;
static int32_t  *s_first;               /* kw_nstretch + 1 */

/* --------------------------------------------------------------------------
 * The ground
 * -------------------------------------------------------------------------- */
typedef struct {
    float x, y, r, h;
    float steep;                /* where its side begins to fall, 0..1 of its radius: near 1 a cliff */
} hill_t;

static float hills(const hill_t *H, int n, float x, float y, float rough)
{
    float h = 0;
    for (int i = 0; i < n; i++) {
        float ex = (x - H[i].x) / H[i].r, ey = (y - H[i].y) / H[i].r, d = sqrtf(ex * ex + ey * ey);
        if (d > 1.4f) continue;
        d += (kx_fbm(x * 0.045f, y * 0.045f, 0, 31u + (uint32_t)i, 3) - 0.5f) * rough;
        h += H[i].h * kt_smooth(1.0f, H[i].steep, d) * (0.86f + 0.28f * kx_noise(x * 0.09f, y * 0.09f, 0, 41));
    }
    return h;
}

/* land with a round shore: 1 inside, 0 out */
static float shore(float x, float y, float cx, float cy, float rx, float ry, float in)
{
    float ax = fabsf(x - cx) / rx, ay = fabsf(y - cy) / ry, r = ax * ax * ax + ay * ay * ay;
    r += (kx_fbm(x * 0.022f + 40, y * 0.022f + 40, 0, 7, 3) - 0.5f) * 0.36f;
    return kt_smooth(1.10f, in, r);
}

static float bay(float x, float y)
{
    float ax = fabsf(x + 18) / 184, ay = fabsf(y - 12) / 193;
    float r = ax * ax * ax + ay * ay * ay;
    r += (kx_fbm(x * 0.022f + 40, y * 0.022f + 40, 0, 7, 3) - 0.5f) * 0.36f;
    float dx = x - 186, dy = y + 58, in = sqrtf(dx * dx + dy * dy);
    float land = kt_smooth(1.10f, 0.72f, r) * kt_smooth(46, 82, in);
    float h = -5.5f + 9.2f * land;
    float inland = kt_smooth(0.62f, 1.0f, land);
    h += inland * 9.0f * (kx_fbm(x * 0.016f + 9, y * 0.016f + 5, 0, 21, 4) - 0.36f) * kt_smooth(-150, -70, y);
    /* three hills: the one the tunnel goes through, the one of the middle
     * that hides one half of the circuit from the other, and the fort's */
    static const float H[4][5] = {
        { -8, 190, 58, 23, 1 }, { 8, 108, 52, 27, 1 }, { 30, -78, 60, 17, 1 }, { -116, 34, 40, 12, 1 },
    };
    for (int i = 0; i < 4; i++) {
        float ex = (x - H[i][0]) / H[i][2], ey = (y - H[i][1]) / H[i][2], d = sqrtf(ex * ex + ey * ey);
        d += (kx_fbm(x * 0.045f, y * 0.045f, 0, 31u + (uint32_t)i, 3) - 0.5f) * 0.42f;
        float k = kt_smooth(1.0f, 0.25f, d);
        h += H[i][3] * k * (0.82f + 0.36f * kx_noise(x * 0.09f, y * 0.09f, 0, 41));
    }
    return h;
}

/* mesas with their sides cut, dunes between them, and the plain of dust all round */
static float rust(float x, float y)
{
    static const hill_t H[] = {
        { -118, 48, 40, 24, 0.80f }, { 92, 104, 52, 30, 0.82f }, { -24, 172, 34, 20, 0.78f }, { 26, 0, 46, 26, 0.80f },
        { -130, -90, 38, 28, 0.80f }, { 60, -118, 40, 22, 0.82f }, { 206, -20, 34, 26, 0.78f }, { -88, -186, 48, 21, 0.70f },
        { -206, 150, 40, 30, 0.80f }, { 214, 200, 40, 24, 0.80f }, { -30, -118, 26, 15, 0.76f }, { -212, -170, 36, 26, 0.80f },
    };
    float land = shore(x, y, 2, 0, 214, 214, 0.74f);
    float h = -3.0f + 6.6f * land + 3.2f * land * kx_fbm(x * 0.020f + 3, y * 0.035f + 5, 0, 22, 3);
    return h + hills(H, (int)(sizeof H / sizeof H[0]), x, y, 0.20f);
}

/* a flat yard with heaps */
static float scrap(float x, float y)
{
    static const hill_t H[] = {
        { 60, 108, 40, 19, 0.20f }, { -118, 116, 34, 17, 0.20f }, { 96, -4, 24, 11, 0.20f }, { 62, -96, 44, 21, 0.18f },
        { -96, -52, 36, 17, 0.20f }, { -8, 26, 24, 9, 0.30f }, { 50, -150, 58, 15, 0.40f }, { -96, 60, 26, 13, 0.20f },
        { 206, 20, 34, 20, 0.20f }, { -30, 206, 40, 13, 0.30f }, { 206, -160, 40, 18, 0.20f }, { -40, -190, 46, 16, 0.25f },
    };
    float land = shore(x, y, -8, 6, 212, 206, 0.80f);
    float h = -2.6f + 5.2f * land + 1.6f * land * kx_fbm(x * 0.03f + 11, y * 0.03f + 2, 0, 23, 3);
    return h + hills(H, (int)(sizeof H / sizeof H[0]), x, y, 0.50f);
}

/* lawn in soft mounds, and a pond in the middle that joins the water round it */
static float garden(float x, float y)
{
    static const hill_t H[] = {
        { -30, 100, 46, 9, 0.30f }, { 118, 116, 44, 10, 0.20f }, { -96, 128, 40, 9, 0.20f }, { -200, 40, 40, 11, 0.20f },
        { 90, -96, 50, 9, 0.20f }, { -60, -100, 46, 8, 0.20f }, { -36, 48, 34, 7, 0.20f },
    };
    float land = shore(x, y, -2, 4, 212, 210, 0.78f);
    float px = (x - 8) / 62, py = (y + 14) / 46, pond = sqrtf(px * px + py * py) + (kx_fbm(x * 0.05f, y * 0.05f, 0, 27, 3) - 0.5f) * 0.3f;
    land *= kt_smooth(0.72f, 1.06f, pond);
    float h = -4.0f + 7.6f * land + 2.6f * land * kx_fbm(x * 0.024f + 1, y * 0.024f + 8, 0, 24, 3);
    return h + hills(H, (int)(sizeof H / sizeof H[0]), x, y, 0.40f) * land;
}

static float natural(float x, float y)
{
    switch (kt_world_id) {
    case KW_RUST: return rust(x, y);
    case KW_SCRAP: return scrap(x, y);
    case KW_GARDEN: return garden(x, y);
    default: return bay(x, y);
    }
}

static void shape_part(void *arg, int part)
{
    for (int j; (j = kt_take()) < NV;) {
        if (part == 0 && !kt_rest()) *(volatile bool *)arg = true;
        if (*(volatile bool *)arg) return;
        for (int i = 0; i < NV; i++) {
            float x = (float)i * KW_CELL - KW_HALF, y = (float)j * KW_CELL - KW_HALF;
            float h = natural(x, y);
            /* the nearest road that lies on the ground, and the nearest that flies */
            float bd = 1e9f, bz = 0, bh = 7, fd = 1e9f, fz = 0;
            bool gap = false;
            for (int k = 0; k < kt_trk.n; k++) {
                const kt_tp_t *p = &kt_trk.p[k];
                float dx = x - p->x, dy = y - p->y, d = dx * dx + dy * dy;
                if (p->flags & (TF_BRIDGE | TF_GAP)) {
                    if (d < fd) {
                        fd = d;
                        fz = p->z;
                        gap = (p->flags & (TF_GAP | TF_RAMP)) != 0;
                    }
                } else if (d < bd) {
                    bd = d;
                    bz = p->z;
                    bh = p->hw;
                }
            }
            bd = sqrtf(bd);
            fd = sqrtf(fd);
            uint8_t near = 0;
            if (fd < 30) {
                /* nothing of the ground reaches a road in the air, and under the jump there is a pool */
                float top = fz - (gap ? 0 : 3.4f), deep = gap ? -3.4f : -2.8f;
                float k = kt_smooth(gap ? 21 : 27, gap ? 9 : 11, fd);
                float want = gap ? deep : (h < top ? h : top);
                if (!gap && x > kt_wet[0] && x < kt_wet[1] && y > kt_wet[2] && y < kt_wet[3]) want = h < deep ? h : deep;
                h += (want - h) * k;
            }
            if (bd < 46) {
                float k = kt_smooth(bh + 26, bh + 5.5f, bd);
                if (gap && fd < 16) k *= kt_smooth(9, 16, fd);
                h += (bz - 0.42f - h) * k;
                if (bd < bh + 6.5f) near = 1;
            }
            if (h < -5.5f) h = -5.5f;
            s_h[j * NV + i] = h;
            s_near[j * NV + i] = near;
        }
        if (part) return;
    }
}

static inline float gh(int i, int j)
{
    i = i < 0 ? 0 : i > KW_CELLS ? KW_CELLS : i;
    j = j < 0 ? 0 : j > KW_CELLS ? KW_CELLS : j;
    return s_h[j * NV + i];
}

float kt_ground(float x, float y)
{
    float fx = (x + KW_HALF) / KW_CELL, fy = (y + KW_HALF) / KW_CELL;
    fx = kt_clamp(fx, 0, KW_CELLS - 0.001f);
    fy = kt_clamp(fy, 0, KW_CELLS - 0.001f);
    int i = (int)fx, j = (int)fy;
    fx -= (float)i;
    fy -= (float)j;
    /* the two triangles of the cell, as they are drawn */
    float a = gh(i, j), b = gh(i + 1, j), c = gh(i, j + 1), d = gh(i + 1, j + 1);
    return fx > fy ? a + (b - a) * fx + (d - b) * fy : a + (d - c) * fx + (c - a) * fy;
}

void kt_ground_n(float x, float y, float n[3])
{
    float dx = (kt_ground(x + 1.5f, y) - kt_ground(x - 1.5f, y)) / 3, dy = (kt_ground(x, y + 1.5f) - kt_ground(x, y - 1.5f)) / 3;
    float l = 1.0f / sqrtf(1 + dx * dx + dy * dy);
    n[0] = -dx * l;
    n[1] = -dy * l;
    n[2] = l;
}

/* --------------------------------------------------------------------------
 * Building pieces
 * -------------------------------------------------------------------------- */
#define BLOCK_CAP 160
kw_block_t kw_block[BLOCK_CAP];
int kw_nblock;

static void solid_at(float x, float y, float r, float top)
{
    if (kw_nblock < BLOCK_CAP) kw_block[kw_nblock++] = (kw_block_t){ x, y, r, top };
}

typedef struct {
    pool_t *p;
    kt_wmesh_t m;
    bool bad;
} mk_t;

static void mk_begin(mk_t *k)
{
    memset(k, 0, sizeof *k);
    if (!s_pool || s_pool->nv + 256 > POOL_V || s_pool->nt + 512 > POOL_T) {
        pool_t *n = kt_malloc(sizeof(pool_t));
        if (!n) {
            k->bad = true;
            return;
        }
        n->next = s_pool;
        n->nv = n->nt = 0;
        s_pool = n;
    }
    k->p = s_pool;
    k->m.v = &s_pool->v[s_pool->nv];
    k->m.t = &s_pool->t[s_pool->nt];
}

static int mk_v(mk_t *k, float x, float y, float z, float u, float v, float l, float b)
{
    if (k->bad || k->m.nv >= 256) {
        k->bad = true;
        return 0;
    }
    kt_wvtx_t *o = &k->p->v[k->p->nv + k->m.nv];
    o->x = x;
    o->y = y;
    o->z = z;
    o->u = (int16_t)kt_clamp(u * 256, -32760, 32760);
    o->v = (int16_t)kt_clamp(v * 256, -32760, 32760);
    o->l = (uint8_t)kt_clamp(l * 255, 0, 255);
    o->b = (uint8_t)kt_clamp(b, 0, 255);
    return k->m.nv++;
}

static void mk_t3(mk_t *k, int a, int b, int c, int tex)
{
    if (k->bad || k->m.nt >= 512) {
        k->bad = true;
        return;
    }
    kt_wtri_t *t = &k->p->t[k->p->nt + k->m.nt++];
    t->a = (uint8_t)a;
    t->b = (uint8_t)b;
    t->c = (uint8_t)c;
    t->tex = (uint8_t)tex;
}

/* a, b, c, d around it, the first turn of the hand from the front */
static void mk_q(mk_t *k, int a, int b, int c, int d, int tex)
{
    mk_t3(k, a, b, c, tex);
    mk_t3(k, a, c, d, tex);
}

static bool mk_end(mk_t *k, kt_wmesh_t *o)
{
    if (k->bad) return false;
    k->p->nv += k->m.nv;
    k->p->nt += k->m.nt;
    *o = k->m;
    return true;
}

/* the piece's reach, from its first level */
static bool piece_add(kw_piece_t *p, int lods)
{
    if (kw_npiece >= PIECE_CAP) return false;
    for (int i = lods; i < KW_LODS; i++) p->lod[i] = p->lod[lods - 1];
    const kt_wmesh_t *m = &p->lod[0];
    if (!m->nt) return true;
    float a[3] = { 1e9f, 1e9f, 1e9f }, b[3] = { -1e9f, -1e9f, -1e9f };
    for (int i = 0; i < m->nv; i++) {
        const float q[3] = { m->v[i].x, m->v[i].y, m->v[i].z };
        for (int j = 0; j < 3; j++) {
            if (q[j] < a[j]) a[j] = q[j];
            if (q[j] > b[j]) b[j] = q[j];
        }
    }
    p->x = (a[0] + b[0]) / 2;
    p->y = (a[1] + b[1]) / 2;
    p->z = (a[2] + b[2]) / 2;
    float dx = b[0] - a[0], dy = b[1] - a[1];
    p->r = sqrtf(dx * dx + dy * dy) / 2;
    kw_piece[kw_npiece++] = *p;
    return true;
}

static float light(const float n[3])
{
    float d = n[0] * s_sun[0] + n[1] * s_sun[1] + n[2] * s_sun[2];
    return kt_th->amb + 0.06f * n[2] + kt_th->dif * (d > 0 ? d : 0);
}

/* --------------------------------------------------------------------------
 * The ground's pieces
 * -------------------------------------------------------------------------- */
static void ground_v(mk_t *k, int i, int j, int st, float drop)
{
    float h = gh(i, j);
    if (st > 1) {
        /* with less detail the ground must not come up through the road: the
         * lowest of around, where there is a road */
        int r = st / 2;
        bool near = false;
        float mn = h;
        for (int b = -r; b <= r; b++)
            for (int a = -r; a <= r; a++) {
                int x = i + a, y = j + b;
                if (x < 0 || y < 0 || x > KW_CELLS || y > KW_CELLS) continue;
                if (s_near[y * NV + x]) near = true;
                if (gh(x, y) < mn) mn = gh(x, y);
            }
        if (near) h = mn - 0.12f * (float)st;
    }
    float x = (float)i * KW_CELL - KW_HALF, y = (float)j * KW_CELL - KW_HALF;
    float n[3] = { gh(i - 1, j) - gh(i + 1, j), gh(i, j - 1) - gh(i, j + 1), 2 * KW_CELL };
    float l = 1.0f / sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    n[0] *= l;
    n[1] *= l;
    n[2] *= l;
    float no = kx_fbm(x * 0.05f + 7, y * 0.05f + 3, 0, 55, 3) - 0.5f;
    /* sand by the water and by the road, grass inland, rock where it is steep */
    float g = kt_smooth(kt_th->g0, kt_th->g1, gh(i, j) + no * 3.0f) * 128;
    if (s_near[j * NV + i]) g *= 0.25f;
    float st1 = kt_smooth(0.90f, 0.74f, n[2] + no * 0.12f);
    g += (255 - g) * st1;
    float li = light(n) * (0.92f + 0.34f * no);
    if (gh(i, j) < 0.35f && !kt_th->dry) li *= 0.90f;   /* wet */
    /* the texture's repeats counted from the piece: small numbers */
    int ci = i / KW_CHUNK * KW_CHUNK, cj = j / KW_CHUNK * KW_CHUNK;
    (void)ci;
    (void)cj;
    mk_v(k, x, y, h - drop, x / 7.0f, y / 7.0f, li, g);
}

static bool ground_piece(int ci, int cj)
{
    kw_piece_t p;
    memset(&p, 0, sizeof p);
    int i0 = ci * KW_CHUNK, j0 = cj * KW_CHUNK;
    float top = -99;
    for (int j = 0; j <= KW_CHUNK; j++)
        for (int i = 0; i <= KW_CHUNK; i++)
            if (gh(i0 + i, j0 + j) > top) top = gh(i0 + i, j0 + j);
    if (top < -2.6f) return true;                       /* the sea has no bottom there */
    for (int lod = 0; lod < KW_LODS; lod++) {
        int st = 1 << lod, n = KW_CHUNK / st;
        mk_t k;
        mk_begin(&k);
        for (int j = 0; j <= n; j++)
            for (int i = 0; i <= n; i++) ground_v(&k, i0 + i * st, j0 + j * st, st, 0);
        for (int j = 0; j < n; j++)
            for (int i = 0; i < n; i++) {
                int a = j * (n + 1) + i, b = a + 1, c = a + n + 1, d = c + 1;
                float hm = gh(i0 + i * st, j0 + j * st), h2 = gh(i0 + (i + 1) * st, j0 + j * st);
                float h3 = gh(i0 + i * st, j0 + (j + 1) * st), h4 = gh(i0 + (i + 1) * st, j0 + (j + 1) * st);
                if (hm < -2.6f && h2 < -2.6f && h3 < -2.6f && h4 < -2.6f) continue;
                mk_t3(&k, a, b, d, KX_GROUND);
                mk_t3(&k, a, d, c, KX_GROUND);
            }
        /* a skirt round it, for the seam with a neighbour of another detail */
        int e0 = k.m.nv;
        for (int i = 0; i <= n; i++) ground_v(&k, i0 + i * st, j0, st, 1.6f * (float)st);
        for (int i = 0; i <= n; i++) ground_v(&k, i0 + n * st, j0 + i * st, st, 1.6f * (float)st);
        for (int i = 0; i <= n; i++) ground_v(&k, i0 + (n - i) * st, j0 + n * st, st, 1.6f * (float)st);
        for (int i = 0; i <= n; i++) ground_v(&k, i0, j0 + (n - i) * st, st, 1.6f * (float)st);
        for (int s = 0; s < 4; s++)
            for (int i = 0; i < n; i++) {
                int a, b;
                if (s == 0) a = i, b = i + 1;
                else if (s == 1) a = i * (n + 1) + n, b = a + n + 1;
                else if (s == 2) a = n * (n + 1) + n - i, b = a - 1;
                else a = (n - i) * (n + 1), b = a - n - 1;
                int c = e0 + s * (n + 1) + i;
                mk_q(&k, a, c, c + 1, b, KX_GROUND);
            }
        if (!mk_end(&k, &p.lod[lod])) return false;
    }
    return piece_add(&p, KW_LODS);
}

/* --------------------------------------------------------------------------
 * The road's pieces
 * -------------------------------------------------------------------------- */
/* a point of the road's across: lat metres to the left, up metres over it */
static int road_v(mk_t *k, const kt_tp_t *p, float lat, float up, float u, float v, float l, float b)
{
    return mk_v(k, p->x - p->ty * lat, p->y + p->tx * lat, p->z + up, u, v, l, b);
}

static float road_light(int i)
{
    const kt_tp_t *p = &kt_trk.p[i];
    float n[3] = { -p->slope * p->tx, -p->slope * p->ty, 1 };
    float l = light(n);
    if (p->flags & TF_TUNNEL) {
        int a = 0;
        while (a < 8 && (kt_trk.p[kt_seg_wrap(i - a)].flags & TF_TUNNEL) && (kt_trk.p[kt_seg_wrap(i + a)].flags & TF_TUNNEL)) a++;
        return l * (1.0f - 0.60f * (float)a / 8);
    }
    /* under the viaduct */
    if (!(p->flags & TF_BRIDGE))
        for (int j = 0; j < kt_trk.n; j++) {
            const kt_tp_t *q = &kt_trk.p[j];
            if (!(q->flags & TF_BRIDGE) || q->z < p->z + 4) continue;
            float dx = q->x - p->x - s_sun[0] / s_sun[2] * (q->z - p->z), dy = q->y - p->y - s_sun[1] / s_sun[2] * (q->z - p->z);
            if (dx * dx + dy * dy < 49) return l * 0.55f;
        }
    return l;
}

#define ROAD_REP 13.0f

static bool road_piece(int a, int len)
{
    kw_piece_t p;
    memset(&p, 0, sizeof p);
    static const int step[KW_LODS] = { 2, 4, 6 };
    for (int lod = 0; lod < KW_LODS; lod++) {
        mk_t k;
        mk_begin(&k);
        int prev[14] = { 0 };
        uint8_t was = 0;
        float v0 = floorf((float)a * kt_trk.step / ROAD_REP);
        for (int i = 0;; i += step[lod]) {
            if (i > len) i = len;
            int id = kt_seg_wrap(a + i);
            const kt_tp_t *q = &kt_trk.p[id];
            float v = (float)(a + i) * kt_trk.step / ROAD_REP - v0, l = road_light(id), w = q->hw;
            /* the flags of the stretch that ends here; the ends of a bridge fall on a piece's end */
            bool br = (kt_trk.p[kt_seg_wrap(a)].flags & TF_BRIDGE) != 0;
            int c[14], n = 0;
            if (br) {
                float vb = v * 1.6f;
                c[n++] = road_v(&k, q, w + 0.5f, 0, 0, vb, l, 0);
                c[n++] = road_v(&k, q, 0, 0, 1.5f, vb, l, 0);
                c[n++] = road_v(&k, q, -w - 0.5f, 0, 3, vb, l, 0);
                /* the sides of the planks, and below */
                c[n++] = road_v(&k, q, w + 0.5f, 0, vb, 0, 0.55f, 0);
                c[n++] = road_v(&k, q, w + 0.5f, -0.9f, vb, 0.13f, 0.40f, 0);
                c[n++] = road_v(&k, q, -w - 0.5f, 0, vb, 0, 0.75f, 0);
                c[n++] = road_v(&k, q, -w - 0.5f, -0.9f, vb, 0.13f, 0.55f, 0);
            } else {
                c[n++] = road_v(&k, q, w, 0, 0, v, l, 0);
                c[n++] = road_v(&k, q, 0, 0.05f, 0.5f, v, l, 0);
                c[n++] = road_v(&k, q, -w, 0, 1, v, l, 0);
                float vk = v * (ROAD_REP / 3.0f);
                vk -= floorf((float)a * 0);
                c[n++] = road_v(&k, q, w + 1.0f, 0.10f, 1, vk, l, 0);
                c[n++] = road_v(&k, q, w - 0.05f, 0.02f, 0, vk, l, 0);
                c[n++] = road_v(&k, q, -w + 0.05f, 0.02f, 0, vk, l, 0);
                c[n++] = road_v(&k, q, -w - 1.0f, 0.10f, 1, vk, l, 0);
                bool kb = (kt_trk.p[kt_seg_wrap(a + (i ? i - 1 : 0))].flags & TF_KERB) != 0;
                float e = kb ? 1.0f : 0.0f, eu = kb ? 0.08f : 0.0f;
                float gx = q->x / 7.0f, gy = q->y / 7.0f;
                c[n++] = road_v(&k, q, w + e, eu, gx - q->ty * w / 7, gy + q->tx * w / 7, l * 0.98f, 10);
                c[n++] = road_v(&k, q, w + 4.2f, -1.25f, gx - q->ty * (w + 4.2f) / 7, gy + q->tx * (w + 4.2f) / 7, l * 0.95f, 26);
                c[n++] = road_v(&k, q, -w - e, eu, gx + q->ty * w / 7, gy - q->tx * w / 7, l * 0.98f, 10);
                c[n++] = road_v(&k, q, -w - 4.2f, -1.25f, gx + q->ty * (w + 4.2f) / 7, gy - q->tx * (w + 4.2f) / 7, l * 0.95f, 26);
            }
            if (i) {
                const kt_tp_t *s = &kt_trk.p[kt_seg_wrap(a + i - 1)];
                was = s->flags;
                if (br) {
                    mk_q(&k, prev[1], c[1], c[0], prev[0], KX_WOOD);
                    mk_q(&k, prev[2], c[2], c[1], prev[1], KX_WOOD);
                    mk_q(&k, prev[3], c[3], c[4], prev[4], KX_WOOD);
                    mk_q(&k, prev[6], c[6], c[5], prev[5], KX_WOOD);
                    mk_q(&k, prev[4], c[4], c[6], prev[6], KX_WOOD);
                } else {
                    mk_q(&k, prev[1], c[1], c[0], prev[0], KX_ROAD);
                    mk_q(&k, prev[2], c[2], c[1], prev[1], KX_ROAD);
                    if ((was & TF_KERB) && lod < 2) {
                        mk_q(&k, prev[4], c[4], c[3], prev[3], KX_KERB);
                        mk_q(&k, prev[6], c[6], c[5], prev[5], KX_KERB);
                    }
                    mk_q(&k, prev[7], c[7], c[8], prev[8], KX_GROUND);
                    mk_q(&k, prev[10], c[10], c[9], prev[9], KX_GROUND);
                }
            }
            memcpy(prev, c, sizeof c);
            if (i == len) break;
        }
        if (!mk_end(&k, &p.lod[lod])) return false;
    }
    p.road = true;
    return piece_add(&p, KW_LODS);
}

/* a post or a beam: a box from a to b, w thick; its four long sides */
static void beam(mk_t *k, const float a[3], const float b[3], float w, float h, int tex, float dark)
{
    float d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
    float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    for (int i = 0; i < 3; i++) d[i] /= l;
    float s[3], u[3];
    if (d[2] > 0.8f || d[2] < -0.8f) {
        s[0] = 0;
        s[1] = 1;
        s[2] = 0;
    } else {
        float q = 1.0f / sqrtf(d[0] * d[0] + d[1] * d[1]);
        s[0] = -d[1] * q;
        s[1] = d[0] * q;
        s[2] = 0;
    }
    u[0] = d[1] * s[2] - d[2] * s[1];
    u[1] = d[2] * s[0] - d[0] * s[2];
    u[2] = d[0] * s[1] - d[1] * s[0];
    static const float C[4][2] = { { 1, 1 }, { -1, 1 }, { -1, -1 }, { 1, -1 } };
    for (int f = 0; f < 4; f++) {
        const float *p = C[f], *q = C[(f + 1) & 3];
        float n[3];
        for (int i = 0; i < 3; i++) n[i] = s[i] * (p[0] + q[0]) * 0.5f + u[i] * (p[1] + q[1]) * 0.5f;
        float li = light(n) * dark;
        int id[4];
        for (int e = 0; e < 4; e++) {
            const float *c = e == 0 || e == 3 ? p : q;
            const float *o = e < 2 ? a : b;
            float x[3];
            for (int i = 0; i < 3; i++) x[i] = o[i] + s[i] * c[0] * w * 0.5f + u[i] * c[1] * h * 0.5f;
            id[e] = mk_v(k, x[0], x[1], x[2], e < 2 ? 0 : l * 0.35f, 0.02f + (c == p ? 0 : 0.10f), li, 0);
        }
        mk_q(k, id[0], id[1], id[2], id[3], tex);
    }
}

/* whether a leg standing there would be in the way of the road below */
static bool road_below(float x, float y)
{
    for (int i = 0; i < kt_trk.n; i++) {
        const kt_tp_t *p = &kt_trk.p[i];
        float dx = x - p->x, dy = y - p->y, r = p->hw + 2.2f;
        if (!(p->flags & (TF_BRIDGE | TF_GAP)) && dx * dx + dy * dy < r * r) return true;
    }
    return false;
}

/* the rail, the posts and the legs of a bridge */
static bool rail_piece(int a, int len)
{
    kw_piece_t p;
    memset(&p, 0, sizeof p);
    for (int lod = 0; lod < 2; lod++) {
        mk_t k;
        mk_begin(&k);
        int st = lod ? len : 4;
        for (int side = -1; side <= 1; side += 2)
            for (int i = 0; i < len; i += st) {
                int e = i + st < len ? i + st : len;
                const kt_tp_t *q = &kt_trk.p[kt_seg_wrap(a + i)], *r = &kt_trk.p[kt_seg_wrap(a + e)];
                float la = (q->hw + 0.45f) * (float)side, lb = (r->hw + 0.45f) * (float)side;
                float A[3] = { q->x - q->ty * la, q->y + q->tx * la, q->z }, B[3] = { r->x - r->ty * lb, r->y + r->tx * lb, r->z };
                float A1[3] = { A[0], A[1], A[2] + 1.0f }, B1[3] = { B[0], B[1], B[2] + 1.0f };
                beam(&k, A1, B1, 0.18f, 0.22f, KX_WOOD, 1);
                if (lod == 0) {
                    float P0[3] = { A[0], A[1], A[2] - 0.3f }, P1[3] = { A[0], A[1], A[2] + 1.15f };
                    beam(&k, P0, P1, 0.26f, 0.26f, KX_WOOD, 0.9f);
                }
                if (i == 0) {
                    float g = kt_ground(A[0], A[1]);
                    float G0[3] = { A[0], A[1], g - 0.6f }, G1[3] = { A[0], A[1], A[2] - 0.2f };
                    if (G1[2] - g > 0.8f && !road_below(A[0], A[1])) beam(&k, G0, G1, 0.6f, 0.6f, KX_WOOD, 0.75f);
                }
            }
        if (!mk_end(&k, &p.lod[lod])) return false;
    }
    return piece_add(&p, 2);
}

/* a stretch of the tunnel: an arch of rock over the road */
static bool tunnel_piece(int a, int len, bool first, bool last)
{
    kw_piece_t p;
    memset(&p, 0, sizeof p);
    enum { ARC = 8 };
    mk_t k;
    mk_begin(&k);
    int in[2][ARC + 1], out[2][ARC + 1];
    for (int i = 0, r = 0;; i += 3, r ^= 1) {
        if (i > len) i = len;
        int id = kt_seg_wrap(a + i);
        const kt_tp_t *q = &kt_trk.p[id];
        float v = (float)(a + i) * kt_trk.step / 8.0f;
        v -= floorf((float)a * kt_trk.step / 8.0f);
        bool mouth = (first && i == 0) || (last && i == len);
        for (int j = 0; j <= ARC; j++) {
            float an = 3.1415927f * (float)j / ARC;
            float c = ktr_cos(an), s = ktr_sin(an);
            float no = kx_noise((float)id * 0.35f, (float)j * 0.9f, 0, 71) - 0.5f;
            float ri = q->hw + 1.6f + no * 0.7f;
            float lat = c * ri, up = -0.4f + s * (7.0f + no);
            float dim = mouth ? 0.55f : 0.20f + 0.10f * no;
            in[r][j] = road_v(&k, q, lat, up, (float)j * 0.34f, v, dim, 0);
            float n2 = kx_noise((float)id * 0.23f + 9, (float)j * 0.8f, 0, 72);
            float ro = q->hw + 5.0f + n2 * 4.0f, uo = -2.0f + s * (12.5f + n2 * 5.5f);
            float wn[3] = { -q->ty * c, q->tx * c, s * 0.9f + 0.1f };
            out[r][j] = road_v(&k, q, c * ro, uo, (float)j * 0.5f, v, light(wn) * (0.85f + 0.3f * n2), 0);
        }
        if (i)
            for (int j = 0; j < ARC; j++) {
                /* the inside is seen from below, the outside from above */
                mk_q(&k, in[r ^ 1][j], in[r ^ 1][j + 1], in[r][j + 1], in[r][j], KX_ROCK);
                mk_q(&k, out[r ^ 1][j + 1], out[r ^ 1][j], out[r][j], out[r][j + 1], KX_ROCK);
            }
        if (mouth) {
            /* the face round the mouth */
            for (int j = 0; j < ARC; j++) {
                if (i == 0) mk_q(&k, in[r][j], out[r][j], out[r][j + 1], in[r][j + 1], KX_ROCK);
                else mk_q(&k, in[r][j + 1], out[r][j + 1], out[r][j], in[r][j], KX_ROCK);
            }
        }
        if (i == len) break;
    }
    if (!mk_end(&k, &p.lod[0])) return false;
    return piece_add(&p, 1);
}

/* a box standing on the ground: five sides, the texture's size in metres */
static void block(mk_t *k, float x, float y, float z0, float z1, float hx, float hy, float yaw, float tap, int side, int top, float rep)
{
    float c = cosf(yaw), s = sinf(yaw);
    static const float Q[4][2] = { { 1, -1 }, { 1, 1 }, { -1, 1 }, { -1, -1 } };
    float px[4][2], qx[4][2];
    for (int i = 0; i < 4; i++) {
        float a = Q[i][0] * hx, b = Q[i][1] * hy;
        px[i][0] = x + a * c - b * s;
        px[i][1] = y + a * s + b * c;
        a *= tap;
        b *= tap;
        qx[i][0] = x + a * c - b * s;
        qx[i][1] = y + a * s + b * c;
    }
    for (int i = 0; i < 4; i++) {
        int j = (i + 1) & 3;
        float ex = px[j][0] - px[i][0], ey = px[j][1] - px[i][1], w = sqrtf(ex * ex + ey * ey);
        float n[3] = { ey / w, -ex / w, 0 };
        float l = light(n), u = w / rep, v = (z1 - z0) / rep;
        int a = mk_v(k, px[i][0], px[i][1], z0, 0, 0, l * 0.85f, 0), b = mk_v(k, px[j][0], px[j][1], z0, u, 0, l * 0.85f, 0);
        int d = mk_v(k, qx[j][0], qx[j][1], z1, u, v, l, 0), e = mk_v(k, qx[i][0], qx[i][1], z1, 0, v, l, 0);
        mk_q(k, a, b, d, e, side);
    }
    if (top >= 0) {
        float n[3] = { 0, 0, 1 }, l = light(n);
        int v[4];
        for (int i = 0; i < 4; i++) v[i] = mk_v(k, qx[i][0], qx[i][1], z1, Q[i][0] * hx / rep, Q[i][1] * hy / rep, l, 0);
        mk_q(k, v[0], v[1], v[2], v[3], top);
    }
}

static bool one_piece(void (*fn)(mk_t *k, const float *a), const float *a)
{
    kw_piece_t p;
    memset(&p, 0, sizeof p);
    mk_t k;
    mk_begin(&k);
    fn(&k, a);
    if (!mk_end(&k, &p.lod[0])) return false;
    return piece_add(&p, 1);
}

/* the gate of the start: two masts and a banner, chequers on the ground */
static void gate(mk_t *k, const float *arg)
{
    kt_on_t o;
    float x, y;
    kt_track_at(arg[0], 0, &o, &x, &y);
    float w = o.hw + 1.6f;
    for (int s = -1; s <= 1; s += 2) {
        float X = x - o.ty * w * (float)s, Y = y + o.tx * w * (float)s, g = kt_ground(X, Y);
        float a[3] = { X, Y, g - 0.5f }, b[3] = { X, Y, o.z + 7.6f };
        beam(k, a, b, 0.55f, 0.55f, KX_WOOD, 1);
        block(k, X, Y, g - 0.4f, o.z + 1.1f, 0.8f, 0.8f, atan2f(o.ty, o.tx), 0.86f, KX_WALL, KX_WALL, 3.0f);
    }
    /* the banner, both faces */
    for (int f = 0; f < 2; f++) {
        float q = f ? -1.0f : 1.0f;
        int v[8];
        for (int i = 0; i <= 3; i++) {
            float t = -1 + 2 * (float)i / 3, sag = 0.35f * (1 - t * t);
            float X = x - o.ty * w * t * q, Y = y + o.tx * w * t * q;
            v[i * 2] = mk_v(k, X, Y, o.z + 5.6f - sag, (float)i * 1.0f, 0, 0.92f, 0);
            v[i * 2 + 1] = mk_v(k, X, Y, o.z + 7.2f - sag, (float)i * 1.0f, 0.5f, 0.92f, 0);
        }
        for (int i = 0; i < 3; i++) mk_q(k, v[i * 2 + 2], v[i * 2], v[i * 2 + 1], v[i * 2 + 3], KX_CHECK);
    }
    /* on the ground, a hair over the road */
    int c[4];
    static const float D[4][2] = { { 0, 1 }, { 0, -1 }, { 1, -1 }, { 1, 1 } };
    for (int i = 0; i < 4; i++) {
        float L = D[i][1] * (o.hw - 0.3f), A = D[i][0] * 2.4f;
        c[i] = mk_v(k, x + o.tx * A - o.ty * L, y + o.ty * A + o.tx * L, o.z + 0.09f, D[i][1] * 2.5f, D[i][0] * 0.5f, 0.92f, 0);
    }
    mk_q(k, c[0], c[1], c[2], c[3], KX_CHECK);
}

/* the strips that push, laid over the road */
static void pad(mk_t *k, const float *arg)
{
    const kt_pad_t *p = &kt_pads[(int)arg[0]];
    int pv[2] = { 0, 0 };
    for (int i = 0; i <= 3; i++) {
        kt_on_t o;
        float x, y;
        float s = p->s + p->len * ((float)i / 3 - 0.5f);
        kt_track_at(s, p->lat + p->hw, &o, &x, &y);
        int a = mk_v(k, x, y, o.z + 0.085f, 0, (float)i, 1, 0);
        kt_track_at(s, p->lat - p->hw, &o, &x, &y);
        int b = mk_v(k, x, y, o.z + 0.085f, 1, (float)i, 1, 0);
        if (i) mk_q(k, pv[1], b, a, pv[0], KX_PAD);
        pv[0] = a;
        pv[1] = b;
    }
}

/* a board with arrows outside a bend: s, side, way (1 to the left) */
static void board(mk_t *k, const float *arg)
{
    kt_on_t o;
    float x, y;
    kt_track_at(arg[0], arg[1], &o, &x, &y);
    float g = kt_ground(x, y);
    if (g < o.z - 1.2f) g = o.z - 1.2f;
    /* it looks at who comes */
    float fx = -o.tx, fy = -o.ty, w = 3.0f;
    for (int i = -1; i <= 1; i += 2) {
        float X = x + fy * 2.2f * (float)i, Y = y - fx * 2.2f * (float)i;
        float a[3] = { X - fx * 0.12f, Y - fy * 0.12f, g - 0.6f }, b[3] = { X - fx * 0.12f, Y - fy * 0.12f, g + 2.9f };
        beam(k, a, b, 0.24f, 0.24f, KX_WOOD, 0.9f);
    }
    /* seen from the front, right is -fy.. */
    float n[3] = { fx, fy, 0 }, l = light(n) * 1.15f;
    float rx = -fy, ry = fx;                    /* to the right of who looks at it */
    float u0 = arg[2] > 0 ? 2.0f : 0.0f, u1 = arg[2] > 0 ? 0.0f : 2.0f;
    int a = mk_v(k, x - rx * w, y - ry * w, g + 1.2f, u0, 0, l, 0), b = mk_v(k, x + rx * w, y + ry * w, g + 1.2f, u1, 0, l, 0);
    int c = mk_v(k, x + rx * w, y + ry * w, g + 2.8f, u1, 1, l, 0), d = mk_v(k, x - rx * w, y - ry * w, g + 2.8f, u0, 1, l, 0);
    mk_q(k, a, b, c, d, KX_ARROW);
    int a2 = mk_v(k, x - rx * w, y - ry * w, g + 1.2f, 0, 0.3f, 0.35f, 0), b2 = mk_v(k, x + rx * w, y + ry * w, g + 1.2f, 1, 0.3f, 0.35f, 0);
    int c2 = mk_v(k, x + rx * w, y + ry * w, g + 2.8f, 1, 0.5f, 0.35f, 0), d2 = mk_v(k, x - rx * w, y - ry * w, g + 2.8f, 0, 0.5f, 0.35f, 0);
    mk_q(k, b2, a2, d2, c2, KX_WOOD);
}

/* a stall of the port: posts, a counter and a striped awning; x, y, yaw */
static void stall(mk_t *k, const float *a)
{
    float x = a[0], y = a[1], yaw = a[2], g = kt_ground(x, y), c = cosf(yaw), s = sinf(yaw);
    block(k, x, y, g - 0.4f, g + 1.1f, 1.1f, 2.4f, yaw, 1, KX_WOOD, KX_WOOD, 2.4f);
    static const float P[4][2] = { { 2.0f, -2.8f }, { 2.0f, 2.8f }, { -1.6f, 2.8f }, { -1.6f, -2.8f } };
    int v[4], w[4];
    for (int i = 0; i < 4; i++) {
        float X = x + P[i][0] * c - P[i][1] * s, Y = y + P[i][0] * s + P[i][1] * c, z = g + (i < 2 ? 2.7f : 3.7f);
        float p0[3] = { X, Y, g - 0.4f }, p1[3] = { X, Y, z };
        beam(k, p0, p1, 0.16f, 0.16f, KX_WOOD, 0.9f);
        float X2 = x + P[i][0] * 1.25f * c - P[i][1] * 1.12f * s, Y2 = y + P[i][0] * 1.25f * s + P[i][1] * 1.12f * c;
        float u = P[i][1] > 0 ? 1.5f : 0;
        v[i] = mk_v(k, X2, Y2, z, u, i < 2 ? 0 : 1, 0.95f, 0);
        w[i] = mk_v(k, X2, Y2, z - 0.02f, u, i < 2 ? 0 : 1, 0.45f, 0);
    }
    mk_q(k, v[0], v[1], v[2], v[3], KX_CLOTH);
    mk_q(k, w[3], w[2], w[1], w[0], KX_CLOTH);
}

/* the fort's tower on its hill: x, y, radius, height */
static void tower(mk_t *k, const float *a)
{
    enum { N = 10 };
    float g = kt_ground(a[0], a[1]) - 3;
    static const float R[5] = { 1.12f, 1.0f, 1.0f, 1.18f, 1.18f }, Z[5] = { 0, 0.35f, 0.80f, 0.86f, 1.0f };
    for (int r = 0; r < 4; r++)
        for (int i = 0; i < N; i++) {
            float a0 = 6.2831853f * (float)i / N, a1 = 6.2831853f * (float)(i + 1) / N;
            float n0[3] = { ktr_cos(a0), ktr_sin(a0), 0 }, n1[3] = { ktr_cos(a1), ktr_sin(a1), 0 };
            float u0 = (float)i * 0.6f, u1 = u0 + 0.6f, r0 = a[2] * R[r], r1 = a[2] * R[r + 1];
            float z0 = g + a[3] * Z[r], z1 = g + a[3] * Z[r + 1];
            int p = mk_v(k, a[0] + n0[0] * r0, a[1] + n0[1] * r0, z0, u0, z0 / 5, light(n0), 0), q = mk_v(k, a[0] + n1[0] * r0, a[1] + n1[1] * r0, z0, u1, z0 / 5, light(n1), 0);
            int s = mk_v(k, a[0] + n1[0] * r1, a[1] + n1[1] * r1, z1, u1, z1 / 5, light(n1), 0), t = mk_v(k, a[0] + n0[0] * r1, a[1] + n0[1] * r1, z1, u0, z1 / 5, light(n0), 0);
            mk_q(k, p, q, s, t, KX_WALL);
        }
    /* its roof: a cone */
    float z = g + a[3], up[3] = { 0, 0, 1 };
    int top = mk_v(k, a[0], a[1], z + a[2] * 1.1f, 0.5f, 1, light(up), 0);
    for (int i = 0; i < N; i++) {
        float a0 = 6.2831853f * (float)i / N, a1 = 6.2831853f * (float)(i + 1) / N;
        float n0[3] = { ktr_cos(a0) * 0.7f, ktr_sin(a0) * 0.7f, 0.7f };
        int p = mk_v(k, a[0] + ktr_cos(a0) * a[2] * 1.4f, a[1] + ktr_sin(a0) * a[2] * 1.4f, z - 0.2f, (float)i * 0.5f, 0, light(n0), 0);
        int q = mk_v(k, a[0] + ktr_cos(a1) * a[2] * 1.4f, a[1] + ktr_sin(a1) * a[2] * 1.4f, z - 0.2f, (float)i * 0.5f + 0.5f, 0, light(n0), 0);
        mk_t3(k, p, q, top, KX_CLOTH);
    }
}

/* a tower without its roof: a flower pot for giants; x, y, radius, height */
static void pot(mk_t *k, const float *a)
{
    enum { N = 12 };
    float g = kt_ground(a[0], a[1]) - 1;
    static const float R[5] = { 0.72f, 0.95f, 1.10f, 1.10f, 0.98f }, Z[5] = { 0, 0.80f, 0.80f, 1.0f, 1.0f };
    for (int r = 0; r < 4; r++)
        for (int i = 0; i < N; i++) {
            float a0 = 6.2831853f * (float)i / N, a1 = 6.2831853f * (float)(i + 1) / N;
            float up = r == 1 ? -0.8f : r == 3 ? 1.0f : 0, sd = r & 1 ? 0.2f : 1.0f;
            float n0[3] = { ktr_cos(a0) * sd, ktr_sin(a0) * sd, up }, n1[3] = { ktr_cos(a1) * sd, ktr_sin(a1) * sd, up };
            float r0 = a[2] * R[r], r1 = a[2] * R[r + 1], z0 = g + a[3] * Z[r], z1 = g + a[3] * Z[r + 1];
            float u0 = (float)i * 0.02f, u1 = u0 + 0.02f, v0 = 0.05f + 0.04f * Z[r], v1 = 0.05f + 0.04f * Z[r + 1];
            int p = mk_v(k, a[0] + ktr_cos(a0) * r0, a[1] + ktr_sin(a0) * r0, z0, u0, v0, light(n0), 0), q = mk_v(k, a[0] + ktr_cos(a1) * r0, a[1] + ktr_sin(a1) * r0, z0, u1, v0, light(n1), 0);
            int s = mk_v(k, a[0] + ktr_cos(a1) * r1, a[1] + ktr_sin(a1) * r1, z1, u1, v1, light(n1), 0), t = mk_v(k, a[0] + ktr_cos(a0) * r1, a[1] + ktr_sin(a0) * r1, z1, u0, v1, light(n0), 0);
            mk_q(k, p, q, s, t, KX_WALL);
        }
    /* the earth in it */
    float up[3] = { 0, 0, 1 }, z = g + a[3] * 0.93f;
    int c = mk_v(k, a[0], a[1], z + 0.4f, 0, 0, light(up) * 0.8f, 230), e[N];
    for (int i = 0; i < N; i++) e[i] = mk_v(k, a[0] + ktr_cos(6.2831853f * (float)i / N) * a[2], a[1] + ktr_sin(6.2831853f * (float)i / N) * a[2], z, ktr_cos((float)i), ktr_sin((float)i), light(up) * 0.6f, 230);
    for (int i = 0; i < N; i++) mk_t3(k, c, e[i], e[(i + 1) % N], KX_GROUND);
}

/* containers, one on another: x, y, yaw, how many */
static void boxes(mk_t *k, const float *a)
{
    float g = kt_ground(a[0], a[1]) - 0.5f;
    for (int i = 0; i < (int)a[3]; i++) {
        float off = i ? 0.7f * ktr_sin((float)i * 2.3f + a[0]) : 0;
        block(k, a[0] + off, a[1] - off, g + 3.0f * (float)i, g + 3.0f * (float)(i + 1), 4.2f, 1.7f, a[2] + 0.12f * off, 1, KX_WALL, KX_WALL, 8.0f);
    }
}

/* a crane: a mast of beams; x, y, the arm's way, height */
static void mast(mk_t *k, const float *a)
{
    float x = a[0], y = a[1], g = kt_ground(x, y) - 1, h = a[3];
    static const float Q[4][2] = { { 1, 1 }, { -1, 1 }, { -1, -1 }, { 1, -1 } };
    for (int i = 0; i < 4; i++) {
        float p[3] = { x + Q[i][0] * 1.1f, y + Q[i][1] * 1.1f, g }, q[3] = { p[0], p[1], g + h };
        beam(k, p, q, 0.35f, 0.35f, KX_WOOD, 1);
        int j = (i + 1) & 3;
        for (int e = 0; e < 3; e++) {
            float u[3] = { p[0], p[1], g + h * ((float)e + 0.1f) / 3 }, v[3] = { x + Q[j][0] * 1.1f, y + Q[j][1] * 1.1f, g + h * ((float)e + 0.95f) / 3 };
            beam(k, u, v, 0.18f, 0.18f, KX_WOOD, 0.8f);
        }
    }
}

/* its arm and what hangs from it */
static void arm(mk_t *k, const float *a)
{
    float x = a[0], y = a[1], g = kt_ground(x, y) - 1, h = a[3], c = cosf(a[2]), s = sinf(a[2]);
    float r0[3] = { x - c * 7, y - s * 7, g + h + 0.4f }, r1[3] = { x + c * 20, y + s * 20, g + h + 0.4f }, top[3] = { x, y, g + h + 4.5f }, foot[3] = { x, y, g + h };
    beam(k, r0, r1, 0.8f, 0.8f, KX_WOOD, 1);
    beam(k, foot, top, 0.5f, 0.5f, KX_WOOD, 1);
    beam(k, top, r1, 0.12f, 0.12f, KX_WOOD, 0.6f);
    beam(k, r0, top, 0.12f, 0.12f, KX_WOOD, 0.6f);
    block(k, x - c * 6, y - s * 6, g + h - 1.4f, g + h + 0.4f, 1.1f, 1.1f, a[2], 1, KX_WALL, KX_WALL, 6.0f);
    float w0[3] = { x + c * 17, y + s * 17, g + h - 7 }, w1[3] = { x + c * 17, y + s * 17, g + h };
    beam(k, w0, w1, 0.12f, 0.12f, KX_WOOD, 0.5f);
    block(k, w0[0], w0[1], w0[2] - 1.6f, w0[2], 1.6f, 0.9f, a[2] + 0.5f, 0.9f, KX_WALL, KX_WALL, 6.0f);
}

/* pickets of a fence as tall as a house; from x, y towards a way, how many.
 * It is seen from inside, to its left */
static void fence(mk_t *k, const float *a)
{
    float c = cosf(a[2]), s = sinf(a[2]), n[3] = { -s, c, 0 };
    int m = (int)a[3];
    for (int i = 0; i < m; i++) {
        float x = a[0] + c * 5.2f * (float)i, y = a[1] + s * 5.2f * (float)i, g = -2, w = 2.25f, h = 16 + 0.9f * ktr_sin((float)i * 1.9f + a[0]);
        float v0 = (float)((i * 3 + (int)a[0]) & 7) / 8 + 0.022f, v1 = v0 + 0.090f, l = (0.86f + 0.14f * ktr_sin((float)i * 2.7f)) * (light(n) + 0.10f);
        /* each a single plank standing up, with its top cut in a point */
        int q[5], z[5];
        for (int e = 0; e < 2; e++) {
            float in = e ? -0.5f : 0, *o = (float[2]){ x - n[0] * in * -1, y - n[1] * in * -1 };
            int *p = e ? z : q;
            float d = e ? 0.6f : 1.0f;
            p[0] = mk_v(k, o[0] + c * w, o[1] + s * w, g, 0, v0, l * d * 0.8f, 0);
            p[1] = mk_v(k, o[0] - c * w, o[1] - s * w, g, 0, v1, l * d * 0.8f, 0);
            p[2] = mk_v(k, o[0] - c * w, o[1] - s * w, h, 1.4f, v1, l * d, 0);
            p[3] = mk_v(k, o[0], o[1], h + 2.2f, 1.6f, (v0 + v1) / 2, l * d, 0);
            p[4] = mk_v(k, o[0] + c * w, o[1] + s * w, h, 1.4f, v0, l * d, 0);
        }
        mk_q(k, q[0], q[1], q[2], q[4], KX_WOOD);
        mk_t3(k, q[4], q[2], q[3], KX_WOOD);
        mk_q(k, q[0], q[4], z[4], z[0], KX_WOOD);
        mk_q(k, z[1], z[2], q[2], q[1], KX_WOOD);
    }
    for (int r = 0; r < 2; r++) {
        float z = r ? 13.0f : 5.0f, p[3] = { a[0] - s * 0.4f - c * 2.4f, a[1] + c * 0.4f - s * 2.4f, z }, q[3] = { p[0] + c * (5.2f * (float)m - 0.4f), p[1] + s * (5.2f * (float)m - 0.4f), z };
        beam(k, p, q, 0.6f, 1.3f, KX_WOOD, 0.8f);
    }
}

/* a dome of the base, white with a coloured door; x, y, radius */
static void dome(mk_t *k, const float *a)
{
    enum { N = 12, R = 4 };
    float g = kt_ground(a[0], a[1]) - 1.2f;
    for (int r = 0; r < R; r++)
        for (int i = 0; i < N; i++) {
            float e0 = 1.5707963f * (float)r / R, e1 = 1.5707963f * (float)(r + 1) / R;
            float a0 = 6.2831853f * (float)i / N, a1 = 6.2831853f * (float)(i + 1) / N;
            float c0 = ktr_cos(e0), s0 = ktr_sin(e0), c1 = r == R - 1 ? 0 : ktr_cos(e1), s1 = ktr_sin(e1);
            float n[4][3] = { { c0 * ktr_cos(a0), c0 * ktr_sin(a0), s0 }, { c0 * ktr_cos(a1), c0 * ktr_sin(a1), s0 }, { c1 * ktr_cos(a1), c1 * ktr_sin(a1), s1 }, { c1 * ktr_cos(a0), c1 * ktr_sin(a0), s1 } };
            int v[4];
            for (int j = 0; j < 4; j++) v[j] = mk_v(k, a[0] + n[j][0] * a[2], a[1] + n[j][1] * a[2], g + n[j][2] * a[2], (float)(i + (j == 1 || j == 2)) * 0.5f, (float)(r + (j > 1)) * 0.34f, light(n[j]), 0);
            if (r < R - 1) mk_q(k, v[0], v[1], v[2], v[3], KX_WALL);
            else mk_t3(k, v[0], v[1], v[2], KX_CLOTH);
        }
}

/* the jetty at the port and its shed */
static void jetty(mk_t *k, const float *a)
{
    for (int i = 0; i < 4; i++) {
        float y = a[1] - 7.0f * (float)i;
        block(k, a[0], y, 0.7f, 1.15f, 2.0f, 3.5f, 0, 1, KX_WOOD, KX_WOOD, 3.0f);
        for (int s = -1; s <= 1; s += 2) {
            float p0[3] = { a[0] + 2.1f * (float)s, y - 3, -4 }, p1[3] = { a[0] + 2.1f * (float)s, y - 3, 1.9f };
            beam(k, p0, p1, 0.4f, 0.4f, KX_WOOD, 0.85f);
        }
    }
}

/* --------------------------------------------------------------------------
 * The things that repeat
 * -------------------------------------------------------------------------- */
static uint32_t s_seed;
static float rnd(void)
{
    s_seed = s_seed * 1664525u + 1013904223u;
    return (float)(s_seed >> 16) * (1.0f / 65536.0f);
}

/* metres from the nearest edge of the road, any of it */
static float off_road(float x, float y)
{
    float b = 1e9f;
    for (int i = 0; i < kt_trk.n; i += 2) {
        const kt_tp_t *p = &kt_trk.p[i];
        float dx = x - p->x, dy = y - p->y, d = sqrtf(dx * dx + dy * dy) - p->hw;
        if (d < b) b = d;
    }
    return b;
}

static bool in_cut(float x, float y)
{
    return x < -62 && x > -168 && y < -30 && y > -148;
}

static void prop(int kind, float x, float y, float size, float solid)
{
    if (kw_nprop >= PROP_CAP) return;
    kw_prop_t *p = &kw_prop[kw_nprop++];
    p->kind = (uint8_t)kind;
    p->var = (uint8_t)(rnd() * 3);
    p->x = x;
    p->y = y;
    p->z = kt_ground(x, y);
    if (kind == KP_BOAT || kind == KP_BUOY || kind == KP_LILY) p->z = 0;
    if (kind == KP_SAUCER) p->z += 9;
    p->size = size;
    p->yaw = rnd() * 6.2831853f;
    p->solid = solid * size;
}

static bool clear_of(float x, float y, float d)
{
    for (int i = 0; i < kw_nprop; i++) {
        float dx = kw_prop[i].x - x, dy = kw_prop[i].y - y;
        if (dx * dx + dy * dy < d * d) return false;
    }
    return true;
}

static void scatter_bay(void)
{
    /* palms along the road, in groups */
    for (int k = 0; k < 900 && kw_nprop < 170; k++) {
        float s = rnd() * kt_trk.len, side = rnd() < 0.5f ? -1.0f : 1.0f;
        if (kx_noise(s * 0.03f, side * 4, 0, 91) < 0.42f) continue;
        kt_on_t o;
        float x, y;
        kt_track_at(s, 0, &o, &x, &y);
        if (o.flags & (TF_TUNNEL | TF_GAP)) continue;
        float lat = (o.hw + 4.5f + rnd() * rnd() * 26) * side;
        kt_track_at(s, lat, &o, &x, &y);
        float g = kt_ground(x, y), n[3];
        kt_ground_n(x, y, n);
        if (g < 0.7f || n[2] < 0.86f || off_road(x, y) < 3.6f || !clear_of(x, y, 5)) continue;
        if (in_cut(x, y) && rnd() < 0.7f) continue;
        prop(rnd() < 0.55f ? KP_PALM : KP_PALM2, x, y, 6.5f + rnd() * 4.0f, 0.055f);
    }
    /* bushes and rocks, everywhere */
    for (int k = 0; k < 2600 && kw_nprop < 330; k++) {
        float x = rnd() * 440 - 225, y = rnd() * 440 - 210;
        float g = kt_ground(x, y), of = off_road(x, y);
        if (g < -0.6f || of < 3.4f || of > 46 || !clear_of(x, y, 4)) continue;
        if (in_cut(x, y) && rnd() < 0.8f) continue;
        bool rock = g < 1.6f || rnd() < 0.34f;
        float z = rock ? 1.0f + rnd() * rnd() * 3.2f : 1.3f + rnd() * 1.3f;
        prop(rock ? KP_ROCK : KP_BUSH, x, y, z, rock ? 0.85f : 0);
    }
    /* the port: barrels and crates by the stalls */
    static const float B[][3] = { { -46, -145.0f, 0 }, { -44.8f, -145.6f, 0 }, { -45.4f, -144.0f, 1 }, { -8, -146, 1 }, { -6.4f, -145.2f, 1 },
                                  { 22, -146.4f, 0 }, { 23.3f, -146.8f, 0 }, { 40, -143.5f, 1 }, { -28, -168.5f, 0 }, { -26.6f, -169, 0 }, { 14, -169, 1 } };
    for (unsigned i = 0; i < sizeof B / sizeof B[0]; i++) prop(B[i][2] > 0 ? KP_CRATE : KP_BARREL, B[i][0], B[i][1], B[i][2] > 0 ? 1.3f : 1.25f, 0.5f);
    static const float S[][3] = { { 40, -205, 9 }, { -34, -198, 5 }, { 196, -96, 8 }, { 204, -20, 9 }, { -226, -60, 9 }, { 120, -190, 8 }, { -120, -196, 8 }, { 10, 232, 8 }, { 172, 190, 9 }, { 168, -52, 4.5f } };
    for (unsigned i = 0; i < sizeof S / sizeof S[0]; i++) prop(KP_BOAT, S[i][0], S[i][1], S[i][2], 0);
    for (int i = 0; i < 9; i++) {
        kt_on_t o;
        float x, y;
        kt_track_at(238 + (float)i * 11, i & 1 ? 17.0f : -17.0f, &o, &x, &y);
        if (kt_ground(x, y) < -1) prop(KP_BUOY, x, y, 1.1f, 0);
    }
}

/* what grows or stands beside the road: tries places along it, lat from
 * `off` metres past its edge and `wide` more, thicker near it */
static void along(int kind, int kind2, float share, int most, float off, float wide, float s0, float s1, float apart, float solid)
{
    for (int k = 0; k < most * 6 && most > 0; k++) {
        kt_on_t o;
        float x, y, n[3], side = rnd() < 0.5f ? -1.0f : 1.0f, s = rnd() * kt_trk.len;
        kt_track_at(s, 0, &o, &x, &y);
        if (o.flags & (TF_TUNNEL | TF_GAP | TF_RAMP)) continue;
        float q = rnd();
        kt_track_at(s, (o.hw + off + q * q * wide) * side, &o, &x, &y);
        kt_ground_n(x, y, n);
        if (kt_ground(x, y) < 0.7f || n[2] < 0.84f || off_road(x, y) < off - 0.4f || !clear_of(x, y, apart)) continue;
        float z = rnd();
        prop(rnd() < share ? kind2 : kind, x, y, s0 + z * z * (s1 - s0), solid);
        most--;
    }
}

/* and what is anywhere, within reach of the road's eye */
static void about(int kind, int kind2, float share, int most, float far, float s0, float s1, float apart, float solid)
{
    for (int k = 0; k < most * 7 && most > 0; k++) {
        float x = rnd() * 460 - 230, y = rnd() * 460 - 230, of = off_road(x, y);
        if (kt_ground(x, y) < 0.3f || of < 4.2f || of > far || !clear_of(x, y, apart)) continue;
        float z = rnd();
        prop(rnd() < share ? kind2 : kind, x, y, s0 + z * z * (s1 - s0), solid);
        most--;
    }
}

static void scatter_rust(void)
{
    along(KP_SPIRE, KP_SPIRE, 0, 46, 5.0f, 26, 4, 13, 9, 0.24f);
    along(KP_CRYSTAL, KP_CRYSTAL, 0, 40, 3.6f, 14, 1.4f, 3.6f, 6, 0.40f);
    about(KP_ROCK, KP_ROCK, 0, 120, 52, 0.9f, 4.2f, 5, 0.85f);
    about(KP_SPIRE, KP_SPIRE, 0, 34, 70, 6, 17, 12, 0.24f);
    static const float D[][3] = { { -158, -36, 9 }, { -146, 82, 7 }, { 128, -132, 9 }, { 40, 128, 8 } };
    for (unsigned i = 0; i < sizeof D / sizeof D[0]; i++) prop(KP_DISH, D[i][0], D[i][1], D[i][2], 0.16f);
    static const float U[][3] = { { -60, 90, 5 }, { 140, 100, 6 }, { 20, -110, 5 }, { -210, 60, 7 } };
    for (unsigned i = 0; i < sizeof U / sizeof U[0]; i++) prop(KP_SAUCER, U[i][0], U[i][1], U[i][2], 0);
}

static void scatter_scrap(void)
{
    along(KP_LAMP, KP_LAMP, 0, 34, 2.8f, 1.5f, 7, 8, 26, 0.05f);
    along(KP_TYRES, KP_BARREL, 0.4f, 74, 3.4f, 9, 1.3f, 2.4f, 4, 0.42f);
    along(KP_HEAP, KP_CRATE, 0.3f, 56, 5.0f, 20, 2.0f, 5.5f, 7, 0.62f);
    about(KP_HEAP, KP_TYRES, 0.3f, 96, 46, 1.8f, 6.5f, 6, 0.62f);
    about(KP_BUSH, KP_BUSH, 0, 50, 30, 1.0f, 2.0f, 5, 0);
}

static void scatter_garden(void)
{
    along(KP_MUSH, KP_MUSH, 0, 72, 3.8f, 16, 3.5f, 14, 5.5f, 0.12f);
    along(KP_FLOWER, KP_FLOWER, 0, 110, 3.2f, 12, 4.0f, 9.5f, 3.6f, 0.04f);
    along(KP_BLADES, KP_BLADES, 0, 130, 2.6f, 11, 2.6f, 7.0f, 2.8f, 0);
    about(KP_BLADES, KP_MUSH, 0.25f, 60, 50, 4, 9, 6, 0);
    about(KP_ROCK, KP_BUSH, 0.4f, 34, 46, 0.9f, 3.0f, 5, 0.85f);
    static const float L[][3] = { { -28, -44, 3 }, { -8, 12, 3.6f }, { 26, 16, 2.6f }, { 40, -34, 3.4f }, { 8, -40, 2.8f }, { 54, -10, 2.4f }, { -34, 2, 2.6f } };
    for (unsigned i = 0; i < sizeof L / sizeof L[0]; i++)
        if (kt_ground(L[i][0], L[i][1]) < -0.5f) prop(KP_LILY, L[i][0], L[i][1], L[i][2], 0);
}

static void scatter(void)
{
    s_seed = 20261222;
    switch (kt_world_id) {
    case KW_RUST: scatter_rust(); break;
    case KW_SCRAP: scatter_scrap(); break;
    case KW_GARDEN: scatter_garden(); break;
    default: scatter_bay(); break;
    }
}

/* --------------------------------------------------------------------------
 * What is seen from each stretch
 * -------------------------------------------------------------------------- */
typedef struct {
    uint8_t *seen;              /* kw_nstretch * (npiece + nprop) bits, in bytes */
    int n, row;
    kt_idbuf_t *buf;
    bool quit;
    kw_step_fn step;
    void *arg;
} seen_t;

static int lod_at(float d)
{
    if (!(ktr_mode & KTR_LOD)) return 0;
    return d < KW_LOD1 ? 0 : d < KW_LOD2 ? 1 : 2;
}

/* up to where a prop is drawn: until it is some six dots tall */
static float prop_far(const kw_prop_t *p)
{
    if (p->kind == KP_BOAT || p->kind == KP_SAUCER) return 1e9f;
    float d = p->size * 65;
    return d < 260 ? d : 260;
}

static void seen_all(seen_t *S)
{
    kt_idbuf_t *b = S->buf;
    for (int st = 0; st < kw_nstretch; st++) {
        if (!kt_rest()) {
            S->quit = true;
            return;
        }
        uint8_t *bit = S->seen + (size_t)st * (size_t)S->row;
        /* three places: the ends and the middle, at both sides and at
         * different heights: where the eye may be */
        static const float LAT[3] = { -0.8f, 0.8f, 0.0f }, UP[3] = { 2.0f, 3.0f, 5.6f };
        for (int k = 0; k < 3; k++) {
            const kt_tp_t *p = &kt_trk.p[kt_seg_wrap(st * KW_STRETCH + k * KW_STRETCH / 3)];
            kt_cam_t c = { .tanfov = 1.02f, .pitch = -0.10f };
            float lat = p->hw * LAT[k];
            c.x = p->x - p->ty * lat;
            c.y = p->y + p->tx * lat;
            c.z = p->z + UP[k];
            if (p->flags & TF_TUNNEL && c.z > p->z + 4) c.z = p->z + 4;
            for (int q = 0; q < 4; q++) {
                kt_view_t v;
                c.yaw = atan2f(p->ty, p->tx) + (float)q * 1.5707963f;
                ktr_id_view(&c, &v);
                ktr_id_clear(b);
                for (int i = 0; i < kw_npiece; i++) {
                    const kw_piece_t *w = &kw_piece[i];
                    if (!ktr_sees(&v, w->x, w->y, w->r)) continue;
                    float dx = w->x - c.x, dy = w->y - c.y;
                    /* the picture's own level: with one less, a mesa's side was fuller than
                     * it is drawn and hid what stood beside it */
                    int l = lod_at(sqrtf(dx * dx + dy * dy));
                    ktr_id_draw(b, &v, &w->lod[l], (uint16_t)(i + 1));
                }
                for (int i = 0; i < KT_IDW * KT_IDH; i++)
                    if (b->id[i]) bit[(b->id[i] - 1) >> 3] |= (uint8_t)(1u << ((b->id[i] - 1) & 7));
                for (int i = 0; i < kw_nprop; i++) {
                    const kw_prop_t *w = &kw_prop[i];
                    int id = kw_npiece + i;
                    if (bit[id >> 3] & (1u << (id & 7))) continue;
                    float r = w->size * kt_prop_reach(w->kind), dx = w->x - c.x, dy = w->y - c.y, far = prop_far(w) + 20;
                    if (dx * dx + dy * dy > far * far || !ktr_sees(&v, w->x, w->y, r)) continue;
                    if (ktr_id_box(b, &v, w->x, w->y, w->z, w->z + w->size, r)) bit[id >> 3] |= (uint8_t)(1u << (id & 7));
                }
            }
        }
        if (S->step) S->step(S->arg, 90 + st * 10 / kw_nstretch);
    }
}

static void where(int id, float *x, float *y, float *r)
{
    if (id < kw_npiece) {
        *x = kw_piece[id].x;
        *y = kw_piece[id].y;
        *r = kw_piece[id].r;
    } else {
        *x = kw_prop[id - kw_npiece].x;
        *y = kw_prop[id - kw_npiece].y;
        *r = 0;
    }
}

static void where(int id, float *x, float *y, float *r);

/* which world this is, for the answers kept (kt_seen.h) */
static void seen_id(kt_seen_id_t *o)
{
    memset(o, 0, sizeof *o);
    o->piece = kw_npiece;
    o->prop = kw_nprop;
    o->stretch = kw_nstretch;
    for (int i = 0; i < kw_npiece + kw_nprop; i++) {
        float x, y, r, z, k = (float)(1 + i % 5);
        where(i, &x, &y, &r);
        if (i < kw_npiece) {
            z = kw_piece[i].z;
            for (int l = 0; l < KW_LODS; l++) o->tris += kw_piece[i].lod[l].nt * (l + 1);
        } else {
            const kw_prop_t *p = &kw_prop[i - kw_npiece];
            z = p->z;
            r = p->size * kt_prop_reach(p->kind);
            o->tris += p->kind;
        }
        o->sum[0] += x * k;
        o->sum[1] += y * k;
        o->sum[2] += z * k;
        o->sum[3] += r * k;
    }
}

/* the answers kept, if they are this world's: false, they are not */
static bool seen_kept(seen_t *S)
{
    if (kt_world_id < 0 || kt_world_id >= 4 || !(ktr_mode & KTR_LOD)) return false;
    const kt_seen_t *k = &kt_seen[kt_world_id];
    kt_seen_id_t id;
    seen_id(&id);
    if (!k->run || id.piece != k->want.piece || id.prop != k->want.prop || id.stretch != k->want.stretch || id.tris != k->want.tris) return false;
    for (int i = 0; i < 4; i++)
        if (fabsf(id.sum[i] - k->want.sum[i]) > 0.5f) return false;
    const uint8_t *p = k->run, *end = p + k->bytes;
    for (int i = 0; i < S->n; i++) {
        if (p >= end) return false;
        int runs = *p++, st = 0;
        if (end - p < runs) return false;
        for (int j = 0; j <= runs; j++) {
            int to = j < runs ? st + *p++ : kw_nstretch;
            if (to > kw_nstretch) return false;
            for (; st < to; st++)
                if (j & 1) S->seen[(size_t)st * (size_t)S->row + (size_t)(i >> 3)] |= (uint8_t)(1u << (i & 7));
        }
    }
    return p == end;
}

static bool make_seen(kw_step_fn step, void *arg)
{
    seen_t S = { .n = kw_npiece + kw_nprop, .step = step, .arg = arg };
    kw_nstretch = (kt_trk.n + KW_STRETCH - 1) / KW_STRETCH;
    S.row = (S.n + 7) / 8;
    S.seen = kt_calloc((size_t)S.row * (size_t)kw_nstretch);
    s_first = kt_malloc(sizeof(int32_t) * (size_t)(kw_nstretch + 1));
    s_list = kt_malloc(sizeof(uint16_t) * 90000);
    float *key = kt_malloc(sizeof(float) * (size_t)S.n);
    bool ok = S.seen && s_first && s_list && key;
    kw_info.kept = ok && seen_kept(&S);
    if (ok && !kw_info.kept) {
        memset(S.seen, 0, (size_t)S.row * (size_t)kw_nstretch);
        S.buf = kt_malloc(sizeof(kt_idbuf_t));
        ok = S.buf != NULL;
        if (ok) seen_all(&S);
        ok = ok && !S.quit;
    }
#ifdef KT_SEEN_OUT
    if (ok) KT_SEEN_OUT(&S);
#endif
    if (ok) {
        int n = 0;
        kw_info.list_max = 0;
        for (int st = 0; st < kw_nstretch && ok; st++) {
            s_first[st] = n;
            const kt_tp_t *p = &kt_trk.p[kt_seg_wrap(st * KW_STRETCH + KW_STRETCH / 2)];
            /* what the neighbours see too: the eye is between them */
            for (int i = 0; i < S.n; i++) {
                bool in = false;
                for (int k = -1; k <= 1 && !in; k++) {
                    int o = (st + k + kw_nstretch) % kw_nstretch;
                    in = (S.seen[(size_t)o * (size_t)S.row + (size_t)(i >> 3)] >> (i & 7)) & 1;
                }
                if (!in) continue;
                if (n >= 90000) {
                    ok = false;
                    break;
                }
                float x, y, r;
                where(i, &x, &y, &r);
                float dx = x - p->x, dy = y - p->y;
                key[i] = sqrtf(dx * dx + dy * dy) - r;
                /* and the road before the ground it lies on, which it covers */
                if (i < kw_npiece && kw_piece[i].road) key[i] -= 20;
                /* nearest first, by insertion: this runs once */
                int j = n++;
                while (j > s_first[st] && key[s_list[j - 1]] > key[i]) {
                    s_list[j] = s_list[j - 1];
                    j--;
                }
                s_list[j] = (uint16_t)i;
            }
            if (n - s_first[st] > kw_info.list_max) kw_info.list_max = n - s_first[st];
        }
        s_first[kw_nstretch] = n;
        kw_info.list_mean = n / kw_nstretch;
        /* what is left over goes back */
        uint16_t *fit = kt_malloc(sizeof(uint16_t) * (size_t)(n + 1));
        if (fit) {
            memcpy(fit, s_list, sizeof(uint16_t) * (size_t)n);
            kt_free(s_list);
            s_list = fit;
        }
    }
    kt_free(key);
    kt_free(S.seen);
    kt_free(S.buf);
    return ok;
}

/* --------------------------------------------------------------------------
 * A view's list
 * -------------------------------------------------------------------------- */
static void push(kt_scene_t *s, int id)
{
    if (s->nitem >= KT_ITEMS) return;
    const kt_view_t *v = &s->v;
    if (id < kw_npiece) {
        const kw_piece_t *p = &kw_piece[id];
        if (!ktr_sees(v, p->x, p->y, p->r)) return;
        float dx = p->x - v->cx, dy = p->y - v->cy, d = sqrtf(dx * dx + dy * dy);
        kt_item_t *it = &s->item[s->nitem++];
        it->w = &p->lod[lod_at(d * 400.0f / v->f)];         /* metres at the whole screen's lens */
        it->m = NULL;
        return;
    }
    const kw_prop_t *p = &kw_prop[id - kw_npiece];
    float r = p->size * kt_prop_reach(p->kind);
    if (!ktr_sees(v, p->x, p->y, r)) return;
    float dx = p->x - v->cx, dy = p->y - v->cy, d = sqrtf(dx * dx + dy * dy);
    if (d > prop_far(p)) return;
    kt_item_t *it = &s->item[s->nitem++];
    float c = ktr_cos(p->yaw) * p->size, n = ktr_sin(p->yaw) * p->size, z = p->z;
    float tx = 0, ty = 0;
    if (kw_floats(p->kind)) {
        z += 0.12f * ktr_sin(ktr_time * 1.3f + p->yaw * 3);
        tx = 0.05f * ktr_sin(ktr_time * 0.9f + p->yaw);
        ty = 0.07f * ktr_sin(ktr_time * 1.1f + p->yaw * 2);
    } else if (p->kind == KP_PALM || p->kind == KP_PALM2 || p->kind == KP_FLOWER || p->kind == KP_BLADES) {
        tx = 0.022f * ktr_sin(ktr_time * 1.1f + p->x * 0.1f);
    }
    it->w = NULL;
    it->m = kt_prop_mesh(p->kind, p->var, (ktr_mode & KTR_LOD) && d > 0.12f * v->f);
    it->o[0] = p->x;
    it->o[1] = p->y;
    it->o[2] = z;
    it->ax[0] = c;
    it->ax[1] = n;
    it->ax[2] = -tx * c - ty * n;
    it->ay[0] = -n;
    it->ay[1] = c;
    it->ay[2] = tx * n - ty * c;
    it->az[0] = tx * p->size;
    it->az[1] = ty * p->size;
    it->az[2] = p->size;
    it->dim = 1;
}

void kt_world_view(kt_scene_t *s, int seg, bool on_road)
{
    int st = seg / KW_STRETCH;
    if (st >= kw_nstretch) st = kw_nstretch - 1;
    if ((ktr_mode & KTR_PVS) && on_road) {
        int a = s_first[st], b = s_first[st + 1];
        if (ktr_mode & KTR_NEAR) {
            for (int i = a; i < b; i++) push(s, s_list[i]);
        } else {
            for (int i = b - 1; i >= a; i--) push(s, s_list[i]);
        }
        return;
    }
    int n = kw_npiece + kw_nprop;
    if (on_road) {
        /* the proof of the list: what is in it, in its order, and then all
         * the rest, which adds a pixel only where the list was wrong */
        uint8_t in[(PIECE_CAP + PROP_CAP + 7) / 8];
        memset(in, 0, sizeof in);
        for (int i = s_first[st]; i < s_first[st + 1]; i++) {
            in[s_list[i] >> 3] |= (uint8_t)(1u << (s_list[i] & 7));
            push(s, s_list[i]);
        }
        for (int i = 0; i < n; i++)
            if (!((in[i >> 3] >> (i & 7)) & 1)) push(s, i);
        return;
    }
    /* off the road: everything, near the first: by rings, which is enough */
    if (!(ktr_mode & KTR_NEAR)) {
        for (int i = n - 1; i >= 0; i--) push(s, i);
        return;
    }
    for (int ring = 0; ring < 5; ring++) {
        static const float R[6] = { -1, 30, 60, 110, 180, 1e9f };
        for (int i = 0; i < n; i++) {
            float x, y, r;
            where(i, &x, &y, &r);
            float dx = x - s->v.cx, dy = y - s->v.cy, d = sqrtf(dx * dx + dy * dy) - r;
            if (d < 0) d = 0;
            if (d > R[ring] && d <= R[ring + 1]) push(s, i);
        }
    }
}

/* --------------------------------------------------------------------------
 * All of it
 * -------------------------------------------------------------------------- */
/* the road in pieces of up to 12 points; one never holds two kinds */
static bool make_road(void)
{
    int n = kt_trk.n;
    for (int a = 0; a < n;) {
        uint8_t f = kt_trk.p[a].flags & (TF_BRIDGE | TF_GAP | TF_TUNNEL);
        int len = 1;
        while (len < 12 && a + len < n && (kt_trk.p[a + len].flags & (TF_BRIDGE | TF_GAP | TF_TUNNEL)) == f) len++;
        if (!(f & TF_GAP)) {
            if (!road_piece(a, len)) return false;
            if ((f & TF_BRIDGE) && !(kt_trk.p[a].flags & TF_RAMP) && !rail_piece(a, len)) return false;
        }
        if (f & TF_TUNNEL) {
            bool first = !(kt_trk.p[kt_seg_wrap(a - 1)].flags & TF_TUNNEL), last = !(kt_trk.p[kt_seg_wrap(a + len)].flags & TF_TUNNEL);
            if (!tunnel_piece(a, len, first, last)) return false;
        }
        a += len;
    }
    return true;
}

bool kt_world_init(kt_split_fn split, kw_step_fn step, void *arg)
{
    memset(&kw_info, 0, sizeof kw_info);
    kw_npiece = kw_nprop = 0;
    memcpy(s_sun, kt_th->sun, sizeof s_sun);
    float l = sqrtf(s_sun[0] * s_sun[0] + s_sun[1] * s_sun[1] + s_sun[2] * s_sun[2]);
    for (int i = 0; i < 3; i++) s_sun[i] /= l;
    ktr_sun(s_sun);
    s_h = kt_malloc(sizeof(float) * NV * NV);
    s_near = kt_malloc(NV * NV);
    kw_piece = kt_malloc(sizeof(kw_piece_t) * PIECE_CAP);
    kw_prop = kt_malloc(sizeof(kw_prop_t) * PROP_CAP);
    kw_nblock = 0;
    bool ok = s_h && s_near && kw_piece && kw_prop && kt_props_init();
    volatile bool quit = false;
    *kt_next = 0;
    if (ok && (!split || !split(shape_part, (void *)&quit))) shape_part((void *)&quit, 0);
    ok = ok && !quit;
    if (ok && step) step(arg, 75);
    for (int j = 0; ok && j < KW_CELLS / KW_CHUNK; j++)
        for (int i = 0; ok && i < KW_CELLS / KW_CHUNK; i++) ok = ground_piece(i, j);
    if (ok && step) step(arg, 85);
    ok = ok && make_road();
    float a[4] = { KW_GATE, 0, 0, 0 };
    ok = ok && one_piece(gate, a);
    for (int i = 0; ok && i < kt_npads; i++) {
        a[0] = (float)i;
        ok = one_piece(pad, a);
    }
    /* the boards: outside the bends that need them */
    for (int i = 4; ok && i < kt_trk.n; i++) {
        const kt_tp_t *p = &kt_trk.p[i];
        static float last = -99;
        if (i == 4) last = -99;
        float s = (float)i * kt_trk.step;
        if (s - last < 22 || !(p->flags & TF_KERB) || (p->flags & (TF_BRIDGE | TF_TUNNEL)) || fabsf(p->curve) < 0.013f) continue;
        last = s;
        a[0] = s;
        a[1] = p->curve > 0 ? -(p->hw + 5.0f) : p->hw + 5.0f;
        a[2] = p->curve;
        ok = one_piece(board, a);
    }
    static const struct {
        uint8_t world;
        void (*fn)(mk_t *k, const float *a);
        float a[4];
    } SET[] = {
        { KW_BAY, stall, { -52, -142, -1.57f } }, { KW_BAY, stall, { -36, -141.5f, -1.6f } }, { KW_BAY, stall, { -14, -142, -1.5f } },
        { KW_BAY, stall, { 6, -142.5f, -1.57f } }, { KW_BAY, stall, { 30, -141, -1.5f } }, { KW_BAY, stall, { -40, -171.5f, 1.57f } },
        { KW_BAY, tower, { 30, -80, 5.5f, 17 } }, { KW_BAY, tower, { 52, -92, 4.0f, 11 } }, { KW_BAY, tower, { 14, -96, 4.0f, 11 } }, { KW_BAY, tower, { 128, 60, 3.6f, 13 } },
        { KW_BAY, jetty, { -10, -178 } }, { KW_BAY, jetty, { 60, -176 } },
        /* the explorers' base, by the start */
        { KW_RUST, dome, { -158, -62, 8 } }, { KW_RUST, dome, { -154, -44, 5.5f } }, { KW_RUST, dome, { -206, -50, 6.5f } }, { KW_RUST, dome, { -208, 2, 5 } },
        { KW_RUST, stall, { -167, -20, 3.14f } }, { KW_RUST, stall, { -166, -8, 3.2f } }, { KW_RUST, stall, { -201, -26, 0.05f } },
        { KW_RUST, dome, { 140, -128, 6 } }, { KW_RUST, tower, { 128, 74, 3.2f, 16 } }, { KW_RUST, tower, { -46, 20, 3.0f, 15 } },
        /* walls of containers and the cranes over the heaps */
        { KW_SCRAP, boxes, { -60, 190, 0.05f, 2 } }, { KW_SCRAP, boxes, { -46, 191, 0, 3 } }, { KW_SCRAP, boxes, { -30, 192, 0.02f, 1 } }, { KW_SCRAP, boxes, { 20, 190, -0.04f, 2 } },
        { KW_SCRAP, boxes, { 36, 189, -0.06f, 2 } }, { KW_SCRAP, boxes, { 10, 157, 0.02f, 2 } }, { KW_SCRAP, boxes, { -30, 158, 0, 1 } }, { KW_SCRAP, boxes, { 188, 130, 1.1f, 3 } },
        { KW_SCRAP, boxes, { 122, -62, -0.3f, 2 } }, { KW_SCRAP, boxes, { 184, -120, 1.7f, 2 } }, { KW_SCRAP, boxes, { -72, 28, 1.6f, 2 } }, { KW_SCRAP, boxes, { -206, -110, 1.6f, 3 } },
        { KW_SCRAP, boxes, { -126, 48, 1.1f, 1 } }, { KW_SCRAP, boxes, { -206, 90, 1.7f, 2 } }, { KW_SCRAP, boxes, { 20, 6, 0.5f, 2 } },
        { KW_SCRAP, mast, { 40, 130, -0.8f, 26 } }, { KW_SCRAP, arm, { 40, 130, -0.8f, 26 } }, { KW_SCRAP, mast, { 96, -90, 2.6f, 28 } }, { KW_SCRAP, arm, { 96, -90, 2.6f, 28 } }, { KW_SCRAP, mast, { -120, 88, -0.9f, 24 } }, { KW_SCRAP, arm, { -120, 88, -0.9f, 24 } }, { KW_SCRAP, mast, { -66, -66, 2.4f, 22 } }, { KW_SCRAP, arm, { -66, -66, 2.4f, 22 } },
        /* pots, and the fence of the house's yard */
        { KW_GARDEN, pot, { -26, -146, 7, 11 } }, { KW_GARDEN, pot, { 30, -150, 5, 8 } }, { KW_GARDEN, pot, { -116, 20, 8, 12 } }, { KW_GARDEN, pot, { 130, 60, 7, 11 } },
        { KW_GARDEN, pot, { 60, 150, 6, 9 } }, { KW_GARDEN, pot, { -110, 160, 7, 10 } }, { KW_GARDEN, pot, { 100, -20, 6, 9 } },
        { KW_GARDEN, fence, { -60, -212, 0, 7 } }, { KW_GARDEN, fence, { -23.6f, -212, 0, 7 } }, { KW_GARDEN, fence, { 12.8f, -212, 0, 7 } }, { KW_GARDEN, fence, { 49.2f, -212, 0, 7 } },
        { KW_GARDEN, fence, { 212, -100, 1.571f, 7 } }, { KW_GARDEN, fence, { 212, -63.6f, 1.571f, 7 } }, { KW_GARDEN, fence, { 212, -27.2f, 1.571f, 7 } }, { KW_GARDEN, fence, { 212, 9.2f, 1.571f, 7 } }, { KW_GARDEN, fence, { 212, 45.6f, 1.571f, 7 } },
        { KW_GARDEN, fence, { 60, 214, 3.1416f, 7 } }, { KW_GARDEN, fence, { 23.6f, 214, 3.1416f, 7 } }, { KW_GARDEN, fence, { -12.8f, 214, 3.1416f, 7 } }, { KW_GARDEN, fence, { -49.2f, 214, 3.1416f, 7 } },
    };
    for (unsigned i = 0; ok && i < sizeof SET / sizeof SET[0]; i++)
        if (SET[i].world == kt_world_id) {
            ok = one_piece(SET[i].fn, SET[i].a);
            const float *q = SET[i].a;
            float g = kt_ground(q[0], q[1]), c = cosf(q[2]), n = sinf(q[2]);
            if (SET[i].fn == tower || SET[i].fn == pot) solid_at(q[0], q[1], q[2], g + q[3]);
            else if (SET[i].fn == dome) solid_at(q[0], q[1], q[2] * 0.96f, g + q[2] * 0.8f);
            else if (SET[i].fn == mast) solid_at(q[0], q[1], 1.7f, 99);
            else if (SET[i].fn == stall) solid_at(q[0], q[1], 1.5f, g + 3);
            else if (SET[i].fn == boxes)
                for (int k = -1; k <= 1; k++) solid_at(q[0] + c * 2.6f * (float)k, q[1] + n * 2.6f * (float)k, 1.75f, g + 3 * q[3]);
            else if (SET[i].fn == fence)
                for (int k = 0; k < (int)q[3]; k++) solid_at(q[0] + c * 5.2f * (float)k, q[1] + n * 5.2f * (float)k, 2.5f, 20);
        }
    if (ok) scatter();
    if (ok && step) step(arg, 90);
    ok = ok && make_seen(step, arg);
    kw_info.pieces = kw_npiece;
    kw_info.props = kw_nprop;
    kw_info.stretches = kw_nstretch;
    for (int i = 0; i < kw_npiece; i++) kw_info.tris += kw_piece[i].lod[0].nt;
    if (!ok) kt_world_free();
    return ok;
}

void kt_world_free(void)
{
    kt_props_free();
    while (s_pool) {
        pool_t *n = s_pool->next;
        kt_free(s_pool);
        s_pool = n;
    }
    kt_free(s_h);
    kt_free(s_near);
    kt_free(kw_piece);
    kt_free(kw_prop);
    kt_free(s_list);
    kt_free(s_first);
    s_h = NULL;
    s_near = NULL;
    kw_piece = NULL;
    kw_prop = NULL;
    s_list = NULL;
    s_first = NULL;
    kw_npiece = kw_nprop = kw_nstretch = 0;
}
