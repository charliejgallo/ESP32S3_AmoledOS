/*
 * Reloj de ajedrez - the clock itself, without a screen.
 *
 * Two players, one running at a time. Everything is counted from a start
 * and never accumulated tick by tick: a player's time is what was in the
 * bank when the turn began minus what the turn has taken so far, so a late
 * or skipped frame costs nothing (a periodic lv_timer drifts, see
 * docs/APP-GUIDE.md). The screen asks for the time to show; this file
 * decides what a press, a pause and a flag do to it.
 *
 * Kept apart from LVGL so the bench (apps/reloj_ajedrez/bench) can run
 * every mode on the desktop with a fake clock.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    RA_FISCHER = 0,     /* the extra is added after each move                 */
    RA_BRONSTEIN,       /* what the move took comes back, up to the extra     */
    RA_DELAY,           /* the clock waits the extra before it starts counting */
    RA_TURN,            /* each turn has its own time; at zero it passes      */
    RA_HOURGLASS,       /* what one spends, the other gains                   */
    RA_MODES
} ra_mode_t;

typedef struct {
    uint8_t mode;       /* ra_mode_t                                   */
    int32_t base_s;     /* each player's time (a turn's, for RA_TURN)  */
    int32_t extra_s;    /* increment, Bronstein's or the delay         */
} ra_rhythm_t;

typedef enum {
    RA_READY = 0,       /* both clocks set, nobody running   */
    RA_RUN,
    RA_PAUSE,
    RA_FLAG,            /* someone ran out: the game is over */
} ra_state_t;

/* What ra_update() saw happen. */
typedef enum {
    RA_EV_NONE = 0,
    RA_EV_FLAG,         /* the player on turn ran out (state is now RA_FLAG) */
    RA_EV_TURN_OVER,    /* RA_TURN: the turn ran out and passed to the other */
} ra_event_t;

typedef struct {
    ra_rhythm_t r;
    ra_state_t  state;
    int         turn;          /* whose clock runs (or ran): 0 or 1; -1 before the start */
    int         flagged;       /* who ran out, -1 if nobody                    */
    int64_t     bank[2];       /* ms each had when the current turn began      */
    int64_t     turn_acc;      /* ms the current turn took before run_since    */
    uint64_t    run_since;     /* when the clock last started running          */
    int         moves[2];      /* turns each player has finished               */
    int         timeouts[2];   /* RA_TURN: turns lost to the clock             */
} ra_clock_t;

void    ra_reset(ra_clock_t *c, const ra_rhythm_t *r);

/* Player p presses their side: "I am done". Before the start, either side
 * may press and the OTHER one's clock starts, as on a chess clock (the one
 * with black presses). Returns false when the press does nothing: not p's
 * turn, paused or over. */
bool    ra_press(ra_clock_t *c, int p, uint64_t now);

void    ra_pause(ra_clock_t *c, uint64_t now);
void    ra_resume(ra_clock_t *c, uint64_t now);

/* Checks the running clock against zero. Call it every frame. */
ra_event_t ra_update(ra_clock_t *c, uint64_t now);

/* Player p's time as it should be shown, in ms (never below zero). */
int64_t ra_remaining(const ra_clock_t *c, int p, uint64_t now);

/* What the current turn has taken so far, in ms. */
int64_t ra_turn_elapsed(const ra_clock_t *c, uint64_t now);

/* RA_DELAY: ms of the delay still to go in this turn; 0 otherwise. */
int64_t ra_delay_left(const ra_clock_t *c, uint64_t now);
