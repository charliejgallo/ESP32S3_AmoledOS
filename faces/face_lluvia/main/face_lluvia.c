/*
 * AmoledOS - Rain: the time over one of three old screens, chosen with a tap.
 *
 *   - Code rain: columns of characters that fall, green with a pale head;
 *     where they cross the digits they light up, so the time is made of the
 *     same characters as the rain around it.
 *   - Fire, the demoscene's: heat rises from the bottom and from the digits
 *     themselves, so the flames climb the screen and lick the time. Tilting
 *     the watch leans them.
 *   - Plasma: sines that ripple in colour. Tilting the watch moves the centre
 *     of the rings and turns the colours.
 *
 * The scene is half resolution (face_common.h) and the text a mask over it.
 * Each frame is drawn whole into a buffer of its own and only the rows that
 * changed go to the panel (fd_show): the panel takes whole rows, so what
 * costs is how many rows change, not how many columns (README.md has what
 * that meant for the rain, measured in the simulator). The plasma changes
 * every pixel, so it is drawn straight into the scene and presented whole.
 *
 * The three keep their own pace: the fire 25 steps a second, the plasma 20,
 * the rain 15, which is what a rain of whole
 * characters looks like anyway. Dimmed: the time in grey and a still, faint
 * trace of the background.
 */
#include "aos_watchface.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_hal.h"
#include "aos_ui.h"
#include "../../common/face_common.h"
#include "../../common/face_draw.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#ifdef AOS_SIM_BUILTIN
#include <time.h>
#endif

#define PREF_MODE   "lluvia_modo"

enum { M_RAIN, M_FIRE, M_PLASMA, M_COUNT };

static const char *const MODE_NAME[M_COUNT] = {
    N_("Lluvia de código"), N_("Fuego"), N_("Plasma"),
};

/* how often each background moves, ms */
static const uint16_t MODE_MS[M_COUNT] = { 66, 40, 50 };

/* ---- the rain ------------------------------------------------------------ */

#define CW          7               /* a cell, in half-resolution pixels */
#define CH          9
#define COLS        (FC_SW / CW)    /* 26 */
#define ROWS        (FC_SH / CH)    /* 24 */
#define CX0         ((FC_SW - COLS * CW) / 2)
#define CY0         ((FC_SH - ROWS * CH) / 2)
#define DROPS       (COLS * 2)      /* two drops a column, at their own speed */
#define NGLYPH      32
#define HEAD_LVL    256             /* the head of a drop, above any trail */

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

#define COOL_H      256             /* rows of the cooling map, wrapping */
#define COOL_MAX    8               /* its coldest cell, heat a row */

/* ---- the plasma ---------------------------------------------------------- */

#define RAD_W       (FC_SW * 2)     /* a table of distances twice the screen, */
#define RAD_H       (FC_SH * 2)     /* so its centre can go anywhere on it   */

typedef struct {
    fc_t       fc;
    lv_obj_t  *root;
    bool       aod;
    int        mode;
    uint32_t   seed;
    float      acc;             /* ms owed to the background */
    fc_grav_t  grav;

    uint16_t  *work;            /* the next frame (rain and fire) */
    uint8_t   *tmask;           /* the digits at half resolution, 0..255 */
    int16_t    tx0, ty0, tx1, ty1;  /* where tmask has something */

    /* rain */
    drop_t     drop[DROPS];
    uint8_t    glyph[ROWS * COLS];  /* low 5 bits the glyph, bit 5 mirrored */
    uint16_t   lvl[ROWS * COLS];    /* the cell's brightness this step */
    uint16_t   green[HEAD_LVL + 1];

    /* fire */
    uint8_t   *heat;            /* FC_SW x (FC_SH + 2): two rows of embers below */
    uint8_t   *cool;            /* FC_SW x COOL_H, the cooling map */
    uint8_t    cool_y;
    uint16_t   fpal[256];
    float      lean_acc;

    /* plasma */
    uint8_t   *rad;             /* RAD_W x RAD_H */
    uint8_t    sinT[256];
    uint16_t   ppal[256];
    uint8_t    colT[FC_SW], rowT[FC_SH], diagT[FC_SW + FC_SH];
    float      pt;              /* the plasma's clock, s */
    bool       fire_ready, plasma_ready;   /* their tables, made when first used */

    char       last_hhmm[8];
    char       last_date[24];

#ifdef AOS_SIM_BUILTIN
    /* LLUVIA_BENCH=1: what each background costs, printed every two seconds */
    bool       bench;
    uint32_t   b_frames, b_rows, b_us, b_t0;
#endif
} lluvia_t;

static inline uint32_t rnd(lluvia_t *f)
{
    return fc_rand(&f->seed);
}

/* -------------------------------------------------------------------------- */
/* The digits, at the scene's resolution: what the rain lights and the fire
 * burns. Taken from the glyph half of the time's mask (face_common.h keeps
 * the glyph in 128..255 and the halo under it). */

static void build_tmask(lluvia_t *f)
{
    memset(f->tmask, 0, FC_SW * FC_SH);
    const fc_mask_t *m = &f->fc.mask[0];
    f->tx0 = f->ty0 = 0;
    f->tx1 = f->ty1 = 0;
    if (!m->a) {
        return;
    }
    int x0 = LV_MAX(0, m->x / 2), y0 = LV_MAX(0, m->y / 2);
    int x1 = LV_MIN(FC_SW, (m->x + m->w) / 2), y1 = LV_MIN(FC_SH, (m->y + m->h) / 2);
    for (int sy = y0; sy < y1; sy++) {
        for (int sx = x0; sx < x1; sx++) {
            uint32_t acc = 0;
            for (int j = 0; j < 2; j++) {
                int my = 2 * sy + j - m->y;
                if (my < 0 || my >= m->h) continue;
                for (int i = 0; i < 2; i++) {
                    int mx = 2 * sx + i - m->x;
                    if (mx < 0 || mx >= m->w) continue;
                    uint8_t v = m->a[my * m->w + mx];
                    if (v >= 128) acc += (uint32_t)(v - 128) * 2;
                }
            }
            f->tmask[sy * FC_SW + sx] = (uint8_t)LV_MIN(255, acc / 4);
        }
    }
    f->tx0 = (int16_t)x0; f->ty0 = (int16_t)y0;
    f->tx1 = (int16_t)x1; f->ty1 = (int16_t)y1;
}

/* -------------------------------------------------------------------------- */
/* Rain */

static void drop_new(lluvia_t *f, drop_t *d, bool anywhere)
{
    d->speed = 5.0f + fc_randf(&f->seed) * 13.0f;
    d->len = (uint8_t)(6 + rnd(f) % 15);
    d->pos = anywhere ? fc_randf(&f->seed) * (ROWS + d->len) - 4
                      : -(float)(rnd(f) % 18);
}

static void rain_init(lluvia_t *f)
{
    for (int i = 0; i < ROWS * COLS; i++) {
        f->glyph[i] = (uint8_t)(rnd(f) & 63);
    }
    for (int i = 0; i < DROPS; i++) {
        drop_new(f, &f->drop[i], true);
    }
    /* black to green to the pale of the head */
    for (int b = 0; b <= HEAD_LVL; b++) {
        if (b == HEAD_LVL) {
            f->green[b] = fc_hex(0xE4FFEA);
            continue;
        }
        int g = b;
        int r = b > 200 ? (b - 200) * 3 : 0;
        int bl = b > 160 ? (b - 160) : b / 10;
        f->green[b] = fc_rgb((uint8_t)LV_MIN(255, r), (uint8_t)g, (uint8_t)LV_MIN(255, bl + 8 * (b > 0)));
    }
}

/* One step of the rain: the drops fall, a few characters change. */
static void rain_step(lluvia_t *f, float dt)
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

/* The rain into 'out'. 'dim' (0..255) scales it: 255 lit, low for dimmed. */
static void rain_render(lluvia_t *f, uint16_t *out, uint32_t dim)
{
    memset(out, 0, FC_SW * FC_SH * sizeof(uint16_t));
    bool digits = dim == 255 && f->tx1 > f->tx0;
    for (int r = 0; r < ROWS; r++) {
        int py = CY0 + r * CH + 1;
        for (int c = 0; c < COLS; c++) {
            int px = CX0 + c * CW + 1;
            uint32_t lv = f->lvl[r * COLS + c];
            /* cells under the digits are drawn even when dark */
            bool under = digits && px + 5 > f->tx0 && px < f->tx1 && py + 7 > f->ty0 && py < f->ty1;
            if (!lv && !under) {
                continue;
            }
            if (dim != 255) {
                if (lv < 160) continue;          /* dimmed: only the heads' ends */
                if (lv == HEAD_LVL) lv = 235;
                lv = lv * dim / 255;
            }
            uint8_t gi = f->glyph[r * COLS + c];
            const uint8_t *g = GLYPH[gi & 31];
            bool mirror = gi & 32;
            uint16_t col = f->green[lv];
            for (int y = 0; y < 7; y++) {
                uint8_t bits = g[y];
                uint16_t *o = out + (py + y) * FC_SW + px;
                const uint8_t *t = f->tmask + (py + y) * FC_SW + px;
                for (int x = 0; x < 5; x++) {
                    int bit = mirror ? x : 4 - x;
                    if (!(bits >> bit & 1)) {
                        continue;
                    }
                    if (under && t[x]) {
                        /* in a digit: at least a steady green, brighter where
                         * a drop goes through it */
                        uint32_t lit = lv == HEAD_LVL ? HEAD_LVL : 150 + lv * 105 / 255;
                        uint32_t b = lv + ((lit - (lv > lit ? lit : lv)) * t[x] >> 8);
                        if (lv == HEAD_LVL) b = HEAD_LVL;
                        o[x] = f->green[LV_MIN(b, HEAD_LVL)];
                    } else if (lv) {
                        o[x] = col;
                    }
                }
            }
        }
    }
}

/* -------------------------------------------------------------------------- */
/* Fire */

static void fire_init(lluvia_t *f)
{
    memset(f->heat, 0, FC_SW * (FC_SH + 2));
    /* black, dark red, red, orange, yellow, white */
    static const struct { uint8_t at; uint32_t c; } stop[] = {
        { 0, 0x000000 }, { 40, 0x000000 }, { 80, 0x5A0800 }, { 125, 0xC01800 },
        { 170, 0xF06000 }, { 215, 0xFFC020 }, { 255, 0xFFF8D0 },
    };
    for (int i = 0; i < 256; i++) {
        int s = 0;
        while (stop[s + 1].at < i) s++;
        float t = (float)(i - stop[s].at) / (float)(stop[s + 1].at - stop[s].at);
        uint32_t a = stop[s].c, b = stop[s + 1].c;
        uint8_t r = (uint8_t)(((a >> 16) & 255) * (1 - t) + ((b >> 16) & 255) * t);
        uint8_t g = (uint8_t)(((a >> 8) & 255) * (1 - t) + ((b >> 8) & 255) * t);
        uint8_t bl = (uint8_t)((a & 255) * (1 - t) + (b & 255) * t);
        f->fpal[i] = fc_rgb(r, g, bl);
    }
}

/* One step of the classic fire: every cell is the mean of the cells under
 * it, a little cooler. How much cooler comes from a map of smooth noise that
 * scrolls up with the flames: where the map is cold the heat dies early,
 * where it is mild it climbs, and that is what makes tongues instead of a
 * blur (a random cooling per cell made a glowing smear; the PSX Doom's
 * scatter, speckle and a wind it cannot help). */
static void fire_step(lluvia_t *f)
{
    uint8_t *h = f->heat;
    const int W = FC_SW;
    /* the embers: two hidden rows under the screen, in patches that flicker */
    for (int x = 0; x < W; x += 4) {
        uint32_t r = rnd(f);
        uint8_t v = (r & 7) ? (uint8_t)(200 + (r >> 8) % 56) : (uint8_t)((r >> 8) % 100);
        for (int k = 0; k < 4 && x + k < W; k++) {
            h[FC_SH * W + x + k] = v;
            h[(FC_SH + 1) * W + x + k] = v;
        }
    }
    /* the digits are hot too: some of their cells catch, so small flames lick
     * up off them */
    for (int y = f->ty0; y < f->ty1; y++) {
        const uint8_t *t = f->tmask + y * W;
        uint8_t *hr = h + y * W;
        for (int x = f->tx0; x < f->tx1; x++) {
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

/* the cooling map: value noise, blurred, wrapping vertically */
static void fire_cool_init(lluvia_t *f)
{
    uint8_t *c = f->cool;
    const int W = FC_SW;
    for (int i = 0; i < W * COOL_H; i++) {
        c[i] = (uint8_t)(rnd(f) & 255);
    }
    uint8_t *tmp = f->tmask;            /* scratch: build_tmask() makes it again */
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
    /* stretch to 0..COOL_MAX around its own range */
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

static void fire_render(lluvia_t *f, uint16_t *out, uint32_t dim)
{
    const uint8_t *h = f->heat;
    if (dim == 255) {
        for (int i = 0; i < FC_SW * FC_SH; i++) {
            out[i] = f->fpal[h[i]];
        }
        return;
    }
    /* dimmed: only the embers along the bottom, dark */
    memset(out, 0, FC_SW * FC_SH * sizeof(uint16_t));
    for (int y = FC_SH - 18; y < FC_SH; y++) {
        uint32_t k = dim * (uint32_t)(y - (FC_SH - 18)) / 18;
        for (int x = 0; x < FC_SW; x++) {
            int i = y * FC_SW + x;
            out[i] = fc_scale(f->fpal[h[i]], k);
        }
    }
}

/* -------------------------------------------------------------------------- */
/* Plasma */

static void plasma_init(lluvia_t *f)
{
    for (int i = 0; i < 256; i++) {
        f->sinT[i] = (uint8_t)(128 + 127 * sinf(i * 2 * FC_PI / 256));
    }
    for (int y = 0; y < RAD_H; y++) {
        for (int x = 0; x < RAD_W; x++) {
            float dx = x - RAD_W / 2.0f, dy = y - RAD_H / 2.0f;
            f->rad[y * RAD_W + x] = (uint8_t)((int)(sqrtf(dx * dx + dy * dy) * 4.0f) & 255);
        }
    }
}

/* The palette goes round: indigo, violet, magenta, orange, gold, teal, blue
 * and back to indigo, so turning it never shows a seam. */
static void plasma_pal(lluvia_t *f)
{
    static const uint32_t stop[7] = {
        0x1A0638, 0x6A0F8E, 0xD02A7A, 0xFF7A3A, 0xFFD060, 0x30C0B0, 0x1060A0,
    };
    for (int i = 0; i < 256; i++) {
        float p = i * 7 / 256.0f;
        int s = (int)p;
        float t = p - s;
        t = t * t * (3 - 2 * t);
        uint32_t a = stop[s], b = stop[(s + 1) % 7];
        uint8_t r = (uint8_t)(((a >> 16) & 255) * (1 - t) + ((b >> 16) & 255) * t);
        uint8_t g = (uint8_t)(((a >> 8) & 255) * (1 - t) + ((b >> 8) & 255) * t);
        uint8_t bl = (uint8_t)((a & 255) * (1 - t) + (b & 255) * t);
        f->ppal[i] = fc_rgb(r, g, bl);
    }
}

static void plasma_render(lluvia_t *f, uint16_t *out, uint32_t dim)
{
    float tx = f->grav.x, ty = f->grav.y - 0.6f;
    uint8_t *colT = f->colT, *rowT = f->rowT, *diagT = f->diagT;
    uint32_t p1 = (uint32_t)(f->pt * 37), p2 = (uint32_t)(f->pt * 29);
    uint32_t p3 = (uint32_t)(f->pt * 23), p4 = (uint32_t)(f->pt * 61);
    for (int x = 0; x < FC_SW; x++) colT[x] = f->sinT[(x * 4 + p1) & 255];
    for (int y = 0; y < FC_SH; y++) rowT[y] = f->sinT[(y * 3 + (256 - (p2 & 255))) & 255];
    for (int d = 0; d < FC_SW + FC_SH; d++) diagT[d] = f->sinT[(d * 3 + p3) & 255];
    /* the rings' centre: the middle of the screen, pushed by the tilt and
     * wandering slowly by itself */
    int ox = (int)(FC_SW / 2 - tx * 110 + 30 * sinf(f->pt * 0.40f));
    int oy = (int)(FC_SH / 2 - ty * 110 + 30 * cosf(f->pt * 0.31f));
    if (ox < 0) ox = 0;
    if (ox > RAD_W - FC_SW) ox = RAD_W - FC_SW;
    if (oy < 0) oy = 0;
    if (oy > RAD_H - FC_SH) oy = RAD_H - FC_SH;
    /* the colours turn by themselves, and the tilt turns them further: a
     * quarter of the palette for every half g sideways or forwards */
    uint32_t turn = (uint32_t)(int)(f->pt * 24 + tx * 128 + ty * 96) & 255;
    int y0 = 0, y1 = FC_SH;
    if (dim != 255) {
        memset(out, 0, FC_SW * FC_SH * sizeof(uint16_t));
        y0 = 178;                        /* dimmed: a band low on the screen */
        y1 = 200;
    }
    for (int y = y0; y < y1; y++) {
        const uint8_t *rr = f->rad + (y + oy) * RAD_W + ox;
        const uint8_t *dg = diagT + y;
        uint32_t ry = rowT[y];
        uint16_t *o = out + y * FC_SW;
        uint32_t k = dim;
        if (dim != 255) {
            int e = LV_MIN(y - y0, y1 - 1 - y);    /* soft at its edges */
            k = dim * (uint32_t)LV_MIN(e, 8) / 8;
        }
        for (int x = 0; x < FC_SW; x++) {
            uint32_t v = colT[x] + ry + dg[x] + f->sinT[(rr[x] + p4) & 255];
            uint16_t c = f->ppal[((v >> 1) + turn) & 255];
            o[x] = k == 255 ? c : fc_scale(c, k);
        }
    }
}

/* -------------------------------------------------------------------------- */

#ifdef AOS_SIM_BUILTIN
static uint32_t bench_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000000u + ts.tv_nsec / 1000);
}

static int rows_changed(const fc_t *fc, const uint16_t *work)
{
    int n = 0;
    for (int y = 0; y < FC_SH; y++) {
        n += memcmp(fc->small + y * FC_SW, work + y * FC_SW, FC_SW * 2) != 0;
    }
    return n;
}
#endif

/* Draws the background in its state now and shows what changed. */
static void render(lluvia_t *f)
{
    uint32_t dim = f->aod ? 40 : 255;
#ifdef AOS_SIM_BUILTIN
    uint32_t t0 = f->bench ? bench_us() : 0;
    int rows = 0;
#endif
    if (f->mode == M_PLASMA) {
        plasma_render(f, f->fc.small, dim);
        fc_present_all(&f->fc);
#ifdef AOS_SIM_BUILTIN
        rows = FC_SH;
#endif
    } else {
        if (f->mode == M_RAIN) {
            rain_render(f, f->work, dim);
        } else {
            fire_render(f, f->work, dim);
        }
#ifdef AOS_SIM_BUILTIN
        if (f->bench) rows = rows_changed(&f->fc, f->work);
#endif
        fd_show(&f->fc, f->work);
    }
#ifdef AOS_SIM_BUILTIN
    if (f->bench && !f->aod) {
        f->b_us += bench_us() - t0;
        f->b_rows += (uint32_t)rows;
        f->b_frames++;
        uint32_t now = (uint32_t)aos_hal_uptime_ms();
        if (now - f->b_t0 >= 2000) {
            printf("[lluvia] mode %d: %.1f frames/s, %u rows of %d a frame (%.0f %%), %u us a frame\n",
                   f->mode, f->b_frames * 1000.0 / (now - f->b_t0),
                   f->b_frames ? f->b_rows / f->b_frames : 0, FC_SH,
                   f->b_frames ? 100.0 * f->b_rows / f->b_frames / FC_SH : 0.0,
                   f->b_frames ? f->b_us / f->b_frames : 0);
            f->b_frames = f->b_rows = f->b_us = 0;
            f->b_t0 = now;
        }
    }
#endif
}

static void step(lluvia_t *f, float dt)
{
    switch (f->mode) {
    case M_RAIN:   rain_step(f, dt); break;
    case M_FIRE:   fire_step(f); break;
    default:
        fc_grav_update(&f->grav, 0.12f);
        f->pt += dt;
        break;
    }
}

static void frame(void *ctx, uint32_t dt_ms)
{
    lluvia_t *f = ctx;
    if (!f || f->aod) {
        return;
    }
    uint32_t period = MODE_MS[f->mode];
#ifdef AOS_SIM_BUILTIN
    /* LLUVIA_PASO=33: the rain at another pace, to compare what it costs */
    static int paso = -1;
    if (paso < 0) {
        const char *e = getenv("LLUVIA_PASO");
        paso = e ? atoi(e) : 0;
    }
    if (f->mode == M_RAIN && paso > 0) period = (uint32_t)paso;
#endif
    f->acc += (float)dt_ms;
    if (f->acc < (float)period) {
        return;
    }
    f->acc -= (float)period;
    if (f->acc > period) {
        f->acc = 0;                  /* late: do not try to catch up */
    }
    step(f, period / 1000.0f);
    render(f);
}

/* -------------------------------------------------------------------------- */

static uint16_t text_color(const lluvia_t *f)
{
    if (f->aod) {
        return f->mode == M_RAIN ? fc_hex(0x7FA088) : fc_hex(0x9A9A9A);
    }
    switch (f->mode) {
    case M_RAIN: return fc_hex(0xC8FFD2);
    case M_FIRE: return fc_hex(0xFFF2D8);
    default:     return fc_hex(0xFFFFFF);
    }
}

/* In the rain the digits are half see-through, so the characters lit inside
 * them show: the glyph half of the mask is scaled down, the halo kept. */
static void soften_mask(fc_mask_t *m, uint32_t k)
{
    if (!m->a) return;
    for (int i = 0; i < m->w * m->h; i++) {
        uint8_t v = m->a[i];
        if (v >= 128) m->a[i] = (uint8_t)(128 + ((v - 128) * k >> 8));
    }
}

static void text_update(lluvia_t *f, const struct tm *now, bool force)
{
    char hhmm[8], date[24];
    snprintf(hhmm, sizeof(hhmm), "%02d:%02d", now->tm_hour, now->tm_min);
    snprintf(date, sizeof(date), "%s %d", aos_day_name(now->tm_wday), now->tm_mday);
    if (force || strcmp(hhmm, f->last_hhmm) != 0) {
        fc_mask_t old = f->fc.mask[0];
        f->fc.mask[0].a = NULL;
        snprintf(f->last_hhmm, sizeof(f->last_hhmm), "%s", hhmm);
        fc_mask_text(&f->fc.mask[0], f->root, hhmm, aos_font_huge, 1.9f,
                     FC_W / 2, FC_H / 2 - 16, text_color(f), true);
        build_tmask(f);
        if (f->mode == M_RAIN && !f->aod) {
            soften_mask(&f->fc.mask[0], 190);
        }
        fc_present_mask(&f->fc, &old);
        free(old.a);
        fc_present_mask(&f->fc, &f->fc.mask[0]);
    }
    if (force || strcmp(date, f->last_date) != 0) {
        fc_mask_t old = f->fc.mask[1];
        f->fc.mask[1].a = NULL;
        snprintf(f->last_date, sizeof(f->last_date), "%s", date);
        uint16_t c = f->aod ? fc_hex(0x6A6A6A) : text_color(f);
        fc_mask_text(&f->fc.mask[1], f->root, date, aos_font_body, 1.0f,
                     FC_W / 2, FC_H / 2 + 40, c, true);
        fc_present_mask(&f->fc, &old);
        free(old.a);
        fc_present_mask(&f->fc, &f->fc.mask[1]);
    }
}

/* The fire's cooling map and the plasma's tables are made the first time
 * their background is shown, not in create(): mounting the face must stay
 * quick (every app that closes mounts it again), and most of the time only
 * one of the three is ever looked at. */
static void ensure_tables(lluvia_t *f)
{
#ifdef AOS_SIM_BUILTIN
    uint32_t t0 = bench_us();
    bool had = f->fire_ready && f->plasma_ready;
#endif
    if (f->mode == M_FIRE && !f->fire_ready) {
        fire_cool_init(f);
        f->fire_ready = true;
        build_tmask(f);                  /* the map borrowed it as scratch */
    }
    if (f->mode == M_PLASMA && !f->plasma_ready) {
        plasma_init(f);
        plasma_pal(f);
        f->plasma_ready = true;
    }
#ifdef AOS_SIM_BUILTIN
    if (f->bench && !had) {
        printf("[lluvia] tables for mode %d: %u us\n", f->mode, bench_us() - t0);
    }
#endif
}

/* a step before the first frame, so the background does not start empty;
 * the fire lights from its embers, which takes it a second */
static void warm_up(lluvia_t *f)
{
    int n = f->mode == M_FIRE ? 6 : 1;
    for (int i = 0; i < n; i++) {
        step(f, MODE_MS[f->mode] / 1000.0f);
    }
}

static void *create(lv_obj_t *root)
{
    lluvia_t *f = lv_malloc_zeroed(sizeof(lluvia_t));
    if (!f) {
        return NULL;
    }
    /* all of it PSRAM: calloc and malloc of more than 1 KB come from there */
    f->work = calloc(FC_SW * FC_SH, sizeof(uint16_t));
    f->tmask = calloc(FC_SW * FC_SH, 1);
    f->heat = calloc(FC_SW * (FC_SH + 2), 1);
    f->rad = malloc(RAD_W * RAD_H);
    f->cool = malloc(FC_SW * COOL_H);
    if (!f->work || !f->tmask || !f->heat || !f->rad || !f->cool || !fc_init(&f->fc, root)) {
        free(f->work);
        free(f->tmask);
        free(f->heat);
        free(f->rad);
        free(f->cool);
        lv_free(f);
        return NULL;
    }
    f->root = root;
    f->seed = (uint32_t)aos_hal_uptime_ms() * 2654435761u | 1u;
    int32_t mode = 0;
    aos_hal_pref_get_i32(PREF_MODE, &mode);
    const char *dev = getenv("LLUVIA_MODO");     /* NULL on the watch */
    if (dev) {
        mode = atoi(dev);
    }
    f->mode = (mode >= 0 && mode < M_COUNT) ? (int)mode : 0;
#ifdef AOS_SIM_BUILTIN
    f->bench = getenv("LLUVIA_BENCH") != NULL;
    f->b_t0 = (uint32_t)aos_hal_uptime_ms();
#endif
    rain_init(f);
    fire_init(f);
    fc_grav_update(&f->grav, 1.0f);
    struct tm now;
    aos_hal_time_now(&now);
    ensure_tables(f);
    text_update(f, &now, true);
    warm_up(f);
    render(f);
    return f;
}

static void refresh(void *ctx, const struct tm *now)
{
    lluvia_t *f = ctx;
    if (f) {
        text_update(f, now, false);
    }
}

static void set_aod(void *ctx, bool aod)
{
    lluvia_t *f = ctx;
    if (!f || f->aod == aod) {
        return;
    }
    f->aod = aod;
    struct tm now;
    aos_hal_time_now(&now);
    text_update(f, &now, true);
    render(f);
}

static bool touch(void *ctx, aos_face_touch_t what, int x, int y)
{
    (void)x;
    (void)y;
    lluvia_t *f = ctx;
    if (!f || what != AOS_FACE_TOUCH_TAP) {
        return false;                    /* the long press opens the picker */
    }
    f->mode = (f->mode + 1) % M_COUNT;
    aos_hal_pref_set_i32(PREF_MODE, f->mode);
    f->acc = 0;
    struct tm now;
    aos_hal_time_now(&now);
    ensure_tables(f);
    text_update(f, &now, true);          /* each background has its colour of text */
    warm_up(f);
    render(f);
    aos_ui_toast(_(MODE_NAME[f->mode]), 1200);
    return true;
}

static void destroy(void *ctx)
{
    lluvia_t *f = ctx;
    if (!f) {
        return;
    }
    fc_deinit(&f->fc);
    free(f->work);
    free(f->tmask);
    free(f->heat);
    free(f->rad);
    free(f->cool);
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
    face->frame_ms = 33;
    return true;
}

AOS_FACE_ENTRY(lluvia_get);
