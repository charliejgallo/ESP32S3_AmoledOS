/*
 * MAREJADA - the sea (see mj_sea.h)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
#include "mj_sea.h"
#include "mj_pak.h"

#define SW_N      64
#define SW_FR     32
#define SW_PER    8.0f
#define RP_N      128
#define RP_FR     16
#define RP_PER    2.5f
#define RP_TILE   6.0f

/* the second scale: turned, longer and slower (deep water: the period goes
 * with the root of the length) */
#define S2_K      (1.0f / 2.7f)
#define S2_C      0.7986f
#define S2_S      0.6018f
#define S2_T      (1.0f / 1.643f)

/* the angle to the index of the tables: 200 is grazing (the horizon's sky),
 * lower looks down into the water; from 210 up it is foam */
#define AK        250.0f
#define A_GRAZE   200
#define A_FOAM    RAS_FOAM0

#define WM        (SEA_WN - 1)
#define VM        (SEA_VN - 1)

bool sea_init(sea_t *s)
{
    memset(s, 0, sizeof *s);
    s->swell = (const int8_t *)mj_pak_load(mj_pak_find("swell"));
    s->ripple = (const int8_t *)mj_pak_load(mj_pak_find("ripple"));
    s->bubbles = (const uint8_t *)mj_pak_load(mj_pak_find("bubbles"));
    for (int i = 0; i < 2; i++) {
        s->cur[i] = (int8_t *)mj_calloc(SW_N * SW_N * 4);
    }
    /* read twice a pixel, all over: the one table that has to be at hand */
    s->rip = (uint8_t *)mj_malloc_fast(RP_N * RP_N);
    s->rip_fast = s->rip != NULL;
    if (!s->rip) s->rip = (uint8_t *)mj_malloc(RP_N * RP_N);
    s->lut = (uint16_t *)mj_malloc((size_t)SEA_LEVELS * 2 * 16 * 256 * 2);
    s->wh = (int16_t *)mj_calloc(SEA_VN * SEA_VN * 2);
    s->wv = (int16_t *)mj_calloc(SEA_VN * SEA_VN * 2);
    s->wf = (uint8_t *)mj_calloc(SEA_WN * SEA_WN);
    if (s->rip) memset(s->rip, 128, RP_N * RP_N);
    sea_state(s, 0.25f);
    if (!s->swell || !s->ripple || !s->bubbles || !s->cur[0] || !s->cur[1] || !s->rip ||
        !s->lut || !s->wh || !s->wv || !s->wf) {
        sea_free(s);
        return false;
    }
    return true;
}

void sea_free(sea_t *s)
{
    free((void *)s->swell);
    free((void *)s->ripple);
    free((void *)s->bubbles);
    for (int i = 0; i < 2; i++) {
        free(s->cur[i]);
    }
    free(s->rip);
    free(s->lut);
    free(s->wh);
    free(s->wv);
    free(s->wf);
    memset(s, 0, sizeof *s);
}

void sea_state(sea_t *s, float sigma)
{
    s->amp = sigma;
    s->a1 = sigma * 0.62f;
    s->a2 = sigma * 0.95f;
    /* the table's foam is for a choppy sea: a calm one breaks nowhere */
    s->foamk = mj_clamp((sigma - 0.16f) * 3.2f, 0, 1.1f);
}

/* ---- the colours ---- */

/* how far ring level l is, metres */
static float level_dist(int l)
{
    return 1.6f * powf(1.38f, (float)l);
}

static rgbf sky_at(const mj_light_t *l, float el)
{
    float x = mj_clamp(el / (MJ_PI / 2), 0, 1) * 31.0f;
    int i = (int)x;
    if (i > 30) i = 30;
    return rgb_mix(l->sky_c[i], l->sky_c[i + 1], x - (float)i);
}

void sea_light(sea_t *s, const mj_light_t *l)
{
    rgbf white = rgb_add(rgb_scale(l->sun_c, 0.62f), rgb_scale(l->amb_c, 0.75f));
    float day = (l->sun_c.r + l->sun_c.g + l->sun_c.b) / 3.0f * mj_clamp(l->sun.y * 2.2f, 0.25f, 1.0f) +
                (l->amb_c.r + l->amb_c.g + l->amb_c.b) / 3.0f;
    for (int lv = 0; lv < SEA_LEVELS; lv++) {
        float d = level_dist(lv);
        float av = mj_atan(2.3f / d);
        float fog = 1.0f - expf(-0.69f * (d / l->fog_far) * (d / l->fog_far));
        for (int kind = 0; kind < 2; kind++) {
            for (int row = 0; row < 16; row++) {
                uint16_t *o = s->lut + (((size_t)lv * 2 + (size_t)kind) * 16 + (size_t)row) * 256;
                float rf = (float)row / 15.0f;
                rgbf body = kind ? rgb_mix(l->deep_c, l->shallow_c, rf) : l->deep_c;
                body = rgb_scale(body, day);
                float sunk = l->glint * (kind ? 0.25f * rf : rf * rf);      /* at row 0 both kinds are the same: they meet there */
                for (int i = 0; i < 256; i++) {
                    int ii = i < A_GRAZE ? i : A_GRAZE;
                    float a = (float)(A_GRAZE - ii) / AK;
                    /* thin foam lies on the water's own colour; far away it is
                     * the crests against the sky */
                    if (i >= A_FOAM) a = 0.45f * mj_smooth(70.0f, 20.0f, d);
                    float c1 = 1.0f - sinf(a);
                    float fr = 0.02f + 0.98f * c1 * c1 * c1 * c1 * c1;
                    float el = 2.0f * a - av;                   /* where the mirror looks */
                    if (el < 0) el = -el * 0.5f;
                    rgbf c = rgb_scale(body, 1.0f - fr);
                    /* light coming through the back of a small wave */
                    c = rgb_add(c, rgb_scale(l->shallow_c, 0.10f * day * mj_smooth(0.32f, 0.12f, a) * (kind ? 1.0f - 0.4f * rf : 1.0f)));
                    c = rgb_add(c, rgb_scale(sky_at(l, el), fr));
                    float e = (el - l->sun_el) / 0.11f;
                    float g = expf(-e * e) * sunk * (0.55f + 0.9f * fr);
                    c = rgb_add(c, rgb_scale(l->sun_c, g * 1.7f));
                    if (i >= A_FOAM) {
                        float w = mj_smooth(A_FOAM - 4, 246, (float)i);
                        c = rgb_mix(c, white, 0.12f + 0.88f * w);
                    }
                    c = rgb_mix(c, l->fog_c, fog);
                    o[i] = rgb_pack(c);
                }
            }
        }
    }
}

/* ---- the tables of now ---- */

static void blend_swell(const int8_t *tab, float t, int8_t *out)
{
    float p = t * ((float)SW_FR / SW_PER);
    int i = mj_floor(p);
    int w = (int)((p - (float)i) * 64.0f);
    const int8_t *a = tab + (size_t)(i & (SW_FR - 1)) * SW_N * SW_N * 4;
    const int8_t *b = tab + (size_t)((i + 1) & (SW_FR - 1)) * SW_N * SW_N * 4;
    /* four bytes at once, in two pairs: three with a sign (moved up by 128 on
     * the way) and the foam without */
    const uint32_t *pa = (const uint32_t *)(const void *)a, *pb = (const uint32_t *)(const void *)b;
    uint32_t *o = (uint32_t *)(void *)out;
    const uint32_t sg = 0x00808080u, m = 0x00FF00FFu, u = 64u - (uint32_t)w, v = (uint32_t)w;
    for (int k = SW_N * SW_N; k > 0; k--) {
        uint32_t x = *pa++ ^ sg, y = *pb++ ^ sg;
        uint32_t lo = ((x & m) * u + (y & m) * v) >> 6;
        uint32_t hi = (((x >> 8) & m) * u + ((y >> 8) & m) * v) << 2;
        *o++ = ((lo & m) | (hi & ~m)) ^ sg;
    }
}

void sea_ripples(sea_t *s, float heading)
{
    uint8_t *out = s->rip;
    float p = s->t * ((float)RP_FR / RP_PER);
    int i = mj_floor(p);
    float w = p - (float)i;
    const int8_t *a = s->ripple + (size_t)(i & (RP_FR - 1)) * RP_N * RP_N * 2;
    const int8_t *b = s->ripple + (size_t)((i + 1) & (RP_FR - 1)) * RP_N * RP_N * 2;
    /* the slope that rises away from the eye turns the water towards it */
    float cx = -sinf(heading) * 128.0f, cz = -cosf(heading) * 128.0f;
    int ax = (int)(cx * (1 - w)), az = (int)(cz * (1 - w)), bx = (int)(cx * w), bz = (int)(cz * w);
    /* every other row a frame: nobody sees which */
    s->weave ^= 1;
    for (int y = s->weave; y < RP_N; y += 2) {
        const int8_t *p0 = a + y * RP_N * 2, *p1 = b + y * RP_N * 2;
        uint8_t *o = out + y * RP_N;
        for (int k = RP_N; k > 0; k--) {
            int v = 128 + ((p0[0] * ax + p0[1] * az + p1[0] * bx + p1[1] * bz) >> 7);
            p0 += 2;
            p1 += 2;
            *o++ = (uint8_t)(v < 1 ? 1 : (v > 255 ? 255 : v));
        }
    }
}

/* ---- the surface ---- */

typedef struct { int h, sx, sz, fo; } smp_t;        /* 8 bits more than the table */

static inline smp_t sample(const int8_t *t, float x, float z)
{
    int ix = mj_floor(x), iz = mj_floor(z);
    int fx = (int)((x - (float)ix) * 16.0f), fz = (int)((z - (float)iz) * 16.0f);
    int x0 = ix & (SW_N - 1), x1 = (ix + 1) & (SW_N - 1);
    int z0 = (iz & (SW_N - 1)) * SW_N, z1 = ((iz + 1) & (SW_N - 1)) * SW_N;
    const int8_t *a = t + (z0 + x0) * 4, *b = t + (z0 + x1) * 4, *c = t + (z1 + x0) * 4, *d = t + (z1 + x1) * 4;
    int w11 = fx * fz, w01 = fx * 16 - w11, w10 = fz * 16 - w11, w00 = 256 - w01 - w10 - w11;
    smp_t r;
    r.h = a[0] * w00 + b[0] * w01 + c[0] * w10 + d[0] * w11;
    r.sx = a[1] * w00 + b[1] * w01 + c[1] * w10 + d[1] * w11;
    r.sz = a[2] * w00 + b[2] * w01 + c[2] * w10 + d[2] * w11;
    r.fo = (uint8_t)a[3] * w00 + (uint8_t)b[3] * w01 + (uint8_t)c[3] * w10 + (uint8_t)d[3] * w11;
    return r;
}

float sea_ground(const sea_t *s, float x, float z)
{
    if (!s->hm) return -20.0f;
    float ic = 1.0f / s->hm_cell;
    x = (x - s->hm_org) * ic;
    z = (z - s->hm_org) * ic;
    int ix = mj_floor(x), iz = mj_floor(z);
    int n = s->hm_n;
    if (ix < 0 || iz < 0 || ix >= n - 1 || iz >= n - 1) return -20.0f;
    float fx = x - (float)ix, fz = z - (float)iz;
    const uint8_t *p = s->hm + iz * n + ix;
    float a = (float)p[0] + ((float)p[1] - (float)p[0]) * fx;
    float b = (float)p[n] + ((float)p[n + 1] - (float)p[n]) * fx;
    return (a + (b - a) * fz - 160.0f) * 0.125f;
}

/* waves die against the shore */
static inline float shoal(float ground)
{
    float d = -ground * 0.30f;
    return d <= 0.12f ? 0.12f : (d >= 1.0f ? 1.0f : d);
}

static inline float height_at(const sea_t *s, float x, float z, float ground, float *osx, float *osz, float *foam)
{
    float k = shoal(ground);
    float x2 = (x * S2_C + z * S2_S) * S2_K, z2 = (z * S2_C - x * S2_S) * S2_K;
    smp_t a = sample(s->cur[0], x, z), b = sample(s->cur[1], x2, z2);
    const float kh = 1.0f / (36.0f * 256.0f), ks = 1.0f / (127.0f * 256.0f);
    float a1 = s->a1 * k, a2 = s->a2 * k;
    float h = ((float)a.h * a1 + (float)b.h * a2 * 2.7f * 0.55f) * kh;
    if (osx) {
        float bx = (float)b.sx * a2 * 0.55f, bz = (float)b.sz * a2 * 0.55f;
        *osx = ((float)a.sx * a1 + bx * S2_C - bz * S2_S) * ks;
        *osz = ((float)a.sz * a1 + bx * S2_S + bz * S2_C) * ks;
    }
    if (foam) *foam = ((float)a.fo + (float)b.fo * 0.5f) * (1.0f / 256.0f) * s->foamk * k;
    /* the simulated square, and the foam's */
    float gx = x * (1.0f / SEA_WCELL), gz = z * (1.0f / SEA_WCELL);
    int ix = mj_floor(gx), iz = mj_floor(gz);
    if ((unsigned)(ix - s->ox - 2) >= SEA_WN - 5 || (unsigned)(iz - s->oz - 2) >= SEA_WN - 5) return h;
    float fx = gx - (float)ix, fz = gz - (float)iz;
    if ((unsigned)(ix - s->vx - 2) < SEA_VN - 5 && (unsigned)(iz - s->vz - 2) < SEA_VN - 5) {
        int x0 = ix & VM, x1 = (ix + 1) & VM, z0 = (iz & VM) * SEA_VN, z1 = ((iz + 1) & VM) * SEA_VN;
        float p = s->wh[z0 + x0], q = s->wh[z0 + x1], r = s->wh[z1 + x0], t = s->wh[z1 + x1];
        float u = p + (q - p) * fx, v = r + (t - r) * fx;
        h += (u + (v - u) * fz) * (1.0f / 1024.0f);
        if (osx) {
            const float kk = 1.0f / (1024.0f * SEA_WCELL);
            *osx += ((q - p) * (1 - fz) + (t - r) * fz) * kk;
            *osz += (v - u) * kk;
        }
    }
    if (foam) {
        int x0 = ix & WM, x1 = (ix + 1) & WM, z0 = (iz & WM) * SEA_WN, z1 = ((iz + 1) & WM) * SEA_WN;
        float fa = s->wf[z0 + x0], fb = s->wf[z0 + x1], fc = s->wf[z1 + x0], fd = s->wf[z1 + x1];
        fa += (fb - fa) * fx;
        fc += (fd - fc) * fx;
        *foam += fa + (fc - fa) * fz;
    }
    return h;
}

float sea_height_full(const sea_t *s, float x, float z, float *osx, float *osz, float *foam)
{
    return height_at(s, x, z, sea_ground(s, x, z), osx, osz, foam);
}

/* past a few boat lengths a wave is a few pixels: both scales, each from the
 * nearest point of its table, which is two reads of slow memory and not eight;
 * no wakes out there, only their foam */
static inline float height_far(const sea_t *s, float x, float z, float ground, float *osx, float *osz, float *foam)
{
    float k = shoal(ground), a1 = s->a1 * k, a2 = s->a2 * k;
    const int8_t *a = s->cur[0] + ((mj_floor(z + 0.5f) & (SW_N - 1)) * SW_N + (mj_floor(x + 0.5f) & (SW_N - 1))) * 4;
    int x2 = mj_floor((x * S2_C + z * S2_S) * S2_K + 0.5f), z2 = mj_floor((z * S2_C - x * S2_S) * S2_K + 0.5f);
    const int8_t *b = s->cur[1] + ((z2 & (SW_N - 1)) * SW_N + (x2 & (SW_N - 1))) * 4;
    float bx = (float)b[1] * a2 * 0.55f, bz = (float)b[2] * a2 * 0.55f;
    *osx = ((float)a[1] * a1 + bx * S2_C - bz * S2_S) * (1.0f / 127.0f);
    *osz = ((float)a[2] * a1 + bx * S2_S + bz * S2_C) * (1.0f / 127.0f);
    *foam = ((float)(uint8_t)a[3] + (float)(uint8_t)b[3] * 0.5f) * s->foamk * k;
    int ix = mj_floor(x * (1.0f / SEA_WCELL)), iz = mj_floor(z * (1.0f / SEA_WCELL));
    if ((unsigned)(ix - s->ox - 2) < SEA_WN - 5 && (unsigned)(iz - s->oz - 2) < SEA_WN - 5) *foam += (float)s->wf[(iz & WM) * SEA_WN + (ix & WM)];
    return ((float)a[0] * a1 + (float)b[0] * a2 * 2.7f * 0.55f) * (1.0f / 36.0f);
}

float sea_height(const sea_t *s, float x, float z, float *sx, float *sz)
{
    return sea_height_full(s, x, z, sx, sz, NULL);
}

/* ---- the simulated square ---- */

void sea_push(sea_t *s, float x, float z, float r, float dv)
{
    int n = (int)(r / SEA_WCELL) + 1;
    float gx = x / SEA_WCELL, gz = z / SEA_WCELL;
    int cx = mj_floor(gx + 0.5f), cz = mj_floor(gz + 0.5f);
    float ir = SEA_WCELL / r;
    for (int j = -n; j <= n; j++) {
        int iz = cz + j;
        if (iz - s->vz < 2 || iz - s->vz >= SEA_VN - 2) continue;
        for (int i = -n; i <= n; i++) {
            int ix = cx + i;
            if (ix - s->vx < 2 || ix - s->vx >= SEA_VN - 2) continue;
            float dx = ((float)ix - gx) * ir, dz = ((float)iz - gz) * ir;
            float q = 1.0f - dx * dx - dz * dz;
            if (q <= 0) continue;
            int16_t *p = &s->wv[(iz & VM) * SEA_VN + (ix & VM)];
            int v = *p + (int)(dv * q * 1024.0f);
            *p = (int16_t)mj_iclamp(v, -6000, 6000);
        }
    }
}

void sea_foam(sea_t *s, float x, float z, float r, int amount)
{
    int n = (int)(r / SEA_WCELL) + 1;
    float gx = x / SEA_WCELL, gz = z / SEA_WCELL;
    int cx = mj_floor(gx + 0.5f), cz = mj_floor(gz + 0.5f);
    float ir = SEA_WCELL / r;
    for (int j = -n; j <= n; j++) {
        int iz = cz + j;
        if (iz - s->oz < 1 || iz - s->oz >= SEA_WN - 1) continue;
        for (int i = -n; i <= n; i++) {
            int ix = cx + i;
            if (ix - s->ox < 1 || ix - s->ox >= SEA_WN - 1) continue;
            float dx = ((float)ix - gx) * ir, dz = ((float)iz - gz) * ir;
            float q = 1.25f - dx * dx - dz * dz;
            if (q <= 0) continue;
            uint8_t *p = &s->wf[(iz & WM) * SEA_WN + (ix & WM)];
            int v = (int)((float)amount * (q > 1 ? 1 : q));
            if (v > *p) *p = (uint8_t)(v > 255 ? 255 : v);
        }
    }
}

/* a square follows the player: what comes in is still water */
static void follow(int *ox, int *oz, int nx, int nz, int n, bool fresh, int16_t *h, int16_t *v, uint8_t *f)
{
    int dx = nx - *ox, dz = nz - *oz, m = n - 1;
    if (fresh || dx > n / 2 || dx < -n / 2 || dz > n / 2 || dz < -n / 2) {
        if (h) memset(h, 0, (size_t)(n * n) * 2);
        if (v) memset(v, 0, (size_t)(n * n) * 2);
        if (f) memset(f, 0, (size_t)(n * n));
        *ox = nx;
        *oz = nz;
        return;
    }
    for (; *oz != nz; *oz += dz > 0 ? 1 : -1) {
        int row = ((dz > 0 ? *oz : *oz + n - 1) & m) * n;
        if (h) memset(h + row, 0, (size_t)n * 2);
        if (v) memset(v + row, 0, (size_t)n * 2);
        if (f) memset(f + row, 0, (size_t)n);
    }
    for (; *ox != nx; *ox += dx > 0 ? 1 : -1) {
        int col = (dx > 0 ? *ox : *ox + n - 1) & m;
        for (int k = col; k < n * n; k += n) {
            if (h) h[k] = 0;
            if (v) v[k] = 0;
            if (f) f[k] = 0;
        }
    }
}

/* one step of 1/30 s: speed += c^2 * curvature, height += speed */
static void wave_step(sea_t *s)
{
    const int n = SEA_VN;
    for (int z = 0; z < n; z++) {
        /* the seam of the torus never moves: it is the square's edge */
        if (((z - s->vz) & VM) < 1 || ((z - s->vz) & VM) >= n - 1) continue;
        const int16_t *h = s->wh + z * n, *u = s->wh + ((z - 1) & VM) * n, *d = s->wh + ((z + 1) & VM) * n;
        int16_t *v = s->wv + z * n;
        int l = h[n - 1], c = h[0];
        for (int x = 0; x < n; x++) {
            int r = h[(x + 1) & VM];
            int lap = l + r + u[x] + d[x] - 4 * c;
            int a = v[x];
            /* c = 3.2 m/s on 0.5 m cells: 0.2 * 30 (speed is per second) */
            a += (lap * 88) >> 6;
            a -= (a >> 5) + (a >> 6) + (c >> 2);        /* friction, and level again */
            v[x] = (int16_t)a;
            l = c;
            c = r;
        }
    }
    for (int k = 0; k < n * n; k++) s->wh[k] = (int16_t)(s->wh[k] + ((s->wv[k] * 17) >> 9));
}

void sea_step(sea_t *s, float dt, float cx, float cz)
{
    s->t += dt;
    if (s->t > SW_PER * 1.643f * 1000.0f) s->t = 0;
    blend_swell(s->swell, s->t, s->cur[0]);
    blend_swell(s->swell, s->t * S2_T + 3.1f, s->cur[1]);
    mj_lap(PF_SEA);
    int gx = mj_floor(cx / SEA_WCELL), gz = mj_floor(cz / SEA_WCELL);
    follow(&s->ox, &s->oz, gx - SEA_WN / 2, gz - SEA_WN / 2, SEA_WN, !s->wset, NULL, NULL, s->wf);
    follow(&s->vx, &s->vz, gx - SEA_VN / 2, gz - SEA_VN / 2, SEA_VN, !s->wset, s->wh, s->wv, NULL);
    s->wset = true;
    s->wacc += dt;
    if (s->wacc > 0.08f) s->wacc = 0.08f;
    while (s->wacc >= 1.0f / 30.0f) {
        s->wacc -= 1.0f / 30.0f;
        wave_step(s);
    }
    /* the foam thins out: half in a second and a half; a quarter of it each time */
    int k = (int)(mj_min(dt, 0.12f) * (4.0f * 120.0f));
    uint32_t *p = (uint32_t *)(void *)(s->wf + s->fade * (SEA_WN * SEA_WN / 4));
    for (int i = 0; i < SEA_WN * SEA_WN / 16; i++) {
        if (!p[i]) continue;
        uint8_t *b = (uint8_t *)&p[i];
        for (int j = 0; j < 4; j++) b[j] = (uint8_t)(b[j] - ((b[j] * k + 255) >> 8));
    }
    s->fade = (s->fade + 1) & 3;
    mj_lap(PF_WAKE);
}

/* ---- the mesh ---- */

#define COLS 18

void sea_mesh(sea_t *s, ras_frame_t *f, const mj_cam_t *cam, const mj_light_t *l, const sea_sil_t *sil)
{
    float sy = sinf(cam->yaw), cy = cosf(cam->yaw);
    float sunx = sinf(l->sun_az), sunz = cosf(l->sun_az);
    int prev = -1, lv = 0;
    float lvd = level_dist(0);
    /* the first ring is the nearest the picture's lower edge can see */
    float d = 0.9f;
    {
        float low = ((MJ_H - cam->cy) * cosf(cam->roll) + MJ_W * 0.5f * mj_abs(sinf(cam->roll))) * mj_rcp(cam->f);
        float t = tanf(cam->pitch), up = cam->pos.y - 0.4f - 2.2f * s->amp;
        float tn = mj_abs(1.0f + low * t) > 0.2f ? (low - t) * mj_rcp(1.0f + low * t) : 9.0f;
        if (up > 0 && tn > 0 && up > d * tn) d = mj_min(up * 0.88f * mj_rcp(tn), 12.0f);
    }
    int lvl_tile = 0;
    float tile = RP_TILE;
    rs_t st;
    memset(&st, 0, sizeof st);
    st.tex = s->rip;
    st.tex2 = s->bubbles;
    int8_t kind[2][COLS + 1];               /* bit 0 shallow, bit 1 foam, of the two rings */
    int cur = 0;
    float rowt[COLS + 1];
    for (int j = 0; j <= COLS; j++) rowt[j] = ((float)j / COLS) * 2.0f - 1.0f;
    while (d < 1300.0f) {
        float half = 1.1f + d * 0.86f;
        /* the ripples' scale: the fine one fades as the next takes over */
        float lod = (d * 0.55f) / tile;
        bool step = lod > 4.0f && lvl_tile < 3;
        int pass = 1;
        if (step) pass = 2;                 /* the same ring twice, once a scale */
        int base = -1;
        for (int ps = 0; ps < pass; ps++) {
            if (ps == 1) {
                lvl_tile++;
                tile *= 4.0f;
                lod *= 0.25f;
            }
            float snap = tile * 4.0f;
            float bx = (float)mj_floor(cam->pos.x / snap) * snap, bz = (float)mj_floor(cam->pos.z / snap) * snap;
            float ku = (float)RP_N / tile * 16.0f;
            int first = ras_vert(f, COLS + 1);
            if (first < 0) return;
            cur ^= 1;
            if (ps == 1) {
                memcpy(kind[cur], kind[cur ^ 1], sizeof kind[0]);
                for (int j = 0; j <= COLS; j++) {
                    rv_t *v = &f->v[first + j];
                    *v = f->v[base + j];
                    v->u = (int16_t)(int)((cam->pos.x + sy * d + cy * rowt[j] * half - bx) * ku);
                    v->v = (int16_t)(int)((cam->pos.z + cy * d - sy * rowt[j] * half - bz) * ku);
                }
                prev = first;
                base = first;
                continue;
            }
            /* waves shorter than the mesh can show fade out with the distance */
            float vis = mj_clamp(1.0f - (d - 60.0f) / 260.0f, 0, 1);
            for (int j = 0; j <= COLS; j++) {
                float lat = rowt[j] * half;
                float x = cam->pos.x + sy * d + cy * lat, z = cam->pos.z + cy * d - sy * lat;
                float h = 0, sx = 0, sz = 0, fo = 0;
                float gr = d < 520.0f ? sea_ground(s, x, z) : -20.0f;
                if (vis > 0) {
                    h = (d < 22.0f ? height_at(s, x, z, gr, &sx, &sz, &fo) : height_far(s, x, z, gr, &sx, &sz, &fo)) * vis;
                    sx *= vis;
                    sz *= vis;
                }
                rv_t *v = &f->v[first + j];
                cam_project(cam, v3_make(x, h, z), v);
                float dx = x - cam->pos.x, dz = z - cam->pos.z;
                float id = mj_rsqrt(dx * dx + dz * dz);
                float dist = (dx * dx + dz * dz) * id;
                dx *= id;
                dz *= id;
                float a = (cam->pos.y - h) * id;                /* the tangent */
                a = a * (1.0f - 0.28f * a * a > 0.6f ? 1.0f - 0.28f * a * a : 0.6f);
                float slope = sx * dx + sz * dz;
                a += slope * 0.85f;
                float idx = A_GRAZE - a * AK;
                /* the land mirrored: where the ray meets it the sky is hidden */
                if (sil) {
                    float e = 2.0f * a - (cam->pos.y - h) * id;
                    int si = (int)((rowt[j] * 0.5f + 0.5f) * (SEA_SIL - 1) + 0.5f);
                    if (dist < sil->dist[si] && e < sil->tan_h[si]) {
                        float k = 1.0f - mj_max(e, 0) * mj_rcp(sil->tan_h[si] + 1e-4f);
                        idx -= 62.0f * mj_smooth(0, 0.35f, k);
                    }
                }
                idx = mj_clamp(idx, 0, 214.0f);
                v->s = (uint16_t)(int)(idx * 256.0f);
                v->u = (int16_t)(int)((x - bx) * ku);
                v->v = (int16_t)(int)((z - bz) * ku);
                int kd = 0;
                if (gr > -5.0f) {
                    /* shallow: the sand shows; and the line where it breaks */
                    kd = 1;
                    float sh = mj_clamp(1.0f + (gr + 0.2f) * 0.21f, 0, 1);
                    v->row = (uint8_t)(int)(sh * 240.0f);
                    float br = mj_clamp(1.0f - mj_abs(gr + 0.35f) * 1.6f, 0, 1);
                    fo += br * (150.0f + 60.0f * sinf(s->t * 1.3f + x * 0.13f + z * 0.17f));
                } else {
                    float az = dx * sunx + dz * sunz;           /* the cosine to the sun */
                    float g = az > 0 ? mj_clamp((az - 0.90f) * 10.0f, 0, 1) : 0;
                    v->row = (uint8_t)(int)(g * g * 240.0f);
                }
                if (fo > 6.0f) kd |= 2;
                v->foam = (uint8_t)(int)mj_clamp(fo, 0, 255);
                kind[cur][j] = (int8_t)kd;
            }
            base = first;
            mj_lap(PF_MESH);
            if (prev >= 0) {
                /* one state per table and kind along this ring */
                while (lv < SEA_LEVELS - 1 && lvd * 1.38f < d) {
                    lv++;
                    lvd *= 1.38f;
                }
                float w1 = mj_clamp(1.0f - (lod - 0.6f) / 3.2f, 0, 1);
                float amp = mj_clamp(1.12f - d / 420.0f, 0.30f, 1.0f) * (0.75f + s->amp * 1.1f);
                st.w1 = (int16_t)(int)(54.0f * w1 * amp);
                st.w2 = (int16_t)(int)(54.0f * (0.62f + 0.38f * (1.0f - w1)) * amp);
                st.flags = d < 14.0f ? RF_SOFT : 0;
                int sid[4] = { -1, -1, -1, -1 };
                for (int j = 0; j < COLS; j++) {
                    int k = kind[cur][j] | kind[cur][j + 1] | kind[cur ^ 1][j] | kind[cur ^ 1][j + 1];
                    int a = prev + j, b = prev + j + 1, c = first + j, e = first + j + 1;
                    if (f->v[a].clip & f->v[b].clip & f->v[c].clip & f->v[e].clip) continue;
                    /* the tables of open and shallow water read "row" differently:
                     * a quad across both takes the shallow one, with the open
                     * vertices as deep */
                    if ((k & 1) && (kind[cur][j] & kind[cur][j + 1] & kind[cur ^ 1][j] & kind[cur ^ 1][j + 1] & 1) == 0) {
                        if (!(kind[cur][j] & 1)) f->v[c].row = 0;
                        if (!(kind[cur][j + 1] & 1)) f->v[e].row = 0;
                        if (!(kind[cur ^ 1][j] & 1)) f->v[a].row = 0;
                        if (!(kind[cur ^ 1][j + 1] & 1)) f->v[b].row = 0;
                    }
                    if (sid[k] < 0) {
                        st.kind = (k & 2) ? RK_FOAM : RK_WATER;
                        st.lut = s->lut + ((size_t)lv * 2 + (size_t)(k & 1)) * 16 * 256;
                        sid[k] = ras_state(f, &st);
                    }
                    ras_tri(f, RC_WATER, a, b, e, sid[k]);
                    ras_tri(f, RC_WATER, a, e, c, sid[k]);
                }
            }
            prev = first;
            mj_lap(PF_T2);
        }
        d = d * (d < 45.0f ? 1.14f : (d < 160.0f ? 1.18f : 1.32f)) + 0.12f;
    }
}
