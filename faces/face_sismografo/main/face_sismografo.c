/*
 * AmoledOS - Seismograph: a pen writes how the watch moves on a strip of
 * paper that runs under it, and the time is written in the same ink.
 *
 * The live view. The paper is a band across the middle of the screen,
 * BAND_H rows tall, that runs from right to left; the pen writes at PEN_X,
 * on an arm that comes in from the right edge. What moves it is the
 * accelerometer with gravity taken out (a slow low-pass of the reading,
 * subtracted): the jolts and sways of the wrist, the steps, a hand that
 * shakes. The pen is a damped spring pulled towards that signal, so a knock
 * leaves the ringing tail a real seismogram has. The polygraph paper has
 * three pens, one per axis.
 *
 * What it costs. The band is a ring of columns in PSRAM, kept in the panel's
 * byte order: the paper never moves in memory, a head index does. A frame
 * draws only the column under the pen (the paper's pattern from one of
 * three ready-made columns, and the ink over it) and wipes the one that
 * comes in at the right edge. Showing it is two memcpy per row, straight to
 * the panel in strips of 20 rows when nothing is over the face
 * (aos_watchface_can_blit), with the canvas brought up to date only when
 * LVGL is about to draw it. Everything outside the band (the time, the date,
 * the legend) is drawn once a minute. 15 frames a second at most, and when
 * the watch lies still the band is shown 5 times a second: a flat line does
 * not need more.
 *
 * The day. A swipe sideways (or a tap) turns to the whole day as a
 * helicorder sheet: 24 lines, one an hour, each a trace whose swing is how
 * much the watch moved in each two minutes. Where that comes from:
 *
 *   - the steps the firmware counts in the background (aos_hal_steps_get,
 *     today's total): the face samples it whenever it refreshes, which is
 *     five times a second lit and once a minute dimmed, and puts the steps
 *     taken since the last sample in the two minutes they fell in. When the
 *     face was away (under an app, another face, a restart) the steps of the
 *     gap are spread evenly over it and marked as estimated: drawn paler.
 *   - the accelerometer while the live view is on the screen: the peak of
 *     the pen's signal in each two minutes.
 *
 * The log is 720 bytes for the day, kept in the NVS (the preference
 * "sismo_dia") every ten minutes, when the screen dims (at most every two
 * minutes) and when the face goes, so it survives the faces being changed
 * and the watch restarting. It starts again at midnight.
 *
 * Settings: face_sismografo.cfg beside the face, key=value lines written by
 * its page in the portal (papel, tinta, fondo, escala, velocidad). Read when
 * the face is made, when the screen lights, and every 10 s while it is lit.
 *
 * Development switches (getenv answers NULL on the watch): SISMO_DEMO=1 adds
 * a made-up quake every few seconds and fills the day with a made-up one;
 * SISMO_VIEW=dia starts on the day; SISMO_HORA=<h> pretends it is that hour.
 */
#include "aos_watchface.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_hal.h"
#include "../../common/face_common.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define FACE_ID     "face.sismografo"
#define CFG_FILE    "face_sismografo.cfg"
#define PREF_LOG    "sismo_dia"
#define STEP_MS     66              /* 15 frames a second, at most */
#define MAX_SUB     32
#define STILL_MS    200             /* shown this often when nothing moves */

#define W           FC_W
#define H           FC_H
#define BAND_Y0     180             /* the paper's first row on the screen */
#define BAND_H      216
#define BAND_Y1     (BAND_Y0 + BAND_H)
#define PEN_X       296             /* the column the pen writes on */
#define PIVOT_X     (W + 150)       /* the arm's pivot, off the screen */
#define ARM_R       1.6f            /* the arm's half width */
#define TIP_R       3.2f            /* the nib */

#define TIME_Y      94
#define DATE_Y      152
#define FOOT_Y      420

#define LOG_MIN     2               /* minutes a bucket of the day */
#define LOG_N       (24 * 60 / LOG_MIN)
#define LOG_UNKNOWN 0xFF
#define LOG_EST     0x80            /* the bit for "spread over a gap" */
#define SAVE_MS     (10 * 60 * 1000)

/* The day's sheet */
#define DAY_X0      46
#define DAY_X1      356
#define DAY_Y0      92              /* hour 0's line */
#define DAY_DY      14.5f

#define BACK_MS     30000           /* the day goes back to the paper */
#define WAKE_MS     800             /* the touch that lit the screen is not
                                     * one for the face */
#define DIM_SAVE_MS 120000          /* dimming saves the day, at most this often */

enum { P_CLASSIC = 0, P_ECG, P_POLY, P_NIGHT, P_COUNT };
enum { V_LIVE = 0, V_DAY };

typedef struct {
    uint32_t paper, ink, grid;
    uint8_t  minor, major;          /* how strong the grid's lines are */
    uint8_t  minor_px, major_px;    /* their spacing */
    uint32_t pal[3];                /* the other pens, the day's other lines */
} style_t;

static const style_t STYLES[P_COUNT] = {
    /* classic: cream paper, black ink, a faint blue-grey grid */
    { 0xF1EBDD, 0x1B1B1F, 0x7C93AE,  0,  70,  8, 40, { 0xB23A2E, 0x1F4E9C, 0x2E7D32 } },
    /* ECG: pink paper with its red millimetre grid */
    { 0xFCE4E2, 0x1E1E1E, 0xE0565B, 55, 140,  8, 40, { 0x8E1B1B, 0x1F4E9C, 0x5B5B5B } },
    /* polygraph: pale green paper, three pens */
    { 0xF2F6EC, 0x1F2A44, 0x3E9B5F, 45, 120, 10, 50, { 0xC62828, 0x1565C0, 0x6A1B9A } },
    /* night: black paper, a phosphor trace (the AMOLED's cheap one) */
    { 0x040605, 0x39FF7A, 0x1F6B3A, 40, 120,  8, 40, { 0x00E5FF, 0xFFC400, 0xFF4081 } },
};

typedef struct {
    int      paper;
    uint32_t ink, bg;
    int      scale_mg;              /* the swing to the paper's edge, in mg */
    int      speed;                 /* px a second */
} cfg_t;

typedef struct {
    float    y, v;                  /* the nib, band rows, and its speed */
    float    lo, hi;                /* what it covered on the head column */
    float    prev;                  /* where the last column ended */
    uint16_t col;                   /* ink, native order */
} pen_t;

typedef struct {
    lv_obj_t  *root;
    lv_obj_t  *canvas;
    uint16_t  *big;                 /* W x H, the canvas, native order */
    uint16_t  *ring;                /* W x BAND_H, the paper, panel order */
    uint16_t  *tpl[3];              /* BAND_H each: plain, minor, major column */
    uint16_t  *strip[2];
    uint8_t    flip;
    bool       no_blit;
    uint8_t    stale[H];
    bool       any_stale;

    cfg_t      cfg;
    char       cfg_sig[256];
    uint32_t   cfg_ms;
    uint16_t   c_paper, c_ink, c_soft, c_grid_minor, c_grid_major;

    int        view;
    bool       aod;
    uint32_t   view_ms;             /* when the day was opened */
    uint32_t   lit_ms;              /* when the screen last lit */

    /* the paper */
    int        head;                /* the ring column under the pen */
    uint32_t   abs;                 /* how far the paper has run, columns */
    float      run_acc;             /* columns owed, the fraction */
    int        npen;
    pen_t      pen[3];
    float      lp[3];               /* gravity, low-passed */
    bool       lp_primed;
    int        dirty0, dirty1;      /* screen rows to show */
    int        arm0, arm1;          /* rows the arms were drawn on */
    uint32_t   shown_ms;
    uint32_t   still_ms;            /* since when nothing moves */
    float      peak_g;              /* this bucket's, for the day */

    /* the text */
    fc_mask_t  m_time, m_date, m_left, m_right;
    char       last_hhmm[16];
    int        last_min;

    /* the day */
    uint8_t    log[LOG_N];
    int32_t    log_day;             /* year * 1000 + yday */
    uint32_t   log_steps;           /* today's count at the last sample */
    int        log_bucket;          /* the bucket of that sample, -1 none */
    uint32_t   bucket_steps;        /* the steps seen in that bucket */
    bool       log_dirty;
    uint32_t   log_saved_ms;
    uint32_t   steps_ms;
    uint32_t   steps_today;
    int        day_drawn_bucket;

    /* the touch */
    int16_t    tx0, ty0, tx, ty;
    bool       down;

    uint32_t   seed;
    bool       demo;
    float      demo_t;
} sismo_t;

static void present(sismo_t *s, int y0, int y1);
static void draw_static(sismo_t *s);
static void draw_day(sismo_t *s);
static void draw_aod(sismo_t *s);

static inline uint32_t up_ms(void)
{
    return (uint32_t)aos_hal_uptime_ms();
}

/* The time, or with SISMO_HORA=<h> (the simulator's screenshots) that hour
 * of today. */
static int s_fake_hour = -1;

static void time_now(struct tm *t)
{
    aos_hal_time_now(t);
    if (s_fake_hour >= 0) {
        t->tm_hour = s_fake_hour;
    }
}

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
static bool cfg_load(sismo_t *s)
{
    char path[128], txt[256];
    cfg_path(path, sizeof(path));
    txt[0] = '\0';
    FILE *f = fopen(path, "r");
    if (f) {
        size_t got = fread(txt, 1, sizeof(txt) - 1, f);
        fclose(f);
        txt[got] = '\0';
    }
    if (s->cfg_sig[0] && strcmp(txt, s->cfg_sig) == 0) {
        return false;
    }
    snprintf(s->cfg_sig, sizeof(s->cfg_sig), "%s", txt[0] ? txt : "-");

    cfg_t *c = &s->cfg;
    c->paper = P_CLASSIC;
    c->scale_mg = 200;
    c->speed = 16;
    bool ink = false, bg = false;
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
            if (strcmp(k, "papel") == 0) {
                c->paper = strcmp(v, "ecg") == 0 ? P_ECG
                         : strcmp(v, "poligrafo") == 0 ? P_POLY
                         : strcmp(v, "noche") == 0 ? P_NIGHT : P_CLASSIC;
            } else if (strcmp(k, "tinta") == 0) {
                ink = parse_hex(v, &c->ink);
            } else if (strcmp(k, "fondo") == 0) {
                bg = parse_hex(v, &c->bg);
            } else if (strcmp(k, "escala") == 0) {
                int x = atoi(v);
                c->scale_mg = x < 20 ? 20 : x > 2000 ? 2000 : x;
            } else if (strcmp(k, "velocidad") == 0) {
                c->speed = strcmp(v, "lenta") == 0 ? 8 : strcmp(v, "rapida") == 0 ? 32 : 16;
            }
        }
        line = next;
    }
    if (!ink) {
        c->ink = STYLES[c->paper].ink;
    }
    if (!bg) {
        c->bg = STYLES[c->paper].paper;
    }
    return true;
}

/* -------------------------------------------------------------------------- */
/* The paper                                                                  */
/* -------------------------------------------------------------------------- */

static void make_colours(sismo_t *s)
{
    const style_t *st = &STYLES[s->cfg.paper];
    s->c_paper = fc_hex(s->cfg.bg);
    s->c_ink = fc_hex(s->cfg.ink);
    s->c_soft = fc_mix(s->c_paper, s->c_ink, 165);
    uint16_t g = fc_hex(st->grid);
    s->c_grid_minor = fc_mix(s->c_paper, g, st->minor);
    s->c_grid_major = fc_mix(s->c_paper, g, st->major);
    s->npen = s->cfg.paper == P_POLY ? 3 : 1;
    s->pen[0].col = s->c_ink;
    s->pen[1].col = fc_hex(st->pal[0]);
    s->pen[2].col = fc_hex(st->pal[1]);
}

/* The lanes: one pen in the middle, or three of a third of the band each. */
static float lane_mid(const sismo_t *s, int p)
{
    if (s->npen == 1) {
        return BAND_H / 2.0f;
    }
    return BAND_H * (2 * p + 1) / 6.0f;
}

static float lane_amp(const sismo_t *s)
{
    return s->npen == 1 ? BAND_H / 2.0f - 10 : BAND_H / 6.0f - 5;
}

/* The three columns of blank paper (no vertical line, a minor one, a major
 * one), in the panel's byte order like the ring. The classic paper is
 * sparser: its horizontal lines are dots on every fourth column (tpl[1]) and
 * its vertical ones dotted. */
static void make_templates(sismo_t *s)
{
    const style_t *st = &STYLES[s->cfg.paper];
    for (int r = 0; r < BAND_H; r++) {
        bool hmaj, hmin;
        if (s->npen == 3) {
            hmaj = r == BAND_H / 3 || r == 2 * BAND_H / 3;
            hmin = st->minor && ((r % (BAND_H / 3)) % st->minor_px) == 0;
        } else {
            int d = r - BAND_H / 2;     /* from the middle: a symmetric grid */
            if (d < 0) d = -d;
            hmaj = d % st->major_px == 0;
            hmin = st->minor && d % st->minor_px == 0;
        }
        uint16_t c0, c1, c2;
        if (s->cfg.paper == P_CLASSIC) {
            c0 = s->c_paper;
            c1 = hmaj ? s->c_grid_major : s->c_paper;
            c2 = (hmaj || r % 3 == 0) ? s->c_grid_major : s->c_paper;
        } else {
            c0 = hmaj ? s->c_grid_major : hmin ? s->c_grid_minor : s->c_paper;
            c1 = hmaj ? s->c_grid_major : s->c_grid_minor;
            c2 = s->c_grid_major;
        }
        s->tpl[0][r] = fc_swap(c0);
        s->tpl[1][r] = fc_swap(c1);
        s->tpl[2][r] = fc_swap(c2);
    }
}

static inline const uint16_t *tpl_for(const sismo_t *s, uint32_t abs)
{
    const style_t *st = &STYLES[s->cfg.paper];
    if (abs % st->major_px == 0) {
        return s->tpl[2];
    }
    if (s->cfg.paper == P_CLASSIC) {
        return abs % 4 == 0 ? s->tpl[1] : s->tpl[0];
    }
    if (st->minor && abs % st->minor_px == 0) {
        return s->tpl[1];
    }
    return s->tpl[0];
}

static inline void col_blank(sismo_t *s, int rc, uint32_t abs)
{
    const uint16_t *t = tpl_for(s, abs);
    uint16_t *p = s->ring + rc;
    for (int r = 0; r < BAND_H; r++, p += W) {
        *p = t[r];
    }
}

/* Ink from ya to yb (band rows, floats) on column rc, half width hw, soft at
 * the ends: the pixel is covered by how much of it the stroke overlaps. */
static void col_ink(uint16_t *base, int stride, int rows, float ya, float yb, float hw,
                    uint16_t col, bool swapped)
{
    if (ya > yb) {
        float t = ya; ya = yb; yb = t;
    }
    ya -= hw;
    yb += hw;
    int r0 = (int)floorf(ya), r1 = (int)floorf(yb);
    if (r0 < 0) r0 = 0;
    if (r1 > rows - 1) r1 = rows - 1;
    for (int r = r0; r <= r1; r++) {
        float a = LV_MIN(yb, r + 1.0f) - LV_MAX(ya, (float)r);
        if (a <= 0) {
            continue;
        }
        uint16_t *p = base + r * stride;
        uint16_t c = swapped ? fc_swap(*p) : *p;
        c = fc_mix(c, col, (uint32_t)(a >= 1 ? 255 : a * 255));
        *p = swapped ? fc_swap(c) : c;
    }
}

/* The head column, again: blank paper and every pen's stroke on it. */
static void draw_head(sismo_t *s)
{
    col_blank(s, s->head, s->abs);
    for (int p = 0; p < s->npen; p++) {
        pen_t *pn = &s->pen[p];
        float lo = LV_MIN(pn->prev, pn->lo), hi = LV_MAX(pn->prev, pn->hi);
        col_ink(s->ring + s->head, W, BAND_H, lo, hi, 0.85f, pn->col, true);
    }
}

/* The whole paper blank, with a flat line already written up to the pen, as
 * if it had been running. */
static void paper_reset(sismo_t *s)
{
    for (int x = 0; x < W; x++) {
        int rc = (s->head - PEN_X + x + W) % W;
        col_blank(s, rc, s->abs - PEN_X + x);
        if (x < PEN_X) {
            for (int p = 0; p < s->npen; p++) {
                float y = lane_mid(s, p);
                col_ink(s->ring + rc, W, BAND_H, y, y, 0.85f, s->pen[p].col, true);
            }
        }
    }
    for (int p = 0; p < s->npen; p++) {
        pen_t *pn = &s->pen[p];
        pn->y = pn->lo = pn->hi = pn->prev = lane_mid(s, p);
        pn->v = 0;
    }
    draw_head(s);
}

/* Stamps a mask into the paper just behind the pen: the minute's mark. */
static void stamp(sismo_t *s, const fc_mask_t *m)
{
    if (!m->a) {
        return;
    }
    int r0 = BAND_H - m->h - 2;
    for (int i = 0; i < m->w; i++) {
        int x = PEN_X - 8 - m->w + i;
        int rc = (s->head - PEN_X + x + W) % W;
        for (int j = 0; j < m->h; j++) {
            uint32_t a = m->a[j * m->w + i];
            if (!a || r0 + j < 0) {
                continue;
            }
            uint16_t *p = s->ring + (r0 + j) * W + rc;
            *p = fc_swap(fc_mix(fc_swap(*p), m->color, a));
        }
    }
    /* and a tick at the top edge, as the drum's clock marks the minute */
    int rc = (s->head - 1 + W) % W;
    for (int r = 0; r < 9; r++) {
        uint16_t *p = s->ring + r * W + rc;
        *p = fc_swap(fc_mix(fc_swap(*p), s->c_ink, 200));
    }
}

/* -------------------------------------------------------------------------- */
/* The arm                                                                    */
/* -------------------------------------------------------------------------- */

/* Rows of the screen the arm of pen p covers. */
static void arm_rows(const sismo_t *s, int p, int *y0, int *y1)
{
    float ty = BAND_Y0 + s->pen[p].y;
    float py = BAND_Y0 + lane_mid(s, p);
    float ey = ty + (py - ty) * (float)(W - PEN_X) / (float)(PIVOT_X - PEN_X);
    *y0 = (int)floorf(LV_MIN(ty, ey) - TIP_R - 2);
    *y1 = (int)ceilf(LV_MAX(ty, ey) + TIP_R + 2);
}

/* The arms over one row of the screen, 'row' being its pixels (swapped or
 * not, as it is about to go out). */
static void arm_row(const sismo_t *s, int y, uint16_t *row, bool swap)
{
    bool dark = s->cfg.paper == P_NIGHT;
    uint16_t metal = dark ? fc_hex(0x8A8F96) : fc_hex(0x3A3D42);
    uint16_t shine = dark ? fc_hex(0xD8DCE0) : fc_hex(0x9AA0A8);
    for (int p = 0; p < s->npen; p++) {
        int y0, y1;
        arm_rows(s, p, &y0, &y1);
        if (y < y0 || y > y1) {
            continue;
        }
        float tx = PEN_X + 0.5f, ty = BAND_Y0 + s->pen[p].y;
        float px = PIVOT_X, py = BAND_Y0 + lane_mid(s, p);
        float dx = px - tx, dy = py - ty;
        float len2 = dx * dx + dy * dy;
        float fy = y + 0.5f;
        for (int x = PEN_X - 5; x < W; x++) {
            float fx = x + 0.5f;
            /* the nib */
            float nx = fx - tx, ny = fy - ty;
            float dn = sqrtf(nx * nx + ny * ny);
            uint16_t c = swap ? fc_swap(row[x]) : row[x];
            bool hit = false;
            if (dn < TIP_R + 1) {
                float a = TIP_R + 0.5f - dn;
                c = fc_mix(c, s->pen[p].col, (uint32_t)(LV_CLAMP(0.0f, a, 1.0f) * 255));
                hit = true;
            }
            if (x >= PEN_X + 2) {
                float t = (nx * dx + ny * dy) / len2;
                float qx = nx - t * dx, qy = ny - t * dy;
                float d = sqrtf(qx * qx + qy * qy);
                if (d < ARM_R + 1) {
                    float a = ARM_R + 0.5f - d;
                    c = fc_mix(c, metal, (uint32_t)(LV_CLAMP(0.0f, a, 1.0f) * 255));
                    /* a line of light along its upper edge */
                    float side = qy * (dx > 0 ? 1 : -1);
                    if (side < -0.3f && d > 0.4f && d < ARM_R) {
                        c = fc_mix(c, shine, 110);
                    }
                    hit = true;
                }
            }
            if (hit) {
                row[x] = swap ? fc_swap(c) : c;
            }
        }
    }
}

/* -------------------------------------------------------------------------- */
/* Showing it                                                                 */
/* -------------------------------------------------------------------------- */

/* One row of the screen into 'dst', for the panel (swap) or the canvas. */
static void build_row(const sismo_t *s, int y, uint16_t *dst, bool swap)
{
    if (s->view == V_LIVE && !s->aod && y >= BAND_Y0 && y < BAND_Y1) {
        const uint16_t *src = s->ring + (y - BAND_Y0) * W;
        int base = (s->head - PEN_X + W) % W;     /* ring column at x = 0 */
        int n1 = W - base;
        if (swap) {
            memcpy(dst, src + base, (size_t)n1 * 2);
            memcpy(dst + n1, src, (size_t)base * 2);
        } else {
            for (int x = 0; x < n1; x++) dst[x] = fc_swap(src[base + x]);
            for (int x = 0; x < base; x++) dst[n1 + x] = fc_swap(src[x]);
        }
        arm_row(s, y, dst, swap);
        return;
    }
    if (swap) {
        const uint16_t *src = s->big + y * W;
        for (int x = 0; x < W; x++) dst[x] = fc_swap(src[x]);
    } else if (dst != s->big + y * W) {
        memcpy(dst, s->big + y * W, W * 2);
    }
}

static void sync_canvas(sismo_t *s)
{
    for (int y = 0; y < H; y++) {
        if (s->stale[y]) {
            build_row(s, y, s->big + y * W, false);
            s->stale[y] = 0;
        }
    }
    s->any_stale = false;
}

static void draw_cb(lv_event_t *e)
{
    sismo_t *s = (sismo_t *)lv_event_get_user_data(e);
    if (s && s->any_stale) {
        sync_canvas(s);
    }
}

/* Rows y0..y1-1 to the screen: straight to the panel when nothing is over the
 * face, through the canvas otherwise. */
static void present(sismo_t *s, int y0, int y1)
{
    if (y0 < 0) y0 = 0;
    if (y1 > H) y1 = H;
    if (y0 >= y1) {
        return;
    }
    if (!s->no_blit && aos_watchface_can_blit()) {
        int sy = y0;
        for (; sy < y1; sy += FC_STRIP) {
            int rows = LV_MIN(FC_STRIP, y1 - sy);
            uint16_t *buf = s->strip[s->flip ^= 1];
            for (int r = 0; r < rows; r++) {
                build_row(s, sy + r, buf + r * W, true);
            }
            if (!aos_hal_display_blit(0, sy, W, rows, buf)) {
                break;
            }
            /* only rows the canvas does not hold already go stale */
            for (int r = 0; r < rows; r++) {
                int y = sy + r;
                if (s->view == V_LIVE && !s->aod && y >= BAND_Y0 && y < BAND_Y1) {
                    s->stale[y] = 1;
                    s->any_stale = true;
                }
            }
        }
        if (sy >= y1) {
            return;
        }
        y0 = sy;
    }
    if (s->any_stale) {
        sync_canvas(s);
    }
    for (int y = y0; y < y1; y++) {
        build_row(s, y, s->big + y * W, false);
    }
    lv_area_t area = { 0, y0, W - 1, y1 - 1 };
    lv_obj_invalidate_area(s->canvas, &area);
}

static void present_all(sismo_t *s)
{
    present(s, 0, H);
}

/* -------------------------------------------------------------------------- */
/* Text                                                                       */
/* -------------------------------------------------------------------------- */

static void blend_mask(uint16_t *buf, const fc_mask_t *m)
{
    if (!m->a) {
        return;
    }
    for (int j = 0; j < m->h; j++) {
        int y = m->y + j;
        if (y < 0 || y >= H) {
            continue;
        }
        for (int i = 0; i < m->w; i++) {
            int x = m->x + i;
            uint32_t a = m->a[j * m->w + i];
            if (a && x >= 0 && x < W) {
                uint16_t *p = &buf[y * W + x];
                *p = fc_mix(*p, m->color, a);
            }
        }
    }
}

/* A mask with its left edge at x instead of centred. */
static void mask_at(sismo_t *s, fc_mask_t *m, const char *txt, const lv_font_t *font,
                    float scale, int x, int cy, uint16_t col, int align)
{
    fc_mask_text(m, s->root, txt, font, scale, W / 2, cy, col, false);
    if (m->a) {
        if (align < 0) {
            m->x = (int16_t)x;
        } else if (align > 0) {
            m->x = (int16_t)(x - m->w);
        }
    }
}

static void fmt_steps(char *out, size_t n, uint32_t steps)
{
    if (steps == 1) {
        snprintf(out, n, "%s", _("1 paso"));
    } else {
        snprintf(out, n, _("%u pasos"), (unsigned)steps);
    }
}

static void scale_text(const sismo_t *s, char *out, size_t n)
{
    int mg = s->cfg.scale_mg;
    char num[16];
    snprintf(num, sizeof(num), "%d.%03d", mg / 1000, mg % 1000);
    /* 0.200 -> 0.2, 1.000 -> 1 */
    size_t l = strlen(num);
    while (l > 0 && num[l - 1] == '0') num[--l] = '\0';
    if (l > 0 && num[l - 1] == '.') num[--l] = '\0';
    snprintf(out, n, "\xC2\xB1%s g", num);
}

/* The live view's time, date and legend, made again (all of them: it is once
 * a minute). */
static void make_text(sismo_t *s, const struct tm *now)
{
    char buf[48];
    snprintf(s->last_hhmm, sizeof(s->last_hhmm), "%02d:%02d", now->tm_hour, now->tm_min);
    fc_mask_text(&s->m_time, s->root, s->last_hhmm, aos_font_huge, 2.0f, W / 2, TIME_Y, s->c_ink, false);
    snprintf(buf, sizeof(buf), "%s %d %s", aos_day_name(now->tm_wday), now->tm_mday,
             aos_month_name(now->tm_mon));
    fc_mask_text(&s->m_date, s->root, buf, aos_font_body, 1.0f, W / 2, DATE_Y, s->c_soft, false);
    scale_text(s, buf, sizeof(buf));
    mask_at(s, &s->m_left, buf, aos_font_small, 1.0f, 22, FOOT_Y, s->c_soft, -1);
    fmt_steps(buf, sizeof(buf), s->steps_today);
    mask_at(s, &s->m_right, buf, aos_font_small, 1.0f, W - 22, FOOT_Y, s->c_soft, 1);
}

/* Everything of the live view outside the band, into the canvas. */
static void draw_static(sismo_t *s)
{
    for (int y = 0; y < H; y++) {
        if (y >= BAND_Y0 && y < BAND_Y1) {
            continue;
        }
        uint16_t *r = s->big + y * W;
        for (int x = 0; x < W; x++) r[x] = s->c_paper;
    }
    /* the slot the paper runs through: a line above and below it */
    uint16_t edge = fc_mix(s->c_paper, s->c_ink, 120);
    for (int x = 10; x < W - 10; x++) {
        s->big[(BAND_Y0 - 3) * W + x] = edge;
        s->big[(BAND_Y1 + 2) * W + x] = edge;
    }
    blend_mask(s->big, &s->m_time);
    blend_mask(s->big, &s->m_date);
    blend_mask(s->big, &s->m_left);
    blend_mask(s->big, &s->m_right);
}

/* -------------------------------------------------------------------------- */
/* The day                                                                    */
/* -------------------------------------------------------------------------- */

static int32_t day_key(const struct tm *t)
{
    return (t->tm_year + 1900) * 1000 + t->tm_yday;
}

static void log_save(sismo_t *s)
{
    char *buf = malloc(LOG_N + 48);
    if (!buf) {
        return;
    }
    int n = snprintf(buf, 48, "%ld:%u:%d:", (long)s->log_day, (unsigned)s->log_steps, s->log_bucket);
    for (int i = 0; i < LOG_N; i++) {
        uint8_t v = s->log[i];
        char c;
        if (v == LOG_UNKNOWN) {
            c = '.';
        } else if (v & LOG_EST) {
            int q = ((v & 63) + 2) / 5;                 /* 0..13 */
            c = (char)('p' + (q > 13 ? 13 : q));
        } else {
            c = (char)('0' + (v & 63));
        }
        buf[n + i] = c;
    }
    buf[n + LOG_N] = '\0';
    aos_hal_pref_set_str(PREF_LOG, buf);
    free(buf);
    s->log_dirty = false;
    s->log_saved_ms = up_ms();
}

static void log_fresh(sismo_t *s, int32_t day)
{
    memset(s->log, LOG_UNKNOWN, sizeof(s->log));
    s->log_day = day;
    s->log_steps = 0;
    s->log_bucket = -1;     /* today's steps so far go over the whole morning */
    s->log_dirty = true;
}

static void log_load(sismo_t *s, int32_t day)
{
    log_fresh(s, day);
    s->log_dirty = false;
    char *buf = malloc(LOG_N + 64);
    if (!buf) {
        return;
    }
    if (aos_hal_pref_get_str(PREF_LOG, buf, LOG_N + 64)) {
        long d = 0;
        unsigned st = 0;
        int b = -1, off = 0;
        if (sscanf(buf, "%ld:%u:%d:%n", &d, &st, &b, &off) == 3 && off > 0 &&
            d == day && strlen(buf + off) == LOG_N) {
            for (int i = 0; i < LOG_N; i++) {
                char c = buf[off + i];
                s->log[i] = c == '.' ? LOG_UNKNOWN
                          : c >= 'p' ? (uint8_t)(LOG_EST | LV_MIN(63, (c - 'p') * 5))
                          : (uint8_t)LV_MIN(63, LV_MAX(0, c - '0'));
            }
            s->log_steps = st;
            s->log_bucket = b < -1 ? -1 : b >= LOG_N ? LOG_N - 1 : b;
        }
    }
    free(buf);
}

static inline void log_put(sismo_t *s, int b, uint8_t lvl, bool est)
{
    if (b < 0 || b >= LOG_N) {
        return;
    }
    uint8_t old = s->log[b];
    if (est) {
        /* an estimate never covers what was measured */
        if (old == LOG_UNKNOWN || ((old & LOG_EST) && (old & 63) < lvl)) {
            s->log[b] = (uint8_t)(LOG_EST | lvl);
            s->log_dirty = true;
        }
        return;
    }
    if (old == LOG_UNKNOWN || (old & LOG_EST) || old < lvl) {
        s->log[b] = lvl;
        s->log_dirty = true;
    }
}

/* Steps in a bucket (two minutes) to a level 0..63: a slow walk is ~180. */
static uint8_t steps_level(uint32_t n)
{
    if (!n) {
        return 0;
    }
    uint32_t v = 12 + n / 4;
    return (uint8_t)(v > 63 ? 63 : v);
}

/* The pen's peak in g to a level 0..63, by its logarithm: 0.01 g is ~10,
 * 0.1 g ~33, 1 g 63. */
static uint8_t motion_level(float g)
{
    if (g <= 0.002f) {
        return 0;
    }
    float v = 63.0f * logf(1.0f + g / 0.01f) / logf(101.0f);
    return (uint8_t)(v > 63 ? 63 : v);
}

/* Today's steps into the log: those since the last sample go to the bucket
 * they fell in, or spread over the gap when the face was away. */
static void log_steps(sismo_t *s, const struct tm *now)
{
    int32_t day = day_key(now);
    int b = (now->tm_hour * 60 + now->tm_min) / LOG_MIN;
    if (day != s->log_day) {
        if (s->log_dirty) {
            log_save(s);
        }
        log_fresh(s, day);
    }
    aos_steps_info_t st;
    if (!aos_hal_steps_get(&st) || !st.day_known) {
        return;
    }
    s->steps_today = s->demo ? 6214 : st.today;
    if (st.today < s->log_steps) {
        s->log_steps = st.today;        /* reset by hand: start from here */
    }
    uint32_t got = st.today - s->log_steps;
    if (s->log_bucket == b) {
        /* the same two minutes: they add up */
        s->bucket_steps += got;
        log_put(s, b, steps_level(s->bucket_steps), false);
    } else if (s->log_bucket >= 0 && b > s->log_bucket && b - s->log_bucket <= 2) {
        /* the next bucket, or the one after: the face was watching */
        int span = b - s->log_bucket;
        for (int i = s->log_bucket + 1; i <= b; i++) {
            log_put(s, i, steps_level(got / (uint32_t)span), false);
        }
        s->bucket_steps = got / (uint32_t)span;
    } else if (b >= 0) {
        /* a gap (or the first sample of the day): its steps spread evenly
         * over it, as an estimate */
        int from = s->log_bucket + 1;
        if (from > b) {
            from = b;
        }
        uint32_t each = got / (uint32_t)(b - from + 1);
        for (int i = from; i <= b; i++) {
            log_put(s, i, steps_level(each), true);
        }
        s->bucket_steps = 0;
    }
    s->log_steps = st.today;
    s->log_bucket = b;
}

/* The level of minute m of the day, 0..1, or <0 when unknown; *est when it
 * was spread over a gap. Linear between the buckets' middles. */
static float day_level(const sismo_t *s, float m, bool *est)
{
    float fb = m / LOG_MIN - 0.5f;
    int b0 = (int)floorf(fb);
    float t = fb - b0;
    int b1 = b0 + 1;
    if (b0 < 0) b0 = 0;
    if (b1 > LOG_N - 1) b1 = LOG_N - 1;
    uint8_t v0 = s->log[b0], v1 = s->log[b1];
    uint8_t vn = t < 0.5f ? v0 : v1;
    if (vn == LOG_UNKNOWN) {
        return -1;
    }
    *est = (vn & LOG_EST) != 0;
    float a = v0 == LOG_UNKNOWN ? (v1 & 63) : (v0 & 63);
    float c = v1 == LOG_UNKNOWN ? (v0 & 63) : (v1 & 63);
    return (a + (c - a) * t) / 63.0f;
}

/* A seismogram's wiggle: quick, uneven, always between -1 and 1. */
static float wiggle(int x, int h)
{
    float a = sinf(x * 2.31f + h * 1.7f);
    float b = sinf(x * 5.13f + h * 0.37f);
    float c = sinf(x * 0.83f + h * 2.9f);
    return a * 0.5f + b * 0.32f + c * 0.18f;
}

static void draw_day(sismo_t *s)
{
    struct tm now;
    time_now(&now);
    for (int i = 0; i < W * H; i++) s->big[i] = s->c_paper;

    const style_t *st = &STYLES[s->cfg.paper];
    uint16_t pal[4] = { s->c_ink, fc_hex(st->pal[0]), fc_hex(st->pal[1]), fc_hex(st->pal[2]) };
    uint16_t faint = fc_mix(s->c_paper, s->c_ink, 50);
    uint16_t grid = s->c_grid_major;
    char buf[64], steps[32];
    fc_mask_t m = { 0 };

    /* the header: the day and its steps */
    fmt_steps(steps, sizeof(steps), s->steps_today);
    snprintf(buf, sizeof(buf), "%s %d %s  \xC2\xB7  %s", aos_day_name(now.tm_wday), now.tm_mday,
             aos_month_name(now.tm_mon), steps);
    fc_mask_text(&m, s->root, buf, aos_font_body, 1.0f, W / 2, 36, s->c_ink, false);
    blend_mask(s->big, &m);

    /* the minutes along the top, and their faint lines down the sheet */
    for (int k = 0; k <= 6; k++) {
        int x = DAY_X0 + (DAY_X1 - DAY_X0) * k / 6;
        if (k < 6) {
            snprintf(buf, sizeof(buf), "%d", k * 10);
            fc_mask_text(&m, s->root, buf, aos_font_small, 0.9f, x, 66, s->c_soft, false);
            blend_mask(s->big, &m);
        }
        for (int y = 78; y < (int)(DAY_Y0 + 23 * DAY_DY + 10); y += 3) {
            s->big[y * W + x] = grid;
        }
    }

    int now_m = now.tm_hour * 60 + now.tm_min;
    float span = (float)(DAY_X1 - DAY_X0);
    for (int h = 0; h < 24; h++) {
        float yc = DAY_Y0 + h * DAY_DY;
        if (h % 3 == 0) {
            snprintf(buf, sizeof(buf), "%02d", h);
            fc_mask_text(&m, s->root, buf, aos_font_small, 0.9f, 24, (int)yc, s->c_soft, false);
            blend_mask(s->big, &m);
        }
        uint16_t col = pal[h % 4];
        uint16_t pale = fc_mix(s->c_paper, col, 105);
        float prev = yc;
        bool have_prev = false;
        for (int x = DAY_X0; x < DAY_X1; x++) {
            float mm = h * 60 + (x - DAY_X0) * 60.0f / span;
            if (mm > now_m + 0.5f) {
                break;
            }
            bool est = false;
            float lv = day_level(s, mm, &est);
            if (lv < 0) {
                /* no record: a dotted line where the trace would be */
                if (x % 3 == 0) {
                    s->big[(int)yc * W + x] = faint;
                }
                have_prev = false;
                continue;
            }
            float amp = 0.5f + lv * 13.0f;
            float y = yc + amp * wiggle(x, h);
            float from = have_prev ? prev : y;
            col_ink(s->big + x, W, H, from, y, 0.55f, est ? pale : col, false);
            prev = y;
            have_prev = true;
        }
        /* the pen where the day is now */
        if (h == now.tm_hour) {
            float x = DAY_X0 + (now.tm_min + 0.5f) * span / 60.0f;
            for (int yy = (int)yc - 5; yy <= (int)yc + 5; yy++) {
                for (int xx = (int)x - 5; xx <= (int)x + 5; xx++) {
                    float d = sqrtf((xx + 0.5f - x) * (xx + 0.5f - x) + (yy + 0.5f - yc) * (yy + 0.5f - yc));
                    float a = 3.6f - d;
                    if (a > 0 && xx >= 0 && xx < W && yy >= 0 && yy < H) {
                        uint16_t *p = &s->big[yy * W + xx];
                        *p = fc_mix(*p, s->c_ink, (uint32_t)(LV_MIN(1.0f, a) * 255));
                    }
                }
            }
        }
    }
    fc_mask_free(&m);
    s->day_drawn_bucket = now_m / LOG_MIN;
}

/* -------------------------------------------------------------------------- */
/* Dimmed                                                                     */
/* -------------------------------------------------------------------------- */

static void draw_aod(sismo_t *s)
{
    memset(s->big, 0, (size_t)W * H * 2);
    struct tm now;
    time_now(&now);
    char buf[16];
    snprintf(buf, sizeof(buf), "%02d:%02d", now.tm_hour, now.tm_min);
    fc_mask_t m = { 0 };
    fc_mask_text(&m, s->root, buf, aos_font_huge, 2.0f, W / 2, H / 2 - 20, fc_hex(0x8C8C8C), false);
    blend_mask(s->big, &m);
    fc_mask_free(&m);
    /* the pen at rest: one faint line */
    uint16_t line = fc_hex(0x2A2A2A);
    int y = H / 2 + 50;
    for (int x = 60; x < W - 60; x++) {
        s->big[y * W + x] = line;
    }
    snprintf(s->last_hhmm, sizeof(s->last_hhmm), "%s", buf);
}

/* -------------------------------------------------------------------------- */
/* Views                                                                      */
/* -------------------------------------------------------------------------- */

static void show_view(sismo_t *s, int view)
{
    s->view = view;
    s->view_ms = up_ms();
    if (view == V_DAY) {
        draw_day(s);
    } else {
        draw_static(s);
        s->shown_ms = up_ms();
    }
    memset(s->stale, 0, sizeof(s->stale));
    s->any_stale = false;
    s->dirty0 = H;
    s->dirty1 = 0;
    present_all(s);
}

static void apply_cfg(sismo_t *s)
{
    make_colours(s);
    make_templates(s);
    paper_reset(s);
    struct tm now;
    time_now(&now);
    make_text(s, &now);
}

/* -------------------------------------------------------------------------- */
/* The pen                                                                    */
/* -------------------------------------------------------------------------- */

/* A made-up quake every 9 s, for the simulator, whose accelerometer only
 * moves with the mouse. */
static float demo_signal(sismo_t *s, int axis, float dt)
{
    s->demo_t += axis == 0 ? dt : 0;
    float t = fmodf(s->demo_t, 9.0f);
    float env = t < 0.4f ? t / 0.4f : expf(-(t - 0.4f) * 0.9f);
    float n = (fc_randf(&s->seed) - 0.5f) * 0.012f;
    float q = env * (sinf(s->demo_t * 17.0f + axis) * 0.6f + (fc_randf(&s->seed) - 0.5f) * 0.9f);
    return n + q * 0.22f;
}

/* tanh, which the firmware does not lend */
static inline float soft(float x)
{
    if (x > 9) return 1;
    if (x < -9) return -1;
    return 1.0f - 2.0f / (expf(2 * x) + 1.0f);
}

static void mark_dirty(sismo_t *s, int y0, int y1)
{
    if (y0 < s->dirty0) s->dirty0 = y0;
    if (y1 > s->dirty1) s->dirty1 = y1;
}

static void frame(void *ctx, uint32_t dt_ms)
{
    sismo_t *s = ctx;
    if (!s || s->aod) {
        return;
    }
    uint32_t now = up_ms();
    if (s->view == V_DAY) {
        if (now - s->view_ms > BACK_MS && !s->down) {
            show_view(s, V_LIVE);
        }
        return;
    }
    float dt = LV_CLAMP(0.005f, dt_ms / 1000.0f, 0.2f);

    /* the signal: the accelerometer with gravity taken out */
    float g[3];
    if (!aos_watchface_gravity(&g[0], &g[1], &g[2])) {
        g[0] = 0; g[1] = 1; g[2] = 0;
    }
    if (!s->lp_primed) {
        memcpy(s->lp, g, sizeof(s->lp));
        s->lp_primed = true;
    }
    float k = 1.0f - expf(-dt / 0.7f);
    float hp[3];
    for (int i = 0; i < 3; i++) {
        s->lp[i] += (g[i] - s->lp[i]) * k;
        hp[i] = g[i] - s->lp[i];
        if (s->demo) {
            hp[i] += demo_signal(s, i, dt);
        }
    }
    float sig[3];
    float peak = 0;
    if (s->npen == 1) {
        /* along gravity (a step, a bounce) and across the screen (a sway) */
        float l = sqrtf(s->lp[0] * s->lp[0] + s->lp[1] * s->lp[1] + s->lp[2] * s->lp[2]);
        float vert = l > 0.3f ? (hp[0] * s->lp[0] + hp[1] * s->lp[1] + hp[2] * s->lp[2]) / l : hp[1];
        sig[0] = vert + 0.6f * hp[0];
        peak = fabsf(sig[0]);
    } else {
        for (int i = 0; i < 3; i++) {
            sig[i] = hp[i];
            peak = LV_MAX(peak, fabsf(hp[i]));
        }
    }
    if (peak > s->peak_g) {
        s->peak_g = peak;
    }

    /* the pens: a damped spring after the signal, in small steps, keeping
     * what each one covered for the column under it */
    float fs = s->cfg.scale_mg / 1000.0f;
    float amp = lane_amp(s);
    const float kk = 250.0f, damp = 8.0f;
    int sub = (int)(dt / 0.008f) + 1;
    if (sub > MAX_SUB) {
        sub = MAX_SUB;
    }
    float h = dt / sub;
    float smp[3][MAX_SUB];
    int old0 = H, old1 = 0;
    bool moving = false;
    for (int p = 0; p < s->npen; p++) {
        int a0, a1;
        arm_rows(s, p, &a0, &a1);
        old0 = LV_MIN(old0, a0);
        old1 = LV_MAX(old1, a1);
        pen_t *pn = &s->pen[p];
        float mid = lane_mid(s, p);
        float target = mid - amp * soft(sig[p] / fs);
        for (int i = 0; i < sub; i++) {
            pn->v += (kk * (target - pn->y) - damp * pn->v) * h;
            pn->y += pn->v * h;
            pn->y = LV_CLAMP(mid - amp - 4, pn->y, mid + amp + 4);
            smp[p][i] = pn->y;
        }
        if (fabsf(pn->y - mid) > 1.5f || fabsf(pn->v) > 8.0f) {
            moving = true;
        }
    }
    if (moving) {
        s->still_ms = now;
    }

    /* the paper runs: n columns this frame. The pen's samples go to the
     * column that was under it when each was taken: column 0 is the one under
     * the pen now, n the one that will be when the frame ends. */
    s->run_acc += s->cfg.speed * dt;
    int n = (int)s->run_acc;
    s->run_acc -= n;
    if (n > 40) {
        n = 40;
    }
    float last[3];
    for (int p = 0; p < s->npen; p++) {
        last[p] = smp[p][0];
    }
    int ks = 0;
    for (int j = 0; j <= n; j++) {
        if (j > 0) {
            s->head = (s->head + 1) % W;
            s->abs++;
            /* the column that went off the left edge comes in at the right,
             * blank */
            col_blank(s, (s->head - PEN_X - 1 + W) % W, s->abs + (W - 1 - PEN_X));
            for (int p = 0; p < s->npen; p++) {
                s->pen[p].prev = last[p];
                s->pen[p].lo = 1e9f;
                s->pen[p].hi = -1e9f;
            }
        }
        for (; ks < sub && ((ks + 1) * n) / sub == j; ks++) {
            for (int p = 0; p < s->npen; p++) {
                pen_t *pn = &s->pen[p];
                pn->lo = LV_MIN(pn->lo, smp[p][ks]);
                pn->hi = LV_MAX(pn->hi, smp[p][ks]);
                last[p] = smp[p][ks];
            }
        }
        for (int p = 0; p < s->npen; p++) {
            if (s->pen[p].lo > s->pen[p].hi) {
                s->pen[p].lo = s->pen[p].hi = s->pen[p].prev;
            }
        }
        draw_head(s);
    }
    if (n > 0) {
        mark_dirty(s, BAND_Y0, BAND_Y1);
    } else {
        int y0 = BAND_Y0 + BAND_H, y1 = BAND_Y0;
        for (int p = 0; p < s->npen; p++) {
            pen_t *pn = &s->pen[p];
            y0 = LV_MIN(y0, BAND_Y0 + (int)floorf(LV_MIN(pn->prev, pn->lo)) - 2);
            y1 = LV_MAX(y1, BAND_Y0 + (int)ceilf(LV_MAX(pn->prev, pn->hi)) + 2);
        }
        mark_dirty(s, y0, y1);
    }
    int new0 = H, new1 = 0;
    for (int p = 0; p < s->npen; p++) {
        int a0, a1;
        arm_rows(s, p, &a0, &a1);
        new0 = LV_MIN(new0, a0);
        new1 = LV_MAX(new1, a1);
    }
    if (new0 != old0 || new1 != old1 || moving) {
        mark_dirty(s, LV_MIN(old0, new0), LV_MAX(old1, new1) + 1);
    }

    /* show it: every frame while the pen moves, 5 times a second when the
     * watch lies still */
    bool still = now - s->still_ms > 2000;
    if (s->dirty1 > s->dirty0 && (!still || now - s->shown_ms >= STILL_MS)) {
        present(s, LV_MAX(s->dirty0, BAND_Y0 - 8), LV_MIN(s->dirty1, BAND_Y1 + 8));
        s->dirty0 = H;
        s->dirty1 = 0;
        s->shown_ms = now;
    }
}

/* -------------------------------------------------------------------------- */
/* The face                                                                   */
/* -------------------------------------------------------------------------- */

static void *create(lv_obj_t *root)
{
    sismo_t *s = lv_malloc(sizeof(sismo_t));
    if (!s) {
        return NULL;
    }
    memset(s, 0, sizeof(*s));
    s->root = root;
    s->big = calloc((size_t)W * H, 2);
    s->ring = calloc((size_t)W * BAND_H, 2);
    for (int t = 0; t < 3; t++) {
        s->tpl[t] = calloc(BAND_H, 2);
    }
    if (!s->big || !s->ring || !s->tpl[0] || !s->tpl[1] || !s->tpl[2]) {
        free(s->big);
        free(s->ring);
        for (int t = 0; t < 3; t++) free(s->tpl[t]);
        lv_free(s);
        return NULL;
    }
#ifndef AOS_SIM_BUILTIN
    for (int i = 0; i < 2; i++) {
        s->strip[i] = heap_caps_malloc(W * FC_STRIP * 2, MALLOC_CAP_SPIRAM);
    }
    if (!s->strip[0] || !s->strip[1]) {
        heap_caps_free(s->strip[0]);
        heap_caps_free(s->strip[1]);
        s->strip[0] = s->strip[1] = NULL;
        s->no_blit = true;
    }
#else
    s->no_blit = true;
#endif
    s->canvas = lv_canvas_create(root);
    lv_canvas_set_buffer(s->canvas, s->big, W, H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_size(s->canvas, W, H);
    lv_obj_set_pos(s->canvas, 0, 0);
    lv_obj_remove_flag(s->canvas, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s->canvas, draw_cb, LV_EVENT_DRAW_MAIN_BEGIN, s);

    s->seed = 0x5151A77u ^ up_ms();
    s->head = PEN_X;
    s->abs = 100000;
    s->last_min = -1;
    s->day_drawn_bucket = -1;
    s->dirty0 = H;
    s->still_ms = up_ms();
    const char *dm = getenv("SISMO_DEMO");
    s->demo = dm && *dm && *dm != '0';
    const char *fh = getenv("SISMO_HORA");
    s_fake_hour = fh ? atoi(fh) % 24 : -1;

    struct tm now;
    time_now(&now);
    log_load(s, day_key(&now));
    s->log_saved_ms = up_ms();
    if (s->demo) {
        /* a made-up day: asleep, a walk to work, a desk, lunch, a run */
        int nb = (now.tm_hour * 60 + now.tm_min) / LOG_MIN;
        for (int b = 0; b <= nb && b < LOG_N; b++) {
            float hr = b * LOG_MIN / 60.0f;
            float v = 2 + 3 * fc_randf(&s->seed);
            if (hr < 7) v = fc_randf(&s->seed) < 0.03f ? 12 : 1;
            else if (hr < 8.6f) v = 20 + 40 * fc_randf(&s->seed);
            else if (hr < 12.8f) v = 4 + 10 * fc_randf(&s->seed);
            else if (hr < 13.6f) v = 45 + 15 * fc_randf(&s->seed);
            else if (hr < 18.5f) v = 3 + 12 * fc_randf(&s->seed);
            else if (hr < 19.4f) v = 58 + 5 * fc_randf(&s->seed);
            else v = 6 + 14 * fc_randf(&s->seed);
            s->log[b] = (uint8_t)LV_MIN(63, (int)v) | ((hr > 10 && hr < 11.5f) ? LOG_EST : 0);
        }
        for (int b = 0; b < 40; b++) s->log[b + 30] = LOG_UNKNOWN;
    }
    log_steps(s, &now);

    cfg_load(s);
    s->cfg_ms = up_ms();
    apply_cfg(s);
    s->last_min = now.tm_min;
    const char *v = getenv("SISMO_VIEW");
    show_view(s, v && strcmp(v, "dia") == 0 ? V_DAY : V_LIVE);
    return s;
}

static void refresh(void *ctx, const struct tm *now_real)
{
    sismo_t *s = ctx;
    if (!s) {
        return;
    }
    struct tm tt = *now_real;
    if (s_fake_hour >= 0) {
        tt.tm_hour = s_fake_hour;
    }
    const struct tm *now = &tt;
    uint32_t up = up_ms();

    /* the day's log: the steps every 20 s (and each minute dimmed), the pen's
     * peak into the bucket it was in */
    if (up - s->steps_ms > 20000 || s->aod || now->tm_min != s->last_min) {
        s->steps_ms = up;
        log_steps(s, now);
    }
    if (s->peak_g > 0 && !s->aod) {
        int b = (now->tm_hour * 60 + now->tm_min) / LOG_MIN;
        log_put(s, b, motion_level(s->peak_g), false);
        s->peak_g = 0;
    }
    if (s->log_dirty && up - s->log_saved_ms > SAVE_MS) {
        log_save(s);
    }

    if (s->aod) {
        char hhmm[16];
        snprintf(hhmm, sizeof(hhmm), "%02d:%02d", now->tm_hour, now->tm_min);
        if (strcmp(hhmm, s->last_hhmm) != 0) {
            draw_aod(s);
            present_all(s);
        }
        s->last_min = now->tm_min;
        return;
    }

    if (up - s->cfg_ms > 10000) {
        s->cfg_ms = up;
        if (cfg_load(s)) {
            apply_cfg(s);
            show_view(s, s->view);
            s->last_min = now->tm_min;
            return;
        }
    }

    if (now->tm_min != s->last_min) {
        bool first = s->last_min < 0;
        s->last_min = now->tm_min;
        make_text(s, now);
        if (!first) {
            /* the minute's mark, in the paper behind the pen */
            char buf[16];
            fc_mask_t m = { 0 };
            snprintf(buf, sizeof(buf), "%02d:%02d", now->tm_hour, now->tm_min);
            fc_mask_text(&m, s->root, buf, aos_font_small, 0.85f, 0, 0, s->c_soft, false);
            stamp(s, &m);
            fc_mask_free(&m);
            mark_dirty(s, BAND_Y0, BAND_Y1);
        }
        if (s->view == V_LIVE) {
            draw_static(s);
            present(s, 0, BAND_Y0);
            present(s, BAND_Y1, H);
        }
    }
    if (s->view == V_DAY) {
        int b = (now->tm_hour * 60 + now->tm_min) / LOG_MIN;
        if (b != s->day_drawn_bucket) {
            draw_day(s);
            present_all(s);
        }
    }
}

static void set_aod(void *ctx, bool aod)
{
    sismo_t *s = ctx;
    if (!s || s->aod == aod) {
        return;
    }
    s->aod = aod;
    s->down = false;
    if (aod) {
        if (s->log_dirty && up_ms() - s->log_saved_ms > DIM_SAVE_MS) {
            log_save(s);
        }
        draw_aod(s);
        memset(s->stale, 0, sizeof(s->stale));
        s->any_stale = false;
        present_all(s);
        return;
    }
    s->cfg_ms = up_ms();
    s->lit_ms = up_ms();
    if (cfg_load(s)) {
        make_colours(s);
        make_templates(s);
        paper_reset(s);
    }
    struct tm now;
    time_now(&now);
    s->last_min = now.tm_min;
    log_steps(s, &now);
    make_text(s, &now);
    s->still_ms = up_ms();
    s->lp_primed = false;
    show_view(s, V_LIVE);
}

/* A swipe sideways turns between the paper and the day; so does a tap. The
 * swipes up and down stay the system's (the launcher, the control centre). */
static bool touch(void *ctx, aos_face_touch_t what, int x, int y)
{
    sismo_t *s = ctx;
    if (!s || s->aod) {
        return false;
    }
    bool waking = up_ms() - s->lit_ms < WAKE_MS;
    switch (what) {
    case AOS_FACE_TOUCH_PRESS:
        s->down = true;
        s->tx0 = s->tx = (int16_t)x;
        s->ty0 = s->ty = (int16_t)y;
        return false;
    case AOS_FACE_TOUCH_MOVE:
        s->tx = (int16_t)x;
        s->ty = (int16_t)y;
        return false;
    case AOS_FACE_TOUCH_RELEASE: {
        if (!s->down) {
            return false;
        }
        s->down = false;
        int dx = s->tx - s->tx0, dy = s->ty - s->ty0;
        /* LVGL takes a swipe as a gesture after ~30 px and the release
         * comes then: the finger may not have gone much further */
        if (!waking && abs(dx) > 24 && 2 * abs(dx) > 3 * abs(dy)) {
            show_view(s, s->view == V_LIVE ? V_DAY : V_LIVE);
            return true;
        }
        return false;
    }
    case AOS_FACE_TOUCH_TAP:
        if (waking) {
            return false;
        }
        show_view(s, s->view == V_LIVE ? V_DAY : V_LIVE);
        return true;
    default:
        return false;
    }
}

static void destroy(void *ctx)
{
    sismo_t *s = ctx;
    if (!s) {
        return;
    }
    if (s->log_dirty) {
        log_save(s);
    }
    fc_mask_free(&s->m_time);
    fc_mask_free(&s->m_date);
    fc_mask_free(&s->m_left);
    fc_mask_free(&s->m_right);
#ifndef AOS_SIM_BUILTIN
    if (s->strip[0]) {
        /* the last strip may still be on its way to the panel */
        uint32_t t0 = up_ms();
        while (up_ms() - t0 < 3) {
        }
        heap_caps_free(s->strip[0]);
        heap_caps_free(s->strip[1]);
    }
#endif
    /* the canvas goes with the root; its buffer is ours */
    free(s->big);
    free(s->ring);
    for (int t = 0; t < 3; t++) free(s->tpl[t]);
    lv_free(s);
}

static bool sismo_get(aos_watchface_t *face)
{
    face->id       = FACE_ID;
    face->name     = N_("Sismógrafo");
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

AOS_FACE_ENTRY(sismo_get);
