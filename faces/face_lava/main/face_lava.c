/*
 * AmoledOS - Lava lamp: blobs of wax that rise, stretch, melt into each other
 * and sink again behind the time.
 *
 * The wax is a dozen balls, each with a temperature. The low end of the lamp
 * heats them; hot wax is lighter than the liquid and rises, it cools on the
 * way and at the top, and cold wax sinks back into the pool. Small blobs warm
 * faster than big ones, so they leave the pool first. "Low" is where gravity
 * points in the screen's plane: tilt the watch and the pool slides to the low
 * side, the heat follows it and the blobs climb the other way. Flat on the
 * wrist, where the screen's plane has little gravity in it, the lamp leans
 * back to standing (the bottom edge low) so it keeps going.
 *
 * The drawing: metaballs. Each ball adds (1 - d^2/R^2)^2 to a field, stretched
 * along its velocity; the wax is where the sum passes a threshold, and below
 * it the same sum is the soft glow round every blob. The field is computed at
 * a quarter of the screen's resolution (93x113, only inside each ball's box)
 * and doubled by linear interpolation into the half-resolution scene, through
 * a palette of 256 levels made once per band of 32 across the lamp (the bulb
 * lights the low end). Per pixel that is two adds and a table read.
 *
 * Drawn only as much as it moves: a blob is drawn again when it has moved
 * 0.8 of a scene pixel (1.6 on the screen), and only the rows it reaches are
 * computed; the light's axis only when it turned 2 degrees, so the IMU's
 * noise does not redraw the whole liquid. A frame where nothing moved that
 * far draws nothing. Of what is drawn, only the rows that changed go to the
 * panel (face_clock.h's fk_show).
 *
 * 12 frames a second (frame_ms 80), 25 with "smoother" on its page (40, read
 * when the face is mounted). Dimmed: the wax still, dark, the liquid black,
 * the time in grey.
 *
 * Settings: face_lava.cfg beside the face, key=value lines written by its
 * page in the portal (cera, liquido, velocidad, fluida). Read when the face
 * is made, when the screen lights and every 10 s while lit.
 *
 * LAVA_SECS=<s> in the simulator runs the lamp that many seconds before the
 * first frame (default 40), for screenshots.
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

#define FACE_ID     "face.lava"
#define CFG_FILE    "face_lava.cfg"
#define STEP_MS     80              /* 12 frames a second... */
#define SMOOTH_MS   40              /* ...25 with "smoother" */
#define MOVE_PX     0.8f            /* a blob is drawn again when it moved this
                                     * far (scene pixels, 1.6 on the screen) */
#define AXIS_COS    0.9994f         /* the lamp's light, when it turned 2 deg */
#define CW          (FC_SW / 2 + 1) /* the field, a quarter of the screen */
#define CH          (FC_SH / 2 + 1)
#define NB          32              /* palette bands across the lamp */
#define NBALL       12
#define INFL        1.75f           /* a ball's reach, times its radius */
#define TH          0.42f           /* the wax's edge: (1 - 1/INFL^2)^2 */
#define EDGE        128             /* the palette level of that edge */
#define PRE_SECS    40              /* run before the first frame */
#define LIT_BANDS   14              /* how much the bulb lights a blob's near side */

/* the defaults: orange wax in violet (the page's first pair) */
#define DEF_WAX     0xFF6A1A
#define DEF_LIQ     0x5A189A

typedef struct {
    float x, y, vx, vy;     /* scene pixels, pixels a second */
    float r;                /* its radius */
    float t;                /* temperature 0..1; over 0.5 it rises */
    float heat;             /* how fast it warms, its own */
    float ux, uy, s;        /* the stretch: along (ux, uy), by s */
    float ph;               /* its own wander */
} ball_t;

typedef struct {
    float x, y, s, ux, uy;
} rball_t;

typedef struct {
    uint32_t wax, liq;
    int      speed;         /* 0 slow, 1 normal, 2 fast */
    bool     smooth;
} cfg_t;

typedef struct {
    fk_t       k;
    cfg_t      cfg;
    char       cfg_sig[256];
    uint32_t   cfg_ms;
    fc_grav_t  grav;
    float      hx, hy;      /* the lamp's "down", unit, in the screen */
    float      pmin, pmax;  /* the screen's extent along it, from its centre */
    float      clock;       /* the lamp's own time, s */
    rball_t    rb[NBALL];   /* the balls as last drawn */
    float      rhx, rhy;    /* the axis as last drawn */
    bool       full;        /* the next draw is the whole scene */
    uint32_t   acc;         /* ms since the last frame drawn */
    uint32_t   seed;
    ball_t     ball[NBALL];
    float     *field;       /* CW x CH */
    float     *litf;        /* CW x CH: which side of the wax faces the bulb */
    uint8_t   *lvl;         /* CW x CH, 0..255, EDGE at the wax's edge */
    uint8_t   *lit;         /* CW x CH, 128 = neither */
    uint16_t  *pal;         /* NB x 256 */
    uint16_t   vr[CW], vl[CW];
} lava_t;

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
    c->wax = DEF_WAX;
    c->liq = DEF_LIQ;
    c->speed = 1;
    c->smooth = false;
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
            if (strcmp(k, "cera") == 0) {
                parse_hex(v, &c->wax);
            } else if (strcmp(k, "liquido") == 0) {
                parse_hex(v, &c->liq);
            } else if (strcmp(k, "velocidad") == 0) {
                c->speed = strcmp(v, "lenta") == 0 ? 0 : strcmp(v, "rapida") == 0 ? 2 : 1;
            } else if (strcmp(k, "fluida") == 0) {
                c->smooth = atoi(v) != 0;
            }
        }
        line = next;
    }
}

/* Returns whether the file differs from the one read last time. */
static bool cfg_load(lava_t *f)
{
    char txt[256];
    cfg_read(txt, sizeof(txt));
    if (f->cfg_sig[0] && strcmp(txt, f->cfg_sig) == 0) {
        return false;
    }
    snprintf(f->cfg_sig, sizeof(f->cfg_sig), "%s", txt[0] ? txt : "-");
    cfg_parse(txt, &f->cfg);
    return true;
}

/* -------------------------------------------------------------------------- */
/* The palette                                                                */
/* -------------------------------------------------------------------------- */

typedef struct { float r, g, b; } col_t;

static col_t col(uint32_t h)
{
    return (col_t){ (float)((h >> 16) & 255), (float)((h >> 8) & 255), (float)(h & 255) };
}

static col_t mixc(col_t a, col_t b, float t)
{
    return (col_t){ a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t };
}

static col_t scalec(col_t a, float k)
{
    return (col_t){ a.r * k, a.g * k, a.b * k };
}

static uint16_t c565(col_t c)
{
    return fc_rgb((uint8_t)LV_CLAMP(0, (int)(c.r + 0.5f), 255),
                  (uint8_t)LV_CLAMP(0, (int)(c.g + 0.5f), 255),
                  (uint8_t)LV_CLAMP(0, (int)(c.b + 0.5f), 255));
}

static float smooth01(float t)
{
    t = LV_CLAMP(0.0f, t, 1.0f);
    return t * t * (3 - 2 * t);
}

/* Band b of NB: 0 at the lamp's top, NB-1 at its low end over the bulb.
 * Levels under EDGE are the liquid with the glow of the wax near it; over it,
 * the wax, deeper at its rim and lit through its middle. Dimmed: the liquid
 * black, the wax a dark shape, no glow. */
static void build_pal(lava_t *f)
{
    col_t wax = col(f->cfg.wax), liq = col(f->cfg.liq), white = col(0xFFFFFF);
    for (int b = 0; b < NB; b++) {
        float t = b / (float)(NB - 1);
        float light = 0.12f + 0.88f * t * t;               /* the bulb, low */
        col_t lq = scalec(liq, 0.24f + 0.40f * light);
        col_t core = mixc(scalec(wax, 0.45f + 0.55f * light), white, 0.10f * light);
        col_t rim = scalec(core, 0.80f);
        col_t hot = mixc(core, white, 0.06f + 0.16f * light);
        uint16_t *p = f->pal + b * 256;
        if (f->k.aod) {
            col_t dim = scalec(wax, 0.10f);
            for (int i = 0; i < 256; i++) {
                float a = smooth01((i - (EDGE - 6)) / 12.0f);
                p[i] = c565(scalec(dim, a));
            }
            continue;
        }
        col_t glow_edge = mixc(lq, core, 0.28f);
        for (int i = 0; i < 256; i++) {
            col_t c;
            if (i < EDGE - 4) {
                float g = i / (float)(EDGE - 4);
                g = g * g * g * g;
                c = mixc(lq, core, 0.28f * g);
            } else if (i < EDGE + 4) {
                c = mixc(glow_edge, rim, smooth01((i - (EDGE - 4)) / 8.0f));
            } else {
                float u = (i - (EDGE + 4)) / (float)(255 - (EDGE + 4));
                c = u < 0.5f ? mixc(rim, core, smooth01(u * 2)) : mixc(core, hot, smooth01(u * 2 - 1));
            }
            p[i] = c565(c);
        }
    }
}

/* -------------------------------------------------------------------------- */
/* The lamp                                                                   */
/* -------------------------------------------------------------------------- */

/* The lamp's "down" from gravity in the screen's plane, leaning back to
 * standing when the watch lies flat. */
static void lamp_axis(lava_t *f, float k)
{
    float gx = f->grav.x, gy = f->grav.y;
    float m = sqrtf(gx * gx + gy * gy);
    float w = LV_CLAMP(0.0f, (0.6f - m) / 0.6f, 1.0f);
    gy += w * 0.9f;
    m = sqrtf(gx * gx + gy * gy);
    if (m > 0.05f) {
        float hx = f->hx + (gx / m - f->hx) * k, hy = f->hy + (gy / m - f->hy) * k;
        float n = sqrtf(hx * hx + hy * hy);
        if (n > 0.01f) {
            f->hx = hx / n;
            f->hy = hy / n;
        }
    }
    /* the scene's corners along it, from the centre */
    float ex = FC_SW / 2.0f, ey = FC_SH / 2.0f;
    float a = fabsf(f->hx) * ex + fabsf(f->hy) * ey;
    f->pmin = -a;
    f->pmax = a;
}

static void balls_init(lava_t *f)
{
    static const float R[NBALL] = { 25, 22, 20, 18, 16, 15, 14, 13, 12, 11, 10, 9 };
    for (int i = 0; i < NBALL; i++) {
        ball_t *b = &f->ball[i];
        b->r = R[i];
        b->x = 20 + fc_randf(&f->seed) * (FC_SW - 40);
        b->y = FC_SH - 20 - fc_randf(&f->seed) * FC_SH * 0.7f;
        b->vx = b->vy = 0;
        b->t = fc_randf(&f->seed);
        b->heat = 0.75f + 0.5f * fc_randf(&f->seed);
        b->ux = 0;
        b->uy = 1;
        b->s = 1;
        b->ph = fc_randf(&f->seed) * 2 * FC_PI;
    }
}

static void step(lava_t *f, float dt)
{
    float hx = f->hx, hy = f->hy;
    float cx = FC_SW / 2.0f, cy = FC_SH / 2.0f;
    float span = f->pmax - f->pmin;
    for (int i = 0; i < NBALL; i++) {
        ball_t *b = &f->ball[i];
        /* where along the lamp: 0 at the top, 1 at the low end */
        float p = ((b->x - cx) * hx + (b->y - cy) * hy - f->pmin) / span;
        float size = 14.0f / b->r;
        if (p > 0.84f) {
            b->t += dt * 0.09f * b->heat * size;          /* over the bulb */
        } else if (p < 0.16f) {
            b->t -= dt * 0.10f * size;                    /* the cold top */
        } else {
            b->t -= dt * 0.012f * size;
        }
        b->t = LV_CLAMP(0.0f, b->t, 1.0f);
        /* buoyancy: up the lamp when hot, down when cold; a slow wander
         * across it */
        float lift = (b->t - 0.5f) * 46.0f;
        float wander = 2.5f * sinf(f->clock * 0.23f + b->ph);
        float ax = -hx * lift + -hy * wander, ay = -hy * lift + hx * wander;
        /* the glass: soft walls, a little inside the screen */
        float m = b->r * 0.55f;
        if (b->x < m) ax += (m - b->x) * 9;
        if (b->x > FC_SW - m) ax -= (b->x - (FC_SW - m)) * 9;
        if (b->y < m) ay += (m - b->y) * 9;
        if (b->y > FC_SH - m) ay -= (b->y - (FC_SH - m)) * 9;
        b->vx += ax * dt;
        b->vy += ay * dt;
    }
    /* the wax pushes apart a little where it overlaps (it melts together on
     * the screen, it does not collapse into a point), drags what it touches
     * along, and shares its heat */
    for (int i = 0; i < NBALL; i++) {
        ball_t *a = &f->ball[i];
        for (int j = i + 1; j < NBALL; j++) {
            ball_t *b = &f->ball[j];
            float dx = b->x - a->x, dy = b->y - a->y;
            float d2 = dx * dx + dy * dy, rr = (a->r + b->r) * 0.8f;
            if (d2 >= rr * rr) {
                continue;
            }
            float d = sqrtf(d2) + 0.01f;
            float push = (rr - d) * 3.0f * dt;
            float wa = b->r * b->r / (a->r * a->r + b->r * b->r), wb = 1 - wa;
            a->vx -= dx / d * push * wa;
            a->vy -= dy / d * push * wa;
            b->vx += dx / d * push * wb;
            b->vy += dy / d * push * wb;
            float k = 0.8f * dt;
            float mvx = (a->vx - b->vx) * k, mvy = (a->vy - b->vy) * k;
            a->vx -= mvx * wa;
            a->vy -= mvy * wa;
            b->vx += mvx * wb;
            b->vy += mvy * wb;
            float dt_heat = (a->t - b->t) * 0.04f * dt;
            a->t -= dt_heat * wa;
            b->t += dt_heat * wb;
        }
    }
    /* thick liquid: everything slows; the speed it keeps is its stretch */
    float drag = expf(-1.6f * dt);
    for (int i = 0; i < NBALL; i++) {
        ball_t *b = &f->ball[i];
        b->vx *= drag;
        b->vy *= drag;
        b->x += b->vx * dt;
        b->y += b->vy * dt;
        b->x = LV_CLAMP(-b->r * 0.3f, b->x, FC_SW + b->r * 0.3f);
        b->y = LV_CLAMP(-b->r * 0.3f, b->y, FC_SH + b->r * 0.3f);
        float v = sqrtf(b->vx * b->vx + b->vy * b->vy);
        float s = 1.0f + LV_MIN(v * 0.035f, 0.75f);
        b->s += (s - b->s) * LV_MIN(1.0f, dt * 3);
        if (v > 1.0f) {
            float k = LV_MIN(1.0f, dt * 4);
            float ux = b->ux + (b->vx / v - b->ux) * k, uy = b->uy + (b->vy / v - b->uy) * k;
            float n = sqrtf(ux * ux + uy * uy);
            if (n > 0.01f) {
                b->ux = ux / n;
                b->uy = uy / n;
            }
        }
    }
    f->clock += dt;
}

static float time_scale(const lava_t *f)
{
    static const float K[3] = { 0.6f, 1.0f, 1.7f };
    return K[f->cfg.speed];
}

/* Advances the lamp 'secs' seconds, in steps of at most 50 ms. */
static void advance(lava_t *f, float secs)
{
    while (secs > 0) {
        float dt = LV_MIN(secs, 0.05f);
        step(f, dt);
        secs -= dt;
    }
}

/* -------------------------------------------------------------------------- */
/* Drawing                                                                    */
/* -------------------------------------------------------------------------- */

/* How far a ball as drawn reaches, in scene rows. */
static float reach(const lava_t *f, int n)
{
    return f->ball[n].r * INFL * f->rb[n].s + 3;
}

/* What changed since the last draw: the balls that moved MOVE_PX or more
 * (or stretched or turned as much) are taken as they are now, and the rows
 * they reached and reach now are returned in [*y0, *y1). The lamp's axis
 * only when it turned more than 2 degrees: the IMU's noise, the watch held
 * still, would otherwise move the liquid's dither every frame and send the
 * whole screen. False when nothing is to be drawn. */
static bool snapshot(lava_t *f, int *y0, int *y1)
{
    float a = FC_SH, b = 0;
    bool all = f->full || f->hx * f->rhx + f->hy * f->rhy < AXIS_COS;
    if (all) {
        f->rhx = f->hx;
        f->rhy = f->hy;
    }
    for (int n = 0; n < NBALL; n++) {
        const ball_t *bl = &f->ball[n];
        rball_t *r = &f->rb[n];
        float dx = bl->x - r->x, dy = bl->y - r->y;
        /* the stretch's tip moves by its length times the turn */
        float dot = bl->ux * r->ux + bl->uy * r->uy;
        float turn = sqrtf(LV_MAX(0.0f, 2 * (1 - dot))) * (bl->s - 1) * bl->r * INFL;
        float grow = fabsf(bl->s - r->s) * bl->r;
        if (!all && dx * dx + dy * dy < MOVE_PX * MOVE_PX && turn < MOVE_PX && grow < MOVE_PX) {
            continue;
        }
        float e = reach(f, n);
        a = LV_MIN(a, r->y - e);
        b = LV_MAX(b, r->y + e);
        *r = (rball_t){ bl->x, bl->y, bl->s, bl->ux, bl->uy };
        e = reach(f, n);
        a = LV_MIN(a, r->y - e);
        b = LV_MAX(b, r->y + e);
    }
    if (all) {
        a = 0;
        b = FC_SH;
    }
    f->full = false;
    *y0 = LV_MAX(0, (int)a);
    *y1 = LV_MIN(FC_SH, (int)b + 1);
    return *y0 < *y1;
}

/* The field at a quarter of the screen, its rows j0..j1: cell (i, j) is the
 * scene's pixel (2i, 2j). Each ball as last drawn, only inside its box; the
 * stretch keeps its area. */
static void field(lava_t *f, int cj0, int cj1)
{
    float *F = f->field, *L = f->litf;
    memset(F + cj0 * CW, 0, (size_t)(cj1 - cj0 + 1) * CW * sizeof(float));
    memset(L + cj0 * CW, 0, (size_t)(cj1 - cj0 + 1) * CW * sizeof(float));
    const float hx = f->rhx, hy = f->rhy;
    for (int n = 0; n < NBALL; n++) {
        const rball_t *b = &f->rb[n];
        float r = f->ball[n].r, R = r * INFL;
        float ext = R * b->s;
        float ia = 1.0f / (R * b->s), ip = sqrtf(b->s) / R;
        int i0 = LV_MAX(0, (int)((b->x - ext) / 2)), i1 = LV_MIN(CW - 1, (int)((b->x + ext) / 2) + 1);
        int j0 = LV_MAX(cj0, (int)((b->y - ext) / 2)), j1 = LV_MIN(cj1, (int)((b->y + ext) / 2) + 1);
        float ux = b->ux, uy = b->uy;
        float dai = 2 * ux * ia, dpi = -2 * uy * ip;
        /* how far towards the bulb, over the ball's own radius */
        float ir = 1.0f / r, dli = 2 * hx * ir;
        for (int j = j0; j <= j1; j++) {
            float dy = 2.0f * j - b->y, dx = 2.0f * i0 - b->x;
            float a = (dx * ux + dy * uy) * ia, p = (-dx * uy + dy * ux) * ip;
            float l = (dx * hx + dy * hy) * ir;
            float *row = F + j * CW, *lrow = L + j * CW;
            for (int i = i0; i <= i1; i++) {
                float q = a * a + p * p;
                if (q < 1.0f) {
                    float w = 1.0f - q;
                    w *= w;
                    row[i] += w;
                    lrow[i] += w * l;
                }
                a += dai;
                p += dpi;
                l += dli;
            }
        }
    }
    const float K = EDGE / TH;
    for (int i = cj0 * CW; i < (cj1 + 1) * CW; i++) {
        float v = F[i] * K;
        f->lvl[i] = v >= 255.0f ? 255 : (uint8_t)v;
        /* only the wax and the rim of its glow are lit so: the liquid
         * round a blob would show a ring */
        if (F[i] <= 0.6f * TH) {
            f->lit[i] = 128;
            continue;
        }
        float s = LV_CLAMP(-1.0f, L[i] / F[i], 1.0f) * smooth01((F[i] * (1.0f / TH) - 0.6f) * 2.5f);
        f->lit[i] = (uint8_t)(128 + (int)(s * 127));
    }
}

/* A 4x4 ordered dither of the band, in 16.16: the liquid's gradient has no
 * steps (in RGB565 a dark gradient bands badly) */
static const int32_t DITHER[4][4] = {
    { -30720,   2048, -22528,  10240 },
    {  18432, -14336,  26624,  -6144 },
    { -18432,  14336, -26624,   6144 },
    {  30720,  -2048,  22528, -10240 },
};

/* Draws what moved since the last draw (everything with f->full) and shows
 * the rows that changed. */
static void render(lava_t *f)
{
    fk_t *k = &f->k;
    int y0, y1;
    if (!snapshot(f, &y0, &y1)) {
        return;                         /* nothing moved enough to see */
    }
    fk_bench_begin(k);
    /* an odd scene row reads two rows of the field */
    field(f, y0 >> 1, LV_MIN(CH - 1, ((y1 - 1) >> 1) + 1));
    uint16_t *out = k->work;
    /* the band of a pixel is linear in x and y: 16.16 */
    const float hx = f->rhx, hy = f->rhy;
    float pmax = fabsf(hx) * (FC_SW / 2.0f) + fabsf(hy) * (FC_SH / 2.0f);
    float kb = (NB - 1) / (2 * pmax);
    int32_t bx = (int32_t)(hx * kb * 65536), by = (int32_t)(hy * kb * 65536);
    int32_t b00 = (int32_t)(((-FC_SW / 2.0f + 0.5f) * hx + (-FC_SH / 2.0f + 0.5f) * hy + pmax)
                            * kb * 65536);
    const int32_t bmax = (NB - 1) << 16;
    /* the side of the wax towards the bulb is lit as if it were LIT_BANDS
     * bands nearer it, the far side as if further: twice 'lit' - 256, in
     * bands 16.16 */
    const int32_t klit = (LIT_BANDS << 16) / 256;
    for (int y = y0; y < y1; y++) {
        const int c0 = (y >> 1) * CW, c1 = (y & 1) ? c0 + CW : c0;
        const uint8_t *r0 = f->lvl + c0, *r1 = f->lvl + c1;
        const uint8_t *l0 = f->lit + c0, *l1 = f->lit + c1;
        uint16_t *vr = f->vr, *vl = f->vl;
        for (int i = 0; i < CW; i++) {
            vr[i] = (uint16_t)(r0[i] + r1[i]);          /* twice the level */
            vl[i] = (uint16_t)(l0[i] + l1[i]);
        }
        int32_t band = b00 + y * by;
        uint16_t *o = out + y * FC_SW;
        const int32_t *dith = DITHER[y & 3];
        for (int x = 0; x < FC_SW; x++, band += bx) {
            int i = x >> 1;
            uint32_t v;
            int32_t l;
            if (x & 1) {
                v = (uint32_t)(vr[i] + vr[i + 1]) >> 2;
                l = (int32_t)(vl[i] + vl[i + 1]) >> 1;
            } else {
                v = (uint32_t)vr[i] >> 1;
                l = vl[i];
            }
            int32_t bb = band + (l - 256) * klit + dith[x & 3];
            bb = bb < 0 ? 0 : bb > bmax ? bmax : bb;
            o[x] = f->pal[((bb + 32768) >> 16) * 256 + v];
        }
    }
    fk_show(k);
}

static void text(lava_t *f, bool force)
{
    struct tm now;
    aos_hal_time_now(&now);
    uint16_t wax = fc_hex(f->cfg.wax);
    if (f->k.aod) {
        fk_text(&f->k, &now, force, fk_dim_time(wax), fk_dim_date(), 255);
    } else {
        fk_text(&f->k, &now, force, fc_mix(0xFFFF, wax, 40), fc_mix(0xFFFF, wax, 60), 255);
    }
}

static void apply_cfg(lava_t *f)
{
    build_pal(f);
    f->full = true;
    text(f, true);
    render(f);
}

/* -------------------------------------------------------------------------- */

static void frame(void *ctx, uint32_t dt_ms)
{
    lava_t *f = ctx;
    if (!f || f->k.aod) {
        return;
    }
    f->acc += dt_ms;
    /* frame_ms is taken when the face is mounted: "smoother" turned off
     * since then halves the calls here, turned on waits for the next mount */
    if (!f->cfg.smooth && f->acc < STEP_MS - 10) {
        return;
    }
    uint32_t ms = LV_MIN(f->acc, 250u);
    f->acc = 0;
    fc_grav_update(&f->grav, LV_MIN(1.0f, ms / 600.0f));
    lamp_axis(f, LV_MIN(1.0f, ms / 900.0f));
    advance(f, ms / 1000.0f * time_scale(f));
    render(f);
}

static void *create(lv_obj_t *root)
{
    lava_t *f = lv_malloc_zeroed(sizeof(lava_t));
    if (!f) {
        return NULL;
    }
    f->field = malloc(CW * CH * sizeof(float));     /* PSRAM, 41 KB */
    f->litf = malloc(CW * CH * sizeof(float));      /* 41 KB */
    f->lvl = malloc(CW * CH);                       /* 10 KB */
    f->lit = malloc(CW * CH);                       /* 10 KB */
    f->pal = malloc(NB * 256 * sizeof(uint16_t));   /* 16 KB */
    if (!f->field || !f->litf || !f->lvl || !f->lit || !f->pal || !fk_init(&f->k, root, "lava")) {
        free(f->field);
        free(f->litf);
        free(f->lvl);
        free(f->lit);
        free(f->pal);
        lv_free(f);
        return NULL;
    }
    f->seed = (uint32_t)aos_hal_uptime_ms() * 2654435761u | 1u;
    cfg_load(f);
    f->cfg_ms = (uint32_t)aos_hal_uptime_ms();
    fc_grav_update(&f->grav, 1.0f);
    f->hx = 0;
    f->hy = 1;
    lamp_axis(f, 1.0f);
    balls_init(f);
    /* not a heap of cold balls at the start: some minutes of lamp already
     * behind it (physics only, ~800 steps) */
    float pre = PRE_SECS;
#ifdef AOS_SIM_BUILTIN
    const char *s = getenv("LAVA_SECS");
    if (s) pre = (float)atof(s);
    const char *seed = getenv("LAVA_SEED");
    if (seed) {
        f->seed = (uint32_t)atoi(seed) | 1u;
        balls_init(f);
    }
#endif
    advance(f, pre);
    build_pal(f);
    text(f, true);
    f->full = true;
    render(f);
    return f;
}

static void refresh(void *ctx, const struct tm *now)
{
    (void)now;
    lava_t *f = ctx;
    if (!f) {
        return;
    }
    uint32_t up = (uint32_t)aos_hal_uptime_ms();
    if (!f->k.aod && up - f->cfg_ms > 10000) {
        f->cfg_ms = up;
        if (cfg_load(f)) {
            apply_cfg(f);
            return;
        }
    }
    text(f, false);
}

static void set_aod(void *ctx, bool aod)
{
    lava_t *f = ctx;
    if (!f || f->k.aod == aod) {
        return;
    }
    f->k.aod = aod;
    if (!aod) {
        f->cfg_ms = (uint32_t)aos_hal_uptime_ms();
        cfg_load(f);
        f->acc = 0;
    }
    apply_cfg(f);
}

/* A tap warms the wax under the finger: that blob sets off upwards. */
static bool touch(void *ctx, aos_face_touch_t what, int x, int y)
{
    lava_t *f = ctx;
    if (!f || what != AOS_FACE_TOUCH_TAP || f->k.aod) {
        return false;                    /* the long press opens the picker */
    }
    float sx = x / 2.0f, sy = y / 2.0f;
    bool hit = false;
    for (int i = 0; i < NBALL; i++) {
        ball_t *b = &f->ball[i];
        float dx = b->x - sx, dy = b->y - sy, r = b->r + 14;
        if (dx * dx + dy * dy < r * r) {
            b->t = 1.0f;
            hit = true;
        }
    }
    return hit;
}

static void destroy(void *ctx)
{
    lava_t *f = ctx;
    if (!f) {
        return;
    }
    fk_deinit(&f->k);
    free(f->field);
    free(f->litf);
    free(f->lvl);
    free(f->lit);
    free(f->pal);
    lv_free(f);
}

static bool lava_get(aos_watchface_t *face)
{
    face->id       = FACE_ID;
    face->name     = N_("Lámpara de lava");
    face->create   = create;
    face->refresh  = refresh;
    face->set_aod  = set_aod;
    face->destroy  = destroy;
    face->flags    = AOS_FACE_FLAG_TOUCH;
    face->touch    = touch;
    face->frame    = frame;
    /* "smoother" decides the host's rate: read here, which on the watch runs
     * every time the face is mounted (in the simulator, once at start) */
    char txt[256];
    cfg_t c;
    cfg_read(txt, sizeof(txt));
    cfg_parse(txt, &c);
    face->frame_ms = c.smooth ? SMOOTH_MS : STEP_MS;
    return true;
}

AOS_FACE_ENTRY(lava_get);
