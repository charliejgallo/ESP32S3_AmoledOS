/*
 * AmoledOS - Generative art: figures that draw themselves round the time and
 * change as it goes.
 *
 * Five styles, and a sixth that takes them in turn:
 *
 *   - spirograph: hypotrochoids and epitrochoids traced by a pen at an even
 *     pace; when one closes, the next starts with other gears, over the old
 *     one as it fades;
 *   - Lissajous: a pen on two sines whose frequencies come from the time (1,
 *     2 or 3 across as the hours go round, that plus one plus the quarter of
 *     the hour down), the phase between them drifting so the figure turns
 *     slowly; its trail is as long as the figure;
 *   - fractal: a slow dive into the Mandelbrot set, each view computed a few
 *     rows a frame from the middle outwards, under a budget of iterations a
 *     frame, and the next view a little deeper;
 *   - tree: a fractal tree that grows a level at a time, all its tips at
 *     once, and blossoms at the end;
 *   - flow: threads of colour left by particles that follow a field of
 *     smooth noise, the field changing slowly.
 *
 * The canvas: every half-resolution cell (184x224, face_common.h's scene) has
 * a level of ink (0..255) and a tone (0..255, a place on the palette). What is
 * drawn adds ink; a table of 256 tones x 64 levels gives the colour, the
 * freshest ink going to white. Strokes fade by a few levels at a time, a band
 * of rows a frame, so the cost of fading is fixed and a black row costs
 * nothing. Only the rows that changed are made into colours and presented.
 * The time is face_clock.h's mask, with its dark halo, over everything.
 *
 * Every 'renovar' seconds (and on a tap) the drawing dissolves in two seconds
 * and a new one starts: other parameters, the next palette if it changes by
 * itself, the next style if they take turns. Dimmed: the last drawing, very
 * faint, still, and the time in grey.
 *
 * Settings: face_generativo.cfg beside the face, key=value lines written by
 * its page in the portal (estilo, paleta, velocidad, renovar). Read when the
 * face is made, when the screen lights and every 10 s while lit. The style it
 * is on when taking turns is the preference gen_turno, so coming back from an
 * app does not start the round again.
 *
 * In the simulator: GEN_ESTILO=<style> forces one, GEN_SECS=<s> runs that
 * many seconds before the first frame (for screenshots), GEN_PALETA=<name>
 * the palette, GEN_SEED=<n> the randomness; FK_BENCH=1 prints the rows a
 * frame.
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

#define FACE_ID     "face.generativo"
#define CFG_FILE    "face_generativo.cfg"
#define PREF_TURN   "gen_turno"
#define FRAME_MS    50              /* the host's rate; each style paces itself */
#define SW          FC_SW
#define SH          FC_SH
#define NLVL        64              /* levels of the colour table */
#define GAP         6               /* clean rows cheaper to send than to split */
#define DISSOLVE_S  2.0f            /* a drawing's ink fades in this at renewal */
#define FRACT_BUDGET 80000          /* Mandelbrot iterations a frame */
#define NPART       40              /* the flow's particles */
#define MAXB        512             /* the tree's growing tips */
#define GX          6               /* the flow's noise lattice */
#define GY          7

enum { ST_ESPIRO, ST_LISSA, ST_FRACTAL, ST_ARBOL, ST_FLUJO, NSTYLE, ST_TURNO = NSTYLE };

static const char *const STYLE_KEY[NSTYLE + 1] = {
    "espirografo", "lissajous", "fractal", "arbol", "flujo", "alternar"
};
static const char *const STYLE_NAME[NSTYLE] = {
    N_("Espirógrafo"), N_("Lissajous"), N_("Fractal"), N_("Árbol"), N_("Flujo")
};
/* the order they take turns in */
static const uint8_t TURN[NSTYLE] = { ST_ESPIRO, ST_FLUJO, ST_LISSA, ST_ARBOL, ST_FRACTAL };
/* ms between steps: the pen styles touch few rows and go at 20 a second, the
 * ones that touch the whole screen slower */
static const uint16_t STEP[NSTYLE] = { 50, 66, 50, 66, 125 };
/* how long ink lasts, s (0: until the renewal) */
static const float LIFE[NSTYLE] = { 70.0f, 5.0f, 0.0f, 0.0f, 28.0f };

/* Palettes: five stops each, walked there and back so every palette is a
 * ring and a tone can wrap round without a seam. */
#define NSTOP 5
static const struct {
    const char *key;
    uint32_t    stop[NSTOP];
} PAL[] = {
    { "arcoiris", { 0xFF3040, 0xFFC020, 0x30E070, 0x2090FF, 0xB040FF } },
    { "neon",     { 0xFF2AD0, 0x9A40FF, 0x2A6AFF, 0x00E0FF, 0x40FFB0 } },
    { "aurora",   { 0x20FF90, 0x10C8C0, 0x2070E0, 0x8040E0, 0xE050C0 } },
    { "fuego",    { 0xB01008, 0xF04010, 0xFF9020, 0xFFD040, 0xFFF0B0 } },
    { "oceano",   { 0x0830A0, 0x1070D0, 0x10B0D0, 0x40E0D0, 0xC0F8FF } },
    { "pastel",   { 0xFFA0B8, 0xFFD0A0, 0xC8F0A0, 0xA0D8FF, 0xD0B0FF } },
    { "oro",      { 0x803000, 0xC06A10, 0xE8A030, 0xFFD070, 0xFFF4D0 } },
};
#define NPAL ((int)(sizeof(PAL) / sizeof(PAL[0])))
#define PAL_AUTO (-1)

typedef struct {
    int      style;         /* 0..NSTYLE-1, or ST_TURNO */
    int      pal;           /* 0..NPAL-1, or PAL_AUTO */
    int      speed;         /* 0 slow, 1 normal, 2 fast */
    int      renew;         /* s */
} cfg_t;

typedef struct { float x, y, life; } part_t;
typedef struct { float x, y, ang, len; } branch_t;

typedef struct {
    fk_t       k;
    cfg_t      cfg;
    char       cfg_sig[256];
    uint32_t   cfg_ms;
    uint32_t   seed;

    uint8_t   *lvl;         /* SW x SH, the ink */
    uint8_t   *tone;        /* SW x SH, where on the palette */
    uint16_t  *lut;         /* 256 tones x NLVL levels */
    int16_t    dmin[SH], dmax[SH];  /* what changed on each row since shown */
    uint8_t    on[SH];      /* whether the row has any ink */
    bool       pre;         /* running ahead: nothing is shown */

    /* fading: a band of rows a step, the whole screen every 'cycle' s */
    float      life, cycle, rows_acc, dec_acc;
    int        fade_y, dec;

    int        style;       /* the one drawing now */
    int        turn;        /* where in TURN, when they take turns */
    int        pal;         /* the palette in use */
    uint32_t   acc;         /* ms since the last step */
    float      age;         /* s since this drawing started */
    bool       dissolving;
    float      dis_t;

    /* spirograph */
    struct {
        float R, r, d, scale, rot, t, tend, pause;
        bool  epi;
        uint8_t hue0;
        float lx, ly;
    } sp;
    /* Lissajous */
    struct {
        float px, py, phi, af, bf, lx, ly;
        bool  started;
        uint8_t hue0;
    } li;
    /* fractal */
    struct {
        float cx, cy, w;
        int   row, maxit;
        int   nmin, nmin_next;  /* the fewest iterations in the last view, this one */
        uint8_t hue0;
    } fr;
    /* tree */
    struct {
        branch_t *cur, *nxt;
        int   ncur, depth, maxdepth;
        float p, len0, ratio, spread, w0;
        bool  done;
        uint8_t hue0;
    } tr;
    /* flow */
    struct {
        part_t p[NPART];
        float  a[(GX + 1) * (GY + 1)], b[(GX + 1) * (GY + 1)];
        float  blend, turn;
        uint8_t hue0;
    } fl;
} gen_t;

static float speed_k(const gen_t *g)
{
    static const float K[3] = { 0.5f, 1.0f, 2.0f };
    return K[g->cfg.speed];
}

static float rnd(gen_t *g)
{
    return fc_randf(&g->seed);
}

static float rnd_in(gen_t *g, float a, float b)
{
    return a + (b - a) * rnd(g);
}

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

static int pal_index(const char *v)
{
    for (int i = 0; i < NPAL; i++) {
        if (strcmp(v, PAL[i].key) == 0) {
            return i;
        }
    }
    return PAL_AUTO;
}

/* 'txt' is cut into lines in place */
static void cfg_parse(char *txt, cfg_t *c)
{
    c->style = ST_TURNO;
    c->pal = PAL_AUTO;
    c->speed = 1;
    c->renew = 60;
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
            if (strcmp(k, "estilo") == 0) {
                for (int i = 0; i <= NSTYLE; i++) {
                    if (strcmp(v, STYLE_KEY[i]) == 0) {
                        c->style = i;
                    }
                }
            } else if (strcmp(k, "paleta") == 0) {
                c->pal = pal_index(v);
            } else if (strcmp(k, "velocidad") == 0) {
                c->speed = strcmp(v, "lenta") == 0 ? 0 : strcmp(v, "rapida") == 0 ? 2 : 1;
            } else if (strcmp(k, "renovar") == 0) {
                int s = atoi(v);
                c->renew = s < 15 ? 15 : s > 3600 ? 3600 : s;
            }
        }
        line = next;
    }
}

/* Returns whether the file differs from the one read last time. */
static bool cfg_load(gen_t *g)
{
    char txt[256];
    cfg_read(txt, sizeof(txt));
    if (g->cfg_sig[0] && strcmp(txt[0] ? txt : "-", g->cfg_sig) == 0) {
        return false;
    }
    snprintf(g->cfg_sig, sizeof(g->cfg_sig), "%s", txt[0] ? txt : "-");
    cfg_parse(txt, &g->cfg);
    return true;
}

/* -------------------------------------------------------------------------- */
/* The colour table                                                           */
/* -------------------------------------------------------------------------- */

/* Tone 0..255 to a colour of the palette, there and back along its stops. */
static void pal_rgb(int pal, int tone, float *r, float *gr, float *b)
{
    float u = tone < 128 ? tone / 128.0f : (256 - tone) / 128.0f;    /* 0..1..0 */
    float p = u * (NSTOP - 1);
    int s = (int)p;
    if (s >= NSTOP - 1) {
        s = NSTOP - 2;
    }
    float t = p - s;
    t = t * t * (3 - 2 * t);
    uint32_t a = PAL[pal].stop[s], c = PAL[pal].stop[s + 1];
    *r = ((a >> 16) & 255) * (1 - t) + ((c >> 16) & 255) * t;
    *gr = ((a >> 8) & 255) * (1 - t) + ((c >> 8) & 255) * t;
    *b = (a & 255) * (1 - t) + (c & 255) * t;
}

/* Level 0..NLVL-1 is how much ink: dark to the full colour over most of it,
 * the last stretch going towards white. Dimmed, all of it very faint. */
static void build_lut(gen_t *g)
{
    for (int h = 0; h < 256; h++) {
        float r, gr, b;
        pal_rgb(g->pal, h, &r, &gr, &b);
        uint16_t *o = g->lut + h * NLVL;
        o[0] = 0;
        for (int l = 1; l < NLVL; l++) {
            float v = l / (float)(NLVL - 1);
            float k, w = 0;
            if (g->k.aod) {
                k = 0.06f + 0.16f * v;
            } else {
                k = v < 0.78f ? v / 0.78f : 1.0f;
                k = k * (0.6f + 0.4f * k);       /* a little slower at the dark end */
                w = v > 0.78f ? (v - 0.78f) / 0.22f * 0.75f : 0.0f;
            }
            float rr = (r + (255 - r) * w) * k, gg = (gr + (255 - gr) * w) * k;
            float bb = (b + (255 - b) * w) * k;
            o[l] = fc_rgb((uint8_t)LV_MIN(255, (int)rr), (uint8_t)LV_MIN(255, (int)gg),
                          (uint8_t)LV_MIN(255, (int)bb));
        }
    }
}

/* -------------------------------------------------------------------------- */
/* Ink                                                                        */
/* -------------------------------------------------------------------------- */

static inline void touched(gen_t *g, int x, int y)
{
    if (x < g->dmin[y]) g->dmin[y] = (int16_t)x;
    if (x > g->dmax[y]) g->dmax[y] = (int16_t)x;
}

static void touch_all(gen_t *g)
{
    for (int y = 0; y < SH; y++) {
        g->dmin[y] = 0;
        g->dmax[y] = SW - 1;
    }
}

static inline void add(gen_t *g, int x, int y, int a, uint8_t tone)
{
    if (a <= 0 || (unsigned)x >= SW || (unsigned)y >= SH) {
        return;
    }
    int i = y * SW + x;
    int v = g->lvl[i];
    /* a stroke takes the cell's tone where it is the stronger ink */
    if (a * 2 >= v) {
        g->tone[i] = tone;
    }
    v += a;
    g->lvl[i] = (uint8_t)(v > 255 ? 255 : v);
    g->on[y] = 1;
    touched(g, x, y);
}

/* 'amt' of ink at (x, y), spread over the four cells round it */
static void ink(gen_t *g, float x, float y, int amt, uint8_t tone)
{
    x -= 0.5f;
    y -= 0.5f;
    int ix = (int)floorf(x), iy = (int)floorf(y);
    int fx = (int)((x - ix) * 256), fy = (int)((y - iy) * 256);
    add(g, ix, iy, amt * (256 - fx) * (256 - fy) >> 16, tone);
    add(g, ix + 1, iy, amt * fx * (256 - fy) >> 16, tone);
    add(g, ix, iy + 1, amt * (256 - fx) * fy >> 16, tone);
    add(g, ix + 1, iy + 1, amt * fx * fy >> 16, tone);
}

/* A line of ink: 'amt' a cell of length, whatever the spacing. */
static void line(gen_t *g, float x0, float y0, float x1, float y1, int amt, uint8_t tone)
{
    float dx = x1 - x0, dy = y1 - y0;
    float len = sqrtf(dx * dx + dy * dy);
    int n = (int)(len / 0.6f) + 1;
    int a = (int)(amt * len / n + 0.5f);
    if (a < 1) {
        a = 1;
    }
    for (int i = 1; i <= n; i++) {
        float t = (float)i / n;
        ink(g, x0 + dx * t, y0 + dy * t, a, tone);
    }
}

/* A round blot of radius r, soft at its edge. */
static void blot(gen_t *g, float cx, float cy, float r, int amt, uint8_t tone)
{
    int x0 = (int)floorf(cx - r - 1), x1 = (int)ceilf(cx + r + 1);
    int y0 = (int)floorf(cy - r - 1), y1 = (int)ceilf(cy + r + 1);
    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
            float in = r - sqrtf(dx * dx + dy * dy) + 0.5f;
            if (in > 0) {
                add(g, x, y, in >= 1 ? amt : (int)(amt * in), tone);
            }
        }
    }
}

/* A thick line: blots along it. */
static void stroke(gen_t *g, float x0, float y0, float x1, float y1, float w, int amt, uint8_t tone)
{
    if (w <= 1.3f) {
        line(g, x0, y0, x1, y1, amt, tone);
        return;
    }
    float dx = x1 - x0, dy = y1 - y0;
    float len = sqrtf(dx * dx + dy * dy);
    int n = (int)(len / (w * 0.35f)) + 1;
    for (int i = 1; i <= n; i++) {
        float t = (float)i / n;
        blot(g, x0 + dx * t, y0 + dy * t, w * 0.5f, amt / 3, tone);
    }
}

static void clear_ink(gen_t *g)
{
    memset(g->lvl, 0, SW * SH);
    memset(g->on, 0, sizeof(g->on));
    touch_all(g);
}

/* -------------------------------------------------------------------------- */
/* Fading                                                                     */
/* -------------------------------------------------------------------------- */

/* How long ink lasts: the fade visits every row once a 'cycle' and takes 'dec'
 * levels off it, a few at a time so the steps do not show, and as seldom as
 * that allows so a slow fade costs little. */
static void set_life(gen_t *g, float life, float min_cycle)
{
    g->life = life;
    if (life <= 0) {
        g->cycle = 0;
        return;
    }
    float c = 6.0f * life / 255.0f;
    g->cycle = c < min_cycle ? min_cycle : c > 2.0f ? 2.0f : c;
}

static void fade_row(gen_t *g, int y, int d)
{
    if (!g->on[y] || d <= 0) {
        return;
    }
    uint8_t *p = g->lvl + y * SW;
    int first = -1, last = -1;
    bool any = false;
    for (int x = 0; x < SW; x++) {
        int v = p[x];
        if (!v) {
            continue;
        }
        if (first < 0) first = x;
        last = x;
        v -= d;
        if (v > 0) {
            any = true;
            p[x] = (uint8_t)v;
        } else {
            p[x] = 0;
        }
    }
    g->on[y] = any;
    if (first >= 0) {
        touched(g, first, y);
        touched(g, last, y);
    }
}

static void fade(gen_t *g, float dt)
{
    if (g->cycle <= 0) {
        return;
    }
    g->rows_acc += SH * dt / g->cycle;
    int n = (int)g->rows_acc;
    g->rows_acc -= n;
    while (n-- > 0) {
        if (g->fade_y == 0) {
            g->dec_acc += 255.0f * g->cycle / g->life;
            g->dec = (int)g->dec_acc;
            g->dec_acc -= g->dec;
        }
        fade_row(g, g->fade_y, g->dec);
        if (++g->fade_y >= SH) {
            g->fade_y = 0;
        }
    }
}

/* -------------------------------------------------------------------------- */
/* Showing                                                                    */
/* -------------------------------------------------------------------------- */

/* The rows that changed are made into colours in the scene and presented, in
 * as few bands as is cheap (face_draw.h's fd_show does the same). */
static void show(gen_t *g)
{
    if (g->pre) {
        return;
    }
    int rows = 0, by0 = -1, last = -1, bx0 = SW, bx1 = -1;
    for (int y = 0; y <= SH; y++) {
        bool dirty = y < SH && g->dmin[y] <= g->dmax[y];
        if (dirty) {
            int x0 = g->dmin[y], x1 = g->dmax[y];
            const uint8_t *l = g->lvl + y * SW, *t = g->tone + y * SW;
            uint16_t *o = g->k.fc.small + y * SW;
            for (int x = x0; x <= x1; x++) {
                o[x] = l[x] ? g->lut[(t[x] << 6) | (l[x] >> 2)] : 0;
            }
            g->dmin[y] = SW;
            g->dmax[y] = -1;
            rows++;
            if (by0 < 0) {
                by0 = y;
                bx0 = x0;
                bx1 = x1;
            }
            if (x0 < bx0) bx0 = x0;
            if (x1 > bx1) bx1 = x1;
            last = y;
        } else if (by0 >= 0 && (y - last > GAP || y == SH)) {
            fc_present(&g->k.fc, bx0, by0, bx1 + 1, last + 1);
            by0 = -1;
        }
    }
#ifdef AOS_SIM_BUILTIN
    fk_bench_end(&g->k, rows);
#else
    (void)rows;
#endif
}

/* -------------------------------------------------------------------------- */
/* Spirograph                                                                 */
/* -------------------------------------------------------------------------- */

static int gcd(int a, int b)
{
    while (b) {
        int t = a % b;
        a = b;
        b = t;
    }
    return a;
}

static void sp_new(gen_t *g)
{
    int R, r, loops;
    do {
        R = 5 + (int)(rnd(g) * 10);             /* 5..14 */
        r = 2 + (int)(rnd(g) * (R - 2));        /* 2..R-1 */
        loops = r / gcd(R, r);
    } while (r >= R || loops < 3 || loops > 11);
    g->sp.R = (float)R;
    g->sp.r = (float)r;
    g->sp.epi = rnd(g) < 0.3f;
    g->sp.d = r * rnd_in(g, 0.45f, 1.25f);
    float reach = (g->sp.epi ? R + r : R - r) + g->sp.d;
    g->sp.scale = 86.0f / reach;
    g->sp.rot = rnd(g) * 2 * FC_PI;
    g->sp.t = 0;
    g->sp.tend = 2 * FC_PI * loops;
    g->sp.pause = 0;
    g->sp.hue0 = (uint8_t)(fc_rand(&g->seed) & 255);
}

static void sp_at(const gen_t *g, float t, float *x, float *y)
{
    float R = g->sp.R, r = g->sp.r, d = g->sp.d, px, py;
    if (g->sp.epi) {
        float k = (R + r) / r;
        px = (R + r) * cosf(t) - d * cosf(k * t);
        py = (R + r) * sinf(t) - d * sinf(k * t);
    } else {
        float k = (R - r) / r;
        px = (R - r) * cosf(t) + d * cosf(k * t);
        py = (R - r) * sinf(t) - d * sinf(k * t);
    }
    float c = cosf(g->sp.rot), s = sinf(g->sp.rot);
    *x = SW / 2.0f + (px * c - py * s) * g->sp.scale;
    *y = SH / 2.0f + (px * s + py * c) * g->sp.scale;
}

static void sp_start(gen_t *g)
{
    sp_new(g);
    sp_at(g, 0, &g->sp.lx, &g->sp.ly);
}

static void sp_step(gen_t *g, float dt)
{
    if (g->sp.t >= g->sp.tend) {
        g->sp.pause += dt;
        if (g->sp.pause > 1.5f) {
            sp_start(g);
        }
        return;
    }
    float todo = 110.0f * speed_k(g) * dt;      /* cells of pen this step */
    while (todo > 0 && g->sp.t < g->sp.tend) {
        /* the next point about 0.8 of a cell along the curve */
        float x, y, h = 0.02f;
        sp_at(g, g->sp.t + h, &x, &y);
        float sp = sqrtf((x - g->sp.lx) * (x - g->sp.lx) + (y - g->sp.ly) * (y - g->sp.ly)) / h;
        float dt_ = sp > 1e-3f ? 0.8f / sp : h;
        g->sp.t = LV_MIN(g->sp.t + dt_, g->sp.tend);
        sp_at(g, g->sp.t, &x, &y);
        uint8_t tone = (uint8_t)(g->sp.hue0 + (int)(200 * g->sp.t / g->sp.tend));
        line(g, g->sp.lx, g->sp.ly, x, y, 255, tone);
        g->sp.lx = x;
        g->sp.ly = y;
        todo -= 0.8f;
    }
}

/* -------------------------------------------------------------------------- */
/* Lissajous                                                                  */
/* -------------------------------------------------------------------------- */

/* The frequencies from the time: across, 1, 2 or 3 as the hours go round
 * (1 at one o'clock, 2 at two, 3 at three, 1 at four...); down, that plus one
 * plus the quarter of the hour (0..3). Small numbers: 1:2 to 3:7, the figures
 * that read as Lissajous; near 1:1 they are an ellipse turning. */
static void li_target(float *a, float *b)
{
    struct tm now;
    aos_hal_time_now(&now);
    int h = now.tm_hour % 12;
    if (h == 0) h = 12;
    int fa = (h - 1) % 3 + 1;
    *a = (float)fa;
    *b = (float)(fa + 1 + now.tm_min / 15);
}

static void li_start(gen_t *g)
{
    li_target(&g->li.af, &g->li.bf);
    g->li.px = rnd(g) * 2 * FC_PI;
    g->li.py = 0;
    g->li.phi = rnd(g) * 2 * FC_PI;
    g->li.started = false;
    g->li.hue0 = (uint8_t)(fc_rand(&g->seed) & 255);
}

static void li_step(gen_t *g, float dt)
{
    float a, b;
    li_target(&a, &b);
    float k = LV_MIN(1.0f, dt * 0.4f);         /* a change of hour glides in */
    g->li.af += (a - g->li.af) * k;
    g->li.bf += (b - g->li.bf) * k;
    float sk = speed_k(g);
    g->li.phi += 0.12f * sk * dt;
    /* the whole figure in a second for each unit of frequency at normal
     * speed (3 s for 1:2, 16 for 6:10), so the pen goes at much the same
     * pace whatever the hour; the trail is as long as the figure */
    int ra = (int)(g->li.af + 0.5f), rb = (int)(g->li.bf + 0.5f), d = gcd(ra, rb);
    float T = (g->li.af + g->li.bf) / (d > 0 ? d : 1) / sk;
    float w = 2 * FC_PI / T;
    float todo = w * dt;
    if (!g->dissolving) {
        /* the whole figure, its oldest part dim; the whole screen faded
         * twice a second, not more: the figure covers all of it */
        set_life(g, 1.6f * T, 0.5f);
    }
    const float AX = 84, AY = 104;
    /* steps so the pen moves under a cell at a time */
    float vmax = AX * g->li.af + AY * g->li.bf;
    float h = 0.7f / LV_MAX(1.0f, vmax);
    while (todo > 0) {
        float s = LV_MIN(h, todo);
        todo -= s;
        g->li.px += g->li.af * s;
        g->li.py += g->li.bf * s;
        float x = SW / 2.0f + AX * sinf(g->li.px + g->li.phi);
        float y = SH / 2.0f + AY * sinf(g->li.py);
        uint8_t tone = (uint8_t)(g->li.hue0 + (int)(g->li.py * 6.0f));
        if (g->li.started) {
            line(g, g->li.lx, g->li.ly, x, y, 230, tone);
        }
        g->li.started = true;
        g->li.lx = x;
        g->li.ly = y;
    }
    if (g->li.px > 2000) {
        g->li.px -= 2 * FC_PI * 300;    /* keep the floats precise */
        g->li.py -= 2 * FC_PI * 300;
    }
}

/* -------------------------------------------------------------------------- */
/* Fractal                                                                    */
/* -------------------------------------------------------------------------- */

/* where the dives go: points on the set's edge with something to see deep in */
static const float DIVE[][2] = {
    { -0.743643887f,  0.131825904f },   /* seahorse valley */
    { -0.745300f,     0.112700f },
    { -1.250660f,     0.020120f },
    { -0.160700f,     1.037700f },
    {  0.001643722f, -0.822467633f },
    {  0.360240443f, -0.641313061f },
    { -1.768778833f, -0.001738996f },
    { -0.101096f,     0.956286f },
    {  0.432539f,     0.226118f },
    { -0.235125f,     0.827215f },
};
#define NDIVE ((int)(sizeof(DIVE) / sizeof(DIVE[0])))
#define FR_W0     3.2f
#define FR_WMIN   4e-4f
#define FR_ZOOM   0.80f

static void fr_view(gen_t *g)
{
    g->fr.row = 0;
    /* deep in, nothing escapes quickly: the colours count from the fewest
     * iterations the last view had, or it would all be the brightest */
    g->fr.nmin = g->fr.nmin_next < 100000 ? g->fr.nmin_next : 0;
    g->fr.nmin_next = 100000;
    float depth = log2f(FR_W0 / g->fr.w);
    g->fr.maxit = (int)(48 + 28 * depth);
    if (g->fr.maxit > 320) g->fr.maxit = 320;
}

static void fr_start(gen_t *g)
{
    int i = (int)(rnd(g) * NDIVE) % NDIVE;
    g->fr.cx = DIVE[i][0];
    g->fr.cy = DIVE[i][1];
    g->fr.w = FR_W0;
    g->fr.hue0 = (uint8_t)(fc_rand(&g->seed) & 255);
    g->fr.nmin_next = 0;
    fr_view(g);
}

/* the row computed n-th: from the middle outwards */
static int fr_row_at(int n)
{
    int h = SH / 2;
    return (n & 1) ? h - 1 - n / 2 : h + n / 2;
}

/* Computes one row, overwriting the ink; returns the iterations spent. */
static int fr_row(gen_t *g, int y)
{
    float step = g->fr.w / SW;
    float ci = g->fr.cy + (y - SH / 2 + 0.5f) * step;
    int maxit = g->fr.maxit, spent = 0;
    uint8_t *l = g->lvl + y * SW, *t = g->tone + y * SW;
    for (int x = 0; x < SW; x++) {
        float cr = g->fr.cx + (x - SW / 2 + 0.5f) * step;
        /* the main cardioid and the period-2 bulb are inside: skip them */
        float q = (cr - 0.25f) * (cr - 0.25f) + ci * ci;
        int n = 0;
        if (q * (q + (cr - 0.25f)) < 0.25f * ci * ci ||
            (cr + 1) * (cr + 1) + ci * ci < 0.0625f) {
            n = maxit;
        } else {
            float zr = 0, zi = 0, zr2 = 0, zi2 = 0;
            while (n < maxit && zr2 + zi2 < 4.0f) {
                zi = 2 * zr * zi + ci;
                zr = zr2 - zi2 + cr;
                zr2 = zr * zr;
                zi2 = zi * zi;
                n++;
            }
        }
        spent += n + 1;
        if (n >= maxit) {
            l[x] = 0;                               /* inside: black */
        } else {
            /* the edge bright, far out dark */
            if (n < g->fr.nmin_next) g->fr.nmin_next = n;
            int m = n - g->fr.nmin;
            int v = 30 + (m > 0 ? m : 0) * 9;
            l[x] = (uint8_t)(v > 236 ? 236 : v);
            t[x] = (uint8_t)(g->fr.hue0 + n * 4);
        }
    }
    g->on[y] = 1;
    touched(g, 0, y);
    touched(g, SW - 1, y);
    return spent;
}

static void fr_step(gen_t *g, float dt)
{
    (void)dt;
    int budget = FRACT_BUDGET;
    do {
        budget -= fr_row(g, fr_row_at(g->fr.row));
        if (++g->fr.row >= SH) {
            g->fr.w *= powf(FR_ZOOM, speed_k(g));
            if (g->fr.w < FR_WMIN) {
                fr_start(g);                        /* deep enough: elsewhere */
            } else {
                fr_view(g);
            }
            break;
        }
    } while (budget > 0);
}

/* -------------------------------------------------------------------------- */
/* Tree                                                                       */
/* -------------------------------------------------------------------------- */

static void tr_start(gen_t *g)
{
    g->tr.len0 = rnd_in(g, 40, 50);
    g->tr.ratio = rnd_in(g, 0.68f, 0.78f);
    g->tr.spread = rnd_in(g, 0.32f, 0.62f);
    g->tr.maxdepth = 8 + (rnd(g) < 0.5f);
    g->tr.w0 = rnd_in(g, 5.0f, 7.0f);
    g->tr.hue0 = (uint8_t)(fc_rand(&g->seed) & 255);
    g->tr.cur[0] = (branch_t){ SW / 2.0f + rnd_in(g, -8, 8), SH - 4.0f,
                               -FC_PI / 2 + rnd_in(g, -0.08f, 0.08f), g->tr.len0 };
    g->tr.ncur = 1;
    g->tr.depth = 0;
    g->tr.p = 0;
    g->tr.done = false;
}

static uint8_t tr_tone(const gen_t *g, int depth)
{
    return (uint8_t)(g->tr.hue0 + depth * 110 / LV_MAX(1, g->tr.maxdepth));
}

static void tr_step(gen_t *g, float dt)
{
    if (g->tr.done) {
        return;
    }
    /* a level grows in about the same time whatever its length */
    float p1 = g->tr.p + dt * speed_k(g) / 1.3f;
    if (p1 > 1) p1 = 1;
    float w = g->tr.w0 * powf(0.66f, (float)g->tr.depth);
    if (w < 1) w = 1;
    uint8_t tone = tr_tone(g, g->tr.depth);
    int amt = 120 + 100 / (1 + g->tr.depth);
    for (int i = 0; i < g->tr.ncur; i++) {
        branch_t *b = &g->tr.cur[i];
        float c = cosf(b->ang) * b->len, s = sinf(b->ang) * b->len;
        stroke(g, b->x + c * g->tr.p, b->y + s * g->tr.p, b->x + c * p1, b->y + s * p1, w, amt, tone);
    }
    g->tr.p = p1;
    if (p1 < 1) {
        return;
    }
    /* the level is grown: its tips branch, or blossom at the last one */
    int n = 0;
    bool last = g->tr.depth + 1 >= g->tr.maxdepth;
    for (int i = 0; i < g->tr.ncur; i++) {
        branch_t *b = &g->tr.cur[i];
        float ex = b->x + cosf(b->ang) * b->len, ey = b->y + sinf(b->ang) * b->len;
        if (last) {
            blot(g, ex, ey, rnd_in(g, 1.2f, 2.2f), 210, (uint8_t)(tr_tone(g, g->tr.maxdepth) + 40));
            continue;
        }
        int kids = (g->tr.depth < 3 && rnd(g) < 0.25f) ? 3 : 2;
        for (int j = 0; j < kids && n < MAXB; j++) {
            float a = b->ang + g->tr.spread * (kids == 2 ? (j ? 1.0f : -1.0f) : (j - 1.0f))
                      + rnd_in(g, -0.15f, 0.15f);
            g->tr.nxt[n++] = (branch_t){ ex, ey, a, b->len * g->tr.ratio * rnd_in(g, 0.85f, 1.1f) };
        }
    }
    if (last) {
        g->tr.done = true;
        return;
    }
    branch_t *t = g->tr.cur;
    g->tr.cur = g->tr.nxt;
    g->tr.nxt = t;
    g->tr.ncur = n;
    g->tr.depth++;
    g->tr.p = 0;
}

/* -------------------------------------------------------------------------- */
/* Flow                                                                       */
/* -------------------------------------------------------------------------- */

static void fl_lattice(gen_t *g, float *v)
{
    for (int i = 0; i < (GX + 1) * (GY + 1); i++) {
        v[i] = rnd(g);
    }
}

static float fl_noise(const float *v, float x, float y)
{
    float gx = x * GX / SW, gy = y * GY / SH;
    gx = LV_CLAMP(0.0f, gx, GX - 0.001f);
    gy = LV_CLAMP(0.0f, gy, GY - 0.001f);
    int ix = (int)gx, iy = (int)gy;
    float tx = gx - ix, ty = gy - iy;
    tx = tx * tx * (3 - 2 * tx);
    ty = ty * ty * (3 - 2 * ty);
    const float *r0 = v + iy * (GX + 1) + ix, *r1 = r0 + GX + 1;
    float a = r0[0] + (r0[1] - r0[0]) * tx;
    float b = r1[0] + (r1[1] - r1[0]) * tx;
    return a + (b - a) * ty;
}

static float fl_angle(const gen_t *g, float x, float y)
{
    float n = fl_noise(g->fl.a, x, y), m = fl_noise(g->fl.b, x, y);
    return (n + (m - n) * g->fl.blend) * 4 * FC_PI + g->fl.turn;
}

static void fl_spawn(gen_t *g, part_t *p)
{
    p->x = rnd(g) * SW;
    p->y = rnd(g) * SH;
    p->life = rnd_in(g, 2.5f, 7.0f);
}

static void fl_start(gen_t *g)
{
    fl_lattice(g, g->fl.a);
    fl_lattice(g, g->fl.b);
    g->fl.blend = 0;
    g->fl.turn = rnd(g) * 2 * FC_PI;
    g->fl.hue0 = (uint8_t)(fc_rand(&g->seed) & 255);
    for (int i = 0; i < NPART; i++) {
        fl_spawn(g, &g->fl.p[i]);
        g->fl.p[i].life *= rnd(g);              /* not all at once */
    }
}

static void fl_step(gen_t *g, float dt)
{
    float sk = speed_k(g);
    g->fl.blend += dt * sk / 12.0f;             /* the field changes slowly */
    if (g->fl.blend >= 1) {
        memcpy(g->fl.a, g->fl.b, sizeof(g->fl.a));
        fl_lattice(g, g->fl.b);
        g->fl.blend -= 1;
    }
    g->fl.turn += dt * sk * 0.03f;
    float v = 26.0f * sk * dt;
    for (int i = 0; i < NPART; i++) {
        part_t *p = &g->fl.p[i];
        p->life -= dt;
        if (p->life <= 0 || p->x < -2 || p->y < -2 || p->x > SW + 2 || p->y > SH + 2) {
            fl_spawn(g, p);
            continue;
        }
        float a = fl_angle(g, p->x, p->y);
        float nx = p->x + cosf(a) * v, ny = p->y + sinf(a) * v;
        uint8_t tone = (uint8_t)(g->fl.hue0 + (int)(a * 20.0f));
        line(g, p->x, p->y, nx, ny, 120, tone);
        p->x = nx;
        p->y = ny;
    }
}

/* -------------------------------------------------------------------------- */
/* The drawing                                                                */
/* -------------------------------------------------------------------------- */

static void style_start(gen_t *g)
{
    switch (g->style) {
    case ST_ESPIRO:  sp_start(g); break;
    case ST_LISSA:   li_start(g); break;
    case ST_FRACTAL: fr_start(g); break;
    case ST_ARBOL:   tr_start(g); break;
    default:         fl_start(g); break;
    }
}

static void style_step(gen_t *g, float dt)
{
    switch (g->style) {
    case ST_ESPIRO:  sp_step(g, dt); break;
    case ST_LISSA:   li_step(g, dt); break;
    case ST_FRACTAL: fr_step(g, dt); break;
    case ST_ARBOL:   tr_step(g, dt); break;
    default:         fl_step(g, dt); break;
    }
}

static void pick_palette(gen_t *g)
{
    if (g->cfg.pal != PAL_AUTO) {
        g->pal = g->cfg.pal;
        return;
    }
    int p = (int)(rnd(g) * (NPAL - 1)) % (NPAL - 1);
    g->pal = p >= g->pal ? p + 1 : p;           /* another one */
    if (g->pal >= NPAL) g->pal = 0;
}

/* A new drawing on a black canvas: the style, the palette, the parameters. */
static void begin(gen_t *g, bool next_style)
{
    if (g->cfg.style == ST_TURNO) {
        if (next_style) {
            g->turn = (g->turn + 1) % NSTYLE;
            aos_hal_pref_set_i32(PREF_TURN, g->turn);
        }
        g->style = TURN[g->turn];
    } else {
        g->style = g->cfg.style;
    }
    pick_palette(g);
    build_lut(g);
    clear_ink(g);
    set_life(g, LIFE[g->style], 0.45f);
    g->dissolving = false;
    g->age = 0;
    g->acc = 0;
    style_start(g);
}

/* The current drawing fades out in DISSOLVE_S, then begin(). */
static void renew(gen_t *g)
{
    if (!g->dissolving) {
        g->dissolving = true;
        g->dis_t = 0;
        set_life(g, DISSOLVE_S * 0.8f, 0.3f);
    }
}

static void step(gen_t *g, float dt)
{
    g->age += dt;
    if (g->dissolving) {
        g->dis_t += dt;
        fade(g, dt);
        if (g->dis_t >= DISSOLVE_S) {
            begin(g, true);
            touch_all(g);
        }
        return;
    }
    if (g->age >= g->cfg.renew) {
        renew(g);
        return;
    }
    style_step(g, dt);
    fade(g, dt);
}

/* Runs the drawing ahead without showing it: a face mounted again (every app
 * that closes) starts with something already drawn. */
static void run_ahead(gen_t *g, float secs)
{
    float dt = STEP[g->style] / 1000.0f;
    g->pre = true;
    for (float t = 0; t < secs && t + dt < g->cfg.renew; t += dt) {
        step(g, dt);
    }
    g->pre = false;
    g->age = 0;                 /* the renewal counts from what is seen */
    touch_all(g);
}

static void text(gen_t *g, bool force)
{
    struct tm now;
    aos_hal_time_now(&now);
    if (g->k.aod) {
        fk_text(&g->k, &now, force, fk_dim_time(fc_hex(0x9A9A9A)), fk_dim_date(), 255);
    } else {
        fk_text(&g->k, &now, force, fc_hex(0xFFFFFF), fc_hex(0xE0E0E0), 255);
    }
}

/* -------------------------------------------------------------------------- */

static void frame(void *ctx, uint32_t dt_ms)
{
    gen_t *g = ctx;
    if (!g || g->k.aod) {
        return;
    }
    g->acc += dt_ms;
    uint32_t need = g->dissolving ? 50 : STEP[g->style];
    if (g->acc + 8 < need) {
        return;
    }
    uint32_t ms = LV_MIN(g->acc, 250u);
    g->acc = 0;
    fk_bench_begin(&g->k);
    step(g, ms / 1000.0f);
    show(g);
}

static void apply_cfg(gen_t *g, const cfg_t *old)
{
    bool restyle = old->style != g->cfg.style;
    if (restyle) {
        begin(g, false);
        run_ahead(g, 3.0f);
    } else if (old->pal != g->cfg.pal) {
        if (g->cfg.pal != PAL_AUTO) {
            g->pal = g->cfg.pal;
        }
        build_lut(g);
        touch_all(g);
    }
    show(g);
}

static void *create(lv_obj_t *root)
{
    gen_t *g = lv_malloc_zeroed(sizeof(gen_t));
    if (!g) {
        return NULL;
    }
    g->lvl = calloc(SW * SH, 1);                    /* PSRAM, 41 KB */
    g->tone = calloc(SW * SH, 1);                   /* 41 KB */
    g->lut = malloc(256 * NLVL * sizeof(uint16_t)); /* 32 KB */
    g->tr.cur = malloc(MAXB * sizeof(branch_t));    /* 8 KB */
    g->tr.nxt = malloc(MAXB * sizeof(branch_t));
    if (!g->lvl || !g->tone || !g->lut || !g->tr.cur || !g->tr.nxt ||
        !fk_init(&g->k, root, "generativo")) {
        free(g->lvl);
        free(g->tone);
        free(g->lut);
        free(g->tr.cur);
        free(g->tr.nxt);
        lv_free(g);
        return NULL;
    }
    g->seed = (uint32_t)aos_hal_uptime_ms() * 2654435761u | 1u;
    cfg_load(g);
    g->cfg_ms = (uint32_t)aos_hal_uptime_ms();
    int32_t turn = 0;
    aos_hal_pref_get_i32(PREF_TURN, &turn);
    g->turn = (turn >= 0 && turn < NSTYLE) ? (int)turn : 0;
    g->pal = (int)(fc_rand(&g->seed) % NPAL);
    float ahead = 0;
#ifdef AOS_SIM_BUILTIN
    const char *s = getenv("GEN_SEED");
    if (s) g->seed = (uint32_t)atoi(s) * 2654435761u | 1u;
    s = getenv("GEN_ESTILO");
    for (int i = 0; s && i <= NSTYLE; i++) {
        if (strcmp(s, STYLE_KEY[i]) == 0) g->cfg.style = i;
    }
    s = getenv("GEN_PALETA");
    if (s) g->cfg.pal = pal_index(s);
    s = getenv("GEN_SECS");
    if (s) ahead = (float)atof(s);
#endif
    begin(g, false);
    /* something already drawn, a few seconds of it (the fractal starts from
     * black: its rows are the expensive part) */
    static const float AHEAD[NSTYLE] = { 10, 3, 0, 4, 8 };
    if (ahead <= 0) {
        ahead = AHEAD[g->style];
    }
    run_ahead(g, ahead);
    text(g, true);
    show(g);
    return g;
}

static void refresh(void *ctx, const struct tm *now)
{
    (void)now;
    gen_t *g = ctx;
    if (!g) {
        return;
    }
    uint32_t up = (uint32_t)aos_hal_uptime_ms();
    if (!g->k.aod && up - g->cfg_ms > 10000) {
        g->cfg_ms = up;
        cfg_t old = g->cfg;
        if (cfg_load(g)) {
            apply_cfg(g, &old);
        }
    }
    text(g, false);
}

static void set_aod(void *ctx, bool aod)
{
    gen_t *g = ctx;
    if (!g || g->k.aod == aod) {
        return;
    }
    g->k.aod = aod;
    cfg_t old = g->cfg;
    if (!aod) {
        g->cfg_ms = (uint32_t)aos_hal_uptime_ms();
        cfg_load(g);
        g->acc = 0;
    }
    /* dimmed: the same drawing through a very faint table, once */
    build_lut(g);
    touch_all(g);
    text(g, true);
    if (!aod && memcmp(&old, &g->cfg, sizeof(old)) != 0) {
        apply_cfg(g, &old);
        return;
    }
    show(g);
}

/* A tap: the next drawing now (the next style, if they take turns). */
static bool touch(void *ctx, aos_face_touch_t what, int x, int y)
{
    (void)x;
    (void)y;
    gen_t *g = ctx;
    if (!g || what != AOS_FACE_TOUCH_TAP || g->k.aod) {
        return false;                    /* the long press opens the picker */
    }
    if (g->cfg.style == ST_TURNO) {
        aos_ui_toast(_(STYLE_NAME[TURN[(g->turn + 1) % NSTYLE]]), 1200);
    }
    renew(g);
    return true;
}

static void destroy(void *ctx)
{
    gen_t *g = ctx;
    if (!g) {
        return;
    }
    fk_deinit(&g->k);
    free(g->lvl);
    free(g->tone);
    free(g->lut);
    free(g->tr.cur);
    free(g->tr.nxt);
    lv_free(g);
}

static bool generativo_get(aos_watchface_t *face)
{
    face->id       = FACE_ID;
    face->name     = N_("Arte generativo");
    face->create   = create;
    face->refresh  = refresh;
    face->set_aod  = set_aod;
    face->destroy  = destroy;
    face->flags    = AOS_FACE_FLAG_TOUCH;
    face->touch    = touch;
    face->frame    = frame;
    face->frame_ms = FRAME_MS;
    return true;
}

AOS_FACE_ENTRY(generativo_get);
