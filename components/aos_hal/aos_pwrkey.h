/*
 * The power key: from the PMU's interrupt bits to presses and clicks in the
 * order they happened. No hardware here, so tools/pwrkey_harness.c runs it
 * on the Mac.
 *
 * The AXP2101 latches one bit per kind of edge and says nothing of the
 * order, and it is read every 40-200 ms: in two quick clicks one read
 * carries the first release AND the second press ("0xb00"), and the next
 * one a release with no press ("0x900"). Taken bit by bit that is press,
 * click, click: the second click toggled the screen on what it had been
 * before the first (2026-12-21, seen while looking for the double click).
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define AOS_PWRKEY_POSITIVE (1u << 8)   /* released                      */
#define AOS_PWRKEY_NEGATIVE (1u << 9)   /* pressed                       */
#define AOS_PWRKEY_LONG     (1u << 10)  /* still held at 1.5 s           */
#define AOS_PWRKEY_SHORT    (1u << 11)  /* released before that: a click */
#define AOS_PWRKEY_ANY      (AOS_PWRKEY_POSITIVE | AOS_PWRKEY_NEGATIVE | \
                             AOS_PWRKEY_LONG | AOS_PWRKEY_SHORT)

#define AOS_PWRKEY_STALE_MS 2500        /* down this long and no LONG: a release was lost */
#define AOS_PWRKEY_NEAR_MS  1000        /* a click with no press this soon after another
                                         * had its press in that one's read */

enum { AOS_PWRKEY_EV_PRESS, AOS_PWRKEY_EV_CLICK, AOS_PWRKEY_EV_LONG };

typedef struct {
    bool     down, held;
    bool     clicked;           /* last_click is good */
    uint32_t down_ms, last_click;
} aos_pwrkey_t;

/* One read of the interrupt register: up to 4 events into 'ev', in order. */
static inline int aos_pwrkey_feed(aos_pwrkey_t *k, uint32_t irq, uint32_t now, int ev[4])
{
    int n = 0;
    bool press = irq & AOS_PWRKEY_NEGATIVE, click = irq & AOS_PWRKEY_SHORT;
    if (k->down && !k->held && now - k->down_ms > AOS_PWRKEY_STALE_MS) {
        k->down = false;
    }
    bool was_down = k->down;
    if (press && !was_down) {
        ev[n++] = AOS_PWRKEY_EV_PRESS;
        k->down = true;
        k->held = false;
        k->down_ms = now;
    }
    if (irq & AOS_PWRKEY_LONG) {
        ev[n++] = AOS_PWRKEY_EV_LONG;
        k->held = true;
    }
    if (click) {
        if (!was_down && !press && k->clicked && now - k->last_click < AOS_PWRKEY_NEAR_MS) {
            ev[n++] = AOS_PWRKEY_EV_PRESS;
        }
        ev[n++] = AOS_PWRKEY_EV_CLICK;
        k->clicked = true;
        k->last_click = now;
    }
    if (click || (irq & AOS_PWRKEY_POSITIVE)) {
        k->down = k->held = false;
    }
    if (press && was_down) {            /* the next press, after that release */
        ev[n++] = AOS_PWRKEY_EV_PRESS;
        k->down = true;
        k->held = false;
        k->down_ms = now;
    }
    return n;
}
