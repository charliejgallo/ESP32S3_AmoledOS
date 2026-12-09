/*
 * AmoledOS - Agujas: the time written by twenty-four small clocks.
 *
 * A grid of 4x6 round clocks, 72 px each, each with two hands. Every digit is
 * 2x3 of them, and their hands are its strokes: a corner is two hands at a
 * right angle, a straight stretch two hands in line, the end of a stroke two
 * hands on top of each other. The hours fill the top three rows, the minutes
 * the bottom three. A clock a digit does not use is "free": its hands hang
 * with gravity, and swing when the watch moves.
 *
 * When the minute changes every hand turns at once to its new place, in one
 * of a few choreographies (a wave, all together, a swirl, at random); on the
 * hour, the swirl. A shake undoes the time and lets it fall back; a tap
 * writes the date for a few seconds, the day above and the month below.
 *
 * Drawing, at full resolution, in PSRAM: the dial is the same for every
 * clock, so it is drawn once into a tile (74x74); a clock that changed is
 * that tile copied into the canvas and its two hands drawn over it, with
 * soft edges. Only the clocks that moved are drawn, and only their rows
 * presented: straight to the panel when nothing is over the face, through
 * LVGL otherwise. Between minutes nothing moves and nothing is drawn, unless
 * the seconds are on (a dot that steps round the rim of every clock, once a
 * second: a few rows) or a free clock is swinging.
 *
 * Dimmed: no dials, the hands thinner and grey, the free clocks empty; the
 * new time drawn once a minute, without the dance.
 *
 * Settings: face_agujas.cfg beside the face, key=value lines written by its
 * page in the portal (agujas, esfera, baile, segundos, cuelgan, sacudir).
 * Read when the face is made, when the screen lights, and every 10 s while
 * it is lit.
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

#define FACE_ID     "face.agujas"
#define CFG_FILE    "face_agujas.cfg"
#define FRAME_MS    33

#define W           FC_W
#define H           FC_H
#define COLS        4
#define ROWS        6
#define NCLK        (COLS * ROWS)
#define NHAND       (2 * NCLK)
#define CELL        74              /* a clock's square; the dial is 71 across */
#define GX          ((W - COLS * CELL) / 2)     /* 36 */
#define GY          ((H - ROWS * CELL) / 2)     /* 2 */
#define DIAL_R      35.5f
#define RIM_R       34.6f
#define HAND_END    34.0f           /* the round tip reaches the rim */
#define HAND_HW     3.6f            /* half the hand's width, lit */
#define AOD_HW      2.4f            /* ... dimmed */
#define DOT_RAD     29.5f           /* the seconds' dot, from the centre */
#define DOT_R       2.6f

#define MAXDIRTY    80

/* directions, degrees clockwise from 12 o'clock */
#define U   0
#define R   90
#define D   180
#define L   270
#define X   (-1)                    /* a free clock */
#define IDLE_ANG    225.0f          /* where a free clock points with no gravity */
#define FREE_LVL    0.38f           /* a free clock's hands, against the dial */

/* The ten digits, six clocks each (top left, top right, middle left, ...),
 * two hands each. Two hands cannot make a T: where a stroke would need three
 * (the middle of a 3, a 6, an 8, a 9) it stops at the edge of the clock. */
static const int16_t DIGITS[10][6][2] = {
    { {R, D}, {L, D}, {U, D}, {U, D}, {U, R}, {U, L} },     /* 0 */
    { {X, X}, {D, D}, {X, X}, {U, D}, {X, X}, {U, U} },     /* 1 */
    { {R, R}, {L, D}, {R, D}, {U, L}, {U, R}, {L, L} },     /* 2 */
    { {R, R}, {L, D}, {R, R}, {U, D}, {R, R}, {U, L} },     /* 3 */
    { {D, D}, {D, D}, {U, R}, {U, D}, {X, X}, {U, U} },     /* 4 */
    { {R, D}, {L, L}, {U, R}, {L, D}, {R, R}, {U, L} },     /* 5 */
    { {R, D}, {L, L}, {U, D}, {L, D}, {U, R}, {U, L} },     /* 6 */
    { {R, R}, {L, D}, {X, X}, {U, D}, {X, X}, {U, U} },     /* 7 */
    { {R, D}, {L, D}, {U, R}, {U, L}, {U, R}, {U, L} },     /* 8 */
    { {R, D}, {L, D}, {U, R}, {U, D}, {R, R}, {U, L} },     /* 9 */
};

enum { DIAL_DARK = 0, DIAL_RING, DIAL_NONE, DIAL_WHITE };
enum { CH_MIXED = 0, CH_WAVE, CH_TOGETHER, CH_SWIRL, CH_SCATTER, CH_DIZZY };
enum { EASE_SOFT = 0, EASE_BACK, EASE_OUT };

typedef struct {
    uint32_t hands;                 /* RGB */
    int      dial;
    int      choreo;
    bool     seconds;
    bool     hang;                  /* free clocks hang with gravity */
    bool     shake;                 /* a shake undoes the time */
} cfg_t;

typedef struct {
    uint16_t t0, dur;               /* ms from the start of the dance */
    float    from, to;              /* degrees, not wrapped: to - from is the turn */
    uint8_t  ease;
} seg_t;

typedef struct {
    seg_t   s[3];
    uint8_t n;
} plan_t;

typedef struct {
    lv_obj_t  *root;
    lv_obj_t  *canvas;
    uint16_t  *big;                 /* the canvas, 368x448 RGB565 */
    uint16_t  *tile;                /* one dial, CELL x CELL */
    uint16_t  *strip[2];            /* rows on their way to the panel, big-endian */
    uint8_t    flip;
    bool       no_blit;
    bool       aod;

    cfg_t      cfg;
    char       cfg_sig[192];
    uint32_t   cfg_ms;

    /* the hands: where they are, and where each clock was last drawn */
    float      ang[NHAND];
    float      drawn[NHAND];
    int16_t    dot_drawn[NCLK];     /* the seconds' dot as drawn, -1 none */
    bool       free_clk[NCLK];      /* no stroke of the digit on it */
    /* how bright a clock's hands are: 1 on a digit, FREE_LVL free, so a free
     * clock hanging straight down is not read as a stroke; it fades from
     * one to the other along the dance */
    float      lvl[NCLK], lvl_from[NCLK], lvl_to[NCLK], lvl_drawn[NCLK];
    uint16_t   face_col;            /* the dial's colour, what a dim hand fades to */
    float      vel[NHAND];          /* a free hand's swing, rad/s */
    bool       swinging;

    /* the dance */
    plan_t     plan[NHAND];
    bool       dancing;
    uint32_t   t;                   /* ms since the face was made */
    uint32_t   dance_t0, dance_len;
    int        last_choreo;
    uint32_t   rng;

    /* what is shown */
    int        shown_hm;            /* hour * 100 + minute, -1 nothing yet */
    bool       date;                /* the date is up */
    uint32_t   date_until;
    int        sec;

    /* the accelerometer */
    uint32_t   imu_acc;
    float      gx, gy, gz;          /* raw, the last reading */
    float      lgx, lgy;            /* low-passed, for hanging */
    bool       imu_primed;
    float      shake_score;
    uint32_t   shake_quiet_until;

    /* what changed since the last present, in screen pixels */
    lv_area_t  dirty[MAXDIRTY];
    int        ndirty;

#ifdef AOS_SIM_BUILTIN
    int        sim_base;            /* AGUJAS_HORA: minutes of the day at t = 0 */
    uint32_t   sim_demo;            /* AGUJAS_DEMO: a new minute this many ms in */
    const char *sim_dump;           /* AGUJAS_DUMP: a frame to this folder every 100 ms */
    bool       sim_bench;           /* AGUJAS_BENCH: what a frame of the dance costs */
    uint32_t   b_frames, b_clocks, b_px, b_rows;
    uint32_t   sim_dump_t;
    int        sim_dump_n;
#endif
} ag_t;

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
    c->hands = 0xFFFFFF;
    c->dial = DIAL_DARK;
    c->choreo = CH_MIXED;
    c->seconds = false;
    c->hang = true;
    c->shake = true;
}

/* Returns whether the file differs from the one read last time. */
static bool cfg_load(ag_t *g)
{
    char path[128], txt[192];
    cfg_path(path, sizeof(path));
    txt[0] = '\0';
    FILE *f = fopen(path, "r");
    if (f) {
        size_t got = fread(txt, 1, sizeof(txt) - 1, f);
        fclose(f);
        txt[got] = '\0';
    }
    if (g->cfg_sig[0] && strcmp(txt[0] ? txt : "-", g->cfg_sig) == 0) {
        return false;
    }
    snprintf(g->cfg_sig, sizeof(g->cfg_sig), "%s", txt[0] ? txt : "-");

    cfg_t *c = &g->cfg;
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
            if (strcmp(k, "agujas") == 0) {
                const char *h = *v == '#' ? v + 1 : v;
                char *end;
                unsigned long x = strtoul(h, &end, 16);
                if (end - h == 6) {
                    c->hands = (uint32_t)x;
                }
            } else if (strcmp(k, "esfera") == 0) {
                c->dial = strcmp(v, "contorno") == 0 ? DIAL_RING
                        : strcmp(v, "nada") == 0 ? DIAL_NONE
                        : strcmp(v, "blanca") == 0 ? DIAL_WHITE : DIAL_DARK;
            } else if (strcmp(k, "baile") == 0) {
                c->choreo = strcmp(v, "ola") == 0 ? CH_WAVE
                          : strcmp(v, "juntas") == 0 ? CH_TOGETHER
                          : strcmp(v, "remolino") == 0 ? CH_SWIRL
                          : strcmp(v, "azar") == 0 ? CH_SCATTER : CH_MIXED;
            } else if (strcmp(k, "segundos") == 0) {
                c->seconds = atoi(v) != 0;
            } else if (strcmp(k, "cuelgan") == 0) {
                c->hang = atoi(v) != 0;
            } else if (strcmp(k, "sacudir") == 0) {
                c->shake = atoi(v) != 0;
            }
        }
        line = next;
    }
    return true;
}

/* -------------------------------------------------------------------------- */
/* Time                                                                       */
/* -------------------------------------------------------------------------- */

static void now_tm(ag_t *g, struct tm *out)
{
    aos_hal_time_now(out);
#ifdef AOS_SIM_BUILTIN
    if (g->sim_base >= 0) {
        /* a fixed time to look at, which then runs; AGUJAS_DEMO turns the
         * minute at that moment instead of at the clock's */
        uint32_t s = g->t / 1000;
        int m = g->sim_base;
        if (g->sim_demo && g->t >= g->sim_demo) {
            m++;
            s = (g->t - g->sim_demo) / 1000;
        } else if (!g->sim_demo) {
            m += (int)(s / 60);
            s %= 60;
        }
        out->tm_hour = (m / 60) % 24;
        out->tm_min = m % 60;
        out->tm_sec = (int)(s % 60);
    }
#else
    (void)g;
#endif
}

/* -------------------------------------------------------------------------- */
/* Drawing                                                                    */
/* -------------------------------------------------------------------------- */

static inline float clampf(float v, float a, float b)
{
    return v < a ? a : v > b ? b : v;
}

/* The dial, once: the tile every clock starts from. */
static void build_tile(ag_t *g)
{
    uint16_t face, rim, tick;
    switch (g->cfg.dial) {
    case DIAL_WHITE:
        face = fc_hex(0xE9E6E0);
        rim  = fc_hex(0xFFFFFF);
        tick = fc_hex(0xA9A59E);
        break;
    case DIAL_RING:
        face = 0;
        rim  = fc_hex(0x3A3A3A);
        tick = fc_hex(0x262626);
        break;
    case DIAL_NONE:
        face = rim = tick = 0;
        break;
    default:
        face = fc_hex(0x121212);
        rim  = fc_hex(0x2A2A2A);
        tick = fc_hex(0x3A3A3A);
        break;
    }
    g->face_col = face;
    const float c = CELL / 2.0f;
    float tx[12], ty[12];
    for (int i = 0; i < 12; i++) {
        float a = i * FC_PI / 6;
        tx[i] = c + 30.5f * sinf(a);
        ty[i] = c - 30.5f * cosf(a);
    }
    for (int y = 0; y < CELL; y++) {
        for (int x = 0; x < CELL; x++) {
            float px = x + 0.5f, py = y + 0.5f;
            float dx = px - c, dy = py - c;
            float d = sqrtf(dx * dx + dy * dy);
            uint16_t col = 0;
            float a = clampf(DIAL_R + 0.5f - d, 0, 1);
            col = fc_mix(col, face, (uint32_t)(a * 255));
            float ar = clampf(0.75f + 0.5f - fabsf(d - RIM_R), 0, 1) * a;
            col = fc_mix(col, rim, (uint32_t)(ar * 255));
            for (int i = 0; i < 12; i++) {
                float ex = px - tx[i], ey = py - ty[i];
                float r = (i % 3 == 0) ? 1.5f : 1.0f;
                float at = clampf(r + 0.5f - sqrtf(ex * ex + ey * ey), 0, 1);
                if (at > 0) {
                    col = fc_mix(col, tick, (uint32_t)(at * 255));
                }
            }
            g->tile[y * CELL + x] = col;
        }
    }
}

static void add_dirty(ag_t *g, int x0, int y0, int x1, int y1)
{
    x0 = LV_MAX(0, x0);
    y0 = LV_MAX(0, y0);
    x1 = LV_MIN(W - 1, x1);
    y1 = LV_MIN(H - 1, y1);
    if (x0 > x1 || y0 > y1) {
        return;
    }
    if (g->ndirty == MAXDIRTY) {
        /* everything: cheaper than keeping count */
        g->dirty[0] = (lv_area_t){ 0, 0, W - 1, H - 1 };
        g->ndirty = 1;
        return;
    }
    g->dirty[g->ndirty++] = (lv_area_t){ x0, y0, x1, y1 };
}

static void clock_origin(int k, int *ox, int *oy)
{
    *ox = GX + (k % COLS) * CELL;
    *oy = GY + (k / COLS) * CELL;
}

static void dot_area(int k, int sec, int *x0, int *y0, int *x1, int *y1)
{
    int ox, oy;
    clock_origin(k, &ox, &oy);
    float a = sec * FC_PI / 30;
    float cx = ox + CELL / 2.0f + DOT_RAD * sinf(a);
    float cy = oy + CELL / 2.0f - DOT_RAD * cosf(a);
    *x0 = (int)floorf(cx - DOT_R - 1);
    *y0 = (int)floorf(cy - DOT_R - 1);
    *x1 = (int)ceilf(cx + DOT_R + 1);
    *y1 = (int)ceilf(cy + DOT_R + 1);
}

/* One clock, into the canvas: the dial (or black, dimmed), its two hands with
 * soft edges, and the seconds' dot. The hands are one shape, the nearer of
 * the two segments at each pixel, so where they overlap the edge is not
 * blended twice. */
static void draw_clock(ag_t *g, int k, int dot)
{
    int ox, oy;
    clock_origin(k, &ox, &oy);
    bool aod = g->aod;
    bool empty = aod && g->free_clk[k];

    for (int y = 0; y < CELL; y++) {
        uint16_t *dst = g->big + (oy + y) * W + ox;
        if (aod) {
            memset(dst, 0, CELL * sizeof(uint16_t));
        } else {
            memcpy(dst, g->tile + y * CELL, CELL * sizeof(uint16_t));
        }
    }
    if (empty) {
        return;
    }

    uint16_t col;
    float hw;
    if (aod) {
        col = fc_mix(fc_hex(0x8C8C8C), fc_hex(g->cfg.hands), 60);
        hw = AOD_HW;
    } else {
        col = fc_mix(g->face_col, fc_hex(g->cfg.hands), (uint32_t)(g->lvl[k] * 255));
        hw = HAND_HW;
    }
    const float c = CELL / 2.0f;
    const float len = HAND_END - hw;
    float ux[2], uy[2];
    for (int j = 0; j < 2; j++) {
        float a = g->ang[2 * k + j] * (FC_PI / 180);
        ux[j] = sinf(a);
        uy[j] = -cosf(a);
    }
    /* the box round both hands */
    float bx0 = LV_MIN(0, LV_MIN(ux[0], ux[1]) * len) - hw - 1;
    float bx1 = LV_MAX(0, LV_MAX(ux[0], ux[1]) * len) + hw + 1;
    float by0 = LV_MIN(0, LV_MIN(uy[0], uy[1]) * len) - hw - 1;
    float by1 = LV_MAX(0, LV_MAX(uy[0], uy[1]) * len) + hw + 1;
    int x0 = LV_MAX(0, (int)floorf(c + bx0)), x1 = LV_MIN(CELL - 1, (int)ceilf(c + bx1));
    int y0 = LV_MAX(0, (int)floorf(c + by0)), y1 = LV_MIN(CELL - 1, (int)ceilf(c + by1));
#ifdef AOS_SIM_BUILTIN
    g->b_clocks++;
    g->b_px += (uint32_t)((x1 - x0 + 1) * (y1 - y0 + 1));
#endif
    const float in2 = (hw - 0.5f) * (hw - 0.5f);
    const float out2 = (hw + 0.5f) * (hw + 0.5f);
    for (int y = y0; y <= y1; y++) {
        uint16_t *row = g->big + (oy + y) * W + ox;
        float dy = y + 0.5f - c;
        for (int x = x0; x <= x1; x++) {
            float dx = x + 0.5f - c;
            float best = 1e9f;
            for (int j = 0; j < 2; j++) {
                float t = dx * ux[j] + dy * uy[j];
                t = t < 0 ? 0 : t > len ? len : t;
                float ex = dx - t * ux[j], ey = dy - t * uy[j];
                float d2 = ex * ex + ey * ey;
                if (d2 < best) {
                    best = d2;
                }
            }
            if (best >= out2) {
                continue;
            }
            if (best <= in2) {
                row[x] = col;
            } else {
                float a = hw + 0.5f - sqrtf(best);
                row[x] = fc_mix(row[x], col, (uint32_t)(clampf(a, 0, 1) * 255));
            }
        }
    }

    if (dot >= 0 && !aod) {
        float a = dot * FC_PI / 30;
        float cx = c + DOT_RAD * sinf(a), cy = c - DOT_RAD * cosf(a);
        uint16_t dc = fc_hex(0xFF4B2B);
        for (int y = (int)(cy - DOT_R - 1); y <= (int)(cy + DOT_R + 1); y++) {
            if (y < 0 || y >= CELL) continue;
            uint16_t *row = g->big + (oy + y) * W + ox;
            for (int x = (int)(cx - DOT_R - 1); x <= (int)(cx + DOT_R + 1); x++) {
                if (x < 0 || x >= CELL) continue;
                float ex = x + 0.5f - cx, ey = y + 0.5f - cy;
                float av = clampf(DOT_R + 0.5f - sqrtf(ex * ex + ey * ey), 0, 1);
                if (av > 0) {
                    row[x] = fc_mix(row[x], dc, (uint32_t)(av * 255));
                }
            }
        }
    }
}

/* Draws every clock that changed since it was last drawn (or all of them)
 * and notes what to present. */
static void render(ag_t *g, bool all)
{
    int dot = (g->cfg.seconds && !g->aod && !g->date) ? g->sec : -1;
    for (int k = 0; k < NCLK; k++) {
        bool hands = all;
        for (int j = 0; j < 2 && !hands; j++) {
            hands = fabsf(g->ang[2 * k + j] - g->drawn[2 * k + j]) > 0.12f;
        }
        hands = hands || fabsf(g->lvl[k] - g->lvl_drawn[k]) > 0.02f;
        bool dotc = g->dot_drawn[k] != dot;
        if (!hands && !dotc) {
            continue;
        }
        draw_clock(g, k, dot);
        if (hands) {
            int ox, oy;
            clock_origin(k, &ox, &oy);
            add_dirty(g, ox, oy, ox + CELL - 1, oy + CELL - 1);
        } else {
            int x0, y0, x1, y1;
            if (g->dot_drawn[k] >= 0) {
                dot_area(k, g->dot_drawn[k], &x0, &y0, &x1, &y1);
                add_dirty(g, x0, y0, x1, y1);
            }
            if (dot >= 0) {
                dot_area(k, dot, &x0, &y0, &x1, &y1);
                add_dirty(g, x0, y0, x1, y1);
            }
        }
        g->drawn[2 * k] = g->ang[2 * k];
        g->drawn[2 * k + 1] = g->ang[2 * k + 1];
        g->dot_drawn[k] = (int16_t)dot;
        g->lvl_drawn[k] = g->lvl[k];
    }
}

static inline uint16_t swap16(uint16_t c)
{
    return (uint16_t)((c >> 8) | (c << 8));
}

/* Shows what render() drew. When nothing is over the face, the rows that
 * changed go straight to the panel, whole rows (as face_common.h sends
 * them), FC_STRIP at a time in two buffers that take turns; otherwise LVGL
 * is told which areas of the canvas changed. The canvas is always current,
 * so LVGL draws the right pixels whenever it has to. */
static void present(ag_t *g)
{
    if (!g->ndirty) {
        return;
    }
#ifdef AOS_SIM_BUILTIN
    if (g->sim_bench) {
        uint8_t rw[H];
        memset(rw, 0, sizeof(rw));
        for (int i = 0; i < g->ndirty; i++) {
            memset(rw + g->dirty[i].y1, 1, (size_t)(g->dirty[i].y2 - g->dirty[i].y1 + 1));
        }
        for (int y = 0; y < H; y++) {
            g->b_rows += rw[y];
        }
    }
#endif
    if (!g->no_blit && aos_watchface_can_blit()) {
        uint8_t rows[H];
        memset(rows, 0, sizeof(rows));
        for (int i = 0; i < g->ndirty; i++) {
            memset(rows + g->dirty[i].y1, 1, (size_t)(g->dirty[i].y2 - g->dirty[i].y1 + 1));
        }
        bool ok = true;
        int y = 0;
        while (y < H && ok) {
            if (!rows[y]) {
                y++;
                continue;
            }
            int n = 0;
            while (y + n < H && rows[y + n] && n < FC_STRIP) {
                n++;
            }
            uint16_t *buf = g->strip[g->flip ^= 1];
            for (int r = 0; r < n; r++) {
                const uint16_t *s = g->big + (y + r) * W;
                uint16_t *t = buf + r * W;
                for (int x = 0; x < W; x++) {
                    t[x] = swap16(s[x]);
                }
            }
            ok = aos_hal_display_blit(0, y, W, n, buf);
            y += n;
        }
        if (ok) {
            g->ndirty = 0;
            return;
        }
    }
    for (int i = 0; i < g->ndirty; i++) {
        lv_obj_invalidate_area(g->canvas, &g->dirty[i]);
    }
    g->ndirty = 0;
}

/* -------------------------------------------------------------------------- */
/* What the clocks should show                                                */
/* -------------------------------------------------------------------------- */

/* The angle a free hand hangs at: down with gravity, or the idle diagonal
 * when the watch lies flat (or hanging is off). */
static float hang_angle(const ag_t *g)
{
    if (!g->cfg.hang || !g->imu_primed) {
        return IDLE_ANG;
    }
    float m = sqrtf(g->lgx * g->lgx + g->lgy * g->lgy);
    if (m < 0.3f) {
        return IDLE_ANG;
    }
    float a = atan2f(g->lgx, -g->lgy) * (180 / FC_PI);
    return a < 0 ? a + 360 : a;
}

/* Target angles for a pair of two-digit numbers, top and bottom. */
static void targets(ag_t *g, int top, int bottom, float *out, bool *free_out)
{
    int digs[4] = { top / 10 % 10, top % 10, bottom / 10 % 10, bottom % 10 };
    float hang = hang_angle(g);
    for (int k = 0; k < NCLK; k++) {
        int col = k % COLS, row = k / COLS;
        int dg = (row / 3) * 2 + col / 2;
        int cell = (row % 3) * 2 + col % 2;
        const int16_t *p = DIGITS[digs[dg]][cell];
        bool fr = p[0] == X;
        free_out[k] = fr;
        out[2 * k] = fr ? hang : p[0];
        out[2 * k + 1] = fr ? hang : p[1];
    }
}

static void current_target(ag_t *g, const struct tm *now, float *out, bool *fr)
{
    if (g->date) {
        targets(g, now->tm_mday, now->tm_mon + 1, out, fr);
    } else {
        targets(g, now->tm_hour, now->tm_min, out, fr);
    }
}

static float wrap360(float a)
{
    a = fmodf(a, 360);
    return a < 0 ? a + 360 : a;
}

/* Clockwise from 'from' to 'to', plus whole turns; ccw the other way. */
static float cw(float from, float to, int turns)
{
    return from + wrap360(to - from) + 360.0f * turns;
}

static float ccw(float from, float to, int turns)
{
    return from - wrap360(from - to) - 360.0f * turns;
}

static float nearest(float from, float to)
{
    float d = wrap360(to - from);
    return d > 180 ? from + d - 360 : from + d;
}

/* Snaps every hand to where it should be, with no dance. */
static void snap(ag_t *g, const struct tm *now)
{
    float tg[NHAND];
    current_target(g, now, tg, g->free_clk);
    for (int k = 0; k < NCLK; k++) {
        g->lvl[k] = g->lvl_to[k] = g->free_clk[k] ? FREE_LVL : 1.0f;
    }
    for (int h = 0; h < NHAND; h++) {
        g->ang[h] = tg[h];
        g->vel[h] = 0;
    }
    g->dancing = false;
    g->shown_hm = now->tm_hour * 100 + now->tm_min;
}

/* -------------------------------------------------------------------------- */
/* The dances                                                                 */
/* -------------------------------------------------------------------------- */

static float ease(int kind, float x)
{
    if (x <= 0) return 0;
    if (x >= 1) return 1;
    switch (kind) {
    case EASE_BACK: {
        /* in and out, a little back before it starts and a little past
         * before it stops: the mechanism's give */
        const float c2 = 0.8f * 1.525f;
        if (x < 0.5f) {
            float u = 2 * x;
            return u * u * ((c2 + 1) * u - c2) / 2;
        }
        float u = 2 * x - 2;
        return (u * u * ((c2 + 1) * u + c2) + 2) / 2;
    }
    case EASE_OUT: {
        float u = 1 - x;
        return 1 - u * u * u;
    }
    default:
        return 0.5f - 0.5f * cosf(FC_PI * x);
    }
}

static void seg(plan_t *p, uint32_t t0, uint32_t dur, float from, float to, int e)
{
    if (p->n >= 3) {
        return;
    }
    p->s[p->n++] = (seg_t){ (uint16_t)t0, (uint16_t)LV_MAX(1u, dur), from, to, (uint8_t)e };
}

static float rnd(ag_t *g)
{
    return fc_randf(&g->rng);
}

/* Where clock k is from the middle of the grid, in cells, and its angle from
 * there (degrees clockwise from up). */
static void polar(int k, float *dist, float *ang)
{
    float dx = (k % COLS) - 1.5f, dy = (k / COLS) - 2.5f;
    *dist = sqrtf(dx * dx + dy * dy);
    *ang = wrap360(atan2f(dx, -dy) * (180 / FC_PI));
}

/* Plans the hands from where they are to 'tg'. */
static void choreograph(ag_t *g, int kind, const float *tg)
{
    memset(g->plan, 0, sizeof(g->plan));
    uint32_t end = 0;
    int wave = (int)(rnd(g) * 4);
    for (int h = 0; h < NHAND; h++) {
        plan_t *p = &g->plan[h];
        int k = h / 2, j = h & 1, col = k % COLS, row = k / COLS;
        float a = g->ang[h], dist, pol;
        polar(k, &dist, &pol);
        switch (kind) {
        case CH_WAVE: {
            /* one turn each, the two hands of a clock opposite ways, the
             * clocks setting off one after another */
            float delay;
            switch (wave) {
            case 0:  delay = (col + row) * 95.0f; break;                 /* diagonal */
            case 1:  delay = (7 - col - row) * 95.0f; break;             /* the other way */
            case 2:  delay = dist * 230.0f; break;                       /* from the middle */
            default: delay = row * 140.0f + col * 30.0f; break;          /* top to bottom */
            }
            float to = j ? ccw(a, tg[h], 1) : cw(a, tg[h], 1);
            seg(p, (uint32_t)delay, 1900, a, to, EASE_BACK);
            break;
        }
        case CH_TOGETHER: {
            /* all to a vertical line, then all open and close like scissors
             * twice, then to the time */
            float v = nearest(a, j ? 180.0f : 0.0f);
            seg(p, 0, 800, a, v, EASE_SOFT);
            float v2 = j ? v - 360 : v + 360;
            seg(p, 950, 1700, v, v2, EASE_SOFT);
            float to = j ? ccw(v2, tg[h], 0) : cw(v2, tg[h], 0);
            seg(p, 2800, 1300, v2, to, EASE_BACK);
            break;
        }
        case CH_SWIRL: {
            /* the hands lie along circles round the middle of the grid, turn
             * a quarter into rays, and go home: from the middle out */
            float tan = pol + 90 + (j ? 180 : 0);
            float v = cw(a, tan, 0);
            uint32_t d = (uint32_t)(dist * 140);
            seg(p, d, 1000, a, v, EASE_SOFT);
            float v2 = v + 90 + 360;
            seg(p, 1500 + d, 1500, v, v2, EASE_SOFT);
            float to = cw(v2, tg[h], 0);
            seg(p, 3300 + (uint32_t)((3.0f - dist) * 120), 1400, v2, to, EASE_BACK);
            break;
        }
        case CH_DIZZY: {
            /* undone: each hand spins off its own way, then they find the
             * time again */
            bool c = rnd(g) < 0.5f;
            float spin = (2 + rnd(g) * 1.5f) * 360;
            float v = c ? a + spin : a - spin;
            uint32_t d1 = 900 + (uint32_t)(rnd(g) * 700);
            seg(p, 0, d1, a, v, EASE_OUT);
            uint32_t t2 = d1 + 250 + (uint32_t)(rnd(g) * 500);
            float to = c ? ccw(v, tg[h], 0) : cw(v, tg[h], 0);
            seg(p, t2, 1500, v, to, EASE_BACK);
            break;
        }
        default: {          /* CH_SCATTER */
            bool c = rnd(g) < 0.5f;
            int turns = 1 + (rnd(g) < 0.35f);
            float to = c ? cw(a, tg[h], turns) : ccw(a, tg[h], turns);
            uint32_t d = (uint32_t)(rnd(g) * 600);
            seg(p, d, 1700 + (uint32_t)(rnd(g) * 800), a, to, EASE_BACK);
            break;
        }
        }
        const seg_t *last = &p->s[p->n - 1];
        end = LV_MAX(end, (uint32_t)last->t0 + last->dur);
    }
    g->dance_t0 = g->t;
    g->dance_len = end;
    g->dancing = true;
    memset(g->vel, 0, sizeof(g->vel));
    g->swinging = false;
}

static int pick_choreo(ag_t *g, const struct tm *now)
{
    if (g->cfg.choreo != CH_MIXED) {
        return g->cfg.choreo;
    }
    if (now->tm_min == 0) {
        return CH_SWIRL;                /* the hour: the long one */
    }
    static const int pool[] = { CH_WAVE, CH_WAVE, CH_TOGETHER, CH_SCATTER, CH_WAVE, CH_SCATTER };
    int c;
    do {
        c = pool[(int)(rnd(g) * 6) % 6];
    } while (c == g->last_choreo && c != CH_WAVE);
    return c;
}

/* A new thing to show (the minute, the date, back from the date): a dance to
 * it if the face is in view, otherwise straight there. */
static void go(ag_t *g, const struct tm *now, int kind)
{
    float tg[NHAND];
    bool fr[NCLK];
    current_target(g, now, tg, fr);
    memcpy(g->free_clk, fr, sizeof(fr));
    for (int k = 0; k < NCLK; k++) {
        g->lvl_from[k] = g->lvl[k];
        g->lvl_to[k] = fr[k] ? FREE_LVL : 1.0f;
    }
    g->shown_hm = now->tm_hour * 100 + now->tm_min;
    if (g->aod || !aos_watchface_live()) {
        memcpy(g->ang, tg, sizeof(tg));
        memcpy(g->lvl, g->lvl_to, sizeof(g->lvl));
        g->dancing = false;
        render(g, false);
        present(g);
        return;
    }
    if (kind < 0) {
        kind = pick_choreo(g, now);
    }
    g->last_choreo = kind;
    choreograph(g, kind, tg);
}

static void dance_step(ag_t *g)
{
    uint32_t t = g->t - g->dance_t0;
    for (int h = 0; h < NHAND; h++) {
        const plan_t *p = &g->plan[h];
        float a = p->s[0].from;
        for (int i = 0; i < p->n; i++) {
            const seg_t *s = &p->s[i];
            if (t < s->t0) {
                break;
            }
            float x = (float)(t - s->t0) / s->dur;
            a = s->from + (s->to - s->from) * ease(s->ease, x);
        }
        g->ang[h] = a;
    }
    float f = ease(EASE_SOFT, (float)t / g->dance_len);
    for (int k = 0; k < NCLK; k++) {
        g->lvl[k] = g->lvl_from[k] + (g->lvl_to[k] - g->lvl_from[k]) * f;
    }
    if (t >= g->dance_len) {
        for (int h = 0; h < NHAND; h++) {
            const plan_t *p = &g->plan[h];
            g->ang[h] = wrap360(p->s[p->n - 1].to);
            g->drawn[h] = wrap360(g->drawn[h]);
            g->vel[h] = 0;
        }
        g->dancing = false;
        g->swinging = true;     /* the free ones may not be where gravity is */
    }
}

/* The free clocks: each hand a damped pendulum towards gravity's angle, the
 * two of a clock damped a little differently so a swing parts them. */
static void swing(ag_t *g, uint32_t dt_ms)
{
    if (!g->swinging) {
        return;
    }
    float target = hang_angle(g) * (FC_PI / 180);
    float pull = 1.0f;
    if (g->cfg.hang && g->imu_primed) {
        float m = sqrtf(g->lgx * g->lgx + g->lgy * g->lgy);
        pull = clampf((m - 0.15f) / 0.5f, 0.25f, 1.0f);
    }
    bool moving = false;
    float dt = LV_MIN(dt_ms, 50) / 1000.0f;
    for (int k = 0; k < NCLK; k++) {
        if (!g->free_clk[k]) {
            continue;
        }
        for (int j = 0; j < 2; j++) {
            int h = 2 * k + j;
            float a = g->ang[h] * (FC_PI / 180);
            float v = g->vel[h];
            float damp = j ? 2.6f : 3.4f;
            /* two half steps: steadier at a slow frame rate */
            for (int s = 0; s < 2; s++) {
                float acc = -38.0f * pull * sinf(a - target) - damp * v;
                v += acc * dt * 0.5f;
                a += v * dt * 0.5f;
            }
            g->vel[h] = v;
            float deg = wrap360(a * (180 / FC_PI));
            /* keep it near what is drawn, so the change test sees a small
             * step and not a turn */
            g->ang[h] = nearest(g->drawn[h], deg);
            float off = fabsf(sinf(0.5f * (a - target)));
            if (fabsf(v) > 0.02f || off > 0.01f) {
                moving = true;
            }
        }
    }
    g->swinging = moving;
}

/* The accelerometer, ~15 times a second, only when something uses it. */
static void sense(ag_t *g, uint32_t dt_ms)
{
    bool hang = g->cfg.hang;
    if (hang) {
        hang = false;
        for (int k = 0; k < NCLK && !hang; k++) {
            hang = g->free_clk[k];
        }
    }
    if (!hang && !g->cfg.shake) {
        return;
    }
    g->imu_acc += dt_ms;
    if (g->imu_acc < 66) {
        return;
    }
    uint32_t step = g->imu_acc;
    g->imu_acc = 0;
    float x, y, z;
    if (!aos_watchface_gravity(&x, &y, &z)) {
        return;
    }
    if (!g->imu_primed) {
        g->gx = g->lgx = x;
        g->gy = g->lgy = y;
        g->gz = z;
        g->imu_primed = true;
        g->swinging = true;
        return;
    }
    float jx = x - g->gx, jy = y - g->gy, jz = z - g->gz;
    float jerk = sqrtf(jx * jx + jy * jy + jz * jz);
    g->gx = x;
    g->gy = y;
    g->gz = z;
    float k = 0.35f;
    float ox = g->lgx, oy = g->lgy;
    g->lgx += (x - g->lgx) * k;
    g->lgy += (y - g->lgy) * k;
    if (hang && (fabsf(g->lgx - ox) > 0.01f || fabsf(g->lgy - oy) > 0.01f)) {
        g->swinging = true;
    }

    /* a shake: a few sharp changes close together */
    g->shake_score *= powf(0.5f, step / 120.0f);
    if (jerk > 0.7f) {
        g->shake_score += jerk;
    }
    if (g->cfg.shake && g->shake_score > 2.6f && g->t > g->shake_quiet_until) {
        g->shake_score = 0;
        g->shake_quiet_until = g->t + 4500;
        struct tm now;
        now_tm(g, &now);
        go(g, &now, CH_DIZZY);
    }
}

#ifdef AOS_SIM_BUILTIN
static void sim_dump(ag_t *g)
{
    if (!g->sim_dump || !g->dancing) {
        return;
    }
    if (g->t - g->sim_dump_t < 100 && g->sim_dump_n) {
        return;
    }
    g->sim_dump_t = g->t;
    char path[256];
    snprintf(path, sizeof(path), "%s/f%03d.ppm", g->sim_dump, g->sim_dump_n++);
    FILE *f = fopen(path, "wb");
    if (!f) {
        return;
    }
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (int i = 0; i < W * H; i++) {
        uint16_t c = g->big[i];
        uint8_t px[3] = { (uint8_t)((c >> 11) << 3), (uint8_t)(((c >> 5) & 63) << 2),
                          (uint8_t)((c & 31) << 3) };
        fwrite(px, 1, 3, f);
    }
    fclose(f);
}
#endif

/* -------------------------------------------------------------------------- */
/* The contract                                                               */
/* -------------------------------------------------------------------------- */

static void frame(void *ctx, uint32_t dt_ms)
{
    ag_t *g = ctx;
    if (!g || g->aod) {
        return;
    }
    g->t += dt_ms;
    struct tm now;
    now_tm(g, &now);

    sense(g, dt_ms);

    if (g->date && (int32_t)(g->t - g->date_until) >= 0) {
        g->date = false;
        go(g, &now, CH_WAVE);
    } else if (!g->date && now.tm_hour * 100 + now.tm_min != g->shown_hm) {
        go(g, &now, -1);
    }
    if (g->dancing) {
        dance_step(g);
    } else {
        swing(g, dt_ms);
    }
    g->sec = now.tm_sec;
    render(g, false);
#ifdef AOS_SIM_BUILTIN
    sim_dump(g);
    bool was = g->dancing || g->b_frames;
    present(g);
    if (g->sim_bench && was) {
        /* the dance's frames, then one line when it ends: on the board the
         * cost is the clocks redrawn (hand pixels) and the rows pushed */
        g->b_frames++;
        if (!g->dancing) {
            printf("[agujas] dance: %u frames, a frame %u clocks, %u hand px, %u of %d rows\n",
                   g->b_frames, g->b_clocks / g->b_frames, g->b_px / g->b_frames,
                   g->b_rows / g->b_frames, H);
            g->b_frames = g->b_clocks = g->b_px = g->b_rows = 0;
        }
    }
#else
    present(g);
#endif
}

static void apply_cfg(ag_t *g)
{
    build_tile(g);
    render(g, true);
    present(g);
}

static void *create(lv_obj_t *root)
{
    ag_t *g = lv_malloc_zeroed(sizeof(ag_t));
    if (!g) {
        return NULL;
    }
    g->root = root;
    /* PSRAM: calloc and malloc of more than 1 KB come from there */
    g->big = calloc(W * H, sizeof(uint16_t));
    g->tile = malloc(CELL * CELL * sizeof(uint16_t));
    if (!g->big || !g->tile) {
        free(g->big);
        free(g->tile);
        lv_free(g);
        return NULL;
    }
#ifndef AOS_SIM_BUILTIN
    for (int i = 0; i < 2; i++) {
        g->strip[i] = heap_caps_malloc(W * FC_STRIP * sizeof(uint16_t), MALLOC_CAP_SPIRAM);
    }
    if (!g->strip[0] || !g->strip[1]) {
        heap_caps_free(g->strip[0]);
        heap_caps_free(g->strip[1]);
        g->strip[0] = g->strip[1] = NULL;
        g->no_blit = true;
    }
#else
    g->no_blit = true;          /* the simulator has no panel to push to */
    g->sim_base = -1;
    const char *hora = getenv("AGUJAS_HORA");
    int hh, mm;
    if (hora && sscanf(hora, "%d:%d", &hh, &mm) == 2) {
        g->sim_base = hh * 60 + mm;
    }
    const char *demo = getenv("AGUJAS_DEMO");
    g->sim_demo = demo ? (uint32_t)atoi(demo) : 0;
    g->sim_dump = getenv("AGUJAS_DUMP");
#endif
    g->canvas = lv_canvas_create(root);
    lv_canvas_set_buffer(g->canvas, g->big, W, H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_size(g->canvas, W, H);
    lv_obj_set_pos(g->canvas, 0, 0);
    lv_image_set_antialias(g->canvas, false);
    lv_obj_remove_flag(g->canvas, LV_OBJ_FLAG_CLICKABLE);

    g->rng = (uint32_t)aos_hal_uptime_ms() * 2654435761u + 1;
#ifdef AOS_SIM_BUILTIN
    if (getenv("AGUJAS_SEED")) {
        g->rng = (uint32_t)atoi(getenv("AGUJAS_SEED")) + 1;
    }
#endif
    g->last_choreo = -1;
    for (int k = 0; k < NCLK; k++) {
        g->dot_drawn[k] = -1;
    }
    cfg_load(g);
#ifdef AOS_SIM_BUILTIN
    const char *b = getenv("AGUJAS_BAILE");
    if (b) {
        g->cfg.choreo = strcmp(b, "ola") == 0 ? CH_WAVE
                      : strcmp(b, "juntas") == 0 ? CH_TOGETHER
                      : strcmp(b, "remolino") == 0 ? CH_SWIRL
                      : strcmp(b, "azar") == 0 ? CH_SCATTER
                      : strcmp(b, "mareo") == 0 ? CH_DIZZY : CH_MIXED;
    }
    g->sim_bench = getenv("AGUJAS_BENCH") != NULL;
#endif
    g->cfg_ms = (uint32_t)aos_hal_uptime_ms();
    build_tile(g);
    struct tm now;
    now_tm(g, &now);
    g->sec = now.tm_sec;
    snap(g, &now);
    render(g, true);
    g->ndirty = 0;              /* the canvas is new: LVGL draws all of it */
    return g;
}

static void refresh(void *ctx, const struct tm *tm_now)
{
    (void)tm_now;
    ag_t *g = ctx;
    if (!g) {
        return;
    }
    struct tm now;
    now_tm(g, &now);
    if (g->aod || !aos_watchface_live()) {
        /* no frames: dimmed, or under an app, the launcher or the control
         * centre. The new minute is drawn straight away. */
        if (now.tm_hour * 100 + now.tm_min != g->shown_hm || g->dancing) {
            g->date = false;
            snap(g, &now);
            render(g, false);
            present(g);
        }
        return;
    }
    uint32_t up = (uint32_t)aos_hal_uptime_ms();
    if (up - g->cfg_ms > 10000) {
        g->cfg_ms = up;
        if (cfg_load(g)) {
            apply_cfg(g);
        }
    }
}

static void set_aod(void *ctx, bool aod)
{
    ag_t *g = ctx;
    if (!g || g->aod == aod) {
        return;
    }
    g->aod = aod;
    struct tm now;
    now_tm(g, &now);
    g->date = false;
    if (!aod) {
        g->cfg_ms = (uint32_t)aos_hal_uptime_ms();
        if (cfg_load(g)) {
            build_tile(g);
        }
        g->swinging = true;
    }
    /* the time as it is now, at once: a glance must read */
    snap(g, &now);
    g->sec = now.tm_sec;
    render(g, true);
    /* the whole screen through LVGL: the host is redrawing anyway */
    g->ndirty = 0;
    lv_obj_invalidate(g->canvas);
}

static bool touch(void *ctx, aos_face_touch_t what, int x, int y)
{
    (void)x;
    (void)y;
    ag_t *g = ctx;
    if (!g || what != AOS_FACE_TOUCH_TAP || g->aod) {
        return false;                   /* the long press opens the picker */
    }
    struct tm now;
    now_tm(g, &now);
    g->date = !g->date;
    g->date_until = g->t + 5000;
    go(g, &now, CH_WAVE);
    return true;
}

static void destroy(void *ctx)
{
    ag_t *g = ctx;
    if (!g) {
        return;
    }
    /* the canvas goes with the root; its buffer is ours */
#ifndef AOS_SIM_BUILTIN
    if (g->strip[0]) {
        /* the last strip may still be on its way to the panel */
        uint32_t t0 = (uint32_t)aos_hal_uptime_ms();
        while ((uint32_t)aos_hal_uptime_ms() - t0 < 3) {
        }
        heap_caps_free(g->strip[0]);
        heap_caps_free(g->strip[1]);
    }
#endif
    free(g->big);
    free(g->tile);
    lv_free(g);
}

static bool agujas_get(aos_watchface_t *face)
{
    face->id       = FACE_ID;
    face->name     = N_("Agujas");
    face->create   = create;
    face->refresh  = refresh;
    face->set_aod  = set_aod;
    face->destroy  = destroy;
    face->frame    = frame;
    face->frame_ms = FRAME_MS;
    face->flags    = AOS_FACE_FLAG_TOUCH;
    face->touch    = touch;
    return true;
}

AOS_FACE_ENTRY(agujas_get);
