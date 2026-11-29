/*
 * AmoledOS - Fusión: the colours and the tiles
 *
 * No bitmaps travel with the app. Each tile is drawn the first time it is
 * needed, at the size of a cell of the board in play: the shape pixel by
 * pixel from a distance field (body, light, rim, glow), and the number from
 * the firmware's 48 px font, which LVGL writes once into a scratch canvas.
 * That mask is cut to the ink and resampled to the size the tile wants, so a
 * 3x3's "2" and a 5x5's "2K" come from the same glyphs at any size instead
 * of jumping between 28, 36 and 48. The result is a fu_sprite_t: RGB565 and
 * an alpha plane, which fu_draw.c blends by hand.
 *
 * Two themes, lit differently and not only in colour, both for a black
 * AMOLED screen:
 *
 *   Caramelo  solid candy tiles, light from above, a lip at the bottom; the
 *             small values are dusky so the screen stays dark, and from 128
 *             up the tiles glow in their own colour
 *   Neón      dark glass with a bright rim, a halo and a lit number
 */
#include "fu_app.h"

#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_theme.h"
#include "lvgl.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RAMP 14

static const uint32_t CANDY[RAMP] = {
    0x343F5C, 0x3F5582, 0x2A8DB0, 0x1EAF92, 0x78C24A, 0xE2BE36, 0xF2982D,
    0xEE5C3A, 0xE33A6E, 0xC03AD4, 0x7B4DFF, 0x3F7DFF, 0x22CDE8, 0xF4F6FF,
};

static const uint32_t NEON[RAMP] = {
    0x4F7BFF, 0x2FB8FF, 0x22E5F0, 0x2BF5A8, 0x86FF5E, 0xD8F543, 0xFFD23F,
    0xFF9A3C, 0xFF5A5A, 0xFF3FA8, 0xE046FF, 0x9C5BFF, 0x5B8CFF, 0xFFFFFF,
};

static const char *const THEME_NAMES[FU_THEMES] = { N_("Caramelo"), N_("Neón") };

const char *fu_theme_name(int t)
{
    return THEME_NAMES[t >= 0 && t < FU_THEMES ? t : 0];
}

uint32_t fu_tile_rgb(int theme, uint8_t exp)
{
    if (exp == FU_BLOCK || exp == 0) return theme == FU_TH_NEON ? 0x5A6078 : 0x2B2F3B;
    int i = exp - 1;
    if (i >= RAMP) i = RAMP - 1;
    return theme == FU_TH_NEON ? NEON[i] : CANDY[i];
}

uint32_t fu_goal_rgb(uint8_t exp)
{
    int i = exp - 1;
    if (i < 0) i = 0;
    if (i >= RAMP) i = RAMP - 1;
    return NEON[i];
}

void fu_geom(int n, fu_geom_t *g)
{
    static const uint8_t GAP[FU_NMAX - FU_NMIN + 1] = { 12, 10, 8 };
    if (n < FU_NMIN) n = FU_NMIN;
    if (n > FU_NMAX) n = FU_NMAX;
    g->gap = GAP[n - FU_NMIN];
    g->S = (FU_BS - (n + 1) * g->gap) / n;
    g->ox = (FU_BS - n * g->S - (n - 1) * g->gap) / 2;
    g->margin = 4;
}

/* ------------------------------------------------------------------ colour */

typedef struct { float r, g, b; } rgbf_t;

static rgbf_t C(uint32_t hex)
{
    rgbf_t c = { (float)((hex >> 16) & 0xFF), (float)((hex >> 8) & 0xFF), (float)(hex & 0xFF) };
    return c;
}

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static rgbf_t mix(rgbf_t a, rgbf_t b, float f)
{
    f = clampf(f, 0, 1);
    rgbf_t c = { a.r + (b.r - a.r) * f, a.g + (b.g - a.g) * f, a.b + (b.b - a.b) * f };
    return c;
}

static float luma(rgbf_t c)
{
    return (0.299f * c.r + 0.587f * c.g + 0.114f * c.b) / 255.0f;
}

static uint16_t to565(rgbf_t c)
{
    int r = (int)clampf(c.r, 0, 255), g = (int)clampf(c.g, 0, 255), b = (int)clampf(c.b, 0, 255);
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

static float sd_box(float px, float py, float h, float rad)
{
    float qx = fabsf(px) - (h - rad), qy = fabsf(py) - (h - rad);
    float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
    float in = qx > qy ? qx : qy;
    return sqrtf(ox * ox + oy * oy) + (in < 0 ? in : 0) - rad;
}

/* ------------------------------------------------------------- text masks */

typedef struct {
    int      w, h;              /* cut to the ink */
    uint8_t *a;
} mask_t;

/* The text in the 48 px font, white on nothing, through a hidden canvas;
 * 'bold' more copies a pixel apart to the right (Montserrat Medium reads
 * thin at a glance on a wrist). */
static bool text_mask(const char *txt, int bold, mask_t *out)
{
    memset(out, 0, sizeof *out);
    const lv_font_t *f = aos_font_huge;
    lv_point_t sz;
    lv_text_get_size(&sz, txt, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int W = (int)sz.x + bold + 8, H = (int)lv_font_get_line_height(f) + 4;
    uint32_t *buf = malloc((size_t)W * H * 4);
    if (!buf) return false;

    lv_obj_t *cv = lv_canvas_create(lv_layer_top());
    lv_obj_add_flag(cv, LV_OBJ_FLAG_HIDDEN);
    lv_canvas_set_buffer(cv, buf, W, H, LV_COLOR_FORMAT_ARGB8888);
    lv_canvas_fill_bg(cv, lv_color_hex(0), LV_OPA_TRANSP);
    lv_layer_t layer;
    lv_canvas_init_layer(cv, &layer);
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.text = txt;
    d.text_local = 1;
    d.font = f;
    d.color = lv_color_hex(0xFFFFFF);
    d.opa = LV_OPA_COVER;
    for (int k = 0; k <= bold; k++) {
        lv_area_t a = { 4 + k, 2, 4 + k + (int)sz.x + 1, 2 + (int)lv_font_get_line_height(f) };
        lv_draw_label(&layer, &d, &a);
    }
    lv_canvas_finish_layer(cv, &layer);
    lv_obj_delete(cv);

    int x0 = W, y0 = H, x1 = -1, y1 = -1;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            if ((buf[(size_t)y * W + x] >> 24) > 8) {
                if (x < x0) x0 = x;
                if (x > x1) x1 = x;
                if (y < y0) y0 = y;
                if (y > y1) y1 = y;
            }
    if (x1 < 0) {
        free(buf);
        return false;
    }
    out->w = x1 - x0 + 1;
    out->h = y1 - y0 + 1;
    out->a = malloc((size_t)out->w * out->h);
    if (!out->a) {
        free(buf);
        return false;
    }
    for (int y = 0; y < out->h; y++)
        for (int x = 0; x < out->w; x++)
            out->a[y * out->w + x] = (uint8_t)(buf[(size_t)(y + y0) * W + x + x0] >> 24);
    free(buf);
    return true;
}

static float mask_at(const mask_t *m, float x, float y)
{
    /* bilinear, zero outside */
    x -= 0.5f;
    y -= 0.5f;
    int ix = (int)floorf(x), iy = (int)floorf(y);
    float fx = x - (float)ix, fy = y - (float)iy;
    float v = 0;
    for (int j = 0; j < 2; j++)
        for (int i = 0; i < 2; i++) {
            int xx = ix + i, yy = iy + j;
            if (xx < 0 || yy < 0 || xx >= m->w || yy >= m->h) continue;
            float wgt = (i ? fx : 1 - fx) * (j ? fy : 1 - fy);
            v += wgt * (float)m->a[yy * m->w + xx];
        }
    return v / 255.0f;
}

/* The mask resampled into a plane of side 'side', centred on (cx, cy) at
 * 'scale', with 3x3 samples per pixel. */
static void mask_place(const mask_t *m, float scale, float cx, float cy, int side, float *plane)
{
    float w = (float)m->w * scale, h = (float)m->h * scale;
    float x0 = cx - w * 0.5f, y0 = cy - h * 0.5f;
    for (int y = 0; y < side; y++)
        for (int x = 0; x < side; x++) {
            float v = 0;
            if ((float)x + 1 > x0 && (float)x < x0 + w && (float)y + 1 > y0 && (float)y < y0 + h) {
                for (int sy = 0; sy < 3; sy++)
                    for (int sx = 0; sx < 3; sx++) {
                        float px = ((float)x + ((float)sx + 0.5f) / 3.0f - x0) / scale;
                        float py = ((float)y + ((float)sy + 0.5f) / 3.0f - y0) / scale;
                        v += mask_at(m, px, py);
                    }
                v /= 9.0f;
            }
            plane[y * side + x] = v;
        }
}

/* ---------------------------------------------------------- one sprite */

typedef struct {
    int      S, m;              /* tile side, margin around it */
    int      theme;
    uint32_t base;
    float    glow;              /* 0..1: the halo's strength */
    bool     stone;
    const char *text;           /* NULL: none */
    float    text_h, text_w;    /* the box the ink may take, fractions of S */
    const char *probe;          /* sized as this text, so equal lengths match */
} tile_spec_t;

static float s_cap_h;           /* the height of an "8" in the 48 px mask */

static bool render(fu_sprite_t *sp, const tile_spec_t *t)
{
    int side = t->S + 2 * t->m;
    memset(sp, 0, sizeof *sp);
    sp->w = sp->h = side;
    sp->px = malloc((size_t)side * side * 2);
    sp->a = malloc((size_t)side * side);
    float *ink = t->text ? malloc((size_t)side * side * sizeof(float)) : NULL;
    if (!sp->px || !sp->a || (t->text && !ink)) {
        free(ink);
        fu_sprite_free(sp);
        return false;
    }

    float h = (float)t->S * 0.5f;
    float rad = (float)t->S * (t->theme == FU_TH_NEON ? 0.16f : 0.19f);
    rgbf_t base = C(t->base);
    rgbf_t inkc = C(0xFFFFFF), glowc = base;
    bool text_shadow = false;

    if (ink) {
        mask_t m, probe;
        bool ok = text_mask(t->text, 2, &m);
        if (ok && text_mask(t->probe ? t->probe : t->text, 2, &probe)) {
            if (s_cap_h <= 0) {
                mask_t eight;
                if (text_mask("8", 2, &eight)) {
                    s_cap_h = (float)eight.h;
                    free(eight.a);
                }
                if (s_cap_h <= 0) s_cap_h = (float)probe.h;
            }
            float sc_h = t->text_h * (float)t->S / s_cap_h;
            float sc_w = t->text_w * (float)t->S / (float)probe.w;
            float sc = sc_h < sc_w ? sc_h : sc_w;
            if (sc > 1.3f) sc = 1.3f;
            mask_place(&m, sc, (float)side * 0.5f, (float)side * 0.5f, side, ink);
            free(probe.a);
        } else {
            memset(ink, 0, (size_t)side * side * sizeof(float));
        }
        if (ok) free(m.a);
        if (t->theme == FU_TH_NEON) {
            inkc = mix(base, C(0xFFFFFF), 0.62f);
        } else if (luma(base) > 0.62f) {
            inkc = C(0x1B1D28);
        } else {
            text_shadow = true;
        }
    }
    int sh = t->S / 40 + 1;     /* the candy number's shadow, px down */

    /* Neón's glow around the number: the most ink within two pixels, as a
     * maximum along the rows and then along the columns (10 reads a pixel
     * instead of 25) */
    float *glow = NULL;
    if (ink && t->theme == FU_TH_NEON) {
        float *tmp = malloc((size_t)side * side * sizeof(float));
        glow = malloc((size_t)side * side * sizeof(float));
        if (tmp && glow) {
            for (int y = 0; y < side; y++)
                for (int x = 0; x < side; x++) {
                    float g = 0;
                    for (int d = -2; d <= 2; d++) {
                        int xx = x + d;
                        if (xx >= 0 && xx < side && ink[y * side + xx] > g) g = ink[y * side + xx];
                    }
                    tmp[y * side + x] = g;
                }
            for (int y = 0; y < side; y++)
                for (int x = 0; x < side; x++) {
                    float g = 0;
                    for (int d = -2; d <= 2; d++) {
                        int yy = y + d;
                        if (yy >= 0 && yy < side && tmp[yy * side + x] > g) g = tmp[yy * side + x];
                    }
                    glow[y * side + x] = g;
                }
        } else {
            free(glow);
            glow = NULL;
        }
        free(tmp);
    }

    for (int y = 0; y < side; y++)
        for (int x = 0; x < side; x++) {
            float px = (float)x + 0.5f - (float)side * 0.5f;
            float py = (float)y + 0.5f - (float)side * 0.5f;
            float d = sd_box(px, py, h, rad);
            float cov = clampf(0.5f - d, 0, 1);
            float tv = clampf((py + h) / (2 * h), 0, 1);       /* 0 at the top */
            rgbf_t body;
            float halo_a = 0;

            if (t->theme == FU_TH_NEON) {
                float bw = (float)t->S * 0.05f < 2.5f ? 2.5f : (float)t->S * 0.05f;
                rgbf_t rim = mix(base, C(0xFFFFFF), 0.25f);
                rgbf_t fill = mix(C(0x06070F), base, t->stone ? 0.22f : 0.13f + 0.12f * t->glow);
                fill = mix(fill, base, 0.10f * (1 - tv));
                if (t->stone) {
                    float hatch = fmodf(px - py + 1000.0f, (float)t->S * 0.16f);
                    if (hatch < 2.2f) fill = mix(fill, base, 0.45f);
                    rim = base;
                }
                float inner = clampf(-d - bw + 0.5f, 0, 1);
                body = mix(rim, fill, inner);
                if (!t->stone && d > 0) {
                    float f = 1 - d / (float)t->m;
                    halo_a = f > 0 ? (0.30f + 0.35f * t->glow) * f * f : 0;
                }
            } else {
                body = mix(mix(base, C(0xFFFFFF), 0.13f), mix(base, C(0x000000), 0.17f), tv);
                if (t->stone) {
                    float hatch = fmodf(px + py + 1000.0f, (float)t->S * 0.14f);
                    if (hatch < 2.4f) body = mix(body, C(0x4A5062), 0.7f);
                }
                /* light on the upper rim, a darker lip at the bottom */
                if (d > -2.6f && d <= 0 && py < 0)
                    body = mix(body, C(0xFFFFFF), 0.26f * (1 + d / 2.6f) * clampf(-py / (0.7f * h), 0, 1));
                if (py > h - 6.0f && d <= 0) body = mix(body, C(0x000000), 0.30f * clampf((py - (h - 6.0f)) / 3.0f, 0, 1));
                if (d > 0 && t->glow > 0) {
                    float f = 1 - d / (float)t->m;
                    halo_a = f > 0 ? 0.55f * t->glow * f * f : 0;
                }
            }

            if (ink) {
                if (text_shadow && y >= sh) {
                    float s = ink[(y - sh) * side + x];
                    body = mix(body, C(0x000000), 0.30f * s);
                }
                if (glow) body = mix(body, glowc, 0.45f * glow[y * side + x]);
                body = mix(body, inkc, ink[y * side + x]);
            }

            float a = cov + halo_a * (1 - cov);
            rgbf_t col = body;
            if (a > 0.001f && cov < 1) {
                col.r = (body.r * cov + glowc.r * halo_a * (1 - cov)) / a;
                col.g = (body.g * cov + glowc.g * halo_a * (1 - cov)) / a;
                col.b = (body.b * cov + glowc.b * halo_a * (1 - cov)) / a;
            }
            sp->px[y * side + x] = to565(col);
            sp->a[y * side + x] = (uint8_t)clampf(a * 255.0f + 0.5f, 0, 255);
        }
    free(ink);
    free(glow);
    return true;
}

void fu_sprite_free(fu_sprite_t *s)
{
    free(s->px);
    free(s->a);
    memset(s, 0, sizeof *s);
}

/* ------------------------------------------------------ the tile cache */

static struct {
    int         theme, n;
    fu_sprite_t tile[FU_EXP_MAX + 1];       /* [0] is the stone */
} A = { .theme = -1 };

void fu_art_free(void)
{
    for (int i = 0; i <= FU_EXP_MAX; i++) fu_sprite_free(&A.tile[i]);
    A.theme = -1;
    A.n = 0;
}

void fu_art_setup(int theme, int n)
{
    if (theme == A.theme && n == A.n) return;
    fu_art_free();
    A.theme = theme;
    A.n = n;
}

const fu_sprite_t *fu_art_tile(uint8_t exp)
{
    int i = exp == FU_BLOCK ? 0 : exp;
    if (exp == 0 || i > FU_EXP_MAX || A.n <= 0) return NULL;
    fu_sprite_t *sp = &A.tile[i];
    if (sp->px) return sp;

    fu_geom_t g;
    fu_geom(A.n, &g);
    tile_spec_t t;
    memset(&t, 0, sizeof t);
    t.S = g.S;
    t.m = g.margin;
    t.theme = A.theme;
    t.base = fu_tile_rgb(A.theme, exp);
    t.stone = exp == FU_BLOCK;
    char txt[12], probe[12];
    if (!t.stone) {
        fu_value_text(exp, A.n, txt, sizeof txt);
        int nd = (int)strlen(txt);
        memset(probe, '8', (size_t)nd);
        probe[nd] = 0;
        t.text = txt;
        t.probe = probe;
        t.text_h = nd <= 1 ? 0.44f : nd == 2 ? 0.40f : 0.34f;
        t.text_w = 0.80f;
        if (A.theme == FU_TH_NEON) t.glow = clampf((float)(exp - 1) / 11.0f, 0, 1);
        else t.glow = exp >= 7 ? clampf(0.35f + 0.08f * (float)(exp - 7), 0, 1) : 0;
    }
    uint32_t t0 = (uint32_t)aos_hal_uptime_ms();
    if (!render(sp, &t)) return NULL;
    /* on the board this is the one thing that can make a merge stutter:
     * the first time each value appears its sprite is drawn */
    aos_hal_log("fusion", "tile %s (%dx%d) drawn in %lu ms", t.stone ? "stone" : txt, sp->w, sp->h,
                (unsigned long)((uint32_t)aos_hal_uptime_ms() - t0));
    return sp;
}

bool fu_art_letter(fu_sprite_t *out, const char *glyph, int side, uint32_t rgb)
{
    tile_spec_t t;
    memset(&t, 0, sizeof t);
    t.S = side;
    t.m = 3;
    t.theme = FU_TH_CANDY;
    t.base = rgb;
    t.glow = 0.5f;
    t.text = glyph;
    t.probe = "M";
    t.text_h = 0.50f;
    t.text_w = 0.70f;
    return render(out, &t);
}
