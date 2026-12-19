/*
 * AmoledOS - World: the time somewhere else, from a POSIX TZ string.
 *
 * The watch has one time zone, the system's, and the face must not touch it
 * (nor the TZ variable): every other city is worked out here, from the same
 * kind of string the system uses, "CET-1CEST,M3.5.0,M10.5.0/3":
 *
 *   std offset [dst [offset] [,start[/time],end[/time]]]
 *
 * The names are letters or anything in <...> ("<-03>3"); an offset is
 * [+-]hh[:mm[:ss]] WEST of Greenwich, so "EST5" is five hours behind; the
 * summer's offset is an hour ahead of the standard one unless it says; a
 * date is Mm.w.d (month, week 1..5 where 5 is the last, weekday 0 Sunday),
 * Jn (1..365, never counting 29 February) or n (0..365, counting it); the
 * time is the local one of that moment, 02:00 unless it says, and may be
 * negative or past 24 h. A string with a summer name and no rules gets the
 * USA's (M3.2.0,M11.1.0), as glibc and newlib do.
 *
 * All in seconds and 64-bit time_t; the days are counted by hand
 * (days_from_civil, Howard Hinnant's), so nothing depends on the C
 * library's own time zone.
 *
 * Header-only, so the face and the check on the Mac (test/tz_check.c) use
 * the very same code.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

typedef struct {
    char    kind;       /* 'M', 'J' or 'n' */
    int16_t m, w, d;    /* M: month, week, weekday; J and n: the day in d */
    int32_t secs;       /* the local time of day of the change */
} tz_rule_t;

typedef struct {
    bool      ok;
    bool      has_dst;
    int32_t   std_off;  /* seconds EAST of UTC: local = utc + off */
    int32_t   dst_off;
    tz_rule_t start, end;
} tz_t;

/* Days since 1970-01-01 of a civil date (m 1..12). */
static inline int32_t tz_days(int32_t y, int32_t m, int32_t d)
{
    y -= m <= 2;
    int32_t era = (y >= 0 ? y : y - 399) / 400;
    int32_t yoe = y - era * 400;
    int32_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int32_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

/* The civil date of days since 1970-01-01. */
static inline void tz_civil(int32_t z, int32_t *y, int32_t *m, int32_t *d)
{
    z += 719468;
    int32_t era = (z >= 0 ? z : z - 146096) / 146097;
    int32_t doe = z - era * 146097;
    int32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int32_t mp = (5 * doy + 2) / 153;
    *d = doy - (153 * mp + 2) / 5 + 1;
    *m = mp + (mp < 10 ? 3 : -9);
    *y = yoe + era * 400 + (*m <= 2);
}

static inline bool tz_leap(int32_t y)
{
    return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
}

/* Floor division of a time by a day: the day and the seconds into it. */
static inline int32_t tz_day_of(int64_t t, int32_t *sec)
{
    int64_t d = t / 86400;
    int64_t s = t - d * 86400;
    if (s < 0) {
        s += 86400;
        d--;
    }
    if (sec) {
        *sec = (int32_t)s;
    }
    return (int32_t)d;
}

/* ------------------------------------------------------------------ parsing */

static inline const char *tz_name(const char *p)
{
    if (*p == '<') {
        while (*p && *p != '>') p++;
        return *p ? p + 1 : NULL;
    }
    const char *s = p;
    while ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z')) p++;
    return p - s >= 3 ? p : NULL;
}

static inline const char *tz_num(const char *p, int32_t *out)
{
    if (*p < '0' || *p > '9') return NULL;
    int32_t v = 0;
    while (*p >= '0' && *p <= '9') v = v * 10 + (*p++ - '0');
    *out = v;
    return p;
}

/* [+-]hh[:mm[:ss]] in seconds, the sign as written */
static inline const char *tz_hms(const char *p, int32_t *out)
{
    int sign = 1;
    if (*p == '+' || *p == '-') {
        sign = *p == '-' ? -1 : 1;
        p++;
    }
    int32_t h, m = 0, s = 0;
    if (!(p = tz_num(p, &h))) return NULL;
    if (*p == ':') {
        if (!(p = tz_num(p + 1, &m))) return NULL;
        if (*p == ':' && !(p = tz_num(p + 1, &s))) return NULL;
    }
    *out = sign * (h * 3600 + m * 60 + s);
    return p;
}

static inline const char *tz_rule(const char *p, tz_rule_t *r)
{
    int32_t a, b, c;
    if (*p == 'M') {
        if (!(p = tz_num(p + 1, &a)) || *p != '.') return NULL;
        if (!(p = tz_num(p + 1, &b)) || *p != '.') return NULL;
        if (!(p = tz_num(p + 1, &c))) return NULL;
        if (a < 1 || a > 12 || b < 1 || b > 5 || c > 6) return NULL;
        r->kind = 'M';
        r->m = (int16_t)a;
        r->w = (int16_t)b;
        r->d = (int16_t)c;
    } else if (*p == 'J') {
        if (!(p = tz_num(p + 1, &a)) || a < 1 || a > 365) return NULL;
        r->kind = 'J';
        r->d = (int16_t)a;
    } else {
        if (!(p = tz_num(p, &a)) || a > 365) return NULL;
        r->kind = 'n';
        r->d = (int16_t)a;
    }
    r->secs = 7200;
    if (*p == '/' && !(p = tz_hms(p + 1, &r->secs))) return NULL;
    return p;
}

static inline tz_t tz_parse(const char *s)
{
    tz_t z = { 0 };
    const char *p = s ? tz_name(s) : NULL;
    int32_t off;
    if (!p || !(p = tz_hms(p, &off))) {
        return z;
    }
    z.std_off = -off;
    z.dst_off = z.std_off;
    if (*p == '\0') {
        z.ok = true;
        return z;
    }
    if (!(p = tz_name(p))) {
        return z;
    }
    z.has_dst = true;
    z.dst_off = z.std_off + 3600;
    if (*p && *p != ',') {
        if (!(p = tz_hms(p, &off))) return z;
        z.dst_off = -off;
    }
    if (*p == ',') {
        if (!(p = tz_rule(p + 1, &z.start)) || *p != ',') return z;
        if (!(p = tz_rule(p + 1, &z.end))) return z;
    } else {
        z.start = (tz_rule_t){ 'M', 3, 2, 0, 7200 };
        z.end = (tz_rule_t){ 'M', 11, 1, 0, 7200 };
    }
    z.ok = *p == '\0';
    return z;
}

/* ------------------------------------------------------------ evaluating */

/* The local moment (seconds, as if local time were UTC) of a rule in year y. */
static inline int64_t tz_when(int32_t y, const tz_rule_t *r)
{
    int32_t day;
    if (r->kind == 'J') {
        day = tz_days(y, 1, 1) + r->d - 1;
        if (tz_leap(y) && r->d >= 60) day++;
    } else if (r->kind == 'n') {
        day = tz_days(y, 1, 1) + r->d;
    } else {
        static const int8_t MDAYS[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
        int32_t first = tz_days(y, r->m, 1);
        int32_t wday = ((first % 7) + 11) % 7;            /* 1970-01-01 was a Thursday */
        int32_t md = 1 + (r->d - wday + 7) % 7 + (r->w - 1) * 7;
        int32_t len = MDAYS[r->m - 1] + (r->m == 2 && tz_leap(y));
        while (md > len) md -= 7;
        day = first + md - 1;
    }
    return (int64_t)day * 86400 + r->secs;
}

/* Whether summer time is in force at the UTC moment t. */
static inline bool tz_is_dst(const tz_t *z, int64_t t)
{
    if (!z->ok || !z->has_dst) {
        return false;
    }
    int32_t y, m, d;
    tz_civil(tz_day_of(t + z->std_off, NULL), &y, &m, &d);
    /* the start is given in standard time, the end in summer time */
    int64_t a = tz_when(y, &z->start) - z->std_off;
    int64_t b = tz_when(y, &z->end) - z->dst_off;
    if (a < b) {
        return t >= a && t < b;
    }
    return !(t >= b && t < a);          /* the southern summer straddles the new year */
}

/* The offset from UTC at t, seconds east. */
static inline int32_t tz_offset(const tz_t *z, int64_t t)
{
    return tz_is_dst(z, t) ? z->dst_off : z->std_off;
}

/* Local time of day and the day number (days since 1970) at offset 'off'. */
static inline int32_t tz_local(int64_t t, int32_t off, int *hour, int *min)
{
    int32_t sec;
    int32_t day = tz_day_of(t + off, &sec);
    *hour = sec / 3600;
    *min = sec / 60 % 60;
    return day;
}
