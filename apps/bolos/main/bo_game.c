/*
 * BOLOS - the scoresheet (see bo_game.h)
 */
#include "bo_game.h"
#include "bo_phys.h"

#include <string.h>

void bo_score_new(bo_score_t *s)
{
    memset(s, 0, sizeof(*s));
    s->standing = 0x3FF;
    for (int f = 0; f < 10; f++) s->fr_first[f] = -1;
}

bool bo_score_over(const bo_score_t *s) { return s->over; }
uint16_t bo_score_standing(const bo_score_t *s) { return s->standing; }

/* pins next to each other: a foot apart */
static bool adjacent(int a, int b)
{
    float dx = bo_pin_spot[a][0] - bo_pin_spot[b][0], dy = bo_pin_spot[a][1] - bo_pin_spot[b][1];
    return dx * dx + dy * dy < 0.32f * 0.32f;
}

bool bo_is_split(uint16_t left)
{
    if (left & 1) return false;                 /* the head pin stands */
    int n = 0, first = -1;
    for (int i = 0; i < 10; i++)
        if (left & (1 << i)) {
            n++;
            if (first < 0) first = i;
        }
    if (n < 2) return false;
    /* are the standing pins one group? */
    uint16_t seen = (uint16_t)(1 << first), grow = 1;
    while (grow) {
        grow = 0;
        for (int i = 0; i < 10; i++) {
            if (!(left & (1 << i)) || (seen & (1 << i))) continue;
            for (int j = 0; j < 10; j++)
                if ((seen & (1 << j)) && adjacent(i, j)) {
                    seen |= (uint16_t)(1 << i);
                    grow = 1;
                    break;
                }
        }
    }
    return seen != left;
}

int bo_score_add(bo_score_t *s, int down, uint16_t left)
{
    if (s->over) return 0;
    int ev = 0;
    int f = s->frame;
    if (s->fr_first[f] < 0) s->fr_first[f] = (int8_t)s->nroll;
    s->roll[s->nroll++] = (int8_t)down;
    s->fr_n[f]++;
    bool full = s->standing == 0x3FF;
    if (down == 0) ev |= BO_EV_GUTTER;
    bool strike = full && down == 10;
    bool spare = !full && left == 0;
    if (strike) {
        ev |= BO_EV_STRIKE;
        s->run++;
        if (s->run == 2) ev |= BO_EV_DOUBLE;
        if (s->run >= 3) ev |= BO_EV_TURKEY;
    } else {
        s->run = 0;
    }
    if (spare) ev |= BO_EV_SPARE;
    if (full && !strike && bo_is_split(left)) {
        ev |= BO_EV_SPLIT;
        if (s->ball == 0) s->fr_split[f] = true;
    }

    if (f < 9) {
        if (strike || s->ball == 1) {
            s->frame++;
            s->ball = 0;
            s->standing = 0x3FF;
            ev |= BO_EV_FRAME | BO_EV_NEW_RACK;
        } else {
            s->ball = 1;
            s->standing = left;
        }
    } else {
        /* the tenth: a strike or a spare earns the third ball */
        int b0 = s->roll[s->fr_first[9]];
        if (s->ball == 0) {
            s->ball = 1;
            s->standing = strike ? 0x3FF : left;
            if (strike) ev |= BO_EV_NEW_RACK;
        } else if (s->ball == 1) {
            if (b0 == 10 || spare) {
                s->ball = 2;
                s->standing = (left == 0) ? 0x3FF : left;
                if (left == 0) ev |= BO_EV_NEW_RACK;
            } else {
                s->over = true;
            }
        } else {
            s->over = true;
        }
        if (s->over) ev |= BO_EV_FRAME | BO_EV_OVER;
    }
    if (s->over && bo_score_total(s) == 300) ev |= BO_EV_PERFECT;
    return ev;
}

int bo_score_frame_total(const bo_score_t *s, int f)
{
    int tot = 0;
    for (int k = 0; k <= f; k++) {
        int i = s->fr_first[k];
        if (i < 0) return -1;
        int n = s->fr_n[k];
        if (k == 9) {
            if (!s->over) return -1;
            for (int j = 0; j < n; j++) tot += s->roll[i + j];
            continue;
        }
        if (s->roll[i] == 10) {
            if (i + 2 >= s->nroll) return -1;
            tot += 10 + s->roll[i + 1] + s->roll[i + 2];
        } else {
            if (n < 2) return -1;
            int two = s->roll[i] + s->roll[i + 1];
            if (two == 10) {
                if (i + 2 >= s->nroll) return -1;
                tot += 10 + s->roll[i + 2];
            } else {
                tot += two;
            }
        }
    }
    return tot;
}

int bo_score_total(const bo_score_t *s)
{
    /* the last frame whose total is known, plus what is on the sheet after */
    int best = 0;
    for (int f = 9; f >= 0; f--) {
        int t = bo_score_frame_total(s, f);
        if (t >= 0) {
            best = t;
            /* the balls already thrown in later frames count at face value */
            for (int k = f + 1; k < 10; k++) {
                int i = s->fr_first[k];
                if (i < 0) break;
                for (int j = 0; j < s->fr_n[k]; j++) best += s->roll[i + j];
            }
            return best;
        }
    }
    for (int i = 0; i < s->nroll; i++) best += s->roll[i];
    return best;
}

char bo_score_mark(const bo_score_t *s, int f, int k)
{
    int i = s->fr_first[f];
    if (i < 0 || k >= s->fr_n[f]) return 0;
    int v = s->roll[i + k];
    if (f < 9) {
        if (k == 0) return v == 10 ? 'X' : (v == 0 ? '-' : (char)('0' + v));
        if (s->roll[i] + v == 10) return '/';
        return v == 0 ? '-' : (char)('0' + v);
    }
    /* the tenth: each ball against what it faced */
    int faced_full = 1;
    if (k > 0) {
        int prev = s->roll[i + k - 1];
        int before = k >= 2 ? s->roll[i + k - 2] : -1;
        bool prev_cleared = (prev == 10 && (k == 1 || before == 10 || before + prev == 10)) ||
                            (k == 2 && before != 10 && before + prev == 10);
        if (k == 1) prev_cleared = prev == 10;
        faced_full = prev_cleared;
        if (!faced_full && prev + v == 10) return '/';
    }
    if (faced_full && v == 10) return 'X';
    return v == 0 ? '-' : (char)('0' + v);
}

int bo_score_max(const bo_score_t *s)
{
    /* the rest of the game all strikes */
    bo_score_t t = *s;
    int guard = 0;
    while (!t.over && guard++ < 30) {
        int down = 0;
        for (int i = 0; i < 10; i++) down += (t.standing >> i) & 1;
        bo_score_add(&t, down, 0);
    }
    return bo_score_total(&t);
}
