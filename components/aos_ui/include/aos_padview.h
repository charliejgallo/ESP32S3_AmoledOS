/*
 * AmoledOS - where a console's picture and pad go (NES, Game Boy). Plain C,
 * all in the header, so that a module needs nothing new from the firmware.
 *
 * Three ways to share the glass, chosen in the game's menu:
 *
 *   NORMAL   the app's own, the picture on top and the pad under it;
 *   SMALL    a smaller picture and a bigger pad under it;
 *   OVER     the picture whole, and the same bigger pad reaching over its
 *            lower edge, see-through there.
 *
 * SMALL and OVER share one pad. SELECT, START and MENU leave the middle, where
 * a left thumb pressing "right" landed on them, for a strip of their own: the
 * glass below it is the cross up to SPLIT and the buttons past it. The
 * cross and the buttons are level (docs/GESTURES.md).
 *
 * The part of the pad over the picture cannot be LVGL's: the picture is
 * blitted straight to the panel and would cover it. aos_padview_over() mixes
 * it into each frame before the blit, and LVGL's own objects are clipped to
 * below the picture.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

enum { AOS_PADVIEW_NORMAL = 0, AOS_PADVIEW_SMALL, AOS_PADVIEW_OVER, AOS_PADVIEW_N };
/* The one a game starts with: the most comfortable of the three on the watch,
 * by the one who plays (2026-12-30). */
#define AOS_PADVIEW_DEFAULT     AOS_PADVIEW_OVER

#define AOS_PADVIEW_CROSS_X     78      /* the cross's centre */
#define AOS_PADVIEW_ARM         68      /* centre to the end of an arm */
#define AOS_PADVIEW_ARM_W       48
#define AOS_PADVIEW_B_X         228
#define AOS_PADVIEW_A_X         320
#define AOS_PADVIEW_BTN_R       42
#define AOS_PADVIEW_SPLIT       172     /* the cross's column ends here */
#define AOS_PADVIEW_BOTH_X0     268     /* the seam between B and A: both */
#define AOS_PADVIEW_BOTH_X1     280
#define AOS_PADVIEW_PILL_W      104
#define AOS_PADVIEW_PILL_H      26
#define AOS_PADVIEW_PILL_X(i)   (20 + (i) * 112)

/* The strip's top and the pad's centre line. */
static inline int aos_padview_strip_y(int view) { return view == AOS_PADVIEW_OVER ? 2 : 228; }
static inline int aos_padview_center_y(int view) { return view == AOS_PADVIEW_OVER ? 330 : 328; }

/* A setting read back: anything unknown is the default. */
static inline int aos_padview_valid(int32_t v) { return v >= 0 && v < AOS_PADVIEW_N ? (int)v : AOS_PADVIEW_DEFAULT; }

/* What a finger landing at (x, y) takes. */
enum { AOS_PADVIEW_AT_PICTURE = 0, AOS_PADVIEW_AT_CROSS, AOS_PADVIEW_AT_BUTTONS, AOS_PADVIEW_AT_PILL };
static inline int aos_padview_at(int view, int x, int y, int *pill)
{
    int s = aos_padview_strip_y(view);
    if (y >= s - 6 && y < s + AOS_PADVIEW_PILL_H + 4) {
        *pill = x < 128 ? 0 : x < 240 ? 1 : 2;
        return AOS_PADVIEW_AT_PILL;
    }
    if (y < aos_padview_center_y(view) - AOS_PADVIEW_ARM - 12) return AOS_PADVIEW_AT_PICTURE;
    return x < AOS_PADVIEW_SPLIT ? AOS_PADVIEW_AT_CROSS : AOS_PADVIEW_AT_BUTTONS;
}

/* ---- the pad over the picture ------------------------------------------ */

/* The frame's lower rows with the pad mixed in half and half. 'px' is the
 * picture, w x h, its top left corner at (x0, y0) of the screen; 'swap' as in
 * the panel's order. 'lit' has a bit per arm (up, down, left, right), then B,
 * then A. Only the rows and columns the pad covers are touched. */
static inline uint16_t aos_padview_mix(uint16_t p, uint16_t c, bool swap)
{
    if (swap) p = (uint16_t)(p << 8 | p >> 8);
    p = (uint16_t)(((p & 0xF7DE) >> 1) + ((c & 0xF7DE) >> 1));
    return swap ? (uint16_t)(p << 8 | p >> 8) : p;
}

static inline void aos_padview_span(uint16_t *row, int x0, int w, int from, int to, uint16_t c, bool swap)
{
    if (from < x0) from = x0;
    if (to > x0 + w) to = x0 + w;
    for (int x = from; x < to; x++) row[x - x0] = aos_padview_mix(row[x - x0], c, swap);
}

static inline void aos_padview_over(uint16_t *px, int x0, int y0, int w, int h, bool swap,
                                    unsigned lit, uint16_t body, uint16_t body_lit,
                                    uint16_t btn, uint16_t btn_lit)
{
    const int cy = aos_padview_center_y(AOS_PADVIEW_OVER);
    const int cx = AOS_PADVIEW_CROSS_X, half = AOS_PADVIEW_ARM_W / 2;
    const int bx[2] = { AOS_PADVIEW_B_X, AOS_PADVIEW_A_X };
    int y = cy - AOS_PADVIEW_ARM;
    if (y < y0) y = y0;
    for (; y < y0 + h && y < cy + AOS_PADVIEW_ARM; y++) {
        uint16_t *row = px + (y - y0) * w;
        int d = y - cy;
        if (d < -half || d >= half) {
            /* an upright arm, its end rounded */
            int r = 8, in = AOS_PADVIEW_ARM - (d < 0 ? -d : d + 1), cut = 0;
            if (in < r) {
                while ((r - cut) * (r - cut) + (r - in) * (r - in) > r * r) cut++;
            }
            aos_padview_span(row, x0, w, cx - half + cut, cx + half - cut,
                             lit & (d < 0 ? 1u : 2u) ? body_lit : body, swap);
        } else {
            aos_padview_span(row, x0, w, cx - AOS_PADVIEW_ARM, cx - half, lit & 4u ? body_lit : body, swap);
            aos_padview_span(row, x0, w, cx - half, cx + half, body, swap);
            aos_padview_span(row, x0, w, cx + half, cx + AOS_PADVIEW_ARM, lit & 8u ? body_lit : body, swap);
        }
        for (int i = 0; i < 2; i++) {
            int r = AOS_PADVIEW_BTN_R, e = 0;
            if (d < -r || d >= r) continue;
            while ((e + 1) * (e + 1) + d * d <= r * r) e++;
            aos_padview_span(row, x0, w, bx[i] - e, bx[i] + e, lit & (16u << i) ? btn_lit : btn, swap);
        }
    }
}
