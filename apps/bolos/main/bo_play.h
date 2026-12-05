/*
 * BOLOS - a game: the throw, the camera, the result, the pinsetter
 *
 * Owned by the worker: it steps it and draws it. The interface side only
 * writes the aim and hands over throws (bolos.c).
 */
#pragma once

#include "bo_draw.h"
#include "bo_game.h"
#include "bo_phys.h"

enum { PS_AIM, PS_ROLL, PS_RESULT, PS_SWEEP, PS_OVER };

enum {
    PE_NONE, PE_STRIKE, PE_SPARE, PE_SPLIT, PE_GUTTER, PE_TURKEY, PE_PERFECT, PE_SWEEP, PE_RACK, PE_COUNT, PE_MISS,
    PE_OVER, PE_THROW
};

#define BO_PE_Q 16

typedef struct {
    bo_phys_t  ph;
    bo_score_t sc;
    int        state;
    float      st_t;
    float      aim_x, target_x;
    float      kmh;
    int        msg, count;
    float      msg_t;
    uint16_t   standing;                /* what the ball faced */
    uint16_t   keep;                    /* what is left standing */
    bool       new_rack;
    bool       racked;
    float      sweep_y, sweep_z, lift_z, fade;
    bo_cam_t   cam;
    bool       cam_still;
    uint8_t    ev[BO_PE_Q];
    uint32_t   ev_head;
    float      roll_speed;              /* for the rumble: 0 when not rolling on wood */
    bool       roll_gutter;
} bo_play_t;

void bo_play_new(bo_play_t *g, uint32_t seed);
/* speed m/s, an angle off the aim (rad, + right), the hook (m/s, + right) */
void bo_play_throw(bo_play_t *g, float speed, float dangle, float side);
void bo_play_step(bo_play_t *g, float dt);
void bo_play_view(const bo_play_t *g, bo_view_t *v);
/* the ball's angle for an aim and a target on the arrows */
float bo_play_aim_angle(float aim_x, float target_x);
#define BO_ARROW_Y 4.57f
#define BO_BALL_Y0 0.25f
