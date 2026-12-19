/*
 * AmoledOS - Touch glow: neon where the finger goes, fading back to black.
 *
 * A black screen with the time. A finger lights a neon trace wherever it
 * touches or drags, and the trace fades by itself, the way a UV lamp leaves a
 * glowing mark on photoreactive paper: a white-hot flash, a quick drop to
 * the neon's colour, then a long dim afterglow until only the time is left.
 *
 * The model, at half resolution (184x224 cells of 2x2 pixels, PSRAM):
 *
 *   - every cell keeps its PHASE on one decay curve, 'u' (0 = just lit,
 *     U_END = black), not a brightness. The curve is a fast exponential
 *     plus a slow tail, like a phosphor's afterglow; the brightness is
 *     curve[u]. Fading is the same for every cell, u += du, where du comes
 *     from the time elapsed and the fade chosen on the page;
 *   - the finger deposits a profile across the stroke, a bright core and a
 *     wide soft halo: a cell takes the deposit where it is brighter than
 *     what the cell has left, by jumping to the phase of that brightness
 *     (inv[]). So the halo starts further down the curve than the core and
 *     dies sooner: a trace thins as it fades, as the real thing does;
 *   - a cell's colour is lut[hue][brightness]: the neon scaled, going white
 *     at the top. With the rainbow the hue of what is deposited turns with
 *     the time, so a long stroke is a gradient; each cell keeps its own.
 *
 * Drawing costs only what glows: each row keeps the span of its lit cells,
 * the fade walks those spans only, and only the rows whose colours changed
 * are shown (face_common.h: straight to the panel when nothing is over the
 * face). When everything is black again, frame() returns at once and
 * nothing is drawn until the next touch. frame_ms caps it at 25 fps.
 *
 * The time is a mask over the scene with a dark halo (face_common.h), so it
 * reads on top of the brightest neon.
 *
 * The touch, as Jardín zen does it, with one change: PRESS lights a dot at
 * once (a tap glows where it lands). A stroke that sets off up or down is
 * held back for its first 120 ms: a quick flick in that time is still the
 * system's (up the launcher, down the control centre) and leaves only the
 * dot. One that sets off sideways is the face's after 6 px, however fast:
 * on the bare face a sideways swipe does nothing, and LVGL would otherwise
 * call any stroke over 30 px in those 120 ms a swipe. Once the stroke is the
 * face's the system's swipes are held off (aos_ui_block_gestures) until the
 * finger lifts, and the long press while drawing is the face's too. A
 * finger held still is the long press, and the picker opens; so does the
 * double tap.
 *
 * Settings: face_glow.cfg beside the face in the flash, key=value lines
 * written by its page in the portal (/face_glow):
 *   color=verde|cian|azul|violeta|magenta|rojo|naranja|arcoiris
 *   grosor=fino|medio|grueso
 *   desvanecido=<seconds>: 5, 15, 30, 60, 120 or 300
 * Read when the face is made, when the screen lights and every 10 s.
 *
 * Dimmed: the time in grey on black; whatever glowed is cleared.
 *
 * GLOW_DEMO=1 in the simulator draws three strokes of different ages, for
 * the screenshots, GLOW_DEMO=2 the three fresh, to watch them fade; GLOW_BENCH=1 prints what the frames draw. getenv() always
 * answers NULL on the board.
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
#include <time.h>

#define FACE_ID     "face.glow"
#define CFG_FILE    "face_glow.cfg"

#define SW          FC_SW
#define SH          FC_SH
#define U_END       4095            /* the phase of black */
#define NHUE        64              /* hues of the rainbow */
#define RAINBOW_MS  4000            /* a turn of the rainbow */
#define PROF_RES    4               /* profile samples per cell */
#define PROF_N      (24 * PROF_RES)
#define STEP_MS     40              /* 25 fps at most */
#define ARM_MS      120             /* a stroke is the face's after this */
#define ARM_PX      10
#define ARM_SIDE_PX 6               /* a sideways stroke is the face's after this */
#define PEND_MAX    48
#define CFG_EVERY   10000
#define TIME_Y      (FC_H / 2)
#define TIME_SCALE  1.9f

enum { COL_VERDE, COL_CIAN, COL_AZUL, COL_VIOLETA, COL_MAGENTA, COL_ROJO,
       COL_NARANJA, COL_ARCOIRIS, COL_N };

static const char *const COL_KEY[COL_N] = {
    "verde", "cian", "azul", "violeta", "magenta", "rojo", "naranja", "arcoiris"
};

/* the neon of each; the rainbow's are made from the hue */
static const uint32_t COL_RGB[COL_ARCOIRIS] = {
    0x39FF6A, 0x00E6FF, 0x2F6BFF, 0x9A4DFF, 0xFF2FD2, 0xFF2A48, 0xFF8A1C
};

/* the core's radius in cells (half the line's width in pixels) */
static const float WIDTH_CORE[3] = { 1.4f, 2.3f, 3.6f };

typedef struct {
    uint8_t  color;
    uint8_t  width;                 /* 0 fine, 1 medium, 2 thick */
    uint32_t fade_ms;
} cfg_t;

typedef struct {
    fc_t        fc;
    lv_obj_t   *root;
    bool        aod;

    uint16_t   *u;                  /* SW*SH: phase on the curve */
    uint8_t    *hue;                /* SW*SH: the hue it was lit with */
    uint16_t   *lut;                /* NHUE*256: hue x brightness -> colour */
    uint8_t    *curve;              /* U_END+1: phase -> brightness */
    uint16_t    inv[256];           /* brightness -> first phase at or under it */
    uint8_t     prof[PROF_N + 1];   /* brightness by distance from the stroke */
    float       reach;              /* where the profile ends, in cells */

    int16_t     lx0[SH], lx1[SH];   /* each row's lit span */
    bool        any_lit;
    uint8_t     rdirty[SH];         /* rows whose colours changed */
    int16_t     dx0, dx1;
    bool        any_dirty;

    uint32_t    last_ms, acc;       /* the fade's clock */

    cfg_t       cfg;
    char        cfg_sig[256];
    uint32_t    cfg_ms;

    /* the finger */
    bool        down, armed, blocked;
    uint32_t    down_ms, touch_ms;
    int16_t     px0, py0, lx, ly, moved;
    uint16_t    pend[2 * PEND_MAX];
    int         n_pend;

    char        last_hhmm[8];
#ifdef AOS_SIM_BUILTIN
    bool        bench;
    uint32_t    b_t0, b_frames, b_drawn, b_rows;
#endif
} glow_t;

static inline uint32_t up_ms(void)
{
    return (uint32_t)aos_hal_uptime_ms();
}

/* -------------------------------------------------------------------------- */
/* Settings                                                                   */
/* -------------------------------------------------------------------------- */

static void file_path(char *out, size_t n, const char *name)
{
    for (int i = 0; i < aos_watchface_count(); i++) {
        const aos_watchface_t *f = aos_watchface_at(i);
        const char *path = aos_watchface_path(i);
        if (f && path && strcmp(f->id, FACE_ID) == 0) {
            const char *slash = strrchr(path, '/');
            if (slash) {
                snprintf(out, n, "%.*s/%s", (int)(slash - path), path, name);
                return;
            }
        }
    }
    snprintf(out, n, "%s/%s", aos_hal_path_data(), name);
}

static void cfg_defaults(cfg_t *c)
{
    c->color = COL_VERDE;
    c->width = 1;
    c->fade_ms = 30000;
}

/* Returns whether the file differs from the one read last time. */
static bool cfg_load(glow_t *g)
{
    char path[128], txt[256];
    file_path(path, sizeof(path), CFG_FILE);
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
            if (strcmp(k, "color") == 0) {
                for (int i = 0; i < COL_N; i++) {
                    if (strcmp(v, COL_KEY[i]) == 0) {
                        c->color = (uint8_t)i;
                    }
                }
            } else if (strcmp(k, "grosor") == 0) {
                c->width = strcmp(v, "fino") == 0   ? 0
                         : strcmp(v, "grueso") == 0 ? 2 : 1;
            } else if (strcmp(k, "desvanecido") == 0) {
                int s = atoi(v);
                c->fade_ms = (uint32_t)(s == 5 || s == 15 || s == 60 || s == 120 || s == 300
                                        ? s : 30) * 1000u;
            }
        }
        line = next;
    }
    return true;
}

/* -------------------------------------------------------------------------- */
/* The tables: the decay curve, the colours, the stroke's profile             */
/* -------------------------------------------------------------------------- */

/* The afterglow at s (0 just lit, 1 the end of the fade), 1..0: half of it a
 * quick exponential (the flash, gone in the first few percent), half a slow
 * tail that lingers dim. Display-encoded brightness, as RGB565 is. */
static float afterglow(float s)
{
    if (s >= 1.0f) {
        return 0.0f;
    }
    return 0.5f * expf(-s / 0.035f) + 0.5f * powf(1.0f - s, 1.8f);
}

static void make_curve(glow_t *g)
{
    for (int i = 0; i <= U_END; i++) {
        float b = afterglow((float)i / U_END);
        int v = (int)(b * 255.0f + 0.5f);
        g->curve[i] = (uint8_t)LV_CLAMP(0, v, 255);
    }
    g->curve[U_END] = 0;
    int u = 0;
    for (int b = 255; b >= 0; b--) {
        while (u < U_END && g->curve[u] > b) {
            u++;
        }
        g->inv[b] = (uint16_t)u;
    }
}

static uint32_t hue_rgb(int h)
{
    float f = (float)h * 6.0f / NHUE;
    int i = (int)f;
    float t = f - i;
    float r, gg, b;
    switch (i % 6) {
    case 0:  r = 1;     gg = t;     b = 0;     break;
    case 1:  r = 1 - t; gg = 1;     b = 0;     break;
    case 2:  r = 0;     gg = 1;     b = t;     break;
    case 3:  r = 0;     gg = 1 - t; b = 1;     break;
    case 4:  r = t;     gg = 0;     b = 1;     break;
    default: r = 1;     gg = 0;     b = 1 - t; break;
    }
    return ((uint32_t)(r * 255) << 16) | ((uint32_t)(gg * 255) << 8) | (uint32_t)(b * 255);
}

/* The colour of a cell by its brightness: the neon scaled up to 0.7, and
 * over it going white, the hot core of a fresh trace. */
static void make_lut(glow_t *g)
{
    for (int h = 0; h < NHUE; h++) {
        uint32_t rgb = g->cfg.color == COL_ARCOIRIS ? hue_rgb(h) : COL_RGB[g->cfg.color];
        float nr = (float)((rgb >> 16) & 0xFF), ng = (float)((rgb >> 8) & 0xFF),
              nb = (float)(rgb & 0xFF);
        for (int l = 0; l < 256; l++) {
            float b = l / 255.0f;
            float k = b / 0.7f;
            if (k > 1.0f) k = 1.0f;
            float w = (b - 0.68f) / 0.32f;
            w = w < 0 ? 0 : (w > 1 ? 1 : w);
            w = w * (2 - w) * 0.9f;
            float r = nr * k * (1 - w) + 255 * w;
            float gg = ng * k * (1 - w) + 255 * w;
            float bb = nb * k * (1 - w) + 255 * w;
            g->lut[h * 256 + l] = fc_rgb((uint8_t)r, (uint8_t)gg, (uint8_t)bb);
        }
    }
}

/* Across the stroke: a bright core with soft edges and a wide halo under
 * it, by the distance from the finger's path in cells. */
static void make_profile(glow_t *g)
{
    float rc = WIDTH_CORE[g->cfg.width];
    float rh = rc * 3.5f + 5.0f;
    g->reach = rh;
    for (int i = 0; i <= PROF_N; i++) {
        float d = (float)i / PROF_RES;
        float core = 1.0f;
        float e0 = rc * 0.45f;
        if (d > e0) {
            float t = (d - e0) / (rc - e0);
            t = t > 1 ? 1 : t;
            core = 1.0f - t * t * (3 - 2 * t);
        }
        /* the halo: a glow close round the core and a faint wide bloom */
        float q1 = d / (rc + 2.5f), q2 = d / (rh * 0.55f);
        float halo = 0.52f * expf(-q1 * q1) + 0.2f * expf(-q2 * q2);
        float p = core > halo ? core : halo;
        g->prof[i] = d >= rh ? 0 : (uint8_t)(p * 255.0f + 0.5f);
    }
}

/* -------------------------------------------------------------------------- */
/* The glow                                                                   */
/* -------------------------------------------------------------------------- */

static inline void mark(glow_t *g, int x, int y)
{
    g->rdirty[y] = 1;
    if (x < g->dx0) g->dx0 = (int16_t)x;
    if (x + 1 > g->dx1) g->dx1 = (int16_t)(x + 1);
    g->any_dirty = true;
}

static inline void lit(glow_t *g, int x, int y)
{
    if (g->lx0[y] >= g->lx1[y]) {
        g->lx0[y] = (int16_t)x;
        g->lx1[y] = (int16_t)(x + 1);
    } else {
        if (x < g->lx0[y]) g->lx0[y] = (int16_t)x;
        if (x + 1 > g->lx1[y]) g->lx1[y] = (int16_t)(x + 1);
    }
    g->any_lit = true;
}

static void clear_all(glow_t *g)
{
    for (int i = 0; i < SW * SH; i++) {
        g->u[i] = U_END;
    }
    memset(g->fc.small, 0, SW * SH * sizeof(uint16_t));
    memset(g->lx0, 0, sizeof(g->lx0));
    memset(g->lx1, 0, sizeof(g->lx1));
    memset(g->rdirty, 0, sizeof(g->rdirty));
    g->any_lit = g->any_dirty = false;
    g->dx0 = SW;
    g->dx1 = 0;
    g->acc = 0;
}

static uint8_t hue_now(void)
{
    return (uint8_t)((up_ms() / (RAINBOW_MS / NHUE)) % NHUE);
}

/* Light the segment a-b (screen pixels) with the stroke's profile. */
static void deposit(glow_t *g, float ax, float ay, float bx, float by, uint8_t hue)
{
    ax *= 0.5f; ay *= 0.5f; bx *= 0.5f; by *= 0.5f;
    float r = g->reach;
    int x0 = (int)floorf(LV_MIN(ax, bx) - r), x1 = (int)ceilf(LV_MAX(ax, bx) + r);
    int y0 = (int)floorf(LV_MIN(ay, by) - r), y1 = (int)ceilf(LV_MAX(ay, by) + r);
    x0 = LV_MAX(x0, 0); y0 = LV_MAX(y0, 0);
    x1 = LV_MIN(x1, SW); y1 = LV_MIN(y1, SH);
    float dx = bx - ax, dy = by - ay, l2 = dx * dx + dy * dy;
    float inv_l2 = l2 > 1e-6f ? 1.0f / l2 : 0.0f;
    float r2 = r * r;
    const uint16_t *lut = g->lut + hue * 256;
    for (int y = y0; y < y1; y++) {
        float py = y + 0.5f - ay;
        for (int x = x0; x < x1; x++) {
            float px = x + 0.5f - ax;
            float t = (px * dx + py * dy) * inv_l2;
            t = t < 0 ? 0 : (t > 1 ? 1 : t);
            float ex = px - t * dx, ey = py - t * dy;
            float d2 = ex * ex + ey * ey;
            if (d2 >= r2) {
                continue;
            }
            int k = (int)(sqrtf(d2) * PROF_RES);
            uint8_t p = g->prof[k > PROF_N ? PROF_N : k];
            int i = y * SW + x;
            if (p <= g->curve[g->u[i]]) {
                continue;
            }
            g->u[i] = g->inv[p];
            g->hue[i] = hue;
            uint16_t c = lut[g->curve[g->u[i]]];
            if (g->fc.small[i] != c) {
                g->fc.small[i] = c;
                mark(g, x, y);
            }
            lit(g, x, y);
        }
    }
}

/* Moves every lit cell du further down the curve; only the lit spans. */
static void decay(glow_t *g, uint32_t du)
{
    bool any = false;
    for (int y = 0; y < SH; y++) {
        int a = g->lx0[y], b = g->lx1[y];
        if (a >= b) {
            continue;
        }
        int n0 = SW, n1 = 0;
        uint16_t *u = g->u + y * SW;
        uint16_t *s = g->fc.small + y * SW;
        const uint8_t *hue = g->hue + y * SW;
        for (int x = a; x < b; x++) {
            uint32_t v = u[x];
            if (v >= U_END) {
                continue;
            }
            uint8_t before = g->curve[v];
            v += du;
            if (v > U_END) v = U_END;
            u[x] = (uint16_t)v;
            uint8_t l = g->curve[v];
            if (l != before) {
                uint16_t c = g->lut[hue[x] * 256 + l];
                if (s[x] != c) {
                    s[x] = c;
                    mark(g, x, y);
                }
            }
            if (v < U_END) {
                if (x < n0) n0 = x;
                n1 = x + 1;
            }
        }
        if (n0 < n1) {
            g->lx0[y] = (int16_t)n0;
            g->lx1[y] = (int16_t)n1;
            any = true;
        } else {
            g->lx0[y] = g->lx1[y] = 0;
        }
    }
    g->any_lit = any;
}

/* The colours again (a new colour from the page): every lit cell. */
static void recolor(glow_t *g)
{
    for (int y = 0; y < SH; y++) {
        for (int x = g->lx0[y]; x < g->lx1[y]; x++) {
            int i = y * SW + x;
            uint16_t c = g->u[i] >= U_END ? 0 : g->lut[g->hue[i] * 256 + g->curve[g->u[i]]];
            if (g->fc.small[i] != c) {
                g->fc.small[i] = c;
                mark(g, x, y);
            }
        }
    }
}

/* Shows the rows that changed, in runs. */
static void flush(glow_t *g)
{
    if (!g->any_dirty) {
        return;
    }
    int y = 0;
    while (y < SH) {
        if (!g->rdirty[y]) {
            y++;
            continue;
        }
        int y0 = y;
        while (y < SH && g->rdirty[y]) {
            g->rdirty[y++] = 0;
        }
        fc_present(&g->fc, g->dx0, y0, g->dx1, y);
#ifdef AOS_SIM_BUILTIN
        g->b_rows += (uint32_t)(y - y0);
#endif
    }
#ifdef AOS_SIM_BUILTIN
    g->b_drawn++;
#endif
    g->dx0 = SW;
    g->dx1 = 0;
    g->any_dirty = false;
}

/* -------------------------------------------------------------------------- */
/* The time                                                                   */
/* -------------------------------------------------------------------------- */

static void text_update(glow_t *g, const struct tm *now, bool force)
{
    char hhmm[8];
    snprintf(hhmm, sizeof(hhmm), "%02d:%02d", now->tm_hour, now->tm_min);
    if (!force && strcmp(hhmm, g->last_hhmm) == 0) {
        return;
    }
    snprintf(g->last_hhmm, sizeof(g->last_hhmm), "%s", hhmm);
    fc_mask_t old = g->fc.mask[0];
    g->fc.mask[0].a = NULL;
    uint16_t col = g->aod ? fc_hex(0x8C8C8C) : fc_hex(0xF2F2F2);
    fc_mask_text(&g->fc.mask[0], g->root, hhmm, aos_font_huge, TIME_SCALE,
                 FC_W / 2, TIME_Y, col, !g->aod);
    fc_present_mask(&g->fc, &old);
    free(old.a);
    fc_present_mask(&g->fc, &g->fc.mask[0]);
}

/* -------------------------------------------------------------------------- */
/* The demo (simulator only)                                                  */
/* -------------------------------------------------------------------------- */

#ifdef AOS_SIM_BUILTIN
/* A curve as segments, its hue turning along it with the rainbow. */
static void demo_curve(glow_t *g, int kind, int h0)
{
    float px = 0, py = 0;
    for (int i = 0; i <= 60; i++) {
        float t = i / 60.0f, x, y;
        if (kind == 0) {            /* a wave across the top */
            x = 30 + t * 308;
            y = 92 + 34 * sinf(t * 2.2f * FC_PI);
        } else if (kind == 1) {     /* a loop on the left, under the time */
            float a = t * 2.15f * FC_PI;
            x = 112 + 70 * cosf(a) * (1 - 0.25f * t);
            y = 320 + 52 * sinf(a) * (1 - 0.25f * t);
        } else {                    /* a swoosh up the right */
            x = 214 + t * 120 - 30 * sinf(t * FC_PI);
            y = 392 - t * 250 + 20 * sinf(t * 2 * FC_PI);
        }
        uint8_t hue = (uint8_t)((h0 + i / 2) % NHUE);
        if (i) {
            deposit(g, px, py, x, y, hue);
        }
        px = x;
        py = y;
    }
}

static void demo(glow_t *g, int mode)
{
    if (mode == 2) {                /* all three fresh, to watch them fade */
        demo_curve(g, 0, 0);
        demo_curve(g, 1, 20);
        demo_curve(g, 2, 40);
        return;
    }
    demo_curve(g, 0, 0);
    decay(g, U_END * 45 / 100);
    demo_curve(g, 1, 20);
    decay(g, U_END * 6 / 100);
    demo_curve(g, 2, 40);
    decay(g, 6);
}
#endif

/* -------------------------------------------------------------------------- */
/* The face                                                                   */
/* -------------------------------------------------------------------------- */

static void apply_cfg(glow_t *g)
{
    make_lut(g);
    make_profile(g);
    recolor(g);
}

static void gestures(glow_t *g, bool block)
{
    if (g->blocked != block) {
        g->blocked = block;
        aos_ui_block_gestures(block);
    }
}

static void stroke_end(glow_t *g)
{
    g->down = g->armed = false;
    g->n_pend = 0;
    gestures(g, false);
}

static void *create(lv_obj_t *root)
{
    glow_t *g = lv_malloc_zeroed(sizeof(glow_t));
    if (!g) {
        return NULL;
    }
    g->root = root;
    /* everything in PSRAM: calloc of more than 1 KB goes there */
    g->u = malloc(SW * SH * sizeof(uint16_t));
    g->hue = calloc(SW * SH, 1);
    g->lut = malloc(NHUE * 256 * sizeof(uint16_t));
    g->curve = malloc(U_END + 1);
    if (!g->u || !g->hue || !g->lut || !g->curve || !fc_init(&g->fc, root)) {
        free(g->u); free(g->hue); free(g->lut); free(g->curve);
        lv_free(g);
        return NULL;
    }
    make_curve(g);
    clear_all(g);
    cfg_load(g);
    apply_cfg(g);
    g->cfg_ms = g->last_ms = up_ms();
#ifdef AOS_SIM_BUILTIN
    if (getenv("GLOW_DEMO")) {
        demo(g, atoi(getenv("GLOW_DEMO")));
    }
    g->bench = getenv("GLOW_BENCH") != NULL;
    g->b_t0 = up_ms();
#endif
    struct tm now;
    aos_hal_time_now(&now);
    text_update(g, &now, true);
    flush(g);
    return g;
}

static void refresh(void *ctx, const struct tm *now)
{
    glow_t *g = ctx;
    if (!g) {
        return;
    }
    uint32_t up = up_ms();
    if (!g->aod) {
        /* a finger that never came up (the face was covered mid-stroke) */
        if (g->down && up - g->touch_ms > 3000) {
            stroke_end(g);
        }
        if (!g->down && up - g->cfg_ms > CFG_EVERY) {
            g->cfg_ms = up;
            if (cfg_load(g)) {
                apply_cfg(g);
            }
        }
    }
    text_update(g, now, false);
}

static void set_aod(void *ctx, bool aod)
{
    glow_t *g = ctx;
    if (!g || g->aod == aod) {
        return;
    }
    if (g->down) {
        stroke_end(g);
    }
    g->aod = aod;
    /* dimmed is only the time; lit again, the paper starts black */
    clear_all(g);
    if (!aod) {
        g->cfg_ms = g->last_ms = up_ms();
        if (cfg_load(g)) {
            apply_cfg(g);
        }
    }
    struct tm now;
    aos_hal_time_now(&now);
    text_update(g, &now, true);
    fc_present_all(&g->fc);
}

static void frame(void *ctx, uint32_t dt_ms)
{
    (void)dt_ms;
    glow_t *g = ctx;
    if (!g || g->aod) {
        return;
    }
    uint32_t now = up_ms();
    uint32_t el = now - g->last_ms;
    g->last_ms = now;
#ifdef AOS_SIM_BUILTIN
    /* GLOW_BENCH=1: every two seconds, the frames that ran, the ones that
     * drew and the rows they showed (of 224) */
    if (g->bench) {
        g->b_frames++;
        if (now - g->b_t0 >= 2000) {
            printf("[glow] %u frames, %u drew, %u rows, lit=%d\n",
                   (unsigned)g->b_frames, (unsigned)g->b_drawn, (unsigned)g->b_rows,
                   (int)g->any_lit);
            g->b_frames = g->b_drawn = g->b_rows = 0;
            g->b_t0 = now;
        }
    }
#endif
    if (!g->any_lit && !g->any_dirty) {
        g->acc = 0;
        return;                     /* all black: nothing to do */
    }
    /* the clock is ours, not dt: back from an app, what glowed has gone on
     * fading all the while */
    uint32_t fade = g->cfg.fade_ms;
    if (el > fade) {
        el = fade;
    }
    g->acc += el * U_END;
    uint32_t du = g->acc / fade;
    g->acc %= fade;
    if (du && g->any_lit) {
        decay(g, du);
    }
    flush(g);
}

static void draw_pending(glow_t *g, int x, int y)
{
    uint8_t h = hue_now();
    float ax = g->px0, ay = g->py0;
    for (int i = 0; i < g->n_pend; i++) {
        float bx = g->pend[2 * i], by = g->pend[2 * i + 1];
        deposit(g, ax, ay, bx, by, h);
        ax = bx;
        ay = by;
    }
    deposit(g, ax, ay, (float)x, (float)y, h);
    g->n_pend = 0;
}

static bool touch(void *ctx, aos_face_touch_t what, int x, int y)
{
    glow_t *g = ctx;
    if (!g || g->aod) {
        return false;
    }
    uint32_t now = up_ms();
    switch (what) {
    case AOS_FACE_TOUCH_PRESS:
        g->down = true;
        g->armed = false;
        g->down_ms = g->touch_ms = now;
        g->px0 = g->lx = (int16_t)x;
        g->py0 = g->ly = (int16_t)y;
        g->moved = 0;
        g->n_pend = 0;
        /* a touch glows where it lands, at once */
        deposit(g, (float)x, (float)y, (float)x, (float)y, hue_now());
        return true;

    case AOS_FACE_TOUCH_MOVE: {
        if (!g->down) {
            return false;
        }
        g->touch_ms = now;
        int m = LV_MAX(abs(x - g->px0), abs(y - g->py0));
        if (m > g->moved) g->moved = (int16_t)m;
        if (!g->armed) {
            int step = LV_MAX(abs(x - g->lx), abs(y - g->ly));
            if (step >= 3 && g->n_pend < PEND_MAX) {
                g->pend[2 * g->n_pend] = (uint16_t)x;
                g->pend[2 * g->n_pend + 1] = (uint16_t)y;
                g->n_pend++;
                g->lx = (int16_t)x;
                g->ly = (int16_t)y;
            }
            /* sideways the face's swipes do nothing, so a stroke that sets
             * off sideways is the face's at once, however fast; one that
             * sets off up or down waits ARM_MS, for the launcher and the
             * control centre */
            int dx = abs(x - g->px0), dy = abs(y - g->py0);
            bool sideways = g->moved >= ARM_SIDE_PX && dx > dy;
            if (sideways || (now - g->down_ms >= ARM_MS && g->moved >= ARM_PX)) {
                /* a stroke, not a flick: the face's from here */
                g->armed = true;
                gestures(g, true);
                draw_pending(g, x, y);
                g->lx = (int16_t)x;
                g->ly = (int16_t)y;
            }
            return true;
        }
        if (x != g->lx || y != g->ly) {
            deposit(g, g->lx, g->ly, (float)x, (float)y, hue_now());
            g->lx = (int16_t)x;
            g->ly = (int16_t)y;
        }
        return true;
    }

    case AOS_FACE_TOUCH_RELEASE: {
        if (!g->down) {
            return false;
        }
        bool was = g->armed;
        if (was && (x != g->lx || y != g->ly)) {
            deposit(g, g->lx, g->ly, (float)x, (float)y, hue_now());
        }
        stroke_end(g);
        return was;
    }

    case AOS_FACE_TOUCH_LONG:
        /* drawing: the long press is the face's. A finger held still is
         * the picker's, as on every face. */
        if (g->down && g->armed) {
            return true;
        }
        g->down = false;
        g->n_pend = 0;
        return false;

    case AOS_FACE_TOUCH_TAP:
    default:
        return false;
    }
}

static void destroy(void *ctx)
{
    glow_t *g = ctx;
    if (!g) {
        return;
    }
    gestures(g, false);
    fc_deinit(&g->fc);
    free(g->u);
    free(g->hue);
    free(g->lut);
    free(g->curve);
    lv_free(g);
}

static bool glow_get(aos_watchface_t *face)
{
    face->id       = FACE_ID;
    face->name     = N_("Touch glow");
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

AOS_FACE_ENTRY(glow_get);
