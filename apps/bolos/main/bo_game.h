/*
 * BOLOS - the scoresheet: ten frames, strikes, spares and the tenth
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

enum {
    BO_EV_STRIKE   = 1 << 0,
    BO_EV_SPARE    = 1 << 1,
    BO_EV_SPLIT    = 1 << 2,
    BO_EV_GUTTER   = 1 << 3,            /* nothing down */
    BO_EV_DOUBLE   = 1 << 4,
    BO_EV_TURKEY   = 1 << 5,            /* three or more in a row */
    BO_EV_NEW_RACK = 1 << 6,            /* the next ball faces ten pins */
    BO_EV_FRAME    = 1 << 7,            /* a frame was closed */
    BO_EV_OVER     = 1 << 8,
    BO_EV_PERFECT  = 1 << 9,
};

typedef struct {
    int8_t   roll[21];                  /* pins per ball, in order */
    int      nroll;
    int8_t   fr_first[10];              /* index of each frame's first ball */
    int8_t   fr_n[10];                  /* its balls */
    bool     fr_split[10];              /* the first ball left a split */
    int      frame, ball;               /* the next ball */
    uint16_t standing;                  /* the pins it faces */
    int      run;                       /* strikes in a row */
    bool     over;
} bo_score_t;

void     bo_score_new(bo_score_t *s);
bool     bo_score_over(const bo_score_t *s);
uint16_t bo_score_standing(const bo_score_t *s);
/* a ball knocked 'down' of what stood, leaving 'left' */
int      bo_score_add(bo_score_t *s, int down, uint16_t left);
int      bo_score_total(const bo_score_t *s);
/* the running total up to frame f, or -1 while its bonus is pending */
int      bo_score_frame_total(const bo_score_t *s, int f);
/* the mark of ball k of frame f: 'X', '/', '-', '1'..'9', or 0 */
char     bo_score_mark(const bo_score_t *s, int f, int k);
/* the most a game can still reach from here */
int      bo_score_max(const bo_score_t *s);
bool     bo_is_split(uint16_t left);
