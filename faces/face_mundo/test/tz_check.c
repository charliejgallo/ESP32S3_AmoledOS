/*
 * The check of mundo_tz.h on the Mac, against the C library's own reading of
 * the IANA database (macOS's /usr/share/zoneinfo). Reads "<POSIX TZ> <IANA
 * name>" lines; for each, the offset every hour of 2027-2030 and a second
 * either side of every change, mine against localtime_r()'s tm_gmtoff (the
 * strings are the rules from now on: the past had others).
 * tz_check.py feeds it every city of the face's page:
 *
 *   cc -O2 -o /tmp/tz_check faces/face_mundo/test/tz_check.c
 *   python3 faces/face_mundo/test/tz_check.py /tmp/tz_check
 *
 * (Python's own zoneinfo is not the reference: 3.9 reads a rule time of 24 h
 * or more, Chile's "M4.1.6/24", three hours early.)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../main/mundo_tz.h"

static long ref(time_t t)
{
    struct tm lt;
    localtime_r(&t, &lt);
    return lt.tm_gmtoff;
}

static int check(const tz_t *z, const char *posix, const char *iana, time_t t, long *n)
{
    (*n)++;
    long want = ref(t), got = tz_offset(z, (int64_t)t);
    if (want != got) {
        static int shown;
        if (shown++ < 20) {
            char buf[32];
            struct tm u;
            gmtime_r(&t, &u);
            strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%SZ", &u);
            printf("%-32s %-40s %s want %ld got %ld\n", iana, posix, buf, want, got);
        }
        return 1;
    }
    return 0;
}

int main(void)
{
    char posix[96], iana[64];
    long n = 0;
    int bad = 0, zones = 0;
    const time_t t0 = 1798761600;       /* 2027-01-01: the strings are today's rules */
    const time_t t1 = 1924992000;       /* 2031-01-01 */
    while (scanf("%95s %63s", posix, iana) == 2) {
        tz_t z = tz_parse(posix);
        zones++;
        if (!z.ok) {
            printf("%s: cannot parse %s\n", iana, posix);
            bad++;
            continue;
        }
        setenv("TZ", iana, 1);
        tzset();
        long prev = ref(t0);
        for (time_t t = t0; t < t1; t += 3600) {
            bad += check(&z, posix, iana, t, &n);
            long off = ref(t);
            if (off != prev) {
                time_t lo = t - 3600, hi = t;
                while (hi - lo > 1) {
                    time_t mid = lo + (hi - lo) / 2;
                    if (ref(mid) == prev) lo = mid; else hi = mid;
                }
                bad += check(&z, posix, iana, lo, &n);
                bad += check(&z, posix, iana, hi, &n);
            }
            prev = off;
        }
    }
    printf("%d zones, %ld moments, %d wrong\n", zones, n, bad);
    return bad != 0;
}
