/*
 * VITRAL - one finger, and the wrist
 *
 * The finger goes through aos_gesture (every sample of the touch task,
 * ~73 a second, with the chip's faults filtered), attached to a layer the
 * size of the screen under the buttons. Anywhere on it:
 *
 *   - drag sideways: the piece follows the finger, a column every STEP px
 *   - drag down: it comes down with the finger, a row every 1.15 STEP
 *   - flick down: drops it; flick up: puts it away (hold)
 *   - tap: turns it, clockwise on the right half, the other way on the left
 *   - tap on the held piece's box: hold
 *
 * That is P4OS's gesture set, which already played with one finger; what
 * changed is where the samples come from (P4OS read every finger raw each
 * frame for two players) and the flick's thresholds, in this screen's
 * pixels.
 *
 * A fast swipe on the v2 board may not reach the recogniser at all: the
 * CST816 detects it itself and stops sending points. So the chip's own
 * gesture (aos_ui_take_gesture) counts too, down = drop and up = hold, and
 * whichever comes second within 400 ms is ignored.
 *
 * With "tilt" in the options, tilting the watch sideways moves the piece:
 * past TILT_ON it steps a column, and keeps stepping, faster the more it
 * leans (TILT_SLOW..TILT_FAST ms). The level is the watch's position when
 * the game started or came back from the pause. Turning and dropping stay
 * on the finger.
 */
#include "vt_app.h"

#include "aos_gesture.h"
#include "aos_hal.h"
#include "aos_ui.h"

#include <math.h>
#include <string.h>

#define STEP        20.0f       /* px of finger per column              */
#define FLICK_V     1.1f        /* px/ms: faster than this is a flick   */
#define FLICK_END_V 900.0f      /* px/s at release, for a late flick    */
#define DEDUPE_MS   400
#define TILT_ON     0.16f       /* g sideways to start moving           */
#define TILT_FULL   0.45f       /* g for the fastest repeat             */
#define TILT_SLOW   260
#define TILT_FAST   70

static bool playing(const vt_app_t *a)
{
    return a->screen == SCR_GAME && !a->paused && !a->over && a->panel_kind == PANEL_NONE &&
           a->g.state == VT_PLAY && !a->closing;
}

void vt_input_reset(vt_app_t *a)
{
    memset(&a->f, 0, sizeof a->f);
    vt_soft(&a->g, false);
    a->tilt_zeroed = false;
    a->tilt_dir = 0;
}

static void flick_drop(vt_app_t *a, uint32_t now)
{
    if (now - a->last_flick_ms < DEDUPE_MS) return;
    a->last_flick_ms = now;
    vt_hard(&a->g);
}

static void flick_hold(vt_app_t *a, uint32_t now)
{
    if (now - a->last_flick_ms < DEDUPE_MS) return;
    a->last_flick_ms = now;
    if (a->g.mode != VT_MODE_PUZZLE) vt_hold(&a->g);
}

static bool in_hold_box(const vt_app_t *a, float x, float y)
{
    const vt_layout_t *L = &a->L;
    return a->g.mode != VT_MODE_PUZZLE && L->hx >= 0 && x >= L->hx - 10 && x < L->hx + L->nbox + 10 &&
           y >= L->hy - 22 && y < L->hy + L->nbox + 10;
}

/* the speed over the last ~70 ms, px/ms */
static void finger_speed(const vt_finger_t *f, float *vx, float *vy)
{
    *vx = *vy = 0;
    if (f->hn < 2) return;
    int last = (f->hn - 1) & 7;
    for (int k = 1; k < 8 && k < f->hn; k++) {
        int i = (f->hn - 1 - k) & 7;
        uint32_t dt = f->ht[last] - f->ht[i];
        if (dt >= 50 || k == f->hn - 1 || k == 7) {
            if (dt > 0) {
                *vx = (f->hx[last] - f->hx[i]) / (float)dt;
                *vy = (f->hy[last] - f->hy[i]) / (float)dt;
            }
            return;
        }
    }
}

static void finger_move(vt_app_t *a, uint32_t now)
{
    vt_finger_t *f = &a->f;
    vt_game_t *g = &a->g;
    if (f->spent) return;

    float dx = f->x - f->ax, dy = f->y - f->ay;
    int guard = 0;
    while (dx >= STEP && guard++ < 12) {
        vt_move(g, 1);
        f->ax += STEP;
        dx -= STEP;
        f->acted = true;
    }
    while (dx <= -STEP && guard++ < 24) {
        vt_move(g, -1);
        f->ax -= STEP;
        dx += STEP;
        f->acted = true;
    }

    float vx, vy;
    finger_speed(f, &vx, &vy);
    float tdy = f->y - f->y0;
    if (vy > FLICK_V && tdy > STEP * 1.6f && fabsf(vy) > 2.0f * fabsf(vx)) {
        flick_drop(a, now);
        f->spent = f->acted = true;
        return;
    }
    if (vy < -FLICK_V && tdy < -STEP * 1.6f && fabsf(vy) > 2.0f * fabsf(vx)) {
        flick_hold(a, now);
        f->spent = f->acted = true;
        return;
    }
    while (dy >= STEP * 1.15f && guard++ < 40) {
        vt_down(g);
        f->ay += STEP * 1.15f;
        dy -= STEP * 1.15f;
        f->acted = true;
    }
    /* moving back up re-anchors, so coming down again works at once */
    if (dy < -STEP) f->ay = f->y;
}

static void on_gesture(const aos_gesture_event_t *ev, void *user)
{
    vt_app_t *a = (vt_app_t *)user;
    if (!a || a->closing) return;
    vt_finger_t *f = &a->f;
    uint32_t now = ev->t_ms;
    if (!playing(a)) {
        f->on = false;
        return;
    }
    switch (ev->type) {
    case AOS_GESTURE_DRAG_BEGIN:
        memset(f, 0, sizeof *f);
        f->on = true;
        f->x0 = f->ax = f->x = ev->x;
        f->y0 = f->ay = f->y = ev->y;
        f->hx[0] = ev->x;
        f->hy[0] = ev->y;
        f->ht[0] = now;
        f->hn = 1;
        break;
    case AOS_GESTURE_DRAG: {
        if (!f->on) break;
        f->x = ev->x;
        f->y = ev->y;
        int h = f->hn & 7;
        f->hx[h] = f->x;
        f->hy[h] = f->y;
        f->ht[h] = now;
        f->hn++;
        finger_move(a, now);
        break;
    }
    case AOS_GESTURE_DRAG_END:
        if (f->on && !f->spent) {
            /* the flick that only showed at the release */
            float tdx = ev->x - f->x0, tdy = ev->y - f->y0;
            if (ev->vy > FLICK_END_V && tdy > STEP && fabsf(ev->vy) > 2.0f * fabsf(ev->vx) && fabsf(tdy) > fabsf(tdx))
                flick_drop(a, now);
            else if (ev->vy < -FLICK_END_V && tdy < -STEP && fabsf(ev->vy) > 2.0f * fabsf(ev->vx) &&
                     fabsf(tdy) > fabsf(tdx))
                flick_hold(a, now);
        }
#ifdef AOS_SIM_BUILTIN
        aos_hal_log("vitral", "touch: drag %+d,%+d px -> piece at %d,%d rot %d%s", (int)(ev->x - f->x0),
                    (int)(ev->y - f->y0), a->g.cur.x, a->g.cur.y, a->g.cur.rot, f->spent ? " (flick)" : "");
#endif
        f->on = false;
        a->f_end_ms = now;
        break;
    case AOS_GESTURE_TAP:
        if (in_hold_box(a, ev->x, ev->y)) {
            vt_hold(&a->g);
            break;
        }
        vt_rotate(&a->g, ev->x >= VT_W / 2 ? 1 : -1);
#ifdef AOS_SIM_BUILTIN
        aos_hal_log("vitral", "touch: tap at %d,%d -> rot %d", (int)ev->x, (int)ev->y, a->g.cur.rot);
#endif
        break;
    default:
        break;
    }
}

void vt_input_attach(vt_app_t *a)
{
    aos_gesture_attach(a->touch, AOS_GESTURE_FLAG_FAST_TAP, on_gesture, a);
}

/* -------------------------------------------------------------------------- */

static void read_tilt(vt_app_t *a, uint32_t now)
{
    if (a->imu_skip) {
        a->imu_skip--;
        return;
    }
    a->imu_skip = 1;
    aos_imu_t imu;
    if (!aos_hal_imu_read(&imu)) return;
    /* the board's axes (HARDWARE.md): the right of the screen is -ay */
    if (!a->tilt_zeroed) {
        a->tilt_zero = imu.ay;
        a->tilt_zeroed = true;
        a->tilt_dir = 0;
        return;
    }
    float h = -(imu.ay - a->tilt_zero);
    float m = fabsf(h);
    int dir = m < TILT_ON ? 0 : (h > 0 ? 1 : -1);
    if (dir != a->tilt_dir) {
        a->tilt_dir = (int8_t)dir;
        if (dir) {
            vt_move(&a->g, dir);
            a->tilt_next = now + TILT_SLOW;
        }
        return;
    }
    if (dir && (int32_t)(now - a->tilt_next) >= 0) {
        vt_move(&a->g, dir);
        float k = (m - TILT_ON) / (TILT_FULL - TILT_ON);
        if (k > 1) k = 1;
        a->tilt_next = now + (uint32_t)((float)TILT_SLOW - (float)(TILT_SLOW - TILT_FAST) * k);
    }
}

void vt_input_frame(vt_app_t *a, int chip_gesture)
{
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (!playing(a)) {
        a->f.on = false;
        return;
    }
    /* A slow swipe reaches both paths: if the recogniser followed this
     * finger and already moved or lowered the piece with it, the chip's
     * gesture is the same swipe, not a flick. */
    bool ours = a->f.on || (a->f.acted && now - a->f_end_ms < 500);
    if (!ours && chip_gesture == AOS_TOUCH_GESTURE_DOWN) flick_drop(a, now);
    else if (!ours && chip_gesture == AOS_TOUCH_GESTURE_UP) flick_hold(a, now);
    if (a->tilt) read_tilt(a, now);
}

#ifdef AOS_SIM_BUILTIN
/* VT_INPUT=1: the gestures, fed to the same handler the recogniser calls,
 * with made-up times; each line says what it expected and what happened. */
static void ev(vt_app_t *a, aos_gesture_type_t t, float x, float y, float vx, float vy, uint32_t ms)
{
    aos_gesture_event_t e;
    memset(&e, 0, sizeof e);
    e.type = t;
    e.x = x;
    e.y = y;
    e.vx = vx;
    e.vy = vy;
    e.scale = 1;
    e.t_ms = ms;
    on_gesture(&e, a);
}

static void drag(vt_app_t *a, float x0, float y0, float x1, float y1, uint32_t ms, int steps, uint32_t *t)
{
    ev(a, AOS_GESTURE_DRAG_BEGIN, x0, y0, 0, 0, *t);
    for (int i = 1; i <= steps; i++) {
        *t += ms / (uint32_t)steps;
        ev(a, AOS_GESTURE_DRAG, x0 + (x1 - x0) * (float)i / (float)steps, y0 + (y1 - y0) * (float)i / (float)steps, 0, 0,
           *t);
    }
    float sp = (float)ms > 0 ? 1000.0f / (float)ms : 0;
    ev(a, AOS_GESTURE_DRAG_END, x1, y1, (x1 - x0) * sp, (y1 - y0) * sp, *t);
    *t += 50;
}

static int s_ok, s_bad;
static void expect(const char *what, int want, int got)
{
    if (want == got) s_ok++;
    else s_bad++;
    aos_hal_log("vitral", "INPUT %-34s want %3d got %3d %s", what, want, got, want == got ? "ok" : "FAIL");
}

void vt_input_selftest(vt_app_t *a)
{
    vt_game_t *g = &a->g;
    uint32_t t = 100000;
    s_ok = s_bad = 0;
    a->last_flick_ms = 0;

    int x = g->cur.x;
    drag(a, 150, 200, 210, 203, 300, 6, &t);
    expect("slow drag 60 px right: +3 columns", x + 3, g->cur.x);
    x = g->cur.x;
    drag(a, 250, 300, 210, 300, 300, 6, &t);
    expect("slow drag 40 px left: -2 columns", x - 2, g->cur.x);

    int r = g->cur.rot;
    ev(a, AOS_GESTURE_TAP, 300, 220, 0, 0, t);
    expect("tap on the right half: turns +1", (r + 1) & 3, g->cur.rot);
    ev(a, AOS_GESTURE_TAP, 60, 300, 0, 0, t += 100);
    expect("tap on the left half: turns back", r, g->cur.rot);

    int y = g->cur.y;
    drag(a, 184, 150, 186, 150 + 3 * 23 + 2, 700, 10, &t);
    expect("slow drag 71 px down: +3 rows", y + 3, g->cur.y);

    uint8_t held = g->hold.type, cur = g->cur.type;
    drag(a, 184, 300, 186, 180, 80, 4, &t);
    expect("flick up: the piece is put away", cur, g->hold.type);
    expect("flick up: there was nothing held", 0xFF, held);
    t += 500;

    g->ev = 0;
    drag(a, 184, 120, 186, 260, 90, 4, &t);
    expect("flick down: dropped", 1, (g->ev & EV_HARD) ? 1 : 0);
    t += 500;

    /* a slow drag down the whole screen is lowering, never a drop */
    for (int k = 0; k < 40 && !g->has_cur; k++) vt_tick(g, 20);
    g->ev = 0;
    drag(a, 184, 60, 186, 200, 1400, 28, &t);
    expect("slow long drag down: lowered only", 0, (g->ev & EV_HARD) ? 1 : 0);
    t += 500;

    /* a tap on the held box swaps */
    for (int k = 0; k < 40 && !g->has_cur; k++) vt_tick(g, 20);
    g->hold_used = false;
    uint8_t before = g->hold.type;
    ev(a, AOS_GESTURE_TAP, a->L.hx + 20, a->L.hy + 20, 0, 0, t += 100);
    expect("tap on the held box: swaps", before, g->cur.type);

    /* the chip's flick right after our own drag of the same finger is ignored */
    for (int k = 0; k < 40 && !g->has_cur; k++) vt_tick(g, 20);
    g->ev = 0;
    drag(a, 184, 100, 186, 160, 600, 10, &t);
    a->f_end_ms = (uint32_t)aos_hal_uptime_ms();
    vt_input_frame(a, AOS_TOUCH_GESTURE_DOWN);
    expect("chip's DOWN after our drag: ignored", 0, (g->ev & EV_HARD) ? 1 : 0);
    a->f.acted = false;
    a->last_flick_ms = 0;
    vt_input_frame(a, AOS_TOUCH_GESTURE_DOWN);
    expect("chip's DOWN alone: drops", 1, (g->ev & EV_HARD) ? 1 : 0);

    aos_hal_log("vitral", "INPUT %d ok, %d failed", s_ok, s_bad);
}
#endif
