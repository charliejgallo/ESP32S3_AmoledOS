/*
 * MILA KART - building meshes by code (see kt_mesh.h)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
#include "kt_mesh.h"
#include "kt_mem.h"
#include "kt_tex.h"

#include <math.h>
#include <string.h>

/* a shape too big, or a frame left open: only a mistake in the code does it */
#ifdef KT_HOST
#include <stdio.h>
#define KB_SAY(...) fprintf(stderr, __VA_ARGS__)
#else
#define KB_SAY(...) ((void)0)
#endif

/* how many sides a round thing has: about half when it is coarse */
static int sides(const kb_t *b, int n, int least)
{
    if (n > 31) n = 31;
    if (!b->coarse) return n;
    int m = (n * 5 + 4) / 9;
    return m < least ? (n < least ? n : least) : m;
}

void kb_begin(kb_t *b)
{
    b->nv = b->nt = b->deep = 0;
    b->bad = false;
    memset(&b->f[0], 0, sizeof b->f[0]);
    b->f[0].x[0] = b->f[0].y[1] = b->f[0].z[2] = 1;
}

bool kb_end(kb_t *b, kt_mesh_t *o)
{
    memset(o, 0, sizeof *o);
    if (b->bad || b->deep) {
        KB_SAY("kb: bad %d, deep %d, %d corners, %d triangles\n", b->bad, b->deep, b->nv, b->nt);
        return false;
    }
    o->v = kt_malloc(sizeof(kt_mvtx_t) * (size_t)b->nv);
    o->t = kt_malloc(sizeof(kt_mtri_t) * (size_t)b->nt);
    if (!o->v || !o->t) {
        kb_mesh_free(o);
        return false;
    }
    memcpy(o->v, b->v, sizeof(kt_mvtx_t) * (size_t)b->nv);
    memcpy(o->t, b->t, sizeof(kt_mtri_t) * (size_t)b->nt);
    o->nv = b->nv;
    o->nt = b->nt;
    for (int i = 0; i < b->nv; i++) {
        const kt_mvtx_t *v = &b->v[i];
        float r = sqrtf(v->x * v->x + v->y * v->y + v->z * v->z);
        if (r > o->r) o->r = r;
    }
    return true;
}

void kb_mesh_free(kt_mesh_t *m)
{
    kt_free(m->v);
    kt_free(m->t);
    memset(m, 0, sizeof *m);
}

void kb_push(kb_t *b, float x, float y, float z)
{
    if (b->deep + 1 >= KB_DEEP) {
        b->bad = true;
        return;
    }
    kb_frame_t *f = &b->f[b->deep], *g = &b->f[++b->deep];
    *g = *f;
    for (int i = 0; i < 3; i++) g->o[i] += f->x[i] * x + f->y[i] * y + f->z[i] * z;
}

void kb_turn(kb_t *b, char axis, float deg)
{
    kb_frame_t *f = &b->f[b->deep];
    float a = deg * (3.1415927f / 180), c = cosf(a), s = sinf(a);
    float *p = axis == 'x' ? f->y : axis == 'y' ? f->z : f->x, *q = axis == 'x' ? f->z : axis == 'y' ? f->x : f->y;
    for (int i = 0; i < 3; i++) {
        float u = p[i], v = q[i];
        p[i] = u * c + v * s;
        q[i] = v * c - u * s;
    }
}

void kb_scale(kb_t *b, float sx, float sy, float sz)
{
    kb_frame_t *f = &b->f[b->deep];
    for (int i = 0; i < 3; i++) {
        f->x[i] *= sx;
        f->y[i] *= sy;
        f->z[i] *= sz;
    }
}

void kb_pop(kb_t *b)
{
    if (b->deep > 0) b->deep--;
}

static int vert(kb_t *b, float x, float y, float z, float nx, float ny, float nz)
{
    if (b->nv >= KB_V) {
        b->bad = true;
        return 0;
    }
    const kb_frame_t *f = &b->f[b->deep];
    kt_mvtx_t *v = &b->v[b->nv];
    v->x = f->o[0] + f->x[0] * x + f->y[0] * y + f->z[0] * z;
    v->y = f->o[1] + f->x[1] * x + f->y[1] * y + f->z[1] * z;
    v->z = f->o[2] + f->x[2] * x + f->y[2] * y + f->z[2] * z;
    /* a normal goes by the inverse of the scale: each axis over its length squared */
    float n[3] = { 0, 0, 0 };
    const float *ax[3] = { f->x, f->y, f->z }, k[3] = { nx, ny, nz };
    for (int j = 0; j < 3; j++) {
        float l2 = ax[j][0] * ax[j][0] + ax[j][1] * ax[j][1] + ax[j][2] * ax[j][2];
        for (int i = 0; i < 3; i++) n[i] += ax[j][i] * k[j] / (l2 + 1e-9f);
    }
    float l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    l = l > 1e-9f ? 126.0f / l : 0;
    v->nx = (int8_t)(n[0] * l);
    v->ny = (int8_t)(n[1] * l);
    v->nz = (int8_t)(n[2] * l);
    v->pad = 0;
    return b->nv++;
}

static void tri(kb_t *b, int p, int q, int r, int mat, bool ds)
{
    if (b->nt >= KB_T) {
        b->bad = true;
        return;
    }
    if (p == q || q == r || p == r) return;
    kt_mtri_t *t = &b->t[b->nt++];
    /* a mirrored frame turns the hand round */
    const kb_frame_t *f = &b->f[b->deep];
    float det = f->x[0] * (f->y[1] * f->z[2] - f->y[2] * f->z[1]) - f->x[1] * (f->y[0] * f->z[2] - f->y[2] * f->z[0]) +
                f->x[2] * (f->y[0] * f->z[1] - f->y[1] * f->z[0]);
    t->a = (uint16_t)p;
    t->b = (uint16_t)(det < 0 ? r : q);
    t->c = (uint16_t)(det < 0 ? q : r);
    t->mat = (uint8_t)mat;
    t->flags = ds ? KT_M_DS : 0;
}

void kb_quad(kb_t *b, const float p[3], const float q[3], const float r[3], const float s[3], bool ds, int mat)
{
    float u[3], w[3];
    for (int i = 0; i < 3; i++) {
        u[i] = r[i] - p[i];
        w[i] = s[i] - q[i];
    }
    float n[3] = { u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0] };
    int a = vert(b, p[0], p[1], p[2], n[0], n[1], n[2]), c = vert(b, q[0], q[1], q[2], n[0], n[1], n[2]);
    int d = vert(b, r[0], r[1], r[2], n[0], n[1], n[2]), e = vert(b, s[0], s[1], s[2], n[0], n[1], n[2]);
    tri(b, a, c, d, mat, ds);
    tri(b, a, d, e, mat, ds);
}

void kb_tri(kb_t *b, const float p[3], const float q[3], const float r[3], bool ds, int mat)
{
    float u[3], w[3];
    for (int i = 0; i < 3; i++) {
        u[i] = q[i] - p[i];
        w[i] = r[i] - p[i];
    }
    float n[3] = { u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0] };
    int a = vert(b, p[0], p[1], p[2], n[0], n[1], n[2]), c = vert(b, q[0], q[1], q[2], n[0], n[1], n[2]);
    int d = vert(b, r[0], r[1], r[2], n[0], n[1], n[2]);
    tri(b, a, c, d, mat, ds);
}

void kb_wedge(kb_t *b, float x, float y, float z, float hx, float hy, float hz, float tx, float ty, float dx, int mat)
{
    float c[8][3];
    static const float S[4][2] = { { 1, -1 }, { 1, 1 }, { -1, 1 }, { -1, -1 } };
    for (int i = 0; i < 4; i++) {
        c[i][0] = x + S[i][0] * hx;
        c[i][1] = y + S[i][1] * hy;
        c[i][2] = z - hz;
        c[i + 4][0] = x + S[i][0] * hx * tx + dx;
        c[i + 4][1] = y + S[i][1] * hy * ty;
        c[i + 4][2] = z + hz;
    }
    for (int i = 0; i < 4; i++) {
        int j = (i + 1) & 3;
        kb_quad(b, c[i], c[j], c[j + 4], c[i + 4], false, mat);
    }
    kb_quad(b, c[4], c[5], c[6], c[7], false, mat);
    kb_quad(b, c[3], c[2], c[1], c[0], false, mat);
}

void kb_box(kb_t *b, float x, float y, float z, float hx, float hy, float hz, float cut, int mat)
{
    if (cut <= 0 || b->coarse) {
        kb_wedge(b, x, y, z, hx, hy, hz, 1, 1, 0, mat);
        return;
    }
    /* 24 corners: three by corner, each a little inside two of the faces */
    int id[8][3];
    for (int i = 0; i < 8; i++) {
        float sx = (i & 1) ? 1.0f : -1.0f, sy = (i & 2) ? 1.0f : -1.0f, sz = (i & 4) ? 1.0f : -1.0f;
        id[i][0] = vert(b, x + sx * hx, y + sy * (hy - cut), z + sz * (hz - cut), sx, sy * 0.2f, sz * 0.2f);
        id[i][1] = vert(b, x + sx * (hx - cut), y + sy * hy, z + sz * (hz - cut), sx * 0.2f, sy, sz * 0.2f);
        id[i][2] = vert(b, x + sx * (hx - cut), y + sy * (hy - cut), z + sz * hz, sx * 0.2f, sy * 0.2f, sz);
    }
#define Q(A, B, C, D) do { tri(b, A, B, C, mat, false); tri(b, A, C, D, mat, false); } while (0)
    Q(id[1][0], id[3][0], id[7][0], id[5][0]);
    Q(id[2][0], id[0][0], id[4][0], id[6][0]);
    Q(id[3][1], id[2][1], id[6][1], id[7][1]);
    Q(id[0][1], id[1][1], id[5][1], id[4][1]);
    Q(id[4][2], id[5][2], id[7][2], id[6][2]);
    Q(id[2][2], id[3][2], id[1][2], id[0][2]);
    /* the edges */
    Q(id[1][1], id[1][0], id[5][0], id[5][1]);
    Q(id[3][0], id[3][1], id[7][1], id[7][0]);
    Q(id[2][1], id[2][0], id[6][0], id[6][1]);
    Q(id[0][0], id[0][1], id[4][1], id[4][0]);
    Q(id[5][0], id[7][0], id[7][2], id[5][2]);
    Q(id[6][0], id[4][0], id[4][2], id[6][2]);
    Q(id[7][1], id[6][1], id[6][2], id[7][2]);
    Q(id[4][1], id[5][1], id[5][2], id[4][2]);
    Q(id[1][2], id[3][2], id[3][0], id[1][0]);
    Q(id[2][2], id[0][2], id[0][0], id[2][0]);
    Q(id[3][2], id[2][2], id[2][1], id[3][1]);
    Q(id[0][2], id[1][2], id[1][1], id[0][1]);
    for (int i = 0; i < 8; i++) {
        bool odd = ((i & 1) + ((i >> 1) & 1) + ((i >> 2) & 1)) & 1;
        if (odd) tri(b, id[i][0], id[i][1], id[i][2], mat, false);
        else tri(b, id[i][0], id[i][2], id[i][1], mat, false);
    }
#undef Q
}

static void ball(kb_t *b, float x, float y, float z, float rx, float ry, float rz, int n, int mat, bool half)
{
    n = sides(b, n, 5);
    int rings = half ? (n + 3) / 4 : n / 2 + (b->coarse ? n & 1 : 0);
    float span = half ? 1.5707963f : 3.1415927f;
    int prev[32], cur[32];
    for (int j = 0; j <= rings; j++) {
        float a = span * (float)j / (float)rings, s = sinf(a), c = cosf(a);
        for (int i = 0; i <= n; i++) {
            if (s < 1e-4f && i) {
                cur[i] = cur[0];
                continue;
            }
            if (i == n) {
                cur[i] = cur[0];
                continue;
            }
            float t = 6.2831853f * (float)i / (float)n, cx = cosf(t) * s, cy = sinf(t) * s;
            cur[i] = vert(b, x + cx * rx, y + cy * ry, z + c * rz, cx / rx, cy / ry, c / rz);
        }
        if (j)
            for (int i = 0; i < n; i++) {
                tri(b, prev[i], cur[i], cur[i + 1], mat, false);
                tri(b, prev[i], cur[i + 1], prev[i + 1], mat, false);
            }
        memcpy(prev, cur, sizeof cur);
    }
}

void kb_ball(kb_t *b, float x, float y, float z, float rx, float ry, float rz, int n, int mat)
{
    ball(b, x, y, z, rx, ry, rz, n, mat, false);
}

void kb_dome(kb_t *b, float x, float y, float z, float rx, float ry, float rz, int n, int mat)
{
    ball(b, x, y, z, rx, ry, rz, n, mat, true);
}

void kb_tube(kb_t *b, const float p[3], const float q[3], float a, float c, int n, bool caps, int mat)
{
    float d[3] = { q[0] - p[0], q[1] - p[1], q[2] - p[2] };
    float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (l < 1e-6f) return;
    for (int i = 0; i < 3; i++) d[i] /= l;
    float u[3] = { 0, 0, 0 }, w[3];
    if (fabsf(d[2]) < 0.8f) u[2] = 1;
    else u[0] = 1;
    float k = u[0] * d[0] + u[1] * d[1] + u[2] * d[2];
    for (int i = 0; i < 3; i++) u[i] -= d[i] * k;
    k = 1.0f / sqrtf(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
    for (int i = 0; i < 3; i++) u[i] *= k;
    w[0] = d[1] * u[2] - d[2] * u[1];
    w[1] = d[2] * u[0] - d[0] * u[2];
    w[2] = d[0] * u[1] - d[1] * u[0];
    int A[32], B[32], ca = 0, cb = 0;
    n = sides(b, n, 3);
    if (caps) {
        ca = vert(b, p[0], p[1], p[2], -d[0], -d[1], -d[2]);
        cb = vert(b, q[0], q[1], q[2], d[0], d[1], d[2]);
    }
    int pa = 0, pb = 0, fa = 0, fb = 0;
    for (int i = 0; i < n; i++) {
        float t = 6.2831853f * (float)i / (float)n, cs = cosf(t), sn = sinf(t);
        float m[3] = { u[0] * cs + w[0] * sn, u[1] * cs + w[1] * sn, u[2] * cs + w[2] * sn };
        A[i] = vert(b, p[0] + m[0] * a, p[1] + m[1] * a, p[2] + m[2] * a, m[0], m[1], m[2]);
        B[i] = vert(b, q[0] + m[0] * c, q[1] + m[1] * c, q[2] + m[2] * c, m[0], m[1], m[2]);
        if (caps) {
            int x = vert(b, p[0] + m[0] * a, p[1] + m[1] * a, p[2] + m[2] * a, -d[0], -d[1], -d[2]);
            int y = vert(b, q[0] + m[0] * c, q[1] + m[1] * c, q[2] + m[2] * c, d[0], d[1], d[2]);
            if (i) {
                tri(b, ca, x, pa, mat, false);
                tri(b, cb, pb, y, mat, false);
            } else {
                fa = x;
                fb = y;
            }
            pa = x;
            pb = y;
        }
    }
    if (caps) {
        tri(b, ca, fa, pa, mat, false);
        tri(b, cb, pb, fb, mat, false);
    }
    A[n] = A[0];
    B[n] = B[0];
    for (int i = 0; i < n; i++) {
        tri(b, A[i], A[i + 1], B[i + 1], mat, false);
        tri(b, A[i], B[i + 1], B[i], mat, false);
    }
}

void kb_hull(kb_t *b, const kb_sec_t *s, int k, int n, bool caps, int mat)
{
    int prev[32] = { 0 }, cur[32];
    n = sides(b, n, 6);
    for (int j = 0; j < k; j++) {
        /* how it narrows along gives the normal its lean */
        int a = j ? j - 1 : 0, e = j < k - 1 ? j + 1 : k - 1;
        float dx = s[e].x - s[a].x, dw = s[e].w - s[a].w, dh = s[e].h - s[a].h;
        for (int i = 0; i < n; i++) {
            float t = 6.2831853f * ((float)i + 0.5f) / (float)n, c = cosf(t), v = sinf(t);
            float big = fabsf(c) > fabsf(v) ? fabsf(c) : fabsf(v);
            float q = 1 + s[j].sq * (1 / big - 1);
            float py = c * q, pz = v * q;
            float lean = -(fabsf(c) * dw + fabsf(v) * dh) / (fabsf(dx) + 1e-3f);
            if (dx < 0) lean = -lean;
            cur[i] = vert(b, s[j].x, py * s[j].w, s[j].z + pz * s[j].h, lean, c / (s[j].w + 1e-3f) * s[j].h, v);
        }
        cur[n] = cur[0];
        if (j)
            for (int i = 0; i < n; i++) {
                bool fwd = s[j].x > s[j - 1].x;
                if (!fwd) {
                    tri(b, prev[i], cur[i], cur[i + 1], mat, false);
                    tri(b, prev[i], cur[i + 1], prev[i + 1], mat, false);
                } else {
                    tri(b, prev[i], cur[i + 1], cur[i], mat, false);
                    tri(b, prev[i], prev[i + 1], cur[i + 1], mat, false);
                }
            }
        if (caps && (j == 0 || j == k - 1)) {
            float way = (j == 0) == (s[k - 1].x > s[0].x) ? -1.0f : 1.0f;
            int o = vert(b, s[j].x, 0, s[j].z, way, 0, 0), pv = 0, first = 0;
            for (int i = 0; i <= n; i++) {
                int x = i == n ? first : vert(b, b->v[cur[i]].x, b->v[cur[i]].y, b->v[cur[i]].z, way, 0, 0);
                if (i < n) {
                    /* that corner was already placed by the frame: put it as it is */
                    b->v[x] = b->v[cur[i]];
                    b->v[x].nx = b->v[o].nx;
                    b->v[x].ny = b->v[o].ny;
                    b->v[x].nz = b->v[o].nz;
                }
                if (i == 0) first = x;
                else if (way > 0) tri(b, o, pv, x, mat, false);
                else tri(b, o, x, pv, mat, false);
                pv = x;
            }
        }
        memcpy(prev, cur, sizeof cur);
    }
}

void kb_wheel(kb_t *b, float r, float w, int n, int rim)
{
    /* the tyre: five rings from one side to the other, round shoulders */
    static const float R[6] = { 0.60f, 0.93f, 1.0f, 1.0f, 0.93f, 0.60f }, Y[6] = { -1, -0.92f, -0.55f, 0.55f, 0.92f, 1 };
    static const float NR[6] = { 0.0f, 0.7f, 1, 1, 0.7f, 0.0f }, NY[6] = { -1, -0.7f, -0.2f, 0.2f, 0.7f, 1 };
    int prev[32], cur[32];
    n = b->coarse ? 9 : n > 31 ? 31 : n;
    for (int j = 0; j < 6; j++) {
        if (b->coarse && (j == 1 || j == 4)) continue;
        for (int i = 0; i < n; i++) {
            float t = 6.2831853f * (float)i / (float)n, c = cosf(t), s = sinf(t);
            cur[i] = vert(b, c * r * R[j], Y[j] * w, s * r * R[j], c * NR[j], NY[j], s * NR[j]);
        }
        cur[n] = cur[0];
        if (j)
            for (int i = 0; i < n; i++) {
                tri(b, prev[i], cur[i], cur[i + 1], KM_TYRE, false);
                tri(b, prev[i], cur[i + 1], prev[i + 1], KM_TYRE, false);
            }
        memcpy(prev, cur, sizeof cur);
    }
    /* the rims: a dish at each side, with spokes of two tones so its turn shows */
    for (int f = -1; f <= 1; f += 2) {
        float y = (float)f;
        int c = vert(b, 0, y * w * 1.06f, 0, 0, y, 0);
        for (int i = 0; i < n; i++) {
            float t0 = 6.2831853f * (float)i / (float)n, t1 = 6.2831853f * (float)(i + 1) / (float)n;
            int p = vert(b, cosf(t0) * r * 0.62f, y * w * 0.90f, sinf(t0) * r * 0.62f, cosf(t0) * -0.3f, y, sinf(t0) * -0.3f);
            int q = vert(b, cosf(t1) * r * 0.62f, y * w * 0.90f, sinf(t1) * r * 0.62f, cosf(t1) * -0.3f, y, sinf(t1) * -0.3f);
            int m = (i * 5 / n) * n / 5 == i ? KM_DARK : rim;
            if (f < 0) tri(b, c, p, q, m, false);
            else tri(b, c, q, p, m, false);
        }
    }
}
