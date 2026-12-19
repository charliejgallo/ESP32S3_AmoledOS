/*
 * AmoledOS - Jardin de pasos: a plant that grows with the day's steps.
 *
 * At midnight the pot holds a seed. The first steps of the morning make it
 * sprout, and every step after that adds height and leaves; at the goal it
 * flowers, and past half again the goal a second flower opens. Sitting still
 * for long (an hour by default, in the day's hours) makes it wilt a little:
 * the leaves droop and the green goes dull; walking brings it back within a
 * few minutes. At night it sleeps: the flower closes, the leaves fold, the
 * Moon comes out. At the day's end the plant goes to the shelf under it, a
 * row of small pots with the last six days, each grown as far as that day's
 * steps took it. Three plants: a sunflower, a bonsai that blossoms, a cactus
 * that flowers; the flower, leaf and pot colours are the page's.
 *
 * The steps are the system's (aos_hal_steps_get): today's count, cut at
 * midnight, and the seven days before. The goal is the system's (Activity's)
 * unless the page gives the face one of its own; the face never changes the
 * system's goal.
 *
 * The record: its own preferences in the NVS, nine numbers. "jd_day" is the
 * day the face is keeping (days since 1970), "jd_st" the steps it last saw
 * that day, "jd_mv" the minute of the last step it saw, "jd_wp" how wilted
 * the plant got; "jd_l0".."jd_l5" are the six days of the shelf (0 =
 * yesterday), each packed in one int32: the steps, the plant, the wilt and
 * the goal of that day. When the day changes the face waits for the system's
 * count to roll too, then shelves the day it kept (its final count from the
 * system's history) and any days between in which it was not on the screen.
 * Written every five minutes when something changed, at the roll, and when
 * the face goes.
 *
 * Drawing: at the screen's resolution into the canvas' own 368x448 buffer
 * in PSRAM, as Ojos does, in three bands: the time at the top, the plant and
 * its pot, the shelf. A band is drawn again only when what is in it changed
 * (the plant: its growth, wilt, night, or the sway), and only its rows are
 * shown: straight to the panel when nothing is over the face, through LVGL
 * otherwise. The sway of the leaves is four frames a second and can be
 * turned off on the page; without it a still plant draws nothing.
 *
 * Dimmed: the time in grey and the plant as a dim grey silhouette, no shelf.
 *
 * Settings: face_jardin.cfg beside the face, key=value lines written by its
 * page (planta, flor, hojas, maceta, meta, quieto, noche, dia, vaiven). Read
 * when the face is made, when the screen lights and every 10 s while lit.
 */
#include "aos_watchface.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_hal.h"
#include "aos_ui.h"
#include "../../common/face_common.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FACE_ID     "face.jardin"
#define CFG_FILE    "face_jardin.cfg"
#define STEP_MS     250             /* the sway: four frames a second */
#define W           FC_W
#define H           FC_H

#define TIME_Y      60
#define DATE_Y      120
#define TEXT_Y1     136             /* rows 0..TEXT_Y1: the time and the date */
#define BOX_X0      20              /* the plant's band */
#define BOX_X1      348
#define BOX_Y0      TEXT_Y1
#define BOX_Y1      344
#define SHELF_Y0    BOX_Y1          /* the shelf's band: to the bottom */
#define BASE_X      184.0f          /* the soil at the pot's mouth */
#define BASE_Y      292.0f
#define SLOTS       6
#define SLOT_W      58
#define PLANK_Y     402
#define MINI        0.27f
#define LABEL_Y     424

#define SAVE_MS     (5u * 60u * 1000u)
#define WORLD_MS    2000u
#define CFG_MS      10000u
#define ROLL_WAIT   60000u          /* at most, for the system's count to roll */
#define TOAST_MS    4000u

enum { GIRASOL = 0, BONSAI, CACTUS, PLANTS };
static const char *const PLANT_KEY[PLANTS] = { "girasol", "bonsai", "cactus" };
/* the colours of each plant when the page gives none: flower, leaves, pot
 * (the same as DEF in the page) */
static const uint32_t DEF_COL[PLANTS][3] = {
    { 0xFFC21A, 0x4FA34A, 0xC4673F },
    { 0xFF9EC8, 0x3F9A4E, 0x3E6487 },
    { 0xFF4F9A, 0x5DAA6A, 0xD9A066 },
};

typedef struct {
    int      plant;
    uint32_t col[3];
    bool     col_set[3];
    uint32_t goal;              /* 0 = the system's */
    int      still_min;         /* 0 = never wilts */
    int      night_from, night_to;
    bool     sway;
} cfg_t;

/* What decides how a plant looks; one for the big one, one per shelf pot. */
typedef struct {
    int      plant;
    float    p;                 /* steps / goal, 0.. */
    float    wilt;              /* 0..1 */
    float    night;             /* 0..1 */
    float    sway;              /* -1..1 */
    bool     seed;              /* no steps yet: a seed in the soil */
    uint16_t flower, leaf, leaf_dk, stem, pot, trunk;
} look_t;

typedef struct {
    float ox, oy, s;            /* plant units to the screen */
    int   x0, y0, x1, y1;       /* clip, [x0, x1) x [y0, y1) */
} pen_t;

typedef struct {
    lv_obj_t   *root;
    lv_obj_t   *canvas;
    uint16_t   *big;            /* the canvas, 368x448, always current */
    uint16_t   *strip[2];
    uint8_t     flip;
    bool        no_blit;
    int         dirty0, dirty1;

    cfg_t       cfg;
    char        cfg_sig[512];
    uint32_t    cfg_ms, world_ms;
    bool        aod;

    /* the day being kept */
    int32_t     day;            /* days since 1970, 0 = not yet */
    uint32_t    seen;           /* the steps last seen that day */
    int         last_move;      /* minute of the day of the last step seen, -1 none */
    int         wpeak;          /* 0..7 */
    int32_t     log[SLOTS];     /* [0] = yesterday */
    uint32_t    roll_since;     /* noticed a new day at this uptime, 0 = no */
    bool        dirty_save;
    uint32_t    saved_ms;

    /* now */
    uint32_t    steps, goal;
    float       wilt;           /* shown, eased */
    float       sway_v;         /* the sway drawn, -1..1, set by frame() */
    bool        night;
    int         now_min;
    int         wday;

    /* drawn */
    int32_t     key[6];
    bool        shelf_ok;
    fc_mask_t   mask[3];        /* the time, the date (or a toast), the pot's count */
    fc_mask_t   lbl[SLOTS];
    char        last_hhmm[8], last_date[48], last_count[12];
    char        toast[48];
    uint32_t    toast_until;
    float       leaf_hw[65];    /* a leaf's half width along it, 0..1 */

#ifdef AOS_SIM_BUILTIN
    int         demo_hour, demo_min;    /* JARDIN_HORA=HH:MM */
    long        demo_steps, demo_rate;  /* JARDIN_PASOS=a or a+b (b a second) */
    uint32_t    demo_t0;
    int32_t     demo_shift;             /* JARDIN_DIAS=n: today is n days later */
    bool        bench;
    uint32_t    b_t0, b_draws, b_us;
#endif
} jd_t;

/* -------------------------------------------------------------------------- */
/* Small things                                                               */
/* -------------------------------------------------------------------------- */

/* fminf and fmaxf are not lent to the modules */
static inline float minf(float a, float b) { return a < b ? a : b; }
static inline float maxf(float a, float b) { return a > b ? a : b; }

static inline float clampf(float v, float a, float b)
{
    return v < a ? a : v > b ? b : v;
}

static inline uint16_t mixc(uint16_t a, uint16_t b, float t)
{
    return fc_mix(a, b, (uint32_t)(clampf(t, 0, 1) * 255.0f));
}

static inline int32_t qround(float v)
{
    return v >= 0 ? (int32_t)(v + 0.5f) : -(int32_t)(0.5f - v);
}

static uint32_t hash32(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

/* Days since 1970-01-01 (Howard Hinnant's days_from_civil). */
static int32_t day_number(const struct tm *t)
{
    int y = t->tm_year + 1900, m = t->tm_mon + 1, d = t->tm_mday;
    y -= m <= 2;
    int era = (y >= 0 ? y : y - 399) / 400;
    int yoe = y - era * 400;
    int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

#ifdef AOS_SIM_BUILTIN
#include <sys/time.h>
static uint32_t us_now(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (uint32_t)(tv.tv_sec * 1000000u + tv.tv_usec);
}
#endif

/* -------------------------------------------------------------------------- */
/* Settings                                                                   */
/* -------------------------------------------------------------------------- */

static void cfg_path(char *out, size_t n)
{
    for (int i = 0; i < aos_watchface_count(); i++) {
        const aos_watchface_t *f = aos_watchface_at(i);
        const char *path = aos_watchface_path(i);
        if (f && path && strcmp(f->id, FACE_ID) == 0) {
            const char *slash = strrchr(path, '/');
            if (slash) {
                snprintf(out, n, "%.*s/" CFG_FILE, (int)(slash - path), path);
                return;
            }
        }
    }
    snprintf(out, n, "%s/" CFG_FILE, aos_hal_path_data());
}

static void cfg_defaults(cfg_t *c)
{
    memset(c, 0, sizeof(*c));
    c->plant = GIRASOL;
    c->goal = 0;
    c->still_min = 60;
    c->night_from = 22;
    c->night_to = 7;
    c->sway = true;
}

static bool parse_hex(const char *v, uint32_t *out)
{
    if (*v == '#') {
        v++;
    }
    char *end;
    unsigned long x = strtoul(v, &end, 16);
    if (end - v != 6) {
        return false;
    }
    *out = (uint32_t)x;
    return true;
}

/* Returns whether the file differs from the one read last time. */
static bool cfg_load(jd_t *j)
{
    char path[128], txt[512];
    cfg_path(path, sizeof(path));
    txt[0] = '\0';
    FILE *f = fopen(path, "r");
    if (f) {
        size_t got = fread(txt, 1, sizeof(txt) - 1, f);
        fclose(f);
        txt[got] = '\0';
    }
    if (j->cfg_sig[0] && strcmp(txt[0] ? txt : "-", j->cfg_sig) == 0) {
        return false;
    }
    snprintf(j->cfg_sig, sizeof(j->cfg_sig), "%s", txt[0] ? txt : "-");

    cfg_t *c = &j->cfg;
    cfg_defaults(c);
    char *line = txt;
    while (line && *line) {
        char *next = strchr(line, '\n');
        if (next) {
            *next++ = '\0';
        }
        size_t n = strlen(line);
        if (n && line[n - 1] == '\r') {
            line[--n] = '\0';
        }
        char *eq = strchr(line, '=');
        if (eq) {
            *eq = '\0';
            const char *k = line, *v = eq + 1;
            if (strcmp(k, "planta") == 0) {
                for (int i = 0; i < PLANTS; i++) {
                    if (strcmp(v, PLANT_KEY[i]) == 0) {
                        c->plant = i;
                    }
                }
            } else if (strcmp(k, "flor") == 0) {
                c->col_set[0] = parse_hex(v, &c->col[0]);
            } else if (strcmp(k, "hojas") == 0) {
                c->col_set[1] = parse_hex(v, &c->col[1]);
            } else if (strcmp(k, "maceta") == 0) {
                c->col_set[2] = parse_hex(v, &c->col[2]);
            } else if (strcmp(k, "meta") == 0) {
                int g = atoi(v);
                c->goal = g <= 0 ? 0 : (uint32_t)LV_CLAMP(1000, g, 50000);
            } else if (strcmp(k, "quieto") == 0) {
                c->still_min = LV_CLAMP(0, atoi(v), 600);
            } else if (strcmp(k, "noche") == 0) {
                c->night_from = LV_CLAMP(0, atoi(v), 23);
            } else if (strcmp(k, "dia") == 0) {
                c->night_to = LV_CLAMP(0, atoi(v), 23);
            } else if (strcmp(k, "vaiven") == 0) {
                c->sway = atoi(v) != 0;
            }
        }
        line = next;
    }
    for (int i = 0; i < 3; i++) {
        if (!c->col_set[i]) {
            c->col[i] = DEF_COL[c->plant][i];
        }
    }
#ifdef AOS_SIM_BUILTIN
    /* JARDIN_PLANTA=cactus: a plant without writing the file */
    const char *t = getenv("JARDIN_PLANTA");
    for (int i = 0; t && i < PLANTS; i++) {
        if (strcmp(t, PLANT_KEY[i]) == 0) {
            c->plant = i;
            for (int k = 0; k < 3; k++) {
                if (!c->col_set[k]) {
                    c->col[k] = DEF_COL[i][k];
                }
            }
        }
    }
    if (getenv("JARDIN_QUIETO_MIN")) {
        c->still_min = atoi(getenv("JARDIN_QUIETO_MIN"));
    }
#endif
    return true;
}

/* -------------------------------------------------------------------------- */
/* The record                                                                 */
/* -------------------------------------------------------------------------- */

/* A shelf day in one int32: bits 0-16 the steps, 17-18 the plant, 19-21 the
 * wilt (0..7), 22-29 the goal in 250s, 30 set when the day is there. */
#define REC_VALID   (1 << 30)

static int32_t rec_pack(uint32_t steps, int plant, int wilt, uint32_t goal)
{
    if (steps > 131071) {
        steps = 131071;
    }
    uint32_t g = (goal + 125) / 250;
    g = g < 4 ? 4 : g > 200 ? 200 : g;
    return (int32_t)(REC_VALID | steps | ((uint32_t)plant & 3) << 17 |
                     ((uint32_t)wilt & 7) << 19 | g << 22);
}

static bool rec_valid(int32_t r)       { return (r & REC_VALID) != 0; }
static uint32_t rec_steps(int32_t r)   { return (uint32_t)r & 0x1FFFF; }
static int rec_plant(int32_t r)        { int p = (r >> 17) & 3; return p < PLANTS ? p : 0; }
static int rec_wilt(int32_t r)         { return (r >> 19) & 7; }
static uint32_t rec_goal(int32_t r)    { return (uint32_t)((r >> 22) & 0xFF) * 250; }

static void rec_load(jd_t *j)
{
    int32_t v;
    j->day = aos_hal_pref_get_i32("jd_day", &v) ? v : 0;
    j->seen = aos_hal_pref_get_i32("jd_st", &v) && v >= 0 ? (uint32_t)v : 0;
    j->last_move = aos_hal_pref_get_i32("jd_mv", &v) ? (int)v : -1;
    j->wpeak = aos_hal_pref_get_i32("jd_wp", &v) ? LV_CLAMP(0, (int)v, 7) : 0;
    for (int i = 0; i < SLOTS; i++) {
        char key[8];
        snprintf(key, sizeof(key), "jd_l%d", i);
        j->log[i] = aos_hal_pref_get_i32(key, &v) ? v : 0;
    }
}

static void rec_save_day(jd_t *j)
{
    aos_hal_pref_set_i32("jd_day", j->day);
    aos_hal_pref_set_i32("jd_st", (int32_t)j->seen);
    aos_hal_pref_set_i32("jd_mv", j->last_move);
    aos_hal_pref_set_i32("jd_wp", j->wpeak);
    j->dirty_save = false;
    j->saved_ms = (uint32_t)aos_hal_uptime_ms();
}

static void rec_save_log(jd_t *j)
{
    for (int i = 0; i < SLOTS; i++) {
        char key[8];
        snprintf(key, sizeof(key), "jd_l%d", i);
        aos_hal_pref_set_i32(key, j->log[i]);
    }
}

static void rec_push(jd_t *j, int32_t r)
{
    memmove(&j->log[1], &j->log[0], (SLOTS - 1) * sizeof(j->log[0]));
    j->log[0] = r;
}

/* -------------------------------------------------------------------------- */
/* Now: the time, the steps                                                   */
/* -------------------------------------------------------------------------- */

static void now_tm(jd_t *j, struct tm *t)
{
    aos_hal_time_now(t);
#ifdef AOS_SIM_BUILTIN
    if (j->demo_hour >= 0) {
        t->tm_hour = j->demo_hour;
        t->tm_min = j->demo_min;
    }
#else
    (void)j;
#endif
}

static int32_t today_of(jd_t *j, const struct tm *t)
{
    int32_t d = day_number(t);
#ifdef AOS_SIM_BUILTIN
    d += j->demo_shift;
#else
    (void)j;
#endif
    return d;
}

static void steps_read(jd_t *j, aos_steps_info_t *si)
{
    memset(si, 0, sizeof(*si));
    aos_hal_steps_get(si);
#ifdef AOS_SIM_BUILTIN
    if (j->demo_steps >= 0) {
        uint32_t secs = ((uint32_t)aos_hal_uptime_ms() - j->demo_t0) / 1000;
        si->today = (uint32_t)(j->demo_steps + j->demo_rate * (long)secs);
    }
#endif
    j->steps = si->today;
    j->goal = j->cfg.goal ? j->cfg.goal : (si->goal ? si->goal : 8000);
}

static bool is_night(const cfg_t *c, int min)
{
    int from = c->night_from * 60, to = c->night_to * 60;
    if (from == to) {
        return false;
    }
    return from > to ? (min >= from || min < to) : (min >= from && min < to);
}

/* The day changed: shelve the day kept (and any missed), once the system's
 * count has rolled too, so its history holds the day's last steps. */
static bool roll_check(jd_t *j, const aos_steps_info_t *si, int32_t today)
{
    if (j->day == 0) {
        j->day = today;                 /* the first day: kept from now on */
        j->seen = si->today;
        rec_save_day(j);
        return false;
    }
    if (today == j->day) {
        j->roll_since = 0;
        return false;
    }
    if (today < j->day) {
        j->day = today;                 /* the clock went back: keep the day */
        j->dirty_save = true;
        return false;
    }
    uint32_t up = (uint32_t)aos_hal_uptime_ms();
    if (!j->roll_since) {
        j->roll_since = up | 1;
    }
    bool rolled = si->today < j->seen || up - j->roll_since >= ROLL_WAIT;
#ifdef AOS_SIM_BUILTIN
    rolled = rolled || j->demo_shift != 0;
#endif
    if (!rolled) {
        return false;
    }
    int gap = (int)(today - j->day);
    for (int k = LV_MIN(gap, SLOTS); k >= 1; k--) {
        /* the day k days ago: history[k - 1] */
        uint32_t st = k - 1 < AOS_STEPS_DAYS ? si->history[k - 1] : 0;
        int wilt = 0;
        if (k == gap) {
            st = LV_MAX(st, j->seen);   /* the day the face kept */
            wilt = j->wpeak;
        }
        rec_push(j, rec_pack(st, j->cfg.plant, wilt, j->goal));
    }
    j->day = today;
    j->seen = si->today;
    /* steps already walked today were walked while the face was away:
     * count them as recent */
    j->last_move = si->today > 0 ? j->now_min : -1;
    j->wpeak = 0;
    j->wilt = 0;
    j->roll_since = 0;
    rec_save_log(j);
    rec_save_day(j);
    return true;
}

/* -------------------------------------------------------------------------- */
/* Showing rows (as Ojos)                                                     */
/* -------------------------------------------------------------------------- */

static void mark(jd_t *j, int y0, int y1)
{
    if (y0 < j->dirty0) j->dirty0 = y0;
    if (y1 > j->dirty1) j->dirty1 = y1;
}

static void show_rows(jd_t *j, int y0, int y1)
{
    y0 = LV_MAX(0, y0);
    y1 = LV_MIN(H, y1);
    if (y0 >= y1) {
        return;
    }
    if (!j->no_blit && aos_watchface_can_blit()) {
        int y = y0;
        for (; y < y1; y += FC_STRIP) {
            int rows = LV_MIN(FC_STRIP, y1 - y);
            uint16_t *buf = j->strip[j->flip ^= 1];
            const uint16_t *src = j->big + y * W;
            for (int i = 0; i < rows * W; i++) {
                buf[i] = fc_swap(src[i]);
            }
            if (!aos_hal_display_blit(0, y, W, rows, buf)) {
                break;
            }
        }
        if (y >= y1) {
            return;
        }
        y0 = y;
    }
    lv_area_t area = { 0, y0, W - 1, y1 - 1 };
    lv_obj_invalidate_area(j->canvas, &area);
}

static void flush(jd_t *j)
{
    if (j->dirty1 > j->dirty0) {
        show_rows(j, j->dirty0, j->dirty1);
    }
    j->dirty0 = H;
    j->dirty1 = 0;
}

static void clear_box(jd_t *j, int x0, int y0, int x1, int y1)
{
    for (int y = y0; y < y1; y++) {
        memset(j->big + y * W + x0, 0, (size_t)(x1 - x0) * sizeof(uint16_t));
    }
}

static void blend_mask(jd_t *j, const fc_mask_t *m, int cy0, int cy1)
{
    if (!m->a) {
        return;
    }
    int y0 = LV_MAX(cy0, m->y), y1 = LV_MIN(cy1, m->y + m->h);
    int x0 = LV_MAX(0, m->x), x1 = LV_MIN(W, m->x + m->w);
    for (int y = y0; y < y1; y++) {
        uint16_t *row = j->big + y * W;
        const uint8_t *al = m->a + (y - m->y) * m->w + (x0 - m->x);
        for (int x = x0; x < x1; x++, al++) {
            if (*al) {
                row[x] = fc_mix(row[x], m->color, *al);
            }
        }
    }
}

/* -------------------------------------------------------------------------- */
/* Shapes, soft-edged, in plant units through a pen                           */
/* -------------------------------------------------------------------------- */

static inline void put(jd_t *j, int x, int y, uint16_t c, float cov)
{
    if (cov <= 0.004f) {
        return;
    }
    uint16_t *p = j->big + y * W + x;
    *p = cov >= 0.996f ? c : fc_mix(*p, c, (uint32_t)(cov * 255.0f));
}

static void sh_ellipse(jd_t *j, const pen_t *pn, float cx, float cy, float rx, float ry,
                       float ang, uint16_t c, float alpha)
{
    float X = pn->ox + pn->s * cx, Y = pn->oy + pn->s * cy;
    float RX = rx * pn->s, RY = ry * pn->s;
    if (RX < 0.25f || RY < 0.25f || alpha <= 0) {
        return;
    }
    float R = (RX > RY ? RX : RY) + 1.0f;
    int x0 = LV_MAX(pn->x0, (int)floorf(X - R)), x1 = LV_MIN(pn->x1, (int)ceilf(X + R) + 1);
    int y0 = LV_MAX(pn->y0, (int)floorf(Y - R)), y1 = LV_MIN(pn->y1, (int)ceilf(Y + R) + 1);
    float ca = cosf(ang), sa = sinf(ang), irx = 1.0f / RX, iry = 1.0f / RY;
    float mr = RX < RY ? RX : RY;
    float lim = (1.0f + 1.0f / mr);
    lim *= lim;
    for (int y = y0; y < y1; y++) {
        float dy = y + 0.5f - Y;
        for (int x = x0; x < x1; x++) {
            float dx = x + 0.5f - X;
            float u = (dx * ca + dy * sa) * irx, v = (-dx * sa + dy * ca) * iry;
            float d2 = u * u + v * v;
            if (d2 >= lim) {
                continue;
            }
            float cov = (1.0f - sqrtf(d2)) * mr + 0.5f;
            put(j, x, y, c, clampf(cov, 0, 1) * alpha);
        }
    }
}

static void sh_circle(jd_t *j, const pen_t *pn, float cx, float cy, float r, uint16_t c, float alpha)
{
    sh_ellipse(j, pn, cx, cy, r, r, 0, c, alpha);
}

/* A stroke from (ax, ay) to (bx, by), radius ra to rb, round ends. */
static void sh_stroke(jd_t *j, const pen_t *pn, float ax, float ay, float ra,
                      float bx, float by, float rb, uint16_t c, float alpha)
{
    float AX = pn->ox + pn->s * ax, AY = pn->oy + pn->s * ay;
    float BX = pn->ox + pn->s * bx, BY = pn->oy + pn->s * by;
    float RA = ra * pn->s, RB = rb * pn->s;
    if (RA < 0.2f) RA = 0.2f;
    if (RB < 0.2f) RB = 0.2f;
    float R = (RA > RB ? RA : RB) + 1.0f;
    int x0 = LV_MAX(pn->x0, (int)floorf(minf(AX, BX) - R));
    int x1 = LV_MIN(pn->x1, (int)ceilf(maxf(AX, BX) + R) + 1);
    int y0 = LV_MAX(pn->y0, (int)floorf(minf(AY, BY) - R));
    int y1 = LV_MIN(pn->y1, (int)ceilf(maxf(AY, BY) + R) + 1);
    float vx = BX - AX, vy = BY - AY, l2 = vx * vx + vy * vy;
    float il2 = l2 > 1e-6f ? 1.0f / l2 : 0;
    for (int y = y0; y < y1; y++) {
        float py = y + 0.5f - AY;
        for (int x = x0; x < x1; x++) {
            float px = x + 0.5f - AX;
            float t = clampf((px * vx + py * vy) * il2, 0, 1);
            float ex = px - t * vx, ey = py - t * vy;
            float r = RA + (RB - RA) * t;
            float d2 = ex * ex + ey * ey;
            if (d2 >= (r + 0.5f) * (r + 0.5f)) {
                continue;
            }
            float cov = r - sqrtf(d2) + 0.5f;
            if (r < 0.5f) {
                cov *= r * 2.0f;        /* a hairline: fainter, not wider */
            }
            put(j, x, y, c, clampf(cov, 0, 1) * alpha);
        }
    }
}

/* A leaf (or a petal) from its base along 'ang', 'len' long and 'wid' wide,
 * lit on one side, with a darker midrib when 'vein'. */
static void sh_leaf(jd_t *j, const pen_t *pn, float bx, float by, float ang, float len,
                    float wid, uint16_t c, bool vein, float alpha)
{
    float X = pn->ox + pn->s * bx, Y = pn->oy + pn->s * by;
    float L = len * pn->s, HW = wid * 0.5f * pn->s;
    if (L < 0.6f || HW < 0.2f || alpha <= 0) {
        return;
    }
    float ca = cosf(ang), sa = sinf(ang);
    float TX = X + ca * L, TY = Y + sa * L;
    float R = HW + 1.0f;
    int x0 = LV_MAX(pn->x0, (int)floorf(minf(X, TX) - R));
    int x1 = LV_MIN(pn->x1, (int)ceilf(maxf(X, TX) + R) + 1);
    int y0 = LV_MAX(pn->y0, (int)floorf(minf(Y, TY) - R));
    int y1 = LV_MIN(pn->y1, (int)ceilf(maxf(Y, TY) + R) + 1);
    uint16_t light = mixc(c, 0xFFFF, 0.16f), dark = mixc(c, 0x0000, 0.22f);
    uint16_t rib = mixc(c, 0x0000, 0.38f);
    float iL = 1.0f / L, vw = pn->s > 0.6f ? 0.7f : 0;
    for (int y = y0; y < y1; y++) {
        float dy = y + 0.5f - Y;
        for (int x = x0; x < x1; x++) {
            float dx = x + 0.5f - X;
            float u = dx * ca + dy * sa;
            if (u < -0.5f || u > L + 0.5f) {
                continue;
            }
            float v = -dx * sa + dy * ca;
            float uu = clampf(u * iL, 0, 1);
            float hw = HW * j->leaf_hw[(int)(uu * 64.0f)];
            float av = v < 0 ? -v : v;
            float cov = hw - av + 0.5f;
            if (cov <= 0) {
                continue;
            }
            uint16_t col = v < 0 ? mixc(c, light, av / (hw + 0.01f)) : mixc(c, dark, av / (hw + 0.01f));
            if (vein && av < vw && uu < 0.9f) {
                col = mixc(col, rib, 0.7f);
            }
            put(j, x, y, col, clampf(cov, 0, 1) * alpha);
        }
    }
}

/* -------------------------------------------------------------------------- */
/* Colours                                                                    */
/* -------------------------------------------------------------------------- */

/* Wilting dulls toward olive; night cools and darkens. */
static uint16_t tint(const look_t *lk, uint16_t c, float wilt_k)
{
    if (lk->wilt > 0 && wilt_k > 0) {
        c = mixc(c, fc_hex(0x9C8A3C), lk->wilt * wilt_k);
    }
    if (lk->night > 0) {
        c = mixc(c, fc_hex(0x22304E), 0.35f * lk->night);
        c = fc_scale(c, (uint32_t)(255 - 70 * lk->night));
    }
    return c;
}

static void look_make(look_t *lk, const cfg_t *c, int plant, float p, float wilt, float night,
                      float sway)
{
    memset(lk, 0, sizeof(*lk));
    lk->plant = plant;
    lk->p = p;
    lk->wilt = wilt;
    lk->night = night;
    lk->sway = sway;
    uint32_t fl = c->plant == plant ? c->col[0] : DEF_COL[plant][0];
    uint32_t lf = c->plant == plant ? c->col[1] : DEF_COL[plant][1];
    uint32_t pt = c->plant == plant ? c->col[2] : DEF_COL[plant][2];
    lk->flower = tint(lk, fc_hex(fl), 0.35f);
    lk->leaf = tint(lk, fc_hex(lf), 0.7f);
    lk->leaf_dk = mixc(lk->leaf, 0, 0.3f);
    lk->stem = tint(lk, mixc(fc_hex(lf), fc_hex(0x6B7A2A), 0.35f), 0.6f);
    lk->trunk = tint(lk, fc_hex(0x76523A), 0.2f);
    lk->pot = fc_hex(pt);
    if (night > 0) {
        lk->pot = mixc(lk->pot, fc_hex(0x22304E), 0.3f * night);
        lk->pot = fc_scale(lk->pot, (uint32_t)(255 - 60 * night));
    }
}

/* -------------------------------------------------------------------------- */
/* The pot                                                                    */
/* -------------------------------------------------------------------------- */

typedef struct { float rim_hw, rim_h, top_hw, bot_hw, body_h; bool feet; } pot_t;

static const pot_t POTS[PLANTS] = {
    { 56, 10, 50, 40, 42, false },     /* a flower pot */
    { 72,  6, 68, 62, 22, true  },     /* a bonsai's tray */
    { 54, 10, 48, 38, 42, false },
};

/* A band of rows with straight (sloping) sides, shaded left to right. */
static void sh_band(jd_t *j, const pen_t *pn, float y0, float y1, float hw0, float hw1,
                    uint16_t c, float lit)
{
    float Y0 = pn->oy + pn->s * y0, Y1 = pn->oy + pn->s * y1;
    uint16_t light = mixc(c, 0xFFFF, 0.22f * lit), dark = mixc(c, 0x0000, 0.45f);
    int ya = LV_MAX(pn->y0, (int)floorf(Y0)), yb = LV_MIN(pn->y1, (int)ceilf(Y1));
    for (int y = ya; y < yb; y++) {
        float cy = y + 0.5f;
        float vcov = clampf(cy - Y0 + 0.5f, 0, 1) * clampf(Y1 - cy + 0.5f, 0, 1);
        float t = clampf((cy - Y0) / (Y1 - Y0 + 0.001f), 0, 1);
        float hw = (hw0 + (hw1 - hw0) * t) * pn->s;
        float XL = pn->ox - hw, XR = pn->ox + hw;
        int xa = LV_MAX(pn->x0, (int)floorf(XL)), xb = LV_MIN(pn->x1, (int)ceilf(XR) + 1);
        for (int x = xa; x < xb; x++) {
            float cx = x + 0.5f;
            float cov = clampf(cx - XL + 0.5f, 0, 1) * clampf(XR - cx + 0.5f, 0, 1) * vcov;
            float u = (cx - XL) / (XR - XL);   /* 0 left .. 1 right */
            uint16_t col = u < 0.3f ? mixc(light, c, u / 0.3f) : mixc(c, dark, (u - 0.3f) / 0.7f);
            put(j, x, y, col, cov);
        }
    }
}

static void draw_pot(jd_t *j, const pen_t *pn, const look_t *lk)
{
    const pot_t *pt = &POTS[lk->plant];
    float body0 = pt->rim_h - 1, body1 = body0 + pt->body_h;
    /* a faint shadow under it */
    sh_ellipse(j, pn, 0, body1 + 1, pt->bot_hw + 10, 3.5f, 0, fc_hex(0x161616), 1);
    if (pt->feet) {
        sh_band(j, pn, body1 - 1, body1 + 4, 7, 6, mixc(lk->pot, 0, 0.35f), 0.5f);
        pen_t l = *pn, r = *pn;
        l.ox -= pt->bot_hw * 0.62f * pn->s;
        r.ox += pt->bot_hw * 0.62f * pn->s;
        sh_band(j, &l, body1 - 1, body1 + 4, 7, 6, mixc(lk->pot, 0, 0.35f), 0.5f);
        sh_band(j, &r, body1 - 1, body1 + 4, 7, 6, mixc(lk->pot, 0, 0.35f), 0.5f);
    }
    sh_band(j, pn, body0, body1, pt->top_hw, pt->bot_hw, lk->pot, 1);
    sh_band(j, pn, -1, pt->rim_h, pt->rim_hw, pt->rim_hw, mixc(lk->pot, 0xFFFF, 0.08f), 1.4f);
    /* the mouth, seen a little from above, and the soil in it */
    sh_ellipse(j, pn, 0, -1, pt->rim_hw, 5.5f, 0, mixc(lk->pot, 0xFFFF, 0.2f), 1);
    uint16_t soil = lk->night > 0 ? fc_hex(0x22180F) : fc_hex(0x3A2718);
    sh_ellipse(j, pn, 0, -0.6f, pt->rim_hw - 5, 3.8f, 0, soil, 1);
    sh_ellipse(j, pn, 0, -1.6f, pt->rim_hw - 9, 2.0f, 0, mixc(soil, 0xFFFF, 0.06f), 1);
}

/* -------------------------------------------------------------------------- */
/* The plants. Plant units: the base in the soil is (0, 0), up is -y.         */
/* -------------------------------------------------------------------------- */

static void draw_seed(jd_t *j, const pen_t *pn, const look_t *lk)
{
    /* a mound of turned soil, the seed on it */
    sh_ellipse(j, pn, 0, -1.5f, 16, 4.5f, 0, fc_hex(0x4E3626), 1);
    sh_ellipse(j, pn, -2, -2.8f, 10, 2.5f, 0, fc_hex(0x5E4430), 1);
    sh_ellipse(j, pn, 2, -5.0f, 5.5f, 3.4f, -0.35f, tint(lk, fc_hex(0x9A7A48), 0), 1);
    sh_ellipse(j, pn, 1, -5.8f, 2.6f, 1.3f, -0.35f, tint(lk, fc_hex(0xD8BC84), 0), 0.8f);
}

/* A flower head facing out, 'bow' 0..1 turns it down to sleep or wilt. */
static void sunflower_head(jd_t *j, const pen_t *pn, const look_t *lk, float cx, float cy,
                           float size, float bow, float open)
{
    float k = 1.0f - 0.5f * bow;               /* squash: the head turned down */
    cx += 5 * bow * size;
    cy += 8 * bow * size;
    float R = 11.5f * size, PL = 18.5f * size * (0.55f + 0.45f * open), PW = 7.5f * size;
    uint16_t back = mixc(lk->flower, 0, 0.3f);
    for (int ring = 0; ring < 2; ring++) {
        int n = 17;
        for (int i = 0; i < n; i++) {
            float a = (i + (ring ? 0.5f : 0)) * 2 * FC_PI / n + 0.2f;
            float dx = cosf(a), dy = sinf(a) * k;
            float m = sqrtf(dx * dx + dy * dy);
            float ang = atan2f(dy, dx);
            float bx = cx + dx * R * 0.72f, by = cy + dy * R * 0.72f;
            sh_leaf(j, pn, bx, by, ang, PL * m * (ring ? 0.92f : 1.0f), PW, ring ? lk->flower : back,
                    false, 1);
        }
    }
    uint16_t disk = tint(lk, fc_hex(0x4A2E14), 0.2f);
    sh_ellipse(j, pn, cx, cy, R, R * k, 0, disk, 1);
    sh_ellipse(j, pn, cx, cy, R * 0.62f, R * 0.62f * k, 0, mixc(disk, lk->flower, 0.12f), 1);
    if (pn->s > 0.5f) {
        /* the seeds, on a sunflower's spiral */
        uint16_t seed = mixc(disk, fc_hex(0xC89A40), 0.45f);
        for (int i = 1; i < 40; i++) {
            float r = R * 0.9f * sqrtf(i / 40.0f), a = i * 2.39996f;
            sh_circle(j, pn, cx + cosf(a) * r, cy + sinf(a) * r * k, 0.9f, seed, 0.8f);
        }
    }
}

static void draw_girasol(jd_t *j, const pen_t *pn, const look_t *lk)
{
    float g = clampf(lk->p, 0, 1), w = lk->wilt;
    float h = 12 + 104 * powf(g, 0.85f);
    float bend = lk->sway * 3.0f * (h / 140.0f) + w * 22 * (h / 140.0f);
    float nat = 3.0f * g;
    float wb = 1.6f + 3.4f * g, wt = 1.1f + 1.4f * g;
    pen_t soil = *pn;
    soil.y1 = LV_MIN(pn->y1, (int)(pn->oy + 1));
#define STEM_X(t) (bend * (t) * (t) + nat * sinf(FC_PI * (t)) + w * 14 * (t) * (t) * (t) * (t))
#define STEM_Y(t) (-h * (t) * (1.0f - 0.16f * w * (t) * (t) * (t)))
    const int N = 10;
    for (int i = 0; i < N; i++) {
        float t0 = (float)i / N, t1 = (float)(i + 1) / N;
        sh_stroke(j, &soil, STEM_X(t0), STEM_Y(t0) + (i ? 0 : 3), wb + (wt - wb) * t0,
                  STEM_X(t1), STEM_Y(t1), wb + (wt - wb) * t1, lk->stem, 1);
    }
    float fold = 0.28f * lk->night;
    /* the seed leaves, low on the stem; they wither as it grows */
    float tc = clampf(15.0f / h, 0, 1);
    float ca = 1.0f - clampf((g - 0.55f) / 0.3f, 0, 1);
    if (ca > 0) {
        float cl = 8 + 6 * clampf(g * 4, 0, 1);
        for (int s = -1; s <= 1; s += 2) {
            float ang = s > 0 ? -0.35f + 1.2f * w - fold : FC_PI + 0.35f - 1.2f * w + fold;
            sh_leaf(j, pn, STEM_X(tc), STEM_Y(tc), ang, cl, cl * 0.62f, lk->leaf, false, ca);
        }
    }
    /* the true leaves, one by one up the stem as the steps come */
    for (int k = 0; k < 8; k++) {
        float gk = 0.08f + k * 0.1f;
        float grow = clampf((g - gk) / 0.18f, 0, 1);
        if (grow <= 0) {
            break;
        }
        float ak = 20 + k * 11.0f;
        float t = clampf(ak / h, 0, 0.94f);
        int s = (k & 1) ? 1 : -1;
        float L = (38 - 2.4f * k) * (0.3f + 0.7f * grow) * (1.0f - 0.12f * w);
        float droop = (1.45f * w + 0.06f * lk->sway * s) - fold;
        float ang = s > 0 ? -0.3f + droop : FC_PI + 0.3f - droop;
        uint16_t c = (k % 3 == 1) ? mixc(lk->leaf, 0xFFFF, 0.05f) : lk->leaf;
        sh_leaf(j, pn, STEM_X(t) + s * wb * 0.5f, STEM_Y(t), ang, L, L * (0.58f - 0.1f * w), c, true, 1);
    }
    float tx = STEM_X(1), ty = STEM_Y(1);
    float p = lk->p;
    float bow = clampf(lk->night + 0.9f * w, 0, 1);
    if (p >= 1.35f) {
        /* a second, smaller head on a side shoot */
        float gs = clampf((p - 1.35f) / 0.15f, 0, 1);
        float t = 0.62f;
        float sx = STEM_X(t), sy = STEM_Y(t);
        float ex = sx + 30 + 4 * gs, ey = sy - 12 - 4 * gs;
        sh_stroke(j, pn, sx, sy, wt * 0.9f, ex, ey, wt * 0.7f, lk->stem, 1);
        sunflower_head(j, pn, lk, ex, ey - 2, 0.45f + 0.15f * gs, bow, 1.0f - 0.6f * lk->night);
    }
    if (p >= 1.0f) {
        float size = 1.12f + clampf(p - 1.0f, 0, 0.5f) * 0.4f;
        sunflower_head(j, pn, lk, tx, ty - 3, size, bow, 1.0f - 0.6f * lk->night);
    } else if (p >= 0.72f) {
        /* the bud: green, swelling, yellow at the tips near the goal */
        float b = (p - 0.72f) / 0.28f;
        float rb = 4 + 6 * b;
        if (p > 0.9f) {
            float o = (p - 0.9f) / 0.1f;
            for (int i = 0; i < 7; i++) {
                float a = -FC_PI / 2 + (i - 3) * 0.32f;
                sh_leaf(j, pn, tx, ty - rb * 0.6f, a, rb * (0.7f + 0.6f * o), rb * 0.5f, lk->flower, false, 1);
            }
        }
        sh_ellipse(j, pn, tx, ty - rb * 0.6f, rb, rb * 0.85f, 0, lk->leaf_dk, 1);
        for (int i = 0; i < 5; i++) {
            float a = -FC_PI / 2 + (i - 2) * 0.55f;
            sh_leaf(j, pn, tx, ty - rb * 0.2f, a, rb * 1.3f, rb * 0.55f, lk->leaf, false, 1);
        }
    } else if (h > 16) {
        /* the growing tip */
        sh_leaf(j, pn, tx, ty, -FC_PI / 2 - 0.5f + w, 6, 3.5f, lk->leaf, false, 1);
        sh_leaf(j, pn, tx, ty, -FC_PI / 2 + 0.5f + w, 6, 3.5f, lk->leaf, false, 1);
    }
#undef STEM_X
#undef STEM_Y
}

/* A foliage pad: a cloud of ellipses, shaded from below. */
static void bonsai_pad(jd_t *j, const pen_t *pn, const look_t *lk, float cx, float cy, float R)
{
    static const float P[7][4] = {
        { 0, 0, 1.0f, 0.55f }, { -0.62f, 0.12f, 0.58f, 0.42f }, { 0.62f, 0.12f, 0.58f, 0.42f },
        { -0.3f, -0.28f, 0.55f, 0.42f }, { 0.32f, -0.3f, 0.52f, 0.4f },
        { -0.85f, 0.25f, 0.35f, 0.28f }, { 0.88f, 0.22f, 0.34f, 0.27f },
    };
    uint16_t dk = mixc(lk->leaf, 0, 0.45f), lt = mixc(lk->leaf, 0xFFFF, 0.14f);
    for (int i = 0; i < 7; i++) {
        sh_ellipse(j, pn, cx + P[i][0] * R, cy + P[i][1] * R + R * 0.14f, P[i][2] * R, P[i][3] * R,
                   0, dk, 1);
    }
    for (int i = 0; i < 7; i++) {
        sh_ellipse(j, pn, cx + P[i][0] * R, cy + P[i][1] * R, P[i][2] * R * 0.92f,
                   P[i][3] * R * 0.85f, 0, lk->leaf, 1);
    }
    for (int i = 0; i < 5; i++) {
        sh_ellipse(j, pn, cx + P[i][0] * R - R * 0.08f, cy + P[i][1] * R - R * 0.12f,
                   P[i][2] * R * 0.55f, P[i][3] * R * 0.42f, 0, lt, 0.75f);
    }
}

static void bonsai_blossoms(jd_t *j, const pen_t *pn, const look_t *lk, float cx, float cy,
                            float R, int n, uint32_t seed, float open)
{
    uint16_t ctr = mixc(lk->flower, fc_hex(0xFFF2B0), 0.6f);
    for (int i = 0; i < n; i++) {
        uint32_t hsh = hash32(seed * 97 + (uint32_t)i * 7919u);
        float a = (hsh & 0xFFFF) / 65535.0f * 2 * FC_PI;
        float r = sqrtf(((hsh >> 16) & 0xFFFF) / 65535.0f) * 0.85f;
        float x = cx + cosf(a) * r * R, y = cy + sinf(a) * r * R * 0.5f - R * 0.08f;
        float fr = (1.5f + 1.3f * open);
        if (pn->s > 0.5f && open > 0.5f) {
            for (int k = 0; k < 5; k++) {
                float pa = k * 2 * FC_PI / 5 + (float)(hsh & 7);
                sh_circle(j, pn, x + cosf(pa) * fr * 0.55f, y + sinf(pa) * fr * 0.55f, fr * 0.5f,
                          lk->flower, 1);
            }
            sh_circle(j, pn, x, y, fr * 0.3f, ctr, 1);
        } else {
            sh_circle(j, pn, x, y, fr * 0.7f, lk->flower, 1);
        }
    }
}

static void draw_bonsai(jd_t *j, const pen_t *pn, const look_t *lk)
{
    float g = clampf(lk->p, 0, 1), w = lk->wilt;
    float h = 10 + 96 * powf(g, 0.8f);
    float wb = 2.0f + 9.0f * g, wt = 1.4f + 2.6f * g;
    pen_t soil = *pn;
    soil.y1 = LV_MIN(pn->y1, (int)(pn->oy + 1));
    float sw = lk->sway * 1.6f;
#define TR_X(t) (g * (15 * sinf(2.6f * (t)) - 6 * (t)) + (sw + 3 * w) * (t) * (t))
#define TR_Y(t) (-h * (t))
    const int N = 10;
    for (int i = 0; i < N; i++) {
        float t0 = (float)i / N, t1 = (float)(i + 1) / N;
        sh_stroke(j, &soil, TR_X(t0), TR_Y(t0) + (i ? 0 : 3), wb + (wt - wb) * t0,
                  TR_X(t1), TR_Y(t1), wb + (wt - wb) * t1, lk->trunk, 1);
    }
    /* a lit edge along the trunk */
    uint16_t bark = mixc(lk->trunk, 0xFFFF, 0.18f);
    for (int i = 0; i < N - 1; i++) {
        float t0 = (float)i / N, t1 = (float)(i + 1) / N;
        float r0 = wb + (wt - wb) * t0, r1 = wb + (wt - wb) * t1;
        sh_stroke(j, &soil, TR_X(t0) - r0 * 0.45f, TR_Y(t0), r0 * 0.25f,
                  TR_X(t1) - r1 * 0.45f, TR_Y(t1), r1 * 0.25f, bark, 0.7f);
    }
    if (g < 0.06f) {
        /* a sapling: two leaves */
        float tx = TR_X(1), ty = TR_Y(1);
        sh_leaf(j, pn, tx, ty, -FC_PI / 2 - 0.7f, 7, 4, lk->leaf, false, 1);
        sh_leaf(j, pn, tx, ty, -FC_PI / 2 + 0.7f, 7, 4, lk->leaf, false, 1);
        return;
    }
    float pads[4][3];
    int np = 0;
    static const float BF[3] = { 0.42f, 0.6f, 0.78f };
    static const float BS[3] = { -1, 1, -1 };
    float sag = 10 * w;
    for (int k = 0; k < 3; k++) {
        float gk = 0.18f + 0.2f * k;
        float grow = clampf((g - gk) / 0.25f, 0, 1);
        if (grow <= 0) {
            continue;
        }
        float t = BF[k], s = BS[k];
        float L = (32 - 5 * k) * grow * (0.6f + 0.4f * g);
        float sx = TR_X(t), sy = TR_Y(t);
        float ex = sx + s * L, ey = sy - L * 0.22f + sag;
        float r0 = (1.0f + 2.6f * g) * (0.5f + 0.5f * grow);
        sh_stroke(j, pn, sx, sy, r0, (sx + ex) / 2, (sy + ey) / 2 - 2, r0 * 0.8f, lk->trunk, 1);
        sh_stroke(j, pn, (sx + ex) / 2, (sy + ey) / 2 - 2, r0 * 0.8f, ex, ey, r0 * 0.6f, lk->trunk, 1);
        pads[np][0] = ex;
        pads[np][1] = ey - 2;
        pads[np][2] = (8 + 10 * grow) * (1.0f - 0.05f * k);
        np++;
    }
    pads[np][0] = TR_X(1);
    pads[np][1] = TR_Y(1) - 3 + sag * 0.5f;
    pads[np][2] = 7 + 13 * g;
    np++;
    for (int i = 0; i < np; i++) {
        bonsai_pad(j, pn, lk, pads[i][0], pads[i][1], pads[i][2]);
    }
    float p = lk->p;
    if (p >= 0.88f) {
        int n = p >= 1.5f ? 10 : p >= 1.0f ? 5 + (int)((p - 1.0f) * 10) : 2;
        float open = p >= 1.0f ? 1.0f - 0.7f * lk->night : 0.2f;
        for (int i = 0; i < np; i++) {
            bonsai_blossoms(j, pn, lk, pads[i][0], pads[i][1], pads[i][2], n, (uint32_t)i + 1, open);
        }
    }
#undef TR_X
#undef TR_Y
}

static void cactus_flower(jd_t *j, const pen_t *pn, const look_t *lk, float cx, float cy,
                          float size, float open)
{
    float spread = 0.45f + 0.75f * open;
    uint16_t back = mixc(lk->flower, 0, 0.28f);
    for (int ring = 0; ring < 2; ring++) {
        int n = ring ? 6 : 7;
        for (int i = 0; i < n; i++) {
            float a = -FC_PI / 2 + ((i + (ring ? 0.5f : 0)) / (n - 1 + (ring ? 1 : 0)) - 0.5f) * 2 * spread;
            sh_leaf(j, pn, cx, cy, a, (ring ? 11.5f : 13.0f) * size, 6.0f * size,
                    ring ? lk->flower : back, false, 1);
        }
    }
    sh_circle(j, pn, cx, cy - 2.5f * size, 2.6f * size, tint(lk, fc_hex(0xFFE14A), 0), open);
}

static void draw_cactus(jd_t *j, const pen_t *pn, const look_t *lk)
{
    float g = clampf(lk->p, 0, 1), w = lk->wilt;
    float h = 10 + 112 * powf(g, 0.9f);
    float r = (8 + 7 * g) * (1.0f - 0.1f * w);
    if (r > h * 0.55f) {
        r = h * 0.55f;
    }
    pen_t soil = *pn;
    soil.y1 = LV_MIN(pn->y1, (int)(pn->oy + 1));
    float lean = 13 * w + 0.8f * lk->sway;
#define CX(t) (lean * (t) * (t))
    uint16_t body = lk->leaf, dk = mixc(body, 0, 0.35f), lt = mixc(body, 0xFFFF, 0.2f);
    uint16_t spine = tint(lk, fc_hex(0xF2EBD0), 0);
    float ty = -h + r;
    /* the arms, behind the body */
    float arms[2][3] = { { 0 } };
    int na = 0;
    for (int a = 0; a < 2; a++) {
        float g0 = a ? 0.62f : 0.4f, g1 = a ? 0.95f : 0.8f;
        float ga = clampf((g - g0) / (g1 - g0), 0, 1);
        if (ga <= 0) {
            continue;
        }
        float s = a ? 1 : -1;
        float t = a ? 0.55f : 0.4f;
        float ay = -h * t, ax = CX(t);
        float ra = r * 0.62f;
        float ox = ax + s * (r + 7) * (0.4f + 0.6f * ga);
        float top = ay - ga * h * (a ? 0.26f : 0.34f) - ra * 0.3f;
        sh_stroke(j, pn, ax, ay, ra, ox, ay, ra, body, 1);
        sh_stroke(j, pn, ox, ay, ra, ox + lean * 0.3f, top, ra, body, 1);
        sh_stroke(j, pn, ox + s * ra * 0.4f, ay, ra * 0.3f, ox + s * ra * 0.4f + lean * 0.3f, top,
                  ra * 0.25f, s > 0 ? dk : lt, 0.6f);
        arms[na][0] = ox + lean * 0.3f;
        arms[na][1] = top - ra;
        arms[na][2] = ra;
        na++;
    }
    sh_stroke(j, &soil, CX(0), 4, r, CX(1), ty, r, body, 1);
    /* light from the left, shade on the right, the ribs */
    sh_stroke(j, &soil, CX(0) - r * 0.55f, 4, r * 0.3f, CX(1) - r * 0.5f, ty, r * 0.28f, lt, 0.55f);
    sh_stroke(j, &soil, CX(0) + r * 0.6f, 4, r * 0.32f, CX(1) + r * 0.55f, ty, r * 0.3f, dk, 0.6f);
    for (int s = -1; s <= 1; s += 2) {
        sh_stroke(j, &soil, CX(0) + s * r * 0.3f, 2, 0.5f, CX(0.95f) + s * r * 0.3f, ty - r * 0.4f, 0.4f,
                  dk, 0.7f);
    }
    if (pn->s > 0.5f) {
        for (float y = -6; y > ty - r * 0.3f; y -= 9) {
            float t = -y / h;
            for (int s = -1; s <= 1; s += 2) {
                float x = CX(t) + s * r * 0.3f;
                sh_stroke(j, pn, x, y, 0.35f, x + s * 2.2f, y - 1.5f, 0.2f, spine, 0.9f);
                sh_stroke(j, pn, CX(t) + s * r * 0.92f, y - 4, 0.35f, CX(t) + s * (r + 2.5f), y - 5, 0.2f,
                          spine, 0.8f);
            }
        }
    }
    float p = lk->p, open = 1.0f - 0.75f * lk->night;
    float topx = CX(1), topy = -h;
    if (p >= 1.0f) {
        float size = 1.0f + clampf(p - 1.0f, 0, 0.5f) * 0.4f;
        cactus_flower(j, pn, lk, topx, topy + 2, size, open);
        if (p >= 1.4f && na > 0) {
            float gs = clampf((p - 1.4f) / 0.1f, 0, 1);
            cactus_flower(j, pn, lk, arms[0][0], arms[0][1] + 2, 0.55f + 0.2f * gs, open);
        }
    } else if (p >= 0.8f) {
        float b = (p - 0.8f) / 0.2f;
        sh_ellipse(j, pn, topx, topy - 1 - 2 * b, 2.5f + 2 * b, 3 + 3 * b, 0, mixc(lk->flower, body, 0.45f - 0.3f * b), 1);
    }
#undef CX
}

static void draw_plant(jd_t *j, const pen_t *pn, const look_t *lk)
{
    if (lk->seed) {
        draw_seed(j, pn, lk);
        return;
    }
    switch (lk->plant) {
    case BONSAI: draw_bonsai(j, pn, lk); break;
    case CACTUS: draw_cactus(j, pn, lk); break;
    default:     draw_girasol(j, pn, lk); break;
    }
}

/* -------------------------------------------------------------------------- */
/* The bands                                                                  */
/* -------------------------------------------------------------------------- */

static float base_y(int plant)
{
    /* the bonsai's tray is shallow: it sits lower */
    return plant == BONSAI ? BASE_Y + 18 : BASE_Y;
}

static void night_sky(jd_t *j)
{
    pen_t pn = { 0, 0, 1, BOX_X0, BOX_Y0, BOX_X1, BOX_Y1 };
    sh_circle(j, &pn, 300, 168, 11, fc_hex(0xD8D4C0), 0.8f);
    sh_circle(j, &pn, 305, 164, 10, 0, 1);
    static const int16_t S[6][2] = { { 60, 160 }, { 92, 210 }, { 270, 230 }, { 330, 196 }, { 46, 250 }, { 236, 152 } };
    for (int i = 0; i < 6; i++) {
        sh_circle(j, &pn, S[i][0], S[i][1], i & 1 ? 0.9f : 1.2f, fc_hex(0x8C8C9C), 0.8f);
    }
}

static float sway_now(const jd_t *j)
{
    if (!j->cfg.sway || j->aod || j->night) {
        return 0;
    }
    float t = (uint32_t)aos_hal_uptime_ms() / 1000.0f;
    float s = sinf(t * 2 * FC_PI / 5.5f) * 0.8f + sinf(t * 2 * FC_PI / 2.3f) * 0.2f;
    return qround(s * 6) / 6.0f;
}

static void plant_look(const jd_t *j, look_t *lk, float sway)
{
    float p = j->goal ? (float)j->steps / (float)j->goal : 0;
    look_make(lk, &j->cfg, j->cfg.plant, p, j->wilt * 0.75f, j->night ? 1.0f : 0.0f, sway);
    lk->seed = j->steps == 0;
}

static void draw_plant_band(jd_t *j, float sway)
{
#ifdef AOS_SIM_BUILTIN
    uint32_t t0 = j->bench ? us_now() : 0;
#endif
    clear_box(j, BOX_X0, BOX_Y0, BOX_X1, BOX_Y1);
    look_t lk;
    plant_look(j, &lk, sway);
    if (j->night && !j->aod) {
        night_sky(j);
    }
    pen_t pn = { BASE_X, base_y(lk.plant), 1, BOX_X0, BOX_Y0, BOX_X1, BOX_Y1 };
    draw_pot(j, &pn, &lk);
    /* the day's count on the pot */
    if (!j->aod) {
        const pot_t *pt = &POTS[lk.plant];
        float cy = pn.oy + pt->rim_h + pt->body_h * 0.5f;
        fc_mask_t *m = &j->mask[2];
        if (m->a) {
            m->y = (int16_t)(qround(cy) - m->h / 2);
            m->x = (int16_t)(BASE_X - m->w / 2);
        }
        uint16_t pc = fc_hex(j->cfg.col[2]);
        uint32_t lum = ((pc >> 11) * 8 * 3 + ((pc >> 5) & 63) * 4 * 6 + (pc & 31) * 8) / 10;
        m->color = lum > 110 ? mixc(pc, 0, 0.62f) : mixc(pc, 0xFFFF, 0.6f);
        if (j->night) {
            m->color = fc_scale(m->color, 190);
        }
        blend_mask(j, m, BOX_Y0, BOX_Y1);
    }
    draw_plant(j, &pn, &lk);
    if (j->aod) {
        /* dimmed: the plant and its pot as a dim grey silhouette */
        for (int y = BOX_Y0; y < BOX_Y1; y++) {
            uint16_t *row = j->big + y * W;
            for (int x = BOX_X0; x < BOX_X1; x++) {
                uint16_t c = row[x];
                if (c) {
                    uint32_t l = ((c >> 11) * 2 + ((c >> 5) & 63) * 2 + (c & 31) * 2) / 3;
                    l = l * 45 / 126 + 8;
                    l = l > 34 ? 34 : l;
                    row[x] = fc_rgb((uint8_t)(l * 2), (uint8_t)(l * 2), (uint8_t)(l * 2));
                }
            }
        }
    }
    mark(j, BOX_Y0, BOX_Y1);
#ifdef AOS_SIM_BUILTIN
    if (j->bench) {
        j->b_us += us_now() - t0;
        j->b_draws++;
        uint32_t now = (uint32_t)aos_hal_uptime_ms();
        if (now - j->b_t0 >= 4000) {
            printf("[jardin] %u plant draws in 4 s, %u us each; steps %u / %u, wilt %.2f%s\n",
                   (unsigned)j->b_draws, (unsigned)(j->b_us / (j->b_draws ? j->b_draws : 1)),
                   (unsigned)j->steps, (unsigned)j->goal, j->wilt, j->night ? ", night" : "");
            j->b_draws = j->b_us = 0;
            j->b_t0 = now;
        }
    }
#endif
}

static int slot_x(int i)
{
    return 184 + (int)((i - (SLOTS - 1) / 2.0f) * SLOT_W);
}

static void draw_shelf(jd_t *j)
{
    clear_box(j, 0, SHELF_Y0, W, H);
    if (!j->aod) {
        pen_t pn = { 0, 0, 1, 0, SHELF_Y0, W, H };
        uint16_t wood = fc_hex(0x4A3424);
        sh_stroke(j, &pn, 14, PLANK_Y + 2, 2.2f, W - 14, PLANK_Y + 2, 2.2f, wood, 1);
        sh_stroke(j, &pn, 14, PLANK_Y + 0.6f, 0.7f, W - 14, PLANK_Y + 0.6f, 0.7f, mixc(wood, 0xFFFF, 0.2f), 0.8f);
        for (int i = 0; i < SLOTS; i++) {
            int32_t r = j->log[SLOTS - 1 - i];        /* oldest on the left */
            if (!rec_valid(r)) {
                continue;
            }
            uint32_t goal = rec_goal(r);
            look_t lk;
            look_make(&lk, &j->cfg, rec_plant(r), goal ? (float)rec_steps(r) / goal : 0,
                      rec_wilt(r) / 7.0f * 0.6f, 0, 0);
            lk.seed = rec_steps(r) == 0;
            const pot_t *pt = &POTS[lk.plant];
            float bottom = pt->rim_h - 1 + pt->body_h + (pt->feet ? 4 : 0);
            pen_t mp = { (float)slot_x(i), PLANK_Y - bottom * MINI, MINI,
                         slot_x(i) - SLOT_W / 2, SHELF_Y0, slot_x(i) + SLOT_W / 2, PLANK_Y + 1 };
            draw_pot(j, &mp, &lk);
            draw_plant(j, &mp, &lk);
            blend_mask(j, &j->lbl[i], SHELF_Y0, H);
        }
    }
    mark(j, SHELF_Y0, H);
    j->shelf_ok = true;
}

static void shelf_labels(jd_t *j)
{
    for (int i = 0; i < SLOTS; i++) {
        int k = SLOTS - i;                          /* days ago */
        int wd = ((j->wday - k) % 7 + 7) % 7;
        const char *name = rec_valid(j->log[k - 1]) ? aos_day_name(wd) : "";
        fc_mask_text(&j->lbl[i], j->root, name, aos_font_small, 1.0f, slot_x(i), LABEL_Y,
                     fc_hex(0x8A8A8A), false);
    }
}

static void draw_text_band(jd_t *j)
{
    clear_box(j, 0, 0, W, TEXT_Y1);
    blend_mask(j, &j->mask[0], 0, TEXT_Y1);
    blend_mask(j, &j->mask[1], 0, TEXT_Y1);
    mark(j, 0, TEXT_Y1);
}

static void text_update(jd_t *j, const struct tm *now, bool force)
{
    char hhmm[8], date[48];
    snprintf(hhmm, sizeof(hhmm), "%02d:%02d", now->tm_hour, now->tm_min);
    if (j->toast[0] && (uint32_t)aos_hal_uptime_ms() < j->toast_until) {
        snprintf(date, sizeof(date), "%s", j->toast);
    } else {
        j->toast[0] = '\0';
        snprintf(date, sizeof(date), "%s %d", aos_day_name(now->tm_wday), now->tm_mday);
    }
    if (!force && strcmp(hhmm, j->last_hhmm) == 0 && strcmp(date, j->last_date) == 0) {
        return;
    }
    snprintf(j->last_hhmm, sizeof(j->last_hhmm), "%s", hhmm);
    snprintf(j->last_date, sizeof(j->last_date), "%s", date);
    uint16_t tc = j->aod ? fc_hex(0x8A8A8A) : fc_hex(0xF4F4F4);
    uint16_t dc = j->aod ? fc_hex(0x5A5A5A)
                         : j->toast[0] ? mixc(fc_hex(0xE0E0E0), fc_hex(j->cfg.col[0]), 0.45f)
                                       : mixc(fc_hex(0x9A9A9A), fc_hex(j->cfg.col[1]), 0.3f);
    fc_mask_text(&j->mask[0], j->root, hhmm, aos_font_huge, 1.55f, W / 2, TIME_Y, tc, false);
    fc_mask_text(&j->mask[1], j->root, date, aos_font_body, 1.0f, W / 2, DATE_Y, dc, false);
    draw_text_band(j);
}

static void count_update(jd_t *j, bool force)
{
    char s[12];
    snprintf(s, sizeof(s), "%u", (unsigned)j->steps);
    if (!force && strcmp(s, j->last_count) == 0) {
        return;
    }
    snprintf(j->last_count, sizeof(j->last_count), "%s", s);
    fc_mask_text(&j->mask[2], j->root, s, aos_font_body, 1.0f, W / 2, 300, 0xFFFF, false);
    j->key[0] = -1;                                 /* the plant band again */
}

/* -------------------------------------------------------------------------- */
/* The world: steps, the day, the wilt                                        */
/* -------------------------------------------------------------------------- */

static void world_update(jd_t *j, const struct tm *now, float dt)
{
    aos_steps_info_t si;
    steps_read(j, &si);
    j->now_min = now->tm_hour * 60 + now->tm_min;
    j->night = is_night(&j->cfg, j->now_min);
    bool new_day = j->wday != now->tm_wday;
    j->wday = now->tm_wday;
    if (aos_hal_time_is_valid() && roll_check(j, &si, today_of(j, now))) {
        shelf_labels(j);
        j->shelf_ok = false;
    } else if (new_day) {
        shelf_labels(j);
        j->shelf_ok = false;
    }
    if (j->steps > j->seen || (j->steps < j->seen && j->roll_since == 0)) {
        if (j->steps > j->seen) {
            j->last_move = j->now_min;
        }
        j->seen = j->steps;
        j->dirty_save = true;
    }
    /* how wilted it should be: still for longer than the page's minutes, in
     * the day's hours, once it has sprouted */
    float target = 0;
    int day_start = j->cfg.night_to * 60;
    if (j->cfg.still_min > 0 && !j->night && j->steps > 0 && j->now_min >= day_start) {
        int since = LV_MAX(j->last_move, day_start);
        int still = j->now_min - since;
        target = clampf((still - j->cfg.still_min) / 90.0f, 0, 1);
    }
    if (target > j->wilt) {
        j->wilt = target;
    } else {
        j->wilt = LV_MAX(target, j->wilt - dt / 240.0f);   /* four minutes back */
    }
    int wq = qround(j->wilt * 7);
    if (wq > j->wpeak) {
        j->wpeak = wq;
        j->dirty_save = true;
    }
    if (j->dirty_save && (uint32_t)aos_hal_uptime_ms() - j->saved_ms >= SAVE_MS) {
        rec_save_day(j);
    }
    count_update(j, false);
}

/* -------------------------------------------------------------------------- */
/* Drawing what changed                                                       */
/* -------------------------------------------------------------------------- */

static void render(jd_t *j)
{
    float sway = j->sway_v;
    float p = j->goal ? (float)j->steps / (float)j->goal : 0;
    int32_t key[6] = {
        qround(clampf(p, 0, 2) * 400), qround(j->wilt * 32), j->night, qround(sway * 6),
        j->aod, j->cfg.plant,
    };
    if (memcmp(key, j->key, sizeof(key)) != 0) {
        memcpy(j->key, key, sizeof(key));
        draw_plant_band(j, sway);
    }
    if (!j->shelf_ok) {
        draw_shelf(j);
    }
}

static void redraw_all(jd_t *j)
{
    j->key[0] = -1;
    j->shelf_ok = false;
    render(j);
    draw_text_band(j);
}

static void apply_cfg(jd_t *j, const struct tm *now)
{
    world_update(j, now, 0);
    shelf_labels(j);
    text_update(j, now, true);
    redraw_all(j);
}

/* -------------------------------------------------------------------------- */
/* The face                                                                   */
/* -------------------------------------------------------------------------- */

static void frame(void *ctx, uint32_t dt_ms)
{
    jd_t *j = ctx;
    (void)dt_ms;
    if (!j || j->aod || !j->cfg.sway) {
        return;
    }
    j->sway_v = sway_now(j);
    render(j);
    flush(j);
}

static void *create(lv_obj_t *root)
{
    jd_t *j = lv_malloc_zeroed(sizeof(jd_t));
    if (!j) {
        return NULL;
    }
    j->root = root;
    j->big = calloc((size_t)W * H, sizeof(uint16_t));       /* PSRAM: > 1 KB */
    if (!j->big) {
        lv_free(j);
        return NULL;
    }
#ifndef AOS_SIM_BUILTIN
    for (int i = 0; i < 2; i++) {
        j->strip[i] = heap_caps_malloc(W * FC_STRIP * sizeof(uint16_t), MALLOC_CAP_SPIRAM);
    }
    if (!j->strip[0] || !j->strip[1]) {
        heap_caps_free(j->strip[0]);
        heap_caps_free(j->strip[1]);
        j->strip[0] = j->strip[1] = NULL;
        j->no_blit = true;
    }
#else
    j->no_blit = true;
    j->demo_hour = -1;
    j->demo_steps = -1;
    const char *e = getenv("JARDIN_HORA");
    if (e) {
        j->demo_hour = LV_CLAMP(0, atoi(e), 23);
        const char *c = strchr(e, ':');
        j->demo_min = c ? LV_CLAMP(0, atoi(c + 1), 59) : 0;
    }
    e = getenv("JARDIN_PASOS");
    if (e) {
        j->demo_steps = atol(e);
        const char *plus = strchr(e, '+');
        j->demo_rate = plus ? atol(plus + 1) : 0;
    }
    j->demo_t0 = (uint32_t)aos_hal_uptime_ms();
    e = getenv("JARDIN_DIAS");
    j->demo_shift = e ? atoi(e) : 0;
    j->bench = getenv("JARDIN_BENCH") != NULL;
    j->b_t0 = j->demo_t0;
#endif
    j->canvas = lv_canvas_create(root);
    lv_canvas_set_buffer(j->canvas, j->big, W, H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_size(j->canvas, W, H);
    lv_obj_set_pos(j->canvas, 0, 0);
    lv_obj_remove_flag(j->canvas, LV_OBJ_FLAG_CLICKABLE);

    /* a leaf's outline: pointed at the tip, rounded toward the base */
    for (int i = 0; i <= 64; i++) {
        float u = i / 64.0f;
        j->leaf_hw[i] = powf(sinf(FC_PI * powf(u, 0.72f)), 0.85f);
    }
    j->dirty0 = H;
    j->wilt = 0;
    cfg_load(j);
    j->cfg_ms = j->world_ms = (uint32_t)aos_hal_uptime_ms();
    rec_load(j);
    j->saved_ms = (uint32_t)aos_hal_uptime_ms();
    struct tm now;
    now_tm(j, &now);
    j->wday = now.tm_wday;
    {
        /* steps since the face last looked: they were walked while it was
         * away, so count them as recent */
        aos_steps_info_t si;
        steps_read(j, &si);
        if (aos_hal_time_is_valid() && today_of(j, &now) == j->day && j->steps > j->seen) {
            j->last_move = now.tm_hour * 60 + now.tm_min;
            j->seen = j->steps;
            j->dirty_save = true;
        }
    }
#ifdef AOS_SIM_BUILTIN
    /* JARDIN_QUIETO=min: the last step that many minutes ago */
    e = getenv("JARDIN_QUIETO");
    if (e) {
        j->last_move = now.tm_hour * 60 + now.tm_min - atoi(e);
        if (j->steps > j->seen && today_of(j, &now) == j->day) {
            j->seen = j->steps;
        }
    }
    /* JARDIN_ESTANTE=s,s,s,...: the shelf for a screenshot, yesterday first
     * (not saved) */
    e = getenv("JARDIN_ESTANTE");
    if (e) {
        for (int i = 0; i < SLOTS && *e; i++) {
            long v = atol(e);
            j->log[i] = v < 0 ? 0 : rec_pack((uint32_t)v, j->cfg.plant, i == 2 ? 5 : 0, 8000);
            const char *c = strchr(e, ',');
            e = c ? c + 1 : "";
        }
    }
#endif
    /* the wilt at once, not eased, when the face comes back */
    world_update(j, &now, 0);
    shelf_labels(j);
    text_update(j, &now, true);
    redraw_all(j);
    /* the new canvas is drawn whole by LVGL: nothing to push */
    j->dirty0 = H;
    j->dirty1 = 0;
    return j;
}

static void refresh(void *ctx, const struct tm *now_in)
{
    jd_t *j = ctx;
    if (!j) {
        return;
    }
    struct tm now = *now_in;
#ifdef AOS_SIM_BUILTIN
    if (j->demo_hour >= 0) {
        now.tm_hour = j->demo_hour;
        now.tm_min = j->demo_min;
    }
#endif
    uint32_t up = (uint32_t)aos_hal_uptime_ms();
    if (!j->aod && up - j->cfg_ms > CFG_MS) {
        j->cfg_ms = up;
        if (cfg_load(j)) {
            apply_cfg(j, &now);
            flush(j);
            return;
        }
    }
    if (up - j->world_ms >= WORLD_MS || j->aod) {
        float dt = (up - j->world_ms) / 1000.0f;
        j->world_ms = up;
        world_update(j, &now, dt);
    }
    text_update(j, &now, false);
    render(j);
    flush(j);
}

static void set_aod(void *ctx, bool aod)
{
    jd_t *j = ctx;
    if (!j || j->aod == aod) {
        return;
    }
    j->aod = aod;
    struct tm now;
    now_tm(j, &now);
    j->sway_v = 0;
    if (!aod) {
        j->cfg_ms = (uint32_t)aos_hal_uptime_ms();
        cfg_load(j);
        world_update(j, &now, 0);
    }
    shelf_labels(j);
    text_update(j, &now, true);
    redraw_all(j);
    flush(j);
}

static bool touch(void *ctx, aos_face_touch_t what, int x, int y)
{
    jd_t *j = ctx;
    if (!j || what != AOS_FACE_TOUCH_TAP || j->aod) {
        return false;
    }
    if (y >= PLANK_Y - 58 && y < PLANK_Y + 6) {
        /* a pot on the shelf: that day's steps */
        for (int i = 0; i < SLOTS; i++) {
            if (x >= slot_x(i) - SLOT_W / 2 && x < slot_x(i) + SLOT_W / 2) {
                int k = SLOTS - i;
                int32_t r = j->log[k - 1];
                if (!rec_valid(r)) {
                    return false;
                }
                int wd = ((j->wday - k) % 7 + 7) % 7;
                snprintf(j->toast, sizeof(j->toast), _("%s: %u pasos"), aos_day_name(wd),
                         (unsigned)rec_steps(r));
                j->toast_until = (uint32_t)aos_hal_uptime_ms() + TOAST_MS;
                struct tm now;
                now_tm(j, &now);
                text_update(j, &now, false);
                flush(j);
                return true;
            }
        }
        return false;
    }
    if (y >= BOX_Y0 && y < BOX_Y1 && x >= 60 && x < W - 60) {
        /* the plant: today against the goal */
        snprintf(j->toast, sizeof(j->toast), _("%u de %u pasos"), (unsigned)j->steps,
                 (unsigned)j->goal);
        j->toast_until = (uint32_t)aos_hal_uptime_ms() + TOAST_MS;
        struct tm now;
        now_tm(j, &now);
        text_update(j, &now, false);
        flush(j);
        return true;
    }
    return false;
}

static void destroy(void *ctx)
{
    jd_t *j = ctx;
    if (!j) {
        return;
    }
    if (j->dirty_save) {
        rec_save_day(j);
    }
    for (int i = 0; i < 3; i++) {
        fc_mask_free(&j->mask[i]);
    }
    for (int i = 0; i < SLOTS; i++) {
        fc_mask_free(&j->lbl[i]);
    }
#ifndef AOS_SIM_BUILTIN
    if (j->strip[0]) {
        /* the last strip may still be on its way to the panel */
        uint32_t t0 = (uint32_t)aos_hal_uptime_ms();
        while ((uint32_t)aos_hal_uptime_ms() - t0 < 3) {
        }
        heap_caps_free(j->strip[0]);
        heap_caps_free(j->strip[1]);
    }
#endif
    free(j->big);
    lv_free(j);
}

static bool jardin_get(aos_watchface_t *face)
{
    face->id       = FACE_ID;
    face->name     = N_("Jardín de pasos");
    face->create   = create;
    face->refresh  = refresh;
    face->set_aod  = set_aod;
    face->destroy  = destroy;
    face->flags    = AOS_FACE_FLAG_TOUCH;
    face->touch    = touch;
    face->frame    = frame;
    face->frame_ms = STEP_MS;
    return true;
}

AOS_FACE_ENTRY(jardin_get);
