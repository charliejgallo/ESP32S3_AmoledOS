/*
 * RUEDAS - the geometry, which is the game.
 *
 * A puzzle is a handful of closed TRACKS, each carrying beads in evenly
 * spaced SLOTS. A slot that lies on two tracks at once is a crossing: the
 * bead sitting there belongs to both, and turning either track carries it
 * away. That is the only way a bead gets from one wheel to another.
 *
 * Every track is the same shape with different numbers: the points at
 * distance 'rad' from a vertical segment of length 'len' (the spine). With
 * len == 0 that is a circle; with len > 0 it is a racetrack, two half circles
 * joined by two straights, and two racetracks side by side share a whole
 * straight -- the figure-of-eight of the wooden maze.
 *
 * Positions along a track are measured in SLOT UNITS: u = 3 is slot 3, and
 * u = 3.5 is halfway to slot 4, which is how a turn is animated and how a
 * finger is followed. Clockwise on screen (y down) is +u.
 *
 * The goal: every slot that belongs to one track only holds that track's
 * colour, and every crossing holds a pearl. Beads of a colour are identical,
 * so the solved state is a single colouring, and a level is the solved state
 * scrambled by a sequence of turns written in rd_levels.c.
 *
 * No LVGL, no HAL: tools/rd_harness.c compiles this with plain cc to solve
 * and verify every level.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RD_MAX_TRACKS   5
#define RD_MAX_N        14      /* slots on one track                    */
#define RD_MAX_SLOTS    40
#define RD_PEARL        5       /* the colour of a crossing              */
#define RD_NCOLORS      6       /* five track colours and the pearl      */

#define RD_CX           184.0f  /* where the layouts are centred         */
#define RD_CY           222.0f

typedef struct {
    float cx, cy;   /* middle of the spine                               */
    float len;      /* length of the vertical spine; 0 is a circle       */
    float rad;
    int   n;        /* slots                                             */
    float phase;    /* slot 0 sits this many slots along from the start  */
} rd_track_t;

typedef enum {
    RD_LAY_PAR = 0,     /* two wheels touching at one point              */
    RD_LAY_CRUCE,       /* two rings crossing at two points              */
    RD_LAY_OCHO,        /* two racetracks sharing a straight             */
    RD_LAY_CADENA,      /* three wheels in a chain                       */
    RD_LAY_FLOR,        /* a wheel with three around it                  */
    RD_LAY_TREBOL,      /* three rings over each other                   */
    RD_LAY_CRUZ,        /* a wheel with four around it                   */
    RD_LAY_COUNT
} rd_layout_t;

typedef struct {
    int        layout;
    int        ntracks;
    rd_track_t tr[RD_MAX_TRACKS];
    int        bead_d;                     /* bead diameter, px           */
    int        nslots;
    float      sx[RD_MAX_SLOTS];           /* slot centres, screen px     */
    float      sy[RD_MAX_SLOTS];
    int8_t     owner[RD_MAX_SLOTS];        /* its track (the first one)   */
    int8_t     owner2[RD_MAX_SLOTS];       /* the second, or -1: private  */
    uint8_t    cyc[RD_MAX_TRACKS][RD_MAX_N]; /* slot at each position    */
    uint8_t    goal[RD_MAX_SLOTS];         /* colour of each slot, solved */
    bool       hub[RD_MAX_TRACKS];         /* the centre is free for a knob */
} rd_geom_t;

/* Builds a layout. False if the id is unknown or the slots do not fit the
 * limits above (which the harness would have caught first). */
bool rd_geom_build(rd_geom_t *g, int layout);

/* A layout's name, Spanish, wrapped in N_() where the table lives. */
const char *rd_layout_name(int layout);

float rd_track_perimeter(const rd_track_t *t);
float rd_track_spacing(const rd_track_t *t);            /* px per slot  */
void  rd_track_point(const rd_track_t *t, float u, float *x, float *y);
/* The outward direction of the track at u (unit vector, away from spine). */
void  rd_track_normal(const rd_track_t *t, float u, float *nx, float *ny);
/* The nearest point of the track to (x, y): returns its u (not wrapped) and
 * writes the distance to it. */
float rd_track_project(const rd_track_t *t, float x, float y, float *dist);
/* Distance from (x, y) to the spine segment: < rad is inside the track. */
float rd_track_spine_dist(const rd_track_t *t, float x, float y);

/* k slots clockwise (any sign, any size). */
void rd_rotate(const rd_geom_t *g, uint8_t *col, int track, int k);
bool rd_solved(const rd_geom_t *g, const uint8_t *col);
void rd_reset(const rd_geom_t *g, uint8_t *col);

/* A scramble is a run of turns, "a3b5a1": a track letter (a = track 0) and
 * how many slots clockwise. Returns the number of turns, or -1 if malformed
 * (bad letter, track out of range, amount not in 1..n-1). */
int  rd_parse_scramble(const rd_geom_t *g, const char *s,
                       int *tracks, int *amounts, int max);
bool rd_apply_scramble(const rd_geom_t *g, uint8_t *col, const char *s);

/* --------------------------------------------------------------------------
 * The move count. A move is one turn of one wheel, by any amount: a finger
 * that drags a wheel five slots in one go made one move, not five. Two turns
 * of the same wheel in a row are one move, and a turn that undoes the
 * previous one of the same wheel takes it back off the count. That is the
 * metric the solver measures, so a three-star result means "as few turns as
 * the best possible".
 * -------------------------------------------------------------------------- */

#define RD_MAX_HIST 96

typedef struct {
    int     len;
    int8_t  track[RD_MAX_HIST];
    int8_t  amount[RD_MAX_HIST];    /* net slots, normalised to (-n/2, n/2] */
} rd_hist_t;

void rd_hist_clear(rd_hist_t *h);
/* Records a turn already applied to the state. */
void rd_hist_push(rd_hist_t *h, const rd_geom_t *g, int track, int k);
/* Takes the last move off: returns false if empty, else what to turn (the
 * inverse, already) so the caller can animate it. */
bool rd_hist_pop(rd_hist_t *h, int *track, int *k);

/* Stars for a finished level: 3 at the minimum, 2 a little over, 1 else. */
int  rd_stars(int moves, int min);
int  rd_two_star_limit(int min);

#ifdef __cplusplus
}
#endif
