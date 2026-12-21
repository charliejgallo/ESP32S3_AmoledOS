/*
 * AmoledOS - Terminal, a watchface: a console that types the time and the
 * watch's state as commands and their output.
 *
 * At the top, always there, the output of `date`: the time in large digits
 * and the date under it, rewritten when the minute changes. Under a rule, a
 * console of nine rows: every few seconds a command is typed at the prompt
 * letter by letter (battery, steps, uptime, weather, notif, date), its output
 * appears, and a new prompt waits with the cursor blinking. Rows scroll up as
 * on a real terminal.
 *
 * The prompt is "<watch>@amoledos:~$", the watch's name from Settings (the
 * one the portal shows in /ajustes) unless the page gives another.
 *
 * Drawing: one LVGL object the size of the screen, drawn by hand in its
 * DRAW_MAIN event with lv_draw_label and lv_draw_fill. Nothing is redrawn
 * that did not change: a typed letter invalidates its row, the cursor's blink
 * its cell, a new minute the time's box; LVGL redraws only those areas, and
 * the event draws only what crosses them. A scroll redraws the console. The
 * CRT effect is drawn in the same pass: scan lines (one dark line every three
 * rows of pixels over what was drawn) and a glow (each text drawn first,
 * faintly, a pixel or two to each side).
 *
 * The font is JetBrains Mono (SIL OFL 1.1), carried in the module:
 * term_mono_20.c for the console and term_big_96.c (the digits only) for the
 * time; tools/gen_font.py makes them.
 *
 * Dimmed: the prompt with `date` and the time and the date in the phosphor's
 * dim shade; no console, no cursor, no effect. Once a minute.
 *
 * The data are read when a command runs, never polled. The weather is Clima's
 * place (clima_lat, clima_lon, clima_city), asked of Open-Meteo as the
 * Landscape asks it, at most every 30 minutes and only while the screen is
 * lit and `weather` is among the commands; the last answer is kept in a
 * preference (term_wx), so it shows at once after a restart, without a card.
 *
 * Settings: face_terminal.cfg beside the face (written by its page,
 * /face_terminal): color=verde|ambar|blanco|azul, barrido=1|0 (scan lines),
 * brillo=1|0 (glow), h12=0|1, comandos=date,battery,steps,uptime,weather,notif
 * (the ones to type, in that order) and nombre= (the prompt's user, or a
 * whole user@host; empty for the watch's name).
 */
#include "lvgl.h"
#include "aos_watchface.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_hal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

LV_FONT_DECLARE(term_mono_20);
LV_FONT_DECLARE(term_big_96);

#define FACE_ID     "face.terminal"
#define CFG_FILE    "face_terminal.cfg"
#define WX_PREF     "term_wx"

#define W           368
#define H           448
#define MX          16                  /* left margin of every row */
#define CW          12                  /* a cell of term_mono_20 */
#define COLS        28                  /* (368 - 2 * 16) / 12 */
#define PITCH       26                  /* a row */
#define HEAD_Y      22                  /* the prompt with `date` */
#define TIME_Y      58                  /* the large time */
#define BIG_H       76
#define DATE_Y      140                 /* the date under it */
#define RULE_Y      166
#define CON_Y       194                 /* the console */
#define ROWS        9 
#define ROWB        96                  /* bytes of a row: UTF-8 and colour marks */
#define OUT_MAX     5                   /* lines of a command's output */

#define FRAME_MS    50                  /* at most 20 a second, and most do nothing */
#define BLINK_MS    530
#define CFG_EVERY   10000
#define WX_AGE      (30 * 60)           /* s: a forecast older is asked again */
#define WX_RETRY    (5 * 60 * 1000)     /* ms after a failed request */
#define WX_BYTES    4096

/* the colour marks inside a row's text */
#define M_DIM       1
#define M_TXT       2
#define M_HI        3
#define D           "\001"
#define T           "\002"
#define B           "\003"

#define SCAN_OPA    LV_OPA_30
#define GLOW_OPA    48                  /* per copy: two copies to each side */

typedef struct {
    const char *key;
    uint32_t    hi, txt, dim;           /* lit */
    uint32_t    aod_hi, aod_dim;        /* dimmed */
} pal_t;

static const pal_t PALS[] = {
    { "verde",  0xC4FFD2, 0x3CFF6E, 0x1C8C3C, 0x2E9A4A, 0x175C2A },
    { "ambar",  0xFFDC90, 0xFFB21E, 0x9C6A08, 0xA87414, 0x664608 },
    { "blanco", 0xFFFFFF, 0xD6D6D6, 0x7C7C7C, 0x8C8C8C, 0x505050 },
    { "azul",   0xD2ECFF, 0x52BAFF, 0x2A6898, 0x3478AE, 0x1E4466 },
};
#define NPALS   (int)(sizeof(PALS) / sizeof(PALS[0]))

enum { CMD_DATE, CMD_BATTERY, CMD_STEPS, CMD_UPTIME, CMD_WEATHER, CMD_NOTIF, NCMD };
static const char *const CMD_NAME[NCMD] = { "date", "battery", "steps", "uptime", "weather", "notif" };

enum { ST_IDLE, ST_TYPE, ST_ENTER, ST_OUT };

typedef struct {
    bool    valid;
    int32_t fetched, lat, lon;
    int     code, temp10, wind, max10, min10, hum;
} wx_t;

typedef struct {
    lv_obj_t *obj;
    bool      aod;

    /* settings */
    int       color;
    bool      scan, glow, h12;
    uint8_t   cmd[NCMD];
    int       ncmd;
    char      nombre[32];
    uint32_t  cfg_ms;

    /* the top: `date` */
    char      head[80];
    char      hhmm[8];
    char      ampm[4];
    char      date_s[80];
    int       shown_min;
    int       big_adv;

    /* the console */
    char      row[ROWS][ROWB];
    int       cur, col;                 /* the cursor's row and column */
    uint8_t   mark;                     /* the colour being written */
    char      prompt[64];               /* with its marks */
    int       state;
    uint32_t  next_ms;
    int       next_cmd;
    const char *typing;
    int       typed;
    char      out[OUT_MAX][ROWB];
    int       nout, out_i;
    bool      cursor_on;
    uint32_t  blink_ms;
    uint32_t  seed;

    /* the weather */
    wx_t      wx;
    int       req;
    uint32_t  wx_next_ms;
    char      city[40];
} term_t;

/* -------------------------------------------------------------------------- */
/* Small things                                                                */
/* -------------------------------------------------------------------------- */

static inline uint32_t up_ms(void)
{
    return (uint32_t)aos_hal_uptime_ms();
}

static uint32_t rnd(term_t *t, uint32_t lo, uint32_t hi)
{
    uint32_t x = t->seed;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    t->seed = x;
    return lo + x % (hi - lo + 1);
}

/* Upper-case Latin-1 in UTF-8 to lower case: the system's day and month
 * names are capitals ("SÁB"), a console prints them as `date` does. */
static void lower(char *s)
{
    for (unsigned char *p = (unsigned char *)s; *p; p++) {
        if (*p >= 'A' && *p <= 'Z') {
            *p += 32;
        } else if (*p == 0xC3 && p[1] >= 0x80 && p[1] <= 0x9E && p[1] != 0x97) {
            p[1] += 0x20;
            p++;
        }
    }
}

/* The time zone's abbreviation from the POSIX TZ string ("CET-1CEST,...",
 * "<-03>3"): the standard name, or the summer one when it is summer. */
static void tz_name(char *out, size_t n, bool dst)
{
    const char *tz = aos_hal_timezone_get();
    out[0] = '\0';
    if (!tz) {
        return;
    }
    for (int part = 0; part <= (dst ? 1 : 0); part++) {
        size_t k = 0;
        if (*tz == '<') {
            tz++;
            while (*tz && *tz != '>' && k + 1 < n) out[k++] = *tz++;
            if (*tz == '>') tz++;
        } else {
            while (((*tz >= 'A' && *tz <= 'Z') || (*tz >= 'a' && *tz <= 'z')) && k + 1 < n) {
                out[k++] = *tz++;
            }
        }
        out[k] = '\0';
        if (part == 0 && dst) {
            while (*tz && *tz != ',' && *tz != '<' && !((*tz >= 'A' && *tz <= 'Z') || (*tz >= 'a' && *tz <= 'z'))) {
                tz++;
            }
            if (!*tz || *tz == ',') {
                return;                 /* no summer name: keep the standard one */
            }
        }
    }
}

static void day_month(char *out, size_t n, const struct tm *tm)
{
    char d[16], m[16];
    snprintf(d, sizeof(d), "%s", aos_day_name(tm->tm_wday));
    snprintf(m, sizeof(m), "%s", aos_month_name(tm->tm_mon));
    lower(d);
    lower(m);
    snprintf(out, n, "%s %2d %s", d, tm->tm_mday, m);
}

/* -------------------------------------------------------------------------- */
/* Invalidation                                                                */
/* -------------------------------------------------------------------------- */

static void inv(term_t *t, int x1, int y1, int x2, int y2)
{
    if (!t->obj) {
        return;
    }
    lv_area_t a = { x1, y1, x2, y2 };
    lv_obj_invalidate_area(t->obj, &a);
}

static void inv_row(term_t *t, int r)
{
    int y = CON_Y + r * PITCH;
    inv(t, 0, y - 2, W - 1, y + PITCH + 1);
}

static void inv_console(term_t *t)
{
    inv(t, 0, CON_Y - 2, W - 1, CON_Y + ROWS * PITCH + 1);
}

static void inv_top(term_t *t)
{
    inv(t, 0, TIME_Y - 4, W - 1, DATE_Y + PITCH + 1);
}

/* -------------------------------------------------------------------------- */
/* The console                                                                 */
/* -------------------------------------------------------------------------- */

static void row_append(term_t *t, const char *s, int n)
{
    char *r = t->row[t->cur];
    size_t len = strlen(r);
    if (len + (size_t)n < ROWB) {
        memcpy(r + len, s, (size_t)n);
        r[len + n] = '\0';
    }
}

static void con_nl(term_t *t)
{
    inv_row(t, t->cur);                 /* the cursor leaves it */
    if (t->cur + 1 >= ROWS) {
        memmove(t->row[0], t->row[1], (ROWS - 1) * ROWB);
        t->row[ROWS - 1][0] = '\0';
        inv_console(t);
    } else {
        t->cur++;
        t->row[t->cur][0] = '\0';
        inv_row(t, t->cur);
    }
    t->col = 0;
}

/* Writes at the cursor, wrapping at the edge; the marks change the colour. */
static void con_put(term_t *t, const char *s)
{
    while (*s) {
        unsigned char c = (unsigned char)*s;
        if (c < 8) {
            t->mark = c;
            row_append(t, s, 1);
            s++;
            continue;
        }
        int n = c < 0xC0 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        if (t->col >= COLS) {
            con_nl(t);
            char m = (char)t->mark;
            row_append(t, &m, 1);
        }
        row_append(t, s, n);
        t->col++;
        s += n;
    }
    inv_row(t, t->cur);
}

static void con_line(term_t *t, const char *s)
{
    if (t->col > 0 || t->row[t->cur][0]) {
        con_nl(t);
    }
    t->mark = M_TXT;
    con_put(t, s);
}

static void con_prompt(term_t *t)
{
    con_line(t, t->prompt);
}

/* -------------------------------------------------------------------------- */
/* What the commands print                                                     */
/* -------------------------------------------------------------------------- */

static void out_clear(term_t *t)
{
    t->nout = 0;
    t->out_i = 0;
}

static char *out_next(term_t *t)
{
    return t->nout < OUT_MAX ? t->out[t->nout++] : t->out[OUT_MAX - 1];
}

/* "[########------------]" in bright and dim, 'cells' wide inside */
static void bar(char *out, size_t n, int pct, int cells)
{
    int full = (pct * cells + 50) / 100;
    if (full > cells) full = cells;
    if (full < 0) full = 0;
    size_t k = 0;
    out[k++] = M_DIM;
    out[k++] = '[';
    out[k++] = M_HI;
    for (int i = 0; i < full && k + 4 < n; i++) out[k++] = '#';
    out[k++] = M_DIM;
    for (int i = full; i < cells && k + 3 < n; i++) out[k++] = '-';
    out[k++] = ']';
    out[k] = '\0';
}

static void run_date(term_t *t)
{
    struct tm tm;
    aos_hal_time_now(&tm);
    char dm[24], tz[12];
    day_month(dm, sizeof(dm), &tm);
    tz_name(tz, sizeof(tz), tm.tm_isdst > 0);
    snprintf(out_next(t), ROWB, T "%s %d " B "%02d:%02d:%02d" D " %s", dm, tm.tm_year + 1900,
             tm.tm_hour, tm.tm_min, tm.tm_sec, tz);
}

static void run_battery(term_t *t)
{
    aos_battery_t b;
    if (!aos_hal_battery_read(&b) || b.percent < 0) {
        snprintf(out_next(t), ROWB, D "%s", _("batería: sin datos"));
        return;
    }
    char bb[40];
    bar(bb, sizeof(bb), b.percent, 20);
    snprintf(out_next(t), ROWB, "%s " B "%3d%%", bb, b.percent);
    const char *st = b.charging ? _("cargando")
                   : (b.usb_present && b.percent >= 99) ? _("cargada") : _("descargando");
    char *o = out_next(t);
    int k = snprintf(o, ROWB, T "%s" D "  %d.%02d V", st, (int)b.voltage, (int)(b.voltage * 100.0f + 0.5f) % 100);
    if (b.temperature == b.temperature && k > 0 && k < ROWB) {     /* not NAN */
        snprintf(o + k, ROWB - k, "  %d\xC2\xB0" "C", (int)(b.temperature + (b.temperature < 0 ? -0.5f : 0.5f)));
    }
}

static void run_steps(term_t *t)
{
    aos_steps_info_t s;
    if (!aos_hal_steps_get(&s)) {
        snprintf(out_next(t), ROWB, D "%s", _("pasos: sin datos"));
        return;
    }
    snprintf(out_next(t), ROWB, B "%lu " T "%s" D "  / %lu", (unsigned long)s.today,
             s.today == 1 ? _("paso") : _("pasos"),
             (unsigned long)s.goal);
    if (s.goal > 0) {
        int pct = (int)((uint64_t)s.today * 100 / s.goal);
        char bb[40];
        bar(bb, sizeof(bb), pct > 100 ? 100 : pct, 20);
        snprintf(out_next(t), ROWB, "%s " B "%3d%%", bb, pct > 999 ? 999 : pct);
    }
    if (s.history[0] > 0) {
        snprintf(out_next(t), ROWB, D "%s " T "%lu", _("ayer:"), (unsigned long)s.history[0]);
    }
}

static void run_uptime(term_t *t)
{
    uint32_t up = (uint32_t)(aos_hal_uptime_ms() / 1000);
    struct tm tm;
    aos_hal_time_now(&tm);
    int days = (int)(up / 86400), h = (int)(up / 3600 % 24), m = (int)(up / 60 % 60);
    char *o = out_next(t);
    int k = snprintf(o, ROWB, B "%02d:%02d:%02d" T " up ", tm.tm_hour, tm.tm_min, tm.tm_sec);
    if (days > 0 && k > 0 && k < ROWB) {
        k += snprintf(o + k, ROWB - k, "%d %s, ", days, days == 1 ? _("día") : _("días"));
    }
    if (k > 0 && k < ROWB) {
        snprintf(o + k, ROWB - k, "%d:%02d", h, m);
    }
    /* when it started */
    time_t boot = time(NULL) - (time_t)up;
    struct tm bt;
    if (aos_hal_time_is_valid() && localtime_r(&boot, &bt)) {
        char dm[24];
        day_month(dm, sizeof(dm), &bt);
        snprintf(out_next(t), ROWB, D "%s " T "%s %02d:%02d", _("desde"), dm, bt.tm_hour, bt.tm_min);
    }
}

static const char *wx_text(int code)
{
    static const char *const K[] = {
        N_("Despejado"), N_("Algo nublado"), N_("Nublado"), N_("Niebla"),
        N_("Llovizna"), N_("Lluvia"), N_("Nieve"), N_("Tormenta"),
    };
    int k = code == 0 ? 0 : code <= 2 ? 1 : code == 3 ? 2 : (code == 45 || code == 48) ? 3
          : (code >= 51 && code <= 57) ? 4
          : ((code >= 71 && code <= 77) || code == 85 || code == 86) ? 6
          : code >= 95 ? 7 : 5;
    return _(K[k]);
}

/* tenths of a degree as "-3.5" or "12" */
static void deg10(char *out, size_t n, int v)
{
    int a = v < 0 ? -v : v;
    snprintf(out, n, "%s%d.%d", v < 0 ? "-" : "", a / 10, a % 10);
}

static void run_weather(term_t *t)
{
    int32_t lat, lon;
    bool place = aos_hal_pref_get_i32("clima_lat", &lat) && aos_hal_pref_get_i32("clima_lon", &lon);
    if (!place && !t->wx.valid) {
        snprintf(out_next(t), ROWB, D "%s", _("sin lugar: elegilo en Clima"));
        return;
    }
    if (!t->wx.valid) {
        snprintf(out_next(t), ROWB, D "%s", _("sin datos todavía"));
        return;
    }
    if (t->city[0]) {
        snprintf(out_next(t), ROWB, D "%s", t->city);
    }
    char now[12], mx[12], mn[12];
    deg10(now, sizeof(now), t->wx.temp10);
    snprintf(out_next(t), ROWB, B "%s\xC2\xB0" "C  " T "%s", now, wx_text(t->wx.code));
    snprintf(mx, sizeof(mx), "%d", (t->wx.max10 + (t->wx.max10 < 0 ? -5 : 5)) / 10);
    snprintf(mn, sizeof(mn), "%d", (t->wx.min10 + (t->wx.min10 < 0 ? -5 : 5)) / 10);
    snprintf(out_next(t), ROWB, D "%s " T "%s\xC2\xB0" D "  %s " T "%s\xC2\xB0", _("máx"), mx, _("mín"), mn);
    snprintf(out_next(t), ROWB, D "%s " T "%d km/h" D "  %s " T "%d%%", _("viento"), t->wx.wind,
             _("humedad"), t->wx.hum);
}

static void run_notif(term_t *t)
{
    int n = aos_hal_notif_count();
    if (n <= 0) {
        snprintf(out_next(t), ROWB, D "%s", _("sin avisos"));
        return;
    }
    snprintf(out_next(t), ROWB, B "%d " T "%s", n, n == 1 ? _("aviso") : _("avisos"));
    /* how many from each app, like `sort | uniq -c`: the three with most */
    struct { char app[24]; int n; } g[8];
    int ng = 0;
    static aos_notif_t nt;              /* 400 bytes: not on the stack */
    for (int i = 0; i < n && i < 64; i++) {
        if (!aos_hal_notif_at(i, &nt)) {
            continue;
        }
        const char *app = nt.app[0] ? nt.app : "?";
        int j = 0;
        while (j < ng && strncmp(g[j].app, app, sizeof(g[j].app) - 1) != 0) j++;
        if (j == ng) {
            if (ng == 8) continue;
            size_t k = 0;
            for (; app[k] && k < sizeof(g[ng].app) - 1; k++) g[ng].app[k] = app[k];
            g[ng].app[k] = '\0';
            g[ng++].n = 0;
        }
        g[j].n++;
    }
    for (int k = 0; k < 3 && k < ng; k++) {
        int best = k;
        for (int j = k + 1; j < ng; j++) {
            if (g[j].n > g[best].n) best = j;
        }
        if (best != k) {
            char app[24];
            int c = g[k].n;
            memcpy(app, g[k].app, sizeof(app));
            memcpy(g[k].app, g[best].app, sizeof(app));
            g[k].n = g[best].n;
            memcpy(g[best].app, app, sizeof(app));
            g[best].n = c;
        }
        /* app names from the phone: only what the font has, and short */
        char clean[24];
        int m = 0;
        for (const unsigned char *p = (const unsigned char *)g[k].app; *p && m < 20; p++) {
            if (*p >= 0x20 && *p < 0x7F) clean[m++] = (char)*p;
            else if (*p == 0xC3 && p[1] >= 0x80 && p[1] <= 0xBF && m < 19) { clean[m++] = (char)p[0]; clean[m++] = (char)p[1]; p++; }
        }
        clean[m] = '\0';
        snprintf(out_next(t), ROWB, B "%4d " T "%s", g[k].n, clean);
    }
}

static void run(term_t *t, int cmd)
{
    out_clear(t);
    switch (cmd) {
    case CMD_DATE:    run_date(t); break;
    case CMD_BATTERY: run_battery(t); break;
    case CMD_STEPS:   run_steps(t); break;
    case CMD_UPTIME:  run_uptime(t); break;
    case CMD_WEATHER: run_weather(t); break;
    case CMD_NOTIF:   run_notif(t); break;
    default: break;
    }
}

/* A whole command at once: the console's first screen. */
static void run_now(term_t *t, int cmd)
{
    con_put(t, CMD_NAME[cmd]);
    run(t, cmd);
    for (int i = 0; i < t->nout; i++) {
        con_line(t, t->out[i]);
    }
    con_prompt(t);
}

/* -------------------------------------------------------------------------- */
/* The weather                                                                 */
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
    if (p && *p == '[') p++;
    return p ? (int)(strtof(p, NULL) * 10.0f + (*p == '-' ? -0.5f : 0.5f)) : 0;
}

static void wx_save(const term_t *t)
{
    char s[96];
    const wx_t *w = &t->wx;
    snprintf(s, sizeof(s), "%ld %d %d %d %d %d %d %ld %ld", (long)w->fetched, w->code, w->temp10,
             w->wind, w->max10, w->min10, w->hum, (long)w->lat, (long)w->lon);
    aos_hal_pref_set_str(WX_PREF, s);
}

static void wx_load(term_t *t, int32_t lat, int32_t lon)
{
    char s[96] = "";
    long at = 0, la = 0, lo = 0;
    wx_t w = { 0 };
    if (aos_hal_pref_get_str(WX_PREF, s, sizeof(s)) &&
        sscanf(s, "%ld %d %d %d %d %d %d %ld %ld", &at, &w.code, &w.temp10, &w.wind, &w.max10,
               &w.min10, &w.hum, &la, &lo) == 9 && la == lat && lo == lon) {
        w.fetched = (int32_t)at;
        w.lat = lat;
        w.lon = lon;
        w.valid = true;
        t->wx = w;
    }
}

static void deg(char *out, size_t n, int32_t v)
{
    snprintf(out, n, "%s%ld.%04ld", (v < 0 && v > -10000) ? "-" : "", (long)(v / 10000),
             (long)labs(v % 10000));
}

static bool wants_weather(const term_t *t)
{
    for (int i = 0; i < t->ncmd; i++) {
        if (t->cmd[i] == CMD_WEATHER) return true;
    }
    return false;
}

/* Asks, collects the answer: from refresh(), lit. */
static void wx_poll(term_t *t)
{
    if (t->req) {
        aos_http_state_t st = aos_hal_http_state(t->req);
        if (st == AOS_HTTP_BUSY) {
            return;
        }
        const char *body = aos_hal_http_body(t->req);
        const char *cur = body ? strstr(body, "\"current\":{") : NULL;
        const char *day = body ? strstr(body, "\"daily\":{") : NULL;
        if (st == AOS_HTTP_DONE && cur && day && after(cur, "weather_code")) {
            t->wx.code = atoi(after(cur, "weather_code"));
            t->wx.temp10 = num10(after(cur, "temperature_2m"));
            t->wx.wind = (num10(after(cur, "wind_speed_10m")) + 5) / 10;
            t->wx.hum = (num10(after(cur, "relative_humidity_2m")) + 5) / 10;
            t->wx.max10 = num10(after(day, "temperature_2m_max"));
            t->wx.min10 = num10(after(day, "temperature_2m_min"));
            t->wx.fetched = (int32_t)time(NULL);
            t->wx.valid = true;
            wx_save(t);
        }
        aos_hal_http_release(t->req);
        t->req = 0;
        return;
    }
    if (!wants_weather(t) || (int32_t)(up_ms() - t->wx_next_ms) < 0) {
        return;
    }
    int32_t lat, lon;
    if (!aos_hal_pref_get_i32("clima_lat", &lat) || !aos_hal_pref_get_i32("clima_lon", &lon)) {
        t->wx_next_ms = up_ms() + WX_RETRY;
        return;
    }
    if (lat != t->wx.lat || lon != t->wx.lon) {
        memset(&t->wx, 0, sizeof(t->wx));
        t->wx.lat = lat;
        t->wx.lon = lon;
        wx_load(t, lat, lon);
        aos_hal_pref_get_str("clima_city", t->city, sizeof(t->city));
    }
    if (t->wx.valid && (int32_t)time(NULL) - t->wx.fetched < WX_AGE) {
        t->wx_next_ms = up_ms() + 60000;
        return;
    }
    char la[16], lo[16], url[300];
    deg(la, sizeof(la), lat);
    deg(lo, sizeof(lo), lon);
    snprintf(url, sizeof(url),
             "https://api.open-meteo.com/v1/forecast?latitude=%s&longitude=%s"
             "&current=temperature_2m,relative_humidity_2m,weather_code,wind_speed_10m"
             "&daily=temperature_2m_max,temperature_2m_min&forecast_days=1&timezone=auto", la, lo);
    int id = aos_hal_http_get(url, WX_BYTES);
    if (id > 0) {
        t->req = id;
    }
    t->wx_next_ms = up_ms() + WX_RETRY;
}

/* -------------------------------------------------------------------------- */
/* Settings                                                                    */
/* -------------------------------------------------------------------------- */

static void cfg_path(char *out, size_t n)
{
    for (int i = 0; i < aos_watchface_count(); i++) {
        const aos_watchface_t *f = aos_watchface_at(i);
        const char *path = aos_watchface_path(i);
        if (f && path && strcmp(f->id, FACE_ID) == 0) {
            const char *slash = strrchr(path, '/');
            snprintf(out, n, "%.*s/" CFG_FILE, (int)(slash - path), path);
            return;
        }
    }
    snprintf(out, n, "%s/" CFG_FILE, aos_hal_path_data());
}

static void cmds_parse(term_t *t, const char *v)
{
    t->ncmd = 0;
    while (*v && t->ncmd < NCMD) {
        const char *e = v;
        while (*e && *e != ',') e++;
        for (int c = 0; c < NCMD; c++) {
            if ((size_t)(e - v) == strlen(CMD_NAME[c]) && strncmp(v, CMD_NAME[c], (size_t)(e - v)) == 0) {
                bool dup = false;
                for (int i = 0; i < t->ncmd; i++) dup |= t->cmd[i] == c;
                if (!dup) t->cmd[t->ncmd++] = (uint8_t)c;
            }
        }
        v = *e ? e + 1 : e;
    }
}

/* the prompt and the header, from the name */
static void prompt_build(term_t *t)
{
    char who[48];
    const char *n = t->nombre[0] ? t->nombre : aos_hal_device_name();
    if (!n || !*n) n = "user";
    if (strchr(n, '@')) {
        snprintf(who, sizeof(who), "%s", n);
    } else {
        snprintf(who, sizeof(who), "%s@amoledos", n);
    }
    snprintf(t->prompt, sizeof(t->prompt), B "%s" D ":~$ " T, who);
    /* the header is one row: shorten what does not fit */
    int room = COLS - 9;                /* ":~$ date" and a cell */
    if ((int)strlen(who) > room) {
        char *at = strchr(who, '@');
        if (at && at - who <= room) *at = '\0';
        else who[room] = '\0';
    }
    snprintf(t->head, sizeof(t->head), B "%s" D ":~$ " T "date", who);
}

/* Reads the file; true if what is drawn changed. */
static bool cfg_load(term_t *t)
{
    int color = 0;
    bool scan = true, glow = true, h12 = false;
    char nombre[32] = "";
    int old_color = t->color;
    bool old_scan = t->scan, old_glow = t->glow, old_h12 = t->h12;
    char old_head[sizeof(t->head)];
    memcpy(old_head, t->head, sizeof(old_head));
    cmds_parse(t, "battery,steps,date,uptime,weather,notif");
    char path[128];
    cfg_path(path, sizeof(path));
    FILE *f = fopen(path, "r");
    if (f) {
        char txt[384];
        size_t got = fread(txt, 1, sizeof(txt) - 1, f);
        fclose(f);
        txt[got] = '\0';
        char *line = txt;
        while (line && *line) {
            char *next = strchr(line, '\n');
            if (next) *next++ = '\0';
            size_t n = strlen(line);
            if (n && line[n - 1] == '\r') line[--n] = '\0';
            char *eq = strchr(line, '=');
            if (eq) {
                *eq = '\0';
                const char *v = eq + 1;
                if (strcmp(line, "color") == 0) {
                    for (int i = 0; i < NPALS; i++) {
                        if (strcmp(v, PALS[i].key) == 0) color = i;
                    }
                } else if (strcmp(line, "barrido") == 0) {
                    scan = atoi(v) != 0;
                } else if (strcmp(line, "brillo") == 0) {
                    glow = atoi(v) != 0;
                } else if (strcmp(line, "h12") == 0) {
                    h12 = atoi(v) != 0;
                } else if (strcmp(line, "comandos") == 0) {
                    cmds_parse(t, v);
                } else if (strcmp(line, "nombre") == 0) {
                    /* a hostname's letters, and '@', '.', '_' */
                    int k = 0;
                    for (; *v && k < (int)sizeof(nombre) - 1; v++) {
                        char c = *v;
                        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                            c == '-' || c == '_' || c == '.' || c == '@') {
                            nombre[k++] = c;
                        }
                    }
                    nombre[k] = '\0';
                }
            }
            line = next;
        }
    }
#ifdef AOS_SIM_BUILTIN
    const char *e = getenv("TERMINAL_COLOR");
    if (e) {
        for (int i = 0; i < NPALS; i++) {
            if (strcmp(e, PALS[i].key) == 0) color = i;
        }
    }
    if ((e = getenv("TERMINAL_CRT")) != NULL) {
        scan = strchr(e, 's') != NULL;
        glow = strchr(e, 'g') != NULL;
    }
    if ((e = getenv("TERMINAL_CMDS")) != NULL) {
        cmds_parse(t, e);
    }
#endif
    t->color = color;
    t->scan = scan;
    t->glow = glow;
    t->h12 = h12;
    snprintf(t->nombre, sizeof(t->nombre), "%s", nombre);
    prompt_build(t);
    if (t->next_cmd >= t->ncmd) {
        t->next_cmd = 0;
    }
    return old_color != t->color || old_scan != t->scan || old_glow != t->glow ||
           old_h12 != t->h12 || strcmp(old_head, t->head) != 0;
}

/* -------------------------------------------------------------------------- */
/* The top                                                                     */
/* -------------------------------------------------------------------------- */

static void top_update(term_t *t, const struct tm *tm)
{
    int h = tm->tm_hour;
    if (t->h12) {
        snprintf(t->ampm, sizeof(t->ampm), "%s", h < 12 ? "AM" : "PM");
        h %= 12;
        if (h == 0) h = 12;
        snprintf(t->hhmm, sizeof(t->hhmm), "%2d:%02d", h, tm->tm_min);
    } else {
        t->ampm[0] = '\0';
        snprintf(t->hhmm, sizeof(t->hhmm), "%02d:%02d", h, tm->tm_min);
    }
    char dm[24], tz[12];
    day_month(dm, sizeof(dm), tm);
    tz_name(tz, sizeof(tz), tm->tm_isdst > 0);
    snprintf(t->date_s, sizeof(t->date_s), T "%s %d" D "  %s", dm, tm->tm_year + 1900, tz);
    t->shown_min = tm->tm_hour * 60 + tm->tm_min;
    inv_top(t);
}

/* -------------------------------------------------------------------------- */
/* Drawing                                                                     */
/* -------------------------------------------------------------------------- */

static uint32_t mark_color(const term_t *t, int mark)
{
    const pal_t *p = &PALS[t->color];
    if (t->aod) {
        return mark == M_HI || mark == M_TXT ? p->aod_hi : p->aod_dim;
    }
    return mark == M_HI ? p->hi : mark == M_DIM ? p->dim : p->txt;
}

static void text(lv_layer_t *layer, const lv_font_t *font, const char *s, int len, int x, int y,
                 uint32_t col, lv_opa_t opa)
{
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.font = font;
    d.color = lv_color_hex(col);
    d.opa = opa;
    d.text = s;
    d.text_length = (uint32_t)len;
    d.text_local = 1;
    lv_area_t a = { x, y, x + 1000, y + lv_font_get_line_height(font) };
    lv_draw_label(layer, &d, &a);
}

/* text with the glow under it: two faint copies a pixel to each side */
static void text_fx(const term_t *t, lv_layer_t *layer, const lv_font_t *font, const char *s, int len,
                    int x, int y, uint32_t col, int spread)
{
    if (t->glow && !t->aod) {
        text(layer, font, s, len, x - spread, y, col, GLOW_OPA);
        text(layer, font, s, len, x + spread, y, col, GLOW_OPA);
        if (spread > 1) {
            text(layer, font, s, len, x, y - spread, col, GLOW_OPA / 2);
            text(layer, font, s, len, x, y + spread, col, GLOW_OPA / 2);
        }
    }
    text(layer, font, s, len, x, y, col, LV_OPA_COVER);
}

/* a row with its colour marks, cell by cell */
static void draw_row(const term_t *t, lv_layer_t *layer, const char *r, int y)
{
    int col = 0, mark = M_TXT;
    const char *p = r;
    while (*p) {
        if ((unsigned char)*p < 8) {
            mark = *p++;
            continue;
        }
        const char *s = p;
        int n = 0;
        while (*p && (unsigned char)*p >= 8) {
            if (((unsigned char)*p & 0xC0) != 0x80) n++;
            p++;
        }
        /* spaces alone draw nothing */
        const char *q = s;
        while (q < p && *q == ' ') q++;
        if (q < p) {
            text_fx(t, layer, &term_mono_20, s, (int)(p - s), MX + col * CW, y, mark_color(t, mark), 1);
        }
        col += n;
    }
}

static inline bool meets(const lv_area_t *clip, int y1, int y2)
{
    return clip->y1 <= y2 && clip->y2 >= y1;
}

static void draw_cb(lv_event_t *e)
{
    term_t *t = lv_event_get_user_data(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    if (!t || !layer) {
        return;
    }
    const lv_area_t clip = layer->_clip_area;
    const pal_t *p = &PALS[t->color];

    if (meets(&clip, HEAD_Y - 2, HEAD_Y + PITCH)) {
        draw_row(t, layer, t->head, HEAD_Y);
    }
    if (meets(&clip, TIME_Y - 4, TIME_Y + BIG_H + 4)) {
        const char *s = t->hhmm;
        int x = MX - 4;
        if (*s == ' ') {
            s++;
            x += t->big_adv;
        }
        text_fx(t, layer, &term_big_96, s, (int)strlen(s), x, TIME_Y, t->aod ? p->aod_hi : p->txt, 2);
        if (t->ampm[0]) {
            text_fx(t, layer, &term_mono_20, t->ampm, 2, MX - 4 + 5 * t->big_adv + 8, TIME_Y + BIG_H - 30,
                    t->aod ? p->aod_dim : p->txt, 1);
        }
    }
    if (meets(&clip, DATE_Y - 2, DATE_Y + PITCH)) {
        draw_row(t, layer, t->date_s, DATE_Y);
    }
    if (t->aod) {
        return;
    }
    if (meets(&clip, RULE_Y, RULE_Y + PITCH)) {
        static const char RULE[] = "\xE2\x94\x80";
        char line[COLS * 3 + 1];
        for (int i = 0; i < COLS; i++) memcpy(line + 3 * i, RULE, 3);
        line[COLS * 3] = '\0';
        text(layer, &term_mono_20, line, COLS * 3, MX, RULE_Y, p->dim, LV_OPA_COVER);
    }
    for (int r = 0; r < ROWS; r++) {
        int y = CON_Y + r * PITCH;
        if (meets(&clip, y - 2, y + PITCH) && t->row[r][0]) {
            draw_row(t, layer, t->row[r], y);
        }
    }
    /* the cursor: a block, steady while typing, blinking at rest */
    bool show = t->state == ST_TYPE || t->state == ST_ENTER || (t->state == ST_IDLE && t->cursor_on);
    if (show) {
        int c = t->col < COLS ? t->col : COLS - 1;
        lv_area_t a = { MX + c * CW, CON_Y + t->cur * PITCH + 2, MX + c * CW + CW - 2,
                        CON_Y + t->cur * PITCH + PITCH - 4 };
        lv_draw_fill_dsc_t f;
        lv_draw_fill_dsc_init(&f);
        f.color = lv_color_hex(p->txt);
        f.opa = LV_OPA_80;
        lv_draw_fill(layer, &f, &a);
    }
    /* the scan lines, over all of it */
    if (t->scan) {
        lv_draw_fill_dsc_t f;
        lv_draw_fill_dsc_init(&f);
        f.color = lv_color_black();
        f.opa = SCAN_OPA;
        int y = clip.y1 + (2 - clip.y1 % 3 + 3) % 3;
        for (; y <= clip.y2; y += 3) {
            lv_area_t a = { clip.x1, y, clip.x2, y };
            lv_draw_fill(layer, &f, &a);
        }
    }
}

static void cursor_cell_inv(term_t *t)
{
    int c = t->col < COLS ? t->col : COLS - 1;
    int y = CON_Y + t->cur * PITCH;
    inv(t, MX + c * CW - 2, y, MX + c * CW + CW + 1, y + PITCH);
}

/* -------------------------------------------------------------------------- */
/* The animation                                                               */
/* -------------------------------------------------------------------------- */

static void step(term_t *t)
{
    uint32_t now = up_ms();
    if (t->state == ST_IDLE && now - t->blink_ms >= BLINK_MS) {
        t->blink_ms = now;
        t->cursor_on = !t->cursor_on;
        cursor_cell_inv(t);
    }
    if ((int32_t)(now - t->next_ms) < 0) {
        return;
    }
    switch (t->state) {
    case ST_IDLE:
        if (t->ncmd == 0) {
            t->next_ms = now + 5000;
            return;
        }
        t->typing = CMD_NAME[t->cmd[t->next_cmd]];
        t->typed = 0;
        t->state = ST_TYPE;
        t->next_ms = now + rnd(t, 120, 260);
        cursor_cell_inv(t);
        break;
    case ST_TYPE: {
        char c[2] = { t->typing[t->typed++], 0 };
        cursor_cell_inv(t);
        con_put(t, c);
        if (!t->typing[t->typed]) {
            t->state = ST_ENTER;
            t->next_ms = now + rnd(t, 260, 420);
        } else {
            /* a person typing: uneven, now and then a pause */
            t->next_ms = now + rnd(t, 55, 150) + (rnd(t, 0, 9) == 0 ? rnd(t, 120, 300) : 0);
        }
        break;
    }
    case ST_ENTER:
        run(t, t->cmd[t->next_cmd]);
        t->next_cmd = (t->next_cmd + 1) % (t->ncmd ? t->ncmd : 1);
        t->state = ST_OUT;
        t->next_ms = now + 60;
        break;
    case ST_OUT:
        if (t->out_i < t->nout) {
            con_line(t, t->out[t->out_i++]);
            t->next_ms = now + 45;
        } else {
            con_prompt(t);
            t->state = ST_IDLE;
            t->cursor_on = true;
            t->blink_ms = now;
            t->next_ms = now + rnd(t, 4500, 7500);
        }
        break;
    }
}

/* -------------------------------------------------------------------------- */
/* The contract                                                                */
/* -------------------------------------------------------------------------- */

static void *create(lv_obj_t *root)
{
    term_t *t = lv_malloc_zeroed(sizeof(term_t));
    if (!t) {
        return NULL;
    }
    t->seed = (uint32_t)aos_hal_uptime_ms() * 2654435761u + 1;
    t->color = -1;
    cfg_load(t);
    t->cfg_ms = up_ms();
    t->big_adv = lv_font_get_glyph_width(&term_big_96, '0', 0);
    t->shown_min = -1;

    /* the weather kept from before, at once */
    int32_t lat, lon;
    if (aos_hal_pref_get_i32("clima_lat", &lat) && aos_hal_pref_get_i32("clima_lon", &lon)) {
        t->wx.lat = lat;
        t->wx.lon = lon;
        wx_load(t, lat, lon);
        aos_hal_pref_get_str("clima_city", t->city, sizeof(t->city));
    }
#ifdef AOS_SIM_BUILTIN
    /* TERMINAL_WX="code,temp10,max10,min10,wind,hum": a forecast to look at */
    const char *e = getenv("TERMINAL_WX");
    if (e && sscanf(e, "%d,%d,%d,%d,%d,%d", &t->wx.code, &t->wx.temp10, &t->wx.max10, &t->wx.min10,
                    &t->wx.wind, &t->wx.hum) == 6) {
        t->wx.valid = true;
        t->wx.fetched = (int32_t)time(NULL);
    }
#endif

    t->obj = lv_obj_create(root);
    lv_obj_remove_style_all(t->obj);
    lv_obj_set_size(t->obj, W, H);
    lv_obj_set_pos(t->obj, 0, 0);
    lv_obj_remove_flag(t->obj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(t->obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(t->obj, draw_cb, LV_EVENT_DRAW_MAIN, t);

    struct tm tm;
    aos_hal_time_now(&tm);
    top_update(t, &tm);

    /* the console is never empty: the last command of the round, done */
    t->mark = M_TXT;
    t->row[0][0] = '\0';
    con_put(t, t->prompt);
    if (t->ncmd > 0) {
        int last = t->cmd[t->ncmd - 1];
        run_now(t, last);
    }
    t->state = ST_IDLE;
    t->cursor_on = true;
    t->blink_ms = up_ms();
    t->next_ms = up_ms() + 1500;
    return t;
}

static void refresh(void *ctx, const struct tm *now)
{
    term_t *t = ctx;
    if (!t) {
        return;
    }
    if (!t->aod) {
        uint32_t ms = up_ms();
        if (ms - t->cfg_ms >= CFG_EVERY) {
            t->cfg_ms = ms;
            if (cfg_load(t)) {
                lv_obj_invalidate(t->obj);
            }
        }
        wx_poll(t);
    }
    if (now->tm_hour * 60 + now->tm_min != t->shown_min) {
        top_update(t, now);
    }
}

static void frame(void *ctx, uint32_t dt_ms)
{
    (void)dt_ms;
    term_t *t = ctx;
    if (!t || t->aod) {
        return;
    }
    step(t);
}

static void set_aod(void *ctx, bool aod)
{
    term_t *t = ctx;
    if (!t || t->aod == aod) {
        return;
    }
    t->aod = aod;
    if (!aod) {
        cfg_load(t);
        t->cfg_ms = up_ms();
        struct tm tm;
        aos_hal_time_now(&tm);
        top_update(t, &tm);
        /* lit again: the next command comes soon */
        if (t->state == ST_IDLE) {
            t->next_ms = up_ms() + 1200;
            t->cursor_on = true;
            t->blink_ms = up_ms();
        }
    }
    lv_obj_invalidate(t->obj);
}

static void destroy(void *ctx)
{
    term_t *t = ctx;
    if (!t) {
        return;
    }
    if (t->req) {
        aos_hal_http_release(t->req);   /* the slots are the whole system's */
    }
    /* the object goes with the root */
    lv_free(t);
}

static bool terminal_get(aos_watchface_t *face)
{
    face->id       = FACE_ID;
    face->name     = N_("Terminal");
    face->create   = create;
    face->refresh  = refresh;
    face->set_aod  = set_aod;
    face->destroy  = destroy;
    face->frame    = frame;
    face->frame_ms = FRAME_MS;
    return true;
}

AOS_FACE_ENTRY(terminal_get);
