/*
 * AmoledOS - Crono, a watchface: a dress chronograph that works.
 *
 * The dial alone, on the whole screen: no case, no lugs. Round and as wide as
 * the screen, or in the screen's own rounded rectangle (geo_set). A
 * tachymeter bezel, a dial with a texture (sunburst or clous de Paris),
 * applied faceted indices, three recessed subdials (the running seconds at
 * 9, the chronograph's 30 minutes at 3 and its 12 hours at 6), a date window
 * at 6 and faceted dauphine hands that catch the light as they turn. The
 * chronograph is the real thing: the mark on the right edge at 2 starts and
 * stops it, the one at 4 sets it back to zero (only stopped, as on a
 * mechanical one). Its state is a preference, so it keeps running under an
 * app, through a restart, without a card.
 *
 * Drawing, the whole point of the design:
 *   - everything is at the screen's full resolution: a dial at half of it
 *     looked like a print of a watch, not a watch;
 *   - the still part (bezel, dial, indices, subdials, date) is drawn ONCE
 *     into 'bg' (368x448 RGB565, PSRAM) when the face is made, when the
 *     palette or the shape changes and, the date window only, at midnight;
 *   - the hands are "items": each knows the box it covered when last drawn.
 *     When one moves, the old box and the new one are copied back from 'bg'
 *     into 'big' (the canvas) and every item crossing them is drawn again,
 *     clipped, in its order (shadows, hands, the centre's cap);
 *   - those boxes go to the panel by rows (aos_hal_display_blit, the way
 *     faces/common does it) when nothing is over the face, through LVGL
 *     otherwise. A frame where no hand moved draws and sends nothing.
 *
 * The beat: the chronograph's seconds hand and the small seconds advance in
 * eighths of a second, like a movement at 28 800 vibrations an hour. With the
 * chronograph stopped the small seconds jumps once a second (the page can ask
 * for the sweep always). frame() is called every 25 ms so a beat lands within
 * 25 ms of its time; most calls only compare two numbers and return.
 *
 * Dimmed: black, twelve faint marks, the hour and minute hands in grey, and
 * the chronograph's minutes when it is not at zero. Once a minute.
 *
 * Settings: face_crono.cfg beside the face (written by its page,
 * /face_crono): fondo=blanco|azul|verde|rojo|naranja|negro, metal=acero|oro,
 * forma=redonda|pantalla, segundero=salto|barrido. (paleta= of the first
 * Crono still reads: medianoche, ebano, panda.)
 */
#include "lvgl.h"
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

#define FACE_ID     "face.crono"
#define CFG_FILE    "face_crono.cfg"
#define PREF_KEY    "crono_st"          /* run,acc_ms,epoch,uptime */

#define W           368
#define H           448
#define CX          184
#define CY          224
#define STRIP       20                  /* rows a blit takes at a time */
#define PI_F        3.14159265f
#define DEG         (PI_F / 180.0f)

/* the pushers: a press near the right edge, by the 2 and 4 o'clock marks */
#define HIT_X       42                  /* px from the right edge */
#define HIT_DY      38                  /* px above or below its mark */
#define HIT_MOVE    20                  /* px the finger may slide */
#define HIT_MS      650                 /* longer is not a push */
#define WAKE_MS     500                 /* the touch that lit the screen */

#define FRAME_MS    25
#define BEAT_MS     125                 /* 8 beats a second */
#define CFG_EVERY   10000
#define TWELVE_H    43200000u

/* light: from the upper left, a little in front */
#define LX          (-0.45f)
#define LY          (-0.62f)
#define LZ          0.64f

typedef struct {
    int16_t x0, y0, x1, y1;             /* x1, y1 excluded; empty when x0 >= x1 */
} rect_t;

/* -------------------------------------------------------------------------- */
/* Palettes                                                                   */
/* -------------------------------------------------------------------------- */

enum { TEX_SUNBURST = 0, TEX_CLOUS };

typedef struct {
    const char *key;
    uint8_t  texture;
    uint32_t dial;          /* the dial's colour */
    uint32_t dial_print;    /* the track, the text */
    uint32_t sub;           /* the subdials */
    uint32_t sub_print;
    uint32_t bezel, bezel_print;
    uint32_t metal;         /* indices, the pushers' marks, steps and rims */
    uint32_t hand;          /* hour and minute hands */
    uint32_t sub_hand;
    uint32_t accent;        /* the chronograph's hand */
    uint32_t date_bg, date_fg;
    float    tex_k;         /* how deep the clous de Paris is cut, 1 = the black's */
} pal_t;

/* The dial's colour, chosen on its own (fondo=): deep colours, each with its
 * texture; the print, the hands and the subdials follow it so they read. */
typedef struct {
    const char *key;
    uint8_t  texture;
    uint32_t dial, sub, bezel;
    uint32_t accent;        /* the chronograph's hand on it */
    bool     light;         /* a light dial: dark print and hands */
} fondo_t;

static const fondo_t FONDOS[] = {
    /* white: an opaline silver sunburst, black subdials (a panda) */
    { "blanco",  TEX_SUNBURST, 0xE2E4E7, 0x15171A, 0x0C0D0F, 0xD8261E, true },
    /* blue: the first Crono's midnight blue */
    { "azul",    TEX_SUNBURST, 0x123472, 0x0B2050, 0x0C1428, 0xF0562E, false },
    /* green: a deep racing green */
    { "verde",   TEX_SUNBURST, 0x0E4630, 0x082E1F, 0x07150E, 0xF2C14E, false },
    /* red: an oxblood guilloché */
    { "rojo",    TEX_CLOUS,    0x741020, 0x3E0810, 0x16070A, 0xF2F2EE, false },
    /* orange: a burnt-orange sunburst with black subdials, a racing one */
    { "naranja", TEX_SUNBURST, 0xB84A10, 0x141414, 0x0E0E0E, 0xF2F2EE, false },
    /* black: the clous de Paris of the first Ebony */
    { "negro",   TEX_CLOUS,    0x1C1914, 0x0C0B09, 0x0A0908, 0xD8261E, false },
};
#define NFONDOS ((int)(sizeof(FONDOS) / sizeof(FONDOS[0])))

enum { METAL_ACERO = 0, METAL_ORO };

/* The colours of one dial: its fondo and its metal, resolved. */
static void palette(pal_t *p, int fondo, int metal)
{
    const fondo_t *f = &FONDOS[fondo];
    bool oro = metal == METAL_ORO;
    memset(p, 0, sizeof(*p));
    p->key = f->key;
    p->texture = f->texture;
    /* on a coloured dial the pyramids catch less: a full cut looked like a
     * mesh; the black needs it all to show at all */
    p->tex_k = strcmp(f->key, "negro") == 0 ? 1.0f : 0.45f;
    p->dial = f->dial;
    p->sub = f->sub;
    p->bezel = f->bezel;
    p->metal = oro ? 0xD9B46A : 0xC9CED6;
    p->bezel_print = oro ? 0xE3CC92 : 0xDCE2EC;
    if (f->light) {
        /* dark on white: black print, black polished hands; the subdials are
         * black, so what is on them is light again */
        p->dial_print = 0x1A1D22;
        p->hand = 0x2A2E34;
        p->sub_print = oro ? 0xE3CC92 : 0xECEEF0;
        p->sub_hand = oro ? 0xE6C27A : 0xECEEF0;
    } else {
        p->dial_print = oro ? 0xE3CC92 : 0xE6EAF2;
        p->hand = oro ? 0xE6C27A : 0xDCE0E6;
        p->sub_print = p->dial_print;
        p->sub_hand = oro ? 0xE6C27A : 0xE8ECF2;
    }
    p->accent = f->accent;
    if (oro && strcmp(f->key, "negro") == 0) {
        p->accent = 0xE6C27A;       /* the Ebony: all gold */
    }
    if (strcmp(f->key, "negro") == 0) {
        p->date_bg = 0x0E0D0B;
        p->date_fg = p->dial_print;
    } else {
        p->date_bg = f->light ? 0xF6F6F2 : 0xF2F2EE;
        p->date_fg = 0x15181C;
    }
}



/* -------------------------------------------------------------------------- */
/* The items: what moves                                                      */
/* -------------------------------------------------------------------------- */

enum {
    IT_PUSH_A = 0, IT_PUSH_B,
    IT_SUB_S, IT_SUB_M, IT_SUB_H,
    IT_HOUR, IT_MIN, IT_CHR,
    IT_CAP,
    IT_N
};

typedef struct {
    lv_obj_t  *root;
    lv_obj_t  *canvas;
    uint16_t  *bg;              /* the still dial, W x H */
    uint16_t  *big;             /* the canvas: bg with the hands over it */
    uint16_t  *strip[2];        /* rows on their way to the panel */
    uint8_t    flip;

    pal_t      P;               /* the colours, from fondo and metal */
    int        fondo, metal;
    int        forma;           /* FORMA_*: the dial round, or the screen's shape */
    bool       sweep;           /* small seconds in beats even when stopped */
    bool       aod;

    /* the chronograph */
    bool       run;
    uint32_t   acc_ms;          /* time counted before the last start */
    uint32_t   t0_up;           /* uptime at the last start */

    /* what each item shows now, and the box it covered when drawn */
    int32_t    st[IT_N];
    rect_t     box[IT_N];
    bool       drawn;           /* 'big' holds a whole picture */

    /* the clock */
    struct tm  now;
    bool       have_now;
    int32_t    last_epoch;
    uint32_t   sec_up;          /* uptime when the wall second last changed */
    int        date_mday;

    /* the touch */
    int        press;           /* 0, or 1 + which pusher */
    uint32_t   press_ms;
    int16_t    press_x, press_y;
    uint32_t   lit_ms;

    uint32_t   cfg_ms;
    int32_t    shift;           /* CRONO_HORA, the simulator's: seconds added to the clock */

#ifdef AOS_SIM_BUILTIN
    /* CRONO_BENCH: what goes to the screen, every 5 s */
    bool       bench;
    uint32_t   b_t0, b_draws, b_rows, b_px;
#endif

    /* the dirty boxes of this pass */
    rect_t     dirty[IT_N * 2 + 2];
    int        ndirty;
} crono_t;

static inline uint32_t up_ms(void)
{
    return (uint32_t)aos_hal_uptime_ms();
}

/* -------------------------------------------------------------------------- */
/* Colours                                                                    */
/* -------------------------------------------------------------------------- */

static inline uint16_t rgb(uint8_t r, uint8_t g, uint8_t b)
{
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

static inline uint16_t hex(uint32_t c)
{
    return rgb((uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c);
}

/* a over b, a 0..255 */
static inline uint16_t mix(uint16_t b, uint16_t a_col, uint32_t a)
{
    if (a == 0) {
        return b;
    }
    if (a >= 255) {
        return a_col;
    }
    uint32_t rb = b & 0xF81F, gb = b & 0x07E0;
    uint32_t ra = a_col & 0xF81F, ga = a_col & 0x07E0;
    uint32_t k = (a + 4) >> 3;
    uint32_t r = (rb + (((ra - rb) * k) >> 5)) & 0xF81F;
    uint32_t g = (gb + (((ga - gb) * k) >> 5)) & 0x07E0;
    return (uint16_t)(r | g);
}

/* A colour from 24-bit 'c' at light 'l': 0 black, 1 the colour itself,
 * 2 white. Works in 8 bits a channel, then packs: dark dials need it. */
static uint16_t lit(uint32_t c, float l)
{
    float r = (float)((c >> 16) & 0xFF), g = (float)((c >> 8) & 0xFF), b = (float)(c & 0xFF);
    if (l <= 1.0f) {
        if (l < 0) l = 0;
        r *= l; g *= l; b *= l;
    } else {
        float t = l - 1.0f;
        if (t > 1) t = 1;
        r += (255 - r) * t; g += (255 - g) * t; b += (255 - b) * t;
    }
    return rgb((uint8_t)r, (uint8_t)g, (uint8_t)b);
}

static inline float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static inline uint32_t hash32(uint32_t x)
{
    x ^= x >> 16; x *= 0x7FEB352Du;
    x ^= x >> 15; x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

/* Polished metal seen along a normal: an environment that is bright up and to
 * the left (the sky, a window) and dark below, plus the light's highlight. */
static float metal_light(float nx, float ny, float nz)
{
    /* the view's reflection: R = 2 (n.V) n - V, V = (0, 0, 1) */
    float rx = 2 * nz * nx, ry = 2 * nz * ny;
    float up = -(0.55f * rx + 0.85f * ry);          /* towards the upper left */
    float env = 0.30f + 1.05f * clampf(up * 1.3f + 0.45f, 0, 1);
    float d = nx * LX + ny * LY + nz * LZ;
    float rz = 2 * d * nz - LZ;                     /* the light's reflection, z */
    float s = rz > 0 ? rz : 0;
    s *= s; s *= s; s *= s; s *= s;                 /* ^16 */
    return env + 0.8f * s;
}

/* -------------------------------------------------------------------------- */
/* Rectangles                                                                 */
/* -------------------------------------------------------------------------- */

static inline bool r_empty(rect_t r)
{
    return r.x0 >= r.x1 || r.y0 >= r.y1;
}

static inline rect_t r_and(rect_t a, rect_t b)
{
    rect_t r = { LV_MAX(a.x0, b.x0), LV_MAX(a.y0, b.y0), LV_MIN(a.x1, b.x1), LV_MIN(a.y1, b.y1) };
    return r;
}

static inline rect_t r_or(rect_t a, rect_t b)
{
    if (r_empty(a)) return b;
    if (r_empty(b)) return a;
    rect_t r = { LV_MIN(a.x0, b.x0), LV_MIN(a.y0, b.y0), LV_MAX(a.x1, b.x1), LV_MAX(a.y1, b.y1) };
    return r;
}

static inline bool r_meet(rect_t a, rect_t b)
{
    return !r_empty(r_and(a, b));
}

static const rect_t SCREEN = { 0, 0, W, H };

/* The box round a set of points, 'pad' wider, on the screen. */
static rect_t r_points(const float *x, const float *y, int n, float pad)
{
    float x0 = x[0], x1 = x[0], y0 = y[0], y1 = y[0];
    for (int i = 1; i < n; i++) {
        x0 = LV_MIN(x0, x[i]); x1 = LV_MAX(x1, x[i]);
        y0 = LV_MIN(y0, y[i]); y1 = LV_MAX(y1, y[i]);
    }
    rect_t r = { (int16_t)floorf(x0 - pad), (int16_t)floorf(y0 - pad),
                 (int16_t)ceilf(x1 + pad) + 1, (int16_t)ceilf(y1 + pad) + 1 };
    return r_and(r, SCREEN);
}

/* -------------------------------------------------------------------------- */
/* Shapes, at full resolution, clipped to a box                               */
/* -------------------------------------------------------------------------- */

/* A convex polygon, its edge 'soft' pixels wide (1 = anti-aliased, more for a
 * shadow). Row by row: the span where the pixel is wholly inside is filled
 * without looking at it, only the edges are measured. */
static void poly(uint16_t *buf, const float *px, const float *py, int n,
                 uint16_t col, uint32_t alpha, float soft, rect_t clip)
{
    if (n < 3 || n > 8) {
        return;
    }
    float ea[8], eb[8], ec[8];
    float area = 0;
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        area += px[i] * py[j] - px[j] * py[i];
    }
    if (area > -1e-3f && area < 1e-3f) {
        return;
    }
    float sg = area > 0 ? 1.0f : -1.0f;
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        float ex = px[j] - px[i], ey = py[j] - py[i];
        float len = sqrtf(ex * ex + ey * ey);
        if (len < 1e-4f) {
            ea[i] = 0; eb[i] = 0; ec[i] = 1e6f;
            continue;
        }
        ea[i] = -ey * sg / len;
        eb[i] = ex * sg / len;
        ec[i] = -(ea[i] * px[i] + eb[i] * py[i]);
    }
    rect_t r = r_and(r_points(px, py, n, soft), clip);
    if (r_empty(r)) {
        return;
    }
    float h = soft * 0.5f, inv = 1.0f / soft;
    for (int y = r.y0; y < r.y1; y++) {
        float fy = y + 0.5f;
        float lo = (float)r.x0, hi = (float)r.x1;   /* where it is touched */
        float ilo = lo, ihi = hi;                   /* where it is whole */
        bool none = false, inner = true;
        for (int i = 0; i < n; i++) {
            float base = eb[i] * fy + ec[i];
            float a = ea[i];
            if (a > 1e-5f) {
                lo = LV_MAX(lo, (-h - base) / a);
                ilo = LV_MAX(ilo, (h - base) / a);
            } else if (a < -1e-5f) {
                hi = LV_MIN(hi, (-h - base) / a);
                ihi = LV_MIN(ihi, (h - base) / a);
            } else {
                if (base < -h) none = true;
                if (base < h) inner = false;
            }
        }
        if (none || lo >= hi) {
            continue;
        }
        if (!inner) {
            ilo = 1e9f; ihi = -1e9f;
        }
        int xa = LV_MAX(r.x0, (int)floorf(lo - 0.5f));
        int xb = LV_MIN(r.x1, (int)ceilf(hi + 0.5f));
        uint16_t *row = buf + y * W;
        for (int x = xa; x < xb; x++) {
            float fx = x + 0.5f;
            uint32_t a;
            if (fx >= ilo && fx <= ihi) {
                a = alpha;
            } else {
                float d = 1e9f;
                for (int i = 0; i < n; i++) {
                    float v = ea[i] * fx + eb[i] * fy + ec[i];
                    if (v < d) d = v;
                }
                float cov = d * inv + 0.5f;
                if (cov <= 0) continue;
                a = cov >= 1 ? alpha : (uint32_t)(cov * alpha);
            }
            row[x] = mix(row[x], col, a);
        }
    }
}

/* A disc; with 'dome' its surface is polished metal of colour c24. */
static void disc(uint16_t *buf, float cx, float cy, float rad, uint16_t col, uint32_t alpha,
                 float soft, rect_t clip, bool dome, uint32_t c24)
{
    rect_t r = { (int16_t)floorf(cx - rad - soft), (int16_t)floorf(cy - rad - soft),
                 (int16_t)ceilf(cx + rad + soft) + 1, (int16_t)ceilf(cy + rad + soft) + 1 };
    r = r_and(r_and(r, SCREEN), clip);
    float inv = 1.0f / soft, ir = 1.0f / rad;
    for (int y = r.y0; y < r.y1; y++) {
        float dy = y + 0.5f - cy;
        uint16_t *row = buf + y * W;
        for (int x = r.x0; x < r.x1; x++) {
            float dx = x + 0.5f - cx;
            float d2 = dx * dx + dy * dy;
            if (d2 > (rad + soft) * (rad + soft)) continue;
            float d = sqrtf(d2);
            float cov = (rad - d) * inv + 0.5f;
            if (cov <= 0) continue;
            uint32_t a = cov >= 1 ? alpha : (uint32_t)(cov * alpha);
            uint16_t c = col;
            if (dome) {
                float nx = dx * ir * 0.8f, ny = dy * ir * 0.8f;
                float nz = sqrtf(LV_MAX(0.0f, 1 - nx * nx - ny * ny));
                c = lit(c24, metal_light(nx, ny, nz));
            }
            row[x] = mix(row[x], c, a);
        }
    }
}

/* A point at radius r, angle a (degrees, clockwise from 12) round (cx, cy). */
static inline void polar(float cx, float cy, float r, float a, float *x, float *y)
{
    *x = cx + r * sinf(a * DEG);
    *y = cy - r * cosf(a * DEG);
}

/* A straight mark along a radius, from r0 to r1, 'w' wide. */
static void tick(uint16_t *buf, float cx, float cy, float a, float r0, float r1, float w,
                 uint16_t col, uint32_t alpha, rect_t clip)
{
    float s = sinf(a * DEG), c = -cosf(a * DEG);    /* along */
    float px = -c, py = s;                          /* across */
    float hw = w * 0.5f;
    float x[4] = { cx + s * r0 + px * hw, cx + s * r1 + px * hw, cx + s * r1 - px * hw, cx + s * r0 - px * hw };
    float y[4] = { cy + c * r0 + py * hw, cy + c * r1 + py * hw, cy + c * r1 - py * hw, cy + c * r0 - py * hw };
    poly(buf, x, y, 4, col, alpha, 1.0f, clip);
}

/* -------------------------------------------------------------------------- */
/* Text, drawn by LVGL once into an alpha buffer, then placed turned          */
/* -------------------------------------------------------------------------- */

typedef struct {
    lv_obj_t      *canvas;
    lv_draw_buf_t *buf;
} scratch_t;

#define SCR_W 240
#define SCR_H 40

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

/* Draws 'text' centred at (cx, cy), turned by 'ang' degrees clockwise and
 * scaled by 'scale', over 'buf'. Bilinear from LVGL's own glyphs. */
static void text(uint16_t *buf, scratch_t *s, const char *str, const lv_font_t *font,
                 int letter_space, float cx, float cy, float ang, float scale,
                 uint16_t col, uint32_t alpha)
{
    if (!s->buf || !str || !*str) {
        return;
    }
    lv_point_t size;
    lv_text_get_size(&size, str, font, letter_space, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int tw = LV_MIN(SCR_W, size.x + 4), th = LV_MIN(SCR_H, size.y + 2);
    /* clear only what the text will take, not the whole scratch */
    for (int y = 0; y < th; y++) {
        memset(s->buf->data + y * s->buf->header.stride, 0, (size_t)tw * 4);
    }
    lv_layer_t layer;
    lv_canvas_init_layer(s->canvas, &layer);
    lv_draw_label_dsc_t dsc;
    lv_draw_label_dsc_init(&dsc);
    dsc.font = font;
    dsc.color = lv_color_hex(0xFFFFFF);
    dsc.text = str;
    dsc.letter_space = letter_space;
    lv_area_t area = { 2, 1, tw - 1, th - 1 };
    lv_draw_label(&layer, &dsc, &area);
    lv_canvas_finish_layer(s->canvas, &layer);

    const uint8_t *src = s->buf->data;
    uint32_t stride = s->buf->header.stride;
    float cs = cosf(ang * DEG), sn = sinf(ang * DEG), inv = 1.0f / scale;
    float half = 0.5f * scale * sqrtf((float)(tw * tw + th * th)) + 2;
    rect_t r = { (int16_t)(cx - half), (int16_t)(cy - half), (int16_t)(cx + half + 1), (int16_t)(cy + half + 1) };
    r = r_and(r, SCREEN);
    for (int y = r.y0; y < r.y1; y++) {
        float dy = y + 0.5f - cy;
        for (int x = r.x0; x < r.x1; x++) {
            float dx = x + 0.5f - cx;
            float u = (dx * cs + dy * sn) * inv + tw * 0.5f - 0.5f;
            float v = (-dx * sn + dy * cs) * inv + th * 0.5f - 0.5f;
            if (u < -1 || v < -1 || u >= tw || v >= th) continue;
            int u0 = (int)floorf(u), v0 = (int)floorf(v);
            float fu = u - u0, fv = v - v0;
            float acc = 0;
            for (int j = 0; j < 2; j++) {
                int yy = v0 + j;
                if (yy < 0 || yy >= th) continue;
                float wy = j ? fv : 1 - fv;
                for (int i = 0; i < 2; i++) {
                    int xx = u0 + i;
                    if (xx < 0 || xx >= tw) continue;
                    acc += (i ? fu : 1 - fu) * wy * src[yy * stride + xx * 4 + 3];
                }
            }
            if (acc < 1) continue;
            uint32_t a = (uint32_t)(acc > 255 ? 255 : acc) * alpha / 255;
            uint16_t *p = buf + y * W + x;
            *p = mix(*p, col, a);
        }
    }
}

/* -------------------------------------------------------------------------- */
/* The shape: a round dial, or one the shape of the screen                    */
/* -------------------------------------------------------------------------- */

/* There is no case: the dial is the whole screen. Either a circle as wide as
 * the screen on black, or the screen's own rounded rectangle, with the
 * tachymeter round its edge. Everything that follows the edge (the bezel,
 * its print, the minute track, the indices, the dimmed marks) is placed by
 * edge_d() and track(), so it serves both. */

enum { FORMA_REDONDA = 0, FORMA_PANTALLA };

typedef struct {
    int   forma;
    float hw, hh, rc;       /* the outer edge: half width, half height, corner radius */
    float bez;              /* the bezel's width */
    float dial_in;          /* from the edge to the dial: bezel and gap */
    float k;                /* the size of the rest: 1 was the first Crono's 135 px dial */
    float sub_r;
    float sub_x[3], sub_y[3];
    float date_cx, date_cy, date_w, date_h;
    float brand_y, word_y;
    float push_y[2];        /* where the pushers' marks are, on the right edge */
} geo_t;

static geo_t G;

static void geo_set(int forma)
{
    memset(&G, 0, sizeof(G));
    G.forma = forma;
    /* the pushers where the case's were, at 2 and 4: where those rays meet
     * the right edge */
    G.push_y[0] = CY - 106;
    G.push_y[1] = CY + 106;
    if (forma == FORMA_PANTALLA) {
        G.hw = W / 2.0f; G.hh = H / 2.0f; G.rc = 56;
        G.bez = 30; G.dial_in = 33;
        G.k = 1.14f;
        G.sub_r = 39;
        G.sub_x[0] = CX - 76; G.sub_y[0] = CY;
        G.sub_x[1] = CX + 76; G.sub_y[1] = CY;
        G.sub_x[2] = CX;      G.sub_y[2] = CY + 98;
        G.date_cx = CX; G.date_cy = CY + 166; G.date_w = 34; G.date_h = 22;
        G.brand_y = CY - 80; G.word_y = CY - 59;
    } else {
        G.hw = G.hh = G.rc = W / 2.0f;
        G.bez = 28; G.dial_in = 31;
        G.k = (G.hw - G.dial_in) / 135.0f;
        G.sub_r = 34 * G.k;
        G.sub_x[0] = CX - 64 * G.k; G.sub_y[0] = CY;
        G.sub_x[1] = CX + 64 * G.k; G.sub_y[1] = CY;
        G.sub_x[2] = CX;            G.sub_y[2] = CY + 64 * G.k;
        G.date_cx = CX; G.date_cy = CY + 113 * G.k; G.date_w = 34; G.date_h = 22;
        G.brand_y = CY - 64 * G.k; G.word_y = CY - 47 * G.k;
    }
}

/* How far inside the outer edge a point is (negative outside), the point
 * given from the centre. A rounded rectangle's signed distance; a circle's. */
static inline float edge_d(float dx, float dy)
{
    if (G.forma == FORMA_REDONDA) {
        return G.hw - sqrtf(dx * dx + dy * dy);
    }
    float qx = fabsf(dx) - (G.hw - G.rc), qy = fabsf(dy) - (G.hh - G.rc);
    float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
    return G.rc - sqrtf(ox * ox + oy * oy) - LV_MIN(LV_MAX(qx, qy), 0.0f);
}

/* The outward normal of the edge nearest (dx, dy). */
static void edge_n(float dx, float dy, float *nx, float *ny)
{
    float qx = fabsf(dx) - (G.hw - G.rc), qy = fabsf(dy) - (G.hh - G.rc);
    float sx = dx < 0 ? -1.0f : 1.0f, sy = dy < 0 ? -1.0f : 1.0f;
    if (G.forma == FORMA_REDONDA || (qx > 0 && qy > 0)) {
        float ux = G.forma == FORMA_REDONDA ? dx : sx * qx;
        float uy = G.forma == FORMA_REDONDA ? dy : sy * qy;
        float l = sqrtf(ux * ux + uy * uy) + 1e-6f;
        *nx = ux / l; *ny = uy / l;
    } else if (qx > qy) {
        *nx = sx; *ny = 0;
    } else {
        *nx = 0; *ny = sy;
    }
}

/* Where the ray at 'a' degrees (clockwise from 12) is 'inset' px inside the
 * edge; optionally the edge's normal there, as an angle like 'a'. */
static void track(float a, float inset, float *x, float *y, float *n_ang)
{
    float s = sinf(a * DEG), c = -cosf(a * DEG);
    float t;
    if (G.forma == FORMA_REDONDA) {
        t = G.hw - inset;
    } else {
        float lo = 0, hi = 320;
        for (int i = 0; i < 20; i++) {
            float mid = (lo + hi) * 0.5f;
            if (edge_d(s * mid, c * mid) > inset) lo = mid; else hi = mid;
        }
        t = (lo + hi) * 0.5f;
    }
    *x = CX + s * t;
    *y = CY + c * t;
    if (n_ang) {
        float nx, ny;
        edge_n(s * t, c * t, &nx, &ny);
        *n_ang = atan2f(nx, -ny) / DEG;
        if (*n_ang < 0) *n_ang += 360;
    }
}

/* The angle that is 'dist' px further along the track (negative: back). */
static float track_walk(float a, float dist, float inset)
{
    float x0, y0, x, y, done = 0, step = dist < 0 ? -0.2f : 0.2f;
    track(a, inset, &x0, &y0, NULL);
    for (int i = 0; i < 2000 && done < fabsf(dist); i++) {
        a += step;
        track(a, inset, &x, &y, NULL);
        done += sqrtf((x - x0) * (x - x0) + (y - y0) * (y - y0));
        x0 = x; y0 = y;
    }
    return a;
}

/* A mark across the edge: from 'inset' inwards 'len' px along the edge's
 * normal (a circle's radius), at the ray 'a'. */
static void edge_tick(uint16_t *buf, float a, float inset, float len, float w,
                      uint16_t col, uint32_t alpha, rect_t clip)
{
    float x, y, n;
    track(a, inset, &x, &y, &n);
    float nx = sinf(n * DEG), ny = -cosf(n * DEG);
    float px = -ny * w * 0.5f, py = nx * w * 0.5f;
    float xs[4] = { x + px, x - px, x - nx * len - px, x - nx * len + px };
    float ys[4] = { y + py, y - py, y - ny * len - py, y - ny * len + py };
    poly(buf, xs, ys, 4, col, alpha, 1.0f, clip);
}

/* -------------------------------------------------------------------------- */
/* The still dial                                                             */
/* -------------------------------------------------------------------------- */

/* atan2 good to a few hundredths of a degree's worth for a texture */
static inline float fast_atan2(float y, float x)
{
    float ax = fabsf(x), ay = fabsf(y);
    float mn = LV_MIN(ax, ay), mx = LV_MAX(ax, ay);
    if (mx < 1e-6f) return 0;
    float a = mn / mx, s = a * a;
    float r = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * a + a;
    if (ay > ax) r = 1.57079637f - r;
    if (x < 0) r = 3.14159274f - r;
    if (y < 0) r = -r;
    return r;
}

/* Light 0..2 in 256 steps, to a colour: lit() is three float conversions a
 * channel, too much to pay a pixel. LUT_L(l) is the step for 'l'. */
#define LUT_N       256
static inline int LUT_L(float l)
{
    int i = (int)(l * 128.0f);
    return i < 0 ? 0 : i > LUT_N - 1 ? LUT_N - 1 : i;
}

static void lut_lit(uint16_t *lut, uint32_t c)
{
    for (int i = 0; i < LUT_N; i++) {
        lut[i] = lit(c, i / 128.0f);
    }
}

/* the colour scaled (the clous: dark dials keep their hue), 0..2 */
static void lut_mul(uint16_t *lut, uint32_t c)
{
    for (int i = 0; i < LUT_N; i++) {
        float l = i / 128.0f;
        lut[i] = rgb((uint8_t)LV_MIN(255.0f, ((c >> 16) & 0xFF) * l), (uint8_t)LV_MIN(255.0f, ((c >> 8) & 0xFF) * l),
                     (uint8_t)LV_MIN(255.0f, (c & 0xFF) * l));
    }
}

#define SUN_BINS    1800                /* the sunburst's streaks: 0.2 degree */

/* The sunburst's light by angle, worked out once: the two wedges the light
 * picks out of the brushing, and its fine streaks. */
static void sun_table(uint8_t *t)
{
    for (int i = 0; i < SUN_BINS; i++) {
        float a = (i + 0.5f) * (2 * PI_F / SUN_BINS) - PI_F;    /* as fast_atan2 gives it */
        float c2 = cosf(2.0f * (a - 0.35f));
        float band = c2 > 0 ? c2 * c2 : 0;
        float streak = (float)(hash32((uint32_t)i) & 255) / 255.0f - 0.5f;
        float l = 0.80f + 0.42f * band + 0.10f * streak;
        t[i] = (uint8_t)LV_MIN(255.0f, l * 128.0f);
    }
}

/* The bezel, the gap and the dial's surface with the track's rail: one pass
 * over the screen. Outside the edge stays black. Per pixel only what the
 * pixel needs: the distance to the edge is exact (a square root) only near
 * the edges, the sunburst is a table by angle, the colours are tables. */
static void draw_body(crono_t *c, const pal_t *p)
{
    uint16_t *bg = c->bg;
    uint16_t rail = hex(p->dial_print);
    float rail_at = G.dial_in + 3.3f;
    uint16_t *lut = malloc(3 * LUT_N * sizeof(uint16_t));
    uint8_t *sun = malloc(SUN_BINS);
    if (!lut || !sun) {
        free(lut);
        free(sun);
        return;
    }
    uint16_t *l_dial = lut, *l_bez = lut + LUT_N, *l_step = lut + 2 * LUT_N;
    bool clous = p->texture == TEX_CLOUS;
    float tex_k = p->tex_k;
    if (clous) lut_mul(l_dial, p->dial); else lut_lit(l_dial, p->dial);
    lut_lit(l_bez, p->bezel);
    lut_lit(l_step, p->metal);
    sun_table(sun);
    /* inside this the dial needs no distance: past the edge's shadow (10 px)
     * and the rail */
    float deep = G.dial_in + 11.0f;
    float rr_deep = G.hw - deep;                    /* round: the radius */
    float rr2 = rr_deep * rr_deep;
    float bin_k = SUN_BINS / (2 * PI_F);
    float inv_r2max = 1.0f / (190.0f * 190.0f);

    for (int y = 0; y < H; y++) {
        float dy = y + 0.5f - CY;
        uint16_t *row = bg + y * W;
        for (int x = 0; x < W; x++) {
            float dx = x + 0.5f - CX;
            float r2 = dx * dx + dy * dy;
            float d;
            bool inner;
            if (G.forma == FORMA_REDONDA) {
                inner = r2 < rr2;
                d = inner ? deep : G.hw - sqrtf(r2);
            } else {
                inner = fabsf(dx) < G.hw - deep && fabsf(dy) < G.hh - deep &&
                        (fabsf(dx) < G.hw - G.rc || fabsf(dy) < G.hh - G.rc || edge_d(dx, dy) > deep);
                d = inner ? deep : edge_d(dx, dy);
            }
            if (d <= -0.5f) continue;
            uint16_t col;
            if (d < G.bez) {
                /* the bezel's insert: a gentle dome, glossy, with a polished
                 * step on the inside */
                float t = d / G.bez;                    /* 0 outside, 1 in */
                float nx, ny;
                edge_n(dx, dy, &nx, &ny);
                if (t > 0.93f) {
                    col = l_step[LUT_L(metal_light(-nx * 0.7f, -ny * 0.7f, 0.7f) * 0.85f)];
                } else {
                    float a = nx * 0.6f - ny * 0.8f;    /* towards upper right */
                    float gl = 0.9f + 0.25f * (1 - fabsf(t - 0.5f) * 2) + 0.18f * a * a;
                    col = l_bez[LUT_L(gl)];
                    float sheen = -(nx * LX + ny * LY);
                    if (sheen > 0.6f) col = mix(col, 0xFFFF, (uint32_t)((sheen - 0.6f) * 40));
                }
                if (d < 0.5f) col = mix(0, col, (uint32_t)((d + 0.5f) * 255));
            } else if (d < G.dial_in) {
                col = rgb(6, 6, 6);                     /* the gap, in shadow */
            } else {
                /* the dial: the flange's shadow round its edge */
                float edge = clampf((d - G.dial_in) / 10.0f, 0, 1);
                float l;
                if (clous) {
                    /* clous de Paris: little pyramids on a grid turned 45
                     * degrees, each of their four faces lit by where it looks */
                    int u = (int)(dx + dy + 1024), v = (int)(dx - dy + 1024);
                    int pu = u % 9, pv = v % 9;
                    int fu = pu - 4, fv = pv - 4;
                    if (pu == 0 || pv == 0) {
                        l = 0.45f;                      /* the groove */
                    } else if (abs(fu) >= abs(fv)) {
                        l = fu > 0 ? 1.75f : 0.75f;     /* faces towards +u / -u */
                    } else {
                        l = fv > 0 ? 1.0f : 1.35f;
                    }
                    l = 1.0f + (l - 1.0f) * tex_k;
                    l *= 0.72f + 0.28f * edge;
                } else {
                    /* sunburst: its light by angle from the table, a lighter
                     * middle */
                    int bin = (int)((fast_atan2(dx, -dy) + PI_F) * bin_k);
                    if (bin >= SUN_BINS) bin = SUN_BINS - 1;
                    l = sun[bin] * (1.0f / 128.0f);
                    l *= 0.72f + 0.28f * edge;
                    float cl = 1 - r2 * inv_r2max;
                    l *= 1.0f + 0.05f * (cl > 0 ? cl : 0);
                }
                col = l_dial[LUT_L(l)];
                if (!inner) {
                    float rd = fabsf(d - rail_at);
                    if (rd < 0.9f) col = mix(col, rail, (uint32_t)((0.9f - rd) / 0.9f * 200));
                }
            }
            row[x] = col;
        }
    }
    free(lut);
    free(sun);
}

/* the tachymeter: the scale for a mile (or anything) timed from the start */
static const int16_t TACHY_NUM[] = { 500, 400, 300, 250, 200, 170, 150, 130, 120, 110, 100, 90, 80, 70, 60 };

static void draw_bezel_print(crono_t *c, const pal_t *p, scratch_t *s)
{
    uint16_t col = hex(p->bezel_print);
    /* minor ticks */
    for (int v = 60; v <= 500; ) {
        edge_tick(c->bg, 3600.0f / v * 6.0f, 2.5f, 3.0f, 0.9f, col, 200, SCREEN);
        v += v < 100 ? 5 : v < 200 ? 10 : v < 300 ? 25 : 50;
    }
    float num_in = G.bez * 0.5f;
    for (unsigned i = 0; i < sizeof(TACHY_NUM) / sizeof(TACHY_NUM[0]); i++) {
        int v = TACHY_NUM[i];
        float a = 3600.0f / v * 6.0f;
        edge_tick(c->bg, a, 2.5f, 5.0f, 1.4f, col, 255, SCREEN);
        char num[8];
        snprintf(num, sizeof(num), "%d", v);
        /* beside its tick, before it */
        float an = track_walk(a, v == 60 ? -13.0f : -9.5f, num_in), x, y, n;
        track(an, num_in, &x, &y, &n);
        if (G.forma == FORMA_PANTALLA && n > 100 && n < 260) {
            n -= 180;           /* along the bottom and its corners: read upright */
        }
        text(c->bg, s, num, aos_font_small, 0, x, y, n, 0.66f * G.k, col, 255);
    }
    /* the word, in the gap after 60, one letter at a time along the edge */
    const char *word = "TACHYMETER";
    float a = track_walk(0, 13.0f * G.k, num_in + 2);
    for (int i = 0; word[i]; i++) {
        char ch[2] = { word[i], 0 };
        float x, y, n;
        track(a, num_in + 2, &x, &y, &n);
        text(c->bg, s, ch, aos_font_small, 0, x, y, n, 0.52f * G.k, col, 230);
        a = track_walk(a, 7.6f * G.k, num_in + 2);
    }
}

/* The minute track at the dial's edge: quarter seconds, seconds, fives. */
static void draw_track(crono_t *c, const pal_t *p)
{
    uint16_t col = hex(p->dial_print);
    float in = G.dial_in + 3.0f, k = G.k;
    for (int i = 0; i < 240; i++) {
        float a = i * 1.5f;
        if (i % 20 == 0) {
            edge_tick(c->bg, a, in, 8.5f * k, 1.7f * k, col, 255, SCREEN);
        } else if (i % 4 == 0) {
            edge_tick(c->bg, a, in, 5.5f * k, 1.0f, col, 235, SCREEN);
        } else {
            edge_tick(c->bg, a, in, 3.0f * k, 0.7f, col, 170, SCREEN);
        }
    }
}

/* An applied index: a bar with a ridge along it, two faces lit by where they
 * look, and a shadow on the dial. Its axis is the radius at 'a'. */
static void draw_index(uint16_t *buf, const pal_t *p, float a, float off, float r0, float r1, float w)
{
    float s = sinf(a * DEG), cc = -cosf(a * DEG);       /* along, outwards */
    float qx = -cc, qy = s;                             /* across, clockwise side */
    float ox = CX + qx * off, oy = CY + qy * off;
    float hw = w * 0.5f;
    /* the shadow */
    {
        float x[4], y[4];
        float sx = 1.6f, sy = 2.2f;
        x[0] = ox + s * r0 + qx * hw + sx; y[0] = oy + cc * r0 + qy * hw + sy;
        x[1] = ox + s * r1 + qx * hw + sx; y[1] = oy + cc * r1 + qy * hw + sy;
        x[2] = ox + s * r1 - qx * hw + sx; y[2] = oy + cc * r1 - qy * hw + sy;
        x[3] = ox + s * r0 - qx * hw + sx; y[3] = oy + cc * r0 - qy * hw + sy;
        poly(buf, x, y, 4, 0, 150, 2.5f, SCREEN);
    }
    /* the two faces */
    for (int f = 0; f < 2; f++) {
        float sg = f ? -1.0f : 1.0f;
        float nx = qx * sg * 0.62f, ny = qy * sg * 0.62f, nz = 0.78f;
        uint16_t col = lit(p->metal, metal_light(nx, ny, nz));
        float x[4], y[4];
        x[0] = ox + s * r0;                 y[0] = oy + cc * r0;
        x[1] = ox + s * r1;                 y[1] = oy + cc * r1;
        x[2] = ox + s * r1 + qx * hw * sg;  y[2] = oy + cc * r1 + qy * hw * sg;
        x[3] = ox + s * r0 + qx * hw * sg;  y[3] = oy + cc * r0 + qy * hw * sg;
        poly(buf, x, y, 4, col, 255, 1.0f, SCREEN);
    }
    /* the ridge's glint */
    {
        float x[4], y[4], g = 0.45f;
        x[0] = ox + s * r0 + qx * g; y[0] = oy + cc * r0 + qy * g;
        x[1] = ox + s * r1 + qx * g; y[1] = oy + cc * r1 + qy * g;
        x[2] = ox + s * r1 - qx * g; y[2] = oy + cc * r1 - qy * g;
        x[3] = ox + s * r0 - qx * g; y[3] = oy + cc * r0 - qy * g;
        poly(buf, x, y, 4, 0xFFFF, 120, 1.0f, SCREEN);
    }
}

/* The distance from the centre of the ray at 'a' where it is 'inset' inside
 * the edge. */
static float track_r(float a, float inset)
{
    float x, y;
    track(a, inset, &x, &y, NULL);
    return sqrtf((x - CX) * (x - CX) + (y - CY) * (y - CY));
}

typedef struct {
    int ticks, major;           /* how many marks, every how many a long one */
    const char *nums[4];        /* at 12, 3, 6, 9 (or NULL) */
} subdial_t;

static const subdial_t SUBS[3] = {
    { 60, 5,  { "60", "15", "30", "45" } },     /* small seconds, at 9 */
    { 30, 5,  { "30", NULL, "15", NULL } },     /* chronograph minutes, at 3 */
    { 12, 3,  { "12", "3", "6", "9" } },         /* chronograph hours, at 6 */
};

static void draw_subdial(crono_t *c, const pal_t *p, int which, scratch_t *s)
{
    const subdial_t *sd = &SUBS[which];
    uint16_t *bg = c->bg;
    float cx = G.sub_x[which], cy = G.sub_y[which], R = G.sub_r, k = G.k;
    /* the colours and the grooves' sine as tables, not per pixel */
    uint16_t l_sub[LUT_N], l_wall[LUT_N];
    lut_lit(l_sub, p->sub);
    lut_lit(l_wall, p->metal);
    int8_t groove[32];
    for (int i = 0; i < 32; i++) {
        groove[i] = (int8_t)(127 * sinf(i * (2 * PI_F / 32)));
    }
    const float g_k = 32 / 2.4f;                    /* table steps a pixel of radius */
    /* the recess: snailed (azurage) rings, its wall lit on the far side */
    for (int y = (int)(cy - R - 2); y <= (int)(cy + R + 2); y++) {
        float dy = y + 0.5f - cy;
        for (int x = (int)(cx - R - 2); x <= (int)(cx + R + 2); x++) {
            float dx = x + 0.5f - cx;
            float r = sqrtf(dx * dx + dy * dy);
            if (r > R + 1.5f) continue;
            uint16_t col;
            float ux = dx / (r + 1e-3f), uy = dy / (r + 1e-3f);
            if (r > R - 2.0f) {
                /* the wall: faces inwards, so the side away from the light
                 * catches it */
                float kk = -(ux * LX + uy * LY);
                col = l_wall[LUT_L(0.55f + 0.6f * kk)];
                float cov = R + 0.5f - r;
                if (cov < 1) col = mix(bg[y * W + x], col, (uint32_t)(LV_MAX(0, cov) * 255));
            } else {
                float g = groove[(int)(r * g_k) & 31] * (1.0f / 127);
                float shade = 0.92f + 0.14f * g;
                /* the recess darkens towards the lit wall's foot */
                float kk = (ux * LX + uy * LY);
                shade *= 1.0f - 0.10f * clampf(kk, 0, 1) * clampf((r - R * 0.6f) / (R * 0.4f), 0, 1);
                col = l_sub[LUT_L(shade)];
            }
            bg[y * W + x] = col;
        }
    }
    uint16_t pc = hex(p->sub_print);
    for (int i = 0; i < sd->ticks; i++) {
        float a = 360.0f * i / sd->ticks;
        bool maj = i % sd->major == 0;
        tick(bg, cx, cy, a, maj ? R - 8.5f * k : R - 5.5f * k, R - 2.6f, maj ? 1.4f : 0.8f, pc, maj ? 255 : 200, SCREEN);
    }
    /* the chronograph's minutes: a longer mark at 3, 6 and 9 (a call's
     * billing, on the old ones) */
    if (which == 1) {
        for (int i = 3; i < 30; i += 3) {
            if (i % 5 == 0) continue;
            tick(bg, cx, cy, i * 12.0f, R - 8.0f * k, R - 2.6f, 1.6f, hex(p->accent), 255, SCREEN);
        }
    }
    for (int q = 0; q < 4; q++) {
        if (!sd->nums[q]) continue;
        float x, y;
        polar(cx, cy, R - 15.5f * k, q * 90.0f, &x, &y);
        text(bg, s, sd->nums[q], aos_font_small, 0, x, y, 0, 0.58f * k, pc, 255);
    }
}

/* The date window: a bevelled cut-out with the day's disc behind it. Drawn
 * opaque over its whole box, so it can be drawn again over itself. */
static rect_t date_box(void)
{
    rect_t r = { (int16_t)(G.date_cx - G.date_w / 2 - 3), (int16_t)(G.date_cy - G.date_h / 2 - 3),
                 (int16_t)(G.date_cx + G.date_w / 2 + 3), (int16_t)(G.date_cy + G.date_h / 2 + 3) };
    return r;
}

static void draw_date(crono_t *c, const pal_t *p, scratch_t *s, int mday)
{
    rect_t b = date_box();
    int x0 = (int)(G.date_cx - G.date_w / 2), y0 = (int)(G.date_cy - G.date_h / 2);
    for (int y = b.y0; y < b.y1; y++) {
        for (int x = b.x0; x < b.x1; x++) {
            int ix = x - x0, iy = y - y0;
            uint16_t col;
            if (ix >= 0 && ix < (int)G.date_w && iy >= 0 && iy < (int)G.date_h) {
                /* the disc, with the frame's shadow over its top and left */
                float sh = 1.0f - 0.35f * clampf((3.0f - iy) / 3.0f, 0, 1) - 0.25f * clampf((2.0f - ix) / 2.0f, 0, 1);
                col = lit(p->date_bg, sh);
            } else {
                /* the frame: a polished bevel, lit on top-left facing parts */
                bool top = iy < 0, left = ix < 0, right = ix >= (int)G.date_w;
                float l = top ? 0.55f : left ? 0.7f : right ? 1.35f : 1.5f;
                col = lit(p->metal, l);
            }
            c->bg[y * W + x] = col;
        }
    }
    char num[4];
    snprintf(num, sizeof(num), "%d", mday);
    text(c->bg, s, num, aos_font_body, 0, G.date_cx + 0.5f, G.date_cy + 0.5f, 0, 0.78f * G.k, hex(p->date_fg), 255);
}

/* A clock for the dial's parts: microseconds in the simulator, the uptime's
 * milliseconds on the board (the dial takes hundreds there). */
static uint32_t part_us(void)
{
#ifdef AOS_SIM_BUILTIN
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000000u + ts.tv_nsec / 1000);
#else
    return (uint32_t)aos_hal_uptime_ms() * 1000u;
#endif
}

static void draw_bg(crono_t *c)
{
    /* how long each part takes, for the log: the dial is drawn at every
     * mount, so it is the face's cost to come back from an app */
    uint32_t t[8];
    int nt = 0;
    t[nt++] = part_us();
    const pal_t *p = &c->P;
    memset(c->bg, 0, W * H * sizeof(uint16_t));
    draw_body(c, p);
    t[nt++] = part_us();

    scratch_t s = { 0 };
    scratch_open(&s, c->root);
    draw_bezel_print(c, p, &s);
    t[nt++] = part_us();
    draw_track(c, p);
    t[nt++] = part_us();

    /* the indices: two at 12, one at each hour the subdials leave */
    float k = G.k;
    for (int h = 0; h < 12; h++) {
        if (h == 3 || h == 6 || h == 9) continue;
        float a = h * 30.0f;
        float r1 = track_r(a, G.dial_in + 13 * k);
        if (h == 0) {
            draw_index(c->bg, p, a, -5.2f * k, r1 - 24 * k, r1, 6.5f * k);
            draw_index(c->bg, p, a, 5.2f * k, r1 - 24 * k, r1, 6.5f * k);
        } else {
            draw_index(c->bg, p, a, 0, r1 - 22 * k, r1, 7.0f * k);
        }
    }
    t[nt++] = part_us();
    for (int i = 0; i < 3; i++) {
        draw_subdial(c, p, i, &s);
    }
    t[nt++] = part_us();
    /* the shadow of the date window's frame, then the window */
    {
        rect_t b = date_box();
        float x[4] = { b.x0 + 2.0f, b.x1 + 2.0f, b.x1 + 2.0f, b.x0 + 2.0f };
        float y[4] = { b.y0 + 2.5f, b.y0 + 2.5f, b.y1 + 2.5f, b.y1 + 2.5f };
        poly(c->bg, x, y, 4, 0, 130, 3.0f, SCREEN);
    }
    struct tm now;
    if (c->have_now) {
        now = c->now;
    } else {
        aos_hal_time_now(&now);
    }
    c->date_mday = now.tm_mday;
    draw_date(c, p, &s, now.tm_mday);

    /* the name, under 12 */
    uint16_t pc = hex(p->dial_print);
    text(c->bg, &s, "AmoledOS", aos_font_body, 1, CX, G.brand_y, 0, 0.78f * k, pc, 255);
    text(c->bg, &s, _("CRONÓGRAFO"), aos_font_small, 2, CX, G.word_y, 0, 0.5f * k, pc, 220);
    scratch_close(&s);
    t[nt++] = part_us();
    aos_hal_log("crono", "dial drawn in %u ms (body %u, bezel %u, track %u, indices %u, subdials %u, date+name %u)",
                (unsigned)((t[6] - t[0]) / 1000), (unsigned)((t[1] - t[0]) / 1000), (unsigned)((t[2] - t[1]) / 1000),
                (unsigned)((t[3] - t[2]) / 1000), (unsigned)((t[4] - t[3]) / 1000), (unsigned)((t[5] - t[4]) / 1000),
                (unsigned)((t[6] - t[5]) / 1000));
#ifdef AOS_SIM_BUILTIN
    if (getenv("CRONO_PROF")) {
        printf("[crono] us: body %u, bezel %u, track %u, indices %u, subdials %u, date+name %u\n",
               (unsigned)(t[1] - t[0]), (unsigned)(t[2] - t[1]), (unsigned)(t[3] - t[2]),
               (unsigned)(t[4] - t[3]), (unsigned)(t[5] - t[4]), (unsigned)(t[6] - t[5]));
    }
#endif
}

/* -------------------------------------------------------------------------- */
/* The hands                                                                  */
/* -------------------------------------------------------------------------- */

/* A hand as a list of polygons in its own frame: u along it from the pivot,
 * v across (positive to its clockwise side). */
typedef struct {
    float cx, cy;               /* the pivot */
    float s, c;                 /* sin and -cos of its angle: the direction */
} frame_t;

static inline frame_t hframe(float cx, float cy, float a)
{
    frame_t f = { cx, cy, sinf(a * DEG), -cosf(a * DEG) };
    return f;
}

static inline void hpt(const frame_t *f, float u, float v, float *x, float *y)
{
    /* along (s, c); across (-c, s) */
    *x = f->cx + f->s * u - f->c * v;
    *y = f->cy + f->c * u + f->s * v;
}

/* A faceted (dauphine) hand: two long faces meeting at a ridge, each lit by
 * where it looks, so the hand changes as it turns; and its shadow. */
static void hand_dauphine(uint16_t *buf, const frame_t *f, float len, float tail, float w,
                          float widest, uint32_t c24, bool shadow, rect_t clip, uint32_t sh_alpha)
{
    float u[4] = { len, widest, -tail, -tail };
    float v[4] = { 0, w, w * 0.55f, 0 };
    if (shadow) {
        float x[6], y[6];
        float us[6] = { len, widest, -tail, -tail, widest, len };
        float vs[6] = { 0, w, w * 0.55f, -w * 0.55f, -w, 0 };
        for (int i = 0; i < 5; i++) {
            hpt(f, us[i], vs[i], &x[i], &y[i]);
            x[i] += 3.0f; y[i] += 4.0f;
        }
        poly(buf, x, y, 5, 0, sh_alpha, 3.5f, clip);
        return;
    }
    for (int side = 0; side < 2; side++) {
        float sg = side ? -1.0f : 1.0f;
        float x[4], y[4];
        for (int i = 0; i < 4; i++) {
            hpt(f, u[i], v[i] * sg, &x[i], &y[i]);
        }
        /* the face's normal: tilted to its side */
        float ax = -f->c * sg, ay = f->s * sg;
        float nx = ax * 0.7f, ny = ay * 0.7f, nz = 0.71f;
        uint16_t col = lit(c24, metal_light(nx, ny, nz));
        poly(buf, x, y, 4, col, 255, 1.0f, clip);
    }
}

/* A needle: a thin taper from the tail to the tip, flat colour, a tip. */
static void hand_needle(uint16_t *buf, const frame_t *f, float len, float tail, float w0, float w1,
                        uint16_t col, bool shadow, rect_t clip, float sdx, float sdy)
{
    float u[4] = { -tail, len, len, -tail };
    float v[4] = { w0 * 0.5f, w1 * 0.5f, -w1 * 0.5f, -w0 * 0.5f };
    float x[4], y[4];
    for (int i = 0; i < 4; i++) {
        hpt(f, u[i], v[i], &x[i], &y[i]);
        if (shadow) { x[i] += sdx; y[i] += sdy; }
    }
    poly(buf, x, y, 4, shadow ? 0 : col, shadow ? 120 : 255, shadow ? 2.5f : 1.0f, clip);
}

/* angles, in degrees, from the items' states */
static float st_angle(int it, int32_t st)
{
    switch (it) {
    case IT_SUB_S:  return st * 0.75f;              /* beats of 480 */
    case IT_CHR:    return st * 0.75f;
    case IT_SUB_M:  return st * 12.0f;              /* minutes of 30 */
    case IT_SUB_H:  return st * 0.5f;               /* minutes of 720 */
    case IT_HOUR:   return st * 0.5f;               /* minutes of 720 */
    case IT_MIN:    return st * 1.0f;               /* tens of seconds of 360 */
    default:        return 0;
    }
}

static const int SUB_OF[IT_N] = { -1, -1, 0, 1, 2, -1, -1, -1, -1 };

/* the hands' sizes, at k = 1 */
#define HOUR_LEN    80.0f
#define MIN_LEN     122.0f
#define CHR_LEN     126.0f
#define CHR_TAIL    34.0f

/* The pushers' marks: a short polished bar standing out of the right edge,
 * as much of a pusher as a case-less dial keeps. In by PUSH_IN when pressed. */
#define PUSH_VIS    8.0f                /* how much of it shows, at rest */
#define PUSH_IN     4.0f
#define PUSH_HH     14.0f               /* half its height */

static rect_t push_box(int it)
{
    float py = G.push_y[it == IT_PUSH_A ? 0 : 1];
    rect_t r = { (int16_t)(W - PUSH_VIS - 3), (int16_t)(py - PUSH_HH - 3), W, (int16_t)(py + PUSH_HH + 4) };
    return r;
}

/* Draws one item (and its shadow) into 'big', clipped. */
static void item_draw(crono_t *c, int it, rect_t clip, int pass)
{
    const pal_t *p = &c->P;
    uint16_t *b = c->big;
    float k = G.k;
    if (c->aod) {
        /* dimmed: grey hands, no shadows */
        if (pass != 1) return;
        if (it == IT_HOUR || it == IT_MIN) {
            frame_t f = hframe(CX, CY, st_angle(it, c->st[it]));
            bool hr = it == IT_HOUR;
            float len = (hr ? 78 : 118) * k, w = (hr ? 5.5f : 4.5f) * k;
            float u[5] = { len, 18 * k, -12 * k, -12 * k, 18 * k }, v[5] = { 0, w, w * 0.5f, -w * 0.5f, -w };
            float x[5], y[5];
            for (int i = 0; i < 5; i++) hpt(&f, u[i], v[i], &x[i], &y[i]);
            poly(b, x, y, 5, hr ? rgb(96, 96, 96) : rgb(120, 120, 120), 255, 1.0f, clip);
        } else if (it == IT_SUB_M && c->st[IT_SUB_M] >= 0) {
            frame_t f = hframe(G.sub_x[1], G.sub_y[1], st_angle(it, c->st[it]));
            hand_needle(b, &f, G.sub_r - 5 * k, 6 * k, 2.2f, 1.2f, mix(0, hex(p->accent), 150), false, clip, 0, 0);
        } else if (it == IT_CAP) {
            disc(b, CX, CY, 4.0f * k, rgb(110, 110, 110), 255, 1.0f, clip, false, 0);
        }
        return;
    }

    if (it == IT_PUSH_A || it == IT_PUSH_B) {
        if (pass != 1) return;
        float py = G.push_y[it == IT_PUSH_A ? 0 : 1];
        float x0 = W - (c->st[it] ? PUSH_VIS - PUSH_IN : PUSH_VIS);
        rect_t cl = r_and(clip, push_box(it));
        for (int y = cl.y0; y < cl.y1; y++) {
            float dy = y + 0.5f - py;
            for (int x = cl.x0; x < cl.x1; x++) {
                float fx = x + 0.5f;
                /* a bar with round ends, its far end off the screen */
                float ey = fabsf(dy) - (PUSH_HH - 3), ex = x0 + 3 - fx;
                float dd = (ey > 0 && ex > 0) ? 3 - sqrtf(ex * ex + ey * ey)
                                              : LV_MIN(PUSH_HH - fabsf(dy), fx - x0);
                float cov = dd + 0.5f;
                if (cov <= 0) continue;
                /* shaded as a cylinder lying across the edge */
                float sy = clampf(dy / PUSH_HH, -1, 1);
                float l = metal_light(0, sy * 0.85f, sqrtf(1 - sy * sy * 0.72f));
                if (fx - x0 < 1.6f) l *= 0.7f;                  /* its end */
                if (c->st[it]) l *= 0.75f;
                uint16_t *px = b + y * W + x;
                *px = mix(*px, lit(p->metal, l), cov >= 1 ? 255 : (uint32_t)(cov * 255));
            }
        }
        return;
    }

    int sub = SUB_OF[it];
    if (sub >= 0) {
        float sx = G.sub_x[sub], sy = G.sub_y[sub];
        frame_t f = hframe(sx, sy, st_angle(it, c->st[it]));
        uint16_t col = hex(it == IT_SUB_S ? p->sub_hand : p->accent);
        float len = G.sub_r - 5 * k;
        if (pass == 0) {
            hand_needle(b, &f, len, 8 * k, 2.6f * k, 1.3f, col, true, clip, 1.5f, 2.0f);
            disc(b, sx + 1.5f, sy + 2.0f, 3.6f * k, 0, 110, 2.0f, clip, false, 0);
        } else if (pass == 1) {
            hand_needle(b, &f, len, 8 * k, 2.6f * k, 1.3f, col, false, clip, 0, 0);
            disc(b, sx, sy, 3.4f * k, col, 255, 1.0f, clip, true, it == IT_SUB_S ? p->sub_hand : p->accent);
        }
        return;
    }

    if (it == IT_HOUR || it == IT_MIN) {
        bool hr = it == IT_HOUR;
        frame_t f = hframe(CX, CY, st_angle(it, c->st[it]));
        float len = (hr ? HOUR_LEN : MIN_LEN) * k, tail = (hr ? 14 : 17) * k;
        float w = (hr ? 7.0f : 5.6f) * k, wid = (hr ? 17 : 20) * k;
        if (pass == 0) {
            hand_dauphine(b, &f, len, tail, w, wid, p->hand, true, clip, hr ? 120 : 110);
        } else if (pass == 1) {
            hand_dauphine(b, &f, len, tail, w, wid, p->hand, false, clip, 0);
        }
        return;
    }

    if (it == IT_CHR) {
        frame_t f = hframe(CX, CY, st_angle(it, c->st[it]));
        uint16_t col = hex(p->accent);
        float x, y;
        hpt(&f, -26 * k, 0, &x, &y);
        if (pass == 0) {
            hand_needle(b, &f, CHR_LEN * k, CHR_TAIL * k, 2.6f * k, 1.2f, col, true, clip, 2.5f, 3.5f);
            disc(b, x + 2.5f, y + 3.5f, 4.5f * k, 0, 110, 2.5f, clip, false, 0);
        } else if (pass == 2) {
            hand_needle(b, &f, CHR_LEN * k, CHR_TAIL * k, 2.6f * k, 1.2f, col, false, clip, 0, 0);
            /* the counterweight, a ring */
            disc(b, x, y, 4.6f * k, col, 255, 1.0f, clip, false, 0);
            disc(b, x, y, 2.2f * k, lit(p->accent, 0.45f), 255, 1.0f, clip, false, 0);
        }
        return;
    }

    if (it == IT_CAP && pass == 2) {
        disc(b, CX + 1.5f, CY + 2.0f, 7.0f * k, 0, 90, 2.5f, clip, false, 0);
        disc(b, CX, CY, 6.5f * k, 0, 255, 1.0f, clip, true, p->accent);
        disc(b, CX, CY, 2.6f * k, 0, 255, 1.0f, clip, true, p->metal);
    }
}

/* The box an item covers in the state it is in now. */
static rect_t item_box(const crono_t *c, int it)
{
    float x[8], y[8];
    float k = G.k;
    rect_t none = { 0, 0, 0, 0 };
    if (c->aod) {
        if (it == IT_HOUR || it == IT_MIN) {
            frame_t f = hframe(CX, CY, st_angle(it, c->st[it]));
            float len = (it == IT_HOUR ? 78 : 118) * k;
            hpt(&f, len, 0, &x[0], &y[0]);
            hpt(&f, 18 * k, 6 * k, &x[1], &y[1]);
            hpt(&f, 18 * k, -6 * k, &x[2], &y[2]);
            hpt(&f, -12 * k, 3 * k, &x[3], &y[3]);
            hpt(&f, -12 * k, -3 * k, &x[4], &y[4]);
            return r_points(x, y, 5, 2);
        }
        if (it == IT_SUB_M) {
            if (c->st[it] < 0) {
                return none;
            }
            rect_t r = { (int16_t)(G.sub_x[1] - G.sub_r), (int16_t)(G.sub_y[1] - G.sub_r),
                         (int16_t)(G.sub_x[1] + G.sub_r + 1), (int16_t)(G.sub_y[1] + G.sub_r + 1) };
            return r;
        }
        if (it == IT_CAP) {
            rect_t r = { (int16_t)(CX - 6 * k), (int16_t)(CY - 6 * k), (int16_t)(CX + 7 * k), (int16_t)(CY + 7 * k) };
            return r;
        }
        return none;
    }
    if (it == IT_PUSH_A || it == IT_PUSH_B) {
        return push_box(it);
    }
    int sub = SUB_OF[it];
    if (sub >= 0) {
        float sx = G.sub_x[sub], sy = G.sub_y[sub];
        frame_t f = hframe(sx, sy, st_angle(it, c->st[it]));
        hpt(&f, G.sub_r - 5 * k, 0, &x[0], &y[0]);
        hpt(&f, -8 * k, 0, &x[1], &y[1]);
        x[2] = sx - 4 * k; y[2] = sy - 4 * k;
        x[3] = sx + 6 * k; y[3] = sy + 6.5f * k;
        x[4] = x[0] + 1.5f; y[4] = y[0] + 2.0f;
        x[5] = x[1] + 1.5f; y[5] = y[1] + 2.0f;
        return r_points(x, y, 6, 4);
    }
    if (it == IT_HOUR || it == IT_MIN) {
        bool hr = it == IT_HOUR;
        frame_t f = hframe(CX, CY, st_angle(it, c->st[it]));
        float len = (hr ? HOUR_LEN : MIN_LEN) * k, tail = (hr ? 14 : 17) * k;
        float w = (hr ? 7.0f : 5.6f) * k, wid = (hr ? 17 : 20) * k;
        hpt(&f, len, 0, &x[0], &y[0]);
        hpt(&f, wid, w, &x[1], &y[1]);
        hpt(&f, wid, -w, &x[2], &y[2]);
        hpt(&f, -tail, w * 0.55f, &x[3], &y[3]);
        hpt(&f, -tail, -w * 0.55f, &x[4], &y[4]);
        rect_t r = r_points(x, y, 5, 2);
        for (int i = 0; i < 5; i++) { x[i] += 3.0f; y[i] += 4.0f; }
        return r_or(r, r_points(x, y, 5, 4.5f));
    }
    if (it == IT_CHR) {
        frame_t f = hframe(CX, CY, st_angle(it, c->st[it]));
        hpt(&f, CHR_LEN * k, 0, &x[0], &y[0]);
        hpt(&f, -CHR_TAIL * k, 0, &x[1], &y[1]);
        rect_t r = r_points(x, y, 2, 6 * k);
        x[0] += 2.5f; y[0] += 3.5f; x[1] += 2.5f; y[1] += 3.5f;
        return r_or(r, r_points(x, y, 2, 8 * k));
    }
    if (it == IT_CAP) {
        rect_t r = { (int16_t)(CX - 8 * k), (int16_t)(CY - 8 * k), (int16_t)(CX + 12 * k), (int16_t)(CY + 12 * k) };
        return r;
    }
    return none;
}

/* -------------------------------------------------------------------------- */
/* Putting it on the screen                                                   */
/* -------------------------------------------------------------------------- */

/* dimmed, what is under the hands: black and twelve faint marks */
static void aod_base(crono_t *c, rect_t r)
{
    for (int y = r.y0; y < r.y1; y++) {
        memset(c->big + y * W + r.x0, 0, (size_t)(r.x1 - r.x0) * sizeof(uint16_t));
    }
    float k = G.k;
    for (int h = 0; h < 12; h++) {
        uint16_t col = h == 0 ? rgb(110, 110, 110) : rgb(70, 70, 70);
        float a = h * 30.0f;
        float r1 = track_r(a, G.dial_in + 12 * k), r0 = r1 - 18 * k;
        if (h == 0) {
            for (int s = -1; s <= 1; s += 2) {
                float x[4] = { CX + s * 5 * k - 1.5f, CX + s * 5 * k + 1.5f, CX + s * 5 * k + 1.5f, CX + s * 5 * k - 1.5f };
                float y[4] = { CY - r1, CY - r1, CY - r0, CY - r0 };
                poly(c->big, x, y, 4, col, 255, 1.0f, r);
            }
        } else {
            tick(c->big, CX, CY, a, r0 + 2 * k, r1, 3.0f, col, 255, r);
        }
    }
    if (c->st[IT_SUB_M] >= 0) {
        /* the chronograph is not at zero: its minutes' ring, faint */
        for (int i = 0; i < 6; i++) {
            tick(c->big, G.sub_x[1], G.sub_y[1], i * 60.0f, G.sub_r - 7 * k, G.sub_r - 2, 1.6f,
                 rgb(60, 60, 60), 255, r);
        }
    }
}

static void render(crono_t *c, rect_t r)
{
    if (r_empty(r)) {
        return;
    }
    if (c->aod) {
        aod_base(c, r);
    } else {
        for (int y = r.y0; y < r.y1; y++) {
            memcpy(c->big + y * W + r.x0, c->bg + y * W + r.x0, (size_t)(r.x1 - r.x0) * sizeof(uint16_t));
        }
    }
    /* shadows, then the hands under the chronograph's, then it and the cap */
    for (int pass = 0; pass < 3; pass++) {
        for (int it = 0; it < IT_N; it++) {
            if (r_meet(c->box[it], r)) {
                item_draw(c, it, r, pass);
            }
        }
    }
}

/* Sends the rows y0..y1 to the panel, or tells LVGL about the box. */
static void present(crono_t *c, rect_t r)
{
    if (r_empty(r)) {
        return;
    }
    if (c->strip[0] && aos_watchface_can_blit()) {
        int y = r.y0;
        for (; y < r.y1; y += STRIP) {
            int rows = LV_MIN(STRIP, r.y1 - y);
            uint16_t *buf = c->strip[c->flip ^= 1];
            const uint16_t *src = c->big + y * W;
            for (int i = 0; i < rows * W; i++) {
                uint16_t v = src[i];
                buf[i] = (uint16_t)((v >> 8) | (v << 8));
            }
            if (!aos_hal_display_blit(0, y, W, rows, buf)) {
                break;
            }
        }
        if (y >= r.y1) {
            return;
        }
        r.y0 = (int16_t)y;
    }
    lv_area_t a = { r.x0, r.y0, r.x1 - 1, r.y1 - 1 };
    lv_obj_invalidate_area(c->canvas, &a);
}

static void dirty_add(crono_t *c, rect_t r)
{
    if (r_empty(r)) {
        return;
    }
    /* merged with any box it touches: fewer, larger boxes; the panel is sent
     * whole rows anyway */
    for (int i = 0; i < c->ndirty; i++) {
        if (r_meet(c->dirty[i], r)) {
            rect_t m = r_or(c->dirty[i], r);
            c->dirty[i] = c->dirty[--c->ndirty];
            dirty_add(c, m);
            return;
        }
    }
    if (c->ndirty < (int)(sizeof(c->dirty) / sizeof(c->dirty[0]))) {
        c->dirty[c->ndirty++] = r;
    } else {
        c->dirty[0] = r_or(c->dirty[0], r);
    }
}

/* An item takes a new state: its old box and its new one get drawn again. */
static void item_set(crono_t *c, int it, int32_t st)
{
    if (c->st[it] == st) {
        return;
    }
    c->st[it] = st;
    if (!c->drawn) {
        return;
    }
    rect_t old = c->box[it];
    c->box[it] = item_box(c, it);
    dirty_add(c, old);
    dirty_add(c, c->box[it]);
}

static void flush(crono_t *c)
{
    if (!c->drawn) {
        c->ndirty = 0;
        return;
    }
    /* rows: boxes that share rows are sent as one band */
    for (int i = 0; i < c->ndirty; i++) {
        render(c, c->dirty[i]);
    }
    if (c->strip[0] && aos_watchface_can_blit()) {
        for (int i = 0; i < c->ndirty; i++) {
            for (int j = i + 1; j < c->ndirty; j++) {
                if (c->dirty[j].y0 < c->dirty[i].y1 && c->dirty[i].y0 < c->dirty[j].y1) {
                    c->dirty[i] = r_or(c->dirty[i], c->dirty[j]);
                    c->dirty[j] = c->dirty[--c->ndirty];
                    j = i;
                }
            }
        }
    }
    for (int i = 0; i < c->ndirty; i++) {
        present(c, c->dirty[i]);
    }
#ifdef AOS_SIM_BUILTIN
    if (c->bench && c->ndirty && !c->aod) {
        /* rows as the board sends them: whole rows, boxes sharing rows once */
        uint8_t row[H] = { 0 };
        for (int i = 0; i < c->ndirty; i++) {
            memset(row + c->dirty[i].y0, 1, (size_t)(c->dirty[i].y1 - c->dirty[i].y0));
            c->b_px += (uint32_t)((c->dirty[i].x1 - c->dirty[i].x0) * (c->dirty[i].y1 - c->dirty[i].y0));
        }
        for (int y = 0; y < H; y++) c->b_rows += row[y];
        c->b_draws++;
    }
    uint32_t t = up_ms();
    if (c->bench && t - c->b_t0 >= 5000) {
        printf("[crono] %.1f draws/s, %u rows/s sent (%.0f %% of a screen a second), %u px/s drawn\n",
               c->b_draws * 1000.0 / (t - c->b_t0), (unsigned)(c->b_rows * 1000 / (t - c->b_t0)),
               100.0 * c->b_rows * 1000 / (t - c->b_t0) / H, (unsigned)(c->b_px * 1000 / (t - c->b_t0)));
        c->b_t0 = t;
        c->b_draws = c->b_rows = c->b_px = 0;
    }
#endif
    c->ndirty = 0;
}

/* Everything again: the dial (unless dimmed), every item, all of it sent. */
static void repaint(crono_t *c)
{
    for (int it = 0; it < IT_N; it++) {
        c->box[it] = item_box(c, it);
    }
    c->drawn = true;
    c->ndirty = 0;
    render(c, SCREEN);
    present(c, SCREEN);
}

/* -------------------------------------------------------------------------- */
/* The chronograph                                                            */
/* -------------------------------------------------------------------------- */

static uint32_t elapsed(const crono_t *c)
{
    uint32_t e = c->acc_ms;
    if (c->run) {
        e += up_ms() - c->t0_up;
    }
    return e;
}

/* The preference: "run,acc_ms,start_epoch,start_uptime". The start is kept
 * twice: by the uptime, exact within this boot, and by the clock, to go on
 * across a restart. With the clock not set yet the epoch is 0. */
static void save(const crono_t *c)
{
    char s[64];
    int32_t ep = 0;
    if (aos_hal_time_is_valid()) {
        ep = (int32_t)time(NULL) - (int32_t)((up_ms() - c->t0_up) / 1000);
    }
    snprintf(s, sizeof(s), "%d,%u,%ld,%u", c->run ? 1 : 0, (unsigned)c->acc_ms,
             (long)ep, (unsigned)c->t0_up);
    aos_hal_pref_set_str(PREF_KEY, s);
}

static void load(crono_t *c)
{
    char s[64] = "";
    c->run = false;
    c->acc_ms = 0;
    if (!aos_hal_pref_get_str(PREF_KEY, s, sizeof(s))) {
        return;
    }
    int run = 0;
    unsigned acc = 0, up0 = 0;
    long ep0 = 0;
    if (sscanf(s, "%d,%u,%ld,%u", &run, &acc, &ep0, &up0) != 4) {
        return;
    }
    c->acc_ms = acc;
    c->run = run != 0;
    if (!c->run) {
        return;
    }
    uint32_t now_up = up_ms();
    int32_t now_ep = (int32_t)time(NULL);
    int32_t by_clock = now_ep - (int32_t)ep0;                   /* s since the start */
    /* signed: a start re-anchored after a restart may lie before this
     * boot's zero, and wrap */
    int32_t d_up = (int32_t)(now_up - up0);
    bool clock = ep0 != 0 && aos_hal_time_is_valid();
    /* the same boot: the clock agrees with the uptime on how long ago the
     * start was; with no clock, the uptime has not gone back */
    bool same_boot = clock ? d_up >= 0 && abs(by_clock - d_up / 1000) <= 3
                           : now_up >= up0;
    if (same_boot) {
        c->t0_up = up0;
        return;
    }
    if (!clock || by_clock < 0) {
        /* a restart with no clock to time it by: stopped where it was */
        c->run = false;
    } else {
        /* the counters go round every twelve hours anyway */
        uint32_t ms = (uint32_t)by_clock % (TWELVE_H / 1000) * 1000;
        c->t0_up = now_up - ms;
    }
    save(c);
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
            snprintf(out, n, "%.*s/" CFG_FILE, (int)(slash - path), path);
            return;
        }
    }
    snprintf(out, n, "%s/" CFG_FILE, aos_hal_path_data());
}

/* Reads the file; true if the palette changed. */
static bool cfg_load(crono_t *c)
{
    int fondo = 1, metal = METAL_ACERO, forma = FORMA_REDONDA;
    bool fondo_set = false;
    bool sweep = false;
    char path[128];
    cfg_path(path, sizeof(path));
    FILE *f = fopen(path, "r");
    if (f) {
        char txt[256];
        size_t got = fread(txt, 1, sizeof(txt) - 1, f);
        fclose(f);
        txt[got] = '\0';
        char *line = txt;
        while (line && *line) {
            char *next = strchr(line, '\n');
            if (next) *next++ = '\0';
            size_t n = strlen(line);
            if (n && line[n - 1] == '\r') line[--n] = '\0';
            char *eq = strchr(line, '=');
            if (eq) {
                *eq = '\0';
                const char *v = eq + 1;
                if (strcmp(line, "fondo") == 0) {
                    for (int i = 0; i < NFONDOS; i++) {
                        if (strcmp(v, FONDOS[i].key) == 0) { fondo = i; fondo_set = true; }
                    }
                } else if (strcmp(line, "metal") == 0) {
                    metal = strcmp(v, "oro") == 0 ? METAL_ORO : METAL_ACERO;
                } else if (strcmp(line, "paleta") == 0 && !fondo_set) {
                    /* the first Crono's three palettes */
                    if (strcmp(v, "ebano") == 0) { fondo = 5; metal = METAL_ORO; }
                    else if (strcmp(v, "panda") == 0) { fondo = 0; metal = METAL_ACERO; }
                    else { fondo = 1; metal = METAL_ACERO; }
                } else if (strcmp(line, "forma") == 0) {
                    forma = strcmp(v, "pantalla") == 0 ? FORMA_PANTALLA : FORMA_REDONDA;
                } else if (strcmp(line, "segundero") == 0) {
                    sweep = strcmp(v, "barrido") == 0;
                }
            }
            line = next;
        }
    }
#ifdef AOS_SIM_BUILTIN
    const char *e = getenv("CRONO_FONDO");
    if (e) {
        for (int i = 0; i < NFONDOS; i++) {
            if (strcmp(e, FONDOS[i].key) == 0) fondo = i;
        }
    }
    e = getenv("CRONO_METAL");
    if (e) {
        metal = strcmp(e, "oro") == 0 ? METAL_ORO : METAL_ACERO;
    }
    e = getenv("CRONO_FORMA");
    if (e) {
        forma = strcmp(e, "pantalla") == 0 ? FORMA_PANTALLA : FORMA_REDONDA;
    }
#endif
    c->sweep = sweep;
    bool changed = fondo != c->fondo || metal != c->metal || forma != c->forma;
    c->fondo = fondo;
    c->metal = metal;
    palette(&c->P, fondo, metal);
    if (forma != c->forma) {
        c->forma = forma;
        geo_set(forma);
    }
    return changed;
}

/* The clock as the face reads it: the watch's, or, in the simulator with
 * CRONO_HORA="HH:MM:SS", that time going on from when the face was made. */
static void now_tm(const crono_t *c, const struct tm *in, struct tm *out)
{
    *out = *in;
#ifdef AOS_SIM_BUILTIN
    if (c->shift) {
        struct tm t = *in;
        time_t s = mktime(&t) + c->shift;
        localtime_r(&s, out);
    }
#else
    (void)c;
#endif
}

/* -------------------------------------------------------------------------- */
/* Keeping the hands where they belong                                        */
/* -------------------------------------------------------------------------- */

/* The slow hands: hour, minute, the chronograph's hours and minutes. */
static void update_slow(crono_t *c)
{
    if (!c->have_now) {
        return;
    }
    const struct tm *t = &c->now;
    int32_t hm = (t->tm_hour % 12) * 60 + t->tm_min;
    item_set(c, IT_HOUR, hm);
    if (c->aod) {
        item_set(c, IT_MIN, t->tm_min * 6);
    } else {
        item_set(c, IT_MIN, (t->tm_min * 60 + t->tm_sec) / 10);
    }
    uint32_t e = elapsed(c) % TWELVE_H;
    int32_t mins = (int32_t)(e / 60000);
    if (c->aod) {
        item_set(c, IT_SUB_M, c->run || e ? mins % 30 : -1);
    } else {
        item_set(c, IT_SUB_M, mins % 30);
        item_set(c, IT_SUB_H, mins % 720);
    }
}

/* The beating hands: the chronograph's seconds and the small seconds. */
static void update_beats(crono_t *c)
{
    uint32_t now = up_ms();
    int32_t ep = (int32_t)time(NULL) + c->shift;
    if (ep != c->last_epoch) {
        c->last_epoch = ep;
        c->sec_up = now;
    }
    int32_t sec = ep % 60;
    if (sec < 0) sec += 60;
    int32_t beat = sec * 8;
    if (c->run || c->sweep) {
        /* One escapement drives both: with the chronograph running, the
         * small seconds beats on the chronograph's beats, so the two move in
         * the same frame. The wall clock's milliseconds at that beat: */
        uint32_t at = c->run ? now - (now - c->t0_up) % BEAT_MS : now;
        int32_t ms = sec * 1000 + (int32_t)(at - c->sec_up);
        if (ms < 0) ms += 60000;
        if ((int32_t)(at - c->sec_up) >= 1000) ms = sec * 1000 + 999;
        beat = (ms / BEAT_MS) % 480;
    }
    item_set(c, IT_SUB_S, beat);
    uint32_t e = elapsed(c);
    item_set(c, IT_CHR, (int32_t)((e / BEAT_MS) % 480));
    /* the minute counter jumps the moment the seconds pass 60 */
    uint32_t mins = (e % TWELVE_H) / 60000;
    item_set(c, IT_SUB_M, (int32_t)(mins % 30));
    item_set(c, IT_SUB_H, (int32_t)(mins % 720));
}

/* -------------------------------------------------------------------------- */
/* The face's callbacks                                                       */
/* -------------------------------------------------------------------------- */

static void *create(lv_obj_t *root)
{
    crono_t *c = calloc(1, sizeof(*c));
    if (!c) {
        return NULL;
    }
    c->root = root;
    c->bg = malloc(W * H * sizeof(uint16_t));
    c->big = malloc(W * H * sizeof(uint16_t));
    if (!c->bg || !c->big) {
        free(c->bg);
        free(c->big);
        free(c);
        return NULL;
    }
#ifndef AOS_SIM_BUILTIN
    for (int i = 0; i < 2; i++) {
        c->strip[i] = heap_caps_malloc(W * STRIP * sizeof(uint16_t), MALLOC_CAP_SPIRAM);
    }
    if (!c->strip[0] || !c->strip[1]) {
        heap_caps_free(c->strip[0]);
        heap_caps_free(c->strip[1]);
        c->strip[0] = c->strip[1] = NULL;
    }
#endif
    c->fondo = -1;
    c->metal = -1;
    c->forma = -1;
    cfg_load(c);
    c->cfg_ms = up_ms();
    load(c);
#ifdef AOS_SIM_BUILTIN
    /* CRONO_DEMO="<ms>[,run]": the chronograph at that count, for captures */
    c->bench = getenv("CRONO_BENCH") != NULL;
    c->b_t0 = up_ms();
    const char *demo = getenv("CRONO_DEMO");
    if (demo) {
        c->acc_ms = (uint32_t)strtoul(demo, NULL, 10);
        c->run = strstr(demo, ",run") != NULL;
        c->t0_up = up_ms();
    }
#endif
    for (int i = 0; i < IT_N; i++) {
        c->st[i] = 0;
    }
#ifdef AOS_SIM_BUILTIN
    const char *hora = getenv("CRONO_HORA");
    if (hora) {
        int hh = 0, mm = 0, ss = 0;
        struct tm t;
        aos_hal_time_now(&t);
        if (sscanf(hora, "%d:%d:%d", &hh, &mm, &ss) >= 2) {
            c->shift = ((hh - t.tm_hour) * 60 + (mm - t.tm_min)) * 60 + (ss - t.tm_sec);
        }
    }
#endif
    struct tm t0;
    aos_hal_time_now(&t0);
    now_tm(c, &t0, &c->now);
    c->have_now = true;
    c->last_epoch = (int32_t)time(NULL) + c->shift;
    c->sec_up = up_ms();
    c->lit_ms = up_ms();

    draw_bg(c);
    c->canvas = lv_canvas_create(root);
    lv_canvas_set_buffer(c->canvas, c->big, W, H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(c->canvas, 0, 0);
    lv_obj_remove_flag(c->canvas, LV_OBJ_FLAG_CLICKABLE);

    update_slow(c);
    update_beats(c);
    repaint(c);
    return c;
}

static void refresh(void *ctx, const struct tm *now)
{
    crono_t *c = ctx;
    if (!c) {
        return;
    }
    now_tm(c, now, &c->now);
    c->have_now = true;
    if (!c->aod) {
        uint32_t t = up_ms();
        if (t - c->cfg_ms >= CFG_EVERY) {
            c->cfg_ms = t;
            if (cfg_load(c)) {
                draw_bg(c);
                repaint(c);
                return;
            }
        }
        if (c->now.tm_mday != c->date_mday) {
            scratch_t s = { 0 };
            scratch_open(&s, c->root);
            c->date_mday = c->now.tm_mday;
            draw_date(c, &c->P, &s, c->now.tm_mday);
            scratch_close(&s);
            dirty_add(c, date_box());
        }
    }
    update_slow(c);
    flush(c);
}

static void frame(void *ctx, uint32_t dt_ms)
{
    (void)dt_ms;
    crono_t *c = ctx;
    if (!c || c->aod) {
        return;
    }
    update_beats(c);
    flush(c);
}

static void set_aod(void *ctx, bool aod)
{
    crono_t *c = ctx;
    if (!c || c->aod == aod) {
        return;
    }
    c->aod = aod;
    c->press = 0;
    c->st[IT_PUSH_A] = c->st[IT_PUSH_B] = 0;
    if (!aod) {
        c->lit_ms = up_ms();
        /* a save from the page while it was dark shows now */
        if (cfg_load(c)) {
            draw_bg(c);
        }
        c->cfg_ms = up_ms();
        struct tm t;
        aos_hal_time_now(&t);
        now_tm(c, &t, &c->now);
        if (c->now.tm_mday != c->date_mday) {
            scratch_t s = { 0 };
            scratch_open(&s, c->root);
            c->date_mday = c->now.tm_mday;
            draw_date(c, &c->P, &s, c->now.tm_mday);
            scratch_close(&s);
        }
    }
    /* the states are worked out again for this look, then all of it drawn */
    c->drawn = false;
    for (int i = 0; i < IT_N; i++) {
        c->st[i] = INT32_MIN;
    }
    c->st[IT_PUSH_A] = c->st[IT_PUSH_B] = 0;
    update_slow(c);
    if (!aod) {
        update_beats(c);
    } else {
        c->st[IT_CHR] = c->st[IT_SUB_S] = c->st[IT_SUB_H] = 0;
    }
    c->st[IT_CAP] = 0;
    repaint(c);
}

/* Which pusher (1 or 2) a point is on, 0 for none: only a band along the
 * right edge, by the marks at 2 and 4 o'clock. In the round dial that is the
 * black corner and the bezel's rim; in the screen's shape the bezel. The dial
 * itself never is. */
static int hit(int x, int y)
{
    if (x < W - HIT_X) {
        return 0;
    }
    for (int i = 0; i < 2; i++) {
        if (abs(y - (int)G.push_y[i]) <= HIT_DY) {
            return i + 1;
        }
    }
    return 0;
}

static void pusher(crono_t *c, int which, bool in)
{
    item_set(c, which == 1 ? IT_PUSH_A : IT_PUSH_B, in ? 1 : 0);
    flush(c);
}

/* A push is: the finger comes down on a pusher, stays on it, and comes up
 * within HIT_MS. The pusher goes in under the finger and the chronograph
 * answers as it comes out, like the real one. A long press is the picker's
 * (the pusher comes back out), a slide is nothing, and the touch that lit
 * the screen is not a push. Reset works only with the chronograph stopped. */
static bool touch(void *ctx, aos_face_touch_t what, int x, int y)
{
    crono_t *c = ctx;
    if (!c || c->aod) {
        return false;
    }
    uint32_t now = up_ms();
    switch (what) {
    case AOS_FACE_TOUCH_PRESS: {
        int h = hit(x, y);
        if (!h || now - c->lit_ms < WAKE_MS) {
            return false;
        }
        c->press = h;
        c->press_ms = now;
        c->press_x = (int16_t)x;
        c->press_y = (int16_t)y;
        pusher(c, h, true);
        return true;
    }
    case AOS_FACE_TOUCH_MOVE:
        if (c->press && (abs(x - c->press_x) > HIT_MOVE || abs(y - c->press_y) > HIT_MOVE ||
                         hit(x, y) != c->press)) {
            pusher(c, c->press, false);
            c->press = 0;
        }
        return c->press != 0;
    case AOS_FACE_TOUCH_RELEASE: {
        int h = c->press;
        if (!h) {
            return false;
        }
        c->press = 0;
        bool push = now - c->press_ms <= HIT_MS;
        if (push && h == 1) {
            if (c->run) {
                c->acc_ms = elapsed(c);
                c->run = false;
            } else {
                c->t0_up = now;
                c->run = true;
            }
            save(c);
        } else if (push && h == 2 && !c->run && c->acc_ms) {
            c->acc_ms = 0;
            save(c);
        }
        item_set(c, h == 1 ? IT_PUSH_A : IT_PUSH_B, 0);
        update_beats(c);
        flush(c);
        return true;
    }
    case AOS_FACE_TOUCH_TAP:
        /* already done on the release: the tap only must not do more */
        return hit(x, y) != 0;
    case AOS_FACE_TOUCH_LONG:
        if (c->press) {
            pusher(c, c->press, false);
            c->press = 0;
        }
        return false;
    default:
        return false;
    }
}

static void destroy(void *ctx)
{
    crono_t *c = ctx;
    if (!c) {
        return;
    }
    /* the canvas goes with the root; its buffer is ours */
#ifndef AOS_SIM_BUILTIN
    if (c->strip[0]) {
        /* the last strip may still be on its way to the panel */
        uint32_t t0 = up_ms();
        while (up_ms() - t0 < 3) {
        }
        heap_caps_free(c->strip[0]);
        heap_caps_free(c->strip[1]);
    }
#endif
    free(c->bg);
    free(c->big);
    free(c);
}

static bool crono_get(aos_watchface_t *face)
{
    face->id       = FACE_ID;
    face->name     = N_("Crono");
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

AOS_FACE_ENTRY(crono_get);
