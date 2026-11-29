/*
 * GECKO - pixels (Turbo's tb_gfx, renamed: the simulator links every app together)
 *
 * The frame is 368x448 RGB565 in the PANEL's byte order (big-endian): the
 * worker renders it and the LVGL timer pushes it straight to the panel with
 * aos_hal_display_blit(), skipping LVGL's render (95 ms a full frame through
 * a canvas, 16.5 ms this way; docs/VIDEO.md). Colours are built with
 * gk_rgb() / gk_hex(), which already swap; blending unswaps, mixes and
 * swaps back. When LVGL must show a frame (under a panel, or in the
 * simulator, which has no panel) turbo.c swaps it into the canvas's own
 * buffer: LVGL 9.5 draws nothing from an RGB565_SWAPPED canvas.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define GK_W        368
#define GK_H        448

static inline uint16_t gk_swap(uint16_t c)
{
    return (uint16_t)((c >> 8) | (c << 8));
}
/* 8-bit channels to a panel pixel */
static inline uint16_t gk_rgb(int r, int g, int b)
{
    return gk_swap((uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)));
}
static inline uint16_t gk_hex(uint32_t c)
{
    return gk_rgb((int)(c >> 16) & 255, (int)(c >> 8) & 255, (int)c & 255);
}
static inline void gk_unpack(uint16_t c, int *r, int *g, int *b)
{
    c = gk_swap(c);
    int r5 = (c >> 11) & 31, g6 = (c >> 5) & 63, b5 = c & 31;
    *r = (r5 << 3) | (r5 >> 2);
    *g = (g6 << 2) | (g6 >> 4);
    *b = (b5 << 3) | (b5 >> 2);
}

/* one copy per file that dithers: extern data would go through
 * R_XTENSA_GLOB_DAT, which older loaders got wrong with an addend */
static const uint8_t gk_bayer[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5,
};
static inline uint16_t gk_dither(int r, int g, int b, int x, int y)
{
    int d = gk_bayer[((y & 3) << 2) | (x & 3)];
    r += (d >> 1) - 4;
    g += (d >> 2) - 2;
    b += (d >> 1) - 4;
    if (r < 0) r = 0; else if (r > 255) r = 255;
    if (g < 0) g = 0; else if (g > 255) g = 255;
    if (b < 0) b = 0; else if (b > 255) b = 255;
    return gk_rgb(r, g, b);
}

/* floorf is a library call on the S3; this is two instructions */
static inline int gk_ifloor(float x)
{
    int i = (int)x;
    return i - (x < (float)i);
}

/* a over b, alpha 0..255, both panel pixels. Inline: as a call into another
 * file it was most of the sprites' time on the board (62 ms a frame) */
static inline uint16_t gk_blend(uint16_t b, uint16_t a, int alpha)
{
    if (alpha >= 255) return a;
    if (alpha <= 0) return b;
    b = gk_swap(b);
    a = gk_swap(a);
    /* 565 blend in the 32-bit spread form, alpha in 0..32 */
    uint32_t al = (uint32_t)(alpha + 4) >> 3;
    uint32_t bb = (b | ((uint32_t)b << 16)) & 0x07E0F81FU;
    uint32_t aa = (a | ((uint32_t)a << 16)) & 0x07E0F81FU;
    uint32_t r  = ((((aa - bb) * al) >> 5) + bb) & 0x07E0F81FU;
    return gk_swap((uint16_t)(r | (r >> 16)));
}
/* darkens to k/256 (k <= 256) with one multiply: the 565 spread form has
 * five spare bits over each channel */
static inline uint16_t gk_darken(uint16_t c, int k)
{
    c = gk_swap(c);
    uint32_t s = (c | ((uint32_t)c << 16)) & 0x07E0F81FU;
    s = ((s * (uint32_t)(k >> 3)) >> 5) & 0x07E0F81FU;
    return gk_swap((uint16_t)(s | (s >> 16)));
}

/* k/256 of the colour (k > 256 brightens, clamped) */
static inline uint16_t gk_scale(uint16_t c, int k)
{
    c = gk_swap(c);
    int r = ((c >> 11) & 31) * k >> 8, g = ((c >> 5) & 63) * k >> 8, b = (c & 31) * k >> 8;
    if (r > 31) r = 31;
    if (g > 63) g = 63;
    if (b > 31) b = 31;
    return gk_swap((uint16_t)((r << 11) | (g << 5) | b));
}

/* a mix of two 8-bit colours, t 0..256 */
uint32_t gk_mix(uint32_t a, uint32_t b, int t);

typedef struct {
    uint16_t *px;
    int16_t   w, h;
    int16_t   cx0, cy0, cx1, cy1;       /* clip, x1/y1 exclusive              */
    /* the causeway's mask (gk_render.c): when set, sprites skip the pixels
     * where it is non-zero on rows >= mk_y. Same stride and origin as px. */
    const uint8_t *mk;
    int16_t   mk_y;
    /* sprites sample their source once every two columns (the big scenery:
     * half the fetching and fogging, the edges still blended per pixel) */
    uint8_t   pairs;
} gk_img_t;

void gk_img_init(gk_img_t *im, uint16_t *px, int w, int h);
void gk_img_clip(gk_img_t *im, int x0, int y0, int x1, int y1);

/* a convex polygon, flat colour; xy are n screen points (n <= 12) */
void gk_poly(gk_img_t *im, const float *xy, int n, uint16_t c);
void gk_rect(gk_img_t *im, int x, int y, int w, int h, uint16_t c);
void gk_rect_blend(gk_img_t *im, int x, int y, int w, int h, uint16_t c, int alpha);
/* a disc, positions in 1/16 px, soft edge */
void gk_disc(gk_img_t *im, int cx16, int cy16, int r16, uint16_t c, int alpha);
/* rounded rectangle, antialiased corners */
void gk_rrect(gk_img_t *im, int x, int y, int w, int h, int r, uint16_t c, int alpha);
/* a soft ellipse that darkens, alpha at the centre */
void gk_shadow(gk_img_t *im, int cx, int cy, int rx, int ry, int alpha);
/* a glow: an additive-looking soft disc (lights at night, neon) */
void gk_glow(gk_img_t *im, int cx, int cy, int r, uint32_t rgb, int alpha);

/* --------------------------------------------------------------------------
 * Sprites: panel pixels + an 8-bit alpha plane (NULL = opaque), with an
 * anchor. Mip chains: lv[0] the original, each next one half, box-filtered;
 * drawing picks the level just above the size asked for.
 * -------------------------------------------------------------------------- */

typedef struct {
    uint16_t *px;
    uint8_t  *a;
    int16_t   w, h;
    int16_t   ox, oy;           /* the anchor inside it                      */
    uint16_t *span;             /* per row: first and last visible column (mips) */
    uint16_t *run;              /* per row, for 1:1 drawing: visible [0,1),
                                   the longest opaque stretch [2,3) (gk_sprite_runs) */
} gk_sprite_t;

#define GK_SPR_MIPS 6
typedef struct {
    gk_sprite_t lv[GK_SPR_MIPS];
    uint8_t     n;
    float       ppm;            /* the original's pixels per metre            */
} gk_mip_t;

bool gk_mip_build(gk_mip_t *m, const gk_sprite_t *src);     /* takes src over */
void gk_mip_free(gk_mip_t *m);
/* anchor at (x, y), 'scale' screen px per ORIGINAL px; rows >= clip_y are
 * not drawn (a hill in front hides them); mirror flips it; fog 0..256
 * towards fog_c; shade 256 = as is */
void gk_mip_draw(gk_img_t *im, const gk_mip_t *m, float x, float y, float scale, int clip_y,
                 bool mirror, uint16_t fog_c, int fog, int shade);
/* an alpha-only mip darkening what is under it */
void gk_mip_shadow(gk_img_t *im, const gk_mip_t *m, float x, float y, float scale, int clip_y, int strength);
/* 1:1, anchor at (x, y). With runs (gk_sprite_runs) the opaque middle of
 * each row is one memcpy and only the edges blend. */
void gk_sprite(gk_img_t *im, const gk_sprite_t *s, int x, int y);
bool gk_sprite_runs(gk_sprite_t *s);
void gk_sprite_free(gk_sprite_t *s);

/* Every allocation to PSRAM, small ones too (below 1 KB plain malloc gives
 * internal RAM, CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL). free() frees them. */
void *gk_malloc(size_t n);
void *gk_calloc(size_t n, size_t size);
/* internal RAM, for what is written many times a frame (the band) */
void *gk_malloc_internal(size_t n);

/* long jobs call this now and then (the worker's sleep); NULL does nothing */
void gk_set_yield(void (*hook)(void));
void gk_yield(void);
void gk_set_clock(uint32_t (*clock)(void));
uint32_t gk_clock(void);

/* CPU cycles, for profiling on the board (240 per microsecond): the
 * apps have no microsecond clock and a phase of a band lasts less than 1 ms */
#if defined(GK_HARNESS) && defined(__APPLE__)
#include <time.h>
#endif
static inline uint32_t gk_cycles(void)
{
#if defined(__XTENSA__)
    uint32_t c;
    __asm__ volatile("rsr %0, ccount" : "=a"(c));
    return c;
#elif defined(GK_HARNESS) && defined(__APPLE__)
    /* the bench: nanoseconds as 240 MHz cycles, so the same sums read as ms */
    return (uint32_t)(clock_gettime_nsec_np(CLOCK_UPTIME_RAW) * 240u / 1000u);
#else
    return 0;
#endif
}

/* a small deterministic random generator (rand() is not exported to apps,
 * and the two watches must agree on the traffic) */
static inline uint32_t gk_rand(uint32_t *s)
{
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return *s = x ? x : 0x9E3779B9u;
}
static inline float gk_randf(uint32_t *s)
{
    return (float)(gk_rand(s) >> 8) * (1.0f / 16777216.0f);
}
