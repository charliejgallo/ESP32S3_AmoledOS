/*
 * AmoledOS - Plasma: colours that ripple behind the time.
 *
 * Four sines (across, down, along the diagonal, and in rings round a centre)
 * summed into a palette that goes round, so it can turn without a seam.
 * Tilting the watch moves the centre of the rings and turns the colours; by
 * itself the centre wanders and the colours turn slowly. A tap changes the
 * palette: neon, ocean, lava.
 *
 * Per pixel it is four table reads and an add: the across, down and diagonal
 * sines are a row of the frame each, and the rings come from a table of
 * distances twice the size of the scene, read at an offset, so moving their
 * centre costs nothing. Every pixel changes every frame, so it is drawn
 * straight into the scene and presented whole, 20 times a second like the
 * Kaleidoscope. Dimmed: the time in grey and a thin band of still plasma low
 * on the screen.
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

#define PREF_PAL    "plasma_paleta"
#define STEP_MS     50              /* 20 frames a second */
#define RAD_W       (FC_SW * 2)     /* the table of distances, twice the scene */
#define RAD_H       (FC_SH * 2)
#define NSTOP       7

/* the palettes a tap goes through, each a ring of seven colours */
static const struct {
    const char *name;
    uint32_t    stop[NSTOP];
} PALETTE[] = {
    { N_("Neón"),   { 0x1A0638, 0x6A0F8E, 0xD02A7A, 0xFF7A3A, 0xFFD060, 0x30C0B0, 0x1060A0 } },
    { N_("Océano"), { 0x020A2A, 0x063C6A, 0x0A7AA8, 0x30C8C8, 0xC8F4F0, 0x2A90C0, 0x0A2050 } },
    { N_("Lava"),   { 0x140200, 0x5A0A00, 0xC02800, 0xFF8020, 0xFFE080, 0xA02010, 0x380408 } },
};
#define NPAL ((int)(sizeof(PALETTE) / sizeof(PALETTE[0])))

typedef struct {
    fk_t       k;
    int        pal_i;
    fc_grav_t  grav;
    float      t;               /* the plasma's clock, s */
    uint8_t   *rad;             /* RAD_W x RAD_H */
    uint8_t    sinT[256];
    uint16_t   pal[256];
    uint8_t    colT[FC_SW], rowT[FC_SH], diagT[FC_SW + FC_SH];
} plasma_t;

static void build_tables(plasma_t *f)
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

static void build_pal(plasma_t *f)
{
    const uint32_t *stop = PALETTE[f->pal_i].stop;
    for (int i = 0; i < 256; i++) {
        float p = i * NSTOP / 256.0f;
        int s = (int)p;
        float t = p - s;
        t = t * t * (3 - 2 * t);
        uint32_t a = stop[s], b = stop[(s + 1) % NSTOP];
        uint8_t r = (uint8_t)(((a >> 16) & 255) * (1 - t) + ((b >> 16) & 255) * t);
        uint8_t g = (uint8_t)(((a >> 8) & 255) * (1 - t) + ((b >> 8) & 255) * t);
        uint8_t bl = (uint8_t)((a & 255) * (1 - t) + (b & 255) * t);
        f->pal[i] = fc_rgb(r, g, bl);
    }
}

static void render(plasma_t *f)
{
    fk_t *k = &f->k;
    fk_bench_begin(k);
    uint16_t *out = k->fc.small;
    float tx = f->grav.x, ty = f->grav.y - 0.6f;
    uint32_t p1 = (uint32_t)(f->t * 37), p2 = (uint32_t)(f->t * 29);
    uint32_t p3 = (uint32_t)(f->t * 23), p4 = (uint32_t)(f->t * 61);
    for (int x = 0; x < FC_SW; x++) f->colT[x] = f->sinT[(x * 4 + p1) & 255];
    for (int y = 0; y < FC_SH; y++) f->rowT[y] = f->sinT[(y * 3 + (256 - (p2 & 255))) & 255];
    for (int d = 0; d < FC_SW + FC_SH; d++) f->diagT[d] = f->sinT[(d * 3 + p3) & 255];
    /* the rings' centre: the middle of the screen, pushed by the tilt and
     * wandering slowly by itself */
    int ox = (int)(FC_SW / 2 - tx * 110 + 30 * sinf(f->t * 0.40f));
    int oy = (int)(FC_SH / 2 - ty * 110 + 30 * cosf(f->t * 0.31f));
    if (ox < 0) ox = 0;
    if (ox > RAD_W - FC_SW) ox = RAD_W - FC_SW;
    if (oy < 0) oy = 0;
    if (oy > RAD_H - FC_SH) oy = RAD_H - FC_SH;
    /* the colours turn by themselves, and the tilt turns them further: a
     * quarter of the palette for every half g sideways or forwards */
    uint32_t turn = (uint32_t)(int)(f->t * 24 + tx * 128 + ty * 96) & 255;
    int y0 = 0, y1 = FC_SH;
    if (k->aod) {
        memset(out, 0, FC_SW * FC_SH * sizeof(uint16_t));
        y0 = 178;                        /* dimmed: a band low on the screen */
        y1 = 200;
    }
    for (int y = y0; y < y1; y++) {
        const uint8_t *rr = f->rad + (y + oy) * RAD_W + ox;
        const uint8_t *dg = f->diagT + y;
        uint32_t ry = f->rowT[y];
        uint16_t *o = out + y * FC_SW;
        uint32_t s = 255;
        if (k->aod) {
            int e = LV_MIN(y - y0, y1 - 1 - y);    /* soft at its edges */
            s = 40 * (uint32_t)LV_MIN(e, 8) / 8;
        }
        for (int x = 0; x < FC_SW; x++) {
            uint32_t v = f->colT[x] + ry + dg[x] + f->sinT[(rr[x] + p4) & 255];
            uint16_t c = f->pal[((v >> 1) + turn) & 255];
            o[x] = s == 255 ? c : fc_scale(c, s);
        }
    }
    fk_show_all(k);
}

static void text(plasma_t *f, bool force)
{
    struct tm now;
    aos_hal_time_now(&now);
    if (f->k.aod) {
        fk_text(&f->k, &now, force, fk_dim_time(fc_hex(0x9A9A9A)), fk_dim_date(), 255);
    } else {
        fk_text(&f->k, &now, force, fc_hex(0xFFFFFF), fc_hex(0xFFFFFF), 255);
    }
}

/* -------------------------------------------------------------------------- */

static void frame(void *ctx, uint32_t dt_ms)
{
    plasma_t *f = ctx;
    if (!f || f->k.aod) {
        return;
    }
    fc_grav_update(&f->grav, 0.12f);
    f->t += LV_MIN(dt_ms, 2 * STEP_MS) / 1000.0f;
    render(f);
}

static void *create(lv_obj_t *root)
{
    plasma_t *f = lv_malloc_zeroed(sizeof(plasma_t));
    if (!f) {
        return NULL;
    }
    f->rad = malloc(RAD_W * RAD_H);     /* 165 KB, PSRAM */
    if (!f->rad || !fk_init(&f->k, root, "plasma")) {
        free(f->rad);
        lv_free(f);
        return NULL;
    }
    int32_t pal = 0;
    aos_hal_pref_get_i32(PREF_PAL, &pal);
    f->pal_i = (pal >= 0 && pal < NPAL) ? (int)pal : 0;
    f->t = (float)(aos_hal_uptime_ms() % 100000) / 1000.0f;   /* not the same each time */
    build_tables(f);
    build_pal(f);
    fc_grav_update(&f->grav, 1.0f);
    text(f, true);
    render(f);
    return f;
}

static void refresh(void *ctx, const struct tm *now)
{
    (void)now;
    plasma_t *f = ctx;
    if (f) {
        text(f, false);
    }
}

static void set_aod(void *ctx, bool aod)
{
    plasma_t *f = ctx;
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
    plasma_t *f = ctx;
    if (!f || what != AOS_FACE_TOUCH_TAP) {
        return false;                    /* the long press opens the picker */
    }
    f->pal_i = (f->pal_i + 1) % NPAL;
    aos_hal_pref_set_i32(PREF_PAL, f->pal_i);
    build_pal(f);
    render(f);
    aos_ui_toast(_(PALETTE[f->pal_i].name), 1200);
    return true;
}

static void destroy(void *ctx)
{
    plasma_t *f = ctx;
    if (!f) {
        return;
    }
    fk_deinit(&f->k);
    free(f->rad);
    lv_free(f);
}

static bool plasma_get(aos_watchface_t *face)
{
    face->id       = "face.plasma";
    face->name     = N_("Plasma");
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

AOS_FACE_ENTRY(plasma_get);
