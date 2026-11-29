/*
 * The Moon face's sums against timeanddate.com, on the Mac:
 *
 *   cc -O2 -Wdouble-promotion -I faces/face_luna/main \
 *      faces/face_luna/test/astro_check.c -o /tmp/astro_check && /tmp/astro_check
 *
 * It compiles luna_astro.h as the face does (floats only) and prints, for two
 * places and five dates, the rising and setting of the Sun and the Moon, the
 * lit fraction at the Moon's transit (timeanddate gives it "at lunar noon")
 * and the phases of the end of 2026, each beside the reference and the
 * difference in minutes. The references were read off timeanddate.com on
 * 2026-11-29.
 */
#define _DEFAULT_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "luna_astro.h"

static time_t utc(int y, int mo, int d, int h, int mi)
{
    struct tm t = { 0 };
    t.tm_year = y - 1900;
    t.tm_mon = mo - 1;
    t.tm_mday = d;
    t.tm_hour = h;
    t.tm_min = mi;
    return timegm(&t);
}

/* minutes of the local day, -1 for none */
static int local_min(time_t t, int off_h)
{
    if (!t) {
        return -1;
    }
    t += off_h * 3600;
    struct tm g;
    gmtime_r(&t, &g);
    return g.tm_hour * 60 + g.tm_min;
}

static int parse(const char *s)
{
    int h, m;
    return (s && sscanf(s, "%d:%d", &h, &m) == 2) ? h * 60 + m : -1;
}

typedef struct {
    const char *place;
    float lat, lon;
    int off_h;                  /* the local offset that day */
    int y, m, d;
    const char *sr, *ss, *mr, *ms;
    float illum;                /* % at the Moon's transit */
} ref_t;

static const ref_t REF[] = {
    { "Buenos Aires", -34.6037f, -58.3816f, -3, 2026, 11, 29, "5:34", "19:49", "0:06", "10:44", 70.8f },
    { "Buenos Aires", -34.6037f, -58.3816f, -3, 2026, 11, 30, "5:33", "19:50", "0:41", "11:53", 59.7f },
    { "Buenos Aires", -34.6037f, -58.3816f, -3, 2026, 12, 5, NULL, NULL, "2:59", "17:04", 11.4f },
    { "Buenos Aires", -34.6037f, -58.3816f, -3, 2026, 12, 15, NULL, NULL, "11:18", "-", 36.6f },
    { "Buenos Aires", -34.6037f, -58.3816f, -3, 2026, 6, 21, "8:00", "17:50", "12:38", "0:11", 50.1f },
    { "Berlin", 52.52f, 13.405f, 1, 2026, 11, 29, "7:51", "15:57", "21:39", "12:16", 73.0f },
    { "Berlin", 52.52f, 13.405f, 1, 2026, 11, 30, "7:52", "15:56", "23:04", "12:32", 61.9f },
    { "Berlin", 52.52f, 13.405f, 1, 2026, 12, 5, NULL, NULL, "4:18", "13:33", 12.7f },
    { "Berlin", 52.52f, 13.405f, 1, 2026, 12, 15, NULL, NULL, "11:39", "22:29", 34.7f },
    { "Berlin", 52.52f, 13.405f, 2, 2026, 6, 21, "4:43", "21:33", "12:43", "0:40", 48.0f },
};

/* UTC, from timeanddate.com/moon/phases/timezone/utc?year=2026 */
static const struct { int m, d, h, mi, q; } PHASES[] = {
    { 10, 3, 13, 25, 3 }, { 10, 10, 15, 50, 0 }, { 10, 18, 16, 12, 1 }, { 10, 26, 4, 11, 2 },
    { 11, 1, 20, 28, 3 }, { 11, 9, 7, 2, 0 },    { 11, 17, 11, 47, 1 }, { 11, 24, 14, 53, 2 },
    { 12, 1, 6, 8, 3 },   { 12, 9, 0, 51, 0 },   { 12, 17, 5, 42, 1 },  { 12, 24, 1, 28, 2 },
    { 12, 30, 18, 59, 3 },
};

static int worst_rs, worst_ph;
static float worst_il;

static void cmp(const char *what, int mine, const char *ref)
{
    if (!ref) {
        return;
    }
    int r = strcmp(ref, "-") == 0 ? -1 : parse(ref);
    char a[8];
    if (mine < 0) {
        snprintf(a, sizeof(a), "  -  ");
    } else {
        snprintf(a, sizeof(a), "%2d:%02d", mine / 60, mine % 60);
    }
    if (r < 0 || mine < 0) {
        printf("  %-10s %s  ref %5s  %s\n", what, a, ref, (r < 0) == (mine < 0) ? "ok" : "MISMATCH");
        if ((r < 0) != (mine < 0)) {
            worst_rs = 9999;
        }
        return;
    }
    int diff = mine - r;
    printf("  %-10s %s  ref %5s  %+d min\n", what, a, ref, diff);
    if (abs(diff) > worst_rs) {
        worst_rs = abs(diff);
    }
}

int main(void)
{
    for (size_t i = 0; i < sizeof(REF) / sizeof(REF[0]); i++) {
        const ref_t *r = &REF[i];
        time_t mid = utc(r->y, r->m, r->d, 0, 0) - r->off_h * 3600;
        time_t sr, ss, mr, ms;
        la_rise_set(mid, 86400, false, r->lat, r->lon, &sr, &ss);
        la_rise_set(mid, 86400, true, r->lat, r->lon, &mr, &ms);
        printf("%s %04d-%02d-%02d (UTC%+d)\n", r->place, r->y, r->m, r->d, r->off_h);
        cmp("sunrise", local_min(sr, r->off_h), r->sr);
        cmp("sunset", local_min(ss, r->off_h), r->ss);
        cmp("moonrise", local_min(mr, r->off_h), r->mr);
        cmp("moonset", local_min(ms, r->off_h), r->ms);
        /* the lit fraction when the Moon is highest */
        time_t best = mid;
        float bh = -99;
        for (int s = 0; s < 86400; s += 60) {
            la_t q = la_at(mid + s);
            la_pos_t p;
            la_moon(q, &p);
            float h = la_altitude(q, &p, r->lat, r->lon);
            if (h > bh) {
                bh = h;
                best = mid + s;
            }
        }
        float il = 100.0f * la_illuminated(best);
        printf("  %-10s %5.1f  ref %5.1f  %+.1f\n", "lit %", (double)il, (double)r->illum,
               (double)(il - r->illum));
        if (fabsf(il - r->illum) > worst_il) {
            worst_il = fabsf(il - r->illum);
        }
    }
    static const char *const Q[] = { "new", "first quarter", "full", "last quarter" };
    printf("phases (UTC)\n");
    for (size_t i = 0; i < sizeof(PHASES) / sizeof(PHASES[0]); i++) {
        time_t ref = utc(2026, PHASES[i].m, PHASES[i].d, PHASES[i].h, PHASES[i].mi);
        time_t t = la_next_phase(ref - 3 * 86400, 90.0f * (float)PHASES[i].q);
        struct tm g;
        gmtime_r(&t, &g);
        int diff = (int)((t - ref) / 60);
        printf("  %-14s %02d-%02d %02d:%02d  ref %02d-%02d %02d:%02d  %+d min\n", Q[PHASES[i].q],
               g.tm_mon + 1, g.tm_mday, g.tm_hour, g.tm_min, PHASES[i].m, PHASES[i].d,
               PHASES[i].h, PHASES[i].mi, diff);
        if (abs(diff) > worst_ph) {
            worst_ph = abs(diff);
        }
    }
    printf("worst: rise/set %d min, lit %.1f %%, phase %d min\n", worst_rs, (double)worst_il, worst_ph);
    return 0;
}
