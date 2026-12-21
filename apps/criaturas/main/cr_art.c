/*
 * Criaturas - painting the palette maps into images.
 */
#include "cr_art.h"

#include <stdlib.h>
#include <string.h>

/* LVGL's image cache indexes by the descriptor's pointer: a repainted or
 * freed buffer must be dropped from it (apps/clima, wx_art.c). */
extern void lv_image_cache_drop(const void *src);

/* The order gen_art.py writes them in. */
#define MAP_BEAST(sz, adult, sp, f) ((((sz) * 2 + (adult)) * CR_SPECIES + (sp)) * 2 + (f))
#define MAP_EGG(i)                  (4 * CR_SPECIES * 2 + (i))
#define MAP_ESS(i)                  (4 * CR_SPECIES * 2 + 3 + (i))

#define I_GLINT 29

bool cr_img_alloc(cr_img_t *im, int w, int h, bool alpha)
{
    memset(im, 0, sizeof *im);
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

int cr_beast_px(bool adult, int sz)
{
    return CR_MAPS[MAP_BEAST(sz ? 1 : 0, adult ? 1 : 0, 0, 0)].w;
}

int cr_egg_w(int i)
{
    return CR_MAPS[MAP_EGG(i)].w;
}

int cr_egg_h(int i)
{
    return CR_MAPS[MAP_EGG(i)].h;
}

int cr_ess_w(int i)
{
    return CR_MAPS[MAP_ESS(i)].w;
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

/* one pixel of a map: colour and alpha 0..255 (0: nothing) */
static inline unsigned px_of(uint8_t v, const uint16_t *pal, unsigned flags, uint16_t shade,
                             uint16_t *c)
{
    unsigned al = v >> 5, i = v & 31u;
    if (!al) {
        return 0;
    }
    if (flags & CR_PAINT_DARK) {
        *c = shade;
    } else {
        if ((flags & CR_PAINT_BLINK) && i >= I_GLINT) {
            i = 3;                                  /* the lid: body, step 2 */
        }
        *c = pal[i];
    }
    return al * 255u / 7u;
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

static void paint_map(cr_img_t *im, int map, int x, int y, const uint16_t *pal, unsigned flags,
                      uint16_t shade)
{
    if (!im->buf) {
        return;
    }
    const cr_map_t *m = &CR_MAPS[map];
    const uint8_t *p = CR_RLE + m->off;
    int w = m->w, n = w * m->h, i = 0;
    bool mirror = flags & CR_PAINT_MIRROR;
    while (i < n) {
        int run = *p++;
        uint8_t v = *p++;
        uint16_t c = 0;
        unsigned a = px_of(v, pal, flags, shade, &c);
        if (a) {
            for (int k = 0; k < run; k++) {
                int mx = (i + k) % w, my = (i + k) / w;
                put(im, x + (mirror ? w - 1 - mx : mx), y + my, c, a);
            }
        }
        i += run;
    }
    lv_image_cache_drop(&im->dsc);
}

void cr_paint_beast(cr_img_t *im, int x, int y, int sz, int body, int elem, bool adult,
                    int look, bool mirror)
{
    if (body < 0 || body >= CR_SPECIES || elem < 0 || elem >= CR_SPECIES) {
        return;
    }
    int f = look == CR_LOOK_ACTION ? 1 : 0;
    unsigned fl = (look == CR_LOOK_BLINK ? CR_PAINT_BLINK : 0u) | (mirror ? CR_PAINT_MIRROR : 0u);
    paint_map(im, MAP_BEAST(sz ? 1 : 0, adult ? 1 : 0, body, f), x, y, CR_PAL[elem], fl, 0);
}

void cr_paint_egg(cr_img_t *im, int x, int y, int which, int elem, unsigned flags,
                  uint16_t shade)
{
    if (elem < 0 || elem >= CR_SPECIES || which < 0 || which > 2) {
        return;
    }
    paint_map(im, MAP_EGG(which), x, y, CR_PAL[elem], flags, shade);
}

void cr_paint_ess(cr_img_t *im, int x, int y, int which, int elem, unsigned flags,
                  uint16_t shade)
{
    if (elem < 0 || elem >= CR_SPECIES || which < 0 || which > 2) {
        return;
    }
    paint_map(im, MAP_ESS(which), x, y, CR_PAL[elem], flags, shade);
}

void cr_paint_beast_half(cr_img_t *im, int x, int y, int body, int elem, unsigned flags,
                         uint16_t shade)
{
    if (body < 0 || body >= CR_SPECIES || elem < 0 || elem >= CR_SPECIES || !im->buf) {
        return;
    }
    const cr_map_t *m = &CR_MAPS[MAP_BEAST(0, 1, body, 0)];
    int w = m->w, h = m->h, n = w * h;
    uint8_t *raw = malloc((size_t)n);              /* 4 KB: PSRAM */
    if (!raw) {
        return;
    }
    const uint8_t *p = CR_RLE + m->off;
    for (int i = 0; i < n;) {
        int run = *p++;
        uint8_t v = *p++;
        memset(raw + i, v, (size_t)(i + run <= n ? run : n - i));
        i += run;
    }
    const uint16_t *pal = CR_PAL[elem];
    for (int by = 0; by < h / 2; by++) {
        for (int bx = 0; bx < w / 2; bx++) {
            unsigned r = 0, g = 0, b = 0, at = 0;
            for (int k = 0; k < 4; k++) {
                uint8_t v = raw[(by * 2 + (k >> 1)) * w + bx * 2 + (k & 1)];
                uint16_t c;
                unsigned a = px_of(v, pal, flags, shade, &c);
                r += (c >> 11) * a;
                g += ((c >> 5) & 63) * a;
                b += (c & 31) * a;
                at += a;
            }
            if (!at) {
                continue;
            }
            uint16_t c = (uint16_t)(((r / at) << 11) | ((g / at) << 5) | (b / at));
            put(im, x + bx, y + by, c, at / 4);
        }
    }
    free(raw);
    lv_image_cache_drop(&im->dsc);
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
    uint32_t c = CR_PAL_RGB[elem][slot & 3];
    uint32_t r = ((c >> 16) & 0xFF) * (uint32_t)pct / 100;
    uint32_t g = ((c >> 8) & 0xFF) * (uint32_t)pct / 100;
    uint32_t b = (c & 0xFF) * (uint32_t)pct / 100;
    return (r << 16) | (g << 8) | b;
}
