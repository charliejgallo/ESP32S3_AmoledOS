/*
 * GECKO - the run: the gecko, its lanes, jumps, slides and corners, what it
 * hits and what it picks up, the speed and the score, and the camera.
 *
 * The gecko's place is (run, s, d): along its run from the run's start
 * square, and across it (+ right). Corners: the run ends in a square where
 * the causeway turns; while the gecko is on it (or just before) a turn input
 * to a side the causeway goes takes the corner, keeping the gecko's place in
 * the world, so a late turn ends up on the new run's near lane and an early
 * one on its far lane. No turn and the gecko runs off the end.
 *
 * No LVGL in here: the test bench on the Mac drives the same code.
 */
#pragma once

#include "gk_world.h"

#include <stdbool.h>
#include <stdint.h>

/* the camera: level, the horizon by lens shift (as Turbo's) */
#define GK_F            300.0f          /* focal length, px                    */
#define GK_CX           184.0f
#define GK_HOR          132             /* the horizon row                     */
#define GK_CAM_H        2.5f            /* over the causeway                   */
#define GK_CAM_BACK     4.0f            /* behind the gecko                    */
#define GK_CAM_LAT      0.6f            /* of the gecko's lane it follows      */

enum { GS_READY = 0, GS_RUN, GS_FALL, GS_CRASH, GS_OVER };

/* inputs, from the UI */
enum { IN_NONE = 0, IN_LEFT, IN_RIGHT, IN_UP, IN_DOWN, IN_TILT_L, IN_TILT_R };

/* what happened in a step, for sounds and banners */
#define EV_COIN     (1u << 0)
#define EV_JUMP     (1u << 1)
#define EV_SLIDE    (1u << 2)
#define EV_TURN     (1u << 3)
#define EV_CRASH    (1u << 4)
#define EV_FALL     (1u << 5)
#define EV_LANE     (1u << 6)
#define EV_RECORD   (1u << 7)
#define EV_THEME    (1u << 8)
#define EV_OVER     (1u << 9)

/* the gecko's animations (the renders' cycles) */
enum { AN_RUN = 0, AN_JUMP, AN_SLIDE, AN_FALL, AN_CRASH, AN_CHEER, AN_IDLE, AN_N };

typedef struct {
    gk_world_t *w;
    int     state;
    float   t_state;

    /* the gecko */
    int     slot;               /* its run's slot                           */
    float   s, d;               /* along, across                            */
    int     lane;               /* where it is going: 0 left .. 2 right     */
    float   y, vy;
    float   slide_t;
    float   speed;
    float   dist;               /* the score: metres along the path         */
    int     coins;
    float   best;               /* the record before this run               */
    bool    record_told;
    int     theme;
    float   wx, wz;             /* its place in the world                    */
    float   heading;            /* its facing, radians (0 = north)           */
    float   fall_vx, fall_vz;   /* off the edge: where it flies              */
    int     anim;
    float   anim_t;             /* seconds in the animation                  */
    float   lean;               /* -1..1, a lane change under way            */
    float   vis_x, vis_z;       /* a corner's jump, eased out on screen      */
    int     turns_done;

    /* the camera */
    float   cam_x, cam_z, cam_yaw;
    float   fol_x, fol_z;       /* the point it follows                      */
    bool    cam_set;

    /* input */
    int     in_q[8];
    int     in_n;
    float   tilt_buf_t;         /* a tilt just before a corner, kept a moment */
    int     tilt_buf;
    bool    bot;
    uint32_t bot_rng;

    uint32_t events;
} gk_game_t;

void gk_game_init(gk_game_t *g, gk_world_t *w, uint32_t seed, float best);
void gk_game_start(gk_game_t *g);
void gk_game_input(gk_game_t *g, int in);
void gk_game_step(gk_game_t *g, float dt);
/* the corner the gecko can take now: bit 0 left, bit 1 right, 0 none */
int  gk_game_corner(const gk_game_t *g);
/* the bot: decides and queues inputs for this step */
void gk_game_bot(gk_game_t *g);
/* skip ahead to a distance (the simulator's GK_DIST) */
void gk_game_warp(gk_game_t *g, float dist);
