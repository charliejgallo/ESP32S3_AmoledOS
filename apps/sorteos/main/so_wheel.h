/*
 * AmoledOS - Sorteos: the wheel, drawn into an RGB565 buffer.
 *
 * The wheel never turns: the needle over it does. So the wheel is a picture
 * that changes only when the number of slices changes or a slice lights up,
 * and LVGL shows it as a canvas; the only thing that moves per frame is the
 * needle's line.
 *
 * Drawing it is two steps. sw_layout() works out, once per number of slices,
 * which slice each pixel belongs to and how much of the pixel is covered by
 * the disc and by the lines between slices (one atan2f and one sqrtf per
 * pixel, the expensive part). sw_paint() turns that into colours, which is a
 * table lookup and a blend per pixel and is what runs when a slice lights up.
 *
 * Plain C, no LVGL: tested with tools/sl_test.c.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define SW_MAX_SLICES   12

typedef struct {
    int      size;          /* the buffer is size x size */
    int      slices;
    uint8_t *slice;         /* per pixel: its slice, 0..slices-1 */
    uint8_t *disc;          /* per pixel: 0..255, how much is inside the coloured disc */
    uint8_t *line;          /* per pixel: 0..255, how much is the line between slices */
    uint8_t *rim;           /* per pixel: 0..255, how much is the outer rim */
} sw_wheel_t;

/* The slice colours, 0xRRGGBB, in order around the wheel. */
extern const uint32_t SW_COLORS[SW_MAX_SLICES];

/* 'maps' is 4 * size * size bytes owned by the caller. */
void sw_init(sw_wheel_t *w, int size, uint8_t *maps);

/* Slice 0 starts at twelve o'clock and they go clockwise. */
void sw_layout(sw_wheel_t *w, int slices);

/* lit = -1 paints every slice at full colour; otherwise only slice 'lit' is,
 * and the rest are dimmed. */
void sw_paint(const sw_wheel_t *w, uint16_t *rgb565, int lit);

/* The angle in degrees, clockwise from twelve o'clock, of the middle of a
 * slice, and the slice under an angle. */
float sw_slice_mid_deg(int slices, int i);
int   sw_slice_at_deg(int slices, float deg);
