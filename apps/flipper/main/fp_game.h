/*
 * FLIPPER - the rules
 *
 *  - three balls a game; the best score is kept;
 *  - the TOP LANES: rolling through lights them, the flippers move the lit
 *    ones round (lane change); all three raise the bonus MULTIPLIER (x2..x5).
 *    At each launch one blinks: rolling through it first is the skill shot;
 *  - the INLANES and OUTLANES light as the ball rolls down them; all four
 *    relight the KICKBACK in the left outlane (lit at the start of a game);
 *  - the DROP TARGETS, all down, light the LOCK at the saucer; two locked
 *    balls start MULTIBALL (three balls), with the JACKPOT at the ramp;
 *  - three RAMPS light the EXTRA BALL at the saucer;
 *  - an ORBIT right after a ramp is a combo, worth double;
 *  - a ball saver for the first seconds of each ball, longer in multiball;
 *  - nudging the watch shakes the table: twice too hard and it is TILT (the
 *    flippers die and the ball's bonus is lost);
 *  - the bonus, times the multiplier, is counted at the end of each ball.
 */
#pragma once

#include "fp_phys.h"

enum { GS_IDLE, GS_PLAY, GS_BALL_END, GS_OVER };

enum {
    MSG_NONE,
    MSG_MULTIBALL, MSG_JACKPOT, MSG_EXTRA_BALL, MSG_EXTRA_LIT,
    MSG_LOCK_LIT, MSG_LOCKED, MSG_SKILL, MSG_SAVED, MSG_WARNING,
    MSG_TILT, MSG_BONUS, MSG_SHOOT_AGAIN, MSG_MULT, MSG_COMBO,
    MSG_KICKBACK, MSG_BALL, MSG_GAME_OVER,
    MSG_N
};

enum {
    SND_NONE, SND_FLIP, SND_BUMP, SND_SLING, SND_DROP, SND_LANE, SND_RAMP,
    SND_JACKPOT, SND_MULTI, SND_DRAIN, SND_LAUNCH, SND_SAUCER, SND_KICK,
    SND_EXTRA, SND_TILT, SND_WARN, SND_TICK, SND_WALL, SND_ORBIT, SND_DROPS,
};

typedef struct {
    bool  flip[2];
    float pull;                 /* 0..1 while the plunger is drawn back    */
    bool  launch;               /* the plunger let go this step            */
    float power;
} fp_input_t;

#define FP_SND_Q 16

typedef struct {
    fp_phys_t ph;
    const fp_table_t *t;
    int      state;
    uint32_t score, best;
    int      ball;              /* 1..3                                    */
    int      extra_balls;
    bool     extra_lit;
    int      locks;
    bool     lock_lit;
    bool     multiball;
    int      mb_serve;          /* balls still to put in for multiball     */
    float    mb_wait;
    uint32_t jackpot;
    int      mult;              /* 1..5                                    */
    uint32_t bonus;
    uint8_t  top_lit[3];
    uint8_t  lane_lit[4];       /* outl, inl, inr, outr                    */
    int      skill_lane;        /* -1 none                                 */
    float    skill_t;
    int      ramps;             /* towards the extra ball                  */
    float    combo_t;
    float    save_t;            /* ball saver: seconds left                */
    bool     save_armed;        /* starts with the ball's first launch     */
    float    auto_t;            /* > 0: the ball on the plunger goes by itself */
    float    drops_t;           /* > 0: the bank comes back up             */
    float    tilt_meter;
    bool     warned;
    bool     tilted;
    int      msg;
    float    msg_t;
    uint32_t msg_val;
    float    end_t;             /* GS_BALL_END: counting the bonus         */
    uint32_t bonus_left;
    float    tick_t;
    float    cheat_t;           /* development: when the ball goes up the ramp */
    bool     new_best;
    float    time;
    float    shake;             /* seconds the table shakes (drawing)      */
    float    shake_x, shake_y;
    /* stats, for the harness and the log */
    uint32_t n_ramps, n_jackpots, n_multiballs, n_drains, n_saves, n_tilts;
    uint32_t n_locks, n_banks, n_saucers, n_extra;
    /* sounds for the app to play */
    uint8_t  snd[FP_SND_Q];
    volatile uint32_t snd_head; /* written by the game's side              */
} fp_game_t;

bool fp_game_init(fp_game_t *g, const fp_table_t *t);
void fp_game_free(fp_game_t *g);
void fp_game_new(fp_game_t *g);
void fp_game_step(fp_game_t *g, float dt, const fp_input_t *in);
/* a shove of the watch: (dx, dy) in screen axes, g's worth */
void fp_game_nudge(fp_game_t *g, float dx, float dy);
/* 0 off, 1 lit; blinking ones alternate on time */
bool fp_game_lamp(const fp_game_t *g, int lamp);
/* development: 1 starts multiball now, 2 lights lamps, 3 ends the game, 4 a ball up the ramp */
void fp_game_cheat(fp_game_t *g, int what);
/* the bot: what a decent player would press now (harness, FLIP_AUTO) */
void fp_game_bot(fp_game_t *g, fp_input_t *in, float dt);
