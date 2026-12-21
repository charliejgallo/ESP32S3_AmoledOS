/*
 * Reloj de ajedrez - a chess clock for two players across a table.
 *
 * The watch lies on the table between them (on the wrist strap or in its
 * pocket-watch case) and each half of the screen is one player's: the bottom
 * half reads from the bottom edge, the top half is turned round to read from
 * the other side. Tapping your half says "I am done" and starts the other
 * one's clock. Fischer increment, Bronstein, simple delay, a time per turn
 * for any turn-based game, and the hourglass.
 *
 * How the top half is turned round without a transform (a transformed object
 * is a layer for LVGL, an ARGB buffer the size of the object rendered on
 * every change; aos_app_stopwatch.c learnt that):
 *
 *   - the big digits are seven segments of plain rounded rectangles, and
 *     every shape of a half is placed through place(), which for the top
 *     player mirrors x and y inside the half. A seven-segment digit turned
 *     half a revolution is the same seven rectangles mirrored, so the top
 *     clock is drawn upside down at no cost at all;
 *   - the one line of text under each clock is drawn once into a small
 *     ARGB8888 canvas in PSRAM, and for the top player the canvas's pixels
 *     are simply reversed: reversing a bitmap IS turning it 180 degrees.
 *     It is redrawn only when the text changes.
 *
 * Hard to touch by mistake: only the half of the player on turn listens
 * (a tap on the other half, a second slap, a palm on the far side do
 * nothing), pausing is a long press on the button in the middle (a short one
 * says so), and the back gesture and the side button never end a game: they
 * pause it. The time per player is counted from the start of each turn
 * (ra_clock.c), so a late frame never costs anyone a millisecond.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aos_app.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_theme.h"
#include "aos_ui.h"
#include "ra_clock.h"

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

#define APP_ID      "aos.chessclock"

#define SCR_W       368
#define HALF_H      200             /* each player's half                      */
#define MID_Y       200             /* the strip between them                  */
#define MID_H       48
#define BOT_Y       (MID_Y + MID_H) /* the bottom player's half starts here    */

#define DIG_Y       14              /* the digits' box, in a half's own coords */
#define DIG_H       128
#define DIG_MAX_W   68
#define DIG_ROOM    330

#define FL_X        16              /* the line of text under the digits       */
#define FL_Y        160
#define FL_W        336             /* x4 bytes = 1344, a whole stride         */
#define FL_H        30

#define BAR_Y       150             /* the delay's bar                         */
#define BAR_W       300
#define BAR_H       5

#define NDIG        5               /* H:MM:SS                                 */
#define NSEP        2
#define LOW_MS      10000           /* tenths, red digits, the warning beep    */
#define GHOST_OPA   20              /* the unlit segments, as on an LCD clock  */
#define FRAME_MS    40

#define N_MINE      3               /* the player's own rhythms                */

/* -------------------------------------------------------------------------- */
/* Rhythms                                                                    */

typedef struct {
    const char *name;
    ra_rhythm_t r;
} preset_t;

static const preset_t PRESETS[] = {
    { N_("Bala"),           { RA_FISCHER,     60,  0 } },
    { N_("Bala"),           { RA_FISCHER,    120,  1 } },
    { N_("Blitz"),          { RA_FISCHER,    180,  2 } },
    { N_("Blitz"),          { RA_FISCHER,    300,  0 } },
    { N_("Rápida"),         { RA_FISCHER,    600,  5 } },
    { N_("Rápida"),         { RA_FISCHER,    900, 10 } },
    { N_("Clásica"),        { RA_FISCHER,   5400, 30 } },
    { N_("Con retardo"),    { RA_DELAY,      300,  5 } },
    { N_("Bronstein"),      { RA_BRONSTEIN,  300,  3 } },
    { N_("Juego de mesa"),  { RA_TURN,        60,  0 } },
    { N_("Reloj de arena"), { RA_HOURGLASS,   60,  0 } },
};
#define N_PRESETS ((int)(sizeof PRESETS / sizeof PRESETS[0]))
#define N_RHYTHMS (N_MINE + N_PRESETS)
#define SEL_DEFAULT (N_MINE + 2)    /* Blitz 3 + 2 */

static const ra_rhythm_t MINE_DEFAULT[N_MINE] = {
    { RA_FISCHER, 600,  0 },
    { RA_TURN,     30,  0 },
    { RA_DELAY,   900, 10 },
};

static const char *const MODE_NAME[RA_MODES] = {
    N_("Incremento"), N_("Bronstein"), N_("Retardo"), N_("Por turno"), N_("Reloj de arena"),
};

static const char *const MODE_HELP[RA_MODES] = {
    N_("Después de cada jugada se suma el extra."),
    N_("Se devuelve lo que tomó la jugada, hasta el extra."),
    N_("El reloj espera el extra antes de descontar."),
    N_("Cada turno tiene su tiempo; si se acaba, pasa al otro."),
    N_("Lo que gasta uno se lo suma al otro."),
};

static bool mode_has_extra(int mode)
{
    return mode == RA_FISCHER || mode == RA_BRONSTEIN || mode == RA_DELAY;
}

/* -------------------------------------------------------------------------- */
/* State                                                                      */

typedef struct {
    lv_obj_t *seg[7];
} digit_t;

typedef struct {
    lv_obj_t *box;
    digit_t   dig[NDIG];
    lv_obj_t *colon[NSEP][2];
    lv_obj_t *dot;
    lv_obj_t *bar;
    lv_obj_t *cv;
    uint32_t *cv_buf;

    char      shown[12];            /* the time on the glass               */
    char      pattern[12];          /* the same with every digit an 8      */
    char      info[64];
    uint32_t  info_col;
    uint32_t  bg, fg;
    int32_t   bar_w;
} half_t;

typedef enum { VIEW_CLOCK, VIEW_LIST, VIEW_EDIT } view_t;

typedef enum { ACT_RESUME, ACT_RESTART, ACT_LIST, ACT_SOUND } act_t;

typedef struct {
    aos_app_t  *self;
    lv_obj_t   *root;
    view_t      view;

    ra_clock_t  c;
    ra_rhythm_t mine[N_MINE];
    int         sel;
    bool        sound;
    int32_t     dev_secs;           /* RELOJ_SECS: every clock starts with this */

    /* the clock's screen */
    lv_obj_t   *clockv;
    half_t      half[2];
    lv_obj_t   *mid_btn, *mid_sym, *mid_txt, *mid_snd;
    lv_obj_t   *overlay;
    lv_obj_t   *snd_label;          /* the sound button's, while the overlay is up */
    lv_timer_t *timer;
    int         last_state;
    bool        warned[2];
    int         tick_sec;
    uint64_t    flash_until[2];

    /* the other two screens, built when shown */
    lv_obj_t   *listv;
    lv_obj_t   *editv;
    int         edit_i;
    lv_obj_t   *ed_mode, *ed_base, *ed_base_cap, *ed_extra, *ed_extra_cap,
               *ed_extra_row, *ed_help, *ed_title;
} app_t;

static app_t *A;

static void *ra_alloc(size_t n)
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

static void tone(int hz, int ms)
{
    if (A->sound) {
        aos_hal_beep(hz, ms);
    }
}

/* -------------------------------------------------------------------------- */
/* Preferences                                                                */

static void prefs_load(void)
{
    int32_t v;
    for (int i = 0; i < N_MINE; i++) {
        char k[12];
        A->mine[i] = MINE_DEFAULT[i];
        snprintf(k, sizeof k, "ra_m%d", i);
        if (aos_hal_pref_get_i32(k, &v) && v >= 0 && v < RA_MODES) A->mine[i].mode = (uint8_t)v;
        snprintf(k, sizeof k, "ra_b%d", i);
        if (aos_hal_pref_get_i32(k, &v) && v >= 5 && v <= 10800) A->mine[i].base_s = v;
        snprintf(k, sizeof k, "ra_e%d", i);
        if (aos_hal_pref_get_i32(k, &v) && v >= 0 && v <= 60) A->mine[i].extra_s = v;
    }
    A->sel = SEL_DEFAULT;
    if (aos_hal_pref_get_i32("ra_sel", &v) && v >= 0 && v < N_RHYTHMS) A->sel = v;
    A->sound = true;
    if (aos_hal_pref_get_i32("ra_snd", &v)) A->sound = v != 0;
}

static void prefs_save_mine(int i)
{
    char k[12];
    snprintf(k, sizeof k, "ra_m%d", i);
    aos_hal_pref_set_i32(k, A->mine[i].mode);
    snprintf(k, sizeof k, "ra_b%d", i);
    aos_hal_pref_set_i32(k, A->mine[i].base_s);
    snprintf(k, sizeof k, "ra_e%d", i);
    aos_hal_pref_set_i32(k, A->mine[i].extra_s);
}

static const ra_rhythm_t *rhythm_at(int i)
{
    return i < N_MINE ? &A->mine[i] : &PRESETS[i - N_MINE].r;
}

static void rhythm_name(int i, char *out, size_t n)
{
    if (i < N_MINE) {
        snprintf(out, n, _("Mío %d"), i + 1);
    } else {
        snprintf(out, n, "%s", _(PRESETS[i - N_MINE].name));
    }
}

static void fmt_base(int32_t s, char *out, size_t n)
{
    if (s < 60) {
        snprintf(out, n, _("%d s"), (int)s);
    } else if (s % 60 == 0) {
        snprintf(out, n, _("%d min"), (int)(s / 60));
    } else {
        snprintf(out, n, "%d:%02d", (int)(s / 60), (int)(s % 60));
    }
}

/* "3 + 2", "5 min", "30 s": the rhythm in a few characters. */
static void fmt_rhythm(const ra_rhythm_t *r, char *out, size_t n)
{
    if (r->mode == RA_FISCHER || r->mode == RA_BRONSTEIN) {
        if (r->base_s % 60 == 0) {
            snprintf(out, n, "%d + %d", (int)(r->base_s / 60), (int)r->extra_s);
        } else {
            char b[16];
            fmt_base(r->base_s, b, sizeof b);
            snprintf(out, n, "%s + %d", b, (int)r->extra_s);
        }
        return;
    }
    fmt_base(r->base_s, out, n);
}

/* "Incremento 2 s", "Por turno": the line under a rhythm's name. */
static void fmt_mode(const ra_rhythm_t *r, char *out, size_t n)
{
    if (r->mode == RA_FISCHER && r->extra_s == 0) {
        snprintf(out, n, "%s", _("Sin incremento"));
    } else if (mode_has_extra(r->mode)) {
        snprintf(out, n, "%s %d s", _(MODE_NAME[r->mode]), (int)r->extra_s);
    } else {
        snprintf(out, n, "%s", _(MODE_NAME[r->mode]));
    }
}

/* -------------------------------------------------------------------------- */
/* Small builders                                                             */

static lv_obj_t *plain(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static lv_obj_t *box(lv_obj_t *parent, uint32_t color, int32_t radius)
{
    lv_obj_t *o = plain(parent);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, radius, 0);
    return o;
}

static lv_obj_t *flat_button(lv_obj_t *parent, int32_t w, int32_t h, uint32_t color,
                             const lv_font_t *font, const char *text,
                             lv_event_cb_t cb, void *ud, lv_obj_t **out_label)
{
    lv_obj_t *btn = box(parent, color, h / 3);
    lv_obj_set_size(btn, w, h);
    lv_obj_set_style_bg_opa(btn, LV_OPA_50, LV_STATE_PRESSED);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    if (cb) {
        lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, ud);
    }
    lv_obj_t *label = aos_label(btn, text, font, AOS_C_TEXT);
    lv_obj_center(label);
    if (out_label) {
        *out_label = label;
    }
    return btn;
}

/* -------------------------------------------------------------------------- */
/* A half: placing things the right way up for its player                     */

/* (x, y, w, h) in the half's own coordinates as its player reads them:
 * y = 0 is the edge by the middle strip. The top player's half is the same
 * picture turned half a revolution. */
static void place(int p, lv_obj_t *o, int32_t x, int32_t y, int32_t w, int32_t h)
{
    if (p == 1) {
        x = SCR_W - x - w;
        y = HALF_H - y - h;
    }
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
}

/* bits a b c d e f g */
static const uint8_t SEGS[10] = { 0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F };

static void digit_place(int p, digit_t *d, int32_t x, int32_t y, int32_t w, int32_t h, int32_t t)
{
    int32_t g  = t / 4 > 1 ? t / 4 : 1;
    int32_t hw = w - t - 2 * g;                     /* a horizontal's length */
    int32_t vh = h / 2 - t / 2 - 2 * g;             /* a vertical's          */
    int32_t hx = x + t / 2 + g;
    place(p, d->seg[0], hx,         y,                 hw, t);    /* a */
    place(p, d->seg[1], x + w - t,  y + t / 2 + g,     t, vh);    /* b */
    place(p, d->seg[2], x + w - t,  y + h / 2 + g,     t, vh);    /* c */
    place(p, d->seg[3], hx,         y + h - t,         hw, t);    /* d */
    place(p, d->seg[4], x,          y + h / 2 + g,     t, vh);    /* e */
    place(p, d->seg[5], x,          y + t / 2 + g,     t, vh);    /* f */
    place(p, d->seg[6], hx,         y + h / 2 - t / 2, hw, t);    /* g */
    for (int s = 0; s < 7; s++) {
        lv_obj_set_style_radius(d->seg[s], t / 2, 0);
        lv_obj_remove_flag(d->seg[s], LV_OBJ_FLAG_HIDDEN);
    }
}

static void digit_hide(digit_t *d)
{
    for (int s = 0; s < 7; s++) {
        lv_obj_add_flag(d->seg[s], LV_OBJ_FLAG_HIDDEN);
    }
}

static void digit_set(digit_t *d, char ch)
{
    uint8_t m = (ch >= '0' && ch <= '9') ? SEGS[ch - '0'] : 0;
    for (int s = 0; s < 7; s++) {
        lv_obj_set_style_bg_opa(d->seg[s], (m >> s) & 1 ? LV_OPA_COVER : GHOST_OPA, 0);
    }
}

/* A new shape of the time ("8:88" to "8.8", say): every slot moves. */
static void half_layout(int p, const char *pattern)
{
    half_t *h = &A->half[p];
    int n = (int)strlen(pattern), ndig = 0, nsep = 0;
    for (int i = 0; i < n; i++) {
        if (pattern[i] == '8') ndig++; else nsep++;
    }
    /* widths in units of a digit: a separator is 0.22, a gap 0.24 */
    int32_t units100 = ndig * 100 + nsep * 22 + (n - 1) * 24;
    int32_t dw = DIG_ROOM * 100 / units100;
    if (dw > DIG_MAX_W) dw = DIG_MAX_W;
    int32_t dh  = dw * 7 / 4;
    int32_t t   = dw * 19 / 100;
    int32_t sw  = dw * 22 / 100;
    int32_t gap = dw * 24 / 100;
    int32_t tot = ndig * dw + nsep * sw + (n - 1) * gap;
    int32_t x   = (SCR_W - tot) / 2;
    int32_t y   = DIG_Y + (DIG_H - dh) / 2;

    int di = 0, ci = 0;
    bool dot = false;
    for (int i = 0; i < n; i++) {
        if (pattern[i] == '8') {
            if (di < NDIG) digit_place(p, &h->dig[di++], x, y, dw, dh, t);
            x += dw;
        } else if (pattern[i] == ':') {
            if (ci < NSEP) {
                int32_t cx = x + (sw - t) / 2;
                place(p, h->colon[ci][0], cx, y + dh * 3 / 10 - t / 2, t, t);
                place(p, h->colon[ci][1], cx, y + dh * 7 / 10 - t / 2, t, t);
                for (int k = 0; k < 2; k++) {
                    lv_obj_set_style_radius(h->colon[ci][k], t / 2, 0);
                    lv_obj_remove_flag(h->colon[ci][k], LV_OBJ_FLAG_HIDDEN);
                }
                ci++;
            }
            x += sw;
        } else {
            place(p, h->dot, x + (sw - t) / 2, y + dh - t, t, t);
            lv_obj_set_style_radius(h->dot, t / 2, 0);
            lv_obj_remove_flag(h->dot, LV_OBJ_FLAG_HIDDEN);
            dot = true;
            x += sw;
        }
        x += gap;
    }
    for (; di < NDIG; di++) digit_hide(&h->dig[di]);
    for (; ci < NSEP; ci++) {
        lv_obj_add_flag(h->colon[ci][0], LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(h->colon[ci][1], LV_OBJ_FLAG_HIDDEN);
    }
    if (!dot) lv_obj_add_flag(h->dot, LV_OBJ_FLAG_HIDDEN);
    snprintf(h->pattern, sizeof h->pattern, "%s", pattern);
    h->shown[0] = '\0';             /* every digit is set again */
}

static void half_colors(int p, uint32_t bg, uint32_t fg)
{
    half_t *h = &A->half[p];
    if (h->bg != bg) {
        lv_obj_set_style_bg_color(h->box, lv_color_hex(bg), 0);
        h->bg = bg;
    }
    if (h->fg == fg) {
        return;
    }
    lv_color_t c = lv_color_hex(fg);
    for (int d = 0; d < NDIG; d++)
        for (int s = 0; s < 7; s++) lv_obj_set_style_bg_color(h->dig[d].seg[s], c, 0);
    for (int i = 0; i < NSEP; i++)
        for (int k = 0; k < 2; k++) lv_obj_set_style_bg_color(h->colon[i][k], c, 0);
    lv_obj_set_style_bg_color(h->dot, c, 0);
    lv_obj_set_style_bg_color(h->bar, c, 0);
    h->fg = fg;
}

/* The line of text, drawn into its canvas and, for the top player, turned
 * round by reversing the pixels. */
static void half_info(int p, const char *txt, uint32_t col)
{
    half_t *h = &A->half[p];
    if (!h->cv_buf || (h->info_col == col && strcmp(h->info, txt) == 0)) {
        return;
    }
    snprintf(h->info, sizeof h->info, "%s", txt);
    h->info_col = col;

    lv_canvas_fill_bg(h->cv, lv_color_black(), LV_OPA_TRANSP);
    lv_layer_t layer;
    lv_canvas_init_layer(h->cv, &layer);
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.color = lv_color_hex(col);
    d.font  = aos_font_body;
    d.align = LV_TEXT_ALIGN_CENTER;
    d.text  = h->info;
    int32_t lh = lv_font_get_line_height(aos_font_body);
    int32_t y0 = (FL_H - lh) / 2;
    lv_area_t a = { 0, y0, FL_W - 1, y0 + lh - 1 };
    lv_draw_label(&layer, &d, &a);
    lv_canvas_finish_layer(h->cv, &layer);

    if (p == 1) {
        uint32_t *lo = h->cv_buf, *hi = h->cv_buf + FL_W * FL_H - 1;
        while (lo < hi) {
            uint32_t t = *lo;
            *lo++ = *hi;
            *hi-- = t;
        }
    }
    lv_obj_invalidate(h->cv);
}

static void fmt_time(int64_t ms, char *out, size_t n)
{
    if (ms < LOW_MS) {
        int t = (int)(ms / 100);
        snprintf(out, n, "%d.%d", t / 10, t % 10);
        return;
    }
    int s = (int)((ms + 999) / 1000);
    if (s >= 3600) {
        snprintf(out, n, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
    } else {
        snprintf(out, n, "%d:%02d", s / 60, s % 60);
    }
}

static void half_time(int p, int64_t ms)
{
    half_t *h = &A->half[p];
    char s[12], pat[12];
    fmt_time(ms, s, sizeof s);
    if (strcmp(s, h->shown) == 0) {
        return;
    }
    size_t n = strlen(s);
    for (size_t i = 0; i <= n; i++) {
        pat[i] = (s[i] >= '0' && s[i] <= '9') ? '8' : s[i];
    }
    if (strcmp(pat, h->pattern) != 0) {
        half_layout(p, pat);
    }
    int di = 0;
    for (size_t i = 0; i < n && di < NDIG; i++) {
        if (s[i] >= '0' && s[i] <= '9') {
            if (h->shown[i] != s[i]) digit_set(&h->dig[di], s[i]);
            di++;
        }
    }
    snprintf(h->shown, sizeof h->shown, "%s", s);
}

/* -------------------------------------------------------------------------- */
/* The clock's screen                                                         */

static void overlay_close(void)
{
    if (A->overlay) {
        lv_obj_delete(A->overlay);
        A->overlay   = NULL;
        A->snd_label = NULL;
    }
}

static void overlay_open(void);
static void list_show(void);

static void clock_reset(void)
{
    ra_rhythm_t r = *rhythm_at(A->sel);
    if (A->dev_secs > 0) {
        r.base_s = A->dev_secs;
    }
    ra_reset(&A->c, &r);
    A->warned[0] = A->warned[1] = false;
    A->tick_sec = -1;
    A->flash_until[0] = A->flash_until[1] = 0;
}

static void look(int p, uint64_t now, int64_t rem, uint32_t *bg, uint32_t *fg)
{
    const ra_clock_t *c = &A->c;
    *bg = 0x000000;
    *fg = 0x5A5A60;
    switch (c->state) {
    case RA_READY:
        *fg = 0xE8E8EC;
        break;
    case RA_RUN:
        if (p == c->turn) {
            *bg = 0x0B2C17;
            *fg = rem < LOW_MS ? 0xFF6B5E : 0xFFFFFF;
        }
        break;
    case RA_PAUSE:
        if (p == c->turn) *fg = 0xB4B4BA;
        break;
    case RA_FLAG:
        if (p == c->flagged) {
            *bg = 0x4C0B0B;
            *fg = 0xFF5A4E;
        } else {
            *fg = 0xE8E8EC;
        }
        break;
    }
    if (now < A->flash_until[p]) {
        *bg = 0x4C0B0B;
    }
}

static void render(uint64_t now)
{
    const ra_clock_t *c = &A->c;
    for (int p = 0; p < 2; p++) {
        half_t *h = &A->half[p];
        int64_t rem = ra_remaining(c, p, now);
        uint32_t bg, fg;
        look(p, now, rem, &bg, &fg);
        half_colors(p, bg, fg);
        half_time(p, rem);

        char txt[64];
        uint32_t col = 0x9A9AA0;
        switch (c->state) {
        case RA_READY:
            snprintf(txt, sizeof txt, "%s", _("Tocá y empieza el otro"));
            col = 0xFFFFFF;
            break;
        case RA_PAUSE:
            snprintf(txt, sizeof txt, "%s", _("Pausa"));
            break;
        case RA_FLAG:
            if (p == c->flagged) {
                snprintf(txt, sizeof txt, "%s", _("Sin tiempo"));
                col = 0xFFFFFF;
            } else {
                snprintf(txt, sizeof txt, "%s", _("Ganás por tiempo"));
                col = 0x30D158;
            }
            break;
        default:
            if (now < A->flash_until[p]) {
                snprintf(txt, sizeof txt, "%s", _("Se acabó el turno"));
                col = 0xFFFFFF;
            } else {
                snprintf(txt, sizeof txt, _("Jugadas: %d"), c->moves[p]);
                if (p == c->turn) col = 0xD0D0D4;
            }
            break;
        }
        half_info(p, txt, col);

        /* the delay drains as a bar under the digits */
        int32_t bw = 0;
        int64_t dl = (p == c->turn) ? ra_delay_left(c, now) : 0;
        if (dl > 0 && c->r.extra_s > 0) {
            bw = (int32_t)(dl * BAR_W / ((int64_t)c->r.extra_s * 1000));
            if (bw < BAR_H) bw = BAR_H;
        }
        if (bw != h->bar_w) {
            if (bw > 0) {
                place(p, h->bar, (SCR_W - bw) / 2, BAR_Y, bw, BAR_H);
                lv_obj_remove_flag(h->bar, LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_add_flag(h->bar, LV_OBJ_FLAG_HIDDEN);
            }
            h->bar_w = bw;
        }
    }

    if ((int)c->state != A->last_state) {
        static const char *const SYM[] = {
            [RA_READY] = LV_SYMBOL_LIST, [RA_RUN] = LV_SYMBOL_PAUSE,
            [RA_PAUSE] = LV_SYMBOL_PLAY, [RA_FLAG] = LV_SYMBOL_REFRESH,
        };
        lv_label_set_text(A->mid_sym, SYM[c->state]);
        A->last_state = (int)c->state;
    }
}

/* The warnings of the player on turn: one beep at ten seconds, a tick for
 * each of the last five. */
static void warn(uint64_t now)
{
    const ra_clock_t *c = &A->c;
    if (c->state != RA_RUN) {
        return;
    }
    int p = c->turn;
    int64_t rem = ra_remaining(c, p, now);
    if (rem > LOW_MS + 1000) {
        A->warned[p] = false;
    } else if (!A->warned[p] && rem <= LOW_MS && (int64_t)c->r.base_s * 1000 > 2 * LOW_MS) {
        A->warned[p] = true;
        tone(1568, 90);
    }
    int sec = (int)((rem + 999) / 1000);
    if (sec <= 5 && sec >= 1 && sec != A->tick_sec && ra_delay_left(c, now) == 0) {
        tone(1175, 35);
    }
    A->tick_sec = sec;
}

static void frame_cb(lv_timer_t *t)
{
    (void)t;
    if (A->view != VIEW_CLOCK) {
        return;
    }
    uint64_t now = aos_hal_uptime_ms();
    switch (ra_update(&A->c, now)) {
    case RA_EV_FLAG:
        tone(880, 250);
        tone(660, 250);
        tone(440, 700);
        aos_hal_log("ajedrez", "flag: player %d, moves %d/%d", A->c.flagged,
                    A->c.moves[0], A->c.moves[1]);
        break;
    case RA_EV_TURN_OVER:
        A->flash_until[1 - A->c.turn] = now + 1500;
        A->tick_sec = -1;
        tone(880, 180);
        tone(440, 350);
        break;
    default:
        break;
    }
    warn(now);
    render(now);
}

static void half_cb(lv_event_t *e)
{
    int p = (int)(intptr_t)lv_event_get_user_data(e);
    if (A->overlay) {
        return;
    }
    uint64_t now = aos_hal_uptime_ms();
    bool was_ready = A->c.state == RA_READY;
    if (!ra_press(&A->c, p, now)) {
        return;
    }
    A->tick_sec = -1;
    A->flash_until[p] = 0;
    tone(was_ready ? 1320 : 2093, was_ready ? 60 : 14);
    if (was_ready) {
        char r[24];
        fmt_rhythm(&A->c.r, r, sizeof r);
        aos_hal_log("ajedrez", "start %s, mode %d", r, A->c.r.mode);
    }
    render(now);
}

static void mid_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    uint64_t now = aos_hal_uptime_ms();
    switch (A->c.state) {
    case RA_READY:
        if (code == LV_EVENT_SHORT_CLICKED) list_show();
        break;
    case RA_RUN:
        if (code == LV_EVENT_LONG_PRESSED) {
            ra_pause(&A->c, now);
            tone(988, 40);
            render(now);
            overlay_open();
        } else if (code == LV_EVENT_SHORT_CLICKED) {
            aos_ui_toast(_("Mantené apretado para pausar"), 1400);
        }
        break;
    default:
        if (code == LV_EVENT_SHORT_CLICKED) overlay_open();
        break;
    }
}

static void mid_refresh(void)
{
    char r[24];
    fmt_rhythm(rhythm_at(A->sel), r, sizeof r);
    if (A->dev_secs > 0) {
        snprintf(r, sizeof r, "%d s", (int)A->dev_secs);
    }
    lv_label_set_text(A->mid_txt, r);
    lv_label_set_text(A->mid_snd, A->sound ? LV_SYMBOL_VOLUME_MAX : LV_SYMBOL_MUTE);
}

static void act_cb(lv_event_t *e)
{
    act_t act = (act_t)(intptr_t)lv_event_get_user_data(e);
    uint64_t now = aos_hal_uptime_ms();
    switch (act) {
    case ACT_RESUME:
        overlay_close();
        ra_resume(&A->c, now);
        break;
    case ACT_RESTART:
        overlay_close();
        clock_reset();
        break;
    case ACT_LIST:
        overlay_close();
        list_show();
        return;
    case ACT_SOUND:
        A->sound = !A->sound;
        aos_hal_pref_set_i32("ra_snd", A->sound);
        if (A->snd_label) {
            lv_label_set_text(A->snd_label, A->sound ? _("Sonido: sí") : _("Sonido: no"));
        }
        mid_refresh();
        tone(1320, 40);
        return;
    }
    render(now);
}

static void overlay_open(void)
{
    overlay_close();
    bool over = A->c.state == RA_FLAG;

    lv_obj_t *o = box(A->clockv, 0x000000, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_70, 0);
    lv_obj_set_size(o, SCR_W, 448);
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);      /* swallows the halves' taps */
    A->overlay = o;

    lv_obj_t *card = box(o, 0x1C1C1E, 28);
    lv_obj_set_size(card, 300, 290);
    lv_obj_align(card, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(0x3A3A3C), 0);
    lv_obj_set_style_border_width(card, 2, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(card, 10, 0);

    aos_label(card, over ? _("Se acabó el tiempo") : _("Pausa"), aos_font_body, AOS_C_DIM);
    if (!over) {
        flat_button(card, 250, 54, 0x248A3D, aos_font_body, _("Seguir"),
                    act_cb, (void *)(intptr_t)ACT_RESUME, NULL);
    }
    flat_button(card, 250, 50, over ? 0x248A3D : 0x3A3A3C, aos_font_body,
                over ? _("Revancha") : _("Reiniciar"),
                act_cb, (void *)(intptr_t)ACT_RESTART, NULL);
    flat_button(card, 250, 50, 0x3A3A3C, aos_font_body, _("Ritmos"),
                act_cb, (void *)(intptr_t)ACT_LIST, NULL);
    flat_button(card, 250, 50, 0x2C2C2E, aos_font_body,
                A->sound ? _("Sonido: sí") : _("Sonido: no"),
                act_cb, (void *)(intptr_t)ACT_SOUND, &A->snd_label);
}

static void build_half(int p)
{
    half_t *h = &A->half[p];
    h->box = box(A->clockv, 0x000000, 0);
    lv_obj_set_pos(h->box, 0, p == 0 ? BOT_Y : 0);
    lv_obj_set_size(h->box, SCR_W, HALF_H);
    lv_obj_add_flag(h->box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(h->box, half_cb, LV_EVENT_PRESSED, (void *)(intptr_t)p);

    for (int d = 0; d < NDIG; d++)
        for (int s = 0; s < 7; s++) h->dig[d].seg[s] = box(h->box, 0xFFFFFF, 0);
    for (int i = 0; i < NSEP; i++)
        for (int k = 0; k < 2; k++) h->colon[i][k] = box(h->box, 0xFFFFFF, 0);
    h->dot = box(h->box, 0xFFFFFF, 0);
    h->bar = box(h->box, 0xFFFFFF, BAR_H / 2);
    lv_obj_add_flag(h->bar, LV_OBJ_FLAG_HIDDEN);
    h->fg = 0xFFFFFF;
    h->bg = 0x000000;

    h->cv_buf = ra_alloc((size_t)FL_W * FL_H * 4);
    h->cv = lv_canvas_create(h->box);
    lv_obj_remove_flag(h->cv, LV_OBJ_FLAG_CLICKABLE);
    if (h->cv_buf) {
        lv_canvas_set_buffer(h->cv, h->cv_buf, FL_W, FL_H, LV_COLOR_FORMAT_ARGB8888);
    }
    place(p, h->cv, FL_X, FL_Y, FL_W, FL_H);
    h->info_col = 1;                /* no colour: the first text always draws */
}

static void build_clock(void)
{
    A->clockv = plain(A->root);
    lv_obj_set_size(A->clockv, SCR_W, 448);
    lv_obj_set_style_bg_color(A->clockv, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(A->clockv, LV_OPA_COVER, 0);

    build_half(0);
    build_half(1);

    lv_obj_t *mid = plain(A->clockv);
    lv_obj_set_pos(mid, 0, MID_Y);
    lv_obj_set_size(mid, SCR_W, MID_H);

    A->mid_btn = box(mid, 0x2C2C2E, 18);
    lv_obj_set_size(A->mid_btn, 104, 40);
    lv_obj_center(A->mid_btn);
    lv_obj_set_style_bg_color(A->mid_btn, lv_color_hex(0x48484A), LV_STATE_PRESSED);
    lv_obj_add_flag(A->mid_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(A->mid_btn, mid_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_add_event_cb(A->mid_btn, mid_cb, LV_EVENT_LONG_PRESSED, NULL);
    A->mid_sym = aos_label(A->mid_btn, LV_SYMBOL_LIST, aos_font_body, AOS_C_TEXT);
    lv_obj_center(A->mid_sym);

    A->mid_txt = aos_label(mid, "", aos_font_small, AOS_C_DIM);
    lv_obj_align(A->mid_txt, LV_ALIGN_LEFT_MID, 16, 0);
    A->mid_snd = aos_label(mid, "", aos_font_small, AOS_C_DIM);
    lv_obj_align(A->mid_snd, LV_ALIGN_RIGHT_MID, -18, 0);
    A->last_state = -1;
}

static void keep_awake(bool on)
{
    if (on) A->self->desc.flags |= AOS_APP_FLAG_KEEP_AWAKE;
    else    A->self->desc.flags &= ~(uint32_t)AOS_APP_FLAG_KEEP_AWAKE;
}

static void clock_show(void)
{
    if (A->listv) { lv_obj_delete(A->listv); A->listv = NULL; }
    if (A->editv) { lv_obj_delete(A->editv); A->editv = NULL; }
    lv_obj_remove_flag(A->clockv, LV_OBJ_FLAG_HIDDEN);
    A->view = VIEW_CLOCK;
    keep_awake(true);
    mid_refresh();
    render(aos_hal_uptime_ms());
}

/* -------------------------------------------------------------------------- */
/* The list of rhythms                                                        */

static void edit_show(int i);

static void pick_cb(lv_event_t *e)
{
    A->sel = (int)(intptr_t)lv_event_get_user_data(e);
    aos_hal_pref_set_i32("ra_sel", A->sel);
    clock_reset();
    clock_show();
}

static void edit_cb(lv_event_t *e)
{
    edit_show((int)(intptr_t)lv_event_get_user_data(e));
}

static void sound_row_cb(lv_event_t *e)
{
    lv_obj_t *label = lv_event_get_user_data(e);
    A->sound = !A->sound;
    aos_hal_pref_set_i32("ra_snd", A->sound);
    lv_label_set_text(label, A->sound ? _("Sonido: sí") : _("Sonido: no"));
    tone(1320, 40);
}

static void section(lv_obj_t *parent, const char *text)
{
    lv_obj_t *l = aos_label(parent, text, aos_font_small, AOS_C_DIM);
    lv_obj_set_width(l, 330);
    lv_obj_set_style_pad_top(l, 6, 0);
}

static lv_obj_t *rhythm_row(lv_obj_t *parent, int i)
{
    const ra_rhythm_t *r = rhythm_at(i);
    char name[32], mode[48], big[24];
    rhythm_name(i, name, sizeof name);
    fmt_mode(r, mode, sizeof mode);
    fmt_rhythm(r, big, sizeof big);

    lv_obj_t *row = box(parent, 0x1C1C1E, 18);
    lv_obj_set_size(row, 340, 68);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(row, lv_color_hex(0x3A3A3C), LV_STATE_PRESSED);
    lv_obj_add_event_cb(row, pick_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    if (i == A->sel) {
        lv_obj_set_style_border_color(row, AOS_C_GREEN, 0);
        lv_obj_set_style_border_width(row, 3, 0);
    }

    lv_obj_t *l = aos_label(row, name, aos_font_body, AOS_C_TEXT);
    lv_obj_set_pos(l, 16, 9);
    l = aos_label(row, mode, aos_font_small, AOS_C_DIM);
    lv_obj_set_pos(l, 16, 38);

    int32_t right = -16;
    if (i < N_MINE) {
        lv_obj_t *ed = flat_button(row, 52, 52, 0x3A3A3C, aos_font_body, LV_SYMBOL_EDIT,
                                   edit_cb, (void *)(intptr_t)i, NULL);
        lv_obj_align(ed, LV_ALIGN_RIGHT_MID, -8, 0);
        right = -72;
    }
    l = aos_label(row, big, aos_font_title, AOS_C_TEXT);
    lv_obj_align(l, LV_ALIGN_RIGHT_MID, right, 0);
    return row;
}

static void list_show(void)
{
    overlay_close();
    if (A->editv) { lv_obj_delete(A->editv); A->editv = NULL; }
    if (A->listv) { lv_obj_delete(A->listv); }
    lv_obj_add_flag(A->clockv, LV_OBJ_FLAG_HIDDEN);
    A->view = VIEW_LIST;
    keep_awake(false);

    lv_obj_t *v = lv_obj_create(A->root);
    lv_obj_remove_style_all(v);
    lv_obj_set_size(v, SCR_W, 448);
    lv_obj_set_style_bg_color(v, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(v, LV_OPA_COVER, 0);
    lv_obj_set_flex_flow(v, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(v, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_top(v, 14, 0);
    lv_obj_set_style_pad_bottom(v, 80, 0);  /* the last row scrolls up into reach */
    lv_obj_set_style_pad_row(v, 8, 0);
    lv_obj_set_scroll_dir(v, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(v, LV_SCROLLBAR_MODE_OFF);
    A->listv = v;

    lv_obj_t *t = aos_label(v, _("Reloj de ajedrez"), aos_font_body, AOS_C_TEXT);
    lv_obj_set_style_pad_bottom(t, 4, 0);

    lv_obj_t *selrow = NULL;
    section(v, _("Tus ritmos"));
    for (int i = 0; i < N_MINE; i++) {
        lv_obj_t *row = rhythm_row(v, i);
        if (i == A->sel) selrow = row;
    }
    section(v, _("Para elegir"));
    for (int i = N_MINE; i < N_RHYTHMS; i++) {
        lv_obj_t *row = rhythm_row(v, i);
        if (i == A->sel) selrow = row;
    }

    lv_obj_t *snd_label;
    lv_obj_t *snd = flat_button(v, 340, 56, 0x1C1C1E, aos_font_body,
                                A->sound ? _("Sonido: sí") : _("Sonido: no"),
                                NULL, NULL, &snd_label);
    lv_obj_add_event_cb(snd, sound_row_cb, LV_EVENT_CLICKED, snd_label);

    if (selrow) {
        /* the chosen one in the middle of the glass, the title if it fits */
        lv_obj_update_layout(v);
        int32_t y = lv_obj_get_y(selrow) - (448 - lv_obj_get_height(selrow)) / 2;
        if (y > 0) lv_obj_scroll_to_y(v, y, LV_ANIM_OFF);
    }
}

/* -------------------------------------------------------------------------- */
/* Editing one of your rhythms                                                */

static int32_t step_base(int32_t b, int dir)
{
    int32_t v = dir > 0 ? b : b - 1;
    int32_t s = v < 60 ? 5 : v < 300 ? 15 : v < 1200 ? 60 : v < 3600 ? 300 : 900;
    b = dir > 0 ? (b / s + 1) * s : ((b - 1) / s) * s;
    if (b < 5) b = 5;
    if (b > 10800) b = 10800;
    return b;
}

static void edit_refresh(void)
{
    ra_rhythm_t *r = &A->mine[A->edit_i];
    char buf[32];
    lv_label_set_text(A->ed_mode, _(MODE_NAME[r->mode]));
    fmt_base(r->base_s, buf, sizeof buf);
    lv_label_set_text(A->ed_base, buf);
    lv_label_set_text(A->ed_base_cap, r->mode == RA_TURN ? _("Tiempo por turno")
                                                         : _("Tiempo de cada uno"));
    snprintf(buf, sizeof buf, _("%d s"), (int)r->extra_s);
    lv_label_set_text(A->ed_extra, buf);
    lv_label_set_text(A->ed_extra_cap, r->mode == RA_DELAY ? _("Retardo")
                                                           : _("Extra por jugada"));
    if (mode_has_extra(r->mode)) lv_obj_remove_flag(A->ed_extra_row, LV_OBJ_FLAG_HIDDEN);
    else                         lv_obj_add_flag(A->ed_extra_row, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(A->ed_help, _(MODE_HELP[r->mode]));
}

enum { ED_MODE = 0, ED_BASE = 2, ED_EXTRA = 4 };

static void step_cb(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    int dir = (k & 1) ? 1 : -1;
    ra_rhythm_t *r = &A->mine[A->edit_i];
    switch (k & ~1) {
    case ED_MODE:
        if (lv_event_get_code(e) != LV_EVENT_SHORT_CLICKED) return;
        r->mode = (uint8_t)((r->mode + dir + RA_MODES) % RA_MODES);
        break;
    case ED_BASE:
        r->base_s = step_base(r->base_s, dir);
        break;
    default:
        r->extra_s += dir;
        if (r->extra_s < 0) r->extra_s = 0;
        if (r->extra_s > 60) r->extra_s = 60;
        break;
    }
    edit_refresh();
}

static lv_obj_t *stepper(lv_obj_t *parent, int32_t y, int k, bool arrows,
                         lv_obj_t **cap, lv_obj_t **val)
{
    lv_obj_t *row = box(parent, 0x1C1C1E, 20);
    lv_obj_set_size(row, 344, 80);
    lv_obj_set_pos(row, 12, y);

    *cap = aos_label(row, "", aos_font_small, AOS_C_DIM);
    lv_obj_align(*cap, LV_ALIGN_TOP_MID, 0, 6);
    *val = aos_label(row, "", aos_font_title, AOS_C_TEXT);
    lv_obj_align(*val, LV_ALIGN_CENTER, 0, 10);

    for (int s = 0; s < 2; s++) {
        lv_obj_t *b = flat_button(row, 60, 56, 0x3A3A3C, aos_font_title,
                                  arrows ? (s ? LV_SYMBOL_RIGHT : LV_SYMBOL_LEFT)
                                         : (s ? LV_SYMBOL_PLUS : LV_SYMBOL_MINUS),
                                  NULL, NULL, NULL);
        /* SHORT_CLICKED, not CLICKED: a hold that repeats must not add one
         * more step when the finger comes off */
        lv_obj_add_event_cb(b, step_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)(k | s));
        lv_obj_add_event_cb(b, step_cb, LV_EVENT_LONG_PRESSED_REPEAT, (void *)(intptr_t)(k | s));
        lv_obj_align(b, s ? LV_ALIGN_RIGHT_MID : LV_ALIGN_LEFT_MID, s ? -10 : 10, 0);
    }
    return row;
}

static void use_cb(lv_event_t *e)
{
    (void)e;
    prefs_save_mine(A->edit_i);
    A->sel = A->edit_i;
    aos_hal_pref_set_i32("ra_sel", A->sel);
    clock_reset();
    clock_show();
}

static void edit_show(int i)
{
    if (A->listv) { lv_obj_delete(A->listv); A->listv = NULL; }
    A->view   = VIEW_EDIT;
    A->edit_i = i;

    lv_obj_t *v = plain(A->root);
    lv_obj_set_size(v, SCR_W, 448);
    lv_obj_set_style_bg_color(v, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(v, LV_OPA_COVER, 0);
    A->editv = v;

    char name[32];
    rhythm_name(i, name, sizeof name);
    A->ed_title = aos_label(v, name, aos_font_body, AOS_C_TEXT);
    lv_obj_align(A->ed_title, LV_ALIGN_TOP_MID, 0, 12);

    lv_obj_t *cap;
    stepper(v, 36, ED_MODE, true, &cap, &A->ed_mode);
    lv_label_set_text(cap, _("Modo"));
    stepper(v, 124, ED_BASE, false, &A->ed_base_cap, &A->ed_base);
    A->ed_extra_row = stepper(v, 212, ED_EXTRA, false, &A->ed_extra_cap, &A->ed_extra);

    A->ed_help = aos_label(v, "", aos_font_small, AOS_C_DIM);
    lv_obj_set_width(A->ed_help, 320);
    lv_obj_set_style_text_align(A->ed_help, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(A->ed_help, LV_LABEL_LONG_WRAP);
    lv_obj_align(A->ed_help, LV_ALIGN_TOP_MID, 0, 298);

    lv_obj_t *use = flat_button(v, 200, 48, 0x248A3D, aos_font_body, _("Usar"),
                                use_cb, NULL, NULL);
    lv_obj_align(use, LV_ALIGN_TOP_MID, 0, 342);   /* ends at 390, AOS_TOUCH_Y_MAX */
    edit_refresh();
}

/* -------------------------------------------------------------------------- */
/* Lifecycle                                                                  */

static bool back(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    uint64_t now = aos_hal_uptime_ms();
    switch (A->view) {
    case VIEW_EDIT:
        prefs_save_mine(A->edit_i);
        list_show();
        return true;
    case VIEW_LIST:
        return false;
    case VIEW_CLOCK:
    default:
        break;
    }
    switch (A->c.state) {
    case RA_READY:
        list_show();
        return true;
    case RA_RUN:
        /* the side button pauses; it never ends a game */
        ra_pause(&A->c, now);
        render(now);
        overlay_open();
        return true;
    default:
        if (A->overlay) overlay_close();
        else            overlay_open();
        return true;
    }
}

static void hide(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    if (A && A->c.state == RA_RUN) {
        ra_pause(&A->c, aos_hal_uptime_ms());
    }
}

static void *create(aos_app_t *self, lv_obj_t *root)
{
    A = ra_alloc(sizeof *A);
    if (!A) {
        return NULL;
    }
    A->self = self;
    A->root = root;
    lv_obj_set_style_bg_color(root, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);

    prefs_load();
    const char *env = getenv("RELOJ_SECS");     /* development: a short game */
    if (env && env[0]) {
        A->dev_secs = atoi(env);
    }

    build_clock();
    clock_reset();
    clock_show();
    A->timer = lv_timer_create(frame_cb, FRAME_MS, NULL);

    env = getenv("RELOJ_SCREEN");               /* development: straight to a screen */
    if (env && env[0] == 'l') list_show();
    if (env && env[0] == 'e') edit_show(0);
    if (env && env[0] == 'i') {                 /* the icon at the menu's three sizes */
        lv_obj_t *pane = box(A->clockv, 0x000000, 0);
        lv_obj_set_size(pane, SCR_W, 448);
        lv_obj_add_flag(pane, LV_OBJ_FLAG_CLICKABLE);
        static const int32_t SZ[3] = { 66, 74, 82 };
        for (int k = 0; k < 3; k++) {
            lv_obj_t *ic = aos_icon_create(pane, &self->desc, SZ[k] * 2);
            lv_obj_set_pos(ic, k == 1 ? 190 : 20, k * 140 + 6);
        }
    }
    return A;
}

static void destroy(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = inst;
    if (!a) {
        return;
    }
    if (a->timer) {
        lv_timer_delete(a->timer);
    }
    lv_obj_clean(a->root);
    for (int p = 0; p < 2; p++) {
        free(a->half[p].cv_buf);
    }
    free(a);
    A = NULL;
}

/* The icon: a chess clock, two faces in a wooden case, one button down. */
static const uint8_t ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, -19, -25, 16, 10, 3, AIC_C_LIT(0xD9D9DE), 255),   /* button up   */
    AIC_RECT(AIC_CENTER,  19, -22, 16,  6, 3, AIC_C_LIT(0xD9D9DE), 255),   /* button down */
    AIC_RECT(AIC_CENTER,   0,   6, 86, 50, 12, AIC_C_LIT(0x9A6233), 255),  /* the case    */
    AIC_INTO,
    AIC_RECT(AIC_CENTER, -21, 0, 36, 36, AIC_CIRCLE, AIC_C_LIT(0xF4F1EA), 255),
    AIC_INTO,
    AIC_HAND(AIC_DIV(28), 14, 0, AIC_C_BG),
    AIC_HAND(AIC_DIV(24), 9, 1200, AIC_C_BG),
    AIC_RECT(AIC_CENTER, 0, 0, 5, 5, AIC_CIRCLE, AIC_C_BG, 255),
    AIC_OUT,
    AIC_RECT(AIC_CENTER,  21, 0, 36, 36, AIC_CIRCLE, AIC_C_LIT(0xF4F1EA), 255),
    AIC_INTO,
    AIC_HAND(AIC_DIV(28), 14, 3450, AIC_C_BG),
    AIC_HAND(AIC_DIV(24), 9, 2700, AIC_C_BG),
    AIC_RECT(AIC_CENTER, 0, 0, 5, 5, AIC_CIRCLE, AIC_C_BG, 255),
    AIC_RECT(AIC_CENTER, 8, -13, 8, 6, 1, AIC_C_RED, 255),                 /* the flag    */
    AIC_OUT,
    AIC_OUT,
    AIC_END
};

static bool reloj_init(aos_app_t *app)
{
    app->desc.id       = APP_ID;
    app->desc.name     = "Reloj de ajedrez";
    app->desc.icon     = LV_SYMBOL_PAUSE;
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = 0x2F6B45;          /* the green of a tournament table */
    app->desc.color_b  = 0x123321;
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN | AOS_APP_FLAG_NO_SWIPE;
    app->desc.order    = 77;
    aos_icon_set_ops(app, ICON, sizeof ICON);

    app->create  = create;
    app->destroy = destroy;
    app->back    = back;
    app->hide    = hide;
    return true;
}

AOS_APP_ENTRY(reloj_init);
