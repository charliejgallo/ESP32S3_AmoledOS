/*
 * ASTEROIDES - the hands: one finger, and the tilt of the watch
 *
 * The finger (the default): wherever it lands becomes the base of a stick
 * it carries with it. Dragged away from there the ship turns to where it
 * points; past half the stick's reach it also pushes, harder the further.
 * The base follows a finger that goes beyond the reach, so there is never
 * a wall. Lifted, the ship keeps its heading and drifts.
 *
 * The tilt: the watch tilted left or right turns the ship (as far as it is
 * tilted, as fast), and a finger anywhere on the screen pushes. The level
 * is taken when the game starts or comes back from the pause.
 *
 * Either way the gun fires on its own, a quick double tap anywhere is the
 * jump (a second finger landing too, where the glass sees two), and the
 * small round button at the top is the pause (so are the board's button
 * and going back).
 *
 * The steering finger comes from aos_touch_points(), the touch task's own
 * samples (some 70 a second), read from LVGL's timer: LVGL's input device
 * is read only every 33 ms. The taps come from aos_gesture, whose double
 * tap was tuned on the board: aos_touch_points() keeps a finger that
 * vanishes for up to ~120 ms (the chip drops samples), and two quick taps
 * there are one press.
 */
#include "ast_app.h"

#include "aos_gesture.h"
#include "aos_hal.h"

#include <math.h>
#include <string.h>

#define TAP_MOVE    14.0f   /* a tap moves less than this                 */
#define DEAD_PX     9.0f    /* the stick does nothing this close to its base */
#define TILT_RANGE  0.32f   /* g of tilt for the fastest turn             */
#define TILT_DEAD   0.05f

void ast_input_reset(ast_app_t *a)
{
    a->in.stick = false;
    a->in.sx = a->in.sy = 0;
    a->in.turn = 0;
    a->in.thrust = 0;
    memset(&a->fing, 0, sizeof a->fing);
    a->fing_second = 0;
    a->zeroed = false;
    a->jumps_seen = a->in.jumps;
}

static void read_tilt(ast_app_t *a)
{
    if (a->imu_skip > 0) {
        a->imu_skip--;
        return;
    }
    a->imu_skip = 2;            /* every third tick: some 40 a second */
    aos_imu_t imu;
    if (!aos_hal_imu_read(&imu)) return;
    /* HARDWARE.md: the right of the screen is -ay */
    if (!a->zeroed) {
        a->zero_ay = imu.ay;
        a->zeroed = true;
    }
    float s = -(imu.ay - a->zero_ay);
    if (s > -TILT_DEAD && s < TILT_DEAD) s = 0;
    else s = s > 0 ? (s - TILT_DEAD) / TILT_RANGE : (s + TILT_DEAD) / TILT_RANGE;
    if (s > 1) s = 1;
    if (s < -1) s = -1;
    a->in.turn += (s - a->in.turn) * 0.6f;
}

static void jump(ast_app_t *a)
{
    a->in.jumps = a->in.jumps + 1;
#if defined(AOS_SIM) || defined(AOS_SIM_BUILTIN)
    aos_hal_log("asteroides", "jump asked (%u)", (unsigned)a->in.jumps);
#endif
}

static bool on_pause(float x, float y)
{
    float dx = x - AST_PAUSE_X, dy = y - AST_PAUSE_Y;
    return dx * dx + dy * dy < (AST_PAUSE_R + 12) * (AST_PAUSE_R + 12);
}

static void lift(ast_app_t *a)
{
    a->fing.down = false;
    a->in.stick = false;
    a->in.thrust = 0;
}

/* aos_gesture's events, in LVGL's task */
void ast_input_gesture(ast_app_t *a, int type, float x, float y)
{
    if (a->state != ST_PLAY || !a->loaded || a->panel) return;
    if (type == AOS_GESTURE_TAP && on_pause(x, y)) {
        a->button_pause = true;
    } else if (type == AOS_GESTURE_DOUBLE_TAP && !on_pause(x, y)) {
        jump(a);
    }
}

void ast_input_poll(ast_app_t *a)
{
    aos_touch_point_t pt[2];
    aos_touch_points(pt);
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    ast_finger_t *f = &a->fing;
    const aos_touch_point_t *mine = NULL, *other = NULL;
    for (int i = 0; i < 2; i++) {
        if (!pt[i].down) continue;
        if (f->down && pt[i].id == f->id) mine = &pt[i];
        else if (!other) other = &pt[i];
    }
    if (f->down && !mine) lift(a);
    if (!f->down && other) {
        /* a finger lands */
        memset(f, 0, sizeof *f);
        f->down = true;
        f->id = other->id;
        f->x0 = f->x = other->x;
        f->y0 = f->y = other->y;
        f->t0 = now;
        f->pause = on_pause(other->x, other->y);
        mine = other;
        other = NULL;
    }
    /* a second finger that lands while the first steers: the jump */
    if (f->down && other && other->id != a->fing_second) {
        a->fing_second = other->id;
        jump(a);
    }
    if (f->down && mine) {
        f->x = mine->x;
        f->y = mine->y;
        float dx = f->x - f->x0, dy = f->y - f->y0;
        if (dx * dx + dy * dy > TAP_MOVE * TAP_MOVE) f->moved = true;
        if (!f->pause) {
            if (a->cfg.controls == CTL_FINGER) {
                float d = sqrtf(dx * dx + dy * dy);
                float R = (float)AST_STICK_R;
                if (d > R * 1.25f) {
                    /* the base comes after a finger that goes too far */
                    float k = (d - R * 1.25f) / d;
                    f->x0 += dx * k;
                    f->y0 += dy * k;
                    dx = f->x - f->x0;
                    dy = f->y - f->y0;
                    d = R * 1.25f;
                }
                a->in.cx = f->x0;
                a->in.cy = f->y0;
                a->in.sx = dx / R;
                a->in.sy = dy / R;
                a->in.stick = d > DEAD_PX;
            } else {
                a->in.thrust = 1.0f;
            }
        }
    }
    if (a->cfg.controls == CTL_TILT) read_tilt(a);
    else a->in.turn = 0;
}

static float push_of(float m)
{
    /* part way only turns; past half way it pushes, harder the further */
    if (m < 0.55f) return 0;
    float t = (m - 0.45f) / 0.5f;
    return t > 1 ? 1 : t;
}

void ast_input_hand(ast_app_t *a, ag_hand_t *h)
{
    const ast_in_t *in = &a->in;
    memset(h, 0, sizeof *h);
    if (a->cfg.controls == CTL_FINGER) {
        if (in->stick) {
            float sx = in->sx, sy = in->sy;
            h->aim = true;
            h->ax = sx;
            h->ay = sy;
            h->thrust = push_of(sqrtf(sx * sx + sy * sy));
        }
    } else {
        h->turn = in->turn;
        h->thrust = in->thrust;
    }
    h->fire = true;
    uint32_t j = in->jumps;
    if (j != a->jumps_seen) {
        a->jumps_seen = j;
        h->jump = true;
    }
}
