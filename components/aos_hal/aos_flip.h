/*
 * AmoledOS - the picture turned 180 degrees, for the watch worn upside down.
 *
 * Done on the pixels and not in the panel: the v1's SH8601 has no vertical
 * mirror, and with the two controllers' memories wider than the glass a
 * mirror also moves the window. A half turn is the same rectangle on the
 * other side with its pixels in reverse order, so it costs one pass over
 * what is sent and no extra buffer. Plain C, tested on the Mac:
 * tools/flip_harness.c.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

/* The rectangle [x0, x1) x [y0, y1) on the other side of a w x h screen.
 * With w and h even, even starts and ends stay even (the panels ask it). */
static inline void aos_flip_rect(int w, int h, int *x0, int *y0, int *x1, int *y1)
{
    int a = w - *x1, b = h - *y1;
    *x1 = w - *x0;
    *y1 = h - *y0;
    *x0 = a;
    *y0 = b;
}

/* n RGB565 pixels in reverse order, in place. Two at a time: the halves of
 * a word change places as the word does. */
static inline void aos_flip_pixels(void *px, size_t n)
{
    if (((uintptr_t)px & 3) || (n & 1)) {
        uint16_t *a = px, *b = a + n;
        while (a < b && a < --b) {
            uint16_t t = *a;
            *a++ = *b;
            *b = t;
        }
        return;
    }
    uint32_t *a = px, *b = a + n / 2;
    while (a < b) {
        b--;
        uint32_t p = *a, q = *b;
        *b = p << 16 | p >> 16;
        *a++ = q << 16 | q >> 16;       /* the middle word: a == b, once */
    }
}

/* The same into another buffer. */
static inline void aos_flip_copy(void *restrict dst, const void *restrict src, size_t n)
{
    uint16_t       *d = dst;
    const uint16_t *s = (const uint16_t *)src + n;
    while (n--) {
        *d++ = *--s;
    }
}
