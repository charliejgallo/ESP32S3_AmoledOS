/*
 * Reloj de ajedrez - the clock itself, without a screen. See ra_clock.h.
 */
#include "ra_clock.h"

#include <string.h>

void ra_reset(ra_clock_t *c, const ra_rhythm_t *r)
{
    memset(c, 0, sizeof *c);
    c->r       = *r;
    c->state   = RA_READY;
    c->turn    = -1;
    c->flagged = -1;
    c->bank[0] = c->bank[1] = (int64_t)r->base_s * 1000;
}

int64_t ra_turn_elapsed(const ra_clock_t *c, uint64_t now)
{
    int64_t e = c->turn_acc;
    if (c->state == RA_RUN && now > c->run_since) {
        e += (int64_t)(now - c->run_since);
    }
    return e;
}

int64_t ra_delay_left(const ra_clock_t *c, uint64_t now)
{
    if (c->r.mode != RA_DELAY || c->turn < 0 || c->state == RA_FLAG) {
        return 0;
    }
    int64_t left = (int64_t)c->r.extra_s * 1000 - ra_turn_elapsed(c, now);
    return left > 0 ? left : 0;
}

/* What the running turn has taken off the clock of the player on turn. */
static int64_t charged(const ra_clock_t *c, int64_t e)
{
    if (c->r.mode == RA_DELAY) {
        int64_t d = (int64_t)c->r.extra_s * 1000;
        return e > d ? e - d : 0;
    }
    return e;
}

int64_t ra_remaining(const ra_clock_t *c, int p, uint64_t now)
{
    int64_t v = c->bank[p];
    if (c->turn >= 0 && (c->state == RA_RUN || c->state == RA_PAUSE)) {
        int64_t e = ra_turn_elapsed(c, now);
        if (p == c->turn) {
            v -= charged(c, e);
        } else if (c->r.mode == RA_HOURGLASS) {
            v += e;
        }
    }
    return v > 0 ? v : 0;
}

/* Closes the running turn of player p and hands the clock to the other. */
static void end_turn(ra_clock_t *c, int p, uint64_t now)
{
    int64_t e     = ra_turn_elapsed(c, now);
    int64_t extra = (int64_t)c->r.extra_s * 1000;

    switch (c->r.mode) {
    case RA_FISCHER:
        c->bank[p] += extra - e;
        break;
    case RA_BRONSTEIN:
        c->bank[p] -= e - (e < extra ? e : extra);
        break;
    case RA_DELAY:
        c->bank[p] -= charged(c, e);
        break;
    case RA_TURN:
        c->bank[p] = (int64_t)c->r.base_s * 1000;    /* a fresh turn next time */
        break;
    case RA_HOURGLASS:
        c->bank[p]     -= e;
        c->bank[1 - p] += e;
        break;
    default:
        break;
    }
    if (c->bank[p] < 0) {
        c->bank[p] = 0;
    }
    c->moves[p]++;
    c->turn      = 1 - p;
    c->turn_acc  = 0;
    c->run_since = now;
}

bool ra_press(ra_clock_t *c, int p, uint64_t now)
{
    if (p < 0 || p > 1) {
        return false;
    }
    if (c->state == RA_READY) {
        /* the one who presses waits: the other starts */
        c->turn      = 1 - p;
        c->turn_acc  = 0;
        c->run_since = now;
        c->state     = RA_RUN;
        return true;
    }
    if (c->state != RA_RUN || p != c->turn) {
        return false;
    }
    /* a press that comes after the flag fell (a late frame) does not save it */
    if (ra_update(c, now) != RA_EV_NONE) {
        return false;
    }
    end_turn(c, p, now);
    return true;
}

void ra_pause(ra_clock_t *c, uint64_t now)
{
    if (c->state != RA_RUN) {
        return;
    }
    c->turn_acc = ra_turn_elapsed(c, now);
    c->state    = RA_PAUSE;
}

void ra_resume(ra_clock_t *c, uint64_t now)
{
    if (c->state != RA_PAUSE) {
        return;
    }
    c->run_since = now;
    c->state     = RA_RUN;
}

ra_event_t ra_update(ra_clock_t *c, uint64_t now)
{
    if (c->state != RA_RUN) {
        return RA_EV_NONE;
    }
    int p = c->turn;
    int64_t e = ra_turn_elapsed(c, now);
    if (c->bank[p] - charged(c, e) > 0) {
        return RA_EV_NONE;
    }
    if (c->r.mode == RA_TURN) {
        /* the turn is lost, not the game: it passes at the very instant the
         * time ran out, so a late frame does not eat the next one's */
        uint64_t at = now - (uint64_t)(e - c->bank[p]);
        c->timeouts[p]++;
        end_turn(c, p, at);
        return RA_EV_TURN_OVER;
    }
    c->bank[p]  = 0;
    c->turn_acc = 0;
    c->flagged  = p;
    c->state    = RA_FLAG;
    return RA_EV_FLAG;
}
