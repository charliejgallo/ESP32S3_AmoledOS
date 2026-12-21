/*
 * Generala - the dice and the cloth, drawn by code.
 *
 * A die is a cube seen from above and a little from the front (the camera
 * leans 25 degrees), so a die at rest shows its top and a strip of its front:
 * that strip is the relief. Each of its faces is an affine patch on the
 * screen; a pixel finds its face by inverting a 2x2, its edges are bent
 * towards the neighbouring face to look rounded, the pips are dimples lit
 * from inside, and the shadow is a soft square on the cloth under the light.
 * Any orientation draws, so the same code tumbles the dice in the air.
 *
 * No LVGL in here: it writes ARGB8888 and RGB565 pixels into buffers the app
 * owns (PSRAM).
 */
#ifndef GN_DICE_H
#define GN_DICE_H

#include <stdbool.h>
#include <stdint.h>

#define GN_TILT_COS     0.9063f     /* cos 25 */
#define GN_TILT_SIN     0.4226f     /* sin 25 */

/* A die's orientation: world = m * local. World x goes right, y towards the
 * bottom of the screen, z up from the table. */
typedef struct {
    float m[3][3];
} gn_mat3_t;

/* The rectangle of a buffer a die last wrote, so the next frame clears only
 * that. Empty when x0 >= x1. */
typedef struct {
    int16_t x0, y0, x1, y1;
} gn_box_t;

void gn_mat_face_up(gn_mat3_t *out, int value, float yaw);
/* out = rotation about the unit axis (ax, ay, az) by 'angle' radians, then m */
void gn_mat_turn(gn_mat3_t *out, const gn_mat3_t *m, float ax, float ay, float az, float angle);
int  gn_mat_top(const gn_mat3_t *m);

#define GN_DRAW_NO_SHADOW   1       /* the die alone, for the tumbling frames */

/* Draws one die into an ARGB8888 buffer of w x h. (ax, ay) is where the
 * centre of a die at rest falls in the buffer, s its half size in pixels,
 * 'lift' how high it flies over the cloth. quality 2 takes four samples a
 * pixel, 1 one. 'shade' darkens it: 1 is as it is. */
void gn_die_draw(uint32_t *buf, int w, int h, float ax, float ay, float s,
                 const gn_mat3_t *m, float lift, int quality, float shade,
                 int flags, gn_box_t *dirty);

/* A die's shadow alone, for a die in the air: a soft square, centred in a
 * w x h ARGB8888 buffer, as the shadow of a die of half size s at rest. */
void gn_shadow_draw(uint32_t *buf, int w, int h, float s);

/* Where the centre of that shadow falls on the screen, from the point a die
 * at rest would sit on, for a die flying 'lift' pixels over the cloth. */
void gn_shadow_offset(float s, float lift, float *dx, float *dy);

/* The green cloth over a whole RGB565 screen, with the tray for the kept
 * dice sunk into it when tray_h > 0. */
void gn_felt_draw(uint16_t *buf, int w, int h,
                  int tray_x, int tray_y, int tray_w, int tray_h);

#endif
