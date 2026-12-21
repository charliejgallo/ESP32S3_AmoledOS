/*
 * ESPECTROS - the game: ghosts on a sphere around the player, rounds and
 * waves, catching
 *
 * Runs in the worker, one step per frame, from the camera and the finger.
 * Nothing here knows about pixels or sound: what happened goes out as
 * events, which the interface turns into sounds and words.
 */
#pragma once

#include "es_common.h"

#define ES_MAX_GHOSTS 10

enum { ES_KIND_LEVELS, ES_KIND_ENDLESS };
enum { ES_MODE_STAND, ES_MODE_SEAT };
enum { ES_DIFF_EASY, ES_DIFF_NORMAL };

/* the ghosts, in the order the levels bring them */
enum { GT_COMMON, GT_SHY, GT_BLINK, GT_STILL, GT_BIG, GT_N };

enum { GS_OFF, GS_APPEAR, GS_LIVE, GS_CAUGHT, GS_ESCAPE };

/* the game's phases */
enum { GM_INTRO, GM_PLAY, GM_CLEAR, GM_BREAK, GM_END, GM_OVER, GM_DEMO };

/* banners the picture shows */
enum {
    BN_NONE,
    BN_LEVEL,                           /* "Nivel 3" + "Atrapá 7" */
    BN_WAVE,                            /* "Oleada 4" */
    BN_BIG,                             /* "¡El grande!" */
    BN_CLEAR,                           /* "¡Nivel superado!" */
    BN_TIMEUP,                          /* "¡Se acabó el tiempo!" */
    BN_TOOMANY,                         /* "Se escaparon demasiados" */
    BN_N
};

/* one-line hints, under the reticle */
enum {
    HN_NONE,
    HN_LOOK,                            /* "Mirá alrededor" */
    HN_TAP,                             /* "Tocá para atraparlo" */
    HN_HOLD,                            /* "Sostenelo en la mira" */
    HN_FINGER,                          /* "Sostené el dedo" */
    HN_STILL,                           /* "Quedate quieto" */
    HN_SHY,                             /* "¡Es tímido! Seguilo" */
    HN_RECENTER,                        /* "Recentrado" */
    HN_ESCAPED,                         /* "¡Se escapó!" */
    HN_N
};

/* what happened, for the sound and the interface */
enum {
    EV_NONE,
    EV_CATCH,                           /* arg: the type */
    EV_LOCK,
    EV_MISS,
    EV_ESCAPE,
    EV_BIG,
    EV_CLEAR,
    EV_WAVE,
    EV_ROUND,                           /* a round starts: recentre */
    EV_TICK,                            /* the last ten seconds */
    EV_TIMEUP,
    EV_OVER,
    EV_CHARGE_FULL,
};

#define ES_EV_Q 16

typedef struct {
    uint8_t state, type;
    es_v3   dir;                        /* unit, world */
    es_v3   wander;                     /* a tangent the drift follows */
    float   dist;                       /* metres */
    float   t;                          /* time in this state */
    float   age, life;                  /* life 0: stays */
    float   phase;                      /* for the bob, the blink, the skirt */
    float   vis;                        /* 0..1: blinking, only-when-still */
    float   charge;                     /* 0..1 */
    float   energy;                     /* the shy one's, for fleeing */
    float   rest;                       /* the shy one, tired */
    float   ang;                        /* from the view, radians, this frame */
    float   size;                       /* the sprite's side in metres */
    float   csx, csy, cs;               /* caught: where it was on screen, how big */
} es_ghost_t;

typedef struct {
    int      kind, mode, diff;
    int      state;
    float    t;                         /* time in the phase */
    uint32_t rng;

    int      level, wave;
    float    time_left;
    int      quota, caught_round;
    bool     big_out;
    int      spawned_round, to_spawn;
    float    spawn_t;
    int      escaped, escapes_max;
    int      caught_total, score;
    float    el0;                       /* the band's middle: how it was held */

    es_ghost_t g[ES_MAX_GHOSTS];

    /* the aim */
    int      lock;                      /* easy: the ghost held by the reticle */
    float    lock_grace;
    int      target;                    /* the ghost under the reticle */
    float    charge;                    /* the reticle's ring: target's charge */
    float    hold_need;                 /* seconds, for the ring's ticks */
    float    gulp;                      /* the reticle's flash after a catch */
    int      nearest;                   /* for the arrow and the hum */
    float    nearest_ang;

    int      banner;
    float    banner_t;
    int      banner_n;                  /* the number it carries */
    int      hint;
    float    hint_t;
    bool     hinted[HN_N];
    bool     tick_done[11];

    uint32_t taps_seen, recenters_seen;
    bool     taps_synced;

    uint8_t  ev[ES_EV_Q], ev_arg[ES_EV_Q];
    volatile uint32_t ev_head;
} es_game_t;

typedef struct {
    es_view_t view;
    uint32_t  taps;                     /* counter of touches */
    bool      finger;                   /* a finger on the glass now */
    uint32_t  recenters;                /* counter of the button's recentrings */
} es_input_t;

/* first: the level or wave to start at (1 normally) */
void es_game_new(es_game_t *g, int kind, int mode, int diff, int first, uint32_t seed);
void es_game_demo(es_game_t *g, const es_view_t *v);
void es_game_step(es_game_t *g, const es_input_t *in, float dt);
/* hold time of a ghost, seconds (normal: centred; easy, the big one: finger) */
float es_hold_time(const es_game_t *g, int type);
