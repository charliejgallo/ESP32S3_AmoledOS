/*
 * The Sky face's sums against JPL Horizons, on the Mac:
 *
 *   cc -O2 -Wdouble-promotion -I faces/face_cielo/main \
 *      faces/face_cielo/test/sky_check.c -o /tmp/sky_check && /tmp/sky_check
 *
 * It compiles cielo_astro.h and the catalogue as the face does (floats only)
 * and prints, for Buenos Aires on 2026-12-20 01:30 UT (22:30 of the 19th
 * local), the azimuth and the altitude of the Sun, the Moon (from the place),
 * the five planets and four bright stars, each beside JPL Horizons' (airless,
 * apparent; asked on 2026-12-19) and the difference in degrees: all
 * under 0.05. The stars have no Horizons; they share the sidereal time and
 * the horizon with the bodies, and add only the precession.
 */
#define _DEFAULT_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define N_(s) s
#include "cielo_astro.h"
#include "cielo_sky.inc"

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

static void azalt(const float h[3], float *az, float *alt)
{
    *az = la_norm(atan2f(h[0], h[1]) * LA_DEG);
    *alt = asinf(h[2]) * LA_DEG;
}

typedef struct {
    const char *name;
    float az, alt;          /* Horizons */
} ref_t;

static void show(const char *name, const float h[3], const ref_t *r)
{
    float az, alt;
    azalt(h, &az, &alt);
    if (r && r->alt > -90) {
        float daz = la_norm(az - r->az + 180) - 180;
        printf("%-10s az %7.2f alt %6.2f   Horizons %7.2f %6.2f   diff %5.2f %5.2f\n", name, (double)az,
               (double)alt, (double)r->az, (double)r->alt, (double)(daz * la_cos(alt)),
               (double)(alt - r->alt));
    } else {
        printf("%-10s az %7.2f alt %6.2f\n", name, (double)az, (double)alt);
    }
}

int main(void)
{
    float lat = -34.6037f, lon = -58.3816f;
    time_t t = utc(2026, 12, 20, 1, 30);
    /* JPL Horizons, the same place and moment; filled in by hand */
    static const ref_t REF[] = {
        { "Sun", 215.1016f, -23.0340f }, { "Moon", 332.3845f, 32.8204f },
        { "Mercury", 208.0024f, -26.0318f }, { "Venus", 164.1877f, -41.4839f },
        { "Mars", 90.5099f, -20.9615f }, { "Jupiter", 82.5830f, -12.9753f },
        { "Saturn", 300.8423f, 35.3819f },
        { "Sirius", -99, -99 }, { "Canopus", -99, -99 }, { "Betelgeuse", -99, -99 },
        { "Achernar", -99, -99 },
    };
    la_t d = la_at(t);
    cs_m3 P, Hm, M;
    cs_precession(d, P);
    cs_horizon(la_norm(la_gmst(d) + lon), lat, Hm);
    cs_mat_mul(Hm, P, M);

    la_pos_t sun, moon;
    la_sun(d, &sun);
    la_moon(d, &moon);
    float v[3], h[3];
    cs_vec(sun.ra, sun.dec, v);
    cs_mul(Hm, v, h);
    show("Sun", h, &REF[0]);
    cs_vec(moon.ra, moon.dec, v);
    cs_mul(Hm, v, h);
    float tv[3] = { h[0] * moon.dist, h[1] * moon.dist, h[2] * moon.dist - 1 };
    float n = sqrtf(tv[0] * tv[0] + tv[1] * tv[1] + tv[2] * tv[2]);
    for (int i = 0; i < 3; i++) h[i] = tv[i] / n;
    show("Moon", h, &REF[1]);
    static const char *PN[] = { "Mercury", "Venus", "Mars", "Jupiter", "Saturn" };
    for (int k = 0; k < CS_NPLANETS; k++) {
        cs_planet_t p;
        cs_planet(d, k, &sun, &p);
        cs_vec(p.ra, p.dec, v);
        cs_mul(Hm, v, h);
        show(PN[k], h, &REF[2 + k]);
        printf("           mag %.1f\n", (double)p.mag);
    }
    static const struct { int idx; const char *name; } ST[] = {
        { 0, "Sirius" }, { 1, "Canopus" }, { -1, "Betelgeuse" }, { -1, "Achernar" },
    };
    for (int s = 0; s < 4; s++) {
        int idx = -1;
        for (int i = 0; i < SKY_NNAMED; i++) {
            const char *nm = SKY_NAMED[i].name;
            if ((s == 0 && !strcmp(nm, "Sirio")) || (s == 1 && !strcmp(nm, "Canopo")) ||
                (s == 2 && !strcmp(nm, "Betelgeuse")) || (s == 3 && !strcmp(nm, "Achernar"))) {
                idx = SKY_NAMED[i].idx;
            }
        }
        (void)ST;
        cs_vec(SKY_STARS[idx].ra * (360.0f / 65536.0f), SKY_STARS[idx].dec * (90.0f / 32767.0f), v);
        cs_mul(M, v, h);
        show(REF[7 + s].name, h, &REF[7 + s]);
    }
    return 0;
}
