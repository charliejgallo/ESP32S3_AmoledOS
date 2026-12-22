/* aos_pwrkey.h on the Mac, with the reads the watch logged on 2026-12-21:
 *   cc -Wall -Icomponents/aos_hal tools/pwrkey_harness.c -o /tmp/pk && /tmp/pk */
#include "aos_pwrkey.h"
#include <stdio.h>
#include <string.h>

static int bad;

/* "PCPC": presses, clicks and longs expected of a list of time, bits */
static void run(const char *name, const uint32_t (*r)[2], int n, const char *want)
{
    aos_pwrkey_t k = {0};
    char got[64] = "";
    for (int i = 0; i < n; i++) {
        int ev[4], c = aos_pwrkey_feed(&k, r[i][1], r[i][0], ev);
        for (int j = 0; j < c; j++) strncat(got, &"PCL"[ev[j]], 1);
    }
    bool ok = !strcmp(got, want);
    bad += !ok;
    printf("%-34s %-10s %s\n", name, got, ok ? "ok" : want);
}
#define RUN(name, want, ...) do { static const uint32_t r[][2] = { __VA_ARGS__ }; \
        run(name, r, (int)(sizeof r / sizeof r[0]), want); } while (0)

int main(void)
{
    RUN("one click, two reads", "PC", {1000, 0x200}, {1200, 0x900});
    RUN("one click, one read", "PC", {1000, 0xb00});
    RUN("double, press alone first", "PCPC", {3308009, 0x200}, {3308216, 0xb00}, {3308727, 0x900});
    RUN("double, a click in each read", "PCPC", {3317563, 0xb00}, {3318075, 0xb00});
    RUN("double, second press swallowed", "PCPC", {3350881, 0xb00}, {3351095, 0x900});
    RUN("double, three clean reads", "PCPC", {3384056, 0xb00}, {3384271, 0x200}, {3384482, 0x900});
    RUN("double, four clean reads", "PCPC", {3324865, 0x200}, {3325075, 0x900}, {3325587, 0xb00});
    RUN("held 1.5 s, let go", "PL", {1000, 0x200}, {2500, 0x400}, {3000, 0x100});
    RUN("held, then a click", "PLPC", {1000, 0x200}, {2500, 0x400}, {3000, 0x100}, {5000, 0xb00});
    RUN("held whole in one read", "PL", {1000, 0x700});
    RUN("a lost release, then a click", "PPC", {1000, 0x200}, {9000, 0xb00});
    RUN("the release of the power-on", "C", {1800, 0x900});
    RUN("two separate clicks", "PCPC", {1000, 0xb00}, {4000, 0xb00});
    return bad;
}
