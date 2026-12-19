/*
 * AmoledOS - Sky: where the planets are, and the turn from the catalogue's
 * sky to the horizon of a place, offline.
 *
 * On top of the Moon face's luna_astro.h (the Sun, the Moon, sidereal time,
 * single precision with the whole days kept as integers): the five planets
 * the eye sees, from Paul Schlyter's "How to compute planetary positions",
 * Kepler orbits with the elements of the date and the largest perturbations
 * of Jupiter and Saturn. A few arc minutes, a pixel on the watch.
 *
 * The stars are J2000 (the catalogue's); the Sun, the Moon and the planets
 * come of the date. cs_precession() turns J2000 into the date (IAU 1976),
 * cs_horizon() the date's equator into the horizon of a place: east, north,
 * up. Both are 3x3 matrices made once a minute; a star is then nine
 * multiplications.
 *
 * Header-only, like luna_astro.h, so test/sky_check.c on the Mac uses the
 * same code.
 */
#pragma once

#include "../../face_luna/main/luna_astro.h"

typedef float cs_m3[3][3];

/* A unit vector from right ascension and declination, degrees. */
static inline void cs_vec(float ra, float dec, float v[3])
{
    float cd = la_cos(dec);
    v[0] = cd * la_cos(ra);
    v[1] = cd * la_sin(ra);
    v[2] = la_sin(dec);
}

static inline void cs_mul(const cs_m3 m, const float v[3], float out[3])
{
    for (int i = 0; i < 3; i++) {
        out[i] = m[i][0] * v[0] + m[i][1] * v[1] + m[i][2] * v[2];
    }
}

static inline void cs_mat_mul(const cs_m3 a, const cs_m3 b, cs_m3 out)
{
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            out[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j];
        }
    }
}

/* J2000 to the mean equator of the date (Meeus 21.2, 21.3). */
static inline void cs_precession(la_t d, cs_m3 m)
{
    float T = (la_days(d) - 1.5f) / 36525.0f;
    float zeta = (2306.2181f * T + 0.30188f * T * T) / 3600.0f;
    float z = (2306.2181f * T + 1.09468f * T * T) / 3600.0f;
    float th = (2004.3109f * T - 0.42665f * T * T) / 3600.0f;
    float cz = la_cos(zeta), sz = la_sin(zeta);
    float cZ = la_cos(z), sZ = la_sin(z);
    float ct = la_cos(th), st = la_sin(th);
    m[0][0] = cz * cZ * ct - sz * sZ;
    m[0][1] = -sz * cZ * ct - cz * sZ;
    m[0][2] = -cZ * st;
    m[1][0] = cz * sZ * ct + sz * cZ;
    m[1][1] = -sz * sZ * ct + cz * cZ;
    m[1][2] = -sZ * st;
    m[2][0] = cz * st;
    m[2][1] = -sz * st;
    m[2][2] = ct;
}

/* The equator of the date to the horizon (east, north, up) of a place at
 * latitude 'lat' when the local sidereal time is 'lst', degrees. */
static inline void cs_horizon(float lst, float lat, cs_m3 m)
{
    float cl = la_cos(lst), sl = la_sin(lst);
    float cp = la_cos(lat), sp = la_sin(lat);
    m[0][0] = -sl;      m[0][1] = cl;       m[0][2] = 0;
    m[1][0] = -sp * cl; m[1][1] = -sp * sl; m[1][2] = cp;
    m[2][0] = cp * cl;  m[2][1] = cp * sl;  m[2][2] = sp;
}

/* ---- the planets ---- */

enum { CS_MERCURY, CS_VENUS, CS_MARS, CS_JUPITER, CS_SATURN, CS_NPLANETS };

typedef struct {
    float N0, N1;       /* longitude of the ascending node and its rate */
    float i0, i1;       /* inclination */
    float w0, w1;       /* argument of perihelion */
    float a;            /* semi-major axis, AU */
    float e0, e1;       /* eccentricity */
    float M0;           /* mean anomaly at day 0 ... */
    int32_t Mw;         /* ... and its daily rate, whole degrees ... */
    float Mp;           /* ... and the rest */
} cs_orbit_t;

static const cs_orbit_t CS_ORBITS[CS_NPLANETS] = {
    { 48.3313f, 3.24587e-5f, 7.0047f, 5.00e-8f, 29.1241f, 1.01444e-5f, 0.387098f,
      0.205635f, 5.59e-10f, 168.6562f, 4, 0.0923344368f },
    { 76.6799f, 2.46590e-5f, 3.3946f, 2.75e-8f, 54.8910f, 1.38374e-5f, 0.723330f,
      0.006773f, -1.302e-9f, 48.0052f, 1, 0.6021302244f },
    { 49.5574f, 2.11081e-5f, 1.8497f, -1.78e-8f, 286.5016f, 2.92961e-5f, 1.523688f,
      0.093405f, 2.516e-9f, 18.6021f, 0, 0.5240207766f },
    { 100.4542f, 2.76854e-5f, 1.3030f, -1.557e-7f, 273.8777f, 1.64505e-5f, 5.20256f,
      0.048498f, 4.469e-9f, 19.8950f, 0, 0.0830853001f },
    { 113.6634f, 2.38980e-5f, 2.4886f, -1.081e-7f, 339.3939f, 2.97661e-5f, 9.55475f,
      0.055546f, -9.499e-9f, 316.9670f, 0, 0.0334442282f },
};

typedef struct {
    float ra, dec;      /* of the date, degrees */
    float mag;          /* apparent magnitude */
} cs_planet_t;

/* Heliocentric ecliptic rectangular coordinates of planet k, AU, with
 * Jupiter's and Saturn's mutual perturbations. */
static inline void cs_helio(la_t d, int k, float out[3])
{
    const cs_orbit_t *o = &CS_ORBITS[k];
    float dd = la_days(d);
    float N = o->N0 + o->N1 * dd, i = o->i0 + o->i1 * dd, w = o->w0 + o->w1 * dd;
    float e = o->e0 + o->e1 * dd;
    float M = la_ang(o->M0, o->Mw, o->Mp, d);
    float E = la_kepler(M, e);
    float xv = o->a * (la_cos(E) - e), yv = o->a * sqrtf(1.0f - e * e) * la_sin(E);
    float v = atan2f(yv, xv) * LA_DEG, r = sqrtf(xv * xv + yv * yv);
    float vw = v + w;
    float x = r * (la_cos(N) * la_cos(vw) - la_sin(N) * la_sin(vw) * la_cos(i));
    float y = r * (la_sin(N) * la_cos(vw) + la_cos(N) * la_sin(vw) * la_cos(i));
    float z = r * (la_sin(vw) * la_sin(i));
    if (k == CS_JUPITER || k == CS_SATURN) {
        float Mj = la_ang(CS_ORBITS[CS_JUPITER].M0, 0, CS_ORBITS[CS_JUPITER].Mp, d);
        float Ms = la_ang(CS_ORBITS[CS_SATURN].M0, 0, CS_ORBITS[CS_SATURN].Mp, d);
        float lon = atan2f(y, x) * LA_DEG, lat = atan2f(z, sqrtf(x * x + y * y)) * LA_DEG;
        if (k == CS_JUPITER) {
            lon += -0.332f * la_sin(2 * Mj - 5 * Ms - 67.6f)
                   - 0.056f * la_sin(2 * Mj - 2 * Ms + 21)
                   + 0.042f * la_sin(3 * Mj - 5 * Ms + 21)
                   - 0.036f * la_sin(Mj - 2 * Ms)
                   + 0.022f * la_cos(Mj - Ms)
                   + 0.023f * la_sin(2 * Mj - 3 * Ms + 52)
                   - 0.016f * la_sin(Mj - 5 * Ms - 69);
        } else {
            lon += 0.812f * la_sin(2 * Mj - 5 * Ms - 67.6f)
                   - 0.229f * la_cos(2 * Mj - 4 * Ms - 2)
                   + 0.119f * la_sin(Mj - 2 * Ms - 3)
                   + 0.046f * la_sin(2 * Mj - 6 * Ms - 69)
                   + 0.014f * la_sin(Mj - 3 * Ms + 32);
            lat += -0.020f * la_cos(2 * Mj - 4 * Ms - 2)
                   + 0.018f * la_sin(2 * Mj - 6 * Ms - 49);
        }
        float cb = la_cos(lat);
        x = r * la_cos(lon) * cb;
        y = r * la_sin(lon) * cb;
        z = r * la_sin(lat);
    }
    out[0] = x;
    out[1] = y;
    out[2] = z;
}

static inline void cs_planet(la_t d, int k, const la_pos_t *sun, cs_planet_t *p)
{
    float h[3];
    cs_helio(d, k, h);
    /* the Sun's geocentric place is the Earth's heliocentric one, reversed */
    float xs = sun->dist * la_cos(sun->lon), ys = sun->dist * la_sin(sun->lon);
    float xg = h[0] + xs, yg = h[1] + ys, zg = h[2];
    la_pos_t q;
    q.lon = la_norm(atan2f(yg, xg) * LA_DEG);
    q.lat = atan2f(zg, sqrtf(xg * xg + yg * yg)) * LA_DEG;
    la_equatorial(&q, la_obliquity(d));
    p->ra = q.ra;
    p->dec = q.dec;
    /* the magnitude (Schlyter), from the distances and the phase angle */
    float r = sqrtf(h[0] * h[0] + h[1] * h[1] + h[2] * h[2]);
    float R = sqrtf(xg * xg + yg * yg + zg * zg);
    float s = sun->dist;
    float cfv = (r * r + R * R - s * s) / (2 * r * R);
    float fv = acosf(cfv < -1 ? -1 : cfv > 1 ? 1 : cfv) * LA_DEG;
    float base = 5.0f * log10f(r * R);
    switch (k) {
    case CS_MERCURY: p->mag = -0.36f + base + 0.027f * fv; break;
    case CS_VENUS:   p->mag = -4.34f + base + 0.013f * fv + 4.2e-7f * fv * fv * fv; break;
    case CS_MARS:    p->mag = -1.51f + base + 0.016f * fv; break;
    case CS_JUPITER: p->mag = -9.25f + base + 0.014f * fv; break;
    default:         p->mag = -9.0f + base + 0.044f * fv; break;
    }
}
