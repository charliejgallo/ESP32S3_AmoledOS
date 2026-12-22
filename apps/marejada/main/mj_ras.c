/*
 * MAREJADA - the rasteriser (see mj_ras.h)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
#include "mj_ras.h"

#define NONE 0xFFFF

/* 4 x 4 ordered dither, 0..15 */
static const uint8_t s_bay[4][4] = {
    { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 },
};

bool ras_frame_alloc(ras_frame_t *f)
{
    memset(f, 0, sizeof *f);
    f->v = (rv_t *)mj_malloc(sizeof(rv_t) * RAS_MAXV);
    f->t = (rt_t *)mj_malloc(sizeof(rt_t) * RAS_MAXT);
    f->st = (rs_t *)mj_malloc(sizeof(rs_t) * RAS_MAXST);
    f->sp = (rsp_t *)mj_malloc(sizeof(rsp_t) * RAS_MAXSP);
    f->node = (uint16_t *)mj_malloc(sizeof(uint16_t) * 2 * RAS_MAXN);
    if (!f->v || !f->t || !f->st || !f->sp || !f->node) {
        ras_frame_free(f);
        return false;
    }
    ras_frame_reset(f);
    return true;
}

void ras_frame_free(ras_frame_t *f)
{
    free(f->v);
    free(f->t);
    free(f->st);
    free(f->sp);
    free(f->node);
    memset(f, 0, sizeof *f);
}

void ras_frame_reset(ras_frame_t *f)
{
    f->nv = f->nt = f->nst = f->nsp = f->nn = 0;
    f->full = false;
    f->vcap = RAS_MAXV;
    memset(f->head, 0xFF, sizeof f->head);
}

bool ras_core_alloc(ras_core_t *c)
{
    memset(c, 0, sizeof *c);
    size_t n = (size_t)MJ_W * RAS_BAND * 2;
    c->z = (uint16_t *)mj_malloc_fast(n);
    if (!c->z) c->z = (uint16_t *)mj_malloc(n);
    c->c = (uint16_t *)mj_malloc_fast(n);
    if (!c->c) c->c = (uint16_t *)mj_malloc(n);
    if (!c->c || !c->z) {
        ras_core_free(c);
        return false;
    }
    return true;
}

void ras_core_free(ras_core_t *c)
{
    free(c->c);
    free(c->z);
    memset(c, 0, sizeof *c);
}

int ras_state(ras_frame_t *f, const rs_t *s)
{
    if (f->nst >= RAS_MAXST) {
        f->full = true;
        return f->nst - 1;
    }
    f->st[f->nst] = *s;
    return f->nst++;
}

static inline void bin(ras_frame_t *f, int cls, int what, int b0, int b1)
{
    if (f->nn + (b1 - b0 + 1) > RAS_MAXN) {
        f->full = true;
        return;
    }
    for (int b = b0; b <= b1; b++) {
        uint16_t *n = &f->node[f->nn * 2];
        n[0] = (uint16_t)what;
        n[1] = f->head[cls][b];
        f->head[cls][b] = (uint16_t)f->nn++;
    }
}

void ras_tri(ras_frame_t *f, int cls, int a, int b, int c, int st)
{
    const rv_t *A = &f->v[a], *B = &f->v[b], *C = &f->v[c];
    if (A->clip & B->clip & C->clip) return;            /* all off one side */
    if ((A->clip | B->clip | C->clip) & 16) return;     /* behind the near plane */
    int area = (B->x - A->x) * (C->y - A->y) - (C->x - A->x) * (B->y - A->y);
    if (area >= 0) {
        if (area == 0 || !(f->st[st].flags & RF_TWOSIDED)) return;
        int t = b;
        b = c;
        c = t;
    }
    int y0 = A->y < B->y ? A->y : B->y, y1 = A->y > B->y ? A->y : B->y;
    if (C->y < y0) y0 = C->y;
    if (C->y > y1) y1 = C->y;
    y0 = (y0 + 7) >> 4;                                 /* first row whose centre is in */
    y1 = (y1 - 9) >> 4;                                 /* last one              */
    if (y0 < 0) y0 = 0;
    if (y1 > MJ_H - 1) y1 = MJ_H - 1;
    if (y1 < y0) return;
    if (f->nt >= RAS_MAXT) {
        f->full = true;
        return;
    }
    rt_t *t = &f->t[f->nt];
    t->a = (uint16_t)a;
    t->b = (uint16_t)b;
    t->c = (uint16_t)c;
    t->st = (uint16_t)st;
    bin(f, cls, f->nt++, y0 / RAS_BAND, y1 / RAS_BAND);
}

void ras_sprite(ras_frame_t *f, int cls, const rsp_t *s)
{
    int y0 = s->y0 < 0 ? 0 : s->y0, y1 = s->y1 > MJ_H ? MJ_H : s->y1;
    if (y1 <= y0 || s->x1 <= 0 || s->x0 >= MJ_W || s->x1 <= s->x0) return;
    if (f->nsp >= RAS_MAXSP) {
        f->full = true;
        return;
    }
    f->sp[f->nsp] = *s;
    bin(f, cls, f->nsp++, y0 / RAS_BAND, (y1 - 1) / RAS_BAND);
}

/* ---- triangles ---- */

typedef struct { int32_t v, dx; } itp_t;            /* 16.16 along a row */

typedef struct {
    float a0, dx, dy;
} grad_t;

static inline grad_t mkgrad(float pa, float pb, float pc, float bx, float by, float cx, float cy, float inv, float ax, float ay)
{
    grad_t g;
    float db = pb - pa, dc = pc - pa;
    g.dx = (db * cy - dc * by) * inv;
    g.dy = (dc * bx - db * cx) * inv;
    g.a0 = pa - g.dx * ax - g.dy * ay;              /* at the screen's origin */
    return g;
}

/* 16.16 pixels, held far outside the screen: an edge less than a row tall may
 * have any slope at all, and it is not followed for more than a row */
static inline int32_t fix(float x) { return (int32_t)(mj_clamp(x, -8000.0f, 8000.0f) * 65536.0f); }

/* a sliver's gradients go past 32 bits, over a pixel or two: the board's
 * instruction saturates, the Mac's conversion has to be told */
static inline int32_t toi(float x)
{
#if defined(__XTENSA__)
    return (int32_t)x;
#else
    return (int32_t)mj_clamp(x, -2147483520.0f, 2147483520.0f);
#endif
}
/* the step after the last pixel may wrap round: nobody reads it */
#define STEP(a, d) ((a) = (int32_t)((uint32_t)(a) + (uint32_t)(d)))

/* a pixel's centre may fall a hair outside its triangle, and what runs along
 * the row a hair outside its table: both ends of the row are brought in */
static inline void fit(int32_t *v, int32_t *d, int n, int32_t top)
{
    int32_t a = *v, b = (int32_t)((uint32_t)a + (uint32_t)*d * (uint32_t)(n - 1));
    if ((uint32_t)a <= (uint32_t)top && (uint32_t)b <= (uint32_t)top) return;
    a = a < 0 ? 0 : (a > top ? top : a);
    b = b < 0 ? 0 : (b > top ? top : b);
    *v = a;
    *d = n > 1 ? (b - a) / (n - 1) : 0;
}

static void tri(ras_core_t *co, const ras_frame_t *f, const rt_t *t, int by0)
{
    const rv_t *A = &f->v[t->a], *B = &f->v[t->b], *C = &f->v[t->c];
    const rs_t *st = &f->st[t->st];
    const float k16 = 1.0f / 16.0f;
    /* the pixel's centre is at +0.5: shift once here */
    float ax = (float)A->x * k16 - 0.5f, ay = (float)A->y * k16 - 0.5f;
    float bx = (float)(B->x - A->x) * k16, by = (float)(B->y - A->y) * k16;
    float cx = (float)(C->x - A->x) * k16, cy = (float)(C->y - A->y) * k16;
    float inv = 1.0f / (bx * cy - cx * by);         /* never 0: ras_tri looked */

    /* by height, without moving the vertices of the gradients */
    const rv_t *P = A, *Q = B, *R = C, *tmp;
    if (Q->y < P->y) { tmp = P; P = Q; Q = tmp; }
    if (R->y < P->y) { tmp = P; P = R; R = tmp; }
    if (R->y < Q->y) { tmp = Q; Q = R; R = tmp; }
    int y0 = (P->y + 7) >> 4, ym = (Q->y + 7) >> 4, y1 = (R->y + 7) >> 4;
    if (y0 < by0) y0 = by0;
    int bend = by0 + RAS_BAND;
    if (y1 > bend) y1 = bend;
    if (y0 >= y1) return;
    if (ym > y1) ym = y1;

    /* edges in 16.16 pixels */
    int hl = R->y - P->y, h1 = Q->y - P->y, h2 = R->y - Q->y;
    float ml = (float)(R->x - P->x) / (float)hl;
    float m1 = h1 ? (float)(Q->x - P->x) / (float)h1 : 0;
    float m2 = h2 ? (float)(R->x - Q->x) / (float)h2 : 0;
    float px = (float)P->x * k16 - 0.5f, py = (float)P->y * k16 - 0.5f;
    float qx = (float)Q->x * k16 - 0.5f, qy = (float)Q->y * k16 - 0.5f;
    /* is the long edge on the left? */
    bool left = ml * (float)h1 < (float)(Q->x - P->x) || (h1 == 0 && P->x < Q->x);
    int32_t dl = fix(ml), d1 = fix(m1), d2 = fix(m2);
    int32_t xl = fix(px + ((float)y0 - py) * ml) + 65535;      /* ceil */

    grad_t gz = mkgrad(A->z, B->z, C->z, bx, by, cx, cy, inv, ax, ay);
    grad_t gs = mkgrad(A->s, B->s, C->s, bx, by, cx, cy, inv, ax, ay);
    grad_t gu = { 0, 0, 0 }, gv = { 0, 0, 0 }, gr = { 0, 0, 0 }, gf = { 0, 0, 0 };
    int kind = st->kind;
    if (kind != RK_SHADE) {
        gu = mkgrad(A->u, B->u, C->u, bx, by, cx, cy, inv, ax, ay);
        gv = mkgrad(A->v, B->v, C->v, bx, by, cx, cy, inv, ax, ay);
        if (kind >= RK_WATER) gr = mkgrad(A->row, B->row, C->row, bx, by, cx, cy, inv, ax, ay);
        if (kind == RK_FOAM) gf = mkgrad(A->foam, B->foam, C->foam, bx, by, cx, cy, inv, ax, ay);
    }
    int32_t zdx = toi(gz.dx * 32768.0f);
    int32_t sdx = toi(gs.dx * 256.0f);                /* 16.16 of the index */
    int32_t udx = toi(gu.dx * 4096.0f), vdx = toi(gv.dx * 4096.0f);
    int32_t rdx = toi(gr.dx * 256.0f), fdx = toi(gf.dx * 65536.0f);

    for (int part = 0; part < 2; part++) {
        int ys = part ? (ym > y0 ? ym : y0) : y0, ye = part ? y1 : ym;
        if (ys >= ye) continue;
        int32_t xs, dsh = part ? d2 : d1;
        if (part) xs = fix(qx + ((float)ys - qy) * m2) + 65535;
        else xs = fix(px + ((float)ys - py) * m1) + 65535;
        for (int y = ys; y < ye; y++, STEP(xl, dl), STEP(xs, dsh)) {
            int x0 = (left ? xl : xs) >> 16, x1 = (left ? xs : xl) >> 16;
            if (x0 < 0) x0 = 0;
            if (x1 > MJ_W) x1 = MJ_W;
            int n = x1 - x0;
            if (n <= 0) continue;
            float X = (float)x0, Y = (float)y;
            int32_t z = toi((gz.a0 + gz.dx * X + gz.dy * Y) * 32768.0f);
            int32_t s = toi((gs.a0 + gs.dx * X + gs.dy * Y) * 256.0f);
            uint16_t *zb = co->z + (y - by0) * MJ_W + x0;
            uint16_t *cb = co->c + (y - by0) * MJ_W + x0;
            const uint8_t *bay = s_bay[y & 3];
            const uint16_t *lut = st->lut;
            uint16_t *end = zb + n;
            int xx = x0;
            int32_t sd = sdx;
            if (kind == RK_SHADE) {
                fit(&s, &sd, n, 31 << 16);
                do {
                    uint32_t zz = (uint32_t)z >> 15;
                    if (zz > *zb) {
                        *zb = (uint16_t)zz;
                        int i = (s + (bay[xx & 3] << 12)) >> 16;
                        *cb = lut[i];
                    }
                    STEP(z, zdx);
                    STEP(s, sd);
                    zb++;
                    cb++;
                    xx++;
                } while (zb < end);
                continue;
            }
            int32_t u = toi((gu.a0 + gu.dx * X + gu.dy * Y) * 4096.0f);
            int32_t v = toi((gv.a0 + gv.dx * X + gv.dy * Y) * 4096.0f);
            if (kind <= RK_TEXKEY) {
                const uint8_t *tex = (const uint8_t *)st->tex;
                uint32_t um = (1u << st->ush) - 1, vm = ((1u << st->vsh) - 1) << st->ush;
                int vs = 16 - st->ush;
                int jit = st->flags & RF_SOFT ? 12 : 0;
                bool key = kind == RK_TEXKEY;
                fit(&s, &sd, n, 15 << 16);
                do {
                    uint32_t zz = (uint32_t)z >> 15;
                    if (zz > *zb) {
                        int d = bay[xx & 3];
                        int32_t j = jit ? (d << jit) : 0, j2 = jit ? (((d * 5) & 15) << jit) : 0;
                        int tx = tex[(((uint32_t)(v + j) >> vs) & vm) | (((uint32_t)(u + j2) >> 16) & um)];
                        if (!key || tx) {
                            *zb = (uint16_t)zz;
                            int i = (s + (d << 12)) >> 16;
                            *cb = lut[(i << 8) | tx];
                        }
                    }
                    STEP(z, zdx);
                    STEP(s, sd);
                    STEP(u, udx);
                    STEP(v, vdx);
                    zb++;
                    cb++;
                    xx++;
                } while (zb < end);
                continue;
            }
            int32_t r = toi((gr.a0 + gr.dx * X + gr.dy * Y) * 256.0f);      /* 4.4 -> 4.12 */
            int32_t rd = rdx;
            fit(&r, &rd, n, 15 << 12);
            const int8_t *rip = (const int8_t *)st->tex;
            int w1 = st->w1, w2 = st->w2;
            /* seen up close a texel is several pixels: the sample is jittered
             * by the dither, which passes for filtering */
            uint32_t ju = (st->flags & RF_SOFT) ? 4096 : 0, jv = (st->flags & RF_SOFT) ? 2731 : 0;
            s >>= 6;                                        /* 6 + 10 bits: the ripple comes in /64 */
            sd = sdx >> 6;
            if (kind == RK_WATER) {
                do {
                    uint32_t zz = (uint32_t)z >> 15;
                    if (zz > *zb) {
                        *zb = (uint16_t)zz;
                        uint32_t dd = bay[xx & 3], uu = (uint32_t)u + dd * ju, vv = (uint32_t)v + ((dd * 5) & 15) * jv;
                        int a = rip[((vv >> 9) & 0x3F80) | ((uu >> 16) & 127)];
                        int b = rip[((vv >> 11) & 0x3F80) | ((uu >> 18) & 127)];
                        int i = ((s >> 4) + a * w1 + b * w2) >> 6;
                        if (i < 0) i = 0;
                        if (i > 255) i = 255;
                        int rr = (r + ((int)dd << 8)) >> 12;
                        *cb = lut[(rr << 8) | i];
                    }
                    STEP(z, zdx);
                    STEP(s, sd);
                    STEP(u, udx);
                    STEP(v, vdx);
                    STEP(r, rd);
                    zb++;
                    cb++;
                    xx++;
                } while (zb < end);
                continue;
            }
            int32_t fo = toi((gf.a0 + gf.dx * X + gf.dy * Y) * 65536.0f);
            int32_t fd = fdx;
            fit(&fo, &fd, n, 255 << 16);
            const uint8_t *bub = st->tex2;
            do {
                uint32_t zz = (uint32_t)z >> 15;
                if (zz > *zb) {
                    *zb = (uint16_t)zz;
                    uint32_t dd = bay[xx & 3], uu = (uint32_t)u + dd * ju, vv = (uint32_t)v + ((dd * 5) & 15) * jv;
                    int a = rip[((vv >> 9) & 0x3F80) | ((uu >> 16) & 127)];
                    int b = rip[((vv >> 11) & 0x3F80) | ((uu >> 18) & 127)];
                    int i = ((s >> 4) + a * w1 + b * w2) >> 6;
                    int p = bub[((vv >> 9) & 0x3F80) | ((uu >> 16) & 127)];
                    int fm = (fo >> 16) + p - 255;
                    if (fm > 0) i += fm + (fm >> 1);
                    if (i < 0) i = 0;
                    if (i > 255) i = 255;
                    int rr = (r + ((int)dd << 8)) >> 12;
                    *cb = lut[(rr << 8) | i];
                }
                STEP(z, zdx);
                STEP(s, sd);
                STEP(u, udx);
                STEP(v, vdx);
                STEP(r, rd);
                STEP(fo, fd);
                zb++;
                cb++;
                xx++;
            } while (zb < end);
        }
    }
}

/* ---- pictures ---- */

static void sprite(ras_core_t *co, const rsp_t *s, int by0)
{
    int w = s->x1 - s->x0, h = s->y1 - s->y0;
    int y0 = s->y0 < by0 ? by0 : s->y0, y1 = s->y1 > by0 + RAS_BAND ? by0 + RAS_BAND : s->y1;
    int32_t du = ((int32_t)s->tw << 16) / w, dv = ((int32_t)s->th << 16) / h;
    uint32_t zz = s->z;
    const uint16_t *lut = s->lut;
    for (int y = y0; y < y1; y++) {
        int off = s->shear ? (int)((s->shear * (s->y1 - y)) >> 16) : 0;
        int sx0 = s->x0 + off, sx1 = s->x1 + off;
        int x0 = sx0 < 0 ? 0 : sx0, x1 = sx1 > MJ_W ? MJ_W : sx1;
        if (x1 <= x0) continue;
        int32_t u = du * (x0 - sx0) + (du >> 1), d = du;
        if (s->kind == SK_KEYFLIP) {
            u = ((int32_t)s->tw << 16) - 1 - u;
            d = -du;
        }
        const uint8_t *row = s->tex + (((y - s->y0) * dv + (dv >> 1)) >> 16) * s->tw;
        uint16_t *zb = co->z + (y - by0) * MJ_W + x0, *cb = co->c + (y - by0) * MJ_W + x0;
        if (s->kind != SK_PUFF) {
            for (int n = x1 - x0; n > 0; n--, u += d, zb++, cb++) {
                int t = row[u >> 16];
                if (t && zz > *zb) {
                    *zb = (uint16_t)zz;
                    *cb = lut[t];
                }
            }
        } else {
            /* the texel is how thick the spray is */
            int al = s->alpha;
            uint16_t col = lut[0];
            for (int n = x1 - x0; n > 0; n--, u += d, zb++, cb++) {
                int t = (row[u >> 16] * al) >> 11;
                if (t > 0 && zz > *zb) *cb = t >= 31 ? col : ras_mix(*cb, col, t);
            }
        }
    }
}

/* ---- a band ---- */

static void sky(ras_core_t *co, const ras_frame_t *f, int by0)
{
    int32_t vmax = (int32_t)(f->sky_h - 1) << 16;
    int32_t um = (int32_t)f->sky_w << 16;
    for (int r = 0; r < RAS_BAND; r++) {
        int y = by0 + r;
        int32_t v = f->sky_v + f->sky_vy * y, u = f->sky_u + f->sky_uy * y;
        int32_t vx = f->sky_vx;
        /* wholly under the horizon's last row: the water covers it */
        if (v > vmax + (12 << 16) && v + vx * (MJ_W - 1) > vmax + (12 << 16)) continue;
        while (u < 0) u += um;
        while (u >= um) u -= um;
        uint16_t *cb = co->c + r * MJ_W;
        for (int x = 0; x < MJ_W; x += 2) {
            int32_t vv = v < 0 ? 0 : (v > vmax ? vmax : v);
            uint16_t c = f->sky[(vv >> 16) * f->sky_w + (u >> 16)];
            cb[x] = c;
            cb[x + 1] = c;
            u += f->sky_ux * 2;
            if (u >= um) u -= um;
            v += vx * 2;
        }
    }
}

void ras_band(ras_core_t *co, const ras_frame_t *f, int band)
{
    int by0 = band * RAS_BAND;
    uint32_t t0 = mj_cycles(), t1;
    memset(co->z, 0, (size_t)MJ_W * RAS_BAND * 2);
    sky(co, f, by0);
    t1 = mj_cycles();
    co->pf.c[PF_SKY] += t1 - t0;
    for (int n = f->head[RC_SOLID][band]; n != NONE; n = f->node[n * 2 + 1]) tri(co, f, &f->t[f->node[n * 2]], by0);
    for (int n = f->head[RC_SPRITE][band]; n != NONE; n = f->node[n * 2 + 1]) sprite(co, &f->sp[f->node[n * 2]], by0);
    t0 = mj_cycles();
    co->pf.c[PF_SOLID] += t0 - t1;
    for (int n = f->head[RC_WATER][band]; n != NONE; n = f->node[n * 2 + 1]) tri(co, f, &f->t[f->node[n * 2]], by0);
    t1 = mj_cycles();
    co->pf.c[PF_WATER] += t1 - t0;
    for (int n = f->head[RC_FX][band]; n != NONE; n = f->node[n * 2 + 1]) sprite(co, &f->sp[f->node[n * 2]], by0);
    co->pf.c[PF_FX] += mj_cycles() - t1;
}
