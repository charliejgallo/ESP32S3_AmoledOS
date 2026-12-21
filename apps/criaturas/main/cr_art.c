/*
 * Criaturas - painting the pack's frames into images.
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
#include "cr_art.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cr_pak.h"

/* LVGL's image cache indexes by the descriptor's pointer: a repainted or
 * freed buffer must be dropped from it (apps/clima, wx_art.c). */
extern void lv_image_cache_drop(const void *src);

static const char *const SP[CR_SPECIES] = {
    "fenix", "dragon", "kitsune", "grifo", "unicornio", "kraken", "hidra", "manticora",
    "basilisco", "yeti",
};

static uint8_t s_pal[CR_SPECIES][16][3];
static int16_t s_nest[6][2];
static bool    s_ok;

#define ID_BODY  1
#define ID_PUPIL 6
#define ID_CATCH 7
#define SHADOW_OPA 150         /* of 255, at the darkest */

bool cr_art_init(void)
{
    s_ok = false;
    if (!cr_pak_open()) {
        return false;
    }
    cr_spr_t b;
    if (!cr_pak_load("pal", &b) || b.len < sizeof s_pal) {
        cr_spr_free(&b);
        cr_pak_close();
        return false;
    }
    memcpy(s_pal, b.px, sizeof s_pal);
    cr_spr_free(&b);
    if (cr_pak_load("nests", &b) && b.len >= 24) {
        for (int i = 0; i < 6; i++) {
            s_nest[i][0] = (int16_t)(b.px[i * 4] | (b.px[i * 4 + 1] << 8));
            s_nest[i][1] = (int16_t)(b.px[i * 4 + 2] | (b.px[i * 4 + 3] << 8));
        }
    }
    cr_spr_free(&b);
    s_ok = true;
    return true;
}

void cr_art_done(void)
{
    cr_pak_close();
    s_ok = false;
}

bool cr_art_ok(void)
{
    return s_ok;
}

void cr_art_nest(int i, int *x, int *y)
{
    if (i < 0 || i > 5) {
        i = 0;
    }
    *x = s_nest[i][0];
    *y = s_nest[i][1];
}

bool cr_img_alloc(cr_img_t *im, int w, int h, bool alpha)
{
    memset(im, 0, sizeof *im);
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    size_t bytes = (size_t)w * (size_t)h * (alpha ? 3u : 2u);
    im->buf = malloc(bytes);                        /* > 1 KB: PSRAM */
    if (!im->buf) {
        return false;
    }
    memset(im->buf, 0, bytes);
    im->w = w;
    im->h = h;
    im->alpha = alpha;
    im->dsc.header.magic  = LV_IMAGE_HEADER_MAGIC;
    im->dsc.header.cf     = alpha ? LV_COLOR_FORMAT_RGB565A8 : LV_COLOR_FORMAT_RGB565;
    im->dsc.header.w      = (uint32_t)w;
    im->dsc.header.h      = (uint32_t)h;
    im->dsc.header.stride = (uint32_t)(w * 2);
    im->dsc.data_size     = (uint32_t)bytes;
    im->dsc.data          = im->buf;
    return true;
}

void cr_img_free(cr_img_t *im)
{
    if (im->buf) {
        lv_image_cache_drop(&im->dsc);
        free(im->buf);
    }
    memset(im, 0, sizeof *im);
}

void cr_pic_free(cr_pic_t *p)
{
    cr_img_free(&p->img);
    p->ax = p->ay = 0;
}

static uint16_t blend565(uint16_t bg, uint16_t fg, unsigned a)   /* a 0..255 */
{
    unsigned br = bg >> 11, bgg = (bg >> 5) & 63, bb = bg & 31;
    unsigned fr = fg >> 11, fgg = (fg >> 5) & 63, fb = fg & 31;
    unsigned r = (fr * a + br * (255 - a)) / 255;
    unsigned g = (fgg * a + bgg * (255 - a)) / 255;
    unsigned b = (fb * a + bb * (255 - a)) / 255;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static void put(cr_img_t *im, int x, int y, uint16_t c, unsigned a)
{
    if (x < 0 || y < 0 || x >= im->w || y >= im->h || !a) {
        return;
    }
    size_t i = (size_t)y * im->w + x;
    uint16_t *col = (uint16_t *)im->buf;
    if (im->alpha) {
        uint8_t *alp = im->buf + (size_t)im->w * im->h * 2;
        if (alp[i] == 0 || a >= 255) {
            col[i] = c;
            alp[i] = (uint8_t)a;
        } else {
            col[i] = blend565(col[i], c, a);
            unsigned na = alp[i] + a * (255u - alp[i]) / 255u;
            alp[i] = (uint8_t)(na > 255 ? 255 : na);
        }
    } else {
        col[i] = a >= 255 ? c : blend565(col[i], c, a);
    }
}

/* paint a loaded frame with its anchor at (x, y) */
static void paint(cr_img_t *im, const cr_spr_t *s, int x, int y, int elem, unsigned flags,
                  uint16_t shade)
{
    if (!im->buf || !s->px) {
        return;
    }
    bool mirror = flags & CR_PAINT_MIRROR;
    int ox = x - (mirror ? s->w - s->ax : s->ax), oy = y - s->ay;
    const uint8_t (*pal)[3] = s_pal[elem < 0 || elem >= CR_SPECIES ? 0 : elem];
    for (int sy = 0; sy < s->h; sy++) {
        for (int sx = 0; sx < s->w; sx++) {
            int dx = ox + (mirror ? s->w - 1 - sx : sx), dy = oy + sy;
            if (s->type == CR_PAK_RGBA) {
                const uint8_t *p = s->px + ((size_t)sy * s->w + sx) * 3;
                if (p[2]) {
                    put(im, dx, dy, (flags & CR_PAINT_DARK) ? shade : (uint16_t)(p[0] | (p[1] << 8)),
                        p[2]);
                }
                continue;
            }
            const uint8_t *p = s->px + ((size_t)sy * s->w + sx) * 2;
            unsigned a4 = p[1] & 15, id = p[1] >> 4;
            if (!a4) {
                continue;
            }
            if (id == 0) {                                   /* the shadow */
                if (!(flags & (CR_PAINT_NOSHADOW | CR_PAINT_DARK))) {
                    put(im, dx, dy, 0, a4 * SHADOW_OPA / 15);
                }
                continue;
            }
            uint16_t c;
            if (flags & CR_PAINT_DARK) {
                c = shade;
            } else {
                if ((flags & CR_PAINT_BLINK) && (id == ID_PUPIL || id == ID_CATCH)) {
                    id = ID_BODY;
                }
                unsigned l = p[0];
                unsigned r = pal[id][0] * l / 196, g = pal[id][1] * l / 196, b = pal[id][2] * l / 196;
                if (r > 255) r = 255;
                if (g > 255) g = 255;
                if (b > 255) b = 255;
                c = (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
            }
            put(im, dx, dy, c, a4 * 17);
        }
    }
    lv_image_cache_drop(&im->dsc);
}

/* load `name` and paint it into a fresh picture of its own size */
static bool pic(cr_pic_t *p, const char *name, int elem, unsigned flags, uint16_t shade)
{
    memset(p, 0, sizeof *p);
    cr_spr_t s;
    if (!s_ok || !cr_pak_load(name, &s)) {
        return false;
    }
    bool ok = cr_img_alloc(&p->img, s.w, s.h, true);
    if (ok) {
        p->ax = (flags & CR_PAINT_MIRROR) ? s.w - s.ax : s.ax;
        p->ay = s.ay;
        paint(&p->img, &s, p->ax, p->ay, elem, flags, shade);
    }
    cr_spr_free(&s);
    return ok;
}

bool cr_pic_beast(cr_pic_t *p, int body, int elem, int stage, int frame, bool large,
                  unsigned flags)
{
    char n[32];
    if (body < 0 || body >= CR_SPECIES) {
        memset(p, 0, sizeof *p);
        return false;
    }
    snprintf(n, sizeof n, "%s_%d_%d%s", SP[body], stage & 3, frame & 3, large ? "L" : "");
    return pic(p, n, elem, flags, 0);
}

bool cr_pic_thumb(cr_pic_t *p, int body, int elem, unsigned flags, uint16_t shade)
{
    char n[32];
    if (body < 0 || body >= CR_SPECIES) {
        memset(p, 0, sizeof *p);
        return false;
    }
    snprintf(n, sizeof n, "%s_T", SP[body]);
    return pic(p, n, elem, flags, shade);
}

bool cr_pic_egg(cr_pic_t *p, int elem, int size, unsigned flags, uint16_t shade)
{
    static const char *const N[] = { "egg_S", "egg_M", "egg_L" };
    return pic(p, N[size < 0 || size > 2 ? 1 : size], elem, flags | CR_PAINT_NOSHADOW, shade);
}

bool cr_pic_ess(cr_pic_t *p, int size)
{
    return cr_pic_ess_ex(p, size, 0, 0);
}

bool cr_pic_ess_ex(cr_pic_t *p, int size, unsigned flags, uint16_t shade)
{
    static const char *const N[] = { "ess_S", "ess_M", "ess_L" };
    return pic(p, N[size < 0 || size > 2 ? 1 : size], 0, flags, shade);
}

bool cr_beast_box(int body, int stage, int frame, bool large, int *ax, int *ay, int *w, int *h)
{
    char n[32];
    cr_spr_t s;
    if (!s_ok || body < 0 || body >= CR_SPECIES) {
        return false;
    }
    snprintf(n, sizeof n, "%s_%d_%d%s", SP[body], stage & 3, frame & 3, large ? "L" : "");
    if (!cr_pak_load(n, &s)) {
        return false;
    }
    *ax = s.ax;
    *ay = s.ay;
    *w = s.w;
    *h = s.h;
    cr_spr_free(&s);
    return true;
}

void cr_paint_beast(cr_img_t *im, int x, int y, int body, int elem, int stage, int frame,
                    bool large, unsigned flags)
{
    char n[32];
    cr_spr_t s;
    if (!s_ok || body < 0 || body >= CR_SPECIES) {
        return;
    }
    snprintf(n, sizeof n, "%s_%d_%d%s", SP[body], stage & 3, frame & 3, large ? "L" : "");
    if (cr_pak_load(n, &s)) {
        paint(im, &s, x, y, elem, flags, 0);
        cr_spr_free(&s);
    }
}

bool cr_pic_island(cr_pic_t *p)
{
    return pic(p, "island", 0, 0, 0);
}

void cr_paint_thumb(cr_img_t *im, int x, int y, int body, int elem, unsigned flags,
                    uint16_t shade)
{
    char n[32];
    cr_spr_t s;
    if (!s_ok || body < 0 || body >= CR_SPECIES) {
        return;
    }
    snprintf(n, sizeof n, "%s_T", SP[body]);
    if (cr_pak_load(n, &s)) {
        paint(im, &s, x, y, elem, flags, shade);
        cr_spr_free(&s);
    }
}

uint16_t cr_rgb565(uint32_t rgb)
{
    uint32_t r = (rgb >> 16) & 0xFF, g = (rgb >> 8) & 0xFF, b = rgb & 0xFF;
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

uint32_t cr_elem_tint(int elem, int slot, int pct)
{
    if (elem < 0 || elem >= CR_SPECIES) {
        elem = 0;
    }
    static const uint8_t ID[4] = { 1, 2, 3, 4 };
    const uint8_t *c = s_pal[elem][ID[slot & 3]];
    uint32_t r = c[0] * (uint32_t)pct / 100, g = c[1] * (uint32_t)pct / 100, b = c[2] * (uint32_t)pct / 100;
    return (r << 16) | (g << 8) | b;
}
