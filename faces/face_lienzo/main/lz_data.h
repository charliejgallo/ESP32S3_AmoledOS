/*
 * AmoledOS - Lienzo: what the watch knows, for the design to show.
 *
 * The weather as faces/face_info asks for it (Open-Meteo, the place chosen in
 * the Clima app) and kept in the same preference, so the two share the last
 * one; the Moon worked out offline with faces/face_luna's luna_astro.h.
 *
 * Development switches; on the board getenv() is NULL:
 *   LIENZO_DEMO="code,tenths"   made-up figures and that weather
 *   LIENZO_HORA="HH:MM[:SS]"    that time, going on from now
 */
#pragma once

#include "lz_format.h"
#include "aos_hal.h"
#include "aos_ui.h"
#include "aos_watchface.h"
#include "../../face_luna/main/luna_astro.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* aos_apps.h is not on a module's include path; the symbol is lent. */
bool aos_alarm_get(int index, int *minute_of_day, bool *enabled, int *days);

#define ALARMS          6
#define WX_PREF         "info_wx"       /* the Infographic's: the same weather */
#define LOCAL_EVERY_MS  3000
#define MOON_EVERY_S    600
#define FETCH_EVERY_S   1800
#define RETRY_MS        90000
#define RESP_MAX        1024

typedef struct {
    bool    valid;
    int     code, temp10, max10, min10, is_day;
    int32_t fetched;
} wx_t;

typedef struct {
    struct tm now;
    int32_t   shift;            /* LIENZO_HORA */
    bool      demo;

    int       batt, phone, notifs;      /* -1: unknown */
    uint32_t  steps, goal;
    int       alarm_min;                /* -1: none */
    float     moon_phase, moon_lit;
    uint32_t  local_ms;
    int32_t   moon_at;

    bool      have_place;
    int32_t   lat, lon;                 /* degrees x 10000 */
    wx_t      wx;
    int       req;
    uint32_t  next_try_ms;
} lz_data_t;

static uint32_t up_ms(void)
{
    return lv_tick_get();
}

/* -------------------------------------------------------------------------- */
/* The weather                                                                */
/* -------------------------------------------------------------------------- */

static const char *after(const char *obj, const char *key)
{
    char pat[40];
    snprintf(pat, sizeof(pat), "\"%s\":", key);
    const char *p = obj ? strstr(obj, pat) : NULL;
    return p ? p + strlen(pat) : NULL;
}

static int num10(const char *p)
{
    return p ? (int)(strtof(p, NULL) * 10.0f + (*p == '-' ? -0.5f : 0.5f)) : 0;
}

static const char *first(const char *p)
{
    return (p && *p == '[') ? p + 1 : NULL;
}

static bool wx_parse(const char *json, wx_t *w)
{
    const char *cur = strstr(json, "\"current\":{");
    const char *day = strstr(json, "\"daily\":{");
    if (!cur || !day || !after(cur, "weather_code")) {
        return false;
    }
    memset(w, 0, sizeof(*w));
    w->code = atoi(after(cur, "weather_code"));
    w->temp10 = num10(after(cur, "temperature_2m"));
    w->is_day = after(cur, "is_day") ? atoi(after(cur, "is_day")) : 1;
    w->max10 = num10(first(after(day, "temperature_2m_max")));
    w->min10 = num10(first(after(day, "temperature_2m_min")));
    w->fetched = (int32_t)time(NULL);
    w->valid = true;
    return true;
}

/* kept in the NVS: no card needed, written at most every half hour */
static void wx_save(const lz_data_t *f)
{
    char s[96];
    const wx_t *w = &f->wx;
    snprintf(s, sizeof(s), "%ld %ld %ld %d %d %d %d %d", (long)f->lat, (long)f->lon, (long)w->fetched,
             w->code, w->temp10, w->max10, w->min10, w->is_day);
    aos_hal_pref_set_str(WX_PREF, s);
}

static void wx_load(lz_data_t *f)
{
    char s[96];
    if (!aos_hal_pref_get_str(WX_PREF, s, sizeof(s))) {
        return;
    }
    long lat = 0, lon = 0, at = 0;
    wx_t w = { 0 };
    if (sscanf(s, "%ld %ld %ld %d %d %d %d %d", &lat, &lon, &at, &w.code, &w.temp10, &w.max10, &w.min10,
               &w.is_day) == 8 && lat == f->lat && lon == f->lon) {
        w.fetched = (int32_t)at;
        w.valid = true;
        f->wx = w;
    }
}

static void deg(char *out, size_t n, int32_t v)
{
    snprintf(out, n, "%s%ld.%04ld", (v < 0 && v > -10000) ? "-" : "", (long)(v / 10000),
             (long)labs(v % 10000));
}

static void wx_fetch(lz_data_t *f)
{
    char lat[16], lon[16], url[300];
    deg(lat, sizeof(lat), f->lat);
    deg(lon, sizeof(lon), f->lon);
    snprintf(url, sizeof(url),
             "https://api.open-meteo.com/v1/forecast?latitude=%s&longitude=%s"
             "&current=temperature_2m,weather_code,is_day"
             "&daily=temperature_2m_max,temperature_2m_min&forecast_days=1&timezone=auto", lat, lon);
    int id = aos_hal_http_get(url, RESP_MAX);
    if (id > 0) {
        f->req = id;
    }
    f->next_try_ms = up_ms() + RETRY_MS;
}

static bool wx_poll(lz_data_t *f)
{
    if (!f->req || aos_hal_http_state(f->req) == AOS_HTTP_BUSY) {
        return false;
    }
    const char *body = aos_hal_http_body(f->req);
    wx_t fresh;
    bool got = aos_hal_http_state(f->req) == AOS_HTTP_DONE && body && wx_parse(body, &fresh);
    if (got) {
        f->wx = fresh;
        wx_save(f);
    }
    aos_hal_http_release(f->req);
    f->req = 0;
    return got;
}

static void wx_maybe_fetch(lz_data_t *f, bool used, bool aod)
{
    if (!used || !f->have_place || f->demo || f->req || aod || !aos_watchface_live()) {
        return;
    }
    int32_t now = (int32_t)time(NULL);
    bool old = !f->wx.valid || now - f->wx.fetched > FETCH_EVERY_S || now < f->wx.fetched;
    if (old && aos_hal_net_state() == AOS_NET_CONNECTED && (int32_t)(up_ms() - f->next_try_ms) >= 0) {
        wx_fetch(f);
    }
}

/* the page's ten pictures and words, in its order */
static int wx_sky(const wx_t *w)
{
    int c = w->code;
    if (!w->valid)              return -1;
    if (c == 0)                 return w->is_day ? 0 : 1;
    if (c <= 2)                 return w->is_day ? 2 : 3;
    if (c == 3)                 return 4;
    if (c == 45 || c == 48)     return 5;
    if (c >= 51 && c <= 57)     return 6;
    if ((c >= 71 && c <= 77) || c == 85 || c == 86) return 8;
    if (c >= 95)                return 9;
    return 7;
}

/* -------------------------------------------------------------------------- */
/* The watch's own                                                            */
/* -------------------------------------------------------------------------- */

static void read_now(lz_data_t *f)
{
    aos_hal_time_now(&f->now);
    if (f->shift) {
        time_t t = mktime(&f->now) + f->shift;
        localtime_r(&t, &f->now);
    }
}

static void read_alarm(lz_data_t *f)
{
    int now_min = f->now.tm_hour * 60 + f->now.tm_min, best = -1;
    f->alarm_min = -1;
    for (int i = 0; i < ALARMS; i++) {
        int m = -1, days = 0;
        bool on = false;
        if (!aos_alarm_get(i, &m, &on, &days) || m < 0 || !on) {
            continue;
        }
        for (int ahead = 0; ahead <= 7; ahead++) {
            int in = ahead * 1440 + m - now_min;
            if (in <= 0 || !(days & (1 << ((f->now.tm_wday + ahead) % 7)))) {
                continue;
            }
            if (best < 0 || in < best) {
                best = in;
                f->alarm_min = m;
            }
            break;
        }
    }
}

static void read_local(lz_data_t *f)
{
    f->local_ms = up_ms();
    aos_battery_t b;
    f->batt = aos_hal_battery_read(&b) ? b.percent : -1;
    aos_steps_info_t st;
    if (aos_hal_steps_get(&st)) {
        f->steps = st.today;
        f->goal = st.goal ? st.goal : 8000;
    }
    int p = -1;
    f->phone = aos_hal_bt_phone_battery(&p) ? p : -1;
    f->notifs = aos_hal_notif_count();
    read_alarm(f);
    int32_t t = (int32_t)time(NULL);
    if (t - f->moon_at >= MOON_EVERY_S || t < f->moon_at) {
        f->moon_at = t;
        f->moon_phase = la_phase(t + f->shift);
        f->moon_lit = la_illuminated(t + f->shift);
    }
    if (f->demo) {
        f->batt = 76;
        f->steps = 6214;
        f->goal = 8000;
        f->phone = 58;
        f->notifs = 3;
        f->alarm_min = 7 * 60 + 30;
    }
}

static void data_init(lz_data_t *f)
{
    int32_t lat = 0, lon = 0;
    f->goal = 8000;
    f->have_place = aos_hal_pref_get_i32("clima_lat", &lat) && aos_hal_pref_get_i32("clima_lon", &lon);
    f->lat = lat;
    f->lon = lon;
    if (f->have_place) {
        wx_load(f);
    }
    const char *demo = getenv("LIENZO_DEMO");
    if (demo) {
        int code = 2, t10 = 230;
        sscanf(demo, "%d,%d", &code, &t10);
        f->demo = true;
        f->wx = (wx_t){ .valid = true, .code = code, .temp10 = t10, .max10 = t10 + 40, .min10 = t10 - 90,
                        .is_day = 1, .fetched = (int32_t)time(NULL) };
    }
    const char *hora = getenv("LIENZO_HORA");
    if (hora) {
        int hh = 10, mm = 9, ss = 30;
        sscanf(hora, "%d:%d:%d", &hh, &mm, &ss);
        struct tm t;
        aos_hal_time_now(&t);
        f->shift = (hh - t.tm_hour) * 3600 + (mm - t.tm_min) * 60 + (ss - t.tm_sec);
    }
    read_now(f);
    f->moon_at = -MOON_EVERY_S;
    read_local(f);
}

/* -------------------------------------------------------------------------- */
/* What the design asks for                                                   */
/* -------------------------------------------------------------------------- */

static void put_num(char *out, size_t n, bool known, int v)
{
    if (known) {
        snprintf(out, n, "%d", v);
    } else {
        snprintf(out, n, "--");
    }
}

static int round10(int v)
{
    return (v + (v < 0 ? -5 : 5)) / 10;
}

static void data_number(const lz_data_t *f, int what, char *out, size_t n)
{
    const struct tm *t = &f->now;
    switch (what) {
    case LZN_HH:    snprintf(out, n, "%02d", aos_ui_hour(t->tm_hour)); break;
    case LZN_H:     snprintf(out, n, "%d", aos_ui_hour(t->tm_hour)); break;
    case LZN_H24:   snprintf(out, n, "%02d", t->tm_hour); break;
    case LZN_H12:   snprintf(out, n, "%d", t->tm_hour % 12 ? t->tm_hour % 12 : 12); break;
    case LZN_MM:    snprintf(out, n, "%02d", t->tm_min); break;
    case LZN_SS:    snprintf(out, n, "%02d", t->tm_sec); break;
    case LZN_D:     snprintf(out, n, "%d", t->tm_mday); break;
    case LZN_DD:    snprintf(out, n, "%02d", t->tm_mday); break;
    case LZN_MO:    snprintf(out, n, "%02d", t->tm_mon + 1); break;
    case LZN_YEAR:  snprintf(out, n, "%d", t->tm_year + 1900); break;
    case LZN_YY:    snprintf(out, n, "%02d", t->tm_year % 100); break;
    case LZN_YDAY:  snprintf(out, n, "%d", t->tm_yday + 1); break;
    case LZN_WEEK: {
        /* ISO 8601: the week of its Thursday */
        int wd = (t->tm_wday + 6) % 7, y = t->tm_year + 1900;
        int th = t->tm_yday - wd + 3;
        int leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
        if (th < 0) {
            int p = y - 1;
            th += (p % 4 == 0 && p % 100 != 0) || p % 400 == 0 ? 366 : 365;
        } else if (th >= 365 + leap) {
            th -= 365 + leap;
        }
        snprintf(out, n, "%d", th / 7 + 1);
        break;
    }
    case LZN_BATT:  put_num(out, n, f->batt >= 0, f->batt); break;
    case LZN_PHONE: put_num(out, n, f->phone >= 0, f->phone); break;
    case LZN_STEPS: snprintf(out, n, "%lu", (unsigned long)f->steps); break;
    case LZN_GOAL:  snprintf(out, n, "%lu", (unsigned long)f->goal); break;
    case LZN_STEPS_PCT:
        snprintf(out, n, "%lu", (unsigned long)(f->steps * 100u / (f->goal ? f->goal : 8000)));
        break;
    case LZN_TEMP:  put_num(out, n, f->wx.valid, round10(f->wx.temp10)); break;
    case LZN_TMIN:  put_num(out, n, f->wx.valid, round10(f->wx.min10)); break;
    case LZN_TMAX:  put_num(out, n, f->wx.valid, round10(f->wx.max10)); break;
    case LZN_NOTIF: snprintf(out, n, "%d", f->notifs); break;
    case LZN_MOON:  snprintf(out, n, "%d", (int)(f->moon_lit * 100.0f + 0.5f)); break;
    case LZN_ALARM:
        if (f->alarm_min >= 0) {
            snprintf(out, n, "%02d:%02d", aos_ui_hour(f->alarm_min / 60), f->alarm_min % 60);
        } else {
            snprintf(out, n, "--");
        }
        break;
    default:        out[0] = '\0'; break;
    }
}

/* Which word of a list; -1: none. */
static int data_word(const lz_data_t *f, int what)
{
    switch (what) {
    case LZW_WDAY:  return f->now.tm_wday;
    case LZW_MONTH: return f->now.tm_mon;
    case LZW_SKY:   return wx_sky(&f->wx);
    case LZW_MOON:  return (int)((f->moon_phase + 22.5f) / 45.0f) % 8;
    case LZW_AMPM:  return aos_hal_clock_12h() ? f->now.tm_hour >= 12 : -1;
    default:        return -1;
    }
}

/* 0..10000 */
static int data_value(const lz_data_t *f, int what)
{
    const struct tm *t = &f->now;
    int v = 0;
    switch (what) {
    case LZS_HOUR12: return ((t->tm_hour % 12) * 60 + t->tm_min) * 10000 / 720;
    case LZS_HOUR24: return (t->tm_hour * 60 + t->tm_min) * 10000 / 1440;
    case LZS_MIN:    return (t->tm_min * 6 + t->tm_sec / 10) * 10000 / 360;
    case LZS_SEC:    return t->tm_sec * 10000 / 60;
    case LZS_BATT:   v = f->batt * 100; break;
    case LZS_PHONE:  v = f->phone * 100; break;
    case LZS_STEPS:  v = (int)((float)f->steps * 10000.0f / (float)(f->goal ? f->goal : 8000)); break;
    case LZS_MOON:   v = (int)(f->moon_lit * 10000.0f); break;
    case LZS_TEMP:
        if (f->wx.valid && f->wx.max10 > f->wx.min10) {
            v = (f->wx.temp10 - f->wx.min10) * 10000 / (f->wx.max10 - f->wx.min10);
        }
        break;
    case LZS_WDAY:   return (t->tm_wday + 6) % 7 * 10000 / 7;       /* from Monday */
    case LZS_YDAY:   return t->tm_yday * 10000 / 366;
    default:         break;
    }
    return v < 0 ? 0 : (v > 10000 ? 10000 : v);
}

/* Which of 'count' pictures; -1: none. */
static int data_picture(const lz_data_t *f, int what, int count)
{
    if (what == LZI_SKY) {
        int k = wx_sky(&f->wx);
        return k < count ? k : -1;
    }
    if (what == LZI_MOON && count > 0) {
        int k = (int)(f->moon_phase * (float)count / 360.0f + 0.5f) % count;
        /* south of the equator it is seen the other way up */
        return f->lat < 0 ? (count - k) % count : k;
    }
    return -1;
}
