/*
 * AmoledOS - Sorteos (draws)
 *
 * Three ways of leaving something to chance: a coin, a wheel of 2 to 12
 * numbered slices, and a name drawn from a list. You draw by touching the big
 * button, by pressing the physical button or by shaking the watch.
 *
 * Decisions worth writing down:
 *
 *   - The shake is Dados', unchanged: the size of the difference between two
 *     accelerometer readings 100 ms apart, against 0.9 g. It is a vector
 *     difference, so it does not care which way the watch faces: on the wrist,
 *     held in the hand in its pocket-watch case, flat on the table and picked
 *     up, it reads the same. What it adds is a short arming time after the app
 *     opens, so that the movement of opening it (raising the wrist, taking the
 *     watch out of a pocket) is not taken for a shake.
 *   - The wheel does not turn: the needle on it does. A wheel that turns is a
 *     rotated image, which LVGL draws through a layer, every frame, over the
 *     whole disc. A needle is one line whose bounding box is all that gets
 *     redrawn, over a canvas that only changes when a slice lights up
 *     (so_wheel.c).
 *   - The coin flips by changing its WIDTH, with |cos| of the turn, and the
 *     colour of the face it shows. No transform, no layer: one object that
 *     changes size and position.
 *   - The lists of names are a text file on the card, <data>/sorteos.txt,
 *     written from the app's portal page. Typing twenty names on a 368 px
 *     keyboard is what docs/APP-GUIDE.md section 10 says not to do. The app
 *     looks at the file's date every few seconds and reloads it, so saving in
 *     the browser shows up on the watch without closing anything.
 *   - "Sin repetir" (no repeats) keeps the names already drawn out of the
 *     next draws until all have come out: turns, teams, who washes up. The
 *     pool is saved, so it survives closing the app.
 */
#include "aos_app.h"
#include "aos_theme.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_ui.h"
#include "aos_icon_ops.h"

#include "so_lists.h"
#include "so_wheel.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

/* -------------------------------------------------------------------------- */
/* Geometry. The app's root is 368 x 418 (the status bar takes 30).            */
/* The touch panel never reports below screen y=390, root y=360: everything   */
/* tappable ends above that, and the strip below carries only text.           */

#define SCR_W           AOS_SCREEN_W

#define TAB_Y           6
#define TAB_H           40
#define TAB_W           106
#define TAB_GAP         6

#define STAGE_Y         54
#define STAGE_H         236

#define CTRL_Y          296
#define CTRL_H          56
#define SIDE_W          64
#define SIDE_X          18
#define MAIN_X          (SIDE_X + SIDE_W + 10)
#define MAIN_W          (SCR_W - 2 * MAIN_X)

#define INFO_Y          360
#define HINT_Y          388

/* coin */
#define COIN_D          168
#define COIN_STAGE_Y    0                   /* see create() */
#define COIN_REST_Y     (STAGE_Y + 30)      /* top of the coin at rest */
#define COIN_TOSS_H     50
#define COIN_MS         1300
#define SHADOW_W        124
#define SHADOW_H        14
#define SHADOW_Y        (COIN_REST_Y + COIN_D + 8)

/* wheel */
#define WHEEL_D         232
#define WHEEL_X         ((SCR_W - WHEEL_D) / 2)
#define WHEEL_Y         (STAGE_Y + 2)
#define NEEDLE_LEN      86
#define NEEDLE_TAIL     18
#define NEEDLE_W        9
#define HUB_D           30
#define SPIN_MS         3200
#define MIN_SLICES      2
#define MAX_SLICES      SW_MAX_SLICES

/* names */
#define NAME_BOX_W      344
#define NAME_BOX_H      120
#define NAME_BOX_Y      40                  /* in the stage */
#define NAMES_MS        1900

/* shaking, as in Dados */
#define SHAKE_G         0.90f
#define SHAKE_COOLDOWN  900
#define SHAKE_ARM_MS    700     /* after opening: the gesture of opening it is not a shake */
#define IMU_PERIOD_MS   100     /* the IMU shares the I2C bus with the touch panel */

#define FRAME_MS        30
#define FILE_CHECK_MS   3000
#define HISTORY         5

enum { MODE_COIN, MODE_WHEEL, MODE_NAMES, N_MODES };

/* A set of up to 64 names as two 32-bit words. Not a uint64_t: its shifts
 * are calls to libgcc (__ashldi3, __lshrdi3) that the firmware's symbol table
 * does not export. */
typedef struct {
    uint32_t w[2];
} pool_t;

static bool pool_has(pool_t p, int i)
{
    return (p.w[i >> 5] >> (i & 31)) & 1u;
}

static int pool_bits(pool_t p)
{
    int c = 0;
    for (int k = 0; k < 2; k++) {
        for (uint32_t v = p.w[k]; v; v &= v - 1) {
            c++;
        }
    }
    return c;
}

static bool pool_empty(pool_t p)
{
    return (p.w[0] | p.w[1]) == 0;
}

typedef struct {
    /* shared chrome */
    lv_obj_t *tab[N_MODES];
    lv_obj_t *stage[N_MODES];
    lv_obj_t *btn_left, *btn_main, *btn_right;
    lv_obj_t *lbl_left, *lbl_main, *lbl_right;
    lv_obj_t *lbl_info, *lbl_hint;

    /* coin */
    lv_obj_t *coin, *coin_ring, *coin_text, *shadow;
    int       coin_face;            /* 0 heads, 1 tails: what is showing */
    int       coin_start_face;
    int       coin_result;
    int       coin_halfturns;
    int       coin_tally[2];
    float     coin_shade_last;

    /* wheel */
    lv_obj_t   *canvas;
    uint16_t   *canvas_buf;
    uint8_t    *wheel_maps;
    sw_wheel_t  wheel;
    lv_obj_t   *slice_lbl[MAX_SLICES];
    lv_obj_t   *needle;
    lv_obj_t   *hub;
    lv_point_precise_t needle_pts[2];
    int         slices;
    float       needle_deg;         /* clockwise from twelve o'clock */
    float       spin_from, spin_by;
    int         spin_result;
    int         spin_last_slice;
    uint32_t    last_click_ms;
    int         wheel_hist[HISTORY];
    int         wheel_hist_n;

    /* names */
    sl_lists_t *lists;
    lv_obj_t   *lbl_list, *lbl_name, *lbl_left_count, *chip_norep, *lbl_norep;
    lv_obj_t   *lbl_empty;
    int         list_idx;
    bool        norep;
    pool_t      pool;               /* bit i: name i of the list can still come out */
    int         name_result;
    int         name_shown;
    uint32_t    name_next_ms;
    int         name_hist[HISTORY];
    int         name_hist_n;
    time_t      file_mtime;
    off_t       file_size;
    uint32_t    file_checked_ms;
    char        path[160];

    /* the draw in progress */
    int       mode;
    bool      busy;
    uint32_t  anim_start_ms;
    uint32_t  anim_ms;              /* how long this draw lasts */
    bool      pending_draw;         /* left by the physical button */

    /* shaking */
    uint32_t  opened_ms;
    uint32_t  last_imu_ms;
    uint32_t  last_shake_ms;
    float     ax, ay, az;
    bool      imu_primed;

    uint32_t  rng;
    lv_timer_t *timer;
} so_t;

static so_t *S;

/* -------------------------------------------------------------------------- */
/* Memory: everything of any size to PSRAM, also the context, so that the app  */
/* costs no internal RAM beyond LVGL's own objects.                            */

static void *so_alloc(size_t n)
{
#ifdef ESP_PLATFORM
    void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    void *p = malloc(n);
#endif
    if (p) {
        memset(p, 0, n);
    }
    return p;
}

static void so_free(void *p)
{
#ifdef ESP_PLATFORM
    heap_caps_free(p);
#else
    free(p);
#endif
}

/* -------------------------------------------------------------------------- */
/* Chance                                                                      */

static uint32_t rnd(void)
{
    uint32_t x = S->rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    S->rng = x;
    return x;
}

/* Uniform in 0..n-1, without the bias of a bare modulo. */
static int pick(int n)
{
    if (n <= 1) {
        return 0;
    }
    uint32_t limit = UINT32_MAX - UINT32_MAX % (uint32_t)n;
    uint32_t v;
    do {
        v = rnd();
    } while (v >= limit);
    return (int)(v % (uint32_t)n);
}

/* The accelerometer's noise is a fair source of entropy: every reading is
 * stirred in, and a shake stirs in a lot. */
static void stir(float a, float b, float c)
{
    uint32_t bits;
    float f = a * 1000.0f + b * 100000.0f + c * 10000000.0f;
    memcpy(&bits, &f, sizeof bits);
    S->rng ^= bits * 2654435761u;
    if (S->rng == 0) {
        S->rng = 0x9E3779B9u;
    }
    (void)rnd();
}

/* -------------------------------------------------------------------------- */
/* Small helpers                                                               */

static void set_hidden(lv_obj_t *o, bool hidden)
{
    if (hidden) {
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    }
}

static lv_obj_t *plain(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static lv_obj_t *flat_button(lv_obj_t *parent, int32_t x, int32_t y, int32_t w,
                             int32_t h, lv_color_t color, const lv_font_t *font,
                             const char *text, lv_event_cb_t cb, void *ud,
                             lv_obj_t **out_label)
{
    lv_obj_t *btn = lv_obj_create(parent);
    lv_obj_remove_style_all(btn);
    lv_obj_set_size(btn, w, h);
    lv_obj_set_pos(btn, x, y);
    lv_obj_set_style_radius(btn, h / 3, 0);
    lv_obj_set_style_bg_color(btn, color, 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_60, LV_STATE_PRESSED);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, ud);

    lv_obj_t *label = aos_label(btn, text, font, AOS_C_TEXT);
    lv_obj_remove_flag(label, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_center(label);
    if (out_label) {
        *out_label = label;
    }
    return btn;
}

static uint32_t mix_rgb(uint32_t a, uint32_t b, float t)
{
    int ra = (a >> 16) & 0xFF, ga = (a >> 8) & 0xFF, ba = a & 0xFF;
    int rb = (b >> 16) & 0xFF, gb = (b >> 8) & 0xFF, bb = b & 0xFF;
    int r = ra + (int)((float)(rb - ra) * t);
    int g = ga + (int)((float)(gb - ga) * t);
    int bl = ba + (int)((float)(bb - ba) * t);
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)bl;
}

/* -------------------------------------------------------------------------- */
/* The coin                                                                    */

static const uint32_t COIN_FACE[2] = { 0xE3B341, 0xC9CED6 };   /* gold, silver */
static const uint32_t COIN_EDGE[2] = { 0x9C7216, 0x7E858F };
static const uint32_t COIN_INK[2]  = { 0x5C3D05, 0x363B43 };

static const char *coin_word(int face)
{
    return face == 0 ? _("CARA") : _("CECA");
}

/* shade: 1 = facing the screen, down to ~0.5 seen edge on */
static void coin_paint_face(int face, float shade)
{
    if (face != S->coin_face) {
        S->coin_face = face;
        lv_obj_set_style_border_color(S->coin, lv_color_hex(COIN_EDGE[face]), 0);
        lv_obj_set_style_border_color(S->coin_ring, lv_color_hex(COIN_EDGE[face]), 0);
        lv_label_set_text(S->coin_text, coin_word(face));
        lv_obj_set_style_text_color(S->coin_text, lv_color_hex(COIN_INK[face]), 0);
        S->coin_shade_last = -1.0f;
    }
    /* quantised, so a colour is only written when it really changes */
    shade = floorf(shade * 16.0f) / 16.0f;
    if (shade != S->coin_shade_last) {
        S->coin_shade_last = shade;
        lv_obj_set_style_bg_color(S->coin,
            lv_color_hex(mix_rgb(0x000000, COIN_FACE[face], shade)), 0);
    }
}

static void coin_place(float width_frac, float lift)
{
    int32_t w = (int32_t)(COIN_D * width_frac + 0.5f);
    if (w < 6) {
        w = 6;
    }
    lv_obj_set_size(S->coin, w, COIN_D);
    lv_obj_set_pos(S->coin, (SCR_W - w) / 2 - 0, COIN_REST_Y - (int32_t)lift - COIN_STAGE_Y);

    /* the engraved ring narrows with the coin; the word only shows while the
     * face is turned enough to read */
    int32_t rw = w - 40;
    set_hidden(S->coin_ring, rw < 8);
    if (rw >= 8) {
        lv_obj_set_width(S->coin_ring, rw);
        lv_obj_center(S->coin_ring);
    }
    set_hidden(S->coin_text, width_frac < 0.62f);

    float k = 1.0f - 0.45f * lift / (float)COIN_TOSS_H;
    int32_t sw = (int32_t)(SHADOW_W * k);
    lv_obj_set_size(S->shadow, sw, SHADOW_H);
    lv_obj_set_pos(S->shadow, (SCR_W - sw) / 2, SHADOW_Y - COIN_STAGE_Y);
}

static void refresh_info(void);

static void coin_start(void)
{
    S->coin_result     = pick(2);
    S->coin_start_face = S->coin_face;
    /* an even number of half turns lands on the face it started from */
    S->coin_halfturns  = 10 + ((S->coin_start_face ^ S->coin_result) & 1);
    aos_hal_beep(520, 25);
}

static bool coin_frame(float t)
{
    if (t >= 1.0f) {
        coin_paint_face(S->coin_result, 1.0f);
        coin_place(1.0f, 0.0f);
        S->coin_tally[S->coin_result]++;
        refresh_info();
        if (S->coin_result == 0) {
            aos_hal_beep(1320, 45);
            aos_hal_beep(1760, 90);
        } else {
            aos_hal_beep(1175, 45);
            aos_hal_beep(988, 90);
        }
        return false;
    }
    const float pi = 3.14159265f;
    float theta = (float)S->coin_halfturns * pi * t;
    float c     = cosf(theta);
    int   flips = (int)floorf((theta + pi * 0.5f) / pi);
    int   face  = S->coin_start_face ^ (flips & 1);
    float wf    = fabsf(c);
    coin_paint_face(face, 0.5f + 0.5f * wf);
    coin_place(wf, (float)COIN_TOSS_H * 4.0f * t * (1.0f - t));
    return true;
}

/* -------------------------------------------------------------------------- */
/* The wheel                                                                   */

static void needle_place(float deg)
{
    S->needle_deg = deg;
    float rad = deg * (3.14159265f / 180.0f);
    float sx = sinf(rad), cy = cosf(rad);
    float c  = WHEEL_D * 0.5f;
    float x0 = c - sx * NEEDLE_TAIL, y0 = c + cy * NEEDLE_TAIL;
    float x1 = c + sx * NEEDLE_LEN,  y1 = c - cy * NEEDLE_LEN;
    float minx = x0 < x1 ? x0 : x1, miny = y0 < y1 ? y0 : y1;
    float pad  = NEEDLE_W;

    /* The line object sits on the needle's bounding box, so that what is
     * invalidated per frame is that box and not the whole wheel. */
    S->needle_pts[0].x = (lv_value_precise_t)(x0 - minx + pad);
    S->needle_pts[0].y = (lv_value_precise_t)(y0 - miny + pad);
    S->needle_pts[1].x = (lv_value_precise_t)(x1 - minx + pad);
    S->needle_pts[1].y = (lv_value_precise_t)(y1 - miny + pad);
    lv_obj_set_pos(S->needle, WHEEL_X + (int32_t)(minx - pad),
                   WHEEL_Y - STAGE_Y + (int32_t)(miny - pad));
    lv_line_set_points(S->needle, S->needle_pts, 2);
}

static void wheel_layout(void)
{
    sw_layout(&S->wheel, S->slices);
    sw_paint(&S->wheel, S->canvas_buf, -1);
    lv_obj_invalidate(S->canvas);

    const lv_font_t *font = S->slices <= 8 ? aos_font_title : aos_font_body;
    float r = (WHEEL_D * 0.5f - 8.0f) * (S->slices <= 8 ? 0.64f : 0.72f);
    for (int i = 0; i < MAX_SLICES; i++) {
        if (i >= S->slices) {
            set_hidden(S->slice_lbl[i], true);
            continue;
        }
        float a = sw_slice_mid_deg(S->slices, i) * (3.14159265f / 180.0f);
        int32_t cx = WHEEL_X + WHEEL_D / 2 + (int32_t)(sinf(a) * r);
        int32_t cy = WHEEL_Y - STAGE_Y + WHEEL_D / 2 - (int32_t)(cosf(a) * r);
        char buf[8];
        snprintf(buf, sizeof buf, "%d", i + 1);
        lv_label_set_text(S->slice_lbl[i], buf);
        lv_obj_set_style_text_font(S->slice_lbl[i], font, 0);
        lv_obj_set_pos(S->slice_lbl[i], cx - 22, cy - 17);
        set_hidden(S->slice_lbl[i], false);
    }
}

static void wheel_light(int lit)
{
    sw_paint(&S->wheel, S->canvas_buf, lit);
    lv_obj_invalidate(S->canvas);
}

static void wheel_start(void)
{
    int   n    = S->slices;
    float span = 360.0f / (float)n;
    S->spin_result = pick(n);

    /* somewhere inside the slice, never on a line */
    float u      = (float)pick(1000) / 1000.0f;
    float target = span * ((float)S->spin_result + 0.15f + 0.70f * u);
    float from   = fmodf(S->needle_deg, 360.0f);
    if (from < 0.0f) {
        from += 360.0f;
    }
    float delta = target - from;
    if (delta < 0.0f) {
        delta += 360.0f;
    }
    S->spin_from       = from;
    S->spin_by         = 360.0f * (float)(3 + pick(2)) + delta;
    S->spin_last_slice = sw_slice_at_deg(n, from);
    wheel_light(-1);
    aos_hal_beep(440, 25);
}

static bool wheel_frame(float t, uint32_t now)
{
    if (t >= 1.0f) {
        needle_place(S->spin_from + S->spin_by);
        wheel_light(S->spin_result);
        for (int i = HISTORY - 1; i > 0; i--) {
            S->wheel_hist[i] = S->wheel_hist[i - 1];
        }
        S->wheel_hist[0] = S->spin_result + 1;
        if (S->wheel_hist_n < HISTORY) {
            S->wheel_hist_n++;
        }
        refresh_info();
        aos_hal_beep(1046, 50);
        aos_hal_beep(1568, 110);
        return false;
    }
    float e = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
    float deg = S->spin_from + S->spin_by * e;
    needle_place(deg);

    /* a click per line crossed, as long as they come no closer than 70 ms:
     * the tones queue up, and at full speed they would trail behind */
    int s = sw_slice_at_deg(S->slices, deg);
    if (s != S->spin_last_slice) {
        S->spin_last_slice = s;
        if ((uint32_t)(now - S->last_click_ms) >= 70) {
            S->last_click_ms = now;
            aos_hal_beep(2200, 6);
        }
    }
    return true;
}

/* -------------------------------------------------------------------------- */
/* The names                                                                   */

static int list_count(void)
{
    return S->lists ? S->lists->n_lists : 0;
}

static int names_in_list(void)
{
    return list_count() ? S->lists->list[S->list_idx].count : 0;
}

static pool_t full_pool(void)
{
    int n = names_in_list();
    pool_t p = { { 0, 0 } };
    for (int k = 0; k < 2; k++) {
        int bits = n - 32 * k;
        if (bits >= 32) {
            p.w[k] = 0xFFFFFFFFu;
        } else if (bits > 0) {
            p.w[k] = (1u << bits) - 1u;
        }
    }
    return p;
}

static int pool_count(void)
{
    return pool_bits(S->pool);
}

/* A fingerprint of the current list, so that a saved pool is only trusted
 * for the same names. */
static int32_t list_signature(void)
{
    uint32_t h = 2166136261u;
    int n = names_in_list();
    for (int i = 0; i < n; i++) {
        for (const char *p = sl_name(S->lists, S->list_idx, i); *p; p++) {
            h = (h ^ (uint8_t)*p) * 16777619u;
        }
        h = (h ^ 0xFF) * 16777619u;
    }
    return (int32_t)(h ^ (uint32_t)n);
}

/* Each list keeps its own pool, under keys with its number, so that going to
 * another list and back does not lose who is still to come out. */
static void pool_key(char *out, size_t n, const char *what)
{
    snprintf(out, n, "so_pool%d_%s", S->list_idx, what);
}

static void pool_save(void)
{
    char k[24];
    pool_key(k, sizeof k, "lo");
    aos_hal_pref_set_i32(k, (int32_t)S->pool.w[0]);
    pool_key(k, sizeof k, "hi");
    aos_hal_pref_set_i32(k, (int32_t)S->pool.w[1]);
    pool_key(k, sizeof k, "sig");
    aos_hal_pref_set_i32(k, list_signature());
}

static void pool_restore(void)
{
    int32_t sig = 0, lo = 0, hi = 0;
    char k1[24], k2[24], k3[24];
    pool_key(k1, sizeof k1, "sig");
    pool_key(k2, sizeof k2, "lo");
    pool_key(k3, sizeof k3, "hi");
    S->pool = full_pool();
    if (aos_hal_pref_get_i32(k1, &sig) && sig == list_signature() &&
        aos_hal_pref_get_i32(k2, &lo) && aos_hal_pref_get_i32(k3, &hi)) {
        pool_t full = full_pool();
        S->pool.w[0] = (uint32_t)lo & full.w[0];
        S->pool.w[1] = (uint32_t)hi & full.w[1];
    }
}

/* The biggest font the name fits in, on one line or wrapped, centred in its
 * box both ways. */
static void show_name(const char *name, lv_color_t color)
{
    lv_point_t sz;
    lv_text_get_size(&sz, name, aos_font_huge, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    const lv_font_t *font = aos_font_huge;
    if (sz.x > NAME_BOX_W - 8) {
        font = aos_font_title;
        lv_text_get_size(&sz, name, font, 0, 0, NAME_BOX_W, LV_TEXT_FLAG_NONE);
    }
    int32_t h = sz.y < NAME_BOX_H ? sz.y : NAME_BOX_H;
    lv_obj_set_height(S->lbl_name, h);
    lv_obj_set_y(S->lbl_name, NAME_BOX_Y + (NAME_BOX_H - h) / 2);
    lv_obj_set_style_text_font(S->lbl_name, font, 0);
    lv_obj_set_style_text_color(S->lbl_name, color, 0);
    lv_label_set_text(S->lbl_name, name);
}

static void names_refresh(void)
{
    bool have = list_count() > 0;
    set_hidden(S->lbl_empty, have);
    set_hidden(S->lbl_list, !have);
    set_hidden(S->lbl_name, !have);
    set_hidden(S->lbl_left_count, !have);
    set_hidden(S->chip_norep, !have);
    if (!have) {
        char buf[200];
        snprintf(buf, sizeof buf, "%s\n\n%s\n%s.local/sorteos",
                 _("Todavía no hay listas."),
                 _("Armalas desde el portal:"), aos_hal_device_name());
        lv_label_set_text(S->lbl_empty, buf);
        return;
    }
    const sl_list_t *l = &S->lists->list[S->list_idx];
    char buf[96];
    if (list_count() > 1) {
        snprintf(buf, sizeof buf, "%s  %d/%d", l->title[0] ? l->title : _("Lista"),
                 S->list_idx + 1, list_count());
    } else {
        snprintf(buf, sizeof buf, "%s", l->title[0] ? l->title : _("Lista"));
    }
    lv_label_set_text(S->lbl_list, buf);

    if (S->norep) {
        snprintf(buf, sizeof buf, _("quedan %d de %d"), pool_count(), l->count);
    } else {
        snprintf(buf, sizeof buf, l->count == 1 ? _("%d nombre") : _("%d nombres"),
                 l->count);
    }
    lv_label_set_text(S->lbl_left_count, buf);

    lv_obj_set_style_bg_color(S->chip_norep, S->norep ? AOS_C_ACCENT : AOS_C_CARD2, 0);
    lv_label_set_text(S->lbl_norep, S->norep ? _("Sin repetir: sí") : _("Sin repetir: no"));

    if (S->name_shown < 0 || S->name_shown >= l->count) {
        show_name("?", AOS_C_DIM);
    }
}

static void names_select_list(int idx)
{
    S->list_idx    = idx;
    S->name_shown  = -1;
    S->name_hist_n = 0;
    pool_restore();
    names_refresh();
}

/* Reads the file again; keeps the list on screen if a list with its title is
 * still there. */
static void names_load(void)
{
    char title[SL_NAME_MAX] = "";
    if (list_count() > 0) {
        snprintf(title, sizeof title, "%s", S->lists->list[S->list_idx].title);
    }

    char *scratch = so_alloc(SL_FILE_MAX + 1);
    if (!scratch) {
        return;
    }
    sl_load(S->lists, S->path, scratch);
    so_free(scratch);

    struct stat st;
    if (stat(S->path, &st) == 0) {
        S->file_mtime = st.st_mtime;
        S->file_size  = st.st_size;
    } else {
        S->file_mtime = 0;
        S->file_size  = -1;
    }

    int idx = -1;
    for (int i = 0; i < list_count() && title[0]; i++) {
        if (strcmp(S->lists->list[i].title, title) == 0) {
            idx = i;
            break;
        }
    }
    if (idx < 0) {
        int32_t v = 0;
        idx = (aos_hal_pref_get_i32("so_list", &v) && v >= 0 && v < list_count()) ? (int)v : 0;
    }
    aos_hal_log("sorteos", "%d lists, %d names%s", list_count(),
                S->lists->n_names, S->lists->truncated ? " (some did not fit)" : "");
    names_select_list(list_count() ? idx : 0);
}

static void names_check_file(uint32_t now)
{
    if ((uint32_t)(now - S->file_checked_ms) < FILE_CHECK_MS) {
        return;
    }
    S->file_checked_ms = now;
    struct stat st;
    time_t mt = 0;
    off_t  sz = -1;
    if (stat(S->path, &st) == 0) {
        mt = st.st_mtime;
        sz = st.st_size;
    }
    if (mt != S->file_mtime || sz != S->file_size) {
        names_load();
        refresh_info();
    }
}

static bool names_start(void)
{
    int n = names_in_list();
    if (n == 0) {
        aos_hal_beep(220, 60);
        return false;
    }
    if (S->norep && pool_empty(S->pool)) {
        S->pool = full_pool();
        names_refresh();
        refresh_info();
        aos_ui_toast(_("Otra vuelta: vuelven todos"), 1500);
    }
    pool_t candidates = S->norep ? S->pool : full_pool();
    int k = pick(S->norep ? pool_count() : n);
    S->name_result = 0;
    for (int i = 0; i < n; i++) {
        if (pool_has(candidates, i)) {
            if (k-- == 0) {
                S->name_result = i;
                break;
            }
        }
    }
    S->name_next_ms = 0;
    /* the last name left has nothing to spin through */
    S->anim_ms = (S->norep && pool_count() == 1) ? NAMES_MS / 3 : NAMES_MS;
    return true;
}

static bool names_frame(float t, uint32_t now)
{
    int n = names_in_list();
    if (t >= 1.0f) {
        int r = S->name_result;
        S->name_shown = r;
        show_name(sl_name(S->lists, S->list_idx, r), AOS_C_YELLOW);
        if (S->norep) {
            S->pool.w[r >> 5] &= ~(1u << (r & 31));
            pool_save();
        }
        for (int i = HISTORY - 1; i > 0; i--) {
            S->name_hist[i] = S->name_hist[i - 1];
        }
        S->name_hist[0] = r;
        if (S->name_hist_n < HISTORY) {
            S->name_hist_n++;
        }
        names_refresh();
        refresh_info();
        aos_hal_beep(988, 50);
        aos_hal_beep(1319, 60);
        aos_hal_beep(1760, 110);
        return false;
    }
    /* A slot machine: names go by fast and slow down. Only names that can
     * come out are shown, and never the same one twice in a row. */
    if ((int32_t)(now - S->name_next_ms) >= 0) {
        S->name_next_ms = now + 45 + (uint32_t)(330.0f * t * t);
        pool_t candidates = S->norep ? S->pool : full_pool();
        int c = pool_bits(candidates);
        int i = S->name_shown;
        if (c > 1) {
            for (int tries = 0; tries < 8 && i == S->name_shown; tries++) {
                int k = pick(c);
                for (int j = 0; j < n; j++) {
                    if (pool_has(candidates, j) && k-- == 0) {
                        i = j;
                        break;
                    }
                }
            }
        } else {
            i = S->name_result;
        }
        S->name_shown = i;
        show_name(sl_name(S->lists, S->list_idx, i), AOS_C_TEXT);
        aos_hal_beep(1500, 5);
    }
    return true;
}

/* -------------------------------------------------------------------------- */
/* Info lines and modes                                                        */

static void refresh_info(void)
{
    char buf[160];
    buf[0] = '\0';
    const char *hint = _("o sacudí el reloj");

    switch (S->mode) {
    case MODE_COIN:
        if (S->coin_tally[0] + S->coin_tally[1] > 0) {
            snprintf(buf, sizeof buf, _("Cara %d  ·  Ceca %d"),
                     S->coin_tally[0], S->coin_tally[1]);
        }
        break;

    case MODE_WHEEL:
        if (S->wheel_hist_n > 0) {
            snprintf(buf, sizeof buf, _("Salió el %d"), S->wheel_hist[0]);
        }
        if (S->wheel_hist_n > 1) {
            static char h[64];
            int used = snprintf(h, sizeof h, "%s", _("antes:"));
            for (int i = 1; i < S->wheel_hist_n && used < (int)sizeof h - 6; i++) {
                used += snprintf(h + used, sizeof h - (size_t)used, " %d", S->wheel_hist[i]);
            }
            hint = h;
        }
        break;

    case MODE_NAMES:
        if (S->name_hist_n > 1 && list_count() > 0) {
            static char h[128];
            int used = snprintf(h, sizeof h, "%s", _("antes:"));
            for (int i = 1; i < S->name_hist_n && i < 4; i++) {
                const char *nm = sl_name(S->lists, S->list_idx, S->name_hist[i]);
                if (used + (int)strlen(nm) + 4 >= (int)sizeof h) {
                    break;
                }
                used += snprintf(h + used, sizeof h - (size_t)used, "%s%s",
                                 i > 1 ? ", " : " ", nm);
            }
            hint = h;
        }
        if (S->norep && list_count() > 0 && pool_empty(S->pool)) {
            snprintf(buf, sizeof buf, "%s", _("¡Salieron todos!"));
        }
        break;
    }
    lv_label_set_text(S->lbl_info, buf);
    lv_label_set_text(S->lbl_hint, hint);
}

static const char *main_word(int mode)
{
    switch (mode) {
    case MODE_COIN:  return _("LANZAR");
    case MODE_WHEEL: return _("GIRAR");
    default:         return _("SACAR");
    }
}

static void set_mode(int mode)
{
    S->mode = mode;
    for (int i = 0; i < N_MODES; i++) {
        set_hidden(S->stage[i], i != mode);
        lv_obj_set_style_bg_color(S->tab[i], i == mode ? AOS_C_ACCENT : AOS_C_CARD, 0);
    }

    bool sides = (mode == MODE_WHEEL) || (mode == MODE_NAMES && list_count() > 1);
    set_hidden(S->btn_left, !sides);
    set_hidden(S->btn_right, !sides);
    if (sides) {
        lv_obj_set_pos(S->btn_main, MAIN_X, CTRL_Y);
        lv_obj_set_width(S->btn_main, MAIN_W);
    } else {
        lv_obj_set_pos(S->btn_main, SIDE_X, CTRL_Y);
        lv_obj_set_width(S->btn_main, SCR_W - 2 * SIDE_X);
    }
    lv_label_set_text(S->lbl_left,  mode == MODE_WHEEL ? "-" : LV_SYMBOL_LEFT);
    lv_label_set_text(S->lbl_right, mode == MODE_WHEEL ? "+" : LV_SYMBOL_RIGHT);
    lv_obj_set_style_text_font(S->lbl_left,  mode == MODE_WHEEL ? aos_font_title : aos_font_body, 0);
    lv_obj_set_style_text_font(S->lbl_right, mode == MODE_WHEEL ? aos_font_title : aos_font_body, 0);
    lv_label_set_text(S->lbl_main, main_word(mode));

    bool dead = (mode == MODE_NAMES && list_count() == 0);
    lv_obj_set_style_bg_color(S->btn_main, dead ? AOS_C_CARD2 : AOS_C_ACCENT, 0);

    if (mode == MODE_NAMES) {
        names_refresh();
    }
    refresh_info();
}

/* -------------------------------------------------------------------------- */
/* Drawing lots                                                                */

static void start_draw(void)
{
    if (S->busy) {
        return;
    }
    bool ok = true;
    switch (S->mode) {
    case MODE_COIN:  coin_start();        break;
    case MODE_WHEEL: wheel_start();       break;
    default:         ok = names_start();  break;
    }
    if (!ok) {
        return;
    }
    S->busy = true;
    S->anim_start_ms = lv_tick_get();
    lv_obj_set_style_bg_opa(S->btn_main, LV_OPA_50, 0);
}

static void end_draw(void)
{
    S->busy = false;
    lv_obj_set_style_bg_opa(S->btn_main, LV_OPA_COVER, 0);
}

/* -------------------------------------------------------------------------- */
/* Shaking: Dados' detector, see the top of the file                           */

static void check_shake(uint32_t now)
{
    if ((uint32_t)(now - S->last_imu_ms) < IMU_PERIOD_MS) {
        return;
    }
    S->last_imu_ms = now;

    aos_imu_t imu;
    if (!aos_hal_imu_read(&imu)) {
        return;
    }
    stir(imu.ax, imu.ay, imu.az);
    if (!S->imu_primed) {
        S->ax = imu.ax;
        S->ay = imu.ay;
        S->az = imu.az;
        S->imu_primed = true;
        return;
    }
    float dx = imu.ax - S->ax;
    float dy = imu.ay - S->ay;
    float dz = imu.az - S->az;
    S->ax = imu.ax;
    S->ay = imu.ay;
    S->az = imu.az;

    float jerk = sqrtf(dx * dx + dy * dy + dz * dz);
    if (jerk < SHAKE_G) {
        return;
    }
    if ((uint32_t)(now - S->opened_ms) < SHAKE_ARM_MS ||
        (uint32_t)(now - S->last_shake_ms) < SHAKE_COOLDOWN) {
        return;
    }
    S->last_shake_ms = now;
    stir(imu.gx, imu.gy, imu.gz);
    aos_hal_log("sorteos", "shake %.2f g", (double)jerk);
    start_draw();
}

/* -------------------------------------------------------------------------- */

static void frame_cb(lv_timer_t *timer)
{
    (void)timer;
    uint32_t now = lv_tick_get();

    if (S->pending_draw) {
        S->pending_draw = false;
        start_draw();
    }

    if (S->busy) {
        uint32_t el = now - S->anim_start_ms;
        bool more;
        switch (S->mode) {
        case MODE_COIN:
            more = coin_frame((float)el / COIN_MS);
            break;
        case MODE_WHEEL:
            more = wheel_frame((float)el / SPIN_MS, now);
            break;
        default:
            more = names_frame((float)el / (float)S->anim_ms, now);
            break;
        }
        if (!more) {
            end_draw();
            S->last_shake_ms = now;     /* the cooldown runs from the result */
        }
        return;         /* while it runs the accelerometer is not watched */
    }

    if (S->mode == MODE_NAMES) {
        names_check_file(now);
    }
    check_shake(now);
}

/* -------------------------------------------------------------------------- */
/* Controls                                                                    */

static void tab_cb(lv_event_t *e)
{
    int m = (int)(intptr_t)lv_event_get_user_data(e);
    if (S->busy || m == S->mode) {
        return;
    }
    set_mode(m);
    aos_hal_pref_set_i32("so_mode", m);
}

static void main_cb(lv_event_t *e)
{
    (void)e;
    start_draw();
}

static void side_cb(lv_event_t *e)
{
    int d = (int)(intptr_t)lv_event_get_user_data(e);
    if (S->busy) {
        return;
    }
    if (S->mode == MODE_WHEEL) {
        int n = S->slices + d;
        if (n < MIN_SLICES || n > MAX_SLICES) {
            return;
        }
        S->slices = n;
        S->wheel_hist_n = 0;
        aos_hal_pref_set_i32("so_slices", n);
        wheel_layout();
        refresh_info();
    } else if (S->mode == MODE_NAMES && list_count() > 1) {
        int n = (S->list_idx + d + list_count()) % list_count();
        aos_hal_pref_set_i32("so_list", n);
        names_select_list(n);
        refresh_info();
    }
}

static void norep_cb(lv_event_t *e)
{
    (void)e;
    if (S->busy) {
        return;
    }
    S->norep = !S->norep;
    aos_hal_pref_set_i32("so_norep", S->norep);
    if (S->norep && pool_empty(S->pool)) {
        S->pool = full_pool();
        pool_save();
    }
    names_refresh();
    refresh_info();
}

/* -------------------------------------------------------------------------- */
/* Construction                                                                */

static void build_coin(lv_obj_t *st)
{
    S->shadow = plain(st);
    lv_obj_set_style_radius(S->shadow, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(S->shadow, lv_color_hex(0x26262A), 0);
    lv_obj_set_style_bg_opa(S->shadow, LV_OPA_COVER, 0);

    S->coin = plain(st);
    lv_obj_set_style_radius(S->coin, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(S->coin, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(S->coin, 7, 0);
    lv_obj_set_style_border_opa(S->coin, LV_OPA_COVER, 0);
    lv_obj_add_flag(S->coin, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(S->coin, main_cb, LV_EVENT_CLICKED, NULL);

    S->coin_ring = plain(S->coin);
    lv_obj_set_size(S->coin_ring, COIN_D - 40, COIN_D - 40);
    lv_obj_center(S->coin_ring);
    lv_obj_set_style_radius(S->coin_ring, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(S->coin_ring, 2, 0);
    lv_obj_set_style_border_opa(S->coin_ring, LV_OPA_70, 0);

    S->coin_text = aos_label(S->coin, "", aos_font_title, AOS_C_TEXT);
    lv_obj_remove_flag(S->coin_text, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_center(S->coin_text);

    S->coin_face = -1;
    coin_paint_face(0, 1.0f);
    coin_place(1.0f, 0.0f);
}

static bool build_wheel(lv_obj_t *st)
{
    size_t px = (size_t)WHEEL_D * WHEEL_D;
    S->canvas_buf = so_alloc(px * 2);
    S->wheel_maps = so_alloc(px * 4);
    if (!S->canvas_buf || !S->wheel_maps) {
        return false;
    }
    sw_init(&S->wheel, WHEEL_D, S->wheel_maps);

    S->canvas = lv_canvas_create(st);
    lv_canvas_set_buffer(S->canvas, S->canvas_buf, WHEEL_D, WHEEL_D, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(S->canvas, WHEEL_X, WHEEL_Y - STAGE_Y);
    lv_obj_add_flag(S->canvas, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(S->canvas, main_cb, LV_EVENT_CLICKED, NULL);

    for (int i = 0; i < MAX_SLICES; i++) {
        S->slice_lbl[i] = aos_label_boxed(st, "", aos_font_title, lv_color_hex(0x000000), 44, 34);
        lv_obj_remove_flag(S->slice_lbl[i], LV_OBJ_FLAG_CLICKABLE);
    }

    S->needle = lv_line_create(st);
    lv_obj_set_style_line_width(S->needle, NEEDLE_W, 0);
    lv_obj_set_style_line_color(S->needle, AOS_C_TEXT, 0);
    lv_obj_set_style_line_rounded(S->needle, true, 0);
    lv_obj_remove_flag(S->needle, LV_OBJ_FLAG_CLICKABLE);

    S->hub = plain(st);
    lv_obj_set_size(S->hub, HUB_D, HUB_D);
    lv_obj_set_pos(S->hub, WHEEL_X + (WHEEL_D - HUB_D) / 2, WHEEL_Y - STAGE_Y + (WHEEL_D - HUB_D) / 2);
    lv_obj_set_style_radius(S->hub, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(S->hub, AOS_C_TEXT, 0);
    lv_obj_set_style_bg_opa(S->hub, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(S->hub, 6, 0);
    lv_obj_set_style_border_color(S->hub, lv_color_hex(0x2C2C2E), 0);
    lv_obj_set_style_border_opa(S->hub, LV_OPA_COVER, 0);

    wheel_layout();
    needle_place(S->needle_deg);
    return true;
}

static void build_names(lv_obj_t *st)
{
    S->lbl_list = aos_label_boxed(st, "", aos_font_body, AOS_C_DIM, SCR_W - 60, 26);
    lv_obj_set_pos(S->lbl_list, 30, 6);
    lv_label_set_long_mode(S->lbl_list, LV_LABEL_LONG_MODE_DOTS);

    S->lbl_name = aos_label_boxed(st, "", aos_font_huge, AOS_C_TEXT, NAME_BOX_W, NAME_BOX_H);
    lv_obj_set_pos(S->lbl_name, (SCR_W - NAME_BOX_W) / 2, NAME_BOX_Y);
    lv_label_set_long_mode(S->lbl_name, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(S->lbl_name, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_add_flag(S->lbl_name, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(S->lbl_name, main_cb, LV_EVENT_CLICKED, NULL);

    S->lbl_left_count = aos_label_boxed(st, "", aos_font_small, AOS_C_DIM, SCR_W, 22);
    lv_obj_set_pos(S->lbl_left_count, 0, 168);

    S->chip_norep = flat_button(st, (SCR_W - 248) / 2, 196, 248, 38, AOS_C_CARD2,
                                aos_font_small, "", norep_cb, NULL, &S->lbl_norep);

    S->lbl_empty = aos_label_boxed(st, "", aos_font_body, AOS_C_TEXT, SCR_W - 40, 200);
    lv_obj_set_pos(S->lbl_empty, 20, 30);
    lv_label_set_long_mode(S->lbl_empty, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(S->lbl_empty, LV_TEXT_ALIGN_CENTER, 0);

    S->name_shown = -1;
}

static void destroy(aos_app_t *self, void *inst);

static void *create(aos_app_t *self, lv_obj_t *root)
{
    (void)self;
    S = so_alloc(sizeof(so_t));
    if (!S) {
        return NULL;
    }
    S->lists = so_alloc(sizeof(sl_lists_t));
    if (!S->lists) {
        so_free(S);
        S = NULL;
        return NULL;
    }

    struct tm tm_now;
    aos_hal_time_now(&tm_now);
    S->rng = ((uint32_t)aos_hal_uptime_ms() * 2654435761u) ^
             (uint32_t)(tm_now.tm_sec + 60 * (tm_now.tm_min + 60 * tm_now.tm_hour)) ^ 0xA5A5F00Du;
    if (S->rng == 0) {
        S->rng = 1;
    }
    const char *seed = getenv("SORTEOS_SEED");     /* simulator only */
    if (seed) {
        S->rng = (uint32_t)strtoul(seed, NULL, 0) | 1u;
    }
    const char *data = aos_hal_path_data();
    snprintf(S->path, sizeof S->path, "%s/sorteos.txt", data ? data : ".");

    int32_t v = 0;
    S->mode   = (aos_hal_pref_get_i32("so_mode", &v) && v >= 0 && v < N_MODES) ? (int)v : MODE_COIN;
    S->slices = (aos_hal_pref_get_i32("so_slices", &v) && v >= MIN_SLICES && v <= MAX_SLICES) ? (int)v : 6;
    S->norep  = aos_hal_pref_get_i32("so_norep", &v) ? (v != 0) : false;
    const char *mode_env = getenv("SORTEOS_MODE");  /* simulator only */
    if (mode_env && atoi(mode_env) >= 0 && atoi(mode_env) < N_MODES) {
        S->mode = atoi(mode_env);
    }

    lv_obj_t *page = aos_page(root);

    static const char *const TAB_NAMES[N_MODES] = {
        N_("Moneda"), N_("Ruleta"), N_("Nombres"),
    };
    int32_t tx = (SCR_W - (N_MODES * TAB_W + (N_MODES - 1) * TAB_GAP)) / 2;
    for (int i = 0; i < N_MODES; i++) {
        S->tab[i] = flat_button(page, tx + i * (TAB_W + TAB_GAP), TAB_Y, TAB_W, TAB_H,
                                AOS_C_CARD, aos_font_body, _(TAB_NAMES[i]),
                                tab_cb, (void *)(intptr_t)i, NULL);
    }

    for (int i = 0; i < N_MODES; i++) {
        S->stage[i] = plain(page);
        lv_obj_set_pos(S->stage[i], 0, STAGE_Y);
        lv_obj_set_size(S->stage[i], SCR_W, STAGE_H);
    }
    /* The coin flies up over the tabs: its stage starts at the top of the
     * page. It is not clickable, so the tabs under it still get their
     * touches. */
    lv_obj_set_pos(S->stage[MODE_COIN], 0, COIN_STAGE_Y);
    lv_obj_set_size(S->stage[MODE_COIN], SCR_W, STAGE_Y + STAGE_H - COIN_STAGE_Y);
    S->needle_deg = 20.0f;
    build_coin(S->stage[MODE_COIN]);
    if (!build_wheel(S->stage[MODE_WHEEL])) {
        aos_hal_log("sorteos", "no memory for the wheel");
        destroy(self, S);
        return NULL;
    }
    build_names(S->stage[MODE_NAMES]);

    S->btn_left  = flat_button(page, SIDE_X, CTRL_Y, SIDE_W, CTRL_H, AOS_C_CARD,
                               aos_font_title, "-", side_cb, (void *)(intptr_t)-1, &S->lbl_left);
    S->btn_right = flat_button(page, SCR_W - SIDE_X - SIDE_W, CTRL_Y, SIDE_W, CTRL_H,
                               AOS_C_CARD, aos_font_title, "+", side_cb, (void *)(intptr_t)1,
                               &S->lbl_right);
    S->btn_main  = flat_button(page, MAIN_X, CTRL_Y, MAIN_W, CTRL_H, AOS_C_ACCENT,
                               aos_font_title, "", main_cb, NULL, &S->lbl_main);

    S->lbl_info = aos_label_boxed(page, "", aos_font_body, AOS_C_TEXT, SCR_W - 40, 26);
    lv_obj_set_pos(S->lbl_info, 20, INFO_Y);
    S->lbl_hint = aos_label_boxed(page, "", aos_font_small, AOS_C_DIM, SCR_W - 80, 22);
    lv_obj_set_pos(S->lbl_hint, 40, HINT_Y);
    lv_label_set_long_mode(S->lbl_hint, LV_LABEL_LONG_MODE_DOTS);

    names_load();
    set_mode(S->mode);

    uint32_t now = lv_tick_get();
    S->opened_ms       = now;
    S->last_imu_ms     = now;
    S->last_shake_ms   = now;
    S->file_checked_ms = now;
    S->timer = lv_timer_create(frame_cb, FRAME_MS, NULL);

    if (getenv("SORTEOS_AUTO")) {                   /* simulator only */
        S->pending_draw = true;
    }
    return S;
}

static void destroy(aos_app_t *self, void *inst)
{
    (void)inst;
    if (!S) {
        return;
    }
    if (S->timer) {
        lv_timer_delete(S->timer);
    }
    if (self && self->root) {
        lv_obj_clean(self->root);       /* before the canvas buffer goes */
    }
    so_free(S->canvas_buf);
    so_free(S->wheel_maps);
    so_free(S->lists);
    so_free(S);
    S = NULL;
}

/* The physical button draws. It runs from the HAL's task, so it only leaves a
 * note for the next frame. The long press stays the system's: the way out. */
static bool button(aos_app_t *self, void *inst, int action)
{
    (void)self;
    (void)inst;
    if (action == AOS_BUTTON_CLICK && S) {
        S->pending_draw = true;
        return true;
    }
    return false;
}

/* The icon: a wheel of four colours with its needle. The colours are a ring
 * of four separate arcs and not four pie slices: the firmware draws AIC arcs
 * with rounded ends, and slices as wide as the radius melt into each other. */
static const uint8_t SORTEOS_ICON[] = {
    AIC_HEADER,
    AIC_ARC(AIC_CENTER, 0, 0, 66, 0, 12, 0, 360,  24,  66, 270, AIC_C_BG, 0, AIC_C_RED, 255),
    AIC_ARC(AIC_CENTER, 0, 0, 66, 0, 12, 0, 360, 114, 156, 270, AIC_C_BG, 0, AIC_C_YELLOW, 255),
    AIC_ARC(AIC_CENTER, 0, 0, 66, 0, 12, 0, 360, 204, 246, 270, AIC_C_BG, 0, AIC_C_GREEN, 255),
    AIC_ARC(AIC_CENTER, 0, 0, 66, 0, 12, 0, 360, 294, 336, 270, AIC_C_BG, 0, AIC_C_TEAL, 255),
    AIC_HAND(AIC_DIV(13), 23, 1350, AIC_C_TEXT),
    AIC_RECT(AIC_CENTER, 0, 0, 15, 15, AIC_CIRCLE, AIC_C_TEXT, 255),
    AIC_END
};

static bool sorteos_init(aos_app_t *app)
{
    app->desc.id       = "demo.sorteos";
    app->desc.name     = "Sorteos";
    app->desc.icon     = "?";
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = 0x3A2C5E;
    app->desc.color_b  = 0x14101E;
    app->desc.order    = 76;
    aos_icon_set_ops(app, SORTEOS_ICON, sizeof SORTEOS_ICON);

    app->create  = create;
    app->destroy = destroy;
    app->button  = button;
    return true;
}

AOS_APP_ENTRY(sorteos_init);
