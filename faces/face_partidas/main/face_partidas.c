/*
 * AmoledOS - Departures: the board of an airport (or a station) in
 * split-flap letters.
 *
 * At the top, the time in four big flaps. Under it, four to six
 * "departures" to other cities, two rows of small flaps each:
 *
 *     14:05 MADRID
 *     AO 214  BOARDING
 *
 * The departure time is the local time of that city right now, worked out
 * from its POSIX TZ string with World's code (face_mundo/main/mundo_tz.h,
 * included, not copied): the watch's own time zone is never touched. The
 * flight code is made up from the city's name; the status comes from how
 * long that city has to go to its next departure, which is on the hour
 * there, every one, two or three hours (also from the name): more than 20
 * minutes, on time; 6 to 20, boarding; the last 5, delayed. The rows are sorted by
 * their time, like a real board, so a city that crosses midnight goes to
 * the top and every row under it flips.
 *
 * The flaps: every cell has a drum of characters (the letters, the digits
 * and a few signs; the time's digits only the ten digits) and, when its
 * target changes, turns forward through it one flap at a time: the old top
 * half falls over the hinge, then the new bottom half lands, two frames a
 * flap. The cells of a row start one after another, left to right. Each
 * landing can make a short click on the speaker (from the page).
 *
 * Drawing, at full resolution, in PSRAM: the canvas is the board; a cell
 * that turns copies its empty tile and paints its halves over it, and only
 * the rows it covers are presented: straight to the panel when nothing is
 * over the face, through LVGL otherwise. When no cell turns, frame() draws
 * nothing. The glyphs are rasterised once per character, when first used.
 *
 * Dimmed: black, the time alone in grey, moved a few pixels every minute.
 *
 * Settings: face_partidas.cfg beside the face, key=value lines written by
 * its page in the portal (estilo, modo, sonido, c1..c6). Read when the face
 * is made, when the screen lights, and every 10 s while it is lit.
 *
 * In the simulator (getenv() is NULL on the board):
 *   PARTIDAS_FECHA="2026-12-21 11:59:56"  that UTC moment at the start
 *   PARTIDAS_ESTILO, PARTIDAS_MODO, PARTIDAS_N   override the file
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

#include "../../face_mundo/main/mundo_tz.h"

#define FACE_ID     "face.partidas"
#define CFG_FILE    "face_partidas.cfg"
#define FRAME_MS    30

#define W           368
#define H           448
#define STRIP       20                  /* rows the panel takes at a time */
#define MAXDIRTY    32
#define MAXP        8

#define MAXCITY     6
#define MINCITY     4
#define CITY_NAME   32
#define TZ_MAX      64

/* The small flaps: two rows of 25 for each departure */
#define COLS        25
#define S_TW        13
#define S_TH        21
#define S_PITCH     14
#define S_X0        ((W - COLS * S_PITCH + 1) / 2)
#define LINE_GAP    2
#define ENTRY_H     (S_TH * 2 + LINE_GAP)

/* The big ones: the time */
#define B_TW        72
#define B_TH        96
#define CLOCK_Y     38
#define ROWS_Y0     146
#define ROWS_Y1     444

/* The fields of a departure, in cells */
#define F_TIME      0                   /* line A: HH:MM, then the city */
#define F_DEST      6
#define DEST_LEN    (COLS - F_DEST)
#define F_CODE      0                   /* line B: the code, then the status */
#define CODE_LEN    6
#define F_STAT      8
#define STAT_LEN    (COLS - F_STAT)

#define MAXGLYPH    80

typedef struct {
    int16_t x0, y0, x1, y1;             /* x1, y1 exclusive */
} rect_t;

static const rect_t SCREEN = { 0, 0, W, H };

/* -------------------------------------------------------------------------- */
/* The drums                                                                  */
/* -------------------------------------------------------------------------- */

/* Latin-1. A cell turns forward through its drum; a target that is not on
 * it (or a cell that shows something off it) is reached in one flap. */
static const char DRUM_ALL[] =
    " ABCDEFGHIJKLMN\xD1OPQRSTUVWXYZ\xC4\xD6\xDC" "0123456789.-:/'&()";
static const char DRUM_DIG[] = "0123456789";

enum { DR_ALL, DR_DIG, N_DRUMS };
static const char *const DRUMS[N_DRUMS] = { DRUM_ALL, DRUM_DIG };

/* -------------------------------------------------------------------------- */
/* Styles                                                                     */
/* -------------------------------------------------------------------------- */

typedef struct {
    const char *key;
    uint32_t ink, boarding, delayed;
    uint32_t top_hi, top_lo, bot_hi, bot_lo;    /* the flaps' gradients */
} style_t;

static const style_t STYLES[] = {
    { "amarillo", 0xFFC62E, 0x46E07A, 0xFF5B47, 0x2A2A2C, 0x1F1F21, 0x1B1B1D, 0x141416 },
    { "blanco",   0xF2F2F0, 0x46E07A, 0xFF5B47, 0x2A2A2C, 0x1F1F21, 0x1B1B1D, 0x141416 },
    { "verde",    0x4DFF7C, 0xFFD23F, 0xFF5B47, 0x202622, 0x181D19, 0x151916, 0x0F1210 },
};
#define N_STYLES    (int)(sizeof(STYLES) / sizeof(STYLES[0]))
#define AOD_INK     0x7A7A7A
#define DIM_INK     0x8A8A8E

/* Where the departures go and what they are called */
enum { MODE_AIR, MODE_TRAIN };

enum { ST_ONTIME, ST_BOARDING, ST_DELAYED, N_ST };

static const char *const STATUS[2][N_ST] = {
    { N_("A horario"), N_("Embarcando"), N_("Demorado") },
    { N_("A horario"), N_("En andén"),   N_("Demorado") },
};

static const char *const MONTHS[12] = {
    N_("ENE"), N_("FEB"), N_("MAR"), N_("ABR"), N_("MAY"), N_("JUN"),
    N_("JUL"), N_("AGO"), N_("SEP"), N_("OCT"), N_("NOV"), N_("DIC"),
};

/* Without a settings file: six cities, named in the watch's language */
static const struct {
    const char *name, *tz;
} DEFAULT_CITIES[MAXCITY] = {
    { N_("Madrid"),     "CET-1CEST,M3.5.0,M10.5.0/3" },
    { N_("Londres"),    "GMT0BST,M3.5.0/1,M10.5.0" },
    { N_("Nueva York"), "EST5EDT,M3.2.0,M11.1.0" },
    { N_("Tokio"),      "JST-9" },
    { N_("Sídney"),     "AEST-10AEDT,M10.1.0,M4.1.0/3" },
    { N_("Dubái"),      "<+04>-4" },
};

/* -------------------------------------------------------------------------- */
/* The face                                                                   */
/* -------------------------------------------------------------------------- */

enum { K_SMALL, K_BIG, N_KINDS };

typedef struct {
    int      tw, th, mid, hinge;        /* the hinge rows: [mid, mid + hinge) */
    float    scale;
    const lv_font_t *font;
    float    cy;                        /* the caps' centre in the raster */
    uint16_t *tile;                     /* the empty flap, tw x th */
    uint8_t  *slab;                     /* glyph masks, MAXGLYPH of tw x th */
    uint8_t  slot[256];                 /* char -> slot + 1 */
    int      nslots, maxslots;
} kind_t;

typedef struct {
    int16_t  x, y;
    uint8_t  kind, drum;
    uint8_t  cur, nxt, tgt;             /* Latin-1 */
    uint8_t  phase;                     /* 0 still, 1 top falling, 2 bottom landing */
    uint8_t  delay;                     /* frames before it starts */
    uint16_t ink;
} cell_t;

typedef struct {
    char  name[CITY_NAME];
    uint32_t hash;                      /* of the name as written, or the default's own */
    char  tzs[TZ_MAX];
    tz_t  tz;
} city_t;

typedef struct {
    int    style, mode, n;
    bool   sound;
    city_t city[MAXCITY];
} cfg_t;

#define SCR_W 220
#define SCR_H 72

typedef struct {
    lv_obj_t      *canvas;
    lv_draw_buf_t *buf;
    int            tw, th;
} scratch_t;

typedef struct {
    lv_obj_t  *root, *canvas;
    uint16_t  *big;
    uint16_t  *strip[2];
    int        flip;
    bool       no_blit;
    lv_area_t  dirty[MAXDIRTY];
    int        ndirty;

    scratch_t  scr;
    kind_t     kind[N_KINDS];
    cell_t    *cells;
    int        ncells;
    int        clock0, rows0;           /* the first cell of each part */
    int        nrows;                   /* departures laid out */

    cfg_t      cfg;
    char       cfg_sig[512];
    uint32_t   cfg_ms;
    bool       aod;
    int        aod_min;
    int        hdr_day;                 /* the date in the header */
    int32_t    tshift;                  /* PARTIDAS_FECHA */
    uint32_t   rnd;
    uint32_t   click_ms;
} pt_t;

static inline uint32_t up_ms(void)
{
    return (uint32_t)aos_hal_uptime_ms();
}

static inline int imin(int a, int b) { return a < b ? a : b; }
static inline int imax(int a, int b) { return a > b ? a : b; }
static inline float minf(float a, float b) { return a < b ? a : b; }
static inline float maxf(float a, float b) { return a > b ? a : b; }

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

/* c darkened to t of 256 */
static inline uint16_t dim565(uint16_t c, uint32_t t)
{
    return mix565(0, c, t);
}

static uint32_t lerp_rgb(uint32_t a, uint32_t b, float t)
{
    int r = (int)(((a >> 16) & 255) + ((((int)(b >> 16) & 255) - (int)((a >> 16) & 255)) * t));
    int g = (int)(((a >> 8) & 255) + ((((int)(b >> 8) & 255) - (int)((a >> 8) & 255)) * t));
    int bl = (int)((a & 255) + ((((int)b & 255) - (int)(a & 255)) * t));
    return (uint32_t)(r << 16 | g << 8 | bl);
}

/* A convex polygon with soft edges (face_lcd's) */
static void fill_poly(uint16_t *buf, const float *px, const float *py, int n,
                      uint16_t col, rect_t clip)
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
    rect_t r = { (int16_t)floorf(minx - 1), (int16_t)floorf(miny - 1),
                 (int16_t)ceilf(maxx + 1), (int16_t)ceilf(maxy + 1) };
    r = r_and(r, clip);
    if (r_empty(r)) {
        return;
    }
    float ex[MAXP], ey[MAXP], ec[MAXP];
    float sgn = area >= 0 ? 1.0f : -1.0f;
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        float vx = px[j] - px[i], vy = py[j] - py[i];
        float len = sqrtf(vx * vx + vy * vy);
        if (len < 1e-4f) {
            ex[i] = ey[i] = 0;
            ec[i] = 1e6f;
            continue;
        }
        ex[i] = -vy / len * sgn;
        ey[i] = vx / len * sgn;
        ec[i] = -(ex[i] * px[i] + ey[i] * py[i]);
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
            uint32_t a = d >= 0.5f ? 256 : (uint32_t)((d + 0.5f) * 256);
            row[x] = mix565(row[x], col, a);
        }
    }
}

static float rrect_sdf(float px, float py, float x0, float y0, float x1, float y1, float rad)
{
    float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f;
    float hx = (x1 - x0) * 0.5f - rad, hy = (y1 - y0) * 0.5f - rad;
    float qx = fabsf(px - cx) - hx, qy = fabsf(py - cy) - hy;
    float ox = maxf(qx, 0), oy = maxf(qy, 0);
    return sqrtf(ox * ox + oy * oy) + minf(maxf(qx, qy), 0) - rad;
}

static void fill_rrect(uint16_t *buf, float x0, float y0, float x1, float y1, float rad,
                       uint16_t col)
{
    rect_t c = { (int16_t)floorf(x0), (int16_t)floorf(y0), (int16_t)ceilf(x1), (int16_t)ceilf(y1) };
    c = r_and(c, SCREEN);
    for (int y = c.y0; y < c.y1; y++) {
        for (int x = c.x0; x < c.x1; x++) {
            float d = 0.5f - rrect_sdf(x + 0.5f, y + 0.5f, x0, y0, x1, y1, rad);
            if (d <= 0) continue;
            buf[y * W + x] = mix565(buf[y * W + x], col, d >= 1 ? 256 : (uint32_t)(d * 256));
        }
    }
}

/* -------------------------------------------------------------------------- */
/* Text: LVGL draws it once into an alpha buffer, we place it                 */
/* -------------------------------------------------------------------------- */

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

static bool text_raster(scratch_t *s, const char *str, const lv_font_t *font)
{
    if (!s->buf || !str || !*str || !font) {
        return false;
    }
    lv_point_t size;
    lv_text_get_size(&size, str, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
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
    lv_area_t area = { 2, 1, s->tw - 1, s->th - 1 };
    lv_draw_label(&layer, &dsc, &area);
    lv_canvas_finish_layer(s->canvas, &layer);
    return true;
}

static inline uint8_t raster_a(const scratch_t *s, int x, int y)
{
    if (x < 0 || y < 0 || x >= s->tw || y >= s->th) {
        return 0;
    }
    return s->buf->data[y * s->buf->header.stride + x * 4 + 3];
}

/* The rastered text's alpha at (u, v), bilinear */
static float text_alpha(const scratch_t *s, float u, float v)
{
    int u0 = (int)floorf(u), v0 = (int)floorf(v);
    float fu = u - u0, fv = v - v0;
    return (1 - fu) * (1 - fv) * raster_a(s, u0, v0) + fu * (1 - fv) * raster_a(s, u0 + 1, v0) +
           (1 - fu) * fv * raster_a(s, u0, v0 + 1) + fu * fv * raster_a(s, u0 + 1, v0 + 1);
}

/* The rastered text at (x, y), its box's top left, unscaled, over 'buf' */
static void text_put(uint16_t *buf, const scratch_t *s, int x, int y, uint16_t col)
{
    for (int j = 0; j < s->th; j++) {
        int py = y + j - 1;
        if (py < 0 || py >= H) continue;
        for (int i = 0; i < s->tw; i++) {
            int px = x + i - 2;
            if (px < 0 || px >= W) continue;
            uint8_t a = raster_a(s, i, j);
            if (a) {
                buf[py * W + px] = mix565(buf[py * W + px], col, a + (a >> 7));
            }
        }
    }
}

/* One Latin-1 character as UTF-8 */
static void latin1_utf8(uint8_t c, char out[3])
{
    if (c < 0x80) {
        out[0] = (char)c;
        out[1] = 0;
    } else {
        out[0] = (char)(0xC0 | (c >> 6));
        out[1] = (char)(0x80 | (c & 0x3F));
        out[2] = 0;
    }
}

/* -------------------------------------------------------------------------- */
/* The flaps                                                                  */
/* -------------------------------------------------------------------------- */

static void kind_tile(pt_t *g, kind_t *k)
{
    const style_t *st = &STYLES[g->cfg.style];
    uint16_t *t = k->tile;
    float rad = k->tw > 30 ? 6.0f : 2.2f;
    for (int y = 0; y < k->th; y++) {
        uint32_t c;
        if (y < k->mid) {
            c = lerp_rgb(st->top_hi, st->top_lo, (float)y / (float)imax(1, k->mid - 1));
        } else {
            int b0 = k->mid + k->hinge;
            c = lerp_rgb(st->bot_hi, st->bot_lo, (float)(y - b0) / (float)imax(1, k->th - b0 - 1));
        }
        uint16_t c5 = rgb565(c);
        for (int x = 0; x < k->tw; x++) {
            float d = 0.5f - rrect_sdf(x + 0.5f, y + 0.5f, 0, 0, (float)k->tw, (float)k->th, rad);
            uint16_t v = d <= 0 ? 0 : d >= 1 ? c5 : mix565(0, c5, (uint32_t)(d * 256));
            if (y >= k->mid && y < k->mid + k->hinge) {
                v = 0;                  /* the gap between the two flaps */
            }
            t[y * k->tw + x] = v;
        }
    }
    if (k->tw > 30) {
        /* the axle's ends, at the two sides of the gap */
        uint16_t ax = rgb565(lerp_rgb(st->top_hi, 0x5A5A5E, 0.6f));
        for (int y = k->mid - 2; y < k->mid + k->hinge + 2; y++) {
            for (int x = 0; x < 3; x++) {
                t[y * k->tw + x] = ax;
                t[y * k->tw + k->tw - 1 - x] = ax;
            }
        }
    }
}

static void kind_init(pt_t *g, int id)
{
    kind_t *k = &g->kind[id];
    memset(k->slot, 0, sizeof(k->slot));
    k->nslots = 0;
    if (id == K_SMALL) {
        k->tw = S_TW;
        k->th = S_TH;
        k->mid = 10;
        k->hinge = 1;
        k->font = aos_font_small;
        k->scale = 1.0f;
        k->maxslots = MAXGLYPH;
    } else {
        k->tw = B_TW;
        k->th = B_TH;
        k->mid = 47;
        k->hinge = 2;
        k->font = aos_font_huge;
        k->scale = 1.9f;
        k->maxslots = MAXGLYPH / 4;
    }
    /* where the capitals sit in the raster: their middle goes to the gap */
    k->cy = 0;
    if (text_raster(&g->scr, "H", k->font)) {
        int top = -1, bot = -1;
        for (int y = 0; y < g->scr.th; y++) {
            for (int x = 0; x < g->scr.tw; x++) {
                if (raster_a(&g->scr, x, y) > 60) {
                    if (top < 0) top = y;
                    bot = y;
                    break;
                }
            }
        }
        if (top >= 0) {
            k->cy = (top + bot + 1) * 0.5f;
        }
    }
}

/* The mask of character c on a flap of kind k, made the first time */
static const uint8_t *glyph(pt_t *g, kind_t *k, uint8_t c)
{
    if (!k->slab) {
        return NULL;
    }
    if (k->slot[c]) {
        return k->slab + (size_t)(k->slot[c] - 1) * k->tw * k->th;
    }
    if (k->nslots >= k->maxslots) {
        return NULL;
    }
    uint8_t *m = k->slab + (size_t)k->nslots * k->tw * k->th;
    memset(m, 0, (size_t)k->tw * k->th);
    k->slot[c] = (uint8_t)++k->nslots;
    char u[3];
    latin1_utf8(c, u);
    if (c == ' ' || !text_raster(&g->scr, u, k->font)) {
        return m;
    }
    scratch_t *s = &g->scr;
    int ix0 = s->tw, ix1 = -1;
    for (int x = 0; x < s->tw; x++) {
        for (int y = 0; y < s->th; y++) {
            if (raster_a(s, x, y)) {
                ix0 = imin(ix0, x);
                ix1 = x;
                break;
            }
        }
    }
    if (ix1 < 0) {
        return m;
    }
    float gw = (float)(ix1 - ix0 + 1);
    float sy = k->scale, sx = k->scale;
    float room = (float)k->tw - (k->tw > 30 ? 10.0f : 1.0f);
    if (gw * sx > room) {
        sx = room / gw;                 /* a wide letter is narrowed to fit */
    }
    float cx = (ix0 + ix1 + 1) * 0.5f;
    bool exact = sx == 1.0f && sy == 1.0f;
    int ox = (int)floorf(cx - k->tw * 0.5f + 0.5f);
    int oy = (int)floorf(k->cy - k->th * 0.5f + 0.5f);
    for (int j = 0; j < k->th; j++) {
        for (int i = 0; i < k->tw; i++) {
            float a;
            if (exact) {
                a = raster_a(s, i + ox, j + oy);
            } else {
                float u = cx + (i + 0.5f - k->tw * 0.5f) / sx - 0.5f;
                float v = k->cy + (j + 0.5f - k->th * 0.5f) / sy - 0.5f;
                a = text_alpha(s, u, v);
                if (sy > 1.3f) {
                    a = (a - 128) * 1.6f + 128;    /* the upscale's soft edge, firmer */
                }
            }
            m[j * k->tw + i] = (uint8_t)(a < 0 ? 0 : a > 255 ? 255 : a);
        }
    }
    return m;
}

/* Rows [r0, r1) of a mask over the canvas at (x, y + r) */
static void paint_rows(uint16_t *buf, const kind_t *k, const uint8_t *m, int x, int y,
                       int r0, int r1, uint16_t ink)
{
    if (!m) {
        return;
    }
    for (int r = r0; r < r1; r++) {
        const uint8_t *a = m + r * k->tw;
        uint16_t *row = buf + (y + r) * W + x;
        for (int i = 0; i < k->tw; i++) {
            if (a[i]) {
                row[i] = mix565(row[i], ink, a[i] + (a[i] >> 7));
            }
        }
    }
}

/* A falling flap: the source rows [s0, s1) of the tile and the mask, squeezed
 * into the rows [d0, d1) and darkened to 'shade' of 256 */
static void paint_flap(uint16_t *buf, const kind_t *k, const uint8_t *m, int x, int y,
                       int s0, int s1, int d0, int d1, uint16_t ink, uint32_t shade)
{
    int n = d1 - d0;
    if (n <= 0) {
        return;
    }
    uint16_t dink = dim565(ink, shade);
    for (int r = d0; r < d1; r++) {
        int sr = s0 + (int)((float)(r - d0 + 0.5f) * (float)(s1 - s0) / (float)n);
        sr = imin(imax(sr, s0), s1 - 1);
        const uint16_t *t = k->tile + sr * k->tw;
        const uint8_t *a = m ? m + sr * k->tw : NULL;
        uint16_t *row = buf + (y + r) * W + x;
        /* the far edge of the flap catches a little light */
        uint32_t sh = (r == d0 || r == d1 - 1) ? shade * 3 / 4 : shade;
        for (int i = 0; i < k->tw; i++) {
            uint16_t c = t[i] ? dim565(t[i], sh) : 0;
            if (!t[i]) {
                continue;               /* outside the rounded corners */
            }
            if (a && a[i]) {
                c = mix565(c, dink, a[i] + (a[i] >> 7));
            }
            row[i] = c;
        }
    }
}

static void add_dirty(pt_t *g, rect_t r)
{
    r = r_and(r, SCREEN);
    if (r_empty(r)) {
        return;
    }
    lv_area_t a = { r.x0, r.y0, r.x1 - 1, r.y1 - 1 };
    if (g->ndirty == MAXDIRTY) {
        /* merge into the last one */
        lv_area_t *l = &g->dirty[MAXDIRTY - 1];
        l->x1 = imin(l->x1, a.x1);
        l->y1 = imin(l->y1, a.y1);
        l->x2 = imax(l->x2, a.x2);
        l->y2 = imax(l->y2, a.y2);
        return;
    }
    g->dirty[g->ndirty++] = a;
}

/* Draws a cell as it is now */
static void draw_cell(pt_t *g, cell_t *c)
{
    kind_t *k = &g->kind[c->kind];
    uint16_t *buf = g->big;
    for (int r = 0; r < k->th; r++) {
        memcpy(buf + (c->y + r) * W + c->x, k->tile + r * k->tw, (size_t)k->tw * 2);
    }
    int mid = k->mid, b0 = k->mid + k->hinge;
    const uint8_t *cur = glyph(g, k, c->cur);
    if (c->phase == 0) {
        paint_rows(buf, k, cur, c->x, c->y, 0, mid, c->ink);
        paint_rows(buf, k, cur, c->x, c->y, b0, k->th, c->ink);
    } else {
        const uint8_t *nxt = glyph(g, k, c->nxt);
        /* behind: the new top, and the old bottom still down */
        paint_rows(buf, k, nxt, c->x, c->y, 0, mid, c->ink);
        paint_rows(buf, k, cur, c->x, c->y, b0, k->th, c->ink);
        if (c->phase == 1) {
            /* the old top, half way down to the gap */
            int h = (mid + 1) / 2;
            paint_flap(buf, k, cur, c->x, c->y, 0, mid, mid - h, mid, c->ink, 150);
        } else {
            /* the new bottom, half way down from the gap */
            int h = (k->th - b0 + 1) / 2;
            paint_flap(buf, k, nxt, c->x, c->y, b0, k->th, b0, b0 + h, c->ink, 200);
        }
    }
    rect_t r = { c->x, c->y, (int16_t)(c->x + k->tw), (int16_t)(c->y + k->th) };
    add_dirty(g, r);
}

static int drum_pos(const char *drum, uint8_t c)
{
    for (int i = 0; drum[i]; i++) {
        if ((uint8_t)drum[i] == c) {
            return i;
        }
    }
    return -1;
}

/* The flap after cur on the way to tgt */
static uint8_t next_flap(const cell_t *c)
{
    const char *d = DRUMS[c->drum];
    int a = drum_pos(d, c->cur);
    if (a < 0 || drum_pos(d, c->tgt) < 0) {
        return c->tgt;
    }
    int n = (int)strlen(d);
    return (uint8_t)d[(a + 1) % n];
}

/* -------------------------------------------------------------------------- */
/* Text for the board                                                         */
/* -------------------------------------------------------------------------- */

/* A Latin-1 capital the drums have: accents off except Ñ Ä Ö Ü */
static int board_char(uint32_t u, uint8_t out[2])
{
    if (u >= 'a' && u <= 'z') u -= 32;
    if (u >= 0xE0 && u <= 0xFE && u != 0xF7) u -= 32;
    if (u == 0xFF) u = 'Y';
    if (u == 0xDF) {
        out[0] = out[1] = 'S';
        return 2;
    }
    static const char FROM[] = "\xC0\xC1\xC2\xC3\xC5\xC6\xC7\xC8\xC9\xCA\xCB\xCC\xCD\xCE\xCF"
                               "\xD0\xD2\xD3\xD4\xD5\xD8\xD9\xDA\xDB\xDD\xDE";
    static const char TO[] = "AAAAAACEEEEIIIIDOOOOOUUUYP";
    for (int i = 0; FROM[i]; i++) {
        if ((uint8_t)FROM[i] == u) {
            u = (uint8_t)TO[i];
            break;
        }
    }
    if (u > 0xFF || drum_pos(DRUM_ALL, (uint8_t)u) < 0) {
        u = ' ';
    }
    out[0] = (uint8_t)u;
    return 1;
}

/* UTF-8 to n cells of board text, left-aligned and padded */
static void board_text(const char *s, uint8_t *out, int n)
{
    int k = 0;
    const uint8_t *p = (const uint8_t *)(s ? s : "");
    while (*p && k < n) {
        uint32_t u = *p++;
        if (u >= 0xC0) {
            int more = u >= 0xF0 ? 3 : u >= 0xE0 ? 2 : 1;
            u &= 0x3F >> more;
            while (more-- && (*p & 0xC0) == 0x80) {
                u = (u << 6) | (*p++ & 0x3F);
            }
        } else if (u >= 0x80) {
            continue;
        }
        uint8_t b[2];
        int m = board_char(u, b);
        for (int i = 0; i < m && k < n; i++) {
            out[k++] = b[i];
        }
    }
    while (k < n) {
        out[k++] = ' ';
    }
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

static int style_by_key(const char *v)
{
    for (int i = 0; i < N_STYLES; i++) {
        if (strcmp(v, STYLES[i].key) == 0) {
            return i;
        }
    }
    return 0;
}

static uint32_t name_hash(const char *s);

/* 'key' gives the made-up code: the same in every language */
static void city_set(city_t *c, const char *name, const char *key, const char *tzs)
{
    snprintf(c->name, sizeof(c->name), "%s", name);
    c->hash = name_hash(key);
    snprintf(c->tzs, sizeof(c->tzs), "%s", tzs);
    c->tz = tz_parse(c->tzs);
}

/* Returns whether the file differs from the one read last time. */
static bool cfg_load(pt_t *g)
{
    char path[128], txt[sizeof(g->cfg_sig)];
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
    c->style = 0;
    c->mode = MODE_AIR;
    c->sound = true;
    c->n = 0;
    city_t got[MAXCITY];
    bool have[MAXCITY] = { false };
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
                c->style = style_by_key(v);
            } else if (strcmp(k, "modo") == 0) {
                c->mode = strcmp(v, "tren") == 0 ? MODE_TRAIN : MODE_AIR;
            } else if (strcmp(k, "sonido") == 0) {
                c->sound = atoi(v) != 0;
            } else if (k[0] == 'c' && k[1] >= '1' && k[1] <= '0' + MAXCITY && !k[2]) {
                /* cN=Name|POSIX TZ */
                const char *bar = strchr(v, '|');
                if (bar && bar > v) {
                    int i = k[1] - '1';
                    char name[CITY_NAME];
                    snprintf(name, sizeof(name), "%.*s", (int)(bar - v), v);
                    city_set(&got[i], name, name, bar + 1);
                    have[i] = got[i].tz.ok;
                }
            }
        }
        line = next;
    }
    for (int i = 0; i < MAXCITY; i++) {
        if (have[i]) {
            c->city[c->n++] = got[i];
        }
    }
    /* no file: the six defaults; too few cities in it: the defaults fill it */
    int want = txt[0] ? MINCITY : MAXCITY;
    for (int i = 0; c->n < want && i < MAXCITY; i++) {
        bool dup = false;
        for (int j = 0; j < c->n; j++) {
            dup |= strcmp(c->city[j].tzs, DEFAULT_CITIES[i].tz) == 0 &&
                   strcmp(c->city[j].name, _(DEFAULT_CITIES[i].name)) == 0;
        }
        if (!dup) {
            city_set(&c->city[c->n++], _(DEFAULT_CITIES[i].name), DEFAULT_CITIES[i].name,
                     DEFAULT_CITIES[i].tz);
        }
    }
#ifdef AOS_SIM_BUILTIN
    const char *e;
    if ((e = getenv("PARTIDAS_ESTILO"))) c->style = style_by_key(e);
    if ((e = getenv("PARTIDAS_MODO"))) c->mode = strcmp(e, "tren") == 0 ? MODE_TRAIN : MODE_AIR;
    if ((e = getenv("PARTIDAS_N"))) {
        int n = atoi(e);
        if (n >= MINCITY && n <= c->n) c->n = n;
    }
#endif
    return true;
}

/* -------------------------------------------------------------------------- */
/* Time                                                                       */
/* -------------------------------------------------------------------------- */

static int64_t utc_now(const pt_t *g)
{
    return (int64_t)time(NULL) + g->tshift;
}

/* The watch's own local time, moved like the UTC one */
static void local_now(const pt_t *g, struct tm *out)
{
    aos_hal_time_now(out);
    if (!g->tshift) {
        return;
    }
    int64_t loc = (int64_t)tz_days(out->tm_year + 1900, out->tm_mon + 1, out->tm_mday) * 86400 +
                  out->tm_hour * 3600 + out->tm_min * 60 + out->tm_sec;
    int64_t off = loc - (int64_t)time(NULL);
    off = (off + (off >= 0 ? 30 : -30)) / 60 * 60;
    int32_t sec;
    int32_t day = tz_day_of(utc_now(g) + off, &sec);
    int32_t y, m, d;
    tz_civil(day, &y, &m, &d);
    out->tm_year = y - 1900;
    out->tm_mon = m - 1;
    out->tm_mday = d;
    out->tm_hour = sec / 3600;
    out->tm_min = sec / 60 % 60;
    out->tm_sec = sec % 60;
}

static uint32_t name_hash(const char *s)
{
    uint32_t h = 2166136261u;
    while (*s) {
        h = (h ^ (uint8_t)*s++) * 16777619u;
    }
    return h;
}

/* -------------------------------------------------------------------------- */
/* Layout                                                                     */
/* -------------------------------------------------------------------------- */

static void cell_put(pt_t *g, int i, int x, int y, int kind, int drum, uint16_t ink)
{
    cell_t *c = &g->cells[i];
    c->x = (int16_t)x;
    c->y = (int16_t)y;
    c->kind = (uint8_t)kind;
    c->drum = (uint8_t)drum;
    c->cur = c->nxt = c->tgt = ' ';
    c->phase = 0;
    c->delay = 0;
    c->ink = ink;
}

static void layout(pt_t *g)
{
    uint16_t ink = rgb565(STYLES[g->cfg.style].ink);
    int n = 0;
    /* the clock: HH:MM in four big flaps, the colon between */
    g->clock0 = n;
    int gap = 6, colon = 30;
    int cw = 4 * B_TW + 2 * gap + colon;
    int x0 = (W - cw) / 2;
    int xs[4] = { x0, x0 + B_TW + gap, x0 + 2 * B_TW + gap + colon, x0 + 3 * B_TW + 2 * gap + colon };
    for (int i = 0; i < 4; i++) {
        cell_put(g, n++, xs[i], CLOCK_Y, K_BIG, DR_DIG, ink);
    }
    /* the departures */
    g->rows0 = n;
    g->nrows = g->cfg.n;
    int room = ROWS_Y1 - ROWS_Y0;
    int sep = g->nrows > 1 ? imin(14, (room - g->nrows * ENTRY_H) / (g->nrows - 1)) : 0;
    int block = g->nrows * ENTRY_H + (g->nrows - 1) * sep;
    int y = ROWS_Y0 + (room - block) / 2;
    for (int r = 0; r < g->nrows; r++) {
        for (int line = 0; line < 2; line++) {
            int ly = y + line * (S_TH + LINE_GAP);
            for (int col = 0; col < COLS; col++) {
                bool digit = line == 0 && col < 5 && col != 2;
                cell_put(g, n++, S_X0 + col * S_PITCH, ly, K_SMALL, digit ? DR_DIG : DR_ALL, ink);
            }
        }
        y += ENTRY_H + sep;
    }
    g->ncells = n;
}

/* -------------------------------------------------------------------------- */
/* What the board says                                                        */
/* -------------------------------------------------------------------------- */

typedef struct {
    int     city;
    int32_t key;                        /* minutes of the local day */
    int     hh, mm;
} dep_t;

/* The targets of every cell: the clock and the departures, sorted by time */
static void targets(pt_t *g, uint8_t *tgt, uint16_t *ink)
{
    const style_t *st = &STYLES[g->cfg.style];
    uint16_t c_ink = rgb565(st->ink);
    bool valid = aos_hal_time_is_valid();
    struct tm t;
    local_now(g, &t);
    char s[8];
    snprintf(s, sizeof(s), "%02d%02d", t.tm_hour, t.tm_min);
    for (int i = 0; i < 4; i++) {
        tgt[g->clock0 + i] = valid ? (uint8_t)s[i] : '0';
        ink[g->clock0 + i] = c_ink;
    }

    int64_t now = utc_now(g);
    dep_t dep[MAXCITY];
    for (int i = 0; i < g->nrows; i++) {
        const city_t *c = &g->cfg.city[i];
        dep[i].city = i;
        tz_local(now, tz_offset(&c->tz, now), &dep[i].hh, &dep[i].mm);
        dep[i].key = dep[i].hh * 60 + dep[i].mm;
    }
    /* stable insertion sort by the time there */
    for (int i = 1; i < g->nrows; i++) {
        dep_t d = dep[i];
        int j = i - 1;
        while (j >= 0 && dep[j].key > d.key) {
            dep[j + 1] = dep[j];
            j--;
        }
        dep[j + 1] = d;
    }
    for (int r = 0; r < g->nrows; r++) {
        const city_t *c = &g->cfg.city[dep[r].city];
        uint8_t *a = tgt + g->rows0 + r * 2 * COLS, *b = a + COLS;
        uint16_t *ia = ink + g->rows0 + r * 2 * COLS, *ib = ia + COLS;
        char line[64];
        /* line A: the time there and the city */
        if (valid) {
            snprintf(line, sizeof(line), "%02d:%02d", dep[r].hh, dep[r].mm);
        } else {
            snprintf(line, sizeof(line), "--:--");
        }
        board_text(line, a, F_DEST);
        board_text(c->name, a + F_DEST, DEST_LEN);
        /* line B: a made-up code and the status */
        uint32_t h = c->hash;
        if (g->cfg.mode == MODE_AIR) {
            snprintf(line, sizeof(line), "AO %03u", (unsigned)(100 + h % 900));
        } else {
            snprintf(line, sizeof(line), "IC %03u", (unsigned)(100 + (h >> 8) % 900));
        }
        board_text(line, b, F_STAT);
        /* this city's flights leave on the hour there, every 1, 2 or 3 hours */
        int every = 1 + (int)((h >> 4) % 3);
        int left = 60 - dep[r].mm;
        while ((dep[r].hh + (left + dep[r].mm) / 60 + (int)(h >> 12)) % every) {
            left += 60;
        }
        int status = left > 20 ? ST_ONTIME : left > 5 ? ST_BOARDING : ST_DELAYED;
        board_text(valid ? _(STATUS[g->cfg.mode][status]) : "", b + F_STAT, STAT_LEN);
        uint16_t sc = rgb565(status == ST_BOARDING ? st->boarding :
                             status == ST_DELAYED ? st->delayed : st->ink);
        for (int i = 0; i < COLS; i++) {
            ia[i] = c_ink;
            ib[i] = i >= F_STAT ? sc : c_ink;
        }
    }
}

/* -------------------------------------------------------------------------- */
/* The header                                                                 */
/* -------------------------------------------------------------------------- */

static void rot_poly(const float *x, const float *y, int n, float cx, float cy, float s,
                     float ang, float *ox, float *oy)
{
    float c = cosf(ang), sn = sinf(ang);
    for (int i = 0; i < n; i++) {
        ox[i] = cx + (x[i] * c - y[i] * sn) * s;
        oy[i] = cy + (x[i] * sn + y[i] * c) * s;
    }
}

/* A plane taking off, or the front of a train, about 26 px */
static void draw_icon(pt_t *g, float cx, float cy, uint16_t ink)
{
    rect_t clip = { (int16_t)(cx - 16), (int16_t)(cy - 16), (int16_t)(cx + 16), (int16_t)(cy + 16) };
    clip = r_and(clip, SCREEN);
    if (g->cfg.mode == MODE_AIR) {
        static const float FX[] = { -11, 9, 11.5f, 9, -11 }, FY[] = { -1.7f, -1.7f, 0, 1.7f, 1.7f };
        static const float WX[] = { -1, 3.5f, -3, -6.5f }, WY[] = { -1.5f, -1.5f, -11, -11 };
        static const float VX[] = { -1, 3.5f, -3, -6.5f }, VY[] = { 1.5f, 1.5f, 11, 11 };
        static const float TX[] = { -8.5f, -6.5f, -9.5f, -11.5f }, TY[] = { -1.5f, -1.5f, -5.5f, -5.5f };
        static const float UX[] = { -8.5f, -6.5f, -9.5f, -11.5f }, UY[] = { 1.5f, 1.5f, 5.5f, 5.5f };
        const float *PX[] = { FX, WX, VX, TX, UX }, *PY[] = { FY, WY, VY, TY, UY };
        const int PN[] = { 5, 4, 4, 4, 4 };
        float ang = -0.61f;             /* 35 degrees up */
        for (int i = 0; i < 5; i++) {
            float ox[MAXP], oy[MAXP];
            rot_poly(PX[i], PY[i], PN[i], cx, cy, 1.15f, ang, ox, oy);
            fill_poly(g->big, ox, oy, PN[i], ink, clip);
        }
    } else {
        fill_rrect(g->big, cx - 9, cy - 12, cx + 9, cy + 8, 4.5f, ink);
        fill_rrect(g->big, cx - 6, cy - 9, cx + 6, cy - 2, 1.5f, 0);
        fill_rrect(g->big, cx - 6, cy + 2, cx - 3, cy + 5, 1.5f, 0);
        fill_rrect(g->big, cx + 3, cy + 2, cx + 6, cy + 5, 1.5f, 0);
        float lx[] = { cx - 6, cx - 3, cx - 7, cx - 10 }, ly[] = { cy + 8, cy + 8, cy + 13, cy + 13 };
        float rx[] = { cx + 3, cx + 6, cx + 10, cx + 7 }, ry[] = { cy + 8, cy + 8, cy + 13, cy + 13 };
        fill_poly(g->big, lx, ly, 4, ink, clip);
        fill_poly(g->big, rx, ry, 4, ink, clip);
    }
}

#define HDR_Y0      4
#define HDR_Y1      34

static void draw_header(pt_t *g, const struct tm *t)
{
    for (int y = HDR_Y0; y < HDR_Y1; y++) {
        memset(g->big + y * W, 0, W * 2);
    }
    uint16_t ink = rgb565(STYLES[g->cfg.style].ink);
    draw_icon(g, 26, 19, ink);
    const char *title = g->cfg.mode == MODE_AIR ? _("PARTIDAS") : _("SALIDAS");
    if (text_raster(&g->scr, title, aos_font_body)) {
        text_put(g->big, &g->scr, 46, 19 - g->scr.th / 2, ink);
    }
    char date[24];
    snprintf(date, sizeof(date), "%d %s", t->tm_mday, _(MONTHS[t->tm_mon % 12]));
    if (aos_hal_time_is_valid() && text_raster(&g->scr, date, aos_font_small)) {
        text_put(g->big, &g->scr, W - 12 - (g->scr.tw - 4), 19 - g->scr.th / 2, rgb565(DIM_INK));
    }
    g->hdr_day = t->tm_yday;
    rect_t r = { 0, HDR_Y0, W, HDR_Y1 };
    add_dirty(g, r);
}

/* -------------------------------------------------------------------------- */
/* Showing it                                                                 */
/* -------------------------------------------------------------------------- */

static inline uint16_t swap16(uint16_t c)
{
    return (uint16_t)((c >> 8) | (c << 8));
}

/* Shows what changed: the rows straight to the panel when nothing is over
 * the face, the areas through LVGL otherwise. The canvas is always current,
 * so LVGL draws the right pixels whenever it has to. */
static void present(pt_t *g)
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

/* The whole board, every cell still on its target */
static void draw_all(pt_t *g)
{
    memset(g->big, 0, W * H * 2);
    struct tm t;
    local_now(g, &t);
    draw_header(g, &t);
    /* the colon of the clock */
    uint16_t ink = rgb565(STYLES[g->cfg.style].ink);
    cell_t *h2 = &g->cells[g->clock0 + 1], *m1 = &g->cells[g->clock0 + 2];
    float cx = (h2->x + B_TW + m1->x) * 0.5f, cy = CLOCK_Y + B_TH * 0.5f;
    fill_rrect(g->big, cx - 4.5f, cy - 21, cx + 4.5f, cy - 12, 2, ink);
    fill_rrect(g->big, cx - 4.5f, cy + 12, cx + 4.5f, cy + 21, 2, ink);
    for (int i = 0; i < g->ncells; i++) {
        draw_cell(g, &g->cells[i]);
    }
    g->ndirty = 0;
    lv_obj_invalidate(g->canvas);
}

/* New targets; animate = turn there, otherwise jump */
static void retarget(pt_t *g, bool animate)
{
    uint8_t tgt[4 + MAXCITY * 2 * COLS];
    uint16_t ink[4 + MAXCITY * 2 * COLS];
    targets(g, tgt, ink);
    int lastrow = -1, order = 0;
    for (int i = 0; i < g->ncells; i++) {
        cell_t *c = &g->cells[i];
        bool inkchg = c->ink != ink[i];
        c->ink = ink[i];
        if (!animate) {
            c->cur = c->nxt = c->tgt = tgt[i];
            c->phase = 0;
            c->delay = 0;
            continue;
        }
        if (c->tgt == tgt[i]) {
            if (inkchg && c->phase == 0 && c->cur == c->tgt) {
                draw_cell(g, c);
            }
            continue;
        }
        bool idle = c->phase == 0 && c->cur == c->tgt;
        c->tgt = tgt[i];
        if (idle) {
            /* a row starts left to right, one cell a frame after another */
            int row = i < g->rows0 ? -2 : (i - g->rows0) / COLS;
            if (row != lastrow) {
                lastrow = row;
                order = 0;
            }
            c->delay = (uint8_t)(i < g->rows0 ? 0 : imin(order++, 40));
        }
    }
}

/* One frame of turning: returns whether anything moved */
static bool step(pt_t *g)
{
    bool moved = false, landed = false;
    for (int i = 0; i < g->ncells; i++) {
        cell_t *c = &g->cells[i];
        if (c->phase == 0 && c->cur == c->tgt) {
            continue;
        }
        if (c->delay) {
            c->delay--;
            continue;
        }
        if (c->phase == 0) {
            c->nxt = next_flap(c);
            c->phase = 1;
        } else if (c->phase == 1) {
            c->phase = 2;
            landed = true;
        } else {
            c->cur = c->nxt;
            if (c->cur != c->tgt) {
                c->nxt = next_flap(c);
                c->phase = 1;
            } else {
                c->phase = 0;
            }
        }
        draw_cell(g, c);
        moved = true;
    }
    /* a click per landing frame, but not closer than 50 ms: a rattle, not a buzz */
    if (landed && g->cfg.sound && up_ms() - g->click_ms >= 50) {
        g->click_ms = up_ms();
        g->rnd = g->rnd * 1664525u + 1013904223u;
        aos_hal_beep(1500 + (int)((g->rnd >> 20) % 700), 4);
    }
    return moved;
}

/* Dimmed: black and the time alone in grey */
static void paint_aod(pt_t *g, const struct tm *t)
{
    memset(g->big, 0, W * H * 2);
    kind_t *k = &g->kind[K_BIG];
    uint16_t ink = rgb565(AOD_INK);
    int dx = (t->tm_min % 5 - 2) * 3;
    int dy = H / 2 - (CLOCK_Y + B_TH / 2) + (t->tm_min % 3 - 1) * 3;
    char s[8];
    snprintf(s, sizeof(s), "%02d%02d", t->tm_hour, t->tm_min);
    for (int i = 0; i < 4; i++) {
        cell_t *c = &g->cells[g->clock0 + i];
        const uint8_t *m = glyph(g, k, (uint8_t)s[i]);
        paint_rows(g->big, k, m, c->x + dx, c->y + dy, 0, k->mid, ink);
        paint_rows(g->big, k, m, c->x + dx, c->y + dy, k->mid + k->hinge, k->th, ink);
    }
    cell_t *h2 = &g->cells[g->clock0 + 1], *m1 = &g->cells[g->clock0 + 2];
    float cx = (h2->x + B_TW + m1->x) * 0.5f + dx, cy = CLOCK_Y + dy + B_TH * 0.5f;
    fill_rrect(g->big, cx - 4.5f, cy - 21, cx + 4.5f, cy - 12, 2, ink);
    fill_rrect(g->big, cx - 4.5f, cy + 12, cx + 4.5f, cy + 21, 2, ink);
    g->aod_min = t->tm_hour * 60 + t->tm_min;
}

/* -------------------------------------------------------------------------- */
/* The contract                                                               */
/* -------------------------------------------------------------------------- */

/* The tiles, the cells and the board for the settings as they are */
static void build(pt_t *g)
{
    for (int i = 0; i < N_KINDS; i++) {
        kind_tile(g, &g->kind[i]);
    }
    layout(g);
    retarget(g, false);
    draw_all(g);
}

static void *create(lv_obj_t *root)
{
    pt_t *g = lv_malloc_zeroed(sizeof(pt_t));
    if (!g) {
        return NULL;
    }
    g->root = root;
    /* PSRAM: calloc and malloc of more than 1 KB come from there */
    g->big = calloc(W * H, sizeof(uint16_t));
    g->cells = calloc(4 + MAXCITY * 2 * COLS, sizeof(cell_t));
    g->kind[K_SMALL].tile = calloc(S_TW * S_TH, sizeof(uint16_t));
    g->kind[K_BIG].tile = calloc(B_TW * B_TH, sizeof(uint16_t));
    g->kind[K_SMALL].slab = calloc(MAXGLYPH, S_TW * S_TH);
    g->kind[K_BIG].slab = calloc(MAXGLYPH / 4, B_TW * B_TH);
    bool ok = g->big && g->cells && scratch_open(&g->scr, root);
    for (int i = 0; i < N_KINDS; i++) {
        ok = ok && g->kind[i].tile && g->kind[i].slab;
    }
    if (!ok) {
        scratch_close(&g->scr);
        for (int i = 0; i < N_KINDS; i++) {
            free(g->kind[i].tile);
            free(g->kind[i].slab);
        }
        free(g->cells);
        free(g->big);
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
    const char *when = getenv("PARTIDAS_FECHA");
    int Y, Mo, D, h, mi, se = 0;
    if (when && sscanf(when, "%d-%d-%d %d:%d:%d", &Y, &Mo, &D, &h, &mi, &se) >= 5) {
        int64_t at = (int64_t)tz_days(Y, Mo, D) * 86400 + h * 3600 + mi * 60 + se;
        g->tshift = (int32_t)(at - (int64_t)time(NULL));
        if (!g->tshift) g->tshift = 1;
    }
#endif
    g->rnd = up_ms() | 1;
    g->canvas = lv_canvas_create(root);
    lv_canvas_set_buffer(g->canvas, g->big, W, H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_size(g->canvas, W, H);
    lv_obj_set_pos(g->canvas, 0, 0);
    lv_image_set_antialias(g->canvas, false);
    lv_obj_remove_flag(g->canvas, LV_OBJ_FLAG_CLICKABLE);

    for (int i = 0; i < N_KINDS; i++) {
        kind_init(g, i);
    }
    cfg_load(g);
    g->cfg_ms = up_ms();
    build(g);
    return g;
}

static void reload_cfg(pt_t *g)
{
    g->cfg_ms = up_ms();
    cfg_t old = g->cfg;
    if (!cfg_load(g)) {
        return;
    }
    if (old.style != g->cfg.style || old.mode != g->cfg.mode || old.n != g->cfg.n) {
        build(g);
    } else {
        /* only the cities or the sound: the new names turn in */
        retarget(g, true);
    }
}

/* Lit, under an app: the board is kept current without turning */
static void settle(pt_t *g)
{
    uint8_t before[4 + MAXCITY * 2 * COLS];
    for (int i = 0; i < g->ncells; i++) {
        before[i] = g->cells[i].cur;
    }
    retarget(g, false);
    for (int i = 0; i < g->ncells; i++) {
        if (g->cells[i].cur != before[i]) {
            draw_cell(g, &g->cells[i]);
        }
    }
}

static void refresh(void *ctx, const struct tm *tm_now)
{
    (void)tm_now;                       /* our own clock: PARTIDAS_FECHA moves it */
    pt_t *g = ctx;
    if (!g) {
        return;
    }
    struct tm t;
    local_now(g, &t);
    if (g->aod) {
        if (t.tm_hour * 60 + t.tm_min != g->aod_min) {
            paint_aod(g, &t);
            lv_obj_invalidate(g->canvas);
        }
        return;
    }
    if (up_ms() - g->cfg_ms > 10000) {
        reload_cfg(g);
    }
    if (t.tm_yday != g->hdr_day) {
        draw_header(g, &t);
    }
    if (!aos_watchface_live()) {
        settle(g);
        present(g);
        return;
    }
    retarget(g, true);
    present(g);
}

static void frame(void *ctx, uint32_t dt_ms)
{
    (void)dt_ms;
    pt_t *g = ctx;
    if (!g || g->aod) {
        return;
    }
    if (step(g)) {
        present(g);
    }
}

static void set_aod(void *ctx, bool aod)
{
    pt_t *g = ctx;
    if (!g || g->aod == aod) {
        return;
    }
    g->aod = aod;
    struct tm t;
    local_now(g, &t);
    if (aod) {
        paint_aod(g, &t);
        lv_obj_invalidate(g->canvas);
    } else {
        g->cfg_ms = up_ms();
        if (cfg_load(g)) {
            build(g);
        } else {
            retarget(g, false);
            draw_all(g);
        }
    }
    g->ndirty = 0;
}

static void destroy(void *ctx)
{
    pt_t *g = ctx;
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
    scratch_close(&g->scr);
    for (int i = 0; i < N_KINDS; i++) {
        free(g->kind[i].tile);
        free(g->kind[i].slab);
    }
    free(g->cells);
    free(g->big);
    lv_free(g);
}

static bool partidas_get(aos_watchface_t *face)
{
    face->id       = FACE_ID;
    face->name     = N_("Partidas");
    face->create   = create;
    face->refresh  = refresh;
    face->set_aod  = set_aod;
    face->destroy  = destroy;
    face->frame    = frame;
    face->frame_ms = FRAME_MS;
    face->flags    = AOS_FACE_FLAG_NONE;
    return true;
}

AOS_FACE_ENTRY(partidas_get);
