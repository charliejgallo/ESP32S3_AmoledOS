/*
 * AmoledOS - Fire: the demoscene's, licking up the time.
 *
 * Every cell of heat is the mean of the cells under it, a little cooler. How
 * much cooler comes from a map of smooth noise that scrolls up with the
 * flames: where the map is cold the heat dies early, where it is mild it
 * climbs, and that is what makes tongues instead of a blur (a random cooling
 * per cell made a glowing smear; the PSX Doom's scatter, speckle and a wind
 * it cannot help). The embers are two hidden rows under the screen, and the
 * digits burn too, so small flames lick up off them. Tilting the watch leans
 * the flames away from gravity. A tap changes the flame: orange, the blue of
 * gas, green.
 *
 * The scene is half resolution and the time a mask over it (face_clock.h);
 * each step is drawn whole and only the rows that changed go to the panel,
 * which is most of them (the black above the flames is what is spared).
 * 25 steps a second. Dimmed: the time in grey and the embers along the
 * bottom, still and dark.
 */
#include "aos_watchface.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_hal.h"
#include "aos_ui.h"
#include "../../common/face_clock.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define PREF_COLOR  "fuego_color"
#define STEP_MS     40              /* 25 steps a second */
#define COOL_H      256             /* rows of the cooling map, wrapping */
#define COOL_MAX    8               /* its coldest cell, heat a row */

typedef struct { uint8_t at; uint32_t c; } stop_t;

/* the flames a tap goes through: heat 0..255 to colour */
static const struct {
    const char  *name;
    stop_t       stop[7];
    uint32_t     text;              /* the time over it */
} FLAME[] = {
    { N_("Naranja"), { { 0, 0x000000 }, { 40, 0x000000 }, { 80, 0x5A0800 }, { 125, 0xC01800 },
                       { 170, 0xF06000 }, { 215, 0xFFC020 }, { 255, 0xFFF8D0 } }, 0xFFF2D8 },
    { N_("Gas"),     { { 0, 0x000000 }, { 40, 0x000000 }, { 80, 0x08084A }, { 125, 0x1020B0 },
                       { 170, 0x2070F0 }, { 215, 0x60D0FF }, { 255, 0xF0FCFF } }, 0xE8F6FF },
    { N_("Verde"),   { { 0, 0x000000 }, { 40, 0x000000 }, { 80, 0x063A08 }, { 125, 0x10901A },
                       { 170, 0x40D020 }, { 215, 0xC0F040 }, { 255, 0xF6FFD8 } }, 0xF0FFE0 },
};
#define NFLAME ((int)(sizeof(FLAME) / sizeof(FLAME[0])))

typedef struct {
    fk_t       k;
    int        color;
    uint32_t   seed;
    uint8_t   *heat;            /* FC_SW x (FC_SH + 2): two rows of embers below */
    uint8_t   *cool;            /* FC_SW x COOL_H, the cooling map */
    uint8_t    cool_y;
    float      lean_acc;
    fc_grav_t  grav;
    uint16_t   pal[256];
} fire_t;

static inline uint32_t rnd(fire_t *f)
{
    return fc_rand(&f->seed);
}

static void build_pal(fire_t *f)
{
    const stop_t *stop = FLAME[f->color].stop;
    for (int i = 0; i < 256; i++) {
        int s = 0;
        while (stop[s + 1].at < i) s++;
        float t = (float)(i - stop[s].at) / (float)(stop[s + 1].at - stop[s].at);
        uint32_t a = stop[s].c, b = stop[s + 1].c;
        uint8_t r = (uint8_t)(((a >> 16) & 255) * (1 - t) + ((b >> 16) & 255) * t);
        uint8_t g = (uint8_t)(((a >> 8) & 255) * (1 - t) + ((b >> 8) & 255) * t);
        uint8_t bl = (uint8_t)((a & 255) * (1 - t) + (b & 255) * t);
        f->pal[i] = fc_rgb(r, g, bl);
    }
}

/* the cooling map: value noise, blurred, wrapping vertically */
static void build_cool(fire_t *f)
{
    uint8_t *c = f->cool;
    const int W = FC_SW;
    for (int i = 0; i < W * COOL_H; i++) {
        c[i] = (uint8_t)(rnd(f) & 255);
    }
    uint8_t *tmp = f->k.tmask;          /* scratch: fk_text() makes it again */
    for (int pass = 0; pass < 3; pass++) {
        for (int y = 0; y < COOL_H; y++) {
            for (int x = 0; x < W; x++) {
                uint32_t sum = 0;
                for (int k = -3; k <= 3; k++) {
                    int xx = x + k < 0 ? 0 : x + k >= W ? W - 1 : x + k;
                    sum += c[y * W + xx];
                }
                tmp[(y & 127) * W + x] = (uint8_t)(sum / 7);
            }
            if ((y & 127) == 127) {
                memcpy(c + (y - 127) * W, tmp, 128 * W);
            }
        }
        for (int x = 0; x < W; x++) {
            uint8_t col[COOL_H];
            for (int y = 0; y < COOL_H; y++) {
                uint32_t sum = 0;
                for (int k = -3; k <= 3; k++) {
                    sum += c[((y + k) & (COOL_H - 1)) * W + x];
                }
                col[y] = (uint8_t)(sum / 7);
            }
            for (int y = 0; y < COOL_H; y++) {
                c[y * W + x] = col[y];
            }
        }
    }
    /* stretch to 0..COOL_MAX around its own range, mostly mild */
    uint8_t lo = 255, hi = 0;
    for (int i = 0; i < W * COOL_H; i++) {
        if (c[i] < lo) lo = c[i];
        if (c[i] > hi) hi = c[i];
    }
    for (int i = 0; i < W * COOL_H; i++) {
        uint32_t v = (uint32_t)(c[i] - lo) * 255 / (hi > lo ? hi - lo : 1);
        c[i] = (uint8_t)(v * v * COOL_MAX / (255 * 255));
    }
}

static void step(fire_t *f)
{
    uint8_t *h = f->heat;
    const int W = FC_SW;
    fk_t *k = &f->k;
    /* the embers: two hidden rows under the screen, in patches that flicker */
    for (int x = 0; x < W; x += 4) {
        uint32_t r = rnd(f);
        uint8_t v = (r & 7) ? (uint8_t)(200 + (r >> 8) % 56) : (uint8_t)((r >> 8) % 100);
        for (int j = 0; j < 4 && x + j < W; j++) {
            h[FC_SH * W + x + j] = v;
            h[(FC_SH + 1) * W + x + j] = v;
        }
    }
    /* the digits are hot too: some of their cells catch */
    for (int y = k->ty0; y < k->ty1; y++) {
        const uint8_t *t = k->tmask + y * W;
        uint8_t *hr = h + y * W;
        for (int x = k->tx0; x < k->tx1; x++) {
            if (t[x] > 160 && (rnd(f) & 3) == 0) {
                uint8_t v = (uint8_t)(120 + (rnd(f) & 63));
                if (v > hr[x]) hr[x] = v;
            }
        }
    }
    /* the flames lean away from gravity: x of gravity points to the right
     * edge, so tilting the right edge down blows them to the left */
    fc_grav_update(&f->grav, 0.15f);
    float lean = f->grav.x * 1.5f;
    if (lean > 1) lean = 1;
    if (lean < -1) lean = -1;
    f->cool_y = (uint8_t)(f->cool_y + 1);
    for (int y = 0; y < FC_SH; y++) {
        /* dithered: a row takes from below-right or below-left now and then */
        f->lean_acc += lean;
        int o = 0;
        if (f->lean_acc >= 1) { o = 1; f->lean_acc -= 1; }
        else if (f->lean_acc <= -1) { o = -1; f->lean_acc += 1; }
        uint8_t *row = h + y * W;
        const uint8_t *b1 = h + (y + 1) * W;
        const uint8_t *b2 = h + (y + 2) * W;
        const uint8_t *cool = f->cool + (uint8_t)(y + f->cool_y) * W;
        for (int x = 0; x < W; x++) {
            int xs = x + o;
            if (xs < 1) xs = 1;
            if (xs > W - 2) xs = W - 2;
            uint32_t sum = (uint32_t)b1[xs - 1] + b1[xs] + b1[xs + 1] + b2[xs];
            int v = (int)(sum >> 2) - cool[x];
            row[x] = (uint8_t)(v < 0 ? 0 : v);
        }
    }
}

static void render(fire_t *f)
{
    fk_t *k = &f->k;
    fk_bench_begin(k);
    const uint8_t *h = f->heat;
    uint16_t *out = k->work;
    if (!k->aod) {
        for (int i = 0; i < FC_SW * FC_SH; i++) {
            out[i] = f->pal[h[i]];
        }
    } else {
        /* dimmed: only the embers along the bottom, dark */
        memset(out, 0, FC_SW * FC_SH * sizeof(uint16_t));
        for (int y = FC_SH - 18; y < FC_SH; y++) {
            uint32_t s = 40 * (uint32_t)(y - (FC_SH - 18)) / 18;
            for (int x = 0; x < FC_SW; x++) {
                int i = y * FC_SW + x;
                out[i] = fc_scale(f->pal[h[i]], s);
            }
        }
    }
    fk_show(k);
}

static void text(fire_t *f, bool force)
{
    struct tm now;
    aos_hal_time_now(&now);
    uint16_t c = fc_hex(FLAME[f->color].text);
    if (f->k.aod) {
        fk_text(&f->k, &now, force, fk_dim_time(c), fk_dim_date(), 255);
    } else {
        fk_text(&f->k, &now, force, c, c, 255);
    }
}

/* -------------------------------------------------------------------------- */

static void frame(void *ctx, uint32_t dt_ms)
{
    (void)dt_ms;
    fire_t *f = ctx;
    if (!f || f->k.aod) {
        return;
    }
    step(f);
    render(f);
}

static void *create(lv_obj_t *root)
{
    fire_t *f = lv_malloc_zeroed(sizeof(fire_t));
    if (!f) {
        return NULL;
    }
    /* PSRAM, as everything over 1 KB */
    f->heat = calloc(FC_SW * (FC_SH + 2), 1);
    f->cool = malloc(FC_SW * COOL_H);
    if (!f->heat || !f->cool || !fk_init(&f->k, root, "fuego")) {
        free(f->heat);
        free(f->cool);
        lv_free(f);
        return NULL;
    }
    int32_t color = 0;
    aos_hal_pref_get_i32(PREF_COLOR, &color);
    f->color = (color >= 0 && color < NFLAME) ? (int)color : 0;
    f->seed = (uint32_t)aos_hal_uptime_ms() * 2654435761u | 1u;
    build_pal(f);
    build_cool(f);
    fc_grav_update(&f->grav, 1.0f);
    text(f, true);
    /* a few steps, so it lights at once; it climbs in the first second */
    for (int i = 0; i < 6; i++) {
        step(f);
    }
    render(f);
    return f;
}

static void refresh(void *ctx, const struct tm *now)
{
    (void)now;
    fire_t *f = ctx;
    if (f) {
        text(f, false);
    }
}

static void set_aod(void *ctx, bool aod)
{
    fire_t *f = ctx;
    if (!f || f->k.aod == aod) {
        return;
    }
    f->k.aod = aod;
    text(f, true);
    render(f);
}

static bool touch(void *ctx, aos_face_touch_t what, int x, int y)
{
    (void)x;
    (void)y;
    fire_t *f = ctx;
    if (!f || what != AOS_FACE_TOUCH_TAP) {
        return false;                    /* the long press opens the picker */
    }
    f->color = (f->color + 1) % NFLAME;
    aos_hal_pref_set_i32(PREF_COLOR, f->color);
    build_pal(f);
    text(f, true);
    render(f);
    aos_ui_toast(_(FLAME[f->color].name), 1200);
    return true;
}

static void destroy(void *ctx)
{
    fire_t *f = ctx;
    if (!f) {
        return;
    }
    fk_deinit(&f->k);
    free(f->heat);
    free(f->cool);
    lv_free(f);
}

static bool fuego_get(aos_watchface_t *face)
{
    face->id       = "face.fuego";
    face->name     = N_("Fuego");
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

AOS_FACE_ENTRY(fuego_get);
