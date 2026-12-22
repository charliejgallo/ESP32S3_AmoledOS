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
    f->full = 0;
    f->vcap = RAS_MAXV;
    f->rows = MJ_H;
    memset(f->head, 0xFF, sizeof f->head);
}

bool ras_core_alloc(ras_core_t *c)
{
    memset(c, 0, sizeof *c);
    size_t n = (size_t)RAS_W * RAS_BAND * 2;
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
        f->full |= 1;
        return f->nst - 1;
    }
    f->st[f->nst] = *s;
    return f->nst++;
}

static inline void bin(ras_frame_t *f, int cls, int what, int b0, int b1)
{
    if (f->nn + (b1 - b0 + 1) > RAS_MAXN) {
        f->full |= 2;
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
    if (y1 > f->rows - 1) y1 = f->rows - 1;
    if (y1 < y0) return;
    if (f->nt >= RAS_MAXT) {
        f->full |= 4;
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
    int y0 = s->y0 < 0 ? 0 : s->y0, y1 = s->y1 > f->rows ? f->rows : s->y1;
    if (y1 <= y0 || s->x1 <= 0 || s->x0 >= MJ_W || s->x1 <= s->x0) return;
    if (f->nsp >= RAS_MAXSP) {
        f->full |= 8;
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
    const float k16 = 1.0f / 16.0f, kx = k16 * ((float)RAS_W / MJ_W);
    /* the pixel's centre is at +0.5: shift once here */
    float ax = (float)A->x * kx - 0.5f, ay = (float)A->y * k16 - 0.5f;
    float bx = (float)(B->x - A->x) * kx, by = (float)(B->y - A->y) * k16;
    float cx = (float)(C->x - A->x) * kx, cy = (float)(C->y - A->y) * k16;
    float area = bx * cy - cx * by;                 /* never 0: ras_tri looked */
    float inv = area < 0 ? -mj_rcp(-area) : mj_rcp(area);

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
    float ml = (float)(R->x - P->x) * mj_rcp((float)hl);
    float m1 = h1 ? (float)(Q->x - P->x) * mj_rcp((float)h1) : 0;
    float m2 = h2 ? (float)(R->x - Q->x) * mj_rcp((float)h2) : 0;
    float px = (float)P->x * kx - 0.5f, py = (float)P->y * k16 - 0.5f;
    float qx = (float)Q->x * kx - 0.5f, qy = (float)Q->y * k16 - 0.5f;
    /* is the long edge on the left? */
    bool left = ml * (float)h1 < (float)(Q->x - P->x) || (h1 == 0 && P->x < Q->x);
    ml *= (float)RAS_W / MJ_W;
    m1 *= (float)RAS_W / MJ_W;
    m2 *= (float)RAS_W / MJ_W;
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
    /* both coordinates of the texture in one word, 16 bits each: a step is one
     * addition, and what carries from u into v is a hundredth of a texel. The
     * whole 16 bits are one tile for a picture, four for the ripples */
    float ku = 0, kv = 0;
    uint32_t uvd = 0, uvj = 0;
    int us = 0, vs = 0;
    uint32_t vm = 0;
    if (kind >= RK_WATER) {
        ku = kv = 128.0f / 16.0f;
        if (st->flags & RF_SOFT) uvj = 8;
    } else if (kind != RK_SHADE) {
        ku = (float)(65536 >> st->ush) / 16.0f;
        kv = (float)(65536 >> st->vsh) / 16.0f;
        us = 16 - st->ush;
        vs = 32 - st->vsh - st->ush;
        vm = ((1u << st->vsh) - 1u) << st->ush;
        if (st->flags & RF_SOFT) uvj = (uint32_t)(65536 >> st->ush) >> 4;
    }
    if (kind != RK_SHADE) uvd = ((uint32_t)toi(gv.dx * kv) << 16) + (uint32_t)toi(gu.dx * ku);
    int32_t fdx = toi(gf.dx * 65536.0f);
    int bias = kind >= RK_WATER ? ((int)st->w1 + (int)st->w2) * 128 : 0;    /* the ripples are stored from 0 */

    for (int part = 0; part < 2; part++) {
        int ys = part ? (ym > y0 ? ym : y0) : y0, ye = part ? y1 : ym;
        if (ys >= ye) continue;
        int32_t xs, dsh = part ? d2 : d1;
        if (part) xs = fix(qx + ((float)ys - qy) * m2) + 65535;
        else xs = fix(px + ((float)ys - py) * m1) + 65535;
        for (int y = ys; y < ye; y++, STEP(xl, dl), STEP(xs, dsh)) {
            int x0 = (left ? xl : xs) >> 16, x1 = (left ? xs : xl) >> 16;
            if (x0 < 0) x0 = 0;
            if (x1 > RAS_W) x1 = RAS_W;
            int n = x1 - x0;
            if (n <= 0) continue;
            float X = (float)x0, Y = (float)y;
            int32_t z = toi((gz.a0 + gz.dx * X + gz.dy * Y) * 32768.0f);
            int32_t s = toi((gs.a0 + gs.dx * X + gs.dy * Y) * 256.0f);
            uint16_t *zb = co->z + (y - by0) * RAS_W + x0;
            uint16_t *cb = co->c + (y - by0) * RAS_W + x0;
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
            uint32_t uv = ((uint32_t)toi((gv.a0 + gv.dx * X + gv.dy * Y) * kv) << 16) + (uint32_t)toi((gu.a0 + gu.dx * X + gu.dy * Y) * ku);
            if (kind <= RK_TEXKEY) {
                const uint8_t *tex = (const uint8_t *)st->tex;
                bool key = kind == RK_TEXKEY;
                fit(&s, &sd, n, 15 << 16);
                do {
                    uint32_t zz = (uint32_t)z >> 15;
                    if (zz > *zb) {
                        uint32_t d = bay[xx & 3], q = uv + d * uvj;
                        int tx = tex[((q >> vs) & vm) | ((q & 0xFFFFu) >> us)];
                        if (!key || tx) {
                            *zb = (uint16_t)zz;
                            int i = (s + (int)(d << 12)) >> 16;
                            *cb = lut[(i << 8) | tx];
                        }
                    }
                    STEP(z, zdx);
                    STEP(s, sd);
                    uv += uvd;
                    zb++;
                    cb++;
                    xx++;
                } while (zb < end);
                continue;
            }
            /* which row of the table: once a span, dithered between two */
            const uint16_t *l0, *l1;
            {
                float rm = (gr.a0 + gr.dx * (X + (float)n * 0.5f) + gr.dy * Y) * 16.0f;     /* 4.4 -> 4.8 */
                int rr = (int)mj_clamp(rm, 0, 15 * 256);
                int e = xx & 1;
                l0 = lut + (((rr + bay[e] * 16) >> 8) << 8);
                l1 = lut + (((rr + bay[e ^ 1] * 16) >> 8) << 8);
            }
            const uint8_t *rip = (const uint8_t *)st->tex;
            const int w1 = st->w1, w2 = st->w2;
            uint32_t j0 = 0, j1 = 0;
            if (uvj) {
                /* seen up close a texel is several pixels: the sample is
                 * jittered, which passes for filtering */
                j0 = (uint32_t)bay[xx & 3] * uvj;
                j0 += j0 << 16;
                j1 = (uint32_t)bay[(xx + 1) & 3] * uvj;
                j1 += j1 << 16;
            }
            int32_t sf = (int32_t)((uint32_t)(s >> 4) - ((uint32_t)bias << 6));     /* 12 bits of fraction */
            sd = sdx >> 4;
#define RIPPLE(q) (((q) >> 16 & 0x3F80u) | ((q) >> 7 & 127u))
#define SWELL(q)  (((q) >> 18 & 0x3F80u) | ((q) >> 9 & 127u))
            if (kind == RK_WATER) {
                do {
                    uint32_t zz = (uint32_t)z >> 15;
                    if (zz > *zb) {
                        *zb = (uint16_t)zz;
                        uint32_t q = uv + j0;
                        int i = ((sf >> 6) + rip[RIPPLE(q)] * w1 + rip[SWELL(q)] * w2) >> 6;
                        if (i < 0) i = 0;
                        if (i > 255) i = 255;
                        *cb = l0[i];
                    }
                    STEP(z, zdx);
                    STEP(sf, sd);
                    uv += uvd;
                    if (++zb >= end) break;
                    zz = (uint32_t)z >> 15;
                    if (zz > *zb) {
                        *zb = (uint16_t)zz;
                        uint32_t q = uv + j1;
                        int i = ((sf >> 6) + rip[RIPPLE(q)] * w1 + rip[SWELL(q)] * w2) >> 6;
                        if (i < 0) i = 0;
                        if (i > 255) i = 255;
                        cb[1] = l1[i];
                    }
                    STEP(z, zdx);
                    STEP(sf, sd);
                    uv += uvd;
                    cb += 2;
                } while (++zb < end);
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
                    uint32_t q = uv + j0, k1 = RIPPLE(q);
                    int i = ((sf >> 6) + rip[k1] * w1 + rip[SWELL(q)] * w2) >> 6;
                    int fm = (fo >> 16) + bub[k1] - 255;
                    if (fm > 0) i += fm + (fm >> 1);
                    if (i < 0) i = 0;
                    if (i > 255) i = 255;
                    *cb = l0[i];
                }
                STEP(z, zdx);
                STEP(sf, sd);
                uv += uvd;
                STEP(fo, fd);
                cb++;
                const uint16_t *lt = l0;
                l0 = l1;
                l1 = lt;
                uint32_t jt = j0;
                j0 = j1;
                j1 = jt;
            } while (++zb < end);
        }
    }
}

/* ---- pictures ---- */

static void sprite(ras_core_t *co, const rsp_t *s, int by0)
{
    int w = s->x1 - s->x0, h = s->y1 - s->y0;
    int y0 = s->y0 < by0 ? by0 : s->y0, y1 = s->y1 > by0 + RAS_BAND ? by0 + RAS_BAND : s->y1;
    int32_t du = ((int32_t)s->tw << 16) / w * (MJ_W / RAS_W), dv = ((int32_t)s->th << 16) / h;
    uint32_t zz = s->z;
    const uint16_t *lut = s->lut;
    for (int y = y0; y < y1; y++) {
        int off = s->shear ? (int)((s->shear * (s->y1 - y)) >> 16) : 0;
        int sx0 = (s->x0 + off) >> 1, sx1 = sx0 + ((w + 1) >> 1);
        int x0 = sx0 < 0 ? 0 : sx0, x1 = sx1 > RAS_W ? RAS_W : sx1;
        if (x1 <= x0) continue;
        int32_t u = du * (x0 - sx0) + (du >> 2), d = du;
        if (s->kind == SK_KEYFLIP) {
            u = ((int32_t)s->tw << 16) - 1 - u;
            d = -du;
        }
        const uint8_t *row = s->tex + (((y - s->y0) * dv + (dv >> 1)) >> 16) * s->tw;
        uint16_t *zb = co->z + (y - by0) * RAS_W + x0, *cb = co->c + (y - by0) * RAS_W + x0;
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
        uint16_t *cb = co->c + r * RAS_W;
        for (int x = 0; x < RAS_W; x++) {
            int32_t vv = v < 0 ? 0 : (v > vmax ? vmax : v);
            uint16_t c = f->sky[(vv >> 16) * f->sky_w + (u >> 16)];
            cb[x] = c;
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
    memset(co->z, 0, (size_t)RAS_W * RAS_BAND * 2);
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

static inline uint32_t swap2(uint32_t w)
{
    const uint32_t m = 0x00FF00FFu;
    return ((w & m) << 8) | ((w >> 8) & m);
}

/* one row, two pixels at a time: between each one and the next, their mean */
static void widen(const uint32_t *in, uint32_t *o)
{
    uint32_t w = *in++, a = swap2(w);
    for (int x = RAS_W / 2; x > 0; x--) {
        uint32_t nw = x > 1 ? *in++ : (w >> 16) * 0x10001u, na = swap2(nw);
        uint32_t b = (a >> 16) | (na << 16);
        uint32_t m = swap2((a & b) + (((a ^ b) & 0xF7DEF7DEu) >> 1));
        *o++ = (w & 0xFFFFu) | (m << 16);
        *o++ = (w >> 16) | (m & 0xFFFF0000u);
        w = nw;
        a = na;
    }
}

void ras_out(const ras_core_t *co, uint16_t *out, bool twice)
{
    const uint32_t *in = (const uint32_t *)(const void *)co->c;
    uint32_t *o = (uint32_t *)(void *)out;
    if (!twice) {
        for (int y = 0; y < RAS_BAND; y++, in += RAS_W / 2, o += MJ_W / 2) widen(in, o);
        return;
    }
    /* and between each row and the one above, theirs; the first of a band
     * has no other at hand and goes twice */
    uint32_t mid[RAS_W / 2];
    for (int y = 0; y < RAS_BAND; y++, in += RAS_W / 2, o += MJ_W) {
        if (y) {
            const uint32_t *up = in - RAS_W / 2;
            for (int x = 0; x < RAS_W / 2; x++) {
                uint32_t a = swap2(in[x]), b = swap2(up[x]);
                mid[x] = a == b ? in[x] : swap2((a & b) + (((a ^ b) & 0xF7DEF7DEu) >> 1));
            }
            widen(mid, o);
        } else {
            widen(in, o);
        }
        widen(in, o + MJ_W / 2);
    }
}
