/*
 * Hockey - a match: the table, the two mallets and the puck, in millimetres.
 *
 * Seen from above, the playing surface is 560 mm across and 2*fy long, with
 * its centre at the origin: x across it, y along it. Side 0 defends the goal
 * at y = +fy and attacks towards -y; side 1 the other way. Each mallet stays
 * whole in its own half. On one watch the whole table is on the screen (fy
 * 345 mm, the screen's own shape); across two watches each screen is one
 * half and the table is much longer (fy 710 mm).
 *
 * The puck rides on air: it hardly slows down, it bounces off the rails and
 * the round corners, and a mallet hands it its own speed when it hits it.
 * Mallet and puck are swept against each other through every substep (the
 * time of contact is solved, not looked for at the end of the step), so a
 * fast mallet never passes through the puck; a puck squeezed against a rail
 * pushes the mallet back instead. The physics and the computer's hand come
 * from P4OS's 3D hockey, with the table's length and the speeds as
 * parameters instead of constants.
 *
 * Fixed steps of 1/240 s (HY_HZ), more substeps when something is fast, in
 * float. Nothing here knows LVGL, the screen or the link: tools/hy_harness.c
 * links it to let the computer play itself.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define HY_HZ        240
#define HY_DT        (1.0f / HY_HZ)

#define HY_FX        280.0f     /* half the width */
#define HY_GOAL_X    92.0f      /* half the goal's mouth */
#define HY_CORNER_R  60.0f
#define HY_PUCK_R    24.0f
#define HY_MALLET_R  40.0f
#define HY_POST_R    4.0f

#define HY_FY_SOLO   345.0f     /* the whole table on one screen */
#define HY_FY_LINK   710.0f     /* one half per screen */

/* what the match is doing */
enum {
    HY_ST_SERVE,      /* the puck lies on the table for the side that lost the last goal */
    HY_ST_PLAY,
    HY_ST_PENDING,    /* past side 1's line, waiting to know the other watch did not stop it */
    HY_ST_GOAL,       /* the puck went in: the light and the sound */
    HY_ST_END,
};

/* sounds the step asks for */
enum { HY_SND_HIT, HY_SND_HIT_SOFT, HY_SND_WALL, HY_SND_POST, HY_SND_GOAL, HY_SND_PLACE, HY_SND_END, HY_SND_N };

/* difficulty of the computer */
enum { HY_EASY, HY_NORMAL, HY_HARD, HY_CRACK, HY_DIFF_N };

typedef struct {
    float x, y;         /* the centre */
    float vx, vy;       /* as it moved in the last step */
    float r;
    float tx, ty;       /* where its hand wants it */
    float speed;        /* the most it moves, mm/s */
    float hit_t;        /* since it last touched the puck */
} hy_mallet_t;

/* what a side's hand (a finger, the computer) asks for */
typedef struct {
    bool  on;           /* false: the mallet stays where it is */
    float x, y;         /* the table's millimetres; kept in the side's half */
    float speed;        /* mm/s */
} hy_hand_t;

typedef struct {
    float react;        /* seconds behind the puck */
    float err;          /* mm of error, drifting */
    float speed;        /* mm/s it moves about */
    float strike;       /* mm/s of a shot */
    float aim;          /* 0..1: aims at the mouth's corners and off the rails */
    float predict;      /* 0..1: how well it reads a puck that will bounce */
    float reach;        /* mm from its goal it comes out to attack */
    float cool;         /* seconds after a shot before the next */
    float hesitate;     /* seconds a puck in its half waits before it goes for it */
} hy_ai_cfg_t;

#define HY_HIST 96      /* the puck's last positions (0.4 s), for the computer's lag */

enum { HY_AI_DEFEND, HY_AI_SET, HY_AI_SHOT, HY_AI_BACK };

typedef struct {
    int   mode;
    float mode_t;
    float err_x, err_v;
    float aim_x;        /* where in the far goal this shot goes */
    bool  bank;
    float cool;
    float wait;         /* the puck has been in its half for this long */
    uint32_t rnd;
} hy_ai_t;

typedef struct {
    /* the table and the rules */
    float fy;                   /* half the length */
    float home_y;               /* where a mallet waits, from the centre line */
    float vscale;               /* the computer's speeds and the puck's top speed */
    int   goals;                /* the match is to this many */

    /* two watches: on the host the guest's mallet is not solid (the guest
     * plays its own hits and sends the puck); on the guest the whole match
     * follows the host's and nothing is decided here */
    bool  solid[2];
    bool  follower;
    float pending_s;            /* a puck past side 1's line waits this long (0: counts at once) */

    hy_mallet_t m[2];
    float px, py, pvx, pvy;
    bool  puck_in;              /* on the table (or going into a goal) */

    int   state;
    float state_t;
    int   score[2];
    int   last_goal;            /* the side that scored */
    int   serve_side;
    float idle_t;               /* the puck has hardly moved for this long */
    int   last_touch;           /* side, -1 none */

    /* what happened, for the picture and the link */
    float hit_x, hit_y, hit_v;
    int   hit_side;
    uint32_t hits[2];           /* puck touches per side */
    uint32_t walls_n;

    /* the computer */
    bool  ai_on[2];
    hy_ai_cfg_t ai_cfg[2];
    hy_ai_t ai[2];
    float hist_x[HY_HIST], hist_y[HY_HIST], hist_vx[HY_HIST], hist_vy[HY_HIST];
    int   hist_at;

    /* counts (the harness, the log) */
    int   shots, rescues;
    float max_speed;

    /* sounds asked for by the step, and their loudness 0..255 */
    uint8_t snd[8], snd_vol[8];
    int   nsnd;
    float wall_t, hit_t;        /* the same sound again not too soon */

    uint32_t rnd;
    float t;                    /* seconds since the match began */
} hy_game_t;

void hy_ai_config(hy_ai_cfg_t *c, int diff);

/* the table (fy, hy_FY_*) and how many goals win; everything else at rest */
void hy_game_setup(hy_game_t *g, float fy, int goals);
/* a new match: who the computer plays (ai[side]) and how well; 'first'
 * is the side that gets the puck, -1 for a coin */
void hy_game_start(hy_game_t *g, bool ai0, int diff0, bool ai1, int diff1, int first);
/* one step of 1/240 s; hands[side] for the sides played by people (NULL: the computer, or nothing) */
void hy_game_step(hy_game_t *g, const hy_hand_t *hand0, const hy_hand_t *hand1);
/* the computer's hand for a side, once a step */
void hy_ai_hand(hy_game_t *g, int side, hy_hand_t *out);
/* a point kept where a side's mallet may be */
void hy_mallet_clamp(const hy_game_t *g, int side, float *x, float *y);
/* the puck as the other watch says it is (it hit it there): a goal that
 * was waiting is taken back */
void hy_game_set_puck(hy_game_t *g, float x, float y, float vx, float vy);
/* the puck alone, 'secs' ahead: the rails and the air, no mallets, no
 * goals. To bring a state from the other watch up to now. */
void hy_game_coast(hy_game_t *g, float secs);
int  hy_winner(const hy_game_t *g);
/* +1 for side 0 (its goal at +y), -1 for side 1 */
static inline float hy_dir(int side) { return side ? -1.0f : 1.0f; }
