/*
 * AmoledOS - Rain: the time amid falling code.
 *
 * Columns of characters fall at their own speed, two drops to a column, with
 * a pale head. Where they cross the digits the characters light up, and the
 * digits themselves are half see-through, so the time is made of the same
 * characters as the rain around it. A tap changes the colour: green, amber,
 * cyan.
 *
 * The scene is half resolution and the time a mask over it (face_clock.h);
 * each step is drawn whole and only the rows that changed go to the panel.
 * Those are three quarters of them at any pace: the panel takes whole rows
 * and a drop's trail is a column, so a drop that moves one cell changes every
 * row its trail covers (README.md, measured in the simulator). What keeps the
 * cost down is the pace: 15 steps a second, which is how a rain of whole
 * characters moves anyway. Dimmed: the time in grey and the heads of the
 * drops, still and faint.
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

#define PREF_COLOR  "lluvia_color"
#define STEP_MS     66              /* 15 steps a second */

#define CW          7               /* a cell, in half-resolution pixels */
#define CH          9
#define COLS        (FC_SW / CW)    /* 26 */
#define ROWS        (FC_SH / CH)    /* 24 */
#define CX0         ((FC_SW - COLS * CW) / 2)
#define CY0         ((FC_SH - ROWS * CH) / 2)
#define DROPS       (COLS * 2)      /* two drops a column, at their own speed */
#define NGLYPH      32
#define HEAD_LVL    256             /* the head of a drop, above any trail */

/* the colours a tap goes through: the rain at full brightness */
static const struct {
    const char *name;
    uint32_t    rgb;
} COLOR[] = {
    { N_("Verde"), 0x10FF30 },
    { N_("Ámbar"), 0xFFA810 },
    { N_("Cian"),  0x10D8FF },
};
#define NCOLOR ((int)(sizeof(COLOR) / sizeof(COLOR[0])))

/* 5x7, a row a byte, the high bit on the left: the ten digits and a score of
 * shapes after the katakana of the films. Half of them are drawn mirrored. */
static const uint8_t GLYPH[NGLYPH][7] = {
    {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}, {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E},
    {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}, {0x1F,0x02,0x04,0x02,0x01,0x11,0x0E},
    {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}, {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E},
    {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}, {0x1F,0x01,0x02,0x04,0x08,0x08,0x08},
    {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}, {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C},
    {0x1F,0x01,0x06,0x04,0x04,0x08,0x10}, {0x01,0x02,0x04,0x0C,0x14,0x04,0x04},
    {0x04,0x1F,0x11,0x01,0x02,0x04,0x08}, {0x00,0x1F,0x04,0x04,0x04,0x04,0x1F},
    {0x02,0x1F,0x06,0x0A,0x12,0x02,0x06}, {0x08,0x1F,0x09,0x09,0x09,0x11,0x16},
    {0x08,0x1F,0x04,0x1F,0x04,0x02,0x02}, {0x0F,0x09,0x11,0x01,0x02,0x04,0x18},
    {0x00,0x1F,0x01,0x01,0x01,0x1F,0x00}, {0x0A,0x1F,0x0A,0x0A,0x02,0x04,0x08},
    {0x18,0x01,0x19,0x01,0x02,0x04,0x18}, {0x15,0x15,0x11,0x01,0x02,0x04,0x18},
    {0x0E,0x00,0x1F,0x04,0x04,0x08,0x10}, {0x04,0x1F,0x04,0x04,0x04,0x08,0x10},
    {0x00,0x0A,0x0A,0x11,0x11,0x11,0x00}, {0x10,0x10,0x13,0x1C,0x10,0x10,0x0F},
    {0x04,0x1F,0x04,0x15,0x15,0x04,0x0C}, {0x1E,0x01,0x1C,0x02,0x18,0x01,0x1E},
    {0x0E,0x00,0x1F,0x01,0x02,0x04,0x18}, {0x11,0x11,0x11,0x11,0x01,0x02,0x0C},
    {0x1F,0x01,0x01,0x1F,0x01,0x01,0x1F}, {0x04,0x04,0x1F,0x04,0x0A,0x11,0x11},
};

typedef struct {
    float   pos;        /* the head, in rows; negative while it waits above */
    float   speed;      /* rows a second */
    uint8_t len;        /* the trail */
} drop_t;

typedef struct {
    fk_t       k;
    int        color;
    uint32_t   seed;
    drop_t     drop[DROPS];
    uint8_t    glyph[ROWS * COLS];  /* low 5 bits the glyph, bit 5 mirrored */
    uint16_t   lvl[ROWS * COLS];    /* the cell's brightness this step */
    uint16_t   lut[HEAD_LVL + 1];   /* brightness to colour */
} rain_t;

static inline uint32_t rnd(rain_t *f)
{
    return fc_rand(&f->seed);
}

static uint16_t tint(const rain_t *f, uint32_t white)
{
    return fc_mix(fc_hex(COLOR[f->color].rgb), fc_hex(0xFFFFFF), white);
}

/* black to the colour, whitening near the top, and the pale of the head */
static void build_lut(rain_t *f)
{
    uint32_t c = COLOR[f->color].rgb;
    int R = (c >> 16) & 255, G = (c >> 8) & 255, B = c & 255;
    for (int b = 0; b < HEAD_LVL; b++) {
        int w = b > 200 ? (b - 200) * 2 : 0;          /* 0..110 toward white */
        int r = R * b / 255, g = G * b / 255, bl = B * b / 255;
        r += (255 - r) * w / 255;
        g += (255 - g) * w / 255;
        bl += (255 - bl) * w / 255;
        f->lut[b] = fc_rgb((uint8_t)r, (uint8_t)g, (uint8_t)bl);
    }
    f->lut[HEAD_LVL] = tint(f, 215);
}

static void drop_new(rain_t *f, drop_t *d, bool anywhere)
{
    d->speed = 5.0f + fc_randf(&f->seed) * 13.0f;
    d->len = (uint8_t)(6 + rnd(f) % 15);
    d->pos = anywhere ? fc_randf(&f->seed) * (ROWS + d->len) - 4
                      : -(float)(rnd(f) % 18);
}

/* One step: the drops fall, a few characters change. */
static void step(rain_t *f, float dt)
{
    memset(f->lvl, 0, sizeof(f->lvl));
    for (int i = 0; i < DROPS; i++) {
        drop_t *d = &f->drop[i];
        int c = i % COLS;
        int before = (int)floorf(d->pos);
        d->pos += d->speed * dt;
        int head = (int)floorf(d->pos);
        if (head != before && head >= 0 && head < ROWS) {
            f->glyph[head * COLS + c] = (uint8_t)(rnd(f) & 63);  /* a new one each cell */
        }
        if (head - d->len >= ROWS) {
            drop_new(f, d, false);
            continue;
        }
        for (int k = 0; k < d->len; k++) {
            int r = head - k;
            if (r < 0) break;
            if (r >= ROWS) continue;
            uint16_t v = k == 0 ? HEAD_LVL : (uint16_t)(235 - 215 * k / d->len);
            uint16_t *p = &f->lvl[r * COLS + c];
            if (v > *p) *p = v;
        }
    }
    for (int n = 0; n < 14; n++) {
        f->glyph[rnd(f) % (ROWS * COLS)] = (uint8_t)(rnd(f) & 63);
    }
}

/* The rain into k.work: lit, or dimmed to the drops' heads. */
static void render(rain_t *f)
{
    fk_t *k = &f->k;
    fk_bench_begin(k);
    uint16_t *out = k->work;
    bool dim = k->aod;
    memset(out, 0, FC_SW * FC_SH * sizeof(uint16_t));
    bool digits = !dim && k->tx1 > k->tx0;
    for (int r = 0; r < ROWS; r++) {
        int py = CY0 + r * CH + 1;
        for (int c = 0; c < COLS; c++) {
            int px = CX0 + c * CW + 1;
            uint32_t lv = f->lvl[r * COLS + c];
            /* cells under the digits are drawn even when dark */
            bool under = digits && px + 5 > k->tx0 && px < k->tx1 && py + 7 > k->ty0 && py < k->ty1;
            if (!lv && !under) {
                continue;
            }
            if (dim) {
                if (lv < 160) continue;          /* only the heads' ends */
                if (lv == HEAD_LVL) lv = 235;
                lv = lv * 40 / 255;
            }
            uint8_t gi = f->glyph[r * COLS + c];
            const uint8_t *g = GLYPH[gi & 31];
            bool mirror = gi & 32;
            uint16_t col = f->lut[lv];
            for (int y = 0; y < 7; y++) {
                uint8_t bits = g[y];
                uint16_t *o = out + (py + y) * FC_SW + px;
                const uint8_t *t = k->tmask + (py + y) * FC_SW + px;
                for (int x = 0; x < 5; x++) {
                    int bit = mirror ? x : 4 - x;
                    if (!(bits >> bit & 1)) {
                        continue;
                    }
                    if (under && t[x]) {
                        /* in a digit: at least a steady glow, brighter where
                         * a drop goes through it */
                        uint32_t b;
                        if (lv == HEAD_LVL) {
                            b = HEAD_LVL;
                        } else {
                            uint32_t lit = 150 + lv * 105 / 255;
                            b = lv + (((lit > lv ? lit - lv : 0)) * t[x] >> 8);
                        }
                        o[x] = f->lut[LV_MIN(b, HEAD_LVL)];
                    } else if (lv) {
                        o[x] = col;
                    }
                }
            }
        }
    }
    fk_show(k);
}

static void text(rain_t *f, bool force)
{
    struct tm now;
    aos_hal_time_now(&now);
    if (f->k.aod) {
        fk_text(&f->k, &now, force, fk_dim_time(tint(f, 0)), fk_dim_date(), 255);
    } else {
        fk_text(&f->k, &now, force, tint(f, 180), tint(f, 200), 190);
    }
}

/* -------------------------------------------------------------------------- */

static void frame(void *ctx, uint32_t dt_ms)
{
    rain_t *f = ctx;
    if (!f || f->k.aod) {
        return;
    }
    step(f, LV_MIN(dt_ms, 2 * STEP_MS) / 1000.0f);
    render(f);
}

static void *create(lv_obj_t *root)
{
    rain_t *f = lv_malloc_zeroed(sizeof(rain_t));
    if (!f) {
        return NULL;
    }
    if (!fk_init(&f->k, root, "lluvia")) {
        lv_free(f);
        return NULL;
    }
    int32_t color = 0;
    aos_hal_pref_get_i32(PREF_COLOR, &color);
    f->color = (color >= 0 && color < NCOLOR) ? (int)color : 0;
    f->seed = (uint32_t)aos_hal_uptime_ms() * 2654435761u | 1u;
    for (int i = 0; i < ROWS * COLS; i++) {
        f->glyph[i] = (uint8_t)(rnd(f) & 63);
    }
    for (int i = 0; i < DROPS; i++) {
        drop_new(f, &f->drop[i], true);
    }
    build_lut(f);
    text(f, true);
    step(f, STEP_MS / 1000.0f);
    render(f);
    return f;
}

static void refresh(void *ctx, const struct tm *now)
{
    (void)now;
    rain_t *f = ctx;
    if (f) {
        text(f, false);
    }
}

static void set_aod(void *ctx, bool aod)
{
    rain_t *f = ctx;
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
    rain_t *f = ctx;
    if (!f || what != AOS_FACE_TOUCH_TAP) {
        return false;                    /* the long press opens the picker */
    }
    f->color = (f->color + 1) % NCOLOR;
    aos_hal_pref_set_i32(PREF_COLOR, f->color);
    build_lut(f);
    text(f, true);
    render(f);
    aos_ui_toast(_(COLOR[f->color].name), 1200);
    return true;
}

static void destroy(void *ctx)
{
    rain_t *f = ctx;
    if (!f) {
        return;
    }
    fk_deinit(&f->k);
    lv_free(f);
}

static bool lluvia_get(aos_watchface_t *face)
{
    face->id       = "face.lluvia";
    face->name     = N_("Lluvia");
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

AOS_FACE_ENTRY(lluvia_get);
