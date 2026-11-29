/*
 * AmoledOS - Moon: the Sun and the Moon worked out from the date, offline.
 *
 * The positions are Paul Schlyter's low-precision theory ("How to compute
 * planetary positions"): Kepler orbits with the elements of the date, and for
 * the Moon the twelve largest perturbations in longitude, five in latitude
 * and two in distance. That is about two arc minutes for the Moon, which
 * puts a moonrise within a minute or two; the Sun is better than that.
 * Rising and setting are the moment the upper limb meets the horizon with
 * the standard refraction (Meeus, Astronomical Algorithms, ch. 15):
 * h0 = -50' for the Sun, 0.7275 * parallax - 34' for the Moon.
 *
 * Single precision only. The ESP32-S3's FPU has no doubles and the firmware
 * lends no double arithmetic to the modules, so the large angles (the Moon
 * goes round 13 degrees a day, ten thousand days since 2000) are reduced
 * with the whole days kept as an integer: see la_ang().
 *
 * Header-only, so the face and the check on the Mac (test/astro_check.c) use
 * the very same code.
 */
#pragma once

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <time.h>

#define LA_PI       3.14159265f
#define LA_RAD      (LA_PI / 180.0f)
#define LA_DEG      (180.0f / LA_PI)
/* Schlyter's day 0: 2000 Jan 0.0 UT = 1999-12-31 00:00 UT */
#define LA_EPOCH    946598400

/* A moment: whole days since LA_EPOCH and the fraction of the day, UT. */
typedef struct {
    int32_t day;
    float   frac;
} la_t;

static inline la_t la_at(time_t t)
{
    int32_t s = (int32_t)(t - LA_EPOCH);
    la_t d;
    d.day = s / 86400;
    int32_t r = s - d.day * 86400;
    if (r < 0) {
        r += 86400;
        d.day--;
    }
    d.frac = (float)r / 86400.0f;
    return d;
}

static inline float la_norm(float a)
{
    a = fmodf(a, 360.0f);
    return a < 0 ? a + 360.0f : a;
}

/* base + (whole + part) * d, in degrees, reduced to 0..360 without losing
 * the fraction: the whole days are multiplied as integers, the rest in float
 * after a reduction of its own. */
static inline float la_ang(float base, int32_t whole, float part, la_t d)
{
    float a = base;
    a += (float)((whole * (d.day % 360)) % 360);
    a += fmodf(part * (float)d.day, 360.0f);
    a += ((float)whole + part) * d.frac;
    return la_norm(a);
}

static inline float la_days(la_t d)
{
    return (float)d.day + d.frac;   /* only for the slow terms */
}

static inline float la_sin(float deg) { return sinf(deg * LA_RAD); }
static inline float la_cos(float deg) { return cosf(deg * LA_RAD); }

typedef struct {
    float lon, lat;     /* ecliptic, degrees, of the date */
    float ra, dec;      /* equatorial, degrees */
    float dist;         /* the Sun in AU, the Moon in Earth radii */
} la_pos_t;

static inline void la_equatorial(la_pos_t *p, float ecl)
{
    float cl = la_cos(p->lon), sl = la_sin(p->lon);
    float cb = la_cos(p->lat), sb = la_sin(p->lat);
    float x = cl * cb, y = sl * cb, z = sb;
    float ce = la_cos(ecl), se = la_sin(ecl);
    float ye = y * ce - z * se, ze = y * se + z * ce;
    p->ra = la_norm(atan2f(ye, x) * LA_DEG);
    p->dec = atan2f(ze, sqrtf(x * x + ye * ye)) * LA_DEG;
}

static inline float la_obliquity(la_t d)
{
    return 23.4393f - 3.563e-7f * la_days(d);
}

/* Kepler's equation, E in degrees from M in degrees. */
static inline float la_kepler(float M, float e)
{
    float E = M + e * LA_DEG * la_sin(M) * (1.0f + e * la_cos(M));
    for (int i = 0; i < 4; i++) {
        E = E - (E - e * LA_DEG * la_sin(E) - M) / (1.0f - e * la_cos(E));
    }
    return E;
}

static inline void la_sun(la_t d, la_pos_t *p)
{
    float dd = la_days(d);
    float w = 282.9404f + 4.70935e-5f * dd;
    float e = 0.016709f - 1.151e-9f * dd;
    float M = la_ang(356.0470f, 0, 0.9856002585f, d);
    float E = la_kepler(M, e);
    float xv = la_cos(E) - e, yv = sqrtf(1.0f - e * e) * la_sin(E);
    p->lon = la_norm(atan2f(yv, xv) * LA_DEG + w);
    p->lat = 0;
    p->dist = sqrtf(xv * xv + yv * yv);
    la_equatorial(p, la_obliquity(d));
}

static inline void la_moon(la_t d, la_pos_t *p)
{
    float N = la_ang(125.1228f, 0, -0.0529538083f, d);
    float w = la_ang(318.0634f, 0, 0.1643573223f, d);
    float M = la_ang(115.3654f, 13, 0.0649929509f, d);
    const float i = 5.1454f, a = 60.2666f, e = 0.054900f;
    float E = la_kepler(M, e);
    float xv = a * (la_cos(E) - e), yv = a * sqrtf(1.0f - e * e) * la_sin(E);
    float v = atan2f(yv, xv) * LA_DEG, r = sqrtf(xv * xv + yv * yv);
    float vw = v + w;
    float xh = r * (la_cos(N) * la_cos(vw) - la_sin(N) * la_sin(vw) * la_cos(i));
    float yh = r * (la_sin(N) * la_cos(vw) + la_cos(N) * la_sin(vw) * la_cos(i));
    float zh = r * (la_sin(vw) * la_sin(i));
    float lon = atan2f(yh, xh) * LA_DEG;
    float lat = atan2f(zh, sqrtf(xh * xh + yh * yh)) * LA_DEG;

    /* the perturbations: the Sun's mean anomaly and longitude, the Moon's
     * mean longitude, elongation and argument of latitude */
    float Ms = la_ang(356.0470f, 0, 0.9856002585f, d);
    float ws = 282.9404f + 4.70935e-5f * la_days(d);
    float Ls = Ms + ws, Lm = M + w + N;
    float D = la_norm(Lm - Ls), F = la_norm(Lm - N);
    lon += -1.274f * la_sin(M - 2 * D)      /* evection */
           + 0.658f * la_sin(2 * D)         /* variation */
           - 0.186f * la_sin(Ms)            /* yearly equation */
           - 0.059f * la_sin(2 * M - 2 * D)
           - 0.057f * la_sin(M - 2 * D + Ms)
           + 0.053f * la_sin(M + 2 * D)
           + 0.046f * la_sin(2 * D - Ms)
           + 0.041f * la_sin(M - Ms)
           - 0.035f * la_sin(D)             /* parallactic equation */
           - 0.031f * la_sin(M + Ms)
           - 0.015f * la_sin(2 * F - 2 * D)
           + 0.011f * la_sin(M - 4 * D);
    lat += -0.173f * la_sin(F - 2 * D)
           - 0.055f * la_sin(M - F - 2 * D)
           - 0.046f * la_sin(M + F - 2 * D)
           + 0.033f * la_sin(F + 2 * D)
           + 0.017f * la_sin(2 * M + F);
    r += -0.58f * la_cos(M - 2 * D) - 0.46f * la_cos(2 * D);
    p->lon = la_norm(lon);
    p->lat = lat;
    p->dist = r;
    la_equatorial(p, la_obliquity(d));
}

/* Greenwich mean sidereal time, degrees (Meeus 12.4 with Schlyter's day:
 * JD - 2451545.0 = d - 1.5). */
static inline float la_gmst(la_t d)
{
    return la_ang(98.982147f, 360, 0.98564736629f, d);
}

/* The altitude of a body over the horizon, degrees. lat, lon east positive. */
static inline float la_altitude(la_t d, const la_pos_t *p, float lat, float lon)
{
    float H = la_gmst(d) + lon - p->ra;
    float s = la_sin(lat) * la_sin(p->dec) + la_cos(lat) * la_cos(p->dec) * la_cos(H);
    return asinf(s < -1 ? -1 : s > 1 ? 1 : s) * LA_DEG;
}

/* How far over its rising or setting altitude a body is: positive when up. */
static inline float la_over(time_t t, bool moon, float lat, float lon)
{
    la_t d = la_at(t);
    la_pos_t p;
    if (moon) {
        la_moon(d, &p);
        float par = asinf(1.0f / p.dist) * LA_DEG;
        return la_altitude(d, &p, lat, lon) - (0.7275f * par - 0.5667f);
    }
    la_sun(d, &p);
    return la_altitude(d, &p, lat, lon) + 0.8333f;
}

/* The rising and the setting in [from, from + span): unix times, 0 for none
 * (the Moon misses one a day about once a month; the Sun, near the poles). */
static inline void la_rise_set(time_t from, int32_t span, bool moon, float lat, float lon,
                               time_t *rise, time_t *set)
{
    enum { STEP = 1800 };
    *rise = *set = 0;
    time_t t0 = from;
    float h0 = la_over(t0, moon, lat, lon);
    for (int32_t k = STEP; k <= span; k += STEP) {
        time_t t1 = from + k;
        float h1 = la_over(t1, moon, lat, lon);
        if ((h0 < 0) != (h1 < 0)) {
            /* halve it to a quarter of a minute */
            time_t a = t0, b = t1;
            float ha = h0;
            while (b - a > 15) {
                time_t m = a + (b - a) / 2;
                float hm = la_over(m, moon, lat, lon);
                if ((hm < 0) == (ha < 0)) {
                    a = m;
                    ha = hm;
                } else {
                    b = m;
                }
            }
            time_t at = a + (b - a) / 2;
            if (h0 < 0 && !*rise) {
                *rise = at;
            } else if (h0 >= 0 && !*set) {
                *set = at;
            }
        }
        t0 = t1;
        h0 = h1;
    }
}

/* The Moon's phase: its longitude from the Sun's, 0 new, 90 first quarter,
 * 180 full, 270 last quarter. */
static inline float la_phase(time_t t)
{
    la_t d = la_at(t);
    la_pos_t s, m;
    la_sun(d, &s);
    la_moon(d, &m);
    return la_norm(m.lon - s.lon);
}

/* The lit fraction of the disc, 0..1, from the elongation (the angle Sun -
 * Earth - Moon). The phase angle is taken as 180 - elongation: the Sun is
 * four hundred times farther than the Moon, and the difference is under a
 * fifth of a degree. */
static inline float la_illuminated(time_t t)
{
    la_t d = la_at(t);
    la_pos_t s, m;
    la_sun(d, &s);
    la_moon(d, &m);
    float ce = la_cos(m.lon - s.lon) * la_cos(m.lat);
    return (1.0f - ce) * 0.5f;
}

/* The next moment after 'from' when the phase is 'target' (0, 90, 180, 270). */
static inline time_t la_next_phase(time_t from, float target)
{
    const float rate = 12.1907f;        /* degrees a day, the mean */
    float ahead = la_norm(target - la_phase(from));
    if (ahead < 0.01f) {
        ahead += 360.0f;
    }
    time_t t = from + (int32_t)(ahead / rate * 86400.0f);   /* not via 64 bits: no __fixsfdi */
    for (int i = 0; i < 6; i++) {
        float diff = la_norm(target - la_phase(t) + 180.0f) - 180.0f;
        int32_t step = (int32_t)(diff / rate * 86400.0f);
        t += step;
        if (step > -30 && step < 30) {
            break;
        }
    }
    return t;
}
