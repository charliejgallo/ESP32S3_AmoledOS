/*
 * FLIPPER - the table: what is where
 *
 * One table, 368 x 720 px (the screen's width, a screen and a half tall),
 * in the screen's own pixels: y grows down the slope, towards the flippers.
 * Everything the ball meets is a segment or a circle; the same lists are
 * what the background is painted from (fp_draw.c), so what is seen is what
 * is hit.
 *
 *   arch over the top, plunger lane on the right (x 338..362)
 *   three top lanes under the arch, three pop bumpers under them
 *   a ramp from the right of the bumpers, over the top, down the left
 *   to the left inlane; a bank of three drop targets on the left; a
 *   saucer under the bumpers; an orbit lane on each side
 *   slingshots, inlanes and outlanes, two flippers, a kickback on the left
 *
 * Nothing here knows LVGL or the rules.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define FP_W        368
#define FP_H        720
#define FP_BALL_R   8.0f

#define FP_MAX_SEG  96
#define FP_MAX_CIRC 40
#define FP_MAX_TRIG 20
#define FP_MAX_LAMP 32
#define FP_RAMP_PTS 40

enum { MAT_WALL, MAT_RUBBER, MAT_POST, MAT_METAL, MAT_FLIP, MAT_PLASTIC, MAT_N };

/* the objects the rules care about (a segment or circle points at one) */
enum {
    OB_BUMP0, OB_BUMP1, OB_BUMP2,
    OB_SLING_L, OB_SLING_R,
    OB_DROP0, OB_DROP1, OB_DROP2,
    OB_GATE,        /* the one-way flap at the top of the plunger lane */
    OB_N
};
#define OB_IS_DROP(o) ((o) >= OB_DROP0 && (o) <= OB_DROP2)

/* what a segment is drawn as */
enum {
    VS_NONE,        /* not drawn (drawn by something else)              */
    VS_RAIL,        /* the cabinet's walls and guides: a neon tube      */
    VS_RUBBER,      /* a rubber band (sling faces): thicker, warmer     */
    VS_DROP,        /* a drop target: drawn every frame while it is up  */
};

typedef struct {
    float   x0, y0, x1, y1;
    float   dx, dy, len;        /* unit direction a -> b, length          */
    uint8_t mat;
    int8_t  obj;                /* OB_*, -1 none                          */
    uint8_t vis;                /* VS_*                                   */
    uint8_t oneway;             /* only stops a ball on its left (a -> b) */
    uint32_t col;               /* 0xRRGGBB                               */
} fp_seg_t;

typedef struct {
    float   x, y, r;
    uint8_t mat;
    int8_t  obj;
    uint8_t vis;                /* 0 hidden, 1 a post, 2 a bumper         */
    uint32_t col;
} fp_circ_t;

/* lines that notice a ball crossing them */
enum {
    TR_TOP0, TR_TOP1, TR_TOP2,
    TR_OUTL, TR_INL, TR_INR, TR_OUTR,
    TR_ORBIT_L, TR_ORBIT_R,
    TR_KICKBACK,
    TR_RAMP,        /* the ramp's mouth: crossing it upwards takes the ramp */
    TR_LANE,        /* the top of the plunger lane: the ball has left       */
    TR_N
};

typedef struct {
    float x0, x1, y;            /* horizontal lines, x0 < x1 */
} fp_trig_t;

/* lamps (inserts): painted dim in the background, lit by the rules */
enum {
    LA_TOP0, LA_TOP1, LA_TOP2,
    LA_OUTL, LA_INL, LA_INR, LA_OUTR,
    LA_KICK,
    LA_DROP0, LA_DROP1, LA_DROP2,
    LA_LOCK, LA_EXTRA,
    LA_RAMP, LA_JACKPOT,
    LA_ORBIT_L, LA_ORBIT_R,
    LA_X2, LA_X3, LA_X4, LA_X5,
    LA_SAVE,
    LA_N
};

enum { LS_DOT, LS_ARROW, LS_RING, LS_DIGIT, LS_BAR };

typedef struct {
    float    x, y;
    float    ang;               /* LS_ARROW: where it points (rad, y down) */
    uint8_t  shape;
    uint8_t  size;              /* radius-ish, px                          */
    uint8_t  digit;             /* LS_DIGIT                                */
    uint32_t col;
} fp_lamp_t;

typedef struct {
    float x, y, len, r0, r1;    /* pivot, length to the tip's centre, radii */
    float rest, up;             /* direction pivot -> tip, radians, y down  */
} fp_flipdef_t;

typedef struct {
    int   n;
    float x[FP_RAMP_PTS], y[FP_RAMP_PTS], h[FP_RAMP_PTS];
    float s[FP_RAMP_PTS];       /* distance along the path to point i       */
    float total;
    float exit_speed;
} fp_ramp_t;

typedef struct {
    int        nseg, ncirc;
    fp_seg_t   seg[FP_MAX_SEG];
    fp_circ_t  circ[FP_MAX_CIRC];
    fp_trig_t  trig[TR_N];
    fp_lamp_t  lamp[LA_N];
    fp_flipdef_t flip[2];
    fp_ramp_t  ramp;
    float      grav;            /* px/s^2 down the table                   */
    float      plunger_x, plunger_y;
    float      saucer_x, saucer_y;
    float      bump_r;
    /* the bank of drop targets: where each one stands (drawn while up) */
    int        drop_seg[3];
} fp_table_t;

/* builds the one table */
void fp_table_build(fp_table_t *t);
