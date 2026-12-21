/*
 * AmoledOS - Christmas: a tree with twinkling lights on a snowy night, the
 * time over it, and the snow falling and piling up.
 *
 * The snow is two things:
 *
 *   - flakes in the air: particles that fall along gravity at their own
 *     depth (the far ones dim, slow, and behind the tree), swaying a little;
 *   - snow on the ground and on the branches: a grid at the scene's
 *     resolution (184x224, a cell is 2x2 screen pixels), a cellular automaton
 *     like Sand's. A near flake that touches something stops and becomes a
 *     grain of it. A grain falls along gravity, quantised to eight
 *     directions, or slides to one of the two cells beside that, so the heaps
 *     keep a slope of 45 degrees; standing, a grain that touches the tree
 *     stays where it landed, which is what keeps a coat of snow on the
 *     branches. **Tilt the watch** and the snow slides to the low side;
 *     **shake it** and the snow is thrown up and falls again.
 *
 * Gravity is the accelerometer's, low-passed; flat on the wrist, where the
 * screen's plane has little gravity in it, it leans back to standing (the
 * Lava lamp's rule), so the snow keeps falling down the picture. A shake is
 * the jolt, the raw reading against a quicker low-pass.
 *
 * Under the time a small countdown: to Christmas ("4 days to Christmas"), on
 * the night of the 24th the hours and minutes to midnight, "Merry
 * Christmas!" on the 25th, then the same to New Year. From 1 December to
 * 6 January the tree; the rest of the year a winter night with a cabin and
 * pines and no countdown (its page can choose either all year).
 *
 * The drawing: the still scene (sky, stars, moon, ground, tree, presents)
 * is made once into 'bg'. A frame draws again only the rows something
 * changed on (where the flakes are and were, where snow moved or landed, the
 * lights' rows when they step, 4 times a second): each from 'bg', with the
 * snow, the lights, the star and the flakes over it, and of those only the
 * rows that differ from the screen are sent. The push to the panel costs by
 * the row, so a flake is one row tall, and there are 40 of them at the
 * normal setting. 10 frames a second (frame_ms 100). On the watch the first
 * build (every row made and compared every frame, 70 flakes, the lights
 * every frame, 12 a second) was busy 50-54 % of the time.
 * Dimmed: black, the tree still and dark with its lights off, the time in
 * grey.
 *
 * Settings: face_navidad.cfg beside the face in the flash, key=value lines
 * written by its page in the portal (luces, nieve, cuenta, escena). Read
 * when the face is made, when the screen lights and every 10 s while lit.
 * Without the file: coloured lights, normal snow, the countdown on, the
 * scene by the date. It needs no card.
 *
 * In the simulator (getenv answers NULL on the board):
 *   NAVIDAD_FECHA="2026-12-24 21:30"  the face's clock starts there
 *   NAVIDAD_SACUDIDA=<ms>             a shake at that uptime
 */
#include "aos_watchface.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_hal.h"
#include "aos_ui.h"
#include "../../common/face_clock.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FACE_ID     "face.navidad"
#define CFG_FILE    "face_navidad.cfg"
#define STEP_MS     100             /* 10 frames a second */
#define LIGHT_HZ    4               /* the lights and the star change this often */

#define GW          FC_SW           /* the snow's grid: the scene's pixels */
#define GH          FC_SH

/* the grid's cells: 0 empty, 1..4 a grain of snow (its shade), or a solid */
#define C_GROUND    0xF0
#define C_TREE      0xF1            /* snow sticks to it, standing */
#define C_SOLID     0xF2            /* the trunk, the presents, the cabin */
#define IS_GRAIN(v) ((v) != 0 && (v) < 0xF0)
#define IS_SOLID(v) ((v) >= 0xF0)

#define MAXP        4400            /* flakes in the air, shaken snow included */
#define NEAR_Z      0.62f           /* a flake this near or nearer lands */
#define SHAKE_G     0.6f            /* a jolt this big is a shake */
#define FLAT_DEG    14.0f           /* tilts under this keep the snow still */

#define TIME_Y      84
#define DATE_Y      142
#define COUNT_Y     168
#define COUNT_W     336             /* the countdown's widest, in pixels */

/* #define NAVIDAD_LOG 1 */           /* the log's account, see frame() */
#ifdef NAVIDAD_LOG
#define NAV_LOG(...) aos_hal_log("navidad", __VA_ARGS__)
#else
#define NAV_LOG(...) ((void)0)
#endif

typedef struct {
    float   x, y, vx, vy;           /* scene pixels, pixels a second */
    float   z;                      /* depth: 0.3 far .. 1 near */
    float   ph;
    uint8_t alive, lifted;          /* lifted: shaken up, not born again */
} flake_t;

typedef struct {
    int  lights;                    /* 0 coloured, 1 warm, 2 cold, 3 red and gold */
    int  snow;                      /* 0 little, 1 normal, 2 lots */
    bool count;
    int  scene;                     /* 0 by the date, 1 the tree, 2 winter */
} cfg_t;

typedef struct {
    float x, y, ph, w;
    int   n;                        /* its place along the garlands */
} bulb_t;

#define NBULB       26

typedef struct {
    fk_t       k;
    cfg_t      cfg;
    char       cfg_sig[256];
    uint32_t   cfg_ms;
    bool       tree;                /* the scene drawn: the tree, or winter */
    bool       built;
    uint16_t  *bg;                  /* the still scene, lit */
    uint8_t   *cell;                /* GW x GH */
    uint8_t   *stamp;               /* the pass a grain last moved in */
    uint8_t   *nt;                  /* per cell: next to the tree (snow sticks) */
    uint8_t    act[GH];             /* rows the automaton looks at this step */
    uint8_t    nact[GH];            /* ...and the next */
    uint8_t    dirty[GH];           /* rows to draw again this frame */
    uint8_t    ovl[GH];             /* rows the flakes were drawn on last frame */
    bool       full;                /* the next frame draws every row */
    int        light_tick;          /* the lights' step, LIGHT_HZ a second */
    uint8_t    pass;
    uint16_t   rowcnt[GH];          /* grains a row */
    int        grains;
    int        dir;                 /* 0..7, clockwise from down */
    bool       awake;               /* the grid may still move */
    flake_t   *fl;
    int        nfl;                 /* slots in use, at most MAXP */
    float      ax, ay, az;          /* gravity, low-passed: the axis */
    float      jx, jy, jz;          /* a quicker low-pass, for the jolt */
    bool       primed;
    float      hx, hy;              /* "down" in the screen, unit */
    bulb_t     bulb[NBULB];
    int        nbulb;
    float      t;                   /* seconds, for the twinkling */
    uint32_t   acc;
    uint32_t   frame_up;            /* uptime of the last frame */
    uint32_t   log_t0, log_calls, log_drawn, log_ms, log_rows;  /* the log's heartbeat */
    uint8_t    log_first;           /* the first frames, logged one by one */
    uint32_t   seed;
    int32_t    off_min;             /* NAVIDAD_FECHA, minutes */
    uint32_t   shake_at;            /* NAVIDAD_SACUDIDA */
    char       last_hhmm[8];
    char       last_date[24];
    char       last_count[64];
    int        last_mday;
} nav_t;

/* the eight directions, clockwise from "down" (Sand's) */
static const int8_t DIRS[8][2] = {
    { 0, 1 }, { -1, 1 }, { -1, 0 }, { -1, -1 }, { 0, -1 }, { 1, -1 }, { 1, 0 }, { 1, 1 },
};

/* -------------------------------------------------------------------------- */
/* Settings                                                                   */
/* -------------------------------------------------------------------------- */

static void cfg_path(char *out, size_t n)
{
    for (int i = 0; i < aos_watchface_count(); i++) {
        const aos_watchface_t *w = aos_watchface_at(i);
        const char *path = aos_watchface_path(i);
        if (w && path && strcmp(w->id, FACE_ID) == 0) {
            const char *slash = strrchr(path, '/');
            if (slash) {
                snprintf(out, n, "%.*s/" CFG_FILE, (int)(slash - path), path);
                return;
            }
        }
    }
    snprintf(out, n, "%s/" CFG_FILE, aos_hal_path_data());
}

static void cfg_read(char *txt, size_t n)
{
    char path[128];
    cfg_path(path, sizeof(path));
    txt[0] = '\0';
    FILE *fp = fopen(path, "r");
    if (fp) {
        size_t got = fread(txt, 1, n - 1, fp);
        fclose(fp);
        txt[got] = '\0';
    }
}

/* 'txt' is cut into lines in place */
static void cfg_parse(char *txt, cfg_t *c)
{
    c->lights = 0;
    c->snow = 1;
    c->count = true;
    c->scene = 0;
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
            if (strcmp(k, "luces") == 0) {
                c->lights = strcmp(v, "calidas") == 0 ? 1 : strcmp(v, "frias") == 0 ? 2 :
                            strcmp(v, "rojas") == 0 ? 3 : 0;
            } else if (strcmp(k, "nieve") == 0) {
                c->snow = strcmp(v, "poca") == 0 ? 0 : strcmp(v, "mucha") == 0 ? 2 : 1;
            } else if (strcmp(k, "cuenta") == 0) {
                c->count = atoi(v) != 0;
            } else if (strcmp(k, "escena") == 0) {
                c->scene = strcmp(v, "arbol") == 0 ? 1 : strcmp(v, "invierno") == 0 ? 2 : 0;
            }
        }
        line = next;
    }
}

/* Returns whether the file differs from the one read last time. */
static bool cfg_load(nav_t *f)
{
    char txt[256];
    cfg_read(txt, sizeof(txt));
    if (f->cfg_sig[0] && strcmp(txt[0] ? txt : "-", f->cfg_sig) == 0) {
        return false;
    }
    snprintf(f->cfg_sig, sizeof(f->cfg_sig), "%s", txt[0] ? txt : "-");
    cfg_parse(txt, &f->cfg);
    return true;
}

/* how many flakes are in the air, and how much snow the ground keeps */
static int ambient_flakes(const nav_t *f)
{
    static const int N[3] = { 20, 40, 70 };
    return N[f->cfg.snow];
}

static int snow_cap(const nav_t *f)
{
    static const int N[3] = { 1300, 2500, 3800 };
    return N[f->cfg.snow];
}

/* -------------------------------------------------------------------------- */
/* The calendar                                                               */
/* -------------------------------------------------------------------------- */

/* Days since 1970-01-01 (H. Hinnant's days_from_civil): the modules have no
 * mktime, and this needs none. */
static int32_t days_from_civil(int y, int m, int d)
{
    y -= m <= 2;
    int era = (y >= 0 ? y : y - 399) / 400;
    int yoe = y - era * 400;
    int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

static void civil_from_days(int32_t z, int *y, int *m, int *d)
{
    z += 719468;
    int era = (z >= 0 ? z : z - 146096) / 146097;
    int doe = z - era * 146097;
    int yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int mp = (5 * doy + 2) / 153;
    *d = doy - (153 * mp + 2) / 5 + 1;
    *m = mp < 10 ? mp + 3 : mp - 9;
    *y = yoe + era * 400 + (*m <= 2);
}

/* The face's clock: the watch's, moved by NAVIDAD_FECHA in the simulator. */
static void nav_now(const nav_t *f, struct tm *t)
{
    aos_hal_time_now(t);
    if (!f->off_min) {
        return;
    }
    int64_t mins = (int64_t)days_from_civil(t->tm_year + 1900, t->tm_mon + 1, t->tm_mday) * 1440 +
                   t->tm_hour * 60 + t->tm_min + f->off_min;
    int32_t days = (int32_t)(mins / 1440);
    int rem = (int)(mins - (int64_t)days * 1440);
    int y, m, d;
    civil_from_days(days, &y, &m, &d);
    t->tm_year = y - 1900;
    t->tm_mon = m - 1;
    t->tm_mday = d;
    t->tm_hour = rem / 60;
    t->tm_min = rem % 60;
    t->tm_wday = (int)((days % 7 + 11) % 7);     /* 1970-01-01 was a Thursday */
}

/* The season: from 1 December to 6 January. */
static bool in_season(const struct tm *t)
{
    return t->tm_mon == 11 || (t->tm_mon == 0 && t->tm_mday <= 6);
}

/* The tree in the season, unless the page chose. */
static bool wants_tree(const nav_t *f, const struct tm *t)
{
    if (f->cfg.scene) {
        return f->cfg.scene == 1;
    }
    return in_season(t);
}

/* The countdown's text, empty when there is none. On the 24th and the 31st
 * from six in the evening it counts the hours and minutes to midnight;
 * otherwise whole days. */
static void countdown(const struct tm *t, char *out, size_t n)
{
    int y = t->tm_year + 1900, m = t->tm_mon + 1, d = t->tm_mday;
    out[0] = '\0';
    if (m == 12 && d == 25) {
        snprintf(out, n, "%s", _("¡Feliz Navidad!"));
        return;
    }
    if (m == 1 && d == 1) {
        snprintf(out, n, "%s", _("¡Feliz Año Nuevo!"));
        return;
    }
    if (m == 1 && d <= 6) {
        return;                                 /* the holidays' tail */
    }
    bool ny = m == 12 && d > 25;
    int32_t today = days_from_civil(y, m, d);
    int days = ny ? days_from_civil(y + 1, 1, 1) - today : days_from_civil(y, 12, 25) - today;
    if (days == 1 && t->tm_hour >= 18) {
        int left = 24 * 60 - (t->tm_hour * 60 + t->tm_min);      /* 1..360 */
        if (left >= 60) {
            snprintf(out, n, ny ? _("faltan %d h %02d min para Año Nuevo")
                                : _("faltan %d h %02d min para Navidad"), left / 60, left % 60);
        } else {
            snprintf(out, n, ny ? _("faltan %d min para Año Nuevo")
                                : _("faltan %d min para Navidad"), left);
        }
    } else if (days == 1) {
        snprintf(out, n, "%s", ny ? _("falta 1 día para Año Nuevo") : _("falta 1 día para Navidad"));
    } else {
        snprintf(out, n, ny ? _("faltan %d días para Año Nuevo") : _("faltan %d días para Navidad"), days);
    }
}

/* -------------------------------------------------------------------------- */
/* The still scene                                                            */
/* -------------------------------------------------------------------------- */

typedef struct { float r, g, b; } col_t;

static uint16_t c565(col_t c)
{
    return fc_rgb((uint8_t)LV_CLAMP(0, (int)(c.r + 0.5f), 255),
                  (uint8_t)LV_CLAMP(0, (int)(c.g + 0.5f), 255),
                  (uint8_t)LV_CLAMP(0, (int)(c.b + 0.5f), 255));
}

static col_t mixc(col_t a, col_t b, float t)
{
    return (col_t){ a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t };
}

static col_t scalec(col_t a, float k)
{
    return (col_t){ a.r * k, a.g * k, a.b * k };
}

/* a 4x4 ordered dither: dark gradients band badly in RGB565 */
static const uint8_t BAYER[4][4] = {
    { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 },
};

static uint16_t c565d(col_t c, int x, int y)
{
    float e = (BAYER[y & 3][x & 3] + 0.5f) / 16.0f - 0.5f;
    return c565((col_t){ c.r + e * 8, c.g + e * 4, c.b + e * 8 });
}

static float hash01(int x, int y)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (float)((h ^ (h >> 16)) & 0xFFFF) / 65535.0f;
}

static col_t sky_at(float y)
{
    float t = LV_CLAMP(0.0f, y / 205.0f, 1.0f);
    col_t top = { 3, 6, 20 }, low = { 20, 34, 72 };
    return mixc(top, low, t * t);
}

static float ground_tree(int x)
{
    return 207.0f + 2.0f * sinf(x * 0.045f + 0.5f) + 1.2f * sinf(x * 0.11f + 2.0f);
}

static float ground_winter(int x)
{
    return 194.0f + 6.0f * sinf(x * 0.028f + 2.4f) + 2.5f * sinf(x * 0.083f + 0.3f);
}

static float far_hills(int x)
{
    return 160.0f + 8.0f * sinf(x * 0.03f + 0.8f) + 4.0f * sinf(x * 0.071f + 2.0f);
}

/* A tree: four tiers, scalloped at the bottom. The geometry is the big
 * tree's, in scene pixels; a pine is the same scaled round its base. */
typedef struct { float ya, yb, hw; } tier_t;

static const tier_t TIERS[4] = {
    { 104, 128, 20 }, { 114, 150, 31 }, { 128, 172, 42 }, { 144, 197, 54 },
};
#define TREE_CX     92.0f
#define TREE_BASE   197.0f

typedef struct {
    float cx, base, s;
} tree_t;

static const tree_t BIG_TREE = { TREE_CX, TREE_BASE, 1.0f };

static tier_t tier_of(const tree_t *tr, int i)
{
    const tier_t *t = &TIERS[i];
    return (tier_t){ tr->base - (TREE_BASE - t->ya) * tr->s, tr->base - (TREE_BASE - t->yb) * tr->s,
                     t->hw * tr->s };
}

static float tier_bottom(const tree_t *tr, const tier_t *t, float x)
{
    return t->yb - 2.2f * tr->s * fabsf(sinf((x - tr->cx) * 0.30f / tr->s));
}

/* which tier covers (x, y), the top one first; -1 none. 'bot' holds each
 * tier's scalloped bottom at this column. */
static int tree_hit(const tree_t *tr, const tier_t *t, const float *bot, float x, float y,
                    float *u, float *v)
{
    for (int i = 0; i < 4; i++) {
        if (y < t[i].ya || y > bot[i]) {
            continue;
        }
        float w = t[i].hw * (y - t[i].ya) / (t[i].yb - t[i].ya);
        float dx = x - tr->cx;
        if (fabsf(dx) <= w) {
            *u = w > 0.5f ? dx / w : 0;
            *v = (y - t[i].ya) / (t[i].yb - t[i].ya);
            return i;
        }
    }
    return -1;
}

/* a triangle wave of period 2*pi between -1 and 1: sinf's shape, cheaper */
static float tri_wave(float a)
{
    float q = a * (1.0f / (2 * FC_PI));
    q -= floorf(q);
    return 4.0f * fabsf(q - 0.5f) - 1.0f;
}

/* Draws a tree into 'b' and, with 'cell', marks it in the grid. 'k' scales
 * its light (dimmed: dark). Column by column, so the scallops' sines are
 * worked out once a column, not once a pixel: create() runs every time an
 * app closes. */
static void draw_tree(uint16_t *b, uint8_t *cell, const tree_t *tr, float k)
{
    col_t dark = { 6, 34, 22 }, mid = { 30, 104, 58 };
    tier_t t[4];
    for (int i = 0; i < 4; i++) {
        t[i] = tier_of(tr, i);
    }
    int x0 = LV_MAX(0, (int)(tr->cx - t[3].hw - 1));
    int x1 = LV_MIN(GW - 1, (int)(tr->cx + t[3].hw + 1));
    int y0 = LV_MAX(0, (int)t[0].ya), y1 = LV_MIN(GH - 1, (int)tr->base + 1);
    for (int x = x0; x <= x1; x++) {
        float px = x + 0.5f, bot[4];
        for (int i = 0; i < 4; i++) {
            bot[i] = tier_bottom(tr, &t[i], px);
        }
        for (int y = y0; y <= y1; y++) {
            float u, v, py = y + 0.5f;
            int i = tree_hit(tr, t, bot, px, py, &u, &v);
            if (i < 0) {
                continue;
            }
            /* the moon is up on the right: lighter there and lower down a
             * tier, where the tips of the needles catch it */
            float light = 0.38f + 0.30f * (u * 0.5f + 0.5f) + 0.30f * v;
            if (i > 0) {
                float dy = py - bot[i - 1];
                if (dy >= 0 && dy < 6 * tr->s) {
                    light *= 0.5f + 0.5f * dy / (6 * tr->s);       /* the tier above's shade */
                }
            }
            float n = hash01(x, y);
            /* needles: short strokes slanting down and out */
            float st = tri_wave((px - tr->cx) * 1.3f * (u < 0 ? -1 : 1) + py * 1.9f);
            light *= 0.84f + 0.16f * n + 0.08f * st;
            col_t c = scalec(mixc(dark, mid, LV_CLAMP(0.0f, light, 1.2f)), k);
            b[y * GW + x] = c565d(c, x, y);
            if (cell) {
                cell[y * GW + x] = C_TREE;
            }
        }
    }
}

static void draw_star(uint16_t *b, float cx, float cy, float R, uint16_t col, uint32_t a)
{
    float ox[5], oy[5], ix[5], iy[5];
    for (int k = 0; k < 5; k++) {
        float ang = -FC_PI / 2 + k * 2 * FC_PI / 5;
        ox[k] = cx + R * cosf(ang);
        oy[k] = cy + R * sinf(ang);
        ix[k] = cx + R * 0.42f * cosf(ang + FC_PI / 5);
        iy[k] = cy + R * 0.42f * sinf(ang + FC_PI / 5);
    }
    for (int k = 0; k < 5; k++) {
        int p = (k + 4) % 5;
        fd_tri(b, cx, cy, ix[p], iy[p], ox[k], oy[k], col, a);
        fd_tri(b, cx, cy, ox[k], oy[k], ix[k], iy[k], col, a);
    }
}

static void rect(uint16_t *b, uint8_t *cell, int x0, int y0, int x1, int y1, col_t c, uint8_t solid)
{
    for (int y = LV_MAX(0, y0); y < LV_MIN(GH, y1); y++) {
        for (int x = LV_MAX(0, x0); x < LV_MIN(GW, x1); x++) {
            b[y * GW + x] = c565(c);
            if (cell && solid) {
                cell[y * GW + x] = solid;
            }
        }
    }
}

/* a present: the box, its ribbon both ways, a bow on top */
static void present(uint16_t *b, uint8_t *cell, int x0, int y0, int x1, int y1, col_t box, col_t rib)
{
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            float sh = 0.75f + 0.25f * (x - x0) / (float)(x1 - x0);    /* lit from the right */
            b[y * GW + x] = c565(scalec(box, sh));
            cell[y * GW + x] = C_SOLID;
        }
    }
    int mx = (x0 + x1) / 2, my = (y0 + y1) / 2;
    rect(b, NULL, mx - 1, y0, mx + 1, y1, rib, 0);
    rect(b, NULL, x0, my - 1, x1, my + 1, rib, 0);
    fd_ellipse(b, mx - 2.2f, y0 - 1.2f, 2.4f, 1.5f, 0.5f, c565(rib), 255);
    fd_ellipse(b, mx + 2.2f, y0 - 1.2f, 2.4f, 1.5f, -0.5f, c565(rib), 255);
}

/* the snowy ground from 'g(x)' down, marked as ground */
static void ground(nav_t *f, float (*g)(int), float k)
{
    col_t top = { 232, 238, 252 }, low = { 120, 136, 182 };
    for (int x = 0; x < GW; x++) {
        float gy = g(x);
        int y0 = (int)floorf(gy);
        for (int y = LV_MAX(0, y0); y < GH; y++) {
            float d = (y + 0.5f) - gy;
            col_t c = mixc(top, low, LV_CLAMP(0.0f, d / 22.0f, 1.0f));
            c = scalec(c, k * (0.96f + 0.06f * hash01(x, y + 999)));
            if (y == y0) {
                /* the edge: as much of the pixel as the ground covers */
                float cover = 1.0f - (gy - y0);
                c = mixc(sky_at((float)y), (col_t){ 244, 248, 255 }, cover);
            }
            f->bg[y * GW + x] = c565d(c, x, y);
            if (y > y0 || gy - y0 < 0.5f) {
                f->cell[y * GW + x] = C_GROUND;
            }
        }
    }
}

static void sky(nav_t *f)
{
    for (int y = 0; y < GH; y++) {
        col_t c = sky_at((float)y);
        uint16_t q[4];
        for (int i = 0; i < 4; i++) {
            q[i] = c565d(c, i, y);
        }
        for (int x = 0; x < GW; x++) {
            f->bg[y * GW + x] = q[x & 3];
        }
    }
    /* the stars, fewer near the horizon, none round the moon */
    uint32_t s = 0x5EED1234u;
    for (int i = 0; i < 90; i++) {
        float x = fc_randf(&s) * GW, y = fc_randf(&s) * fc_randf(&s) * 170;
        float br = 0.25f + 0.75f * fc_randf(&s) * fc_randf(&s);
        float dx = x - 154, dy = y - 30;
        if (dx * dx + dy * dy < 24 * 24) {
            continue;
        }
        col_t tint = fc_randf(&s) < 0.3f ? (col_t){ 255, 236, 200 } : (col_t){ 220, 230, 255 };
        uint16_t c = c565(tint);
        fd_px(f->bg, (int)x, (int)y, c, (uint32_t)(br * 255));
        if (br > 0.75f) {
            fd_px(f->bg, (int)x - 1, (int)y, c, (uint32_t)(br * 80));
            fd_px(f->bg, (int)x + 1, (int)y, c, (uint32_t)(br * 80));
            fd_px(f->bg, (int)x, (int)y - 1, c, (uint32_t)(br * 80));
            fd_px(f->bg, (int)x, (int)y + 1, c, (uint32_t)(br * 80));
        }
    }
    /* the moon: a crescent with a faint halo */
    fd_circle(f->bg, 154, 30, 20, c565((col_t){ 70, 86, 130 }), 22);
    fd_circle(f->bg, 154, 30, 13, c565((col_t){ 90, 104, 150 }), 30);
    fd_circle(f->bg, 154, 30, 8.5f, c565((col_t){ 250, 244, 222 }), 255);
    fd_circle(f->bg, 150.5f, 27.5f, 7.6f, c565(sky_at(28)), 255);
}

/* the bulbs along four sagging garlands, one a tier */
static void place_bulbs(nav_t *f)
{
    static const int PER[4] = { 4, 6, 7, 9 };
    uint32_t s = 0xB0B0u;
    f->nbulb = 0;
    for (int i = 0; i < 4; i++) {
        const tier_t *t = &TIERS[i];
        float h = t->yb - t->ya;
        float ye = t->yb - 0.34f * h, sag = 0.20f * h;
        float we = t->hw * (ye - t->ya) / h * 0.86f;
        for (int j = 0; j < PER[i] && f->nbulb < NBULB; j++) {
            float u = -1.0f + 2.0f * (j + 0.5f) / PER[i];
            bulb_t *b = &f->bulb[f->nbulb];
            b->x = TREE_CX + u * we;
            b->y = ye + sag * (1 - u * u);
            b->ph = fc_randf(&s) * 2 * FC_PI;
            b->w = 1.0f + 2.2f * fc_randf(&s);
            b->n = f->nbulb;
            f->nbulb++;
        }
    }
}

static void garlands(nav_t *f)
{
    for (int i = 0; i < 4; i++) {
        const tier_t *t = &TIERS[i];
        float h = t->yb - t->ya;
        float ye = t->yb - 0.34f * h, sag = 0.20f * h;
        float we = t->hw * (ye - t->ya) / h * 0.92f;
        float px = 0, py = 0;
        for (int j = 0; j <= 16; j++) {
            float u = -1.0f + 2.0f * j / 16;
            float x = TREE_CX + u * we, y = ye + sag * (1 - u * u);
            if (j) {
                fd_line(f->bg, px, py, x, y, 0.9f, c565((col_t){ 150, 122, 64 }), 120);
            }
            px = x;
            py = y;
        }
    }
}

static void pine(nav_t *f, float cx, float base, float s)
{
    tree_t tr = { cx, base, s };
    draw_tree(f->bg, f->cell, &tr, 0.85f);
}

static void cabin(nav_t *f, int cx, float base)
{
    int b = (int)base + 2;
    col_t wood = { 92, 56, 34 }, roof = { 58, 34, 28 };
    rect(f->bg, f->cell, cx + 6, b - 34, cx + 10, b - 22, (col_t){ 70, 50, 44 }, C_SOLID);    /* chimney */
    for (int y = b - 16; y < b; y++) {
        for (int x = cx - 15; x < cx + 15; x++) {
            col_t c = scalec(wood, ((y - b) % 4 == 0 ? 0.7f : 1.0f) * (0.8f + 0.2f * (x - cx + 15) / 30.0f));
            f->bg[y * GW + x] = c565(c);
            f->cell[y * GW + x] = C_SOLID;
        }
    }
    for (int y = b - 31; y < b - 15; y++) {
        float half = 19.0f * (y - (b - 31)) / 16.0f;
        for (int x = (int)(cx - half); x <= (int)(cx + half); x++) {
            f->bg[y * GW + x] = c565(scalec(roof, 0.85f + 0.3f * (x > cx)));
            f->cell[y * GW + x] = C_SOLID;
        }
    }
    /* a lit window and a door */
    fd_circle(f->bg, cx - 7, b - 9, 10, c565((col_t){ 255, 170, 70 }), 36);
    rect(f->bg, NULL, cx - 10, b - 12, cx - 4, b - 6, (col_t){ 255, 200, 110 }, 0);
    rect(f->bg, NULL, cx - 7, b - 12, cx - 6, b - 6, (col_t){ 120, 70, 30 }, 0);
    rect(f->bg, NULL, cx + 3, b - 11, cx + 9, b, (col_t){ 50, 30, 20 }, 0);
}

/* The still scene into f->bg and its solids into the grid (the snow in it
 * is cleared). */
static void build_scene(nav_t *f)
{
    memset(f->cell, 0, GW * GH);
    memset(f->rowcnt, 0, sizeof(f->rowcnt));
    f->grains = 0;
    sky(f);
    if (f->tree) {
        ground(f, ground_tree, 1.0f);
        rect(f->bg, f->cell, (int)TREE_CX - 5, (int)TREE_BASE - 4, (int)TREE_CX + 5, 209,
             (col_t){ 70, 42, 24 }, C_SOLID);
        draw_tree(f->bg, f->cell, &BIG_TREE, 1.0f);
        garlands(f);
        present(f->bg, f->cell, 42, 195, 60, 210, (col_t){ 196, 32, 44 }, (col_t){ 240, 200, 90 });
        present(f->bg, f->cell, 112, 199, 126, 210, (col_t){ 44, 84, 190 }, (col_t){ 222, 228, 240 });
        present(f->bg, f->cell, 129, 202, 139, 210, (col_t){ 30, 140, 80 }, (col_t){ 230, 50, 60 });
        place_bulbs(f);
    } else {
        /* far hills with small pines, not solid: the snow falls in front */
        col_t hill = { 66, 80, 120 };
        for (int x = 0; x < GW; x++) {
            float hy = far_hills(x);
            for (int y = (int)hy; y < GH; y++) {
                col_t c = scalec(hill, 1.0f - 0.25f * LV_CLAMP(0.0f, (y - hy) / 30.0f, 1.0f));
                f->bg[y * GW + x] = c565d(c, x, y);
            }
        }
        static const float FAR[6][2] = { { 12, 0.22f }, { 24, 0.30f }, { 56, 0.24f },
                                         { 138, 0.26f }, { 150, 0.33f }, { 172, 0.22f } };
        for (int i = 0; i < 6; i++) {
            tree_t tr = { FAR[i][0], far_hills((int)FAR[i][0]) + 2, FAR[i][1] };
            draw_tree(f->bg, NULL, &tr, 0.38f);
        }
        ground(f, ground_winter, 0.92f);
        pine(f, 28, ground_winter(28) + 1, 0.62f);
        pine(f, 160, ground_winter(160) + 1, 0.5f);
        cabin(f, 104, ground_winter(104));
        f->nbulb = 0;
    }
    /* where snow sticks to the tree: next to it, worked out once, from the
     * tree's cells outwards (reading nine neighbours of every cell in PSRAM
     * was most of create() on the watch) */
    memset(f->nt, 0, GW * GH);
    for (int y = 0; y < GH; y++) {
        const uint8_t *row = f->cell + y * GW;
        for (int x = 0; x < GW; x++) {
            if (row[x] != C_TREE) {
                continue;
            }
            for (int j = LV_MAX(0, y - 1); j <= LV_MIN(GH - 1, y + 1); j++) {
                uint8_t *n = f->nt + j * GW;
                for (int i = LV_MAX(0, x - 1); i <= LV_MIN(GW - 1, x + 1); i++) {
                    n[i] = 1;
                }
            }
        }
    }
    memset(f->nact, 1, GH);
    f->full = true;
}

/* -------------------------------------------------------------------------- */
/* The snow on the ground                                                     */
/* -------------------------------------------------------------------------- */

/* A change at row y: it and its neighbours are drawn again (a grain's shade
 * depends on the cell above it) and looked at by the automaton's next step. */
static inline void touch_row(nav_t *f, int y)
{
    for (int j = LV_MAX(0, y - 1); j <= LV_MIN(GH - 1, y + 1); j++) {
        f->dirty[j] = 1;
        f->nact[j] = 1;
    }
}

static inline void put_grain(nav_t *f, int x, int y)
{
    f->cell[y * GW + x] = (uint8_t)(1 + (fc_rand(&f->seed) & 3));
    f->rowcnt[y]++;
    f->grains++;
    touch_row(f, y);
}

static inline bool touches_tree(const nav_t *f, int x, int y)
{
    return f->nt[y * GW + x] != 0;
}

static inline bool empty(const nav_t *f, int x, int y)
{
    return x >= 0 && y >= 0 && x < GW && y < GH && f->cell[y * GW + x] == 0;
}

#define SEED_Y      92              /* the snow already there falls from here */

/* the first occupied row of column x from y down */
static int col_floor(const nav_t *f, int x, int y)
{
    while (y < GH && f->cell[y * GW + x] == 0) {
        y++;
    }
    return y;
}

/* A grain dropped at column x, falling until it rests: for the snow that is
 * already there when the face appears. 'top' is each column's first occupied
 * row from SEED_Y, so a fall is a jump, not a walk (create() runs every time
 * an app closes). */
static void drop_settle(nav_t *f, int16_t *top, int x)
{
    int y = top[x] - 1;
    if (y < SEED_Y) {
        return;
    }
    for (int it = 0; it < 400; it++) {
        if (empty(f, x, y + 1)) {
            /* above the column's top it is a jump; under an overhang (a
             * tier's edge) a walk */
            y = y + 1 < top[x] ? top[x] - 1 : col_floor(f, x, y + 1) - 1;
            continue;
        }
        if (y + 1 >= GH || touches_tree(f, x, y)) {
            break;
        }
        int s = (fc_rand(&f->seed) & 1) ? 1 : -1;
        if (empty(f, x + s, y + 1)) {
            x += s;
            y++;
        } else if (empty(f, x - s, y + 1)) {
            x -= s;
            y++;
        } else if (empty(f, x + s, y) && empty(f, x + 2 * s, y + 1)) {
            x += s;                     /* the automaton's ~27 degrees */
        } else if (empty(f, x - s, y) && empty(f, x - 2 * s, y + 1)) {
            x -= s;
        } else {
            break;
        }
    }
    put_grain(f, x, y);
    if (y < top[x]) {
        top[x] = (int16_t)y;
    }
}

static void preseed(nav_t *f)
{
    int16_t top[GW];
    for (int x = 0; x < GW; x++) {
        top[x] = (int16_t)col_floor(f, x, SEED_Y);
    }
    int n = snow_cap(f) * 55 / 100;
    for (int i = 0; i < n; i++) {
        drop_settle(f, top, (int)(fc_randf(&f->seed) * GW));
    }
    memset(f->nact, 1, GH);
    f->awake = true;
}

/* One step of the automaton. Returns how many grains moved. */
static int ca_step(nav_t *f)
{
    int d = f->dir;
    int gx = DIRS[d][0], gy = DIRS[d][1];
    int lx = DIRS[(d + 1) & 7][0], ly = DIRS[(d + 1) & 7][1];
    int rx = DIRS[(d + 7) & 7][0], ry = DIRS[(d + 7) & 7][1];
    if (++f->pass == 0) {
        f->pass = 1;
        memset(f->stamp, 0, GW * GH);
    }
    int moved = 0;
    /* from the "bottom" up, so a column falls in one pass */
    int y0 = gy > 0 ? GH - 1 : 0, y1 = gy > 0 ? -1 : GH, ys = gy > 0 ? -1 : 1;
    bool rev = gx > 0 || (gx == 0 && (f->pass & 1));
    int x0 = rev ? GW - 1 : 0, x1 = rev ? -1 : GW, xs = rev ? -1 : 1;
    for (int y = y0; y != y1; y += ys) {
        if (!f->rowcnt[y] || !f->act[y]) {
            continue;
        }
        uint8_t *row = f->cell + y * GW;
        for (int x = x0; x != x1; x += xs) {
            uint8_t v = row[x];
            if (!IS_GRAIN(v) || f->stamp[y * GW + x] == f->pass) {
                continue;
            }
            int nx = x + gx, ny = y + gy;
            bool go = empty(f, nx, ny);
            if (!go) {
                /* standing, the snow on the branches stays put */
                if (d == 0 && touches_tree(f, x, y)) {
                    continue;
                }
                bool flip = ((x + y + f->pass) & 1) != 0;
                int ax = flip ? rx : lx, ay = flip ? ry : ly;
                int bx = flip ? lx : rx, by = flip ? ly : ry;
                if (empty(f, x + ax, y + ay)) {
                    nx = x + ax; ny = y + ay; go = true;
                } else if (empty(f, x + bx, y + by)) {
                    nx = x + bx; ny = y + by; go = true;
                } else if (!(d & 1)) {
                    /* snow rests at ~27 degrees, not sand's 45: a step
                     * across where the next cell over has a drop */
                    int sx = gy ? 1 : 0, sy = gy ? 0 : 1;
                    if (flip) { sx = -sx; sy = -sy; }
                    for (int k = 0; k < 2 && !go; k++, sx = -sx, sy = -sy) {
                        if (empty(f, x + sx, y + sy) && empty(f, x + 2 * sx + gx, y + 2 * sy + gy)) {
                            nx = x + sx; ny = y + sy; go = true;
                        }
                    }
                }
            }
            if (go) {
                f->cell[ny * GW + nx] = v;
                f->stamp[ny * GW + nx] = f->pass;
                row[x] = 0;
                f->rowcnt[y]--;
                f->rowcnt[ny]++;
                touch_row(f, y);
                if (ny != y) {
                    touch_row(f, ny);
                }
                moved++;
            }
        }
    }
    return moved;
}

/* Two steps of the automaton, each only over the rows something changed
 * near in the step before; asleep when nothing did. */
static void ca_run(nav_t *f)
{
    for (int s = 0; s < 2; s++) {
        memcpy(f->act, f->nact, GH);
        memset(f->nact, 0, GH);
        bool any = false;
        for (int y = 0; y < GH && !any; y++) {
            any = f->act[y] != 0;
        }
        if (!any) {
            f->awake = false;
            return;
        }
        ca_step(f);
    }
}

/* Gravity quantised to the eight directions; within FLAT_DEG of down it is
 * down, so the IMU's noise does not stir the heaps. */
static int quantise(const nav_t *f)
{
    float ang = atan2f(-f->hx, f->hy) * (180.0f / FC_PI);    /* 0 down, + clockwise */
    if (fabsf(ang) < FLAT_DEG) {
        return 0;
    }
    int d = (int)floorf(ang / 45.0f + 0.5f);
    if (d == 0) {
        d = ang > 0 ? 1 : -1;
    }
    return (d % 8 + 8) % 8;
}

/* -------------------------------------------------------------------------- */
/* The snow in the air                                                        */
/* -------------------------------------------------------------------------- */

/* the screen's extent along "down" and across it, from its centre */
static void extents(const nav_t *f, float *down, float *across)
{
    *down = fabsf(f->hx) * (GW / 2.0f) + fabsf(f->hy) * (GH / 2.0f);
    *across = fabsf(f->hy) * (GW / 2.0f) + fabsf(f->hx) * (GH / 2.0f);
}

/* A flake born upwind, above the screen; 'anywhere' spreads it over the
 * whole height instead (the face appearing). */
static void spawn(nav_t *f, flake_t *p, bool anywhere)
{
    float down, across;
    extents(f, &down, &across);
    float along = anywhere ? (fc_randf(&f->seed) * 2 - 1) * down
                           : -down - 4 - fc_randf(&f->seed) * 30;
    float side = (fc_randf(&f->seed) * 2 - 1) * (across + 12);
    p->x = GW / 2.0f + f->hx * along - f->hy * side;
    p->y = GH / 2.0f + f->hy * along + f->hx * side;
    p->z = 0.3f + 0.7f * fc_randf(&f->seed);
    p->ph = fc_randf(&f->seed) * 2 * FC_PI;
    float sp = 10 + 20 * p->z;
    p->vx = f->hx * sp;
    p->vy = f->hy * sp;
    p->alive = 1;
    p->lifted = 0;
}

static void flakes_fill(nav_t *f)
{
    int want = ambient_flakes(f), have = 0;
    for (int i = 0; i < f->nfl; i++) {
        have += f->fl[i].alive && !f->fl[i].lifted;
    }
    for (int i = 0; i < MAXP && have < want; i++) {
        if (!f->fl[i].alive) {
            spawn(f, &f->fl[i], true);
            have++;
            if (i >= f->nfl) f->nfl = i + 1;
        }
    }
}

/* Lands a flake at (x, y) or the nearest free cell against gravity. */
static bool land(nav_t *f, int x, int y)
{
    int ux = -DIRS[f->dir][0], uy = -DIRS[f->dir][1];
    for (int k = 0; k < 4; k++) {
        if (empty(f, x, y)) {
            if (f->grains < snow_cap(f)) {
                put_grain(f, x, y);     /* wakes its rows */
                f->awake = true;
            }
            return true;
        }
        x += ux;
        y += uy;
    }
    return false;
}

/* Moves the flakes 'dt' seconds; the near ones land on what they touch. */
static void flakes_step(nav_t *f, float dt)
{
    float down, across;
    extents(f, &down, &across);
    int want = ambient_flakes(f), ambient = 0;
    int last = 0;
    for (int i = 0; i < f->nfl; i++) {
        flake_t *p = &f->fl[i];
        if (!p->alive) {
            continue;
        }
        if (!p->lifted && ++ambient > want) {
            p->alive = 0;                       /* less snow on the page */
            continue;
        }
        last = i + 1;
        /* towards its fall: along gravity, swaying across it */
        float sp = 10 + 20 * p->z;
        float sway = 7.0f * sinf(f->t * (0.9f + 0.5f * p->z) + p->ph);
        float tx = f->hx * sp - f->hy * sway, ty = f->hy * sp + f->hx * sway;
        float k = LV_MIN(1.0f, dt * (p->lifted ? 1.6f : 4.0f));
        p->vx += (tx - p->vx) * k;
        p->vy += (ty - p->vy) * k;
        float nx = p->x + p->vx * dt, ny = p->y + p->vy * dt;
        bool solid_hits = p->lifted || p->z >= NEAR_Z;
        if (solid_hits) {
            /* in steps of a pixel at most: a flake must not cross a ledge */
            float dx = nx - p->x, dy = ny - p->y;
            int n = (int)LV_MAX(fabsf(dx), fabsf(dy)) + 1;
            float cx = p->x, cy = p->y;
            bool done = false;
            for (int s = 1; s <= n && !done; s++) {
                float qx = p->x + dx * s / n, qy = p->y + dy * s / n;
                int ix = (int)floorf(qx), iy = (int)floorf(qy);
                if (ix >= 0 && iy >= 0 && ix < GW && iy < GH && f->cell[iy * GW + ix]) {
                    int px = (int)floorf(cx), py = (int)floorf(cy);
                    if (px >= 0 && py >= 0 && px < GW && py < GH) {
                        land(f, px, py);
                    }
                    done = true;
                }
                cx = qx;
                cy = qy;
            }
            if (done) {
                if (p->lifted) {
                    p->alive = 0;
                } else {
                    spawn(f, p, false);
                }
                continue;
            }
        }
        p->x = nx;
        p->y = ny;
        if (p->lifted) {
            /* shaken snow stays on the screen: the walls stop it */
            if (p->x < 0) { p->x = 0; p->vx = fabsf(p->vx) * 0.3f; }
            if (p->x > GW - 0.01f) { p->x = GW - 0.01f; p->vx = -fabsf(p->vx) * 0.3f; }
            if (p->y < 0) { p->y = 0; p->vy = fabsf(p->vy) * 0.3f; }
            if (p->y > GH - 0.01f) { p->y = GH - 0.01f; p->vy = -fabsf(p->vy) * 0.3f; }
            int ix = (int)p->x, iy = (int)p->y;
            /* against a wall in the direction of the fall: it rests there */
            int fx = ix + DIRS[f->dir][0], fy = iy + DIRS[f->dir][1];
            if ((fx < 0 || fy < 0 || fx >= GW || fy >= GH) &&
                p->vx * f->hx + p->vy * f->hy > 0) {
                if (!land(f, ix, iy)) {
                    /* nowhere to land: melted */
                }
                p->alive = 0;
            }
            continue;
        }
        /* past the far side, or far off across: born again upwind */
        float rx = p->x - GW / 2.0f, ry = p->y - GH / 2.0f;
        float along = rx * f->hx + ry * f->hy, side = -rx * f->hy + ry * f->hx;
        if (along > down + 2 || fabsf(side) > across + 40 || along < -down - 80) {
            spawn(f, p, false);
        }
    }
    f->nfl = last;
    flakes_fill(f);
}

/* A shake: a share of the snow on the ground thrown up, against gravity. */
static void lift(nav_t *f, float frac)
{
    if (f->grains == 0) {
        return;
    }
    uint32_t p = (uint32_t)(LV_CLAMP(0.0f, frac, 1.0f) * 65535);
    int slot = 0;
    for (int y = 0; y < GH; y++) {
        if (!f->rowcnt[y]) {
            continue;
        }
        uint8_t *row = f->cell + y * GW;
        for (int x = 0; x < GW; x++) {
            if (!IS_GRAIN(row[x]) || (fc_rand(&f->seed) & 0xFFFF) > p) {
                continue;
            }
            while (slot < MAXP && f->fl[slot].alive) {
                slot++;
            }
            if (slot >= MAXP) {
                return;
            }
            flake_t *q = &f->fl[slot];
            row[x] = 0;
            f->rowcnt[y]--;
            f->grains--;
            touch_row(f, y);
            float up = 70 + 110 * fc_randf(&f->seed);
            float side = (fc_randf(&f->seed) * 2 - 1) * 45;
            q->x = x + 0.5f;
            q->y = y + 0.5f;
            q->vx = -f->hx * up - f->hy * side;
            q->vy = -f->hy * up + f->hx * side;
            q->z = 0.75f + 0.25f * fc_randf(&f->seed);
            q->ph = fc_randf(&f->seed) * 2 * FC_PI;
            q->alive = 1;
            q->lifted = 1;
            if (slot >= f->nfl) f->nfl = slot + 1;
        }
    }
    f->awake = true;
}

/* -------------------------------------------------------------------------- */
/* Drawing                                                                    */
/* -------------------------------------------------------------------------- */

static const uint32_t LIGHTS[4][5] = {
    { 0xFF3B3B, 0xFFC63A, 0x3AE070, 0x4A9CFF, 0xFF62C8 },   /* coloured */
    { 0xFFD58A, 0xFFE6B0, 0xFFC870, 0xFFD58A, 0xFFE6B0 },   /* warm white */
    { 0x8CCBFF, 0xE8F4FF, 0x5AA8FF, 0xBCE0FF, 0xE8F4FF },   /* cold */
    { 0xFF3434, 0xFFC84A, 0xFF3434, 0xFFC84A, 0xFF3434 },   /* red and gold */
};

static void draw_bulb(const nav_t *f, uint16_t *b, const bulb_t *u, bool aod)
{
    {
        uint16_t col = fc_hex(LIGHTS[f->cfg.lights][u->n % 5]);
        if (aod) {
            fd_circle(b, u->x, u->y, 1.2f, fc_scale(col, 95), 255);
            return;
        }
        float s = 0.5f + 0.5f * sinf(f->light_tick * (1.0f / LIGHT_HZ) * u->w + u->ph);
        float br = 0.22f + 0.78f * s * s;
        fd_circle(b, u->x, u->y, 4.2f, col, (uint32_t)(80 * br));
        fd_circle(b, u->x, u->y, 1.8f, fc_mix(col, 0xFFFF, (uint32_t)(110 * br)),
                  (uint32_t)(120 + 135 * br));
    }
}

static void draw_bulbs(nav_t *f, uint16_t *b, bool aod)
{
    for (int i = 0; i < f->nbulb; i++) {
        draw_bulb(f, b, &f->bulb[i], aod);
    }
}

static void draw_top_star(nav_t *f, uint16_t *b, bool aod)
{
    float cy = TIERS[0].ya - 2.5f;
    uint16_t gold = fc_hex(0xFFD45A);
    if (aod) {
        draw_star(b, TREE_CX, cy, 6.5f, fc_scale(gold, 60), 255);
        return;
    }
    float s = 0.5f + 0.5f * sinf(f->light_tick * (1.0f / LIGHT_HZ) * 1.1f);
    fd_circle(b, TREE_CX, cy, 12, gold, (uint32_t)(20 + 26 * s));
    fd_circle(b, TREE_CX, cy, 7, gold, (uint32_t)(30 + 30 * s));
    draw_star(b, TREE_CX, cy, 7.0f, gold, 255);
    fd_circle(b, TREE_CX, cy, 1.6f, 0xFFFF, (uint32_t)(140 + 100 * s));
}

static void draw_grains(nav_t *f, uint16_t *b, const uint8_t *rows)
{
    static const uint32_t SURF[4] = { 0xF6F9FF, 0xFFFFFF, 0xEEF3FF, 0xF2F6FF };
    static const uint32_t DEEP[4] = { 0xC8D3EA, 0xD0DAEE, 0xC2CEE6, 0xCCD6EC };
    uint16_t surf[4], deep[4];
    for (int i = 0; i < 4; i++) {
        surf[i] = fc_hex(SURF[i]);
        deep[i] = fc_hex(DEEP[i]);
    }
    int ux = -DIRS[f->dir][0], uy = -DIRS[f->dir][1];
    for (int y = 0; y < GH; y++) {
        if (!f->rowcnt[y] || !rows[y]) {
            continue;
        }
        const uint8_t *row = f->cell + y * GW;
        uint16_t *o = b + y * GW;
        for (int x = 0; x < GW; x++) {
            uint8_t v = row[x];
            if (!IS_GRAIN(v)) {
                continue;
            }
            /* the top of the heap, the side facing "up", is the bright one */
            int ax = x + ux, ay = y + uy;
            bool top = ax < 0 || ay < 0 || ax >= GW || ay >= GH || f->cell[ay * GW + ax] == 0;
            o[x] = top ? surf[v - 1] : deep[v - 1];
        }
    }
}

static void draw_flakes(nav_t *f, uint16_t *b)
{
    uint16_t white = fc_hex(0xF2F6FF);
    for (int i = 0; i < f->nfl; i++) {
        const flake_t *p = &f->fl[i];
        if (!p->alive) {
            continue;
        }
        int x = (int)floorf(p->x), y = (int)floorf(p->y);
        if (x < 0 || y < 0 || x >= GW || y >= GH) {
            continue;
        }
        if (p->z < NEAR_Z && !p->lifted) {
            /* far: behind the tree and the snow */
            if (f->cell[y * GW + x]) {
                continue;
            }
            fd_px(b, x, y, white, (uint32_t)(60 + 110 * (p->z - 0.3f) / (NEAR_Z - 0.3f)));
            continue;
        }
        uint32_t a = (uint32_t)(170 + 85 * (p->z - NEAR_Z) / (1 - NEAR_Z));
        fd_px(b, x, y, white, a);
        if (p->z > 0.86f) {
            /* the big ones wider, not taller: a flake costs one row */
            fd_px(b, x - 1, y, white, a / 2);
            fd_px(b, x + 1, y, white, a / 2);
        }
    }
}

/* the rows the flakes are on now */
static void flake_rows(const nav_t *f, uint8_t *rows)
{
    memset(rows, 0, GH);
    for (int i = 0; i < f->nfl; i++) {
        const flake_t *p = &f->fl[i];
        int y = (int)floorf(p->y);
        if (p->alive && y >= 0 && y < GH && p->x >= -1 && p->x < GW + 1) {
            rows[y] = 1;
        }
    }
}

static bool rows_hit(const uint8_t *rows, float y0, float y1)
{
    for (int y = LV_MAX(0, (int)y0); y <= LV_MIN(GH - 1, (int)y1); y++) {
        if (rows[y]) {
            return true;
        }
    }
    return false;
}

/* fd_show() over the rows marked only: the others are as on the screen */
static int show_rows(fc_t *fc, const uint16_t *work, const uint8_t *rows)
{
    enum { GAP = 6 };
    int bx0 = FC_SW, bx1 = -1, by0 = -1, last = -1, n = 0;
    for (int y = 0; y <= FC_SH; y++) {
        bool diff = false;
        int a = 0, b = FC_SW - 1;
        if (y < FC_SH && rows[y]) {
            uint16_t *dst = fc->small + y * FC_SW;
            const uint16_t *src = work + y * FC_SW;
            if (memcmp(dst, src, FC_SW * sizeof(uint16_t)) != 0) {
                diff = true;
                n++;
                while (dst[a] == src[a]) a++;
                while (dst[b] == src[b]) b--;
                memcpy(dst + a, src + a, (size_t)(b - a + 1) * sizeof(uint16_t));
            }
        }
        if (diff) {
            if (by0 < 0) {
                by0 = y;
                bx0 = FC_SW;
                bx1 = -1;
            }
            if (a < bx0) bx0 = a;
            if (b > bx1) bx1 = b;
            last = y;
        } else if (by0 >= 0 && (y - last > GAP || y == FC_SH)) {
            fc_present(fc, bx0, by0, bx1 + 1, last + 1);
            by0 = -1;
        }
    }
    return n;
}

/* Draws again only the rows something changed on: where the flakes are and
 * were, where the snow moved or landed, and the lights' rows when they step
 * (LIGHT_HZ). Each such row is made from the still scene, then the snow, the
 * lights and the flakes over it; the rest of 'work' is never looked at. Of
 * those rows only the ones that differ from the screen are sent. */
static void render(nav_t *f)
{
    fk_t *k = &f->k;
    fk_bench_begin(k);
    uint16_t *w = k->work;
    uint8_t *d = f->dirty, now[GH];
    int tick = (int)(f->t * LIGHT_HZ);
    float star_y = TIERS[0].ya - 2.5f;
    if (f->tree && tick != f->light_tick) {
        f->light_tick = tick;
        for (int i = 0; i < f->nbulb; i++) {
            for (int y = (int)f->bulb[i].y - 5; y <= (int)f->bulb[i].y + 5; y++) {
                d[y] = 1;
            }
        }
        for (int y = (int)star_y - 13; y <= (int)star_y + 13; y++) {
            d[y] = 1;
        }
    }
    flake_rows(f, now);
    for (int y = 0; y < GH; y++) {
        d[y] |= now[y] | f->ovl[y] | f->full;
    }
    memcpy(f->ovl, now, GH);
    for (int y = 0; y < GH; y++) {
        if (d[y]) {
            memcpy(w + y * GW, f->bg + y * GW, GW * sizeof(uint16_t));
        }
    }
    draw_grains(f, w, d);
    if (f->tree) {
        if (rows_hit(d, star_y - 13, star_y + 13)) {
            draw_top_star(f, w, false);
        }
        for (int i = 0; i < f->nbulb; i++) {
            if (rows_hit(d, f->bulb[i].y - 5, f->bulb[i].y + 5)) {
                draw_bulb(f, w, &f->bulb[i], false);
            }
        }
    }
    draw_flakes(f, w);
    int rows = show_rows(&k->fc, w, d);
#ifdef NAVIDAD_LOG
    f->log_rows += (uint32_t)rows;
#endif
    memset(d, 0, GH);
    f->full = false;
#ifdef AOS_SIM_BUILTIN
    fk_bench_end(k, rows);
#else
    (void)rows;
#endif
}

/* Dimmed: black, the tree (or the pines and the window) still and dark. */
static void render_aod(nav_t *f)
{
    uint16_t *w = f->k.work;
    memset(w, 0, GW * GH * sizeof(uint16_t));
    if (f->tree) {
        draw_tree(w, NULL, &BIG_TREE, 0.38f);
        draw_bulbs(f, w, true);
        draw_top_star(f, w, true);
    } else {
        tree_t a = { 28, ground_winter(28) + 1, 0.62f }, b = { 160, ground_winter(160) + 1, 0.5f };
        draw_tree(w, NULL, &a, 0.25f);
        draw_tree(w, NULL, &b, 0.25f);
        int by = (int)ground_winter(104) + 2;
        rect(w, NULL, 94, by - 12, 100, by - 6, (col_t){ 90, 64, 30 }, 0);
    }
    fd_show(&f->k.fc, w);
    f->full = true;                     /* lit again: every row */
}

/* -------------------------------------------------------------------------- */
/* The text                                                                   */
/* -------------------------------------------------------------------------- */

static void set_mask(nav_t *f, int i, const char *txt, const lv_font_t *font, float scale,
                     int cy, uint16_t col)
{
    fc_t *fc = &f->k.fc;
    fc_mask_t old = fc->mask[i];
    fc->mask[i].a = NULL;
    fc->mask[i].w = fc->mask[i].h = 0;
    fc_mask_text(&fc->mask[i], f->k.root, txt, font, scale, FC_W / 2, cy, col, true);
    fc_present_mask(fc, &old);
    free(old.a);
    fc_present_mask(fc, &fc->mask[i]);
}

static void text(nav_t *f, bool force)
{
    struct tm now;
    nav_now(f, &now);
    char hhmm[8], date[24], count[64];
    snprintf(hhmm, sizeof(hhmm), "%02d:%02d", now.tm_hour, now.tm_min);
    snprintf(date, sizeof(date), "%s %d", aos_day_name(now.tm_wday), now.tm_mday);
    count[0] = '\0';
    if (f->cfg.count && (f->tree || in_season(&now))) {
        countdown(&now, count, sizeof(count));
    }
    bool aod = f->k.aod;
    uint16_t tc = aod ? fk_dim_time(fc_hex(0xC8D8FF)) : fc_hex(0xF4F8FF);
    uint16_t dc = aod ? fk_dim_date() : fc_hex(0xB4C4E2);
    uint16_t cc = aod ? fc_mix(fk_dim_date(), fc_hex(0xFFD27A), 60) : fc_hex(0xFFD27A);
    if (force || strcmp(hhmm, f->last_hhmm) != 0) {
        snprintf(f->last_hhmm, sizeof(f->last_hhmm), "%s", hhmm);
        set_mask(f, 0, hhmm, aos_font_huge, 1.6f, TIME_Y, tc);
    }
    if (force || strcmp(date, f->last_date) != 0) {
        snprintf(f->last_date, sizeof(f->last_date), "%s", date);
        set_mask(f, 1, date, aos_font_body, 1.0f, DATE_Y, dc);
    }
    if (force || strcmp(count, f->last_count) != 0) {
        snprintf(f->last_count, sizeof(f->last_count), "%s", count);
        /* a long language (German, the pseudo-language) is made smaller,
         * not cut by the screen's edges */
        lv_point_t sz;
        lv_text_get_size(&sz, count, aos_font_body, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        float sc = sz.x > COUNT_W ? (float)COUNT_W / sz.x : 1.0f;
        set_mask(f, 2, count, aos_font_body, sc, COUNT_Y, cc);
    }
}

/* The scene the date (or the page) wants, made again if it changed. */
static bool check_scene(nav_t *f)
{
    struct tm now;
    nav_now(f, &now);
    bool tree = wants_tree(f, &now);
    if (f->built && tree == f->tree) {
        return false;
    }
    f->tree = tree;
    f->built = true;
    build_scene(f);
    preseed(f);
    return true;
}

/* -------------------------------------------------------------------------- */

/* Gravity, the axis of the snow's fall, and the jolt of a shake. */
static float sense(nav_t *f, uint32_t ms)
{
    float x, y, z;
    if (!aos_watchface_gravity(&x, &y, &z)) {
        x = 0; y = 1; z = 0;
    }
    if (!f->primed) {
        f->ax = f->jx = x;
        f->ay = f->jy = y;
        f->az = f->jz = z;
        f->primed = true;
    }
    float dx = x - f->jx, dy = y - f->jy, dz = z - f->jz;
    float jolt = sqrtf(dx * dx + dy * dy + dz * dz);
    float kj = LV_MIN(1.0f, ms / 250.0f), ka = LV_MIN(1.0f, ms / 400.0f);
    f->jx += dx * kj; f->jy += dy * kj; f->jz += dz * kj;
    f->ax += (x - f->ax) * ka; f->ay += (y - f->ay) * ka; f->az += (z - f->az) * ka;
    /* flat on the wrist the snow leans back to falling down the picture */
    float gx = f->ax, gy = f->ay;
    float m = sqrtf(gx * gx + gy * gy);
    gy += LV_CLAMP(0.0f, (0.6f - m) / 0.6f, 1.0f) * 0.9f;
    m = sqrtf(gx * gx + gy * gy);
    if (m > 0.05f) {
        f->hx = gx / m;
        f->hy = gy / m;
    }
    return jolt;
}

static void frame_body(nav_t *f, uint32_t dt_ms);

/* With NAVIDAD_LOG the log says when the face is made and in how long, every
 * set_aod, the first three frame() calls and, every 10 s lit, how many calls
 * came, how many drew and the rows a frame. It was how c10aac29's still
 * screen on the watch was looked into (bb4df75a: 99 calls in 10 s, 26 ms
 * each, 69-74 rows; the freeze did not come back). Off: it costs nothing. */
static void frame(void *ctx, uint32_t dt_ms)
{
    nav_t *f = ctx;
    if (!f) {
        return;
    }
#ifdef NAVIDAD_LOG
    uint32_t t0 = (uint32_t)aos_hal_uptime_ms();
    if (f->log_first < 3) {
        NAV_LOG("frame %u: dt %u, aod %d, acc %u", (unsigned)f->log_first,
                (unsigned)dt_ms, (int)f->k.aod, (unsigned)f->acc);
    }
    f->log_calls++;
#endif
    frame_body(f, dt_ms);
#ifdef NAVIDAD_LOG
    uint32_t t1 = (uint32_t)aos_hal_uptime_ms();
    f->log_ms += t1 - t0;
    if (f->log_first < 3) {
        NAV_LOG("frame %u done in %u ms", (unsigned)f->log_first, (unsigned)(t1 - t0));
        f->log_first++;
    }
    if (t1 - f->log_t0 >= 10000) {
        NAV_LOG("10 s: %u calls, %u drawn, %u ms inside, %u rows a frame",
                (unsigned)f->log_calls, (unsigned)f->log_drawn, (unsigned)f->log_ms,
                (unsigned)(f->log_drawn ? f->log_rows / f->log_drawn : 0));
        f->log_t0 = t1;
        f->log_calls = f->log_drawn = f->log_ms = f->log_rows = 0;
    }
#endif
}

static void frame_body(nav_t *f, uint32_t dt_ms)
{
    if (f->k.aod) {
        return;
    }
    f->acc += dt_ms;
    if (f->acc < STEP_MS - 10) {
        return;
    }
#ifdef NAVIDAD_LOG
    f->log_drawn++;
#endif
    uint32_t ms = LV_MIN(f->acc, 200u);
    f->acc = 0;
    float dt = ms / 1000.0f;
    f->t += dt;

    /* after a gap (the screen dimmed, the picker, an overlay) the watch may
     * have turned a lot: that is not a shake, so the low-passes start again
     * from the first reading (the host clamps dt_ms, so the uptime says it) */
    uint32_t up = (uint32_t)aos_hal_uptime_ms();
    if (up - f->frame_up > 400) {
        f->primed = false;
    }
    f->frame_up = up;
    float jolt = sense(f, ms);
    int d = quantise(f);
    if (d != f->dir) {
        f->dir = d;
        f->awake = true;
        memset(f->nact, 1, GH);         /* the whole heap may slide now */
        for (int y = 0; y < GH; y++) {
            f->dirty[y] |= f->rowcnt[y] != 0;   /* and its bright side turned */
        }
    }
    if (jolt > SHAKE_G) {
        lift(f, LV_MIN(0.6f, 0.15f + (jolt - SHAKE_G) * 0.8f));
    }
#ifdef AOS_SIM_BUILTIN
    if (f->shake_at && aos_hal_uptime_ms() >= f->shake_at) {
        f->shake_at = 0;
        lift(f, 0.7f);
    }
#endif
    flakes_step(f, dt);
    if (f->awake) {
        ca_run(f);
    }
    render(f);
}

static void *create(lv_obj_t *root)
{
#ifdef NAVIDAD_LOG
    uint32_t t_create = (uint32_t)aos_hal_uptime_ms();
#endif
    nav_t *f = lv_malloc_zeroed(sizeof(nav_t));
    if (!f) {
        return NULL;
    }
    f->bg = malloc(GW * GH * sizeof(uint16_t));         /* PSRAM, 82 KB */
    f->cell = calloc(GW * GH, 1);                       /* 41 KB */
    f->stamp = calloc(GW * GH, 1);                      /* 41 KB */
    f->nt = calloc(GW * GH, 1);                         /* 41 KB */
    f->fl = calloc(MAXP, sizeof(flake_t));              /* 123 KB */
    if (!f->bg || !f->cell || !f->stamp || !f->nt || !f->fl || !fk_init(&f->k, root, "navidad")) {
        free(f->bg);
        free(f->cell);
        free(f->stamp);
        free(f->nt);
        free(f->fl);
        lv_free(f);
        return NULL;
    }
    f->seed = (uint32_t)aos_hal_uptime_ms() * 2654435761u | 1u;
#ifdef AOS_SIM_BUILTIN
    const char *when = getenv("NAVIDAD_FECHA");
    if (when) {
        int y, mo, d, h = 12, mi = 0;
        if (sscanf(when, "%d-%d-%d %d:%d", &y, &mo, &d, &h, &mi) >= 3) {
            struct tm real;
            aos_hal_time_now(&real);
            int64_t want = (int64_t)days_from_civil(y, mo, d) * 1440 + h * 60 + mi;
            int64_t have = (int64_t)days_from_civil(real.tm_year + 1900, real.tm_mon + 1, real.tm_mday) * 1440 +
                           real.tm_hour * 60 + real.tm_min;
            f->off_min = (int32_t)(want - have);
        }
    }
    const char *shake = getenv("NAVIDAD_SACUDIDA");
    if (shake) {
        f->shake_at = (uint32_t)atoi(shake);
    }
    const char *seed = getenv("NAVIDAD_SEED");
    if (seed) {
        f->seed = (uint32_t)atoi(seed) | 1u;
    }
#endif
    cfg_load(f);
    f->cfg_ms = (uint32_t)aos_hal_uptime_ms();
    f->hx = 0;
    f->hy = 1;
    sense(f, 1000);
    f->dir = quantise(f);
    check_scene(f);
    flakes_fill(f);
    text(f, true);
    render(f);
#ifdef NAVIDAD_LOG
    f->log_t0 = (uint32_t)aos_hal_uptime_ms();
    NAV_LOG("made in %u ms (%d grains, frame_ms %d)", (unsigned)(f->log_t0 - t_create),
            f->grains, STEP_MS);
#endif
    return f;
}

static void refresh(void *ctx, const struct tm *now_unused)
{
    (void)now_unused;
    nav_t *f = ctx;
    if (!f) {
        return;
    }
    uint32_t up = (uint32_t)aos_hal_uptime_ms();
    bool force = false;
    if (!f->k.aod && up - f->cfg_ms > 10000) {
        f->cfg_ms = up;
        if (cfg_load(f)) {
            check_scene(f);
            flakes_fill(f);
            f->full = true;
            force = true;
        }
    }
    struct tm now;
    nav_now(f, &now);
    if (now.tm_mday != f->last_mday) {
        f->last_mday = now.tm_mday;
        if (check_scene(f)) {
            if (f->k.aod) {
                render_aod(f);
            }
            force = true;
        }
    }
    text(f, force);
}

static void set_aod(void *ctx, bool aod)
{
    nav_t *f = ctx;
    if (f) {
        NAV_LOG("set_aod %d (was %d)", (int)aod, (int)f->k.aod);
    }
    if (!f || f->k.aod == aod) {
        return;
    }
    f->k.aod = aod;
    if (aod) {
        render_aod(f);
    } else {
        f->cfg_ms = (uint32_t)aos_hal_uptime_ms();
        if (cfg_load(f)) {
            check_scene(f);
            flakes_fill(f);
        }
        f->acc = 0;
        f->primed = false;              /* a raised wrist is not a shake */
        render(f);
    }
    text(f, true);
}

static void destroy(void *ctx)
{
    nav_t *f = ctx;
    if (!f) {
        return;
    }
    fk_deinit(&f->k);
    free(f->bg);
    free(f->cell);
    free(f->stamp);
    free(f->nt);
    free(f->fl);
    lv_free(f);
}

static bool navidad_get(aos_watchface_t *face)
{
    face->id       = FACE_ID;
    face->name     = N_("Navidad");
    face->create   = create;
    face->refresh  = refresh;
    face->set_aod  = set_aod;
    face->destroy  = destroy;
    face->frame    = frame;
    face->frame_ms = STEP_MS;
    return true;
}

AOS_FACE_ENTRY(navidad_get);
