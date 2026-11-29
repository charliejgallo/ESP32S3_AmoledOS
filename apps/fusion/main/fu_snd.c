/*
 * AmoledOS - Fusión: the sounds
 *
 * Short beeps from the HAL, queued and played one after the other from the
 * frame timer (the same scheme as Gemas). A merge sounds the note of the
 * biggest tile it made, on a pentatonic scale, so a long game climbs.
 */
#include "fu_app.h"

#include "aos_hal.h"

#include <string.h>

#define QUEUE 10

typedef struct { uint16_t freq, ms, gap; } note_t;

static struct {
    note_t   q[QUEUE];
    int      head, count, prio;
    uint32_t next_at;
    bool     on, started;
} s = { .on = true };

static const uint16_t SCALE[12] = {
    392, 440, 523, 587, 659, 784, 880, 1047, 1175, 1319, 1568, 1760,
};

void fu_snd_enable(bool on)
{
    s.on = on;
    if (!on) fu_snd_stop();
}

void fu_snd_stop(void)
{
    s.count = s.head = s.prio = 0;
}

static void push(uint16_t f, uint16_t ms, uint16_t gap)
{
    if (s.count >= QUEUE) return;
    note_t *n = &s.q[(s.head + s.count) % QUEUE];
    n->freq = f;
    n->ms = ms;
    n->gap = gap;
    s.count++;
}

/* A louder announcement drops whatever is playing; an equal one queues. */
static bool take(int prio)
{
    if (!s.on) return false;
    if (prio > s.prio || s.count == 0) {
        s.count = s.head = 0;
        s.prio = prio;
        return true;
    }
    return prio >= s.prio;
}

void fu_snd_play(int snd, int arg)
{
    if (!s.on) return;
    switch (snd) {
    case FU_S_SLIDE:
        if (take(1)) push(330, 12, 0);
        break;
    case FU_S_TAP:
        if (take(1)) push(880, 14, 0);
        break;
    case FU_S_MERGE: {
        int i = arg - 2;
        if (i < 0) i = 0;
        if (i > 11) i = 11;
        if (take(2)) push(SCALE[i], 34, 0);
        break;
    }
    case FU_S_SPAWN:
        if (take(1)) push(1200, 10, 0);
        break;
    case FU_S_DENY:
        if (take(2)) { push(196, 30, 8); push(165, 40, 0); }
        break;
    case FU_S_UNDO:
        if (take(2)) { push(784, 24, 4); push(587, 30, 0); }
        break;
    case FU_S_TICK:
        if (take(2)) push(1400, 16, 0);
        break;
    case FU_S_GOAL:
        if (take(4)) { push(659, 60, 8); push(784, 60, 8); push(988, 60, 8); push(1319, 130, 0); }
        break;
    case FU_S_RECORD:
        if (take(5)) { push(1047, 70, 10); push(1319, 70, 10); push(1568, 160, 0); }
        break;
    case FU_S_OVER:
        if (take(5)) { push(523, 110, 20); push(440, 110, 20); push(349, 260, 0); }
        break;
    }
}

void fu_snd_tick(void)
{
    if (!s.on || s.count == 0) {
        if (s.count == 0) s.prio = 0;
        return;
    }
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (s.started && (int32_t)(now - s.next_at) < 0) return;
    note_t n = s.q[s.head];
    s.head = (s.head + 1) % QUEUE;
    s.count--;
    aos_hal_beep(n.freq, n.ms);
    s.started = true;
    s.next_at = now + n.ms + n.gap;
    if (s.count == 0) s.prio = 0;
}
