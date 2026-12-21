/*
 * AmoledOS - LCD: a liquid-crystal digital watch of the eighties.
 *
 * The screen is a reflective LCD in a resin case: a grey-green glass where
 * every segment that is off still shows faintly (its "ghost", the thing that
 * makes an LCD look like one), and the lit ones are dark, slanted, with the
 * shadow they cast on the reflector behind. On it:
 *
 *   - the time in big seven-segment digits, the seconds smaller beside them;
 *   - the day of the week in two fourteen-segment letters and the date in
 *     small digits;
 *   - indicators: the alarm (any alarm of the Alarm app on), the hourly
 *     chime, Bluetooth connected, and the battery in three bars;
 *   - AM and PM, in 12-hour mode.
 *
 * The case around it is printed with its own design (AMOLED-OS, WATER
 * RESIST and the names of the four "buttons"), which are four zones of the
 * screen:
 *
 *   LIGHT (anywhere else)    lights the glass for three seconds, an even
 *                            blue-green like an electroluminescent panel;
 *   MODE (bottom left)       time -> date -> chronograph -> time;
 *   START/STOP (bottom right) runs and stops the chronograph;
 *   ADJUST (top right)       sets the chronograph to zero (stopped), and in
 *                            the time mode turns the hourly chime on and off.
 *
 * The chronograph keeps running under an app, in the other modes and across
 * a restart (the NVS, as face_crono does it). The mode and the chime are in
 * the NVS too.
 *
 * Drawing, at full resolution, in PSRAM: the case, the glass and every
 * segment's ghost are drawn once into a background buffer; a change copies
 * the background into the canvas over the boxes of the elements that
 * changed (a digit, an indicator) and draws their lit segments over it,
 * shadow first. Only those rows are presented: straight to the panel when
 * nothing is over the face, through LVGL otherwise. Between seconds nothing
 * is drawn; the seconds are two small boxes; the chronograph running is
 * the two hundredths' digits, 25 times a second.
 *
 * Dimmed: no glass, no case, only the hour and the minutes in grey
 * segments on black.
 *
 * Settings: face_lcd.cfg beside the face, key=value lines written by its
 * page in the portal (color, h24, segundos, bisel). Read when the face is
 * made, when the screen lights, and every 10 s while it is lit.
 */
#include "aos_watchface.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_hal.h"

#ifndef AOS_SIM_BUILTIN
#include "esp_heap_caps.h"
#endif

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* The Alarm app's slots (aos_apps.h, which a module's build does not see). */
#define LCD_ALARMS  6
bool aos_alarm_get(int index, int *minute_of_day, bool *enabled, int *days);

#define FACE_ID     "face.lcd"
#define CFG_FILE    "face_lcd.cfg"
#define PREF_MODE   "lcd_mode"
#define PREF_CHIME  "lcd_chime"
#define PREF_CHRONO "lcd_st"            /* run,acc_ms,start_epoch,start_uptime */
#define FRAME_MS    40

#define W           368
#define H           448
#define STRIP       20                  /* rows the panel takes at a time */
#define MAXDIRTY    24
#define MAXSEG      200
#define MAXP        8
#define SLANT       0.085f              /* the digits lean forward ~5 degrees */
#define LIGHT_MS    3000
#define DAY_MS      86400000u

/* The case and the window, with the bezel */
#define WIN_X0      18
#define WIN_Y0      94
#define WIN_X1      350
#define WIN_Y1      324
#define WIN_R       9
#define FRAME_COL   0x050506
#define RING_COL    0x34363A

/* The touch zones, in screen pixels, the same with and without the bezel */
#define Z_LEFT      150
#define Z_RIGHT     218
#define Z_BOTTOM    290
#define Z_TOP       140

typedef struct {
    int16_t x0, y0, x1, y1;             /* x1, y1 exclusive */
} rect_t;

static const rect_t SCREEN = { 0, 0, W, H };

/* -------------------------------------------------------------------------- */
/* What is on the glass                                                       */
/* -------------------------------------------------------------------------- */

enum {
    E_H1, E_H2, E_COL, E_M1, E_M2,      /* the big digits and their colon */
    E_S1, E_S2,                         /* the small ones beside them      */
    E_AM, E_PM,
    E_A1, E_A2,                         /* two fourteen-segment letters    */
    E_D1, E_D2, E_DSEP, E_D3, E_D4,     /* the small digits of row two     */
    E_ALM, E_CHM, E_BT, E_BAT,          /* the indicators                  */
    NE
};

/* the colon's (and the small separator's) parts */
#define SEP_UP      0x01
#define SEP_LOW     0x02
#define SEP_DASH    0x04
#define SEP_DOT     0x08
#define SEP_COLON   (SEP_UP | SEP_LOW)

enum { MODE_TIME, MODE_DATE, MODE_CHRONO, N_MODES };

/* seven segments: a b c d e f g = bits 0..6 */
static const uint8_t DIG7[10] = { 0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F };

/* fourteen: a b c d e f g1 g2, then the upper-left diagonal, the upper
 * centre bar, the upper-right diagonal, the lower-left diagonal, the lower
 * centre bar and the lower-right diagonal (bits 8..13) */
static const uint16_t ALPHA14[26] = {
    0x00F7, 0x128F, 0x0039, 0x120F, 0x0079, 0x0071, 0x00BD, 0x00F6, 0x1209,
    0x001E, 0x2470, 0x0038, 0x0536, 0x2136, 0x003F, 0x00F3, 0x203F, 0x20F3,
    0x00ED, 0x1201, 0x003E, 0x0C30, 0x2836, 0x2D00, 0x1500, 0x0C09,
};

/* The day of the week in two letters, 0 = Sunday. Spanish is the source;
 * the catalogues give MO TU WE... and MO DI MI... */
static const char *const DAYS[7] = {
    N_("DO"), N_("LU"), N_("MA"), N_("MI"), N_("JU"), N_("VI"), N_("SA"),
};

/* -------------------------------------------------------------------------- */
/* Colours                                                                    */
/* -------------------------------------------------------------------------- */

typedef struct {
    const char *key;
    uint32_t top, bot, ink;             /* the glass by day                 */
    uint8_t  ghost, shadow;             /* the ink's share for each, of 255 */
    uint32_t ltop, lbot, link;          /* with the light on                */
    uint8_t  lghost, lshadow;
} pal_t;

static const pal_t PALS[] = {
    { "clasico",  0xBAC4A9, 0x9EA98D, 0x151B12, 20, 50,
                  0x8CF0DC, 0x58CDBA, 0x0B2522, 22, 44 },
    { "negativo", 0x101312, 0x070908, 0xD6E6DA, 17, 0,
                  0x0B1714, 0x060D0B, 0x86FFE6, 22, 0 },
    { "ambar",    0xEDB862, 0xD3963A, 0x2A1706, 22, 54,
                  0xFFE3A6, 0xFFC864, 0x2A1706, 22, 46 },
    { "azul",     0x9DC0E6, 0x6F98C9, 0x0A1631, 22, 54,
                  0xCDF2FF, 0x96D6F4, 0x08142C, 22, 44 },
};
#define N_PALS      (int)(sizeof(PALS) / sizeof(PALS[0]))
#define AOD_INK     0x7C7C7C

/* -------------------------------------------------------------------------- */
/* The face                                                                   */
/* -------------------------------------------------------------------------- */

typedef struct {
    uint8_t e, bit, n;
    rect_t  bb;
    float   x[MAXP], y[MAXP];
} seg_t;

typedef struct {
    int16_t  x, y, w, h;
    uint8_t *a;
} mask_t;

enum { MK_AM, MK_PM, MK_LIGHT, MK_ADJUST, MK_MODE, MK_SS, N_MASKS };

typedef struct {
    int  pal;
    bool h24, secs, bezel;
} cfg_t;

typedef struct {
    lv_obj_t  *root, *canvas;
    uint16_t  *big, *bg;
    uint16_t  *strip[2];
    int        flip;
    bool       no_blit;
    lv_area_t  dirty[MAXDIRTY];
    int        ndirty;

    /* the glass's layout */
    seg_t     *segs;
    int        nseg;
    mask_t     mk[N_MASKS];
    rect_t     ebb[NE];
    rect_t     lcd;
    float      lcd_r, sc, ox, oy, sdx, sdy;
    uint16_t   st[NE];
    bool       drawn;

    int        mode;
    bool       aod, lit;
    uint32_t   light_until;
    bool       chime, alarm, bt;
    int        batt;
    int        chimed_hour;
    uint32_t   status_ms, alarm_ms;

    bool       run;                     /* the chronograph */
    uint32_t   acc_ms, t0_up;

    cfg_t      cfg;
    char       cfg_sig[160];
    uint32_t   cfg_ms;

#ifdef AOS_SIM_BUILTIN
    int        sim_base;                /* LCD_HORA: seconds of the day */
    uint32_t   sim_t0;
    bool       sim_lit;
#endif
} lcd_t;

static inline uint32_t up_ms(void)
{
    return (uint32_t)aos_hal_uptime_ms();
}

/* by hand: the firmware does not lend fminf and fmaxf */
static inline float minf(float a, float b) { return a < b ? a : b; }
static inline float maxf(float a, float b) { return a > b ? a : b; }
static inline int imin(int a, int b) { return a < b ? a : b; }
static inline int imax(int a, int b) { return a > b ? a : b; }

static rect_t r_and(rect_t a, rect_t b)
{
    rect_t r = { (int16_t)imax(a.x0, b.x0), (int16_t)imax(a.y0, b.y0),
                 (int16_t)imin(a.x1, b.x1), (int16_t)imin(a.y1, b.y1) };
    if (r.x1 < r.x0) r.x1 = r.x0;
    if (r.y1 < r.y0) r.y1 = r.y0;
    return r;
}

static bool r_empty(rect_t r)
{
    return r.x1 <= r.x0 || r.y1 <= r.y0;
}

static rect_t r_or(rect_t a, rect_t b)
{
    if (r_empty(a)) return b;
    if (r_empty(b)) return a;
    rect_t r = { (int16_t)imin(a.x0, b.x0), (int16_t)imin(a.y0, b.y0),
                 (int16_t)imax(a.x1, b.x1), (int16_t)imax(a.y1, b.y1) };
    return r;
}

/* -------------------------------------------------------------------------- */
/* Pixels                                                                     */
/* -------------------------------------------------------------------------- */

static inline uint16_t rgb565(uint32_t c)
{
    return (uint16_t)(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F));
}

/* a over b by t of 256 */
static inline uint16_t mix565(uint16_t b, uint16_t a, uint32_t t)
{
    if (t >= 256) return a;
    uint32_t rb = b >> 11, gb = (b >> 5) & 63, bb = b & 31;
    uint32_t ra = a >> 11, ga = (a >> 5) & 63, ba = a & 31;
    uint32_t r = rb + (((int32_t)(ra - rb) * (int32_t)t) >> 8);
    uint32_t g = gb + (((int32_t)(ga - gb) * (int32_t)t) >> 8);
    uint32_t bl = bb + (((int32_t)(ba - bb) * (int32_t)t) >> 8);
    return (uint16_t)((r << 11) | (g << 5) | bl);
}

/* 8-bit channels to RGB565 with a 4x4 ordered dither, for the gradients */
static const uint8_t BAYER[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };

static inline uint16_t dither565(float r, float g, float b, int x, int y)
{
    float d = (BAYER[(y & 3) * 4 + (x & 3)] + 0.5f) / 16.0f;
    int ri = (int)(r * 31.0f / 255.0f + d);
    int gi = (int)(g * 63.0f / 255.0f + d);
    int bi = (int)(b * 31.0f / 255.0f + d);
    ri = ri < 0 ? 0 : ri > 31 ? 31 : ri;
    gi = gi < 0 ? 0 : gi > 63 ? 63 : gi;
    bi = bi < 0 ? 0 : bi > 31 ? 31 : bi;
    return (uint16_t)((ri << 11) | (gi << 5) | bi);
}

#define CH_R(c) ((float)(((c) >> 16) & 0xFF))
#define CH_G(c) ((float)(((c) >> 8) & 0xFF))
#define CH_B(c) ((float)((c) & 0xFF))

/* A convex polygon with soft edges: the coverage of a pixel is its signed
 * distance to the nearest edge, plus a half. Moved by (dx, dy). */
static void fill_poly(uint16_t *buf, const float *px, const float *py, int n,
                      float dx, float dy, uint16_t col, uint32_t alpha, rect_t clip)
{
    float minx = 1e9f, miny = 1e9f, maxx = -1e9f, maxy = -1e9f, area = 0;
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        minx = minf(minx, px[i]);
        maxx = maxf(maxx, px[i]);
        miny = minf(miny, py[i]);
        maxy = maxf(maxy, py[i]);
        area += px[i] * py[j] - px[j] * py[i];
    }
    rect_t r = { (int16_t)floorf(minx + dx - 1), (int16_t)floorf(miny + dy - 1),
                 (int16_t)ceilf(maxx + dx + 1), (int16_t)ceilf(maxy + dy + 1) };
    r = r_and(r, clip);
    if (r_empty(r)) {
        return;
    }
    float ex[MAXP], ey[MAXP], ec[MAXP];
    float sgn = area >= 0 ? 1.0f : -1.0f;
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        float ax = px[i] + dx, ay = py[i] + dy;
        float vx = px[j] - px[i], vy = py[j] - py[i];
        float len = sqrtf(vx * vx + vy * vy);
        if (len < 1e-4f) {
            ex[i] = ey[i] = 0;
            ec[i] = 1e6f;
            continue;
        }
        ex[i] = -vy / len * sgn;
        ey[i] = vx / len * sgn;
        ec[i] = -(ex[i] * ax + ey[i] * ay);
    }
    for (int y = r.y0; y < r.y1; y++) {
        float fy = y + 0.5f;
        uint16_t *row = buf + y * W;
        for (int x = r.x0; x < r.x1; x++) {
            float fx = x + 0.5f, d = 1e9f;
            for (int i = 0; i < n; i++) {
                float e = ex[i] * fx + ey[i] * fy + ec[i];
                if (e < d) {
                    d = e;
                    if (d <= -0.5f) break;
                }
            }
            if (d <= -0.5f) {
                continue;
            }
            uint32_t a = d >= 0.5f ? alpha : (uint32_t)((d + 0.5f) * alpha);
            row[x] = mix565(row[x], col, a);
        }
    }
}

static float rrect_sdf(float px, float py, rect_t r, float rad)
{
    float cx = (r.x0 + r.x1) * 0.5f, cy = (r.y0 + r.y1) * 0.5f;
    float hx = (r.x1 - r.x0) * 0.5f - rad, hy = (r.y1 - r.y0) * 0.5f - rad;
    float qx = fabsf(px - cx) - hx, qy = fabsf(py - cy) - hy;
    float ox = maxf(qx, 0), oy = maxf(qy, 0);
    return sqrtf(ox * ox + oy * oy) + minf(maxf(qx, qy), 0) - rad;
}

static void fill_rrect(uint16_t *buf, rect_t r, float rad, uint16_t col)
{
    rect_t c = r_and(r, SCREEN);
    for (int y = c.y0; y < c.y1; y++) {
        for (int x = c.x0; x < c.x1; x++) {
            float d = 0.5f - rrect_sdf(x + 0.5f, y + 0.5f, r, rad);
            if (d <= 0) continue;
            buf[y * W + x] = mix565(buf[y * W + x], col, d >= 1 ? 256 : (uint32_t)(d * 256));
        }
    }
}

/* -------------------------------------------------------------------------- */
/* Text: LVGL draws it once into an alpha buffer, we place it                 */
/* -------------------------------------------------------------------------- */

#define SCR_W 300
#define SCR_H 44

typedef struct {
    lv_obj_t      *canvas;
    lv_draw_buf_t *buf;
    int            tw, th;
} scratch_t;

static bool scratch_open(scratch_t *s, lv_obj_t *parent)
{
    s->buf = lv_draw_buf_create(SCR_W, SCR_H, LV_COLOR_FORMAT_ARGB8888, 0);
    if (!s->buf) {
        return false;
    }
    s->canvas = lv_canvas_create(parent);
    lv_obj_add_flag(s->canvas, LV_OBJ_FLAG_HIDDEN);
    lv_canvas_set_draw_buf(s->canvas, s->buf);
    return true;
}

static void scratch_close(scratch_t *s)
{
    if (s->canvas) {
        lv_obj_delete(s->canvas);
    }
    if (s->buf) {
        lv_draw_buf_destroy(s->buf);
    }
    s->canvas = NULL;
    s->buf = NULL;
}

static bool text_raster(scratch_t *s, const char *str, const lv_font_t *font, int ls)
{
    if (!s->buf || !str || !*str) {
        return false;
    }
    lv_point_t size;
    lv_text_get_size(&size, str, font, ls, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    s->tw = imin(SCR_W, size.x + 4);
    s->th = imin(SCR_H, size.y + 2);
    for (int y = 0; y < s->th; y++) {
        memset(s->buf->data + y * s->buf->header.stride, 0, (size_t)s->tw * 4);
    }
    lv_layer_t layer;
    lv_canvas_init_layer(s->canvas, &layer);
    lv_draw_label_dsc_t dsc;
    lv_draw_label_dsc_init(&dsc);
    dsc.font = font;
    dsc.color = lv_color_hex(0xFFFFFF);
    dsc.text = str;
    dsc.letter_space = ls;
    lv_area_t area = { 2, 1, s->tw - 1, s->th - 1 };
    lv_draw_label(&layer, &dsc, &area);
    lv_canvas_finish_layer(s->canvas, &layer);
    return true;
}

/* The rastered text's alpha at (u, v), bilinear */
static float text_alpha(const scratch_t *s, float u, float v)
{
    const uint8_t *src = s->buf->data;
    uint32_t stride = s->buf->header.stride;
    int u0 = (int)floorf(u), v0 = (int)floorf(v);
    float fu = u - u0, fv = v - v0, acc = 0;
    for (int j = 0; j < 2; j++) {
        int yy = v0 + j;
        if (yy < 0 || yy >= s->th) continue;
        float wy = j ? fv : 1 - fv;
        for (int i = 0; i < 2; i++) {
            int xx = u0 + i;
            if (xx < 0 || xx >= s->tw) continue;
            acc += (i ? fu : 1 - fu) * wy * src[yy * stride + xx * 4 + 3];
        }
    }
    return acc;
}

/* The width the rastered text takes at 'scale' (the box, not the ink) */
static float text_w(const scratch_t *s, float scale)
{
    return (s->tw - 4) * scale;
}

/* Puts the rastered text with its box's top left at (x, y), scaled and
 * leaning by 'shear' (pixels right per pixel up), over 'buf'. */
static void text_put(uint16_t *buf, const scratch_t *s, float x, float y, float scale,
                     float shear, uint16_t col, uint32_t alpha)
{
    float w = s->tw * scale + s->th * scale * shear, h = s->th * scale;
    rect_t r = { (int16_t)floorf(x - 2), (int16_t)floorf(y - 1),
                 (int16_t)ceilf(x + w + 2), (int16_t)ceilf(y + h + 1) };
    r = r_and(r, SCREEN);
    float inv = 1.0f / scale;
    for (int py = r.y0; py < r.y1; py++) {
        float v = (py + 0.5f - y) * inv - 0.5f;
        float lean = (h - (py + 0.5f - y)) * shear;
        for (int px = r.x0; px < r.x1; px++) {
            float u = (px + 0.5f - x - lean) * inv - 0.5f;
            if (u < -1 || v < -1 || u >= s->tw || v >= s->th) continue;
            float a = text_alpha(s, u, v);
            if (a < 1) continue;
            uint32_t t = (uint32_t)(a > 255 ? 255 : a) * alpha / 255;
            buf[py * W + px] = mix565(buf[py * W + px], col, t);
        }
    }
}

/* The same into an alpha mask of its own, to paint later in any colour */
static void text_mask(mask_t *m, const scratch_t *s, float x, float y, float scale)
{
    free(m->a);
    m->a = NULL;
    m->x = (int16_t)floorf(x);
    m->y = (int16_t)floorf(y);
    m->w = (int16_t)ceilf(s->tw * scale) + 2;
    m->h = (int16_t)ceilf(s->th * scale) + 2;
    m->a = calloc((size_t)m->w * m->h, 1);
    if (!m->a) {
        return;
    }
    float inv = 1.0f / scale;
    for (int j = 0; j < m->h; j++) {
        float v = (m->y + j + 0.5f - y) * inv - 0.5f;
        for (int i = 0; i < m->w; i++) {
            float u = (m->x + i + 0.5f - x) * inv - 0.5f;
            if (u < -1 || v < -1 || u >= s->tw || v >= s->th) continue;
            float a = text_alpha(s, u, v);
            m->a[j * m->w + i] = (uint8_t)(a > 255 ? 255 : a);
        }
    }
}

static void mask_paint(uint16_t *buf, const mask_t *m, int dx, int dy, uint16_t col,
                       uint32_t alpha, rect_t clip)
{
    if (!m->a) {
        return;
    }
    rect_t r = { (int16_t)(m->x + dx), (int16_t)(m->y + dy),
                 (int16_t)(m->x + dx + m->w), (int16_t)(m->y + dy + m->h) };
    r = r_and(r_and(r, clip), SCREEN);
    for (int y = r.y0; y < r.y1; y++) {
        const uint8_t *a = m->a + (y - m->y - dy) * m->w - m->x - dx;
        for (int x = r.x0; x < r.x1; x++) {
            if (a[x]) {
                buf[y * W + x] = mix565(buf[y * W + x], col, a[x] * alpha / 255);
            }
        }
    }
}

static rect_t mask_rect(const mask_t *m)
{
    rect_t r = { m->x, m->y, (int16_t)(m->x + m->w), (int16_t)(m->y + m->h) };
    return m->a ? r : (rect_t){ 0, 0, 0, 0 };
}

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

static int pal_by_key(const char *v)
{
    for (int i = 0; i < N_PALS; i++) {
        if (strcmp(v, PALS[i].key) == 0) {
            return i;
        }
    }
    return 0;
}

/* Returns whether the file differs from the one read last time. */
static bool cfg_load(lcd_t *g)
{
    char path[128], txt[160];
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
    c->pal = 0;
    c->h24 = true;
    c->secs = true;
    c->bezel = true;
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
                c->pal = pal_by_key(v);
            } else if (strcmp(k, "h24") == 0) {
                c->h24 = atoi(v) != 0;
            } else if (strcmp(k, "segundos") == 0) {
                c->secs = atoi(v) != 0;
            } else if (strcmp(k, "bisel") == 0) {
                c->bezel = atoi(v) != 0;
            }
        }
        line = next;
    }
#ifdef AOS_SIM_BUILTIN
    /* development switches: getenv() is always NULL on the board */
    const char *e;
    if ((e = getenv("LCD_COLOR"))) c->pal = pal_by_key(e);
    if ((e = getenv("LCD_H24"))) c->h24 = atoi(e) != 0;
    if ((e = getenv("LCD_SEGUNDOS"))) c->secs = atoi(e) != 0;
    if ((e = getenv("LCD_BISEL"))) c->bezel = atoi(e) != 0;
#endif
    return true;
}

/* -------------------------------------------------------------------------- */
/* The chronograph, kept in the NVS                                           */
/* -------------------------------------------------------------------------- */

/* "run,acc_ms,start_epoch,start_uptime": the start is kept twice, by the
 * uptime, exact within this boot, and by the clock, to go on across a
 * restart (as face_crono does). */
static void chrono_save(const lcd_t *g)
{
    char s[64];
    int32_t ep = 0;
    if (aos_hal_time_is_valid()) {
        ep = (int32_t)time(NULL) - (int32_t)((up_ms() - g->t0_up) / 1000);
    }
    snprintf(s, sizeof(s), "%d,%u,%ld,%u", g->run ? 1 : 0, (unsigned)g->acc_ms,
             (long)ep, (unsigned)g->t0_up);
    aos_hal_pref_set_str(PREF_CHRONO, s);
}

static void chrono_load(lcd_t *g)
{
    char s[64] = "";
    g->run = false;
    g->acc_ms = 0;
    if (!aos_hal_pref_get_str(PREF_CHRONO, s, sizeof(s))) {
        return;
    }
    int run = 0;
    unsigned acc = 0, up0 = 0;
    long ep0 = 0;
    if (sscanf(s, "%d,%u,%ld,%u", &run, &acc, &ep0, &up0) != 4) {
        return;
    }
    g->acc_ms = acc % DAY_MS;
    g->run = run != 0;
    if (!g->run) {
        return;
    }
    uint32_t now_up = up_ms();
    int32_t by_clock = (int32_t)time(NULL) - (int32_t)ep0;
    int32_t d_up = (int32_t)(now_up - up0);
    bool clock = ep0 != 0 && aos_hal_time_is_valid();
    bool same_boot = clock ? d_up >= 0 && abs(by_clock - d_up / 1000) <= 3
                           : now_up >= up0;
    if (same_boot) {
        g->t0_up = up0;
        return;
    }
    if (!clock || by_clock < 0) {
        g->run = false;                 /* a restart with no clock to time it by */
    } else {
        g->t0_up = now_up - (uint32_t)by_clock % (DAY_MS / 1000) * 1000;
    }
    chrono_save(g);
}

static uint32_t chrono_ms(const lcd_t *g)
{
    uint32_t ms = g->acc_ms + (g->run ? up_ms() - g->t0_up : 0);
    return ms % DAY_MS;
}

/* -------------------------------------------------------------------------- */
/* The glass's layout                                                         */
/* -------------------------------------------------------------------------- */

/*
 * Everything on the glass is laid out in a design space of 332 x 230 (the
 * window with the bezel), then placed on the screen by the layout: as it is
 * in the window, or a little larger and spread over the whole screen
 * without the bezel. Rows: the indicators (y 9..31), the day and the date
 * (40..76), the time (90..214).
 */
#define ROW_IND     0
#define ROW_B       1
#define ROW_MAIN    2

typedef struct {
    lcd_t *g;
    float  shift[3];
} lay_t;

static void lay_pt(const lay_t *L, int row, float x, float y, float base, bool slant,
                   float *ox, float *oy)
{
    lcd_t *g = L->g;
    float yy = y + L->shift[row];
    float xx = x + (slant ? (base - y) * SLANT : 0);
    *ox = g->ox + g->sc * xx;
    *oy = g->oy + g->sc * yy;
}

/* A polygon of element e, bit 'bit', from points relative to (x0, y0). */
static void lay_poly(const lay_t *L, int e, int bit, int row, float x0, float y0, float base,
                     bool slant, const float *xs, const float *ys, int n)
{
    lcd_t *g = L->g;
    if (g->nseg >= MAXSEG || n > MAXP) {
        return;
    }
    seg_t *s = &g->segs[g->nseg++];
    s->e = (uint8_t)e;
    s->bit = (uint8_t)bit;
    s->n = (uint8_t)n;
    float minx = 1e9f, miny = 1e9f, maxx = -1e9f, maxy = -1e9f;
    for (int i = 0; i < n; i++) {
        lay_pt(L, row, x0 + xs[i], y0 + ys[i], base, slant, &s->x[i], &s->y[i]);
        minx = minf(minx, s->x[i]);
        maxx = maxf(maxx, s->x[i]);
        miny = minf(miny, s->y[i]);
        maxy = maxf(maxy, s->y[i]);
    }
    s->bb = (rect_t){ (int16_t)floorf(minx - 1), (int16_t)floorf(miny - 1),
                      (int16_t)ceilf(maxx + 1), (int16_t)ceilf(maxy + 1) };
}

/* A bar between two points with pointed ends, half-width r */
static void lay_bar(const lay_t *L, int e, int bit, int row, float x0, float y0, float base,
                    bool slant, float ax, float ay, float bx, float by, float r)
{
    float dx = bx - ax, dy = by - ay, len = sqrtf(dx * dx + dy * dy);
    if (len < 1e-3f) {
        return;
    }
    float ux = dx / len, uy = dy / len, nx = -uy, ny = ux;
    float k = minf(r, len * 0.5f);
    float xs[6] = { ax, ax + ux * k + nx * r, bx - ux * k + nx * r, bx,
                    bx - ux * k - nx * r, ax + ux * k - nx * r };
    float ys[6] = { ay, ay + uy * k + ny * r, by - uy * k + ny * r, by,
                    by - uy * k - ny * r, ay + uy * k - ny * r };
    lay_poly(L, e, bit, row, x0, y0, base, slant, xs, ys, 6);
}

static void lay_box(const lay_t *L, int e, int bit, int row, float x0, float y0, float base,
                    bool slant, float ax, float ay, float bx, float by)
{
    float xs[4] = { ax, bx, bx, ax }, ys[4] = { ay, ay, by, by };
    lay_poly(L, e, bit, row, x0, y0, base, slant, xs, ys, 4);
}

/* A seven- or fourteen-segment cell, w x h, stroke t, gap s, at (x0, y0). */
static void lay_cell(const lay_t *L, int e, int row, float x0, float y0, float w, float h,
                     float t, float s, bool fourteen)
{
    float m = h / 2, ht = t / 2, base = y0 + h;
#define P(...) { __VA_ARGS__ }
    const float ax[] = P(s, w - s, w - t - s, t + s),      ay[] = P(0, 0, t, t);
    const float bx[] = P(w, w, w - ht, w - t, w - t),      by[] = P(s, m - s, m - s, m - ht - s, t + s);
    const float cx[] = P(w, w, w - t, w - t, w - ht),      cy[] = P(m + s, h - s, h - t - s, m + ht + s, m + s);
    const float dx[] = P(t + s, w - t - s, w - s, s),      dy[] = P(h - t, h - t, h, h);
    const float ex[] = P(0, ht, t, t, 0),                  ey[] = P(m + s, m + s, m + ht + s, h - t - s, h - s);
    const float fx[] = P(0, t, t, ht, 0),                  fy[] = P(s, t + s, m - ht - s, m - s, m - s);
#undef P
    lay_poly(L, e, 0, row, x0, y0, base, true, ax, ay, 4);
    lay_poly(L, e, 1, row, x0, y0, base, true, bx, by, 5);
    lay_poly(L, e, 2, row, x0, y0, base, true, cx, cy, 5);
    lay_poly(L, e, 3, row, x0, y0, base, true, dx, dy, 4);
    lay_poly(L, e, 4, row, x0, y0, base, true, ex, ey, 5);
    lay_poly(L, e, 5, row, x0, y0, base, true, fx, fy, 5);
    if (!fourteen) {
        lay_bar(L, e, 6, row, x0, y0, base, true, ht + s, m, w - ht - s, m, ht);
        return;
    }
    float c = w / 2, r = ht * 0.85f;
    lay_bar(L, e, 6, row, x0, y0, base, true, ht + s, m, c - s, m, ht);         /* g1 */
    lay_bar(L, e, 7, row, x0, y0, base, true, c + s, m, w - ht - s, m, ht);     /* g2 */
    float ix0 = t + s * 1.5f, iy0 = t + s * 1.5f;
    lay_bar(L, e, 8, row, x0, y0, base, true, ix0, iy0, c - r - s, m - ht - s, r);          /* \ up   */
    lay_bar(L, e, 9, row, x0, y0, base, true, c, t + s, c, m - ht - s, r);                  /* | up   */
    lay_bar(L, e, 10, row, x0, y0, base, true, w - ix0, iy0, c + r + s, m - ht - s, r);     /* / up   */
    lay_bar(L, e, 11, row, x0, y0, base, true, ix0, h - iy0, c - r - s, m + ht + s, r);     /* / down */
    lay_bar(L, e, 12, row, x0, y0, base, true, c, m + ht + s, c, h - t - s, r);             /* | down */
    lay_bar(L, e, 13, row, x0, y0, base, true, w - ix0, h - iy0, c + r + s, m + ht + s, r); /* \ down */
}

/* A colon / separator between digits: two dots, a dash and a low dot */
static void lay_sep(const lay_t *L, int e, int row, float cx, float y0, float h, float dot,
                    float dash_w, float dash_t)
{
    float base = y0 + h, d = dot / 2, cl = cx;
    lay_box(L, e, 0, row, 0, 0, base, true, cl - d, y0 + h * 0.3f - d, cl + d, y0 + h * 0.3f + d);
    lay_box(L, e, 1, row, 0, 0, base, true, cl - d, y0 + h * 0.7f - d, cl + d, y0 + h * 0.7f + d);
    lay_bar(L, e, 2, row, 0, 0, base, true, cx - dash_w / 2, y0 + h / 2, cx + dash_w / 2, y0 + h / 2,
            dash_t / 2);
    lay_box(L, e, 3, row, 0, 0, base, true, cl - d, base - dot, cl + d, base);
}

/* The indicators, upright, in the row y 9..31 */
static void lay_icons(const lay_t *L)
{
    const int R = ROW_IND;
    /* the alarm: a small alarm clock, its ring of eight bars */
    float cx = 25, cy = 21, rr = 7.2f;
    for (int i = 0; i < 8; i++) {
        float a0 = i * 0.785398f + 0.3927f, a1 = a0 + 0.785398f;
        lay_bar(L, E_ALM, 0, R, 0, 0, 0, false, cx + rr * cosf(a0), cy + rr * sinf(a0),
                cx + rr * cosf(a1), cy + rr * sinf(a1), 1.25f);
    }
    lay_bar(L, E_ALM, 0, R, 0, 0, 0, false, cx, cy + 0.6f, cx, cy - 4.6f, 1.0f);
    lay_bar(L, E_ALM, 0, R, 0, 0, 0, false, cx - 0.6f, cy, cx + 3.6f, cy, 1.0f);
    {
        const float bx[] = { 15.5f, 18.0f, 21.0f, 18.6f }, by[] = { 14.5f, 11.0f, 11.6f, 14.8f };
        const float bx2[] = { 34.5f, 32.0f, 29.0f, 31.4f };
        lay_poly(L, E_ALM, 0, R, 0, 0, 0, false, bx, by, 4);
        lay_poly(L, E_ALM, 0, R, 0, 0, 0, false, bx2, by, 4);
    }
    lay_bar(L, E_ALM, 0, R, 0, 0, 0, false, 20.5f, 27.0f, 18.5f, 30.5f, 1.0f);
    lay_bar(L, E_ALM, 0, R, 0, 0, 0, false, 29.5f, 27.0f, 31.5f, 30.5f, 1.0f);

    /* the hourly chime: a bell and its clapper */
    {
        const float xs[] = { 46.5f, 48.5f, 50.5f, 53.0f, 55.5f, 57.5f, 59.5f, 59.5f },
                    ys[] = { 26.0f, 16.5f, 13.0f, 11.6f, 13.0f, 16.5f, 26.0f, 26.0f };
        lay_poly(L, E_CHM, 0, R, 0, 0, 0, false, xs, ys, 7);
    }
    lay_bar(L, E_CHM, 0, R, 0, 0, 0, false, 44.0f, 27.4f, 62.0f, 27.4f, 1.4f);
    lay_box(L, E_CHM, 0, R, 0, 0, 0, false, 51.2f, 29.2f, 54.8f, 31.6f);
    lay_bar(L, E_CHM, 0, R, 0, 0, 0, false, 53.0f, 9.2f, 53.0f, 12.4f, 1.0f);

    /* Bluetooth: its rune */
    float bx = 276, top = 10, bot = 31, rw = 5.6f;
    lay_bar(L, E_BT, 0, R, 0, 0, 0, false, bx, top, bx, bot, 1.15f);
    lay_bar(L, E_BT, 0, R, 0, 0, 0, false, bx, top, bx + rw, top + 5.2f, 1.1f);
    lay_bar(L, E_BT, 0, R, 0, 0, 0, false, bx + rw, top + 5.2f, bx - rw, bot - 5.6f, 1.1f);
    lay_bar(L, E_BT, 0, R, 0, 0, 0, false, bx, bot, bx + rw, bot - 5.2f, 1.1f);
    lay_bar(L, E_BT, 0, R, 0, 0, 0, false, bx + rw, bot - 5.2f, bx - rw, top + 5.6f, 1.1f);

    /* the battery: the outline and the nub are bit 0, the bars 1..3 */
    float x0 = 289, x1 = 316, y0 = 13, y1 = 29, t = 2.0f;
    lay_box(L, E_BAT, 0, R, 0, 0, 0, false, x0, y0, x1, y0 + t);
    lay_box(L, E_BAT, 0, R, 0, 0, 0, false, x0, y1 - t, x1, y1);
    lay_box(L, E_BAT, 0, R, 0, 0, 0, false, x0, y0 + t + 0.6f, x0 + t, y1 - t - 0.6f);
    lay_box(L, E_BAT, 0, R, 0, 0, 0, false, x1 - t, y0 + t + 0.6f, x1, y1 - t - 0.6f);
    lay_box(L, E_BAT, 0, R, 0, 0, 0, false, x1 + 0.8f, y0 + 4.5f, x1 + 3.6f, y1 - 4.5f);
    float bw = (x1 - x0 - 2 * t - 4 * 1.6f) / 3;
    for (int i = 0; i < 3; i++) {
        float bx0 = x0 + t + 1.6f + i * (bw + 1.6f);
        lay_box(L, E_BAT, 1 + i, R, 0, 0, 0, false, bx0, y0 + t + 1.6f, bx0 + bw, y1 - t - 1.6f);
    }
}

static void layout(lcd_t *g, scratch_t *s)
{
    lay_t L = { .g = g };
    g->nseg = 0;
    if (g->cfg.bezel) {
        g->lcd = (rect_t){ WIN_X0, WIN_Y0, WIN_X1, WIN_Y1 };
        g->lcd_r = WIN_R;
        g->sc = 1.0f;
        g->ox = WIN_X0;
        g->oy = WIN_Y0;
    } else {
        /* the glass is the whole screen: a little larger, the rows apart */
        g->lcd = SCREEN;
        g->lcd_r = 0;
        g->sc = 1.08f;
        g->ox = (W - 332 * g->sc) / 2;
        g->oy = 96;
        L.shift[ROW_IND] = -40;
        L.shift[ROW_B] = -22;
    }
    g->sdx = 2.0f * g->sc;
    g->sdy = 2.6f * g->sc;

    /* the time: HH:MM and the seconds, all standing on y 214 */
    const float mt = 90, mh = 124, mw = 50, mtk = 10.5f, gap = 1.25f;
    lay_cell(&L, E_H1, ROW_MAIN, 12, mt, mw, mh, mtk, gap, false);
    lay_cell(&L, E_H2, ROW_MAIN, 69, mt, mw, mh, mtk, gap, false);
    lay_sep(&L, E_COL, ROW_MAIN, 130, mt, mh, 8.5f, 15, 8);
    lay_cell(&L, E_M1, ROW_MAIN, 141, mt, mw, mh, mtk, gap, false);
    lay_cell(&L, E_M2, ROW_MAIN, 198, mt, mw, mh, mtk, gap, false);
    const float sh = 62, sw = 26, st = 6.0f;
    lay_cell(&L, E_S1, ROW_MAIN, 260, mt + mh - sh, sw, sh, st, 1.0f, false);
    lay_cell(&L, E_S2, ROW_MAIN, 291, mt + mh - sh, sw, sh, st, 1.0f, false);

    /* the day in two letters and the date (or the time) in small digits */
    const float bt = 40, bh = 36;
    lay_cell(&L, E_A1, ROW_B, 12, bt, 23, bh, 4.2f, 0.9f, true);
    lay_cell(&L, E_A2, ROW_B, 41, bt, 23, bh, 4.2f, 0.9f, true);
    lay_cell(&L, E_D1, ROW_B, 206, bt, 20, bh, 4.4f, 0.9f, false);
    lay_cell(&L, E_D2, ROW_B, 232, bt, 20, bh, 4.4f, 0.9f, false);
    lay_sep(&L, E_DSEP, ROW_B, 261, bt, bh, 4.2f, 10, 4);
    lay_cell(&L, E_D3, ROW_B, 270, bt, 20, bh, 4.4f, 0.9f, false);
    lay_cell(&L, E_D4, ROW_B, 296, bt, 20, bh, 4.4f, 0.9f, false);

    lay_icons(&L);

    /* AM and PM above the seconds, printed shapes */
    float px, py;
    const float tsc = 0.72f * g->sc;
    if (text_raster(s, "AM", aos_font_small, 1)) {
        lay_pt(&L, ROW_MAIN, 268, 98, 0, false, &px, &py);
        text_mask(&g->mk[MK_AM], s, px, py, tsc);
    }
    if (text_raster(s, "PM", aos_font_small, 1)) {
        lay_pt(&L, ROW_MAIN, 268, 120, 0, false, &px, &py);
        text_mask(&g->mk[MK_PM], s, px, py, tsc);
    }
    /* without the bezel, the buttons' names are printed on the glass */
    for (int i = MK_LIGHT; i <= MK_SS; i++) {
        free(g->mk[i].a);
        g->mk[i].a = NULL;
    }
    if (!g->cfg.bezel) {
        static const char *const NAMES[4] = { "LIGHT", "ADJUST", "MODE", "START/STOP" };
        for (int i = 0; i < 4; i++) {
            if (!text_raster(s, NAMES[i], aos_font_small, 2)) continue;
            float scl = 0.78f, w = text_w(s, scl);
            float x = (i & 1) ? W - 30 - w : 30;
            float y = i < 2 ? 30 : 372;
            text_mask(&g->mk[MK_LIGHT + i], s, x, y, scl);
        }
    }

    /* each element's box: its segments, their shadows, a pixel round */
    for (int e = 0; e < NE; e++) {
        g->ebb[e] = (rect_t){ 0, 0, 0, 0 };
    }
    for (int i = 0; i < g->nseg; i++) {
        g->ebb[g->segs[i].e] = r_or(g->ebb[g->segs[i].e], g->segs[i].bb);
    }
    g->ebb[E_AM] = mask_rect(&g->mk[MK_AM]);
    g->ebb[E_PM] = mask_rect(&g->mk[MK_PM]);
    int ex = (int)ceilf(g->sdx) + 1, ey = (int)ceilf(g->sdy) + 1;
    for (int e = 0; e < NE; e++) {
        if (!r_empty(g->ebb[e])) {
            g->ebb[e].x1 += ex;
            g->ebb[e].y1 += ey;
            g->ebb[e] = r_and(g->ebb[e], SCREEN);
        }
    }
}

/* -------------------------------------------------------------------------- */
/* The background: the case, the glass and the ghosts                         */
/* -------------------------------------------------------------------------- */

static const pal_t *pal(const lcd_t *g)
{
    return &PALS[g->cfg.pal];
}

static void render_case(lcd_t *g, scratch_t *s)
{
    uint16_t *b = g->bg;
    if (!g->cfg.bezel) {
        return;                         /* the glass covers it all */
    }
    /* black resin, a soft sheen across the top */
    for (int y = 0; y < H; y++) {
        float t = (float)y / H;
        float v = 30 - 14 * t;
        float sheen = 9.0f * expf(-((y - 36) * (y - 36)) / 900.0f);
        for (int x = 0; x < W; x++) {
            float c = v + sheen * (1.0f - fabsf((float)x - 184.0f) / 260.0f);
            b[y * W + x] = dither565(c, c + 1, c + 3, x, y);
        }
    }
    /* the window: a light bevel line round a black frame */
    rect_t ring = { WIN_X0 - 6, WIN_Y0 - 6, WIN_X1 + 6, WIN_Y1 + 6 };
    rect_t frame = { WIN_X0 - 4, WIN_Y0 - 4, WIN_X1 + 4, WIN_Y1 + 4 };
    fill_rrect(b, ring, WIN_R + 6, rgb565(RING_COL));
    fill_rrect(b, frame, WIN_R + 4, rgb565(FRAME_COL));

    /* the print */
    const uint16_t white = rgb565(0xEDEDED), grey = rgb565(0xA9A9AB), orange = rgb565(0xE8672C);
    if (text_raster(s, "AMOLED-OS", aos_font_title, 3)) {
        float scl = 1.0f, w = text_w(s, scl) + s->th * 0.22f;
        text_put(b, s, (W - w) / 2, 22, scl, 0.22f, white, 255);
    }
    if (text_raster(s, "DIGITAL LCD-80", aos_font_small, 2)) {
        float scl = 0.66f, w = text_w(s, scl);
        text_put(b, s, (W - w) / 2, 60, scl, 0.0f, orange, 255);
    }
    if (text_raster(s, "LIGHT", aos_font_small, 2)) {
        text_put(b, s, 26, 70, 0.78f, 0, grey, 255);
    }
    if (text_raster(s, "ADJUST", aos_font_small, 2)) {
        float w = text_w(s, 0.78f);
        text_put(b, s, W - 26 - w, 70, 0.78f, 0, grey, 255);
    }
    if (text_raster(s, "MODE", aos_font_small, 2)) {
        text_put(b, s, 26, 334, 0.78f, 0, grey, 255);
    }
    if (text_raster(s, "START/STOP", aos_font_small, 2)) {
        float w = text_w(s, 0.78f);
        text_put(b, s, W - 26 - w, 334, 0.78f, 0, grey, 255);
    }
    if (text_raster(s, "WATER RESIST", aos_font_small, 4)) {
        float scl = 0.86f, w = text_w(s, scl);
        text_put(b, s, (W - w) / 2, 362, scl, 0.0f, white, 230);
    }
    /* a short orange rule under it, and the buttons' pointers at the edges */
    const float rx[4] = { 160, 208, 208, 160 }, ry[4] = { 388, 388, 390.4f, 390.4f };
    fill_poly(b, rx, ry, 4, 0, 0, orange, 255, SCREEN);
    for (int i = 0; i < 4; i++) {
        float y = i < 2 ? 78 : 342;
        float x0 = (i & 1) ? W - 8 : 8, dir = (i & 1) ? -1 : 1;
        const float tx[3] = { x0, x0 + dir * 9, x0 + dir * 9 };
        const float ty[3] = { y, y - 4.5f, y + 4.5f };
        fill_poly(b, tx, ty, 3, 0, 0, grey, 220, SCREEN);
    }
}

/* The glass, its ghosts and, without the bezel, its printed names. Drawn
 * again when the light goes on or off. */
static void render_lcd(lcd_t *g)
{
    const pal_t *p = pal(g);
    uint32_t top = g->lit ? p->ltop : p->top, bot = g->lit ? p->lbot : p->bot;
    uint16_t ink = rgb565(g->lit ? p->link : p->ink);
    uint32_t ghost = g->lit ? p->lghost : p->ghost;
    uint16_t frame = rgb565(FRAME_COL);
    rect_t r = g->lcd;
    float h = (float)(r.y1 - r.y0), w = (float)(r.x1 - r.x0);
    bool bezel = g->cfg.bezel;
    for (int y = r.y0; y < r.y1; y++) {
        float t = (y - r.y0) / h;
        float cr = CH_R(top) + (CH_R(bot) - CH_R(top)) * t;
        float cg = CH_G(top) + (CH_G(bot) - CH_G(top)) * t;
        float cb = CH_B(top) + (CH_B(bot) - CH_B(top)) * t;
        for (int x = r.x0; x < r.x1; x++) {
            float cov = 1, k = 1;
            /* a faint diagonal sheen on the glass */
            float u = ((x - r.x0) + (y - r.y0) * 0.7f) / (w + h * 0.7f);
            float add = 7.0f * expf(-(u - 0.33f) * (u - 0.33f) / 0.004f);
            if (bezel) {
                float d = rrect_sdf(x + 0.5f, y + 0.5f, r, g->lcd_r);
                cov = 0.5f - d;
                if (cov <= 0) continue;
                /* the frame's shadow on the glass, deeper along the top */
                float in = -d;
                float sh = in < 7 ? (1 - in / 7) * (1 - in / 7) * 0.30f : 0;
                float ty = (float)(y - r.y0);
                sh += ty < 14 ? (1 - ty / 14) * 0.10f : 0;
                k = 1 - sh;
            }
            uint16_t c = dither565(cr * k + add, cg * k + add, cb * k + add, x, y);
            if (cov >= 1) {
                g->bg[y * W + x] = c;
            } else {
                g->bg[y * W + x] = mix565(frame, c, (uint32_t)(cov * 256));
            }
        }
    }
    /* every segment, faintly: the ghosts */
    for (int i = 0; i < g->nseg; i++) {
        const seg_t *s = &g->segs[i];
        fill_poly(g->bg, s->x, s->y, s->n, 0, 0, ink, ghost, SCREEN);
    }
    mask_paint(g->bg, &g->mk[MK_AM], 0, 0, ink, ghost, SCREEN);
    mask_paint(g->bg, &g->mk[MK_PM], 0, 0, ink, ghost, SCREEN);
    for (int i = MK_LIGHT; i <= MK_SS; i++) {
        mask_paint(g->bg, &g->mk[i], 0, 0, ink, 120, SCREEN);
    }
}

/* -------------------------------------------------------------------------- */
/* Drawing what is lit                                                        */
/* -------------------------------------------------------------------------- */

static void add_dirty(lcd_t *g, rect_t r)
{
    r = r_and(r, SCREEN);
    if (r_empty(r)) {
        return;
    }
    lv_area_t a = { r.x0, r.y0, r.x1 - 1, r.y1 - 1 };
    if (g->ndirty == MAXDIRTY) {
        a = (lv_area_t){ 0, 0, W - 1, H - 1 };
        g->ndirty = 0;
    }
    g->dirty[g->ndirty++] = a;
}

static inline bool seg_lit(const lcd_t *g, const seg_t *s)
{
    return (g->st[s->e] >> s->bit) & 1;
}

static bool r_hit(rect_t a, rect_t b)
{
    return a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 && b.y0 < a.y1;
}

/* Lights what is lit inside 'clip' over what the canvas has there */
static void paint_lit(lcd_t *g, rect_t clip)
{
    const pal_t *p = pal(g);
    uint16_t ink = rgb565(g->lit ? p->link : p->ink);
    uint32_t shadow = g->lit ? p->lshadow : p->shadow;
    int sx = (int)floorf(g->sdx + 0.5f), sy = (int)floorf(g->sdy + 0.5f);
    if (shadow) {
        for (int i = 0; i < g->nseg; i++) {
            const seg_t *s = &g->segs[i];
            rect_t sb = { (int16_t)(s->bb.x0 + sx), (int16_t)(s->bb.y0 + sy),
                          (int16_t)(s->bb.x1 + sx + 1), (int16_t)(s->bb.y1 + sy + 1) };
            if (seg_lit(g, s) && r_hit(sb, clip)) {
                fill_poly(g->big, s->x, s->y, s->n, g->sdx, g->sdy, ink, shadow, clip);
            }
        }
        if (g->st[E_AM]) mask_paint(g->big, &g->mk[MK_AM], sx, sy, ink, shadow, clip);
        if (g->st[E_PM]) mask_paint(g->big, &g->mk[MK_PM], sx, sy, ink, shadow, clip);
    }
    for (int i = 0; i < g->nseg; i++) {
        const seg_t *s = &g->segs[i];
        if (seg_lit(g, s) && r_hit(s->bb, clip)) {
            fill_poly(g->big, s->x, s->y, s->n, 0, 0, ink, 255, clip);
        }
    }
    if (g->st[E_AM]) mask_paint(g->big, &g->mk[MK_AM], 0, 0, ink, 255, clip);
    if (g->st[E_PM]) mask_paint(g->big, &g->mk[MK_PM], 0, 0, ink, 255, clip);
}

/* The background over 'r', then what is lit there */
static void repaint(lcd_t *g, rect_t r)
{
    r = r_and(r, SCREEN);
    if (r_empty(r)) {
        return;
    }
    for (int y = r.y0; y < r.y1; y++) {
        memcpy(g->big + y * W + r.x0, g->bg + y * W + r.x0, (size_t)(r.x1 - r.x0) * 2);
    }
    paint_lit(g, r);
    add_dirty(g, r);
}

/* Dimmed: black, the hour and the minutes in grey, centred on the screen
 * and moved a few pixels every minute, so no segment stays lit on the same
 * pixels all night */
static void paint_aod(lcd_t *g, int minute)
{
    memset(g->big, 0, W * H * sizeof(uint16_t));
    uint16_t ink = rgb565(AOD_INK);
    rect_t box = { 0, 0, 0, 0 };
    for (int e = E_H1; e <= E_M2; e++) {
        box = r_or(box, g->ebb[e]);
    }
    float dx = (W - (box.x0 + box.x1)) * 0.5f + (float)(minute % 5 - 2) * 2;
    float dy = (H - (box.y0 + box.y1)) * 0.5f + (float)(minute % 3 - 1) * 2;
    for (int i = 0; i < g->nseg; i++) {
        const seg_t *s = &g->segs[i];
        if (s->e <= E_M2 && seg_lit(g, s)) {
            fill_poly(g->big, s->x, s->y, s->n, dx, dy, ink, 255, SCREEN);
        }
    }
}

static inline uint16_t swap16(uint16_t c)
{
    return (uint16_t)((c >> 8) | (c << 8));
}

/* Shows what changed: the rows straight to the panel when nothing is over
 * the face, the areas through LVGL otherwise. The canvas is always current,
 * so LVGL draws the right pixels whenever it has to. */
static void present(lcd_t *g)
{
    if (!g->ndirty) {
        return;
    }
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
            while (y + n < H && rows[y + n] && n < STRIP) {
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
/* What the glass shows                                                       */
/* -------------------------------------------------------------------------- */

static void now_tm(lcd_t *g, struct tm *out)
{
    aos_hal_time_now(out);
#ifdef AOS_SIM_BUILTIN
    if (g->sim_base >= 0) {
        int s = g->sim_base + (int)((up_ms() - g->sim_t0) / 1000);
        out->tm_hour = (s / 3600) % 24;
        out->tm_min = (s / 60) % 60;
        out->tm_sec = s % 60;
    }
#else
    (void)g;
#endif
}

static uint16_t letter14(char c)
{
    if (c >= 'a' && c <= 'z') {
        c = (char)(c - 'a' + 'A');
    }
    return (c >= 'A' && c <= 'Z') ? ALPHA14[c - 'A'] : 0;
}

/* the two-digit number n in two cells; 'blank0' leaves a leading zero off */
static void two(uint16_t *st, int e1, int e2, int n, bool blank0)
{
    n = ((n % 100) + 100) % 100;
    st[e1] = (blank0 && n < 10) ? 0 : DIG7[n / 10];
    st[e2] = DIG7[n % 10];
}

static void compute(lcd_t *g, const struct tm *t, uint16_t *st)
{
    memset(st, 0, NE * sizeof(uint16_t));
    const cfg_t *c = &g->cfg;
    int hh = t->tm_hour, h12 = hh % 12 ? hh % 12 : 12;
    int hd = c->h24 ? hh : h12;

    /* the order of the date and its separator come from the catalogue:
     * "DD-MM" in Spanish, "MM-DD" in English, "DD.MM" in German */
    const char *fmt = _("DD-MM");
    bool month_first = fmt[0] == 'M';
    int sep = strchr(fmt, '.') ? SEP_DOT : SEP_DASH;
    int p1 = month_first ? t->tm_mon + 1 : t->tm_mday;
    int p2 = month_first ? t->tm_mday : t->tm_mon + 1;

    st[E_ALM] = g->alarm;
    st[E_CHM] = g->chime;
    st[E_BT] = g->bt;
    if (g->batt >= 0) {
        int bars = g->batt >= 67 ? 3 : g->batt >= 34 ? 2 : g->batt >= 10 ? 1 : 0;
        st[E_BAT] = (uint16_t)(1 | ((1 << bars) - 1) << 1);
    }

    /* the second row: the day, and the date or the time */
    const char *day = g->mode == MODE_CHRONO ? "ST" : _(DAYS[t->tm_wday % 7]);
    st[E_A1] = day[0] ? letter14(day[0]) : 0;
    st[E_A2] = day[0] && day[1] ? letter14(day[1]) : 0;
    if (g->mode == MODE_TIME) {
        two(st, E_D1, E_D2, p1, true);
        two(st, E_D3, E_D4, p2, false);
        st[E_DSEP] = (uint16_t)sep;
    } else {
        two(st, E_D1, E_D2, hd, !c->h24);
        two(st, E_D3, E_D4, t->tm_min, false);
        st[E_DSEP] = SEP_COLON;
    }

    switch (g->mode) {
    case MODE_TIME:
        two(st, E_H1, E_H2, hd, !c->h24);
        st[E_COL] = SEP_COLON;
        two(st, E_M1, E_M2, t->tm_min, false);
        if (c->secs) {
            two(st, E_S1, E_S2, t->tm_sec, false);
        }
        if (!c->h24) {
            st[hh < 12 ? E_AM : E_PM] = 1;
        }
        break;
    case MODE_DATE:
        two(st, E_H1, E_H2, p1, true);
        st[E_COL] = (uint16_t)sep;
        two(st, E_M1, E_M2, p2, false);
        two(st, E_S1, E_S2, (t->tm_year + 1900) % 100, false);
        break;
    default: {
        uint32_t ms = chrono_ms(g);
        int h = (int)(ms / 3600000u), m = (int)(ms / 60000u % 60);
        int s = (int)(ms / 1000u % 60), cs = (int)(ms / 10u % 100);
        if (h == 0) {
            two(st, E_H1, E_H2, m, false);
            two(st, E_M1, E_M2, s, false);
            two(st, E_S1, E_S2, cs, false);
        } else {
            two(st, E_H1, E_H2, h, true);
            two(st, E_M1, E_M2, m, false);
            two(st, E_S1, E_S2, s, false);
        }
        st[E_COL] = SEP_COLON;
        break;
    }
    }
}

/* Dimmed it is always the time, whatever the mode */
static void compute_aod(lcd_t *g, const struct tm *t, uint16_t *st)
{
    int mode = g->mode;
    g->mode = MODE_TIME;
    compute(g, t, st);
    g->mode = mode;
}

/* Everything from the background: after a change of light, colours, layout */
static void repaint_all(lcd_t *g)
{
    memcpy(g->big, g->bg, W * H * sizeof(uint16_t));
    paint_lit(g, SCREEN);
    g->ndirty = 0;
    add_dirty(g, SCREEN);
}

static void read_status(lcd_t *g, bool alarms)
{
    aos_battery_t b;
    g->batt = aos_hal_battery_read(&b) ? b.percent : -1;
    g->bt = aos_hal_bt_state() == AOS_BT_CONNECTED;
    if (alarms) {
        bool any = false;
        for (int i = 0; i < LCD_ALARMS && !any; i++) {
            int m = -1, days = 0;
            bool on = false;
            if (aos_alarm_get(i, &m, &on, &days) && on && m >= 0 && days) {
                any = true;
            }
        }
        g->alarm = any;
    }
#ifdef AOS_SIM_BUILTIN
    if (getenv("LCD_DEMO")) {           /* every indicator on, for pictures */
        g->alarm = g->bt = true;
    }
#endif
}

/* The hourly chime: one short beep on the hour, from seven to ten at night */
static void chime(lcd_t *g, const struct tm *t)
{
    if (t->tm_min != 0 || t->tm_hour == g->chimed_hour) {
        if (t->tm_min != 0) {
            g->chimed_hour = -1;
        }
        return;
    }
    g->chimed_hour = t->tm_hour;
    if (g->chime && t->tm_hour >= 7 && t->tm_hour <= 22) {
        aos_hal_beep(2730, 70);
    }
}

/* What changed since the last call, drawn and shown */
static void update(lcd_t *g)
{
    uint32_t up = up_ms();
    struct tm t;
    now_tm(g, &t);
    chime(g, &t);
    if (up - g->status_ms > 5000) {
        bool alarms = up - g->alarm_ms > 30000;
        if (alarms) {
            g->alarm_ms = up;
        }
        g->status_ms = up;
        read_status(g, alarms);
    }
    bool lit = g->light_until && (int32_t)(g->light_until - up) > 0;
#ifdef AOS_SIM_BUILTIN
    lit = lit || g->sim_lit;
#endif
    if (!lit) {
        g->light_until = 0;
    }
    uint16_t st[NE];
    compute(g, &t, st);
    if (lit != g->lit) {
        g->lit = lit;
        render_lcd(g);
        memcpy(g->st, st, sizeof(st));
        repaint(g, g->lcd);
    } else {
        rect_t box[NE];
        int nbox = 0;
        for (int e = 0; e < NE; e++) {
            if (st[e] != g->st[e]) {
                box[nbox++] = g->ebb[e];
            }
        }
        memcpy(g->st, st, sizeof(st));
        for (int i = 0; i < nbox; i++) {
            repaint(g, box[i]);
        }
    }
    present(g);
}

/* -------------------------------------------------------------------------- */
/* The contract                                                               */
/* -------------------------------------------------------------------------- */

/* The layout and the background, for the settings as they are */
static void build(lcd_t *g)
{
    scratch_t s = { 0 };
    scratch_open(&s, g->root);
    layout(g, &s);
    render_case(g, &s);
    scratch_close(&s);
    render_lcd(g);
}

static void *create(lv_obj_t *root)
{
    lcd_t *g = lv_malloc_zeroed(sizeof(lcd_t));
    if (!g) {
        return NULL;
    }
    g->root = root;
    /* PSRAM: calloc and malloc of more than 1 KB come from there */
    g->big = calloc(W * H, sizeof(uint16_t));
    g->bg = calloc(W * H, sizeof(uint16_t));
    g->segs = calloc(MAXSEG, sizeof(seg_t));
    if (!g->big || !g->bg || !g->segs) {
        free(g->big);
        free(g->bg);
        free(g->segs);
        lv_free(g);
        return NULL;
    }
#ifndef AOS_SIM_BUILTIN
    for (int i = 0; i < 2; i++) {
        g->strip[i] = heap_caps_malloc(W * STRIP * sizeof(uint16_t), MALLOC_CAP_SPIRAM);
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
    g->sim_t0 = up_ms();
    const char *hora = getenv("LCD_HORA");
    int hh, mm, ss = 0;
    if (hora && sscanf(hora, "%d:%d:%d", &hh, &mm, &ss) >= 2) {
        g->sim_base = hh * 3600 + mm * 60 + ss;
    }
    g->sim_lit = getenv("LCD_LUZ") != NULL;
#endif
    g->canvas = lv_canvas_create(root);
    lv_canvas_set_buffer(g->canvas, g->big, W, H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_size(g->canvas, W, H);
    lv_obj_set_pos(g->canvas, 0, 0);
    lv_image_set_antialias(g->canvas, false);
    lv_obj_remove_flag(g->canvas, LV_OBJ_FLAG_CLICKABLE);

    int32_t v = 0;
    g->mode = aos_hal_pref_get_i32(PREF_MODE, &v) && v >= 0 && v < N_MODES ? (int)v : MODE_TIME;
    g->chime = aos_hal_pref_get_i32(PREF_CHIME, &v) && v != 0;
    chrono_load(g);
#ifdef AOS_SIM_BUILTIN
    const char *e;
    if ((e = getenv("LCD_MODO"))) {
        g->mode = strcmp(e, "fecha") == 0 ? MODE_DATE : strcmp(e, "crono") == 0 ? MODE_CHRONO : MODE_TIME;
    }
    if ((e = getenv("LCD_CRONO"))) {        /* "<ms>" stopped, "<ms>+" running */
        g->acc_ms = (uint32_t)atol(e);
        g->run = strchr(e, '+') != NULL;
        g->t0_up = up_ms();
    }
    if (getenv("LCD_CHIME")) g->chime = true;
#endif
    cfg_load(g);
    g->cfg_ms = up_ms();
    struct tm t;
    now_tm(g, &t);
    g->chimed_hour = t.tm_hour;
    g->status_ms = g->alarm_ms = up_ms();
    read_status(g, true);

    build(g);
    compute(g, &t, g->st);
    repaint_all(g);
    g->ndirty = 0;              /* the canvas is new: LVGL draws all of it */
    return g;
}

static void reload_cfg(lcd_t *g)
{
    g->cfg_ms = up_ms();
    if (cfg_load(g)) {
        build(g);
        if (!g->aod) {
            repaint_all(g);
            present(g);
        }
    }
}

static void refresh(void *ctx, const struct tm *tm_now)
{
    (void)tm_now;
    lcd_t *g = ctx;
    if (!g) {
        return;
    }
    if (g->aod) {
        struct tm t;
        now_tm(g, &t);
        chime(g, &t);
        uint16_t st[NE];
        compute_aod(g, &t, st);
        bool changed = false;
        for (int e = 0; e <= E_M2; e++) {
            changed |= st[e] != g->st[e];
        }
        memcpy(g->st, st, sizeof(st));
        if (changed) {
            paint_aod(g, t.tm_min);
            lv_obj_invalidate(g->canvas);
        }
        return;
    }
    if (!aos_watchface_live()) {
        update(g);              /* under an app: keep the canvas current */
        return;
    }
    if (up_ms() - g->cfg_ms > 10000) {
        reload_cfg(g);
    }
}

static void frame(void *ctx, uint32_t dt_ms)
{
    (void)dt_ms;
    lcd_t *g = ctx;
    if (!g || g->aod) {
        return;
    }
    update(g);
}

static void set_aod(void *ctx, bool aod)
{
    lcd_t *g = ctx;
    if (!g || g->aod == aod) {
        return;
    }
    g->aod = aod;
    g->light_until = 0;
    struct tm t;
    now_tm(g, &t);
    if (aod) {
        compute_aod(g, &t, g->st);
        paint_aod(g, t.tm_min);
    } else {
        g->cfg_ms = up_ms();
        if (cfg_load(g)) {
            build(g);
        }
        if (g->lit) {
            g->lit = false;
            render_lcd(g);
        }
        g->status_ms = g->alarm_ms = up_ms();
        read_status(g, true);
        compute(g, &t, g->st);
        memcpy(g->big, g->bg, W * H * sizeof(uint16_t));
        paint_lit(g, SCREEN);
    }
    /* the whole screen through LVGL: the host is redrawing anyway */
    g->ndirty = 0;
    lv_obj_invalidate(g->canvas);
}

static void light(lcd_t *g)
{
    g->light_until = up_ms() + LIGHT_MS;
    if (!g->light_until) {
        g->light_until = 1;
    }
}

static bool touch(void *ctx, aos_face_touch_t what, int x, int y)
{
    lcd_t *g = ctx;
    if (!g || what != AOS_FACE_TOUCH_TAP || g->aod) {
        return false;                   /* the long press opens the picker */
    }
    bool bottom = y >= Z_BOTTOM, left = x < Z_LEFT, right = x >= Z_RIGHT;
    if (bottom && left) {
        /* MODE */
        g->mode = (g->mode + 1) % N_MODES;
        aos_hal_pref_set_i32(PREF_MODE, g->mode);
    } else if (bottom && right && g->mode == MODE_CHRONO) {
        /* START/STOP */
        uint32_t up = up_ms();
        if (g->run) {
            g->acc_ms = (g->acc_ms + (up - g->t0_up)) % DAY_MS;
            g->run = false;
        } else {
            g->t0_up = up;
            g->run = true;
        }
        chrono_save(g);
    } else if (y < Z_TOP && right && g->mode == MODE_CHRONO && !g->run) {
        /* ADJUST: back to zero */
        g->acc_ms = 0;
        chrono_save(g);
    } else if (y < Z_TOP && right && g->mode == MODE_TIME) {
        /* ADJUST: the hourly chime */
        g->chime = !g->chime;
        aos_hal_pref_set_i32(PREF_CHIME, g->chime ? 1 : 0);
    } else {
        /* LIGHT */
        light(g);
    }
    update(g);
    return true;
}

static void destroy(void *ctx)
{
    lcd_t *g = ctx;
    if (!g) {
        return;
    }
    /* the canvas goes with the root; its buffer is ours */
#ifndef AOS_SIM_BUILTIN
    if (g->strip[0]) {
        /* the last strip may still be on its way to the panel */
        uint32_t t0 = up_ms();
        while (up_ms() - t0 < 3) {
        }
        heap_caps_free(g->strip[0]);
        heap_caps_free(g->strip[1]);
    }
#endif
    for (int i = 0; i < N_MASKS; i++) {
        free(g->mk[i].a);
    }
    free(g->segs);
    free(g->big);
    free(g->bg);
    lv_free(g);
}

static bool lcd_get(aos_watchface_t *face)
{
    face->id       = FACE_ID;
    face->name     = N_("LCD retro");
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

AOS_FACE_ENTRY(lcd_get);
