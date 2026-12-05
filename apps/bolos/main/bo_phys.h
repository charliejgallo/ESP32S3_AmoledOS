/*
 * BOLOS - the lane, the ball and the ten pins
 *
 * Metres and seconds, the real lane's measures. x across (+ to the bowler's
 * right), y down the lane from the foul line, z up.
 *
 * The ball rolls on the lane with friction that is low on the oil and high
 * past it, which turns its side spin into a hook. The pins are rigid bodies
 * in 3D: a chain of five spheres along the axis for touching the ball and
 * each other, the base's rim and the same spheres for touching the floor,
 * the kickback walls and the pit. They tip, slide, spin and fly with
 * impulses, and go to sleep when they rest.
 */
#pragma once

#include "bo_vec.h"

#include <stdbool.h>
#include <stdint.h>

#define BO_LANE_HW     0.527f           /* half of 41.5 in */
#define BO_GUTTER_W    0.235f
#define BO_KICK_X      0.762f           /* the side walls */
#define BO_HEAD_Y      18.288f          /* foul line to the head pin, 60 ft */
#define BO_DECK_START  (BO_HEAD_Y - 0.55f)
#define BO_DECK_END    (BO_HEAD_Y + 0.868f)
#define BO_PIT_END     (BO_DECK_END + 0.80f)
#define BO_KICK_START  (BO_HEAD_Y - 0.95f)
#define BO_OIL_END     12.2f            /* 40 ft of oil */
#define BO_BALL_R      0.1085f
#define BO_PIN_H       0.381f
#define BO_PIN_COM     0.146f           /* centre of mass above the base */
#define BO_PIN_NS      5                /* spheres along a pin */

extern const float bo_pin_spot[10][2];
extern const float bo_pin_sph[BO_PIN_NS][2];    /* height above the base, radius */

typedef struct {
    v3   p, v;                          /* centre of mass */
    v3   a;                             /* axis, base to head */
    v3   w;                             /* turn, rad/s */
    float still;                        /* seconds slow */
    bool asleep;
    bool gone;                          /* in the pit, or swept away */
    bool hit;                           /* touched this ball */
} bo_pin_t;

typedef struct {
    v3   p, v;                          /* centre */
    float side;                         /* the side roll's speed (m/s): friction pulls vx towards it */
    m3   rot;                           /* its orientation, for the picture */
    bool rolling;                       /* launched and not yet at rest */
    bool gutter, pit;
    float t;                            /* since launch */
} bo_ball_t;

#define BO_SND_Q 32
enum { BO_SND_PIN = 1, BO_SND_PINPIN, BO_SND_FLOOR, BO_SND_WALL, BO_SND_PIT, BO_SND_GUTTER };

typedef struct {
    bo_ball_t ball;
    bo_pin_t  pin[10];
    uint32_t  rng;
    float     t_deck;                   /* since the ball reached the pins (-1 before) */
    float     hit_x;                    /* where the ball crossed the head pin's row */
    bool      hit_x_set;
    /* sound: what touched what, and how hard (m/s) */
    uint8_t   snd[BO_SND_Q];
    float     snd_v[BO_SND_Q];
    uint32_t  snd_head;
    float     snd_cool[10];             /* per pin, so one rattle is not forty clicks */
} bo_phys_t;

void bo_phys_init(bo_phys_t *ph, uint32_t seed);
/* the pins in the mask at their spots, the others gone; the ball at rest */
void bo_phys_rack(bo_phys_t *ph, uint16_t standing);
/* the pins in the mask stay where they are, upright; the others are swept */
void bo_phys_keep(bo_phys_t *ph, uint16_t standing);
void bo_phys_launch(bo_phys_t *ph, float x, float angle, float speed, float side);
void bo_phys_step(bo_phys_t *ph, float dt);
/* the ball is gone and every pin rests (or it has been long enough) */
bool bo_phys_done(const bo_phys_t *ph);
/* of the pins in the mask, which are down */
uint16_t bo_phys_down_mask(const bo_phys_t *ph, uint16_t standing);
int bo_phys_count_down(const bo_phys_t *ph, uint16_t standing);
/* where a ball thrown so crosses the head pin's row, with no pins in the way */
float bo_phys_predict(float x, float angle, float speed, float side);
/* the angle that brings it there */
float bo_phys_aim(float x, float target_x, float speed, float side);
/* the floor under a point (the gutters are lower, the pit much lower) */
float bo_floor_z(float x, float y);
/* friction under the ball at y */
float bo_lane_mu(float y);
