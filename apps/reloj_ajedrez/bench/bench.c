/*
 * Reloj de ajedrez - the clock's rules on the desktop, with a fake clock.
 *
 *   cc -I../main bench.c ../main/ra_clock.c -o /tmp/ra_bench && /tmp/ra_bench
 */
#include "ra_clock.h"

#include <stdio.h>
#include <stdlib.h>

static int s_fail;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); s_fail++; } } while (0)

static ra_clock_t clock_of(int mode, int base_s, int extra_s)
{
    ra_rhythm_t r = { (uint8_t)mode, base_s, extra_s };
    ra_clock_t c;
    ra_reset(&c, &r);
    return c;
}

static void fischer(void)
{
    ra_clock_t c = clock_of(RA_FISCHER, 180, 2);
    CHECK(ra_remaining(&c, 0, 0) == 180000);
    CHECK(!ra_press(&c, 0, 0) || c.turn == 1);    /* 0 presses: 1 starts */
    CHECK(c.state == RA_RUN && c.turn == 1);
    CHECK(!ra_press(&c, 0, 500));                  /* not 0's turn */
    CHECK(ra_remaining(&c, 1, 5000) == 175000);
    CHECK(ra_remaining(&c, 0, 5000) == 180000);
    CHECK(ra_press(&c, 1, 5000));
    CHECK(c.bank[1] == 177000 && c.turn == 0 && c.moves[1] == 1);
    ra_pause(&c, 8000);
    CHECK(ra_remaining(&c, 0, 60000) == 177000);  /* paused: nothing moves */
    ra_resume(&c, 60000);
    CHECK(ra_remaining(&c, 0, 61000) == 176000);
    CHECK(ra_press(&c, 0, 61000));
    CHECK(c.bank[0] == 178000);
}

static void bronstein(void)
{
    ra_clock_t c = clock_of(RA_BRONSTEIN, 60, 3);
    ra_press(&c, 1, 0);                            /* 0 starts */
    ra_press(&c, 0, 2000);                         /* 2 s: all back */
    CHECK(c.bank[0] == 60000);
    ra_press(&c, 1, 2000 + 10000);                 /* 10 s: 3 back */
    CHECK(c.bank[1] == 53000);
}

static void delay(void)
{
    ra_clock_t c = clock_of(RA_DELAY, 60, 5);
    ra_press(&c, 1, 0);
    CHECK(ra_remaining(&c, 0, 4000) == 60000);
    CHECK(ra_delay_left(&c, 4000) == 1000);
    CHECK(ra_remaining(&c, 0, 7000) == 58000);
    CHECK(ra_delay_left(&c, 7000) == 0);
    ra_clock_t d = clock_of(RA_DELAY, 60, 5);
    ra_press(&d, 1, 0);
    ra_pause(&d, 3000);
    ra_resume(&d, 10000);
    CHECK(ra_delay_left(&d, 10000) == 2000);
    CHECK(ra_remaining(&d, 0, 13000) == 59000);
    ra_press(&d, 0, 13000);
    CHECK(d.bank[0] == 59000);
}

static void per_turn(void)
{
    ra_clock_t c = clock_of(RA_TURN, 30, 0);
    ra_press(&c, 1, 0);                            /* 0 plays */
    CHECK(ra_update(&c, 29999) == RA_EV_NONE);
    CHECK(ra_update(&c, 30400) == RA_EV_TURN_OVER);
    CHECK(c.turn == 1 && c.timeouts[0] == 1 && c.state == RA_RUN);
    CHECK(ra_remaining(&c, 1, 30400) == 29600);    /* 1's turn began at 30.0 s */
    CHECK(ra_remaining(&c, 0, 30400) == 30000);
    CHECK(ra_press(&c, 1, 40000));
    CHECK(c.bank[1] == 30000 && c.turn == 0);
}

static void hourglass(void)
{
    ra_clock_t c = clock_of(RA_HOURGLASS, 60, 0);
    ra_press(&c, 1, 0);
    CHECK(ra_remaining(&c, 0, 10000) == 50000);
    CHECK(ra_remaining(&c, 1, 10000) == 70000);
    ra_press(&c, 0, 10000);
    CHECK(c.bank[0] == 50000 && c.bank[1] == 70000);
    CHECK(ra_update(&c, 10000 + 69999) == RA_EV_NONE);
    CHECK(ra_update(&c, 10000 + 70000) == RA_EV_FLAG);
    CHECK(c.flagged == 1 && c.state == RA_FLAG);
    CHECK(ra_remaining(&c, 0, 90000) == 50000);    /* frozen at the flag */
}

static void flag(void)
{
    ra_clock_t c = clock_of(RA_FISCHER, 10, 0);
    ra_press(&c, 1, 0);
    CHECK(!ra_press(&c, 0, 10050));                /* too late: the flag fell first */
    CHECK(c.state == RA_FLAG && c.flagged == 0);
    CHECK(ra_remaining(&c, 0, 20000) == 0);
    CHECK(!ra_press(&c, 1, 20000));
}

int main(void)
{
    fischer();
    bronstein();
    delay();
    per_turn();
    hourglass();
    flag();
    printf(s_fail ? "%d failures\n" : "all good\n", s_fail);
    return s_fail ? 1 : 0;
}
