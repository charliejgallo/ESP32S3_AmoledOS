/*
 * AmoledOS - Arduboy: the game's screen. The picture at the top, blitted
 * straight to the panel from LVGL's task, and the pad below it.
 *
 *     y  12..196   the console's screen: 128x64 drawn at 2.5x (320x160) or
 *                  at 2x (256x128). A tap on it opens the menu.
 *     y 206..388   the pad:
 *
 *          +---+       (=)             (B)
 *        +-+   +-+      menu       (A)
 *        +-+   +-+
 *          +---+
 *        x 0..167     168..199     x 200..367
 *
 * At 2.5x two of the game's pixels are five of the watch's: each has two of
 * its own and the one between them is half and half. All come out the same
 * width, so text and dithers stay even, which rounding (3 and 2) would not
 * do.
 *
 * The fingers, as in the Game Boy (gb_pad.c there): each owns what it landed
 * on until it lifts; the cross gives eight directions from the thumb's angle,
 * the plain ones wider, its height taken with care of the other finger's
 * (aos_cross.h);
 * A and B are told apart by COLUMN only, since the chip can hand a second
 * finger the first one's height (docs/GESTURES.md), a thumb on the seam
 * presses both, and one that rolls from A to B changes button without
 * lifting. The cross and the buttons sit level with each other on purpose.
 *
 * Without a second finger (aos_gesture_multitouch() false) one finger works
 * through LVGL's events, owning things the same way.
 */
#include "ab_app.h"

#include "aos_app.h"
#include "aos_hal.h"
#include "aos_ui.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_gesture.h"
#include "aos_cross.h"

#include <stdlib.h>
#include <string.h>


/* the picture's buffer: always the 2.5x one, the 2x in the middle of it */
#define PIC_W           320
#define PIC_H           160
#define PIC_X           24
#define PIC_Y           24
#define SMALL_X         ((PIC_W - 2 * AB_W) / 2)
#define SMALL_Y         ((PIC_H - 2 * AB_H) / 2)
#define CASE_X          12              /* the console's screen around it */
#define CASE_Y          12
#define CASE_W          344
#define CASE_H          184

/* the cross: three cells of CELL, its centre at (DX, DY) */
#define DX              92
#define DY              306
#define CELL            50
#define DEAD_R          11              /* a thumb this close to the centre: nothing */
#define THUMB_LOW       10              /* with a button held: aos_cross_dirs()      */
#define THUMB_BAND      26
#define CROSS_R         168             /* the cross's column ends here              */
#define BTN_L           200             /* the buttons' starts here                  */
#define PAD_TOP         200
#define MENU_B          244             /* above this, between the two: the menu     */

/* A low and left, B high and right, as on the Arduboy */
#define A_X             246
#define A_Y             334
#define B_X             322
#define B_Y             278
#define BTN_R           37
#define SEAM_L          279             /* between the two circles: both */
#define SEAM_R          289

#define MIN_PRESS_MS    50              /* three steps: a quick tap is seen  */
#define MENU_TAP_MS     600             /* a tap on the picture, not a rest  */
#define SETTLE_MS       250             /* the tap that brought the pad here ends */

#define C_BG            0x000000
#define C_CASE          0x34343E
#define C_CROSS         0x2C2C34
#define C_CROSS_LIT     0x6A6A7A
#define C_BTN           0xB4322F
#define C_BTN_LIT       0xFF7A70

static const struct { const char *name; uint32_t paper, ink; } PALETTES[AB_PAL_N] = {
    [AB_PAL_OLED]  = { N_("OLED"),           0x000000, 0xE6F2FF },
    [AB_PAL_BW]    = { N_("Blanco/negro"), 0x000000, 0xFFFFFF },
    [AB_PAL_AMBER] = { N_("Ámbar"),          0x140A00, 0xFFB000 },
    [AB_PAL_GREEN] = { N_("Verde"),          0x001400, 0x33FF66 },
    [AB_PAL_GB]    = { N_("Game Boy"),       0x9BBC0F, 0x0F380F },
    [AB_PAL_BLUE]  = { N_("Azul"),           0x1838C8, 0xE6EEFF },
    [AB_PAL_PAPER] = { N_("Papel"),          0xE8E2D0, 0x23211E },
};

const char *ab_palette_name(int p)
{
    return p >= 0 && p < AB_PAL_N ? PALETTES[p].name : "";
}

enum { OWN_NONE = -1, OWN_CROSS = 1, OWN_BUTTONS, OWN_MENU };
enum { ARM_UP, ARM_DOWN, ARM_LEFT, ARM_RIGHT, ARM_N };

struct ab_pad {
    lv_obj_t   *root, *scr, *touch, *msg;
    lv_obj_t   *arm[ARM_N], *btn_a, *btn_b, *led;
#ifdef AOS_SIM
    lv_obj_t   *canvas;                 /* the simulator has no panel to blit to */
#endif
    /* two buffers in turn: a blit only queues the transfer, so the one just
     * sent stays untouched until the next picture */
    uint16_t   *pic[2];
    int         pic_next, pic_last;
    uint8_t    *px, *old;               /* AB_W x AB_H intensities: this picture, the one shown */
    uint16_t    lut[256];
    int         palette;
    bool        big;
    uint8_t     margins;                /* buffers whose margins are to be painted, a bit each */
    bool        stale;                  /* the look changed: draw even an equal picture */
    uint8_t     led_now;
    uint8_t     flicker;                /* 0..8: how many of the last steps drew several times */

    void      (*on_menu)(void *);
    void       *user;

    bool        multi, shown, tapped;
    uint8_t     fid[2];                 /* the finger's id, 0 = none */
    int         fown[2];
    float       fx[2], fy[2];
    uint32_t    fdown_ms[2];
    uint32_t    since_ms;               /* the pad came to the front */
    uint32_t    bits, lit, bit_ms[6];
    aos_cross_t cross;

    /* the one-finger fallback, fed by LVGL's events */
    bool        one_down;
    uint8_t     one_id;
    float       one_x, one_y;

    char       *script;
    const char *script_at;
    uint32_t    script_t0, script_bits;
    uint32_t    drawn;
};

/* ---- the picture ----------------------------------------------------------- */

/* 'v' of 255 parts of ink over the paper. It is light that mixes, in the grey
 * a game flickers and in the pixels between two at 2.5x, so the mix is of the
 * squares (a gamma of 2): of the values themselves, half would look a fifth. */
static uint16_t color(uint32_t paper, uint32_t ink, uint32_t v)
{
    uint32_t c[3];
    for (int i = 0; i < 3; i++) {
        uint32_t p = (paper >> (16 - 8 * i)) & 255, k = (ink >> (16 - 8 * i)) & 255;
        uint32_t sq = (p * p * (255 - v) + k * k * v) / 255;
        for (c[i] = 0; (c[i] + 1) * (c[i] + 1) <= sq; c[i]++) { }
    }
    uint32_t w = (c[0] >> 3) << 11 | (c[1] >> 2) << 5 | c[2] >> 3;
#ifndef AOS_SIM
    w = (w >> 8 | w << 8) & 0xFFFF;                 /* the panel is big-endian */
#endif
    return (uint16_t)w;
}

/* 128 intensities to 320 pixels: a a (a+b)/2 b b */
static void row_big(const uint16_t *lut, const uint8_t *v, uint16_t *o)
{
    for (int x = 0; x < AB_W; x += 2, o += 5) {
        uint32_t a = v[x], b = v[x + 1];
        o[0] = o[1] = lut[a];
        o[2] = a == b ? o[0] : lut[(a + b) >> 1];
        o[3] = o[4] = lut[b];
    }
}

static void draw(ab_pad_t *p, uint16_t *out, bool margins)
{
    const uint8_t *v = p->px;
    if (p->big) {
        uint8_t mid[AB_W];
        for (int y = 0; y < AB_H; y += 2, v += 2 * AB_W, out += 5 * PIC_W) {
            const uint8_t *w = v + AB_W;
            for (int x = 0; x < AB_W; x++) mid[x] = (uint8_t)((v[x] + w[x]) >> 1);
            row_big(p->lut, v, out);
            memcpy(out + PIC_W, out, PIC_W * 2);
            row_big(p->lut, mid, out + 2 * PIC_W);
            row_big(p->lut, w, out + 3 * PIC_W);
            memcpy(out + 4 * PIC_W, out + 3 * PIC_W, PIC_W * 2);
        }
        return;
    }
    if (margins)
        for (int i = 0; i < PIC_W * PIC_H; i++) out[i] = p->lut[0];
    out += SMALL_Y * PIC_W + SMALL_X;
    for (int y = 0; y < AB_H; y++, v += AB_W, out += 2 * PIC_W) {
        for (int x = 0; x < AB_W; x++) out[2 * x] = out[2 * x + 1] = p->lut[v[x]];
        memcpy(out + PIC_W, out, 2 * AB_W * 2);
    }
}

static void send(ab_pad_t *p, int i)
{
#ifdef AOS_SIM
    lv_canvas_set_buffer(p->canvas, p->pic[i], PIC_W, PIC_H, LV_COLOR_FORMAT_RGB565);
    lv_obj_invalidate(p->canvas);
    p->pic_last = i;
#else
    if (aos_hal_display_blit(PIC_X, PIC_Y, PIC_W, PIC_H, p->pic[i])) p->pic_last = i;
#endif
}

static void show(ab_pad_t *p)
{
    int i = p->pic_next;
    if (!p->pic[i]) return;
    draw(p, p->pic[i], (p->margins >> i) & 1);
    p->margins &= (uint8_t)~(1u << i);
    p->pic_next = i ^ 1;
    p->stale = false;
    send(p, i);
    p->drawn++;
}

static void led_show(ab_pad_t *p, uint8_t led)
{
    if (led == p->led_now) return;
    p->led_now = led;
    uint32_t c = (led & 1 ? 0xFF3030u : 0) | (led & 2 ? 0x30FF30u : 0) | (led & 4 ? 0x3050FFu : 0);
    lv_obj_set_style_bg_color(p->led, lv_color_hex(led ? c : 0x1A1A20), 0);
}

/* What the machine's display holds, if it is not what is on the glass. A
 * game that draws several times in nearly every step is drawing grey by
 * flickering: its frames of the step are averaged, and with the step before
 * too, which evens out a count that does not fit the step. Any other shows
 * its last frame, crisp, also in the odd step where two fell. */
static void picture(ab_pad_t *p)
{
    ab_screen_t *s = ab_run_screen();
    if (!s) return;
    if (!p->px || !p->old) {
        ab_run_screen_done();
        return;
    }
    if (s->done > 1) p->flicker += p->flicker < 8;
    else p->flicker -= p->flicker > 0;
    bool grey = p->flicker >= 4;
    if (!grey) s->n = 1;
    ab_screen_render(s, p->px);
    uint8_t led = s->led;
    ab_run_screen_done();
    led_show(p, led);
    if (!p->shown) {
        /* the loading label goes before the first blit, drawn away now:
         * LVGL's own redraw of that area would land on top of the picture */
        p->shown = p->stale = true;
        lv_obj_add_flag(p->msg, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_bg_color(p->scr, lv_color_hex(PALETTES[p->palette].paper), 0);
        lv_refr_now(NULL);
    }
    if (grey) {
        for (int i = 0; i < AB_W * AB_H; i++) p->px[i] = (uint8_t)((p->px[i] + p->old[i] + 1) >> 1);
    }
    if (!p->stale && !memcmp(p->px, p->old, AB_W * AB_H)) return;
    show(p);
    uint8_t *t = p->old;
    p->old = p->px;
    p->px = t;
}

void ab_pad_look(ab_pad_t *p, int palette, bool big)
{
    if (palette < 0 || palette >= AB_PAL_N) palette = 0;
    p->palette = palette;
    p->big = big;
    for (uint32_t v = 0; v < 256; v++) p->lut[v] = color(PALETTES[palette].paper, PALETTES[palette].ink, v);
    if (p->shown) lv_obj_set_style_bg_color(p->scr, lv_color_hex(PALETTES[palette].paper), 0);
    p->margins = 3;
    p->stale = true;
}

void ab_pad_redraw(ab_pad_t *p)
{
    p->since_ms = (uint32_t)aos_hal_uptime_ms();
    lv_refr_now(NULL);
    if (p->shown && p->stale && p->px && p->old) {
        /* in its new look, without waiting for the game to move */
        memcpy(p->px, p->old, AB_W * AB_H);
        show(p);
    } else if (p->shown && p->pic[p->pic_last]) {
        send(p, p->pic_last);
    }
}

/* ---- the pad ------------------------------------------------------------------ */

static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, int radius, uint32_t c)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(c), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static lv_obj_t *text(lv_obj_t *parent, const char *s, const lv_font_t *font, uint32_t c)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, s);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(c), 0);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_center(l);
    return l;
}

static void build(ab_pad_t *p)
{
    lv_obj_t *r = p->root;
    p->scr = box(r, CASE_X, CASE_Y, CASE_W, CASE_H, 26, 0x000000);
    lv_obj_set_style_border_width(p->scr, 2, 0);
    lv_obj_set_style_border_color(p->scr, lv_color_hex(C_CASE), 0);

    /* the cross: two bars, and over them the four arms, drawn only while lit */
    box(r, DX - CELL / 2, DY - 3 * CELL / 2, CELL, 3 * CELL, 10, C_CROSS);
    box(r, DX - 3 * CELL / 2, DY - CELL / 2, 3 * CELL, CELL, 10, C_CROSS);
    static const int8_t at[ARM_N][2] = { { 0, -1 }, { 0, 1 }, { -1, 0 }, { 1, 0 } };
    static const char *const sym[ARM_N] = { LV_SYMBOL_UP, LV_SYMBOL_DOWN, LV_SYMBOL_LEFT, LV_SYMBOL_RIGHT };
    for (int i = 0; i < ARM_N; i++) {
        p->arm[i] = box(r, DX - CELL / 2 + at[i][0] * CELL, DY - CELL / 2 + at[i][1] * CELL, CELL, CELL, 10,
                        C_CROSS_LIT);
        lv_obj_set_style_bg_opa(p->arm[i], LV_OPA_TRANSP, 0);
        text(p->arm[i], sym[i], aos_font_small, 0x70707C);
    }
    p->btn_a = box(r, A_X - BTN_R, A_Y - BTN_R, 2 * BTN_R, 2 * BTN_R, LV_RADIUS_CIRCLE, C_BTN);
    p->btn_b = box(r, B_X - BTN_R, B_Y - BTN_R, 2 * BTN_R, 2 * BTN_R, LV_RADIUS_CIRCLE, C_BTN);
    text(p->btn_a, "A", aos_font_title, 0xFFE4E0);
    text(p->btn_b, "B", aos_font_title, 0xFFE4E0);

    lv_obj_t *m = box(r, 184 - 28, 210, 56, 28, 14, 0x24242C);
    text(m, LV_SYMBOL_LIST, aos_font_small, 0xB8B8C8);
    /* the Arduboy's RGB LED, which some games blink */
    p->led = box(r, 184 - 5, DY - 5, 10, 10, LV_RADIUS_CIRCLE, 0x1A1A20);
}

static void light(ab_pad_t *p, uint32_t bits)
{
    uint32_t ch = bits ^ p->lit;
    if (!ch) return;
    p->lit = bits;
    static const uint8_t ARM[ARM_N] = { AB_BTN_UP, AB_BTN_DOWN, AB_BTN_LEFT, AB_BTN_RIGHT };
    for (int i = 0; i < ARM_N; i++)
        if (ch & ARM[i]) lv_obj_set_style_bg_opa(p->arm[i], bits & ARM[i] ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    if (ch & AB_BTN_A) lv_obj_set_style_bg_color(p->btn_a, lv_color_hex(bits & AB_BTN_A ? C_BTN_LIT : C_BTN), 0);
    if (ch & AB_BTN_B) lv_obj_set_style_bg_color(p->btn_b, lv_color_hex(bits & AB_BTN_B ? C_BTN_LIT : C_BTN), 0);
}

/* ---- the fingers ------------------------------------------------------------------ */

static int claim(int x, int y)
{
    if (y < PAD_TOP || (y < MENU_B && x >= 148 && x < 220)) return OWN_MENU;
    if (x < CROSS_R) return OWN_CROSS;
    if (x >= BTN_L) return OWN_BUTTONS;
    return OWN_NONE;
}

/* How high the button under a finger's column is drawn. */
static float button_y(float x)
{
    float t = (x - SEAM_L) / (SEAM_R - SEAM_L);
    return A_Y + (B_Y - A_Y) * LV_CLAMP(0.0f, t, 1.0f);
}

/* What the fingers hold down: the buttons by column, the cross by angle. */
static uint32_t held(ab_pad_t *p)
{
    uint32_t b = 0;
    int c = -1, k = -1;                 /* the finger on the cross, on the buttons */
    for (int i = 0; i < 2; i++) {
        if (!p->fid[i]) continue;
        if (p->fown[i] == OWN_CROSS) c = i;
        if (p->fown[i] != OWN_BUTTONS) continue;
        k = i;
        b |= (p->fx[i] <= SEAM_R ? AB_BTN_A : 0u) | (p->fx[i] >= SEAM_L ? AB_BTN_B : 0u);
    }
    float y = aos_cross_height(&p->cross, c >= 0, c >= 0 ? p->fy[c] : 0,
                               k >= 0, k >= 0 ? p->fy[k] : 0, k >= 0 ? button_y(p->fx[k]) : 0);
    if (c < 0) return b;
    int h, v;
    aos_cross_dirs(&p->cross, p->fx[c] - DX, y - DY, DEAD_R, THUMB_LOW, THUMB_BAND, &h, &v);
    if (h) b |= h < 0 ? AB_BTN_LEFT : AB_BTN_RIGHT;
    if (v) b |= v < 0 ? AB_BTN_UP : AB_BTN_DOWN;
    return b;
}

static void apply(ab_pad_t *p)
{
    uint32_t want = p->script_bits | held(p), now = (uint32_t)aos_hal_uptime_ms();
    /* a quick tap is held for MIN_PRESS_MS, so the game sees it */
    for (int b = 0; b < 6; b++) {
        uint32_t bit = 1u << b;
        if ((want & bit) && !(p->bits & bit)) p->bit_ms[b] = now;
        if (!(want & bit) && (p->bits & bit) && now - p->bit_ms[b] < MIN_PRESS_MS) want |= bit;
    }
    p->bits = want;
    ab_run_buttons((uint8_t)want);
    light(p, want);
}

static void finger_up(ab_pad_t *p, int i)
{
    bool menu = p->fown[i] == OWN_MENU && (uint32_t)aos_hal_uptime_ms() - p->fdown_ms[i] < MENU_TAP_MS;
    p->fid[i] = 0;
    p->fown[i] = OWN_NONE;
    if (menu && p->on_menu) p->on_menu(p->user);
}

static void fingers(ab_pad_t *p)
{
    aos_touch_point_t pts[2];
    if (p->multi) {
        aos_touch_points(pts);
    } else {
        memset(pts, 0, sizeof pts);
        pts[0].down = p->one_down;
        pts[0].id = p->one_id;
        pts[0].x = p->one_x;
        pts[0].y = p->one_y;
    }
    for (int i = 0; i < 2; i++) {
        uint8_t id = pts[i].down ? pts[i].id : 0;
        if (id != p->fid[i]) {
            if (p->fid[i]) finger_up(p, i);
            if (id) {
                p->fid[i] = id;
                p->fown[i] = claim((int)pts[i].x, (int)pts[i].y);
                p->fdown_ms[i] = (uint32_t)aos_hal_uptime_ms();
                /* the finger that touched "Seguir", or the game in the list,
                 * may still be there: it does not ask for the menu */
                if (p->fown[i] == OWN_MENU && p->fdown_ms[i] - p->since_ms < SETTLE_MS) p->fown[i] = OWN_NONE;
            }
        }
        if (id) {
            p->fx[i] = pts[i].x;
            p->fy[i] = pts[i].y;
        }
    }
}

static void touch_cb(lv_event_t *e)
{
    ab_pad_t *p = (ab_pad_t *)lv_event_get_user_data(e);
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) p->tapped = true;
    if (p->multi) return;                       /* the fingers are polled */
    lv_indev_t *indev = lv_indev_active();
    if (!indev) return;
    lv_point_t pt;
    lv_indev_get_point(indev, &pt);
    if (code == LV_EVENT_PRESSED) {
        p->one_down = true;
        p->one_id = (uint8_t)(p->one_id % 250 + 1);
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        p->one_down = false;
    }
    p->one_x = (float)pt.x;
    p->one_y = (float)pt.y;
}

/* ---- the script (simulator) --------------------------------------------------------- */

/* "ms:buttons,ms:buttons,...": from ms after the first picture on, these are
 * held (a b u d l r, '-' nothing). */
static void script_step(ab_pad_t *p)
{
    if (!p->script_at || !*p->script_at) return;
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (!p->script_t0) p->script_t0 = now;
    for (;;) {
        const char *s = p->script_at;
        unsigned long t = strtoul(s, (char **)&s, 10);
        if (*s != ':' || now - p->script_t0 < t) return;
        uint32_t b = 0;
        for (s++; *s && *s != ','; s++) {
            static const char KEYS[] = "udlrab";        /* the bits' order */
            const char *k = strchr(KEYS, *s);
            if (k) b |= 1u << (k - KEYS);
        }
        p->script_bits = b;
        p->script_at = *s == ',' ? s + 1 : s;
        if (!*p->script_at) return;
    }
}

void ab_pad_script(ab_pad_t *p, const char *script)
{
    free(p->script);
    size_t n = strlen(script) + 1;
    p->script = ab_psram(n);
    if (p->script) memcpy(p->script, script, n);
    p->script_at = p->script;
    p->script_t0 = 0;
}

/* ---- life ------------------------------------------------------------------------------ */

void ab_pad_tick(ab_pad_t *p)
{
    fingers(p);
    script_step(p);
    apply(p);
    picture(p);
}

void ab_pad_release_all(ab_pad_t *p)
{
    for (int i = 0; i < 2; i++) {
        p->fid[i] = 0;
        p->fown[i] = OWN_NONE;
    }
    p->one_down = false;
    memset(&p->cross, 0, sizeof p->cross);
    p->bits = 0;
    memset(p->bit_ms, 0, sizeof p->bit_ms);
    ab_run_buttons(0);
    light(p, 0);
}

void ab_pad_message(ab_pad_t *p, const char *t)
{
    lv_label_set_text(p->msg, t);
    lv_obj_remove_flag(p->msg, LV_OBJ_FLAG_HIDDEN);
}

bool ab_pad_tapped(ab_pad_t *p)
{
    bool t = p->tapped;
    p->tapped = false;
    return t;
}

uint32_t ab_pad_drawn(const ab_pad_t *p)
{
    return p->drawn;
}

ab_pad_t *ab_pad_create(lv_obj_t *parent, void (*on_menu)(void *), void *user)
{
    ab_pad_t *p = (ab_pad_t *)lv_malloc_zeroed(sizeof(ab_pad_t));
    if (!p) return NULL;
    p->on_menu = on_menu;
    p->user = user;
    p->multi = aos_gesture_multitouch();
    p->fown[0] = p->fown[1] = OWN_NONE;
    p->since_ms = (uint32_t)aos_hal_uptime_ms();
    p->px = ab_psram(AB_W * AB_H);
    p->old = ab_psram(AB_W * AB_H);
    if (p->old) memset(p->old, 0, AB_W * AB_H);
    for (int i = 0; i < 2; i++) {
        p->pic[i] = ab_psram(PIC_W * PIC_H * 2);
        if (p->pic[i]) memset(p->pic[i], 0, PIC_W * PIC_H * 2);
    }

    p->root = lv_obj_create(parent);
    lv_obj_remove_style_all(p->root);
    lv_obj_set_size(p->root, AOS_SCREEN_W, AOS_SCREEN_H);
    lv_obj_set_style_bg_color(p->root, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_opa(p->root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(p->root, LV_OBJ_FLAG_SCROLLABLE);
    build(p);
#ifdef AOS_SIM
    p->canvas = lv_canvas_create(p->root);
    lv_canvas_set_buffer(p->canvas, p->pic[0], PIC_W, PIC_H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(p->canvas, PIC_X, PIC_Y);
    lv_obj_remove_flag(p->canvas, LV_OBJ_FLAG_CLICKABLE);
#endif

    p->msg = lv_label_create(p->root);
    lv_obj_set_width(p->msg, PIC_W - 20);
    lv_label_set_long_mode(p->msg, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(p->msg, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(p->msg, lv_color_hex(0xD8D8E0), 0);
    lv_obj_set_style_text_font(p->msg, aos_font_body, 0);
    lv_obj_remove_flag(p->msg, LV_OBJ_FLAG_CLICKABLE);
    lv_label_set_text(p->msg, _("Cargando..."));
    lv_obj_align(p->msg, LV_ALIGN_CENTER, 0, CASE_Y + CASE_H / 2 - AOS_SCREEN_H / 2);

    p->touch = lv_obj_create(p->root);
    lv_obj_remove_style_all(p->touch);
    lv_obj_set_size(p->touch, AOS_SCREEN_W, AOS_SCREEN_H);
    lv_obj_add_flag(p->touch, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(p->touch, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(p->touch, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(p->touch, touch_cb, LV_EVENT_PRESSED, p);
    lv_obj_add_event_cb(p->touch, touch_cb, LV_EVENT_PRESSING, p);
    lv_obj_add_event_cb(p->touch, touch_cb, LV_EVENT_RELEASED, p);
    lv_obj_add_event_cb(p->touch, touch_cb, LV_EVENT_PRESS_LOST, p);
    return p;
}

void ab_pad_destroy(ab_pad_t *p, bool delete_objs)
{
    if (!p) return;
    if (delete_objs && p->root) lv_obj_delete(p->root);
    free(p->script);
    free(p->pic[0]);
    free(p->pic[1]);
    free(p->px);
    free(p->old);
    lv_free(p);
}
