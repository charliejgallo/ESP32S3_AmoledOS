/*
 * ESPECTROS - the picture (see es_draw.h)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
#include "es_draw.h"

#include <stdlib.h>
#include <string.h>

#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
#include "esp_heap_caps.h"
#endif

void *es_malloc(size_t n)
{
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
    return heap_caps_malloc(n ? n : 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return malloc(n ? n : 1);
#endif
}

void *es_calloc(size_t n)
{
    void *p = es_malloc(n);
    if (p) memset(p, 0, n);
    return p;
}

/* the ghosts' colours: neon */
static const uint32_t TYPE_RGB[GT_N] = {
    0x38E8FF,                           /* common: cyan */
    0xFF5CC8,                           /* shy: pink */
    0xC6FF3A,                           /* blinking: lime */
    0xA07CFF,                           /* only-when-still: violet */
    0xFF8A2A,                           /* the big one: orange */
};

uint32_t es_type_rgb(int type) { return TYPE_RGB[type < 0 || type >= GT_N ? 0 : type]; }

/* -------------------------------------------------------------------------- */
/* Pixels: RGB565 in the panel's (big-endian) order                           */
/* -------------------------------------------------------------------------- */

static inline uint16_t swap16(uint16_t v) { return (uint16_t)((v >> 8) | (v << 8)); }

static inline uint16_t rgb565(float r, float g, float b)
{
    int R = (int)(es_clampf(r, 0, 1) * 31.0f + 0.5f);
    int G = (int)(es_clampf(g, 0, 1) * 63.0f + 0.5f);
    int B = (int)(es_clampf(b, 0, 1) * 31.0f + 0.5f);
    return (uint16_t)((R << 11) | (G << 5) | B);
}

/* light added: saturating, channel by channel */
static inline void add_px(uint16_t *p, uint16_t c)
{
    uint32_t d = swap16(*p);
    uint32_t r = (d & 0xF800) + (c & 0xF800);
    uint32_t g = (d & 0x07E0) + (c & 0x07E0);
    uint32_t b = (d & 0x001F) + (c & 0x001F);
    if (r > 0xF800) r = 0xF800;
    if (g > 0x07E0) g = 0x07E0;
    if (b > 0x001F) b = 0x001F;
    *p = swap16((uint16_t)(r | g | b));
}

/* paint laid over, a of 256 */
static inline void blend_px(uint16_t *p, uint16_t c, int a)
{
    int d = swap16(*p);
    int dr = d >> 11, dg = (d >> 5) & 63, db = d & 31;
    int cr = c >> 11, cg = (c >> 5) & 63, cb = c & 31;
    dr += ((cr - dr) * a) >> 8;
    dg += ((cg - dg) * a) >> 8;
    db += ((cb - db) * a) >> 8;
    *p = swap16((uint16_t)((dr << 11) | (dg << 5) | db));
}

static void lut_glow(uint16_t *lut, uint32_t rgb, float gain, float white)
{
    float cr = (float)((rgb >> 16) & 255) / 255.0f, cg = (float)((rgb >> 8) & 255) / 255.0f,
          cb = (float)(rgb & 255) / 255.0f;
    for (int i = 0; i < 256; i++) {
        float f = (float)i / 255.0f;
        float core = es_clampf(f * gain, 0, 1);
        float w = es_clampf((f - 0.70f) / 0.30f, 0, 1);
        w = w * w * white;
        lut[i] = rgb565(cr * core + (1 - cr) * w, cg * core + (1 - cg) * w, cb * core + (1 - cb) * w);
    }
}

/* -------------------------------------------------------------------------- */
/* Baking                                                                      */
/* -------------------------------------------------------------------------- */

static float s_exp[256];                /* e^-x for x in 0..8, by 1/32 */

static void exp_init(void)
{
    for (int i = 0; i < 256; i++) s_exp[i] = expf(-(float)i / 32.0f);
}

static inline float fexp(float x)        /* e^-x, x >= 0 */
{
    if (x <= 0) return 1.0f;
    int i = (int)(x * 32.0f);
    return i >= 255 ? 0.0f : s_exp[i];
}

static inline float smooth01(float x)
{
    x = es_clampf(x, 0, 1);
    return x * x * (3.0f - 2.0f * x);
}

static inline float fmax2(float a, float b) { return a > b ? a : b; }
static inline float fmin2(float a, float b) { return a < b ? a : b; }

/* an ellipse's distance, roughly: negative inside */
static inline float ell(float x, float y, float cx, float cy, float rx, float ry)
{
    float u = (x - cx) / rx, v = (y - cy) / ry;
    return (sqrtf(u * u + v * v) - 1.0f) * fmin2(rx, ry);
}

/* the ghost's outline: a round head on a body with a waving hem */
static float ghost_sdf(float x, float y, float skirt)
{
    float hy = y + 0.12f;
    float dh = sqrtf(x * x + hy * hy) - 0.36f;
    float hem = 0.38f + 0.05f * sinf(x * 17.0f + skirt);
    float dx = fabsf(x) - 0.36f, dt = -0.12f - y, db = y - hem;
    float din = fmax2(dx, fmax2(dt, db));
    float dbox;
    if (din <= 0) {
        dbox = din;
    } else {
        float ox = dx > 0 ? dx : 0, oy = fmax2(dt, db);
        if (oy < 0) oy = 0;
        dbox = sqrtf(ox * ox + oy * oy);
    }
    return fmin2(dh, dbox);
}

/* the face's holes, per kind: negative inside a hole */
static float face_sdf(int type, float x, float y)
{
    switch (type) {
    case GT_SHY: {
        /* small eyes, looking down and away */
        float e = fmin2(ell(x, y, -0.17f, -0.05f, 0.050f, 0.068f), ell(x, y, 0.07f, -0.05f, 0.050f, 0.068f));
        return fmin2(e, ell(x, y, -0.05f, 0.11f, 0.035f, 0.020f));
    }
    case GT_BLINK: {
        /* one big eye with its pupil lit */
        float eye = ell(x, y, 0.0f, -0.11f, 0.15f, 0.15f);
        float pupil = ell(x, y, 0.035f, -0.085f, 0.055f, 0.055f);
        return fmax2(eye, -pupil);
    }
    case GT_STILL: {
        /* hollow, ring-shaped eyes and an "oooh" */
        float l = fabsf(ell(x, y, -0.14f, -0.12f, 0.09f, 0.09f)) - 0.022f;
        float r = fabsf(ell(x, y, 0.14f, -0.12f, 0.09f, 0.09f)) - 0.022f;
        return fmin2(fmin2(l, r), ell(x, y, 0.0f, 0.12f, 0.045f, 0.085f));
    }
    case GT_BIG: {
        /* cross: the brows cut the eyes, and teeth */
        float ax = fabsf(x);
        float brow = -0.155f + 0.55f * (0.17f - ax);
        float e = fmax2(ell(ax, y, 0.15f, -0.09f, 0.10f, 0.075f), brow - y);
        float t = x * 22.0f;
        float tri = fabsf(t - floorf(t) - 0.5f) * 2.0f;
        float m = fmax2(ax - 0.20f, fmax2(0.06f + 0.035f * tri - y, y - 0.15f));
        return fmin2(e, m);
    }
    default: {
        float e = fmin2(ell(x, y, -0.14f, -0.13f, 0.075f, 0.105f), ell(x, y, 0.14f, -0.13f, 0.075f, 0.105f));
        return fmin2(e, ell(x, y, 0.0f, 0.08f, 0.05f, 0.05f));
    }
    }
}

static void bake_ghost(uint8_t *dst, int type, float skirt)
{
    const float k = 1.0f / (ES_SPR * 0.5f);
    for (int py = 0; py < ES_SPR; py++) {
        float y = ((float)py + 0.5f) * k - 1.0f;
        for (int px = 0; px < ES_SPR; px++) {
            float x = ((float)px + 0.5f) * k - 1.0f;
            float d = ghost_sdf(x, y, skirt);
            float edge = smooth01((0.012f - d) / 0.024f);
            float I = 0;
            if (edge > 0) {
                /* translucent inside, the neon tube along the outline */
                float body = 0.26f + 0.66f * fexp(-d / 0.07f) + 0.10f * es_clampf(-y, 0, 0.5f);
                float hd = face_sdf(type, x, y);
                float hole = smooth01((0.010f - hd) / 0.020f);
                body = body * (1.0f - 0.94f * hole) + 0.30f * fexp(fabsf(hd) / 0.022f) * (1.0f - hole);
                I += body * edge;
            }
            if (edge < 1) {
                float dd = d > 0 ? d : 0;
                I += (0.50f * fexp(dd / 0.09f) + 0.16f * fexp(dd / 0.32f)) * (1.0f - edge);
            }
            /* the halo must reach black well inside the square */
            float win = smooth01((1.0f - sqrtf(x * x + y * y)) / 0.35f);
            I = (I - 0.035f) * win;
            int v = (int)(es_clampf(I, 0, 1) * 255.0f + 0.5f);
            dst[py * ES_SPR + px] = (uint8_t)v;
        }
    }
}

static void bake_nebula(es_art_t *a, int n, uint32_t *rng)
{
    uint8_t *dst = a->neb[n];
    const int S = ES_NEB_S;
    float bx[10], by[10], bs[10], bw[10];
    int nb = 7 + (int)(es_rand(rng) % 4);
    for (int i = 0; i < nb; i++) {
        float r = es_randr(rng, 0, 46), t = es_randr(rng, 0, 2 * ES_PI);
        bx[i] = S * 0.5f + r * cosf(t);
        by[i] = S * 0.5f + r * sinf(t) * 0.7f;
        bs[i] = es_randr(rng, 14, 38);
        bw[i] = es_randr(rng, 0.35f, 1.0f);
    }
    float *acc = (float *)es_malloc((size_t)S * S * sizeof(float));
    if (!acc) {
        memset(dst, 0, (size_t)S * S);
        return;
    }
    float peak = 1e-3f;
    for (int y = 0; y < S; y++)
        for (int x = 0; x < S; x++) {
            float s = 0;
            for (int i = 0; i < nb; i++) {
                float dx = (float)x - bx[i], dy = (float)y - by[i];
                s += bw[i] * fexp((dx * dx + dy * dy) / (2.0f * bs[i] * bs[i]));
            }
            float rx = ((float)x - S * 0.5f) / (S * 0.5f), ry = ((float)y - S * 0.5f) / (S * 0.5f);
            float r2 = rx * rx + ry * ry;
            float w = r2 >= 1 ? 0 : (1 - r2) * (1 - r2);
            /* a grain of dust in it */
            uint32_t h = (uint32_t)(x * 73856093u) ^ (uint32_t)(y * 19349663u) ^ (uint32_t)(n * 83492791u);
            h ^= h >> 13;
            h *= 0x5bd1e995u;
            float grain = 0.85f + 0.15f * (float)(h & 255) / 255.0f;
            s *= w * grain;
            acc[y * S + x] = s;
            if (s > peak) peak = s;
        }
    for (int y = 0; y < S; y++) {
        int first = S, last = 0;
        for (int x = 0; x < S; x++) {
            int v = (int)(acc[y * S + x] / peak * 255.0f);
            if (v > 255) v = 255;
            if (v < 6) v = 0;
            dst[y * S + x] = (uint8_t)v;
            if (v) {
                if (x < first) first = x;
                last = x + 1;
            }
        }
        a->neb_span[(n * S + y) * 2] = (int16_t)(first < last ? first : 0);
        a->neb_span[(n * S + y) * 2 + 1] = (int16_t)(first < last ? last : 0);
    }
    free(acc);
}

static void bake_reticle(es_art_t *a)
{
    const int S = ES_RET;
    for (int y = 0; y < S; y++)
        for (int x = 0; x < S; x++) {
            float dx = (float)x + 0.5f - S * 0.5f, dy = (float)y + 0.5f - S * 0.5f;
            float r = sqrtf(dx * dx + dy * dy);
            float ring = fexp(fabsf(r - 30.0f) / 1.1f) * 0.95f + fexp(fabsf(r - 30.0f) / 5.0f) * 0.18f;
            /* four ticks, outside */
            float t = 0;
            float ax = fabsf(dx), ay = fabsf(dy);
            if ((ax < 1.3f && ay > 39.0f && ay < 46.0f) || (ay < 1.3f && ax > 39.0f && ax < 46.0f)) t = 0.8f;
            float dot = fexp(r / 1.4f) * 0.9f;
            float I = ring + t + dot;
            a->ret[y * S + x] = (uint8_t)(es_clampf(I, 0, 1) * 255.0f);
        }
}

bool es_art_bake(es_art_t *a)
{
    exp_init();
    a->ok = false;
    for (int t = 0; t < GT_N; t++)
        for (int f = 0; f < ES_SKIRT; f++) {
            a->spr[t][f] = (uint8_t *)es_malloc((size_t)ES_SPR * ES_SPR);
            if (!a->spr[t][f]) return false;
            bake_ghost(a->spr[t][f], t, (float)f * (ES_PI * 0.5f));
        }
    for (int t = 0; t < GT_N; t++) lut_glow(a->lut[t], TYPE_RGB[t], 1.45f, 0.80f);

    static const struct { float az, el; uint32_t rgb; } NEB[ES_NEB] = {
        { 25, 12, 0x7A3CFF }, { 155, -8, 0x1FB5C8 }, { -95, 28, 0xD0309A }, { -35, -32, 0x3050FF }, { 85, 52, 0x2FC890 },
    };
    a->neb_span = (int16_t *)es_malloc((size_t)ES_NEB * ES_NEB_S * 2 * sizeof(int16_t));
    if (!a->neb_span) return false;
    uint32_t rng = 0xC0FFEE11u;
    for (int n = 0; n < ES_NEB; n++) {
        a->neb[n] = (uint8_t *)es_malloc((size_t)ES_NEB_S * ES_NEB_S);
        if (!a->neb[n]) return false;
        bake_nebula(a, n, &rng);
        a->neb_dir[n] = es_dir(NEB[n].az * ES_DEG, NEB[n].el * ES_DEG);
        lut_glow(a->neb_lut[n], NEB[n].rgb, 0.40f, 0.0f);
    }

    a->star = (es_v3 *)es_malloc(ES_STARS * sizeof(es_v3));
    a->star_b = (uint8_t *)es_malloc(ES_STARS);
    a->star_t = (uint8_t *)es_malloc(ES_STARS);
    if (!a->star || !a->star_b || !a->star_t) return false;
    rng = 0x5EED5EEDu;
    for (int i = 0; i < ES_STARS; i++) {
        float z = es_randr(&rng, -1, 1), p = es_randr(&rng, 0, 2 * ES_PI);
        float s = sqrtf(1 - z * z);
        a->star[i] = es_v3_make(s * cosf(p), s * sinf(p), z);
        float u = es_randf(&rng);
        a->star_b[i] = (uint8_t)(45 + (int)(210.0f * u * u * u));
        uint32_t k = es_rand(&rng) % 20;
        a->star_t[i] = (uint8_t)(k < 12 ? 0 : k < 17 ? 1 : 2);
    }
    lut_glow(a->star_lut[0], 0xFFFFFF, 1.0f, 0.0f);
    lut_glow(a->star_lut[1], 0xB0CCFF, 1.0f, 0.0f);
    lut_glow(a->star_lut[2], 0xFFD9A8, 1.0f, 0.0f);

    a->ret = (uint8_t *)es_malloc((size_t)ES_RET * ES_RET);
    if (!a->ret) return false;
    bake_reticle(a);
    lut_glow(a->ret_lut, 0xC8F4FF, 1.0f, 0.5f);
    a->ok = true;
    return true;
}

void es_mask_free(es_mask_t *m)
{
    free(m->a);
    m->a = NULL;
    m->w = m->h = 0;
}

void es_art_free(es_art_t *a)
{
    for (int t = 0; t < GT_N; t++)
        for (int f = 0; f < ES_SKIRT; f++) {
            free(a->spr[t][f]);
            a->spr[t][f] = NULL;
        }
    for (int n = 0; n < ES_NEB; n++) {
        free(a->neb[n]);
        a->neb[n] = NULL;
    }
    free(a->neb_span);
    free(a->star);
    free(a->star_b);
    free(a->star_t);
    free(a->ret);
    a->neb_span = NULL;
    a->star = NULL;
    a->star_b = a->star_t = a->ret = NULL;
    for (int i = 0; i < 10; i++) {
        es_mask_free(&a->d20[i]);
        es_mask_free(&a->d36[i]);
    }
    es_mask_free(&a->colon20);
    es_mask_free(&a->slash20);
    es_mask_free(&a->plus36);
    for (int i = 0; i < W_N; i++) es_mask_free(&a->word[i]);
    for (int i = 0; i < BN_N; i++) es_mask_free(&a->banner[i]);
    for (int i = 0; i < HN_N; i++) es_mask_free(&a->hint[i]);
}

/* -------------------------------------------------------------------------- */
/* Drawing                                                                     */
/* -------------------------------------------------------------------------- */

/* a square sprite of intensities, scaled, as light; vis of 256 */
static void blit_add(uint16_t *fb, const uint8_t *src, int sw, int sh, const uint16_t *lut, float cx, float cy,
                     float dw, float dh, int vis)
{
    if (dw < 1.0f || dh < 1.0f || vis <= 0) return;
    if (dw > 1200.0f || dh > 1200.0f) return;
    int w = (int)(dw + 0.5f), h = (int)(dh + 0.5f);
    int x0 = (int)floorf(cx - dw * 0.5f), y0 = (int)floorf(cy - dh * 0.5f);
    int xa = x0 < 0 ? 0 : x0, xb = x0 + w > ES_W ? ES_W : x0 + w;
    int ya = y0 < 0 ? 0 : y0, yb = y0 + h > ES_H ? ES_H : y0 + h;
    if (xa >= xb || ya >= yb) return;
    uint32_t stx = ((uint32_t)sw << 16) / (uint32_t)w, sty = ((uint32_t)sh << 16) / (uint32_t)h;
    if (vis > 256) vis = 256;
    for (int y = ya; y < yb; y++) {
        uint32_t sy = ((uint32_t)(y - y0) * sty) >> 16;
        if (sy >= (uint32_t)sh) sy = (uint32_t)sh - 1;
        const uint8_t *row = src + sy * (uint32_t)sw;
        uint16_t *d = fb + y * ES_W;
        uint32_t fx = (uint32_t)(xa - x0) * stx;
        if (vis == 256) {
            for (int x = xa; x < xb; x++, fx += stx) {
                unsigned s = row[fx >> 16];
                if (s) add_px(d + x, lut[s]);
            }
        } else {
            for (int x = xa; x < xb; x++, fx += stx) {
                unsigned s = row[fx >> 16];
                if (!s) continue;
                s = (s * (unsigned)vis) >> 8;
                if (s) add_px(d + x, lut[s]);
            }
        }
    }
}

static void draw_nebulae(const es_art_t *a, const es_view_t *v, uint16_t *fb)
{
    const int S = ES_NEB_S;
    for (int n = 0; n < ES_NEB; n++) {
        float sx, sy, z;
        if (!es_project(v, a->neb_dir[n], &sx, &sy, &z) || z < 0.35f) continue;
        int x0 = (int)sx - S / 2, y0 = (int)sy - S / 2;
        if (x0 >= ES_W || y0 >= ES_H || x0 + S <= 0 || y0 + S <= 0) continue;
        const uint8_t *src = a->neb[n];
        const uint16_t *lut = a->neb_lut[n];
        const int16_t *span = a->neb_span + n * S * 2;
        for (int y = 0; y < S; y++) {
            int Y = y0 + y;
            if (Y < 0 || Y >= ES_H) continue;
            int xa = span[y * 2], xb = span[y * 2 + 1];
            if (xa >= xb) continue;
            if (x0 + xa < 0) xa = -x0;
            if (x0 + xb > ES_W) xb = ES_W - x0;
            uint16_t *d = fb + Y * ES_W + x0;
            const uint8_t *row = src + y * S;
            for (int x = xa; x < xb; x++) {
                unsigned s = row[x];
                if (s) add_px(d + x, lut[s]);
            }
        }
    }
}

static void draw_stars(const es_art_t *a, const es_view_t *v, float time, uint16_t *fb)
{
    for (int i = 0; i < ES_STARS; i++) {
        es_v3 s = a->star[i];
        float z = es_dot(s, v->d);
        if (z < 0.55f) continue;
        float k = ES_FOCAL / z;
        int x = (int)((float)ES_CX + es_dot(s, v->r) * k);
        int y = (int)((float)ES_CY - es_dot(s, v->u) * k);
        if (x < 1 || x >= ES_W - 1 || y < 1 || y >= ES_H - 1) continue;
        int b = a->star_b[i];
        if ((i & 7) == 0) {
            /* some twinkle */
            float tw = 0.72f + 0.28f * sinf(time * (2.0f + (float)(i & 31) * 0.11f) + (float)i);
            b = (int)((float)b * tw);
        }
        const uint16_t *lut = a->star_lut[a->star_t[i]];
        uint16_t *p = fb + y * ES_W + x;
        add_px(p, lut[b]);
        if (b > 150) {
            uint16_t h = lut[b >> 2];
            add_px(p - 1, h);
            add_px(p + 1, h);
            add_px(p - ES_W, h);
            add_px(p + ES_W, h);
        }
    }
}

static float ghost_shown(const es_ghost_t *o)
{
    switch (o->state) {
    case GS_APPEAR: return es_clampf(o->t / 0.6f, 0, 1) * o->vis;
    case GS_LIVE: return o->vis;
    case GS_ESCAPE: return es_clampf(1.0f - o->t, 0, 1) * o->vis;
    case GS_CAUGHT: return 1.0f;
    default: return 0;
    }
}

static void draw_ghost(const es_art_t *a, const es_ghost_t *o, const es_view_t *v, uint16_t *fb)
{
    int frame = (int)(o->phase * 7.0f) & (ES_SKIRT - 1);
    const uint8_t *spr = a->spr[o->type][frame];
    const uint16_t *lut = a->lut[o->type];
    if (o->state == GS_CAUGHT) {
        /* swallowed by the reticle: a spiral in, shrinking */
        float k = es_clampf(o->t / 0.5f, 0, 1);
        float r = (1 - k) * (1 - k);
        float an = k * 2.6f, c = cosf(an), s = sinf(an);
        float x = (o->csx * c - o->csy * s) * r, y = (o->csx * s + o->csy * c) * r;
        float sz = o->cs * (1 - k) * (1 - k * 0.5f);
        blit_add(fb, spr, ES_SPR, ES_SPR, lut, ES_CX + x, ES_CY + y, sz, sz * (1 + k * 0.6f), 256);
        /* sparks pulled along */
        for (int i = 0; i < 7; i++) {
            float pa = (float)i * 0.8976f + k * 5.0f;
            float pr = o->cs * 0.55f * (1 - k);
            int px = (int)(ES_CX + x + cosf(pa) * pr), py = (int)(ES_CY + y + sinf(pa) * pr);
            if (px < 1 || px >= ES_W - 1 || py < 1 || py >= ES_H - 1) continue;
            uint16_t *p = fb + py * ES_W + px;
            add_px(p, lut[230]);
            add_px(p + 1, lut[160]);
            add_px(p + ES_W, lut[160]);
        }
        return;
    }
    float vis = ghost_shown(o);
    if (vis <= 0.01f) return;
    float sx, sy, z;
    if (!es_project(v, es_scale(o->dir, o->dist), &sx, &sy, &z)) return;
    float D = ES_FOCAL * o->size / z;
    float wob = sinf(o->phase * 2.1f) * 0.04f;
    sy += sinf(o->phase * 1.3f) * D * 0.05f;
    blit_add(fb, spr, ES_SPR, ES_SPR, lut, sx, sy, D * (1 + wob), D * (1 - wob), (int)(vis * 256.0f));
}

static void hline_add(uint16_t *fb, int x0, int x1, int y, uint16_t c)
{
    if (y < 0 || y >= ES_H) return;
    if (x0 > x1) {
        int t = x0;
        x0 = x1;
        x1 = t;
    }
    if (x0 < 0) x0 = 0;
    if (x1 >= ES_W) x1 = ES_W - 1;
    for (int x = x0; x <= x1; x++) add_px(fb + y * ES_W + x, c);
}

static void vline_add(uint16_t *fb, int x, int y0, int y1, uint16_t c)
{
    if (x < 0 || x >= ES_W) return;
    if (y0 > y1) {
        int t = y0;
        y0 = y1;
        y1 = t;
    }
    if (y0 < 0) y0 = 0;
    if (y1 >= ES_H) y1 = ES_H - 1;
    for (int y = y0; y <= y1; y++) add_px(fb + y * ES_W + x, c);
}

/* easy: four corners around the ghost the reticle holds */
static void draw_lock(const es_art_t *a, const es_game_t *g, const es_view_t *v, float time, uint16_t *fb)
{
    if (g->diff != ES_DIFF_EASY || g->lock < 0) return;
    const es_ghost_t *o = &g->g[g->lock];
    float sx, sy, z;
    if (!es_project(v, es_scale(o->dir, o->dist), &sx, &sy, &z)) return;
    float D = ES_FOCAL * o->size / z;
    int h = (int)(D * 0.34f);
    if (h < 26) h = 26;
    int L = h / 2;
    bool slipping = g->lock_grace < 0.69f;
    int lvl = slipping ? (int)(150 + 100 * sinf(time * 25.0f)) : 235;
    uint16_t c = a->lut[o->type][es_clampi(lvl, 40, 255)];
    int cx = (int)sx, cy = (int)sy;
    for (int t = 0; t < 2; t++) {
        int xl = cx - h - t, xr = cx + h + t, yt = cy - h - t, yb = cy + h + t;
        hline_add(fb, xl, xl + L, yt, c);
        vline_add(fb, xl, yt, yt + L, c);
        hline_add(fb, xr - L, xr, yt, c);
        vline_add(fb, xr, yt, yt + L, c);
        hline_add(fb, xl, xl + L, yb, c);
        vline_add(fb, xl, yb - L, yb, c);
        hline_add(fb, xr - L, xr, yb, c);
        vline_add(fb, xr, yb - L, yb, c);
    }
}

static void draw_reticle(const es_art_t *a, const es_game_t *g, uint16_t *fb)
{
    int held = g->diff == ES_DIFF_EASY ? g->lock : g->target;
    const uint16_t *lut = held >= 0 ? a->lut[g->g[held].type] : a->ret_lut;
    float gulp = g->gulp > 0 ? g->gulp : 0;
    float S = ES_RET * (1.0f + 0.45f * gulp);
    int vis = held >= 0 ? 256 : 190;
    if (gulp > 0) vis = 256;
    blit_add(fb, a->ret, ES_RET, ES_RET, lut, ES_CX, ES_CY, S, S, vis);
    if (gulp > 0.05f) blit_add(fb, a->ret, ES_RET, ES_RET, lut, ES_CX, ES_CY, S * 1.5f, S * 1.5f, (int)(gulp * 160));

    /* the charge: a ring of dots filling clockwise from the top */
    if (g->charge > 0.01f && held >= 0) {
        uint16_t c = lut[220];
        int n = (int)(g->charge * 200.0f);
        if (n > 200) n = 200;
        for (int i = 0; i <= n; i++) {
            float an = -ES_PI * 0.5f + (float)i * (2.0f * ES_PI / 200.0f);
            float r = i & 1 ? 35.0f : 36.5f;
            int x = (int)(ES_CX + cosf(an) * r), y = (int)(ES_CY + sinf(an) * r);
            if (x < 0 || x >= ES_W - 1 || y < 0 || y >= ES_H - 1) continue;
            uint16_t *p = fb + y * ES_W + x;
            add_px(p, c);
            add_px(p + 1, c);
            add_px(p + ES_W, c);
            add_px(p + ES_W + 1, c);
        }
    }
}

/* a filled triangle, as light */
static void tri_add(uint16_t *fb, float ax, float ay, float bx, float by, float cx, float cy, uint16_t c)
{
    int x0 = (int)floorf(fmin2(ax, fmin2(bx, cx))), x1 = (int)ceilf(fmax2(ax, fmax2(bx, cx)));
    int y0 = (int)floorf(fmin2(ay, fmin2(by, cy))), y1 = (int)ceilf(fmax2(ay, fmax2(by, cy)));
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > ES_W - 1) x1 = ES_W - 1;
    if (y1 > ES_H - 1) y1 = ES_H - 1;
    float area = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
    if (fabsf(area) < 1e-3f) return;
    float sg = area > 0 ? 1.0f : -1.0f;
    for (int y = y0; y <= y1; y++) {
        float py = (float)y + 0.5f;
        for (int x = x0; x <= x1; x++) {
            float px = (float)x + 0.5f;
            float w0 = ((bx - ax) * (py - ay) - (by - ay) * (px - ax)) * sg;
            float w1 = ((cx - bx) * (py - by) - (cy - by) * (px - bx)) * sg;
            float w2 = ((ax - cx) * (py - cy) - (ay - cy) * (px - cx)) * sg;
            if (w0 >= 0 && w1 >= 0 && w2 >= 0) add_px(fb + y * ES_W + x, c);
        }
    }
}

/* the arrow on the rim, at the ghost nearest to where the reticle points */
static void draw_arrow(const es_art_t *a, const es_game_t *g, const es_view_t *v, float time, uint16_t *fb)
{
    if (g->nearest < 0 || g->state != GM_PLAY) return;
    const es_ghost_t *o = &g->g[g->nearest];
    es_v3 p = o->dir;
    float sx, sy, z;
    if (es_project(v, p, &sx, &sy, &z) && sx > 30 && sx < ES_W - 30 && sy > 40 && sy < ES_H - 40) return;
    float x = es_dot(p, v->r), y = -es_dot(p, v->u);
    float l = sqrtf(x * x + y * y);
    if (l < 1e-3f) {
        x = 1;
        y = 0;
    } else {
        x /= l;
        y /= l;
    }
    float ex = ES_CX + x * 148.0f, ey = ES_CY + y * 186.0f;
    float nx = -y, ny = x;
    float pulse = 0.75f + 0.25f * sinf(time * (6.0f + 6.0f * (1.0f - g->nearest_ang / ES_PI)));
    const uint16_t *lut = a->lut[o->type];
    /* a dim, larger one behind: the glow */
    tri_add(fb, ex + x * 21, ey + y * 21, ex - x * 14 + nx * 13, ey - y * 14 + ny * 13, ex - x * 14 - nx * 13,
            ey - y * 14 - ny * 13, lut[(int)(70 * pulse)]);
    tri_add(fb, ex + x * 16, ey + y * 16, ex - x * 10 + nx * 8, ey - y * 10 + ny * 8, ex - x * 10 - nx * 8,
            ey - y * 10 - ny * 8, lut[(int)(240 * pulse)]);
}

/* -------------------------------------------------------------------------- */
/* Text                                                                        */
/* -------------------------------------------------------------------------- */

static void mask_draw(uint16_t *fb, const es_mask_t *m, int x, int y, uint16_t c, int alpha)
{
    if (!m->a || alpha <= 0) return;
    for (int j = 0; j < m->h; j++) {
        int Y = y + j;
        if (Y < 0 || Y >= ES_H) continue;
        const uint8_t *row = m->a + j * m->w;
        uint16_t *d = fb + Y * ES_W;
        for (int i = 0; i < m->w; i++) {
            int X = x + i;
            if (X < 0 || X >= ES_W) continue;
            int v = row[i];
            if (!v) continue;
            blend_px(d + X, c, (v * alpha) >> 8);
        }
    }
}

static int num_width(const es_mask_t *dig, int n)
{
    char s[12];
    int len = 0;
    if (n < 0) n = 0;
    do {
        s[len++] = (char)('0' + n % 10);
        n /= 10;
    } while (n && len < 10);
    int w = 0;
    for (int i = 0; i < len; i++) w += dig[s[i] - '0'].w - 2;
    return w;
}

static int num_draw(uint16_t *fb, const es_mask_t *dig, int n, int x, int y, uint16_t c, int alpha)
{
    char s[12];
    int len = 0;
    if (n < 0) n = 0;
    do {
        s[len++] = (char)('0' + n % 10);
        n /= 10;
    } while (n && len < 10);
    for (int i = len - 1; i >= 0; i--) {
        const es_mask_t *m = &dig[s[i] - '0'];
        mask_draw(fb, m, x, y, c, alpha);
        x += m->w - 2;
    }
    return x;
}

/* a word and a number, centred: "Nivel 3" */
static void word_num(uint16_t *fb, const es_mask_t *w, const es_mask_t *dig, int n, int cy, uint16_t c, int alpha)
{
    int gap = dig[0].w / 2;
    int tw = w->w + gap + num_width(dig, n);
    int x = ES_CX - tw / 2;
    int y = cy - w->h / 2;
    mask_draw(fb, w, x, y, c, alpha);
    num_draw(fb, dig, n, x + w->w + gap, cy - dig[0].h / 2, c, alpha);
}

static void centred(uint16_t *fb, const es_mask_t *m, int cy, uint16_t c, int alpha)
{
    mask_draw(fb, m, ES_CX - m->w / 2, cy - m->h / 2, c, alpha);
}

static int fade(float t, float len)
{
    if (t < 0 || t > len) return 0;
    float a = es_clampf(t / 0.25f, 0, 1) * es_clampf((len - t) / 0.4f, 0, 1);
    return (int)(a * 256.0f);
}

static uint16_t hex565(uint32_t rgb)
{
    return rgb565((float)((rgb >> 16) & 255) / 255.0f, (float)((rgb >> 8) & 255) / 255.0f,
                  (float)(rgb & 255) / 255.0f);
}

static void draw_hud(const es_art_t *a, const es_game_t *g, float time, uint16_t *fb)
{
    const uint16_t white = hex565(0xE8F6FF), dim = hex565(0x7C8CA0);
    const uint8_t *mini = a->spr[GT_COMMON][0];

    /* pause, top centre: two bars */
    for (int y = 30; y < 46; y++)
        for (int x = 0; x < 4; x++) {
            blend_px(fb + y * ES_W + 177 + x, dim, 200);
            blend_px(fb + y * ES_W + 187 + x, dim, 200);
        }

    if (g->kind == ES_KIND_LEVELS) {
        int s = (int)ceilf(g->time_left);
        if (s < 0) s = 0;
        bool hurry = s <= 10 && g->state == GM_PLAY;
        uint16_t tc = hurry ? hex565((int)(time * 4) & 1 ? 0xFF5A4A : 0xFFB0A0) : white;
        int m = s / 60, sec = s % 60;
        int w = num_width(a->d20, m) + a->colon20.w - 2 + num_width(a->d20, sec / 10) + num_width(a->d20, sec % 10);
        int x = 100 - w / 2, y = 26;
        x = num_draw(fb, a->d20, m, x, y, tc, 256);
        mask_draw(fb, &a->colon20, x, y, tc, 256);
        x += a->colon20.w - 2;
        x = num_draw(fb, a->d20, sec / 10, x, y, tc, 256);
        num_draw(fb, a->d20, sec % 10, x, y, tc, 256);

        int have = g->caught_round > g->quota ? g->quota : g->caught_round;
        w = 24 + num_width(a->d20, have) + a->slash20.w - 2 + num_width(a->d20, g->quota);
        x = 270 - w / 2;
        blit_add(fb, mini, ES_SPR, ES_SPR, a->lut[GT_COMMON], (float)x + 9, (float)y + 12, 30, 30, 256);
        x += 24;
        x = num_draw(fb, a->d20, have, x, y, white, 256);
        mask_draw(fb, &a->slash20, x, y, dim, 256);
        x += a->slash20.w - 2;
        num_draw(fb, a->d20, g->quota, x, y, dim, 256);
    } else {
        int w = 24 + num_width(a->d20, g->caught_total);
        int x = 100 - w / 2, y = 26;
        blit_add(fb, mini, ES_SPR, ES_SPR, a->lut[GT_COMMON], (float)x + 9, (float)y + 12, 30, 30, 256);
        num_draw(fb, a->d20, g->caught_total, x + 24, y, white, 256);
        /* the escapes left: little ghosts, dark once gone */
        int left = g->escapes_max - g->escaped;
        for (int i = 0; i < g->escapes_max; i++) {
            float gx = 230.0f + (float)i * 19.0f;
            blit_add(fb, mini, ES_SPR, ES_SPR, a->lut[GT_SHY], gx, 38, 26, 26, i < left ? 256 : 50);
        }
    }

    /* the banner, above the reticle */
    uint16_t bc = white;
    float blen = 2.4f;
    if (g->banner == BN_BIG) bc = hex565(0xFFB070);
    if (g->banner == BN_TIMEUP || g->banner == BN_TOOMANY) {
        bc = hex565(0xFF7A6A);
        blen = 9.0f;
    }
    if (g->banner == BN_CLEAR) {
        bc = hex565(0xB8FF9A);
        blen = 3.0f;
    }
    int al = fade(g->banner_t, blen);
    if (al > 0) {
        switch (g->banner) {
        case BN_LEVEL:
            word_num(fb, &a->word[W_LEVEL], a->d36, g->banner_n, 116, bc, al);
            word_num(fb, &a->word[W_CATCH], a->d20, g->quota, 160, hex565(0xA8C8E0), al);
            break;
        case BN_WAVE:
            word_num(fb, &a->word[W_WAVE], a->d36, g->banner_n, 116, bc, al);
            break;
        case BN_CLEAR:
            centred(fb, &a->banner[BN_CLEAR], 116, bc, al);
            if (g->banner_n > 0) {
                int w = a->plus36.w - 2 + num_width(a->d36, g->banner_n);
                int x = ES_CX - w / 2;
                mask_draw(fb, &a->plus36, x, 140, hex565(0xFFE08A), al);
                num_draw(fb, a->d36, g->banner_n, x + a->plus36.w - 2, 140, hex565(0xFFE08A), al);
            }
            break;
        default:
            if (g->banner > BN_NONE && g->banner < BN_N) centred(fb, &a->banner[g->banner], 116, bc, al);
            break;
        }
    }

    /* the hint, under it */
    if (g->hint > HN_NONE && g->hint < HN_N) {
        float hl = g->hint == HN_RECENTER || g->hint == HN_ESCAPED ? 1.4f : 3.2f;
        int ah = fade(g->hint_t, hl);
        uint16_t hc = g->hint == HN_ESCAPED ? hex565(0xFF9A8A) : hex565(0xC8E4F4);
        if (ah > 0) centred(fb, &a->hint[g->hint], 300, hc, ah);
    }
}

/* -------------------------------------------------------------------------- */
/* The frame                                                                   */
/* -------------------------------------------------------------------------- */

void es_render(const es_art_t *a, const es_game_t *g, const es_view_t *v, const es_frame_opts_t *o, uint16_t *fb)
{
    memset(fb, 0, (size_t)ES_W * ES_H * 2);
    draw_nebulae(a, v, fb);
    draw_stars(a, v, o->time, fb);

    /* far to near */
    int idx[ES_MAX_GHOSTS], n = 0;
    for (int i = 0; i < ES_MAX_GHOSTS; i++)
        if (g->g[i].state != GS_OFF) idx[n++] = i;
    for (int i = 1; i < n; i++) {
        int k = idx[i], j = i - 1;
        while (j >= 0 && g->g[idx[j]].dist < g->g[k].dist) {
            idx[j + 1] = idx[j];
            j--;
        }
        idx[j + 1] = k;
    }
    for (int i = 0; i < n; i++)
        if (g->g[idx[i]].state != GS_CAUGHT) draw_ghost(a, &g->g[idx[i]], v, fb);

    if (o->hud) draw_lock(a, g, v, o->time, fb);
    if (o->reticle) draw_reticle(a, g, fb);
    /* the swallowed ones over the reticle */
    for (int i = 0; i < n; i++)
        if (g->g[idx[i]].state == GS_CAUGHT) draw_ghost(a, &g->g[idx[i]], v, fb);
    if (o->hud) {
        draw_arrow(a, g, v, o->time, fb);
        draw_hud(a, g, o->time, fb);
    }
}
