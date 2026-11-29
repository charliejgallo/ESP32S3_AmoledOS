/*
 * FLIPPER - the ball and what it meets
 *
 * Stepped in substeps of a millisecond: at the fastest a ball moves 2.6 px
 * a step, under half its radius, and a flipper's tip 1.6 px, so nothing is
 * crossed without being met (no tunnelling at any speed the table allows).
 * Each substep: gravity, a little rolling drag, the move, then two passes
 * of contacts against the shapes in the ball's cell of a grid and against
 * both flippers. A contact pushes the ball out along the normal and bounces
 * it with the material's restitution, relative to the surface's own speed:
 * that is how a flipper hands its speed to the ball, and why a ball resting
 * on a raised flipper stays there (a slow contact does not bounce).
 *
 * The ramp is the third dimension: on it the ball follows the ramp's path
 * at a speed the slope and the table's tilt change, and comes off at the
 * end or rolls back out of the mouth.
 *
 * What a hit is worth is the rules' (fp_game.c), told through events.
 */
#pragma once

#include "fp_table.h"

#include <stddef.h>

#define FP_MAX_BALLS 4
#define FP_MAX_EV    32
#define FP_STEP      0.001f

enum { BS_OFF, BS_PLUNGER, BS_FREE, BS_RAMP, BS_SAUCER };

enum {
    EV_HIT,         /* obj was hit (bumper, sling, drop), speed into it   */
    EV_ROLL,        /* a trigger line was crossed; obj = TR_*, speed = vy */
    EV_SAUCER,      /* a ball sat down in the saucer                      */
    EV_EJECT,       /* ... and was kicked out                             */
    EV_RAMP_IN,
    EV_RAMP_DONE,
    EV_RAMP_FAIL,
    EV_KICKBACK,
    EV_DRAIN,
    EV_FLIP,        /* a flipper went up                                  */
    EV_WALL,        /* a hard knock on something without an object       */
    EV_LAUNCH,
};

typedef struct {
    uint8_t kind;
    int8_t  ball;
    int8_t  obj;
    float   speed;
} fp_event_t;

typedef struct {
    uint8_t state;
    float   x, y;
    float   vx, vy;
    float   px, py;             /* a substep ago (the triggers)            */
    float   rs, rv, h;          /* on the ramp: along it, speed, height    */
    float   hold;               /* in the saucer: seconds left             */
    float   still;              /* seconds barely moving (stuck: shake it) */
    float   roll;               /* how far it rolled (the highlight turns) */
    uint8_t saucer_skip;        /* just left the saucer: no recapture      */
    uint8_t gate_pass;          /* going out through the lane's flap         */
} fp_ball_t;

typedef struct {
    float ang, omega;           /* omega: rad/s this substep               */
    bool  held;
} fp_flip_t;

typedef struct {
    const fp_table_t *t;
    fp_ball_t  ball[FP_MAX_BALLS];
    fp_flip_t  flip[2];
    uint8_t    down[OB_N];      /* drop targets down                       */
    float      cool[OB_N];      /* a bumper or sling just fired            */
    float      flash[OB_N];     /* seconds of light left (drawing)         */
    bool       tilted;          /* bumpers and slings dead                 */
    bool       kickback;        /* lit: an outlane ball is kicked back up  */
    bool       saucer_keep;     /* the rules hold a ball in the saucer     */
    float      saucer_hold;     /* seconds a ball sits in it               */
    float      plunger_pull;    /* 0..1, drawn                             */
    fp_event_t ev[FP_MAX_EV];
    int        nev;
    float      acc;
    uint32_t   kicks;           /* stuck balls shaken loose                */
    uint32_t   rng;
    /* the shapes near each cell of a grid over the table */
    int        gw, gh;
    uint16_t  *cell_at;         /* gw*gh+1 offsets into cell_ref           */
    uint16_t  *cell_ref;        /* bit 15: a circle; else a segment        */
} fp_phys_t;

bool  fp_phys_init(fp_phys_t *p, const fp_table_t *t);
void  fp_phys_free(fp_phys_t *p);
void  fp_phys_reset(fp_phys_t *p);
/* steps dt seconds in substeps; events pile up until the caller clears nev */
void  fp_phys_step(fp_phys_t *p, float dt);

int   fp_phys_serve(fp_phys_t *p);                  /* a ball on the plunger, or -1 */
bool  fp_phys_launch(fp_phys_t *p, float power);    /* 0..1 */
int   fp_phys_on_plunger(const fp_phys_t *p);       /* that ball, or -1 */
int   fp_phys_in_play(const fp_phys_t *p);          /* balls on the table */
void  fp_phys_flipper(fp_phys_t *p, int side, bool held);
void  fp_phys_nudge(fp_phys_t *p, float dvx, float dvy);
/* the bank back up; false (and nothing done) while a ball is in the way */
bool  fp_phys_drops_up(fp_phys_t *p);
float fp_phys_flip_t(const fp_phys_t *p, int side);  /* 0 rest .. 1 up */
/* a ball held in the saucer by the rules goes now */
void  fp_phys_saucer_release(fp_phys_t *p);

/* the shared allocator: PSRAM on the board */
void *fp_malloc(size_t n);
