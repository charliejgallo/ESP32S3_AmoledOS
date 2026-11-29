/*
 * GECKO - the prototype's worlds, made in code (see gk_tex.h)
 *
 * Each world's 256 colours are four ramps of 64 levels, dark to light:
 * 0 the paving, 1 the curbs and walls, 2 the ground below, 3 an accent (the
 * corners' mosaic, moss, gold). Textures are levels within ramps, so mips
 * average levels and keep the ramp most of the block is in.
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
#include "gk_tex.h"
#include "gk_pak.h"

#include <stdio.h>

#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint32_t ramp[4][3];
    uint32_t sky_top, sky_hor, hill_far, hill_near;
    float    fog0, fog1, gfog0, gfog1;
} theme_def_t;

static const theme_def_t s_def[TH_N] = {
    [TH_JUNGLE] = {
        { { 0x231E14, 0x6E6450, 0xC4B898 }, { 0x1A2014, 0x56603E, 0xA0A878 },
          { 0x06180A, 0x285E24, 0x86BC4C }, { 0x183A10, 0x4C8C2A, 0xB8E070 } },
        0x2E6CB8, 0xB4D4C4, 0x7FA898, 0x4E7A5C, 24.0f, 92.0f, 16.0f, 110.0f },
    [TH_TEMPLE] = {
        { { 0x24222A, 0x726A78, 0xCCC4CE }, { 0x1A1820, 0x58506A, 0xA098B0 },
          { 0x030408, 0x141A30, 0x46567C }, { 0x3A1610, 0xAA5430, 0xF6BE80 } },
        0x160E2C, 0x86688E, 0x6A5478, 0x3E3050, 20.0f, 80.0f, 10.0f, 90.0f },
    [TH_DESERT] = {
        { { 0x46301C, 0xAA8456, 0xEED4A4 }, { 0x362414, 0x8E643C, 0xD4AA7C },
          { 0x553616, 0xC28C46, 0xF6D494 }, { 0x1C2C3C, 0x36749C, 0x9CDCEE } },
        0x2464B8, 0xECD6AE, 0xD0A878, 0xA87850, 28.0f, 100.0f, 20.0f, 120.0f },
};

static inline uint8_t ix(int ramp, int lvl)
{
    if (lvl < 0) lvl = 0;
    if (lvl > 63) lvl = 63;
    return (uint8_t)(ramp * 64 + lvl);
}

/* a small hash noise, tileable on a lattice of 'per' cells */
static uint32_t hash2(int x, int y, uint32_t seed)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
static float vnoise(float x, float y, int per, uint32_t seed)
{
    int x0 = (int)floorf(x), y0 = (int)floorf(y);
    float fx = x - (float)x0, fy = y - (float)y0;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    int xa = ((x0 % per) + per) % per, xb = (xa + 1) % per;
    int ya = ((y0 % per) + per) % per, yb = (ya + 1) % per;
    float a = (float)(hash2(xa, ya, seed) & 1023) / 1023.0f, b = (float)(hash2(xb, ya, seed) & 1023) / 1023.0f;
    float c = (float)(hash2(xa, yb, seed) & 1023) / 1023.0f, d = (float)(hash2(xb, yb, seed) & 1023) / 1023.0f;
    return (a + (b - a) * fx) * (1 - fy) + (c + (d - c) * fx) * fy;
}
static float fbm(float x, float y, int per, uint32_t seed)
{
    float v = 0, amp = 0.5f;
    for (int o = 0; o < 4; o++) {
        v += vnoise(x, y, per, seed + (uint32_t)o * 17u) * amp;
        x *= 2;
        y *= 2;
        per *= 2;
        amp *= 0.5f;
    }
    return v;
}

static uint8_t *mip_down(const uint8_t *src, int n)
{
    int h = n / 2;
    uint8_t *d = (uint8_t *)gk_malloc((size_t)h * h);
    if (!d) return NULL;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < h; x++) {
            uint8_t p[4] = { src[(2 * y) * n + 2 * x], src[(2 * y) * n + 2 * x + 1],
                             src[(2 * y + 1) * n + 2 * x], src[(2 * y + 1) * n + 2 * x + 1] };
            int cnt[4] = { 0, 0, 0, 0 };
            for (int k = 0; k < 4; k++) cnt[p[k] >> 6]++;
            int r = 0;
            for (int k = 1; k < 4; k++) if (cnt[k] > cnt[r]) r = k;
            int sum = 0;
            for (int k = 0; k < 4; k++) sum += p[k] & 63;
            d[y * h + x] = ix(r, (sum + 2) / 4);
        }
    }
    return d;
}

static bool mips(uint8_t **lv, int n)
{
    for (int m = 1; m < GK_MIPS; m++) {
        lv[m] = mip_down(lv[m - 1], n >> (m - 1));
        if (!lv[m]) return false;
    }
    return true;
}

/* flagstones of 0.6 m, one per cell, a bevel lit from the top left */
static void tex_pave(uint8_t *t, int th)
{
    uint32_t seed = 101u + (uint32_t)th;
    for (int y = 0; y < GK_TEX; y++) {
        for (int x = 0; x < GK_TEX; x++) {
            int sx = x & 63, sy = y & 63, stone = (x >> 6) + (y >> 6) * 2;
            int base = 30 + (int)(hash2(stone, th, seed) % 12);
            float n = fbm((float)x / 16.0f, (float)y / 16.0f, 8, seed);
            int lvl = base + (int)((n - 0.5f) * 18.0f);
            int e = sx < sy ? sx : sy, e2 = (63 - sx) < (63 - sy) ? 63 - sx : 63 - sy;
            if (e < 3 || e2 < 2) lvl = 8;               /* the joint   */
            else if (e < 6) lvl += 8;                   /* lit bevel   */
            else if (e2 < 5) lvl -= 8;                  /* shaded one  */
            uint8_t c = ix(0, lvl);
            if (th == TH_JUNGLE && n > 0.62f && e >= 3) c = ix(3, 18 + (int)(n * 30));
            if (th == TH_DESERT && fbm((float)x / 9.0f + 3, (float)y / 9.0f, 14, seed + 9) > 0.66f) c = ix(2, 50);
            t[y * GK_TEX + x] = c;
        }
    }
}

/* the curb: a raised rim of long blocks along the run, the same in each
 * half so it reads as an edge on either side */
static void tex_curb(uint8_t *t, int th, bool ew)
{
    uint32_t seed = 202u + (uint32_t)th;
    for (int y = 0; y < GK_TEX; y++) {
        for (int x = 0; x < GK_TEX; x++) {
            int a = ew ? y : x, along = ew ? x : y;     /* across, along the run */
            int ac = a & 63, block = along / 43;
            int base = 36 + (int)(hash2(block, a >> 6, seed) % 10);
            float n = fbm((float)x / 12.0f, (float)y / 12.0f, 10, seed);
            int lvl = base + (int)((n - 0.5f) * 14.0f);
            int dj = along % 43;
            if (dj < 2) lvl = 10;
            if (ac < 6 || ac > 57) lvl = 14 + (ac < 6 ? ac : 63 - ac) * 2;      /* its sides go down */
            else if (ac < 12) lvl += 10;
            uint8_t c = ix(1, lvl);
            if (th == TH_JUNGLE && n > 0.64f && ac >= 6 && ac <= 57) c = ix(3, 20 + (int)(n * 24));
            t[y * GK_TEX + x] = c;
        }
    }
}

/* the corner's square: a mosaic of diamonds */
static void tex_junc(uint8_t *t, int th)
{
    uint32_t seed = 303u + (uint32_t)th;
    for (int y = 0; y < GK_TEX; y++) {
        for (int x = 0; x < GK_TEX; x++) {
            int dx = abs((x & 63) - 32), dy = abs((y & 63) - 32);
            int dia = dx + dy;
            float n = fbm((float)x / 10.0f, (float)y / 10.0f, 13, seed);
            uint8_t c;
            if (dia < 22) c = ix(3, 30 + (int)((n - 0.5f) * 16) + (dia < 12 ? 10 : 0));
            else if (dia < 26) c = ix(0, 10);
            else c = ix(0, 34 + (int)((n - 0.5f) * 14));
            if (((x & 63) < 2) || ((y & 63) < 2)) c = ix(0, 9);
            t[y * GK_TEX + x] = c;
        }
    }
}

/* the side walls: courses of ashlar, running bond */
static void tex_face(uint8_t *t, int th)
{
    uint32_t seed = 404u + (uint32_t)th;
    for (int y = 0; y < GK_TEX; y++) {
        int course = y / 32, cy = y % 32;
        for (int x = 0; x < GK_TEX; x++) {
            int xs = (x + (course & 1) * 32) & 127, block = xs / 64, cx = xs % 64;
            int base = 28 + (int)(hash2(block + course * 7, th, seed) % 12);
            float n = fbm((float)x / 14.0f, (float)y / 14.0f, 9, seed);
            int lvl = base + (int)((n - 0.5f) * 16.0f);
            if (cy < 2 || cx < 2) lvl = 7;
            else if (cy < 5) lvl += 7;
            uint8_t c = ix(1, lvl);
            if (th == TH_JUNGLE && fbm((float)x / 20.0f, (float)y / 6.0f, 6, seed + 5) > 0.6f) c = ix(3, 14 + (int)(n * 30));
            t[y * GK_TEX + x] = c;
        }
    }
}

static void tex_ground(uint8_t *t, int th)
{
    uint32_t seed = 505u + (uint32_t)th;
    for (int y = 0; y < GK_GROUND; y++) {
        for (int x = 0; x < GK_GROUND; x++) {
            float fx = (float)x / 32.0f, fy = (float)y / 32.0f;
            uint8_t c;
            if (th == TH_JUNGLE) {
                /* the canopy: crowns of trees, lit tops, dark gaps */
                float n = fbm(fx, fy, 8, seed);
                float m = fbm(fx * 2.0f + 5, fy * 2.0f, 16, seed + 3);
                int lvl = (int)(n * 70.0f - 6.0f + (m - 0.5f) * 26.0f);
                c = ix(2, lvl);
            } else if (th == TH_TEMPLE) {
                /* the abyss: dark, with mist drifting in it */
                float n = fbm(fx * 0.8f, fy * 0.8f, 6, seed);
                int lvl = (int)(4 + n * n * 46.0f);
                c = ix(2, lvl);
            } else {
                /* dunes: ripples across, slow swells */
                float n = fbm(fx * 0.5f, fy * 0.5f, 4, seed);
                float r = sinf(((float)x * 0.35f + (float)y * 0.12f) + n * 9.0f);
                int lvl = (int)(26 + n * 26.0f + r * 6.0f);
                c = ix(2, lvl);
            }
            t[y * GK_GROUND + x] = c;
        }
    }
}

static uint32_t mix(uint32_t a, uint32_t b, int k)   /* k 0..256 */
{
    int ar = (int)(a >> 16) & 255, ag = (int)(a >> 8) & 255, ab = (int)a & 255;
    int br = (int)(b >> 16) & 255, bg = (int)(b >> 8) & 255, bb = (int)b & 255;
    return (uint32_t)(((ar + ((br - ar) * k >> 8)) << 16) | ((ag + ((bg - ag) * k >> 8)) << 8) | (ab + ((bb - ab) * k >> 8)));
}

static void make_pal_base(gk_theme_t *t, const theme_def_t *d, const uint32_t *base);

static void make_pal(gk_theme_t *t, const theme_def_t *d)
{
    uint32_t base[256];
    for (int r = 0; r < 4; r++) {
        for (int l = 0; l < 64; l++) {
            uint32_t c = l < 32 ? mix(d->ramp[r][0], d->ramp[r][1], l * 256 / 32)
                                : mix(d->ramp[r][1], d->ramp[r][2], (l - 32) * 256 / 31);
            base[r * 64 + l] = c;
        }
    }
    make_pal_base(t, d, base);
}

/* the palette through the fog's steps, and darker for the walls going down */
static void make_pal_base(gk_theme_t *t, const theme_def_t *d, const uint32_t *base)
{
    static const int dark[GK_SHADES] = { 0, 70, 120, 160, 196 };
    for (int sh = 0; sh < GK_SHADES; sh++) {
        for (int f = 0; f < GK_FOG; f++) {
            int k = f * 256 / (GK_FOG - 1);
            for (int i = 0; i < 256; i++) {
                uint32_t c = mix(base[i], 0x000000, dark[sh]);
                c = mix(c, d->sky_hor, k);
                t->pal[(sh * GK_FOG + f) * 256 + i] = gk_hex(c);
            }
        }
    }
}

static void make_hills(gk_theme_t *t, int th)
{
    uint32_t seed = 606u + (uint32_t)th;
    for (int x = 0; x < GK_SKY_W; x++) {
        float fx = (float)x / 64.0f;
        float far = fbm(fx, 0.5f, 16, seed);
        float near = fbm(fx * 1.7f, 3.5f, 27, seed + 7);
        int hf, hn;
        if (th == TH_DESERT) {
            /* mesas: flat tops */
            hf = (int)(far * 40.0f);
            hf = hf > 22 ? 26 + (hf - 22) / 4 : hf / 2;
            hn = (int)(near * 26.0f) - 6;
        } else if (th == TH_TEMPLE) {
            hf = (int)(far * far * 70.0f);
            hn = (int)(near * 30.0f) - 8;
            if ((x / 37) % 5 == 0 && (x % 37) < 6) hn += 26;     /* far towers */
        } else {
            hf = (int)(far * 44.0f) + 4;
            hn = (int)(near * 24.0f);
        }
        t->hills[x] = (uint8_t)(hf < 0 ? 0 : hf > 120 ? 120 : hf);
        t->hills[GK_SKY_W + x] = (uint8_t)(hn < 0 ? 0 : hn > 120 ? 120 : hn);
    }
}

/* a sprite from a function of (u, v) in 0..1 giving ARGB */
typedef uint32_t (*paint_fn)(float u, float v, uint32_t seed);

static bool make_sprite(gk_mip_t *m, int w, int h, paint_fn fn, uint32_t seed, float height_m)
{
    gk_sprite_t s;
    memset(&s, 0, sizeof s);
    s.px = (uint16_t *)gk_malloc((size_t)w * h * 2);
    s.a = (uint8_t *)gk_malloc((size_t)w * h);
    if (!s.px || !s.a) {
        free(s.px);
        free(s.a);
        return false;
    }
    s.w = (int16_t)w;
    s.h = (int16_t)h;
    s.ox = (int16_t)(w / 2);
    s.oy = (int16_t)(h - 1);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            uint32_t c = fn(((float)x + 0.5f) / (float)w, ((float)y + 0.5f) / (float)h, seed);
            s.px[y * w + x] = gk_hex(c & 0xFFFFFF);
            s.a[y * w + x] = (uint8_t)(c >> 24);
        }
    }
    bool ok = gk_mip_build(m, &s);
    m->ppm = (float)h / height_m;
    return ok;
}

static uint32_t argb(int a, uint32_t rgb) { return ((uint32_t)a << 24) | rgb; }

/* the jungle's giant: a trunk with buttresses, a crown on top */
static uint32_t paint_tree(float u, float v, uint32_t seed)
{
    float cx = u - 0.5f;
    float crown_y = 0.16f;
    float n = fbm(u * 6.0f, v * 12.0f, 64, seed);
    float r = sqrtf(cx * cx * 1.2f + (v - crown_y) * (v - crown_y) * 6.0f);
    if (r < 0.42f + (n - 0.5f) * 0.18f) {
        float lit = 0.55f + (0.5f - cx) * 0.4f - (v - crown_y) * 1.6f + (n - 0.5f) * 0.8f;
        int k = (int)(lit * 256);
        k = k < 0 ? 0 : k > 256 ? 256 : k;
        return argb(255, mix(0x123A14, 0x6EAA3A, k));
    }
    float tw = 0.09f + (v > 0.85f ? (v - 0.85f) * 1.4f : 0.0f);
    if (v > crown_y && fabsf(cx) < tw) {
        int k = (int)((0.6f - cx / tw * 0.4f + (n - 0.5f) * 0.4f) * 256);
        k = k < 0 ? 0 : k > 256 ? 256 : k;
        return argb(255, mix(0x2A1C10, 0x7A6040, k));
    }
    return 0;
}

/* the temple's pillar, standing from the abyss, a capital, a broken top */
static uint32_t paint_pillar(float u, float v, uint32_t seed)
{
    float cx = u - 0.5f;
    float n = fbm(u * 8.0f, v * 30.0f, 64, seed);
    float top = 0.04f + (cx > 0 ? cx * 0.25f : 0.0f) + (n - 0.5f) * 0.03f;
    if (v < top) return 0;
    float w = 0.30f;
    if (v > 0.06f && v < 0.10f) w = 0.42f;
    if (fabsf(cx) > w) return 0;
    float flute = 0.85f + 0.15f * cosf(cx / w * 3.14159f * 7.0f);
    float lit = (0.62f - cx / w * 0.34f) * flute + (n - 0.5f) * 0.25f;
    if (v > 0.06f && v < 0.10f) lit += 0.15f;
    int k = (int)(lit * 256);
    k = k < 0 ? 0 : k > 256 ? 256 : k;
    return argb(255, mix(0x241E2C, 0xB4A8B8, k));
}

/* the desert's spire: a rock tower in red bands */
static uint32_t paint_spire(float u, float v, uint32_t seed)
{
    float cx = u - 0.5f;
    float n = fbm(u * 5.0f, v * 18.0f, 64, seed);
    float w = 0.16f + v * 0.30f + (n - 0.5f) * 0.10f;
    if (v < 0.06f + (n - 0.5f) * 0.05f || fabsf(cx) > w) return 0;
    float band = 0.5f + 0.5f * sinf(v * 60.0f + n * 4.0f);
    float lit = 0.6f - cx / w * 0.35f + band * 0.12f + (n - 0.5f) * 0.3f;
    int k = (int)(lit * 256);
    k = k < 0 ? 0 : k > 256 ? 256 : k;
    return argb(255, mix(0x4A2414, 0xE0906A, k));
}

bool gk_tex_make(gk_theme_t *t, int th)
{
    memset(t, 0, sizeof *t);
    const theme_def_t *d = &s_def[th];
    t->sky_top = d->sky_top;
    t->sky_hor = d->sky_hor;
    t->hill_far = d->hill_far;
    t->hill_near = d->hill_near;
    t->fog0 = d->fog0;
    t->fog1 = d->fog1;
    t->gfog0 = d->gfog0;
    t->gfog1 = d->gfog1;
    t->pal = (uint16_t *)gk_malloc(GK_SHADES * GK_FOG * 256 * 2);
    t->hills = (uint8_t *)gk_malloc(2 * GK_SKY_W);
    if (!t->pal || !t->hills) return false;
    make_pal(t, d);
    make_hills(t, th);
    for (int c = 1; c < CL_N; c++) {
        t->tex[c][0] = (uint8_t *)gk_malloc(GK_TEX * GK_TEX);
        if (!t->tex[c][0]) return false;
        switch (c) {
        case CL_PAVE: tex_pave(t->tex[c][0], th); break;
        case CL_CURB_NS: tex_curb(t->tex[c][0], th, false); break;
        case CL_CURB_EW: tex_curb(t->tex[c][0], th, true); break;
        default: tex_junc(t->tex[c][0], th); break;
        }
        if (!mips(t->tex[c], GK_TEX)) return false;
    }
    t->face[0] = (uint8_t *)gk_malloc(GK_TEX * GK_TEX);
    t->ground[0] = (uint8_t *)gk_malloc(GK_GROUND * GK_GROUND);
    if (!t->face[0] || !t->ground[0]) return false;
    tex_face(t->face[0], th);
    tex_ground(t->ground[0], th);
    if (!mips(t->face, GK_TEX) || !mips(t->ground, GK_GROUND)) return false;
    static const paint_fn fns[TH_N] = { paint_tree, paint_pillar, paint_spire };
    static const float hts[TH_N] = { 25.0f, 23.0f, 21.0f };
    for (int k = 0; k < GK_SCENERY; k++) {
        float hm = hts[th] * (0.85f + 0.15f * (float)k);
        t->scen_h[k] = hm;
        if (!make_sprite(&t->scenery[k], 48, 192, fns[th], 700u + (uint32_t)(th * 3 + k), hm)) return false;
    }
    t->ok = true;
    return true;
}

/* ---------------------------------------------------------------------------
 * The worlds from gecko.pak (tools/pack_assets.py)
 * ------------------------------------------------------------------------- */

static const char *const s_theme_key[TH_N] = { "jungle", "temple", "desert" };

static void *load_named(const char *name, uint16_t *w, uint16_t *h, const gk_pak_entry_t **out)
{
    const gk_pak_entry_t *e = gk_pak_find(name);
    if (out) *out = e;
    if (!e) return NULL;
    if (w) *w = e->w;
    if (h) *h = e->h;
    return gk_pak_load(e);
}

/* a sprite entry (RGB565 little-endian + alpha) into mips, panel order */
static bool load_sprite_mip(gk_mip_t *m, const char *name)
{
    const gk_pak_entry_t *e;
    uint16_t w, h;
    uint8_t *raw = (uint8_t *)load_named(name, &w, &h, &e);
    if (!raw) return false;
    gk_sprite_t s;
    memset(&s, 0, sizeof s);
    s.px = (uint16_t *)gk_malloc((size_t)w * h * 2);
    s.a = (uint8_t *)gk_malloc((size_t)w * h);
    if (!s.px || !s.a) {
        free(s.px);
        free(s.a);
        free(raw);
        return false;
    }
    for (int i = 0; i < w * h; i++) {
        uint16_t c = (uint16_t)(raw[i * 3] | (raw[i * 3 + 1] << 8));
        s.px[i] = gk_swap(c);
        s.a[i] = raw[i * 3 + 2];
    }
    free(raw);
    s.w = (int16_t)w;
    s.h = (int16_t)h;
    s.ox = e->ax;
    s.oy = e->ay;
    bool ok = gk_mip_build(m, &s);
    m->ppm = (float)(e->extra ? e->extra : 64);
    return ok;
}

bool gk_tex_load(gk_theme_t *t, int th)
{
    char nm[32];
    snprintf(nm, sizeof nm, "%s_pal", s_theme_key[th]);
    uint8_t *pal = (uint8_t *)load_named(nm, NULL, NULL, NULL);
    if (!pal) return false;
    memset(t, 0, sizeof *t);
    const theme_def_t *d = &s_def[th];
    t->sky_top = d->sky_top;
    t->sky_hor = d->sky_hor;
    t->hill_far = d->hill_far;
    t->hill_near = d->hill_near;
    t->fog0 = d->fog0;
    t->fog1 = d->fog1;
    t->gfog0 = d->gfog0;
    t->gfog1 = d->gfog1;
    uint32_t base[256];
    for (int i = 0; i < 256; i++) base[i] = ((uint32_t)pal[i * 3] << 16) | ((uint32_t)pal[i * 3 + 1] << 8) | pal[i * 3 + 2];
    free(pal);
    t->pal = (uint16_t *)gk_malloc(GK_SHADES * GK_FOG * 256 * 2);
    if (!t->pal) return false;
    make_pal_base(t, d, base);
    static const char *const key[CL_N] = { NULL, "t1", "t2", "t3", "t4" };
    for (int c = 1; c < CL_N; c++) {
        for (int m = 0; m < GK_MIPS; m++) {
            snprintf(nm, sizeof nm, "%s_%s_%d", s_theme_key[th], key[c], m);
            if (!(t->tex[c][m] = (uint8_t *)load_named(nm, NULL, NULL, NULL))) return false;
        }
    }
    for (int m = 0; m < GK_MIPS; m++) {
        snprintf(nm, sizeof nm, "%s_face_%d", s_theme_key[th], m);
        if (!(t->face[m] = (uint8_t *)load_named(nm, NULL, NULL, NULL))) return false;
        snprintf(nm, sizeof nm, "%s_ground_%d", s_theme_key[th], m);
        if (!(t->ground[m] = (uint8_t *)load_named(nm, NULL, NULL, NULL))) return false;
    }
    uint16_t pw = 0, ph = 0;
    snprintf(nm, sizeof nm, "%s_pano", s_theme_key[th]);
    t->pano = (uint8_t *)load_named(nm, &pw, &ph, NULL);
    snprintf(nm, sizeof nm, "%s_ppal", s_theme_key[th]);
    uint8_t *pp = (uint8_t *)load_named(nm, NULL, NULL, NULL);
    if (t->pano && pp) {
        t->pano_w = (int16_t)pw;
        t->pano_h = (int16_t)ph;
        for (int i = 0; i < 256; i++) {
            /* the horizon goes a little into the haze, like the rest */
            uint32_t c = ((uint32_t)pp[i * 3] << 16) | ((uint32_t)pp[i * 3 + 1] << 8) | pp[i * 3 + 2];
            t->pano_pal[i] = gk_hex(mix(c, d->sky_hor, 40));
        }
    } else {
        free(t->pano);
        t->pano = NULL;
    }
    free(pp);
    static const char *const scen[GK_SCENERY] = { "scen0", "scen1", "scen2" };
    for (int k = 0; k < GK_SCENERY; k++) {
        snprintf(nm, sizeof nm, "%s_%s", s_theme_key[th], scen[k]);
        if (!load_sprite_mip(&t->scenery[k], nm)) return false;
        t->scen_h[k] = (float)t->scenery[k].lv[0].h / t->scenery[k].ppm;
    }
    static const char *const ob[GK_OBST] = { "ob_log", "ob_rock", "ob_beam", "ob_block" };
    for (int k = 0; k < GK_OBST; k++) {
        snprintf(nm, sizeof nm, "%s_%s", s_theme_key[th], ob[k]);
        load_sprite_mip(&t->ob[k], nm);         /* missing: drawn as boxes */
    }
    t->from_pak = true;
    t->ok = true;
    return true;
}

bool gk_coins_load(gk_coins_t *c)
{
    memset(c, 0, sizeof *c);
    for (int i = 0; i < 8; i++) {
        char nm[16];
        snprintf(nm, sizeof nm, "coin%d", i);
        if (!load_sprite_mip(&c->f[i], nm)) {
            gk_coins_free(c);
            return false;
        }
    }
    c->ok = true;
    return true;
}

void gk_coins_free(gk_coins_t *c)
{
    for (int i = 0; i < 8; i++) gk_mip_free(&c->f[i]);
    memset(c, 0, sizeof *c);
}

void gk_tex_free(gk_theme_t *t)
{
    free(t->pano);
    for (int k = 0; k < GK_OBST; k++) gk_mip_free(&t->ob[k]);
    for (int c = 0; c < CL_N; c++)
        for (int m = 0; m < GK_MIPS; m++) free(t->tex[c][m]);
    for (int m = 0; m < GK_MIPS; m++) {
        free(t->face[m]);
        free(t->ground[m]);
    }
    for (int k = 0; k < GK_SCENERY; k++) gk_mip_free(&t->scenery[k]);
    free(t->pal);
    free(t->hills);
    memset(t, 0, sizeof *t);
}
