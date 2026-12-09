/*
 * AmoledOS - Sorteos: drawing the wheel. What it is and why it is split in
 * two is in so_wheel.h.
 */
#include "so_wheel.h"

#include <math.h>
#include <string.h>

#define PI_F        3.14159265f
#define RIM_W       7.0f        /* the grey ring around the slices, px */
#define LINE_HALF   1.4f        /* half the width of a line between slices, px */
#define RIM_RGB     0x48484Au
#define LINE_RGB    0x000000u
#define DIM_NUM     90          /* a dimmed slice keeps 90/256 of its colour */

/* Bright and far apart, so that neighbours never look alike, and all of them
 * dark-text friendly: the numbers on them are black. */
const uint32_t SW_COLORS[SW_MAX_SLICES] = {
    0xFF453A,   /* red    */
    0xFFD60A,   /* yellow */
    0x30D158,   /* green  */
    0x40C8E0,   /* cyan   */
    0xBF5AF2,   /* purple */
    0xFF9F0A,   /* orange */
    0x66D4CF,   /* mint   */
    0xFF375F,   /* pink   */
    0x64D2FF,   /* sky    */
    0xA2845E,   /* brown  */
    0x5E9CFF,   /* blue   */
    0xD4E157,   /* lime   */
};

static float clamp01(float v)
{
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

void sw_init(sw_wheel_t *w, int size, uint8_t *maps)
{
    size_t n = (size_t)size * (size_t)size;
    w->size   = size;
    w->slices = 0;
    w->slice  = maps;
    w->disc   = maps + n;
    w->line   = maps + 2 * n;
    w->rim    = maps + 3 * n;
}

float sw_slice_mid_deg(int slices, int i)
{
    return (360.0f / (float)slices) * ((float)i + 0.5f);
}

int sw_slice_at_deg(int slices, float deg)
{
    deg = fmodf(deg, 360.0f);
    if (deg < 0.0f) {
        deg += 360.0f;
    }
    int i = (int)(deg / (360.0f / (float)slices));
    return i >= slices ? slices - 1 : i;
}

void sw_layout(sw_wheel_t *w, int slices)
{
    const int   s      = w->size;
    const float c      = (float)s * 0.5f;
    const float r_out  = c - 1.0f;
    const float r_disc = r_out - RIM_W;
    const float span   = 360.0f / (float)slices;

    w->slices = slices;
    for (int y = 0; y < s; y++) {
        float dy = (float)y + 0.5f - c;
        for (int x = 0; x < s; x++) {
            float  dx = (float)x + 0.5f - c;
            float  r  = sqrtf(dx * dx + dy * dy);
            size_t p  = (size_t)y * (size_t)s + (size_t)x;

            float cov_out  = clamp01(r_out - r + 0.5f);
            float cov_disc = clamp01(r_disc - r + 0.5f);
            w->rim[p]  = (uint8_t)(cov_out * 255.0f + 0.5f);
            w->disc[p] = (uint8_t)(cov_disc * 255.0f + 0.5f);
            if (cov_out <= 0.0f) {
                w->slice[p] = 0;
                w->line[p]  = 0;
                continue;
            }

            /* clockwise from twelve o'clock, with y growing downwards */
            float deg = atan2f(dx, -dy) * (180.0f / PI_F);
            if (deg < 0.0f) {
                deg += 360.0f;
            }
            int i = (int)(deg / span);
            if (i >= slices) {
                i = slices - 1;
            }
            w->slice[p] = (uint8_t)i;

            float f    = deg - (float)i * span;
            float dmin = f < span - f ? f : span - f;
            float d    = r * sinf(dmin * (PI_F / 180.0f));
            float cov_line = clamp01(LINE_HALF - d + 0.5f) * cov_disc;
            w->line[p] = (uint8_t)(cov_line * 255.0f + 0.5f);
        }
    }
}

static uint32_t mix(uint32_t a, uint32_t b, uint32_t t)  /* t 0..255 towards b */
{
    uint32_t ra = (a >> 16) & 0xFF, ga = (a >> 8) & 0xFF, ba = a & 0xFF;
    uint32_t rb = (b >> 16) & 0xFF, gb = (b >> 8) & 0xFF, bb = b & 0xFF;
    uint32_t r  = (ra * (255 - t) + rb * t) / 255;
    uint32_t g  = (ga * (255 - t) + gb * t) / 255;
    uint32_t bl = (ba * (255 - t) + bb * t) / 255;
    return (r << 16) | (g << 8) | bl;
}

static uint16_t to565(uint32_t rgb)
{
    return (uint16_t)(((rgb >> 8) & 0xF800) | ((rgb >> 5) & 0x07E0) | ((rgb >> 3) & 0x001F));
}

void sw_paint(const sw_wheel_t *w, uint16_t *out, int lit)
{
    uint32_t col[SW_MAX_SLICES];
    for (int i = 0; i < w->slices; i++) {
        uint32_t c = SW_COLORS[i];
        if (lit >= 0 && i != lit) {
            uint32_t r = ((c >> 16) & 0xFF) * DIM_NUM / 256;
            uint32_t g = ((c >> 8) & 0xFF) * DIM_NUM / 256;
            uint32_t b = (c & 0xFF) * DIM_NUM / 256;
            c = (r << 16) | (g << 8) | b;
        }
        col[i] = c;
    }

    size_t n = (size_t)w->size * (size_t)w->size;
    for (size_t p = 0; p < n; p++) {
        uint8_t rim = w->rim[p];
        if (rim == 0) {
            out[p] = 0;
            continue;
        }
        uint32_t c = mix(0x000000u, RIM_RGB, rim);
        if (w->disc[p]) {
            c = mix(c, col[w->slice[p]], w->disc[p]);
        }
        if (w->line[p]) {
            c = mix(c, LINE_RGB, w->line[p]);
        }
        out[p] = to565(c);
    }
}
