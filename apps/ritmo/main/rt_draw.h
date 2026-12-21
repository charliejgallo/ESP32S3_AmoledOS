/*
 * RITMO - the picture while playing
 *
 * A whole frame into a 368x448 RGB565 buffer in the panel's byte order,
 * pushed with aos_hal_display_blit() (the Turbo recipe, APP-GUIDE 6.8). A
 * neon highway in perspective on black: four lanes that narrow toward a
 * horizon, the beat lines sliding down them, the notes, the hit line with
 * its four pads, the bursts and the text. The text comes in as masks that
 * LVGL rendered once (rt_mask_t), so nothing here touches LVGL.
 */
#pragma once

#include "rt_song.h"

#include <stdbool.h>
#include <stdint.h>

#define RT_W       368
#define RT_H       448
#define RT_Y_HIT   376                  /* the hit line */
#define RT_Y_TOP   66                   /* where the notes come in */
#define RT_HUD_Y   70                   /* touches above this are not for the lanes */

/* the state of a note in play */
enum { NS_WAIT, NS_HIT, NS_HOLDING, NS_HELD, NS_MISS, NS_BROKEN };

/* what a hit was */
enum { J_NONE, J_PERFECT, J_GOOD, J_EARLY, J_LATE, J_MISS, J_N };

typedef struct {
    uint8_t *a;                         /* alpha, w*h */
    int16_t  w, h;
} rt_mask_t;

enum { MK_PERFECT, MK_GOOD, MK_EARLY, MK_LATE, MK_MISS, MK_COMBO, MK_N };

typedef struct {
    rt_mask_t word[MK_N];
    rt_mask_t big[10];                  /* 0-9, 48 px */
    rt_mask_t small[11];                /* 0-9 and 'x', 28 px */
} rt_art_t;

typedef struct {
    int32_t now;                        /* song ms on screen */
    int32_t approach;                   /* ms a note takes from the horizon */
    const rt_note_t *notes;
    const uint8_t   *state;
    int      nnotes, first;
    bool     down[RT_LANES];
    int32_t  burst_t[RT_LANES];         /* song ms of the last hit in the lane */
    uint8_t  burst_j[RT_LANES];
    int32_t  beat_x1000;                /* one beat in microseconds */
    int32_t  song_ms;
    int      score, combo, mult;
    int      judge;
    int32_t  judge_t;
    uint32_t color;
    bool     paused;
} rt_view_t;

void rt_draw_init(void);
void rt_draw_frame(uint16_t *fb, const rt_view_t *v, const rt_art_t *art);
