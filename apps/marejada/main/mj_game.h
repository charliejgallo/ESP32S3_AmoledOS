/*
 * MAREJADA - the race: the skis on the water, the rivals, the modes
 *
 * Knows nothing of drawing nor of the watch: main/mj_scene.c draws it, and
 * tools/ runs it on the Mac.
 */
#pragma once

#include "mj.h"
#include "mj_sea.h"
#include "mj_world.h"

#define GM_MAXR   8                 /* skis at once                           */
#define GM_TEAMS  4                 /* relay                                  */
#define GM_LEGS   3

enum { GM_RACE = 0, GM_RELAY, GM_GATES, GM_TRIAL, GM_FREE, GM_LINK, GM_MODES };
enum { CR_AGIL = 0, CR_CLASICA, CR_POTENTE, CR_LANCHA, CR_N };
enum { DF_EASY = 0, DF_NORMAL, DF_HARD, DF_N };

typedef struct {
    float vmax, acc, turn, grip, mass, half, bow;   /* m/s, m/s2, rad/s, 1/s, -, m, m */
} craft_t;
extern const craft_t g_craft[CR_N];

/* what happened, for the sound and the banners */
enum {
    EV_COUNT = 1 << 0, EV_GO = 1 << 1, EV_BUOY = 1 << 2, EV_MISS = 1 << 3, EV_LAP = 1 << 4, EV_LAST = 1 << 5, EV_FINISH = 1 << 6,
    EV_CRASH = 1 << 7, EV_BUMP = 1 << 8, EV_SPLASH = 1 << 9, EV_TURBO = 1 << 10, EV_JUMP = 1 << 11, EV_RELAY = 1 << 12,
    EV_TIMEUP = 1 << 13, EV_LOW = 1 << 14, EV_WRONG = 1 << 15, EV_BEST = 1 << 16, EV_PASS = 1 << 17, EV_LAND = 1 << 18, EV_RESCUE = 1 << 19,
};

typedef struct {
    bool  on, ai, remote;
    int   craft, team, look;        /* look: whose colours, 0 is the player   */
    /* the body */
    v3    pos, vel;
    float yaw, pitch, roll, yawv, pitchv, rollv;
    float wy;                       /* the water under it                     */
    float wet;                      /* 0 in the air .. 1 floating low         */
    float air;                      /* seconds since it left the water        */
    float speed;                    /* along the bow, m/s                     */
    float slip;                     /* sideways, m/s                          */
    /* the controls */
    float in_steer, in_gas, in_brake;
    bool  in_turbo;
    float steer;                    /* the handlebar, smoothed, -1..1         */
    float gas;
    float turbo;                    /* what is left, 0..1                     */
    bool  boosting;
    float weak;                     /* a missed buoy: seconds without power   */
    float stun;                     /* after a crash                          */
    float splash;                   /* this step's landing, m/s               */
    /* the rider */
    float lean, stand, tuck;
    /* the race */
    int   at;                       /* the course point it is by              */
    float along;                    /* metres past that point                 */
    int   lap;
    float prog;                     /* metres since the start line            */
    int   nextb;                    /* the buoy it has to pass                */
    int   missed;
    bool  done;
    float time, lap_t0, best_lap;
    int   place;
    float wrong;                    /* seconds going the other way            */
    float stuck;                    /* seconds with the gas open, going nowhere */
    /* the pilot */
    float skill, lane, wob, wobt;
    uint32_t rng;
    /* relay */
    bool  waiting;                  /* by the line, for the team mate         */
    bool  fresh;                    /* it just took over: the line it is about to cross is that same one */
    float coast;                    /* seconds since it handed over           */
    /* the link: where the other watch says it is */
    v3    net_pos, net_vel;
    float net_yaw, net_age;
} racer_t;

/* the ghost of the best time: ten samples a second */
typedef struct { int16_t x, z; int16_t yaw; int8_t roll, pitch; } ghost_s;
#define GHOST_MAX 3000              /* five minutes                           */

typedef struct {
    const world_t *w;
    sea_t   *sea;
    int      mode, diff, laps;
    bool     reverse;
    int      n;                     /* skis                                   */
    racer_t  r[GM_MAXR];
    int      me;                    /* the player's                           */
    int      team_craft[GM_LEGS];
    float    t;                     /* since GO; negative while it counts     */
    int      count;                 /* 3, 2, 1, 0                             */
    uint32_t ev;                    /* the player's, since last cleared       */
    bool     over;                  /* the player finished, or ran out        */
    float    over_t;
    float    tleft;                 /* GM_GATES                               */
    int      gates;
    int      leg[GM_TEAMS];
    float    len;                   /* the course, metres                     */
    /* the ghost */
    ghost_s *rec, *ghost;           /* GHOST_MAX each, or NULL                */
    int      nrec, nghost;
    float    rec_acc;
    bool     ghost_on;
    uint32_t rng;
    float    air_best;              /* the longest jump                       */
} game_t;

/* the course as this race runs it (it may be reversed) */
void game_path(const game_t *g, int i, float *x, float *z);
/* buoy k in the order of this race: where, at which point, on which side */
typedef struct { float x, z; int at, side, idx; } buoy_t;
buoy_t game_buoy(const game_t *g, int k);

void game_start(game_t *g, const world_t *w, sea_t *sea, int mode, int diff, int laps, bool reverse, int craft, const int team[GM_LEGS], uint32_t seed);
void game_step(game_t *g, float dt);
/* the player's order now, 1 is first; and of how many */
int  game_place(const game_t *g, int *of);
/* the ghost at this moment; false: there is none */
bool game_ghost_at(const game_t *g, v3 *pos, float *yaw, float *pitch, float *roll);
/* drives racer i as the pilot would (the demo, and the simulator's switch) */
void game_pilot(game_t *g, int i, float dt);
