/*
 * AmoledOS - colour filters for the whole screen (Settings > Accessibility).
 *
 * Applied to the pixels on their way to the panel, next to the half turn
 * (aos_flip.h), so they reach every app and watchface with none of them
 * knowing. Costs nothing when off, and one pass over what is sent when on.
 *
 * Grey is the luma of BT.601. The three for colour blindness are the usual
 * "daltonization": what the eye loses, by the model of Machado, Oliveira and
 * Fernandes (2009, full severity), is moved to the colours it does tell
 * apart. Greys stay as they are.
 *
 * A pixel is the sum of three table entries, one per colour of the input,
 * each with the three colours of the output side by side in 10 bits. Plain
 * C, tested on the Mac: tools/filter_harness.c.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

enum {
    AOS_FILTER_OFF_ = 0, AOS_FILTER_GREY_, AOS_FILTER_INVERT_,
    AOS_FILTER_PROTAN_, AOS_FILTER_DEUTAN_, AOS_FILTER_TRITAN_, AOS_FILTER_COUNT_
};

typedef struct {
    int      mode;
    int      warm;              /* 0..100, night mode's: less blue and green */
    uint32_t r[32], g[64], b[32];
} aos_filter_t;

static inline void aos_filter_build(aos_filter_t *f, int mode, int warm)
{
    /* rows: red, green and blue of the output */
    static const float M[AOS_FILTER_COUNT_][9] = {
        [AOS_FILTER_OFF_]    = { 1, 0, 0, 0, 1, 0, 0, 0, 1 },
        [AOS_FILTER_INVERT_] = { -1, 0, 0, 0, -1, 0, 0, 0, -1 },    /* from white */
        [AOS_FILTER_GREY_]   = { 0.299f, 0.587f, 0.114f, 0.299f, 0.587f, 0.114f, 0.299f, 0.587f, 0.114f },
        /* I + S (I - sim), S sending 0.7 of the red's loss to green and blue */
        [AOS_FILTER_PROTAN_] = { 1, 0, 0,
                                 0.4789f, 0.4769f, 0.0442f,
                                 0.5973f, -0.6887f, 1.0914f },
        [AOS_FILTER_DEUTAN_] = { 1, 0, 0,
                                 0.1628f, 0.7250f, 0.1122f,
                                 0.4547f, -0.6454f, 1.1907f },
        /* and 0.7 of the blue's to red and green */
        [AOS_FILTER_TRITAN_] = { 0.7412f, -0.4072f, 0.6660f,
                                 0.0751f, 0.5852f, 0.3397f,
                                 0, 0, 1 },
    };
    if (mode < 0 || mode >= AOS_FILTER_COUNT_) mode = AOS_FILTER_OFF_;
    if (warm < 0 || warm > 100) warm = warm < 0 ? 0 : 100;
    f->mode = AOS_FILTER_OFF_;
    f->warm = 0;
    if (warm || (mode != AOS_FILTER_OFF_ && mode != AOS_FILTER_INVERT_)) {
        const float *m = M[mode];
        /* white at 100 is about 2000 K */
        const float  gain[3] = { 1, 1 - 0.0042f * (float)warm, 1 - 0.0085f * (float)warm };
        uint32_t    *t[3] = { f->r, f->g, f->b };
        for (int in = 0; in < 3; in++) {
            int top = in == 1 ? 63 : 31;
            for (int v = 0; v <= top; v++) {
                uint32_t e = 0;
                for (int out = 0; out < 3; out++) {
                    /* full scale 127; 256 added in all so no field goes negative */
                    float   x = m[out * 3 + in] * gain[out] * (float)v * 127.0f / (float)top +
                                (in == 1 ? 86.0f : 85.0f);
                    if (mode == AOS_FILTER_INVERT_ && in == out) x += 127.0f * gain[out];
                    e = e << 10 | (uint32_t)(x + 0.5f);
                }
                t[in][v] = e;
            }
        }
    }
    f->mode = mode;
    f->warm = warm;
}

static inline uint32_t aos_filter_clamp(uint32_t field)
{
    int v = (int)(field & 1023) - 256;
    return (uint32_t)(v < 0 ? 0 : v > 127 ? 127 : v);
}

/* n RGB565 pixels with their bytes swapped, the way the panel takes them.
 * dst and src may be the same. */
static inline void aos_filter_pixels(const aos_filter_t *f, uint16_t *dst, const uint16_t *src, size_t n)
{
    if (!n) return;
    if (f->mode == AOS_FILTER_INVERT_ && !f->warm) {
        while (n--) *dst++ = (uint16_t)~*src++;
        return;
    }
    if (f->mode == AOS_FILTER_OFF_ && !f->warm) {
        if (dst != src) while (n--) *dst++ = *src++;
        return;
    }
    uint16_t in = (uint16_t)~*src, out = 0;     /* so the first one is looked up */
    while (n--) {
        uint16_t p = *src++;
        if (p != in) {              /* most neighbours are equal */
            in = p;
            uint32_t v = (uint32_t)(uint16_t)(p << 8 | p >> 8);
            uint32_t s = f->r[v >> 11] + f->g[v >> 5 & 63] + f->b[v & 31];
            v = aos_filter_clamp(s >> 20) >> 2 << 11 | aos_filter_clamp(s >> 10) >> 1 << 5 |
                aos_filter_clamp(s) >> 2;
            out = (uint16_t)(v << 8 | v >> 8);
        }
        *dst++ = out;
    }
}
