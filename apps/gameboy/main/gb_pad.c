/*
 * AmoledOS - Game Boy: the game's screen. The picture at the top, blitted
 * straight to the panel from LVGL's task, and the pad below it.
 *
 *     y   2..289   the game, 160x144 doubled to 320x288 (x 24..343).
 *                  A tap on it opens the menu.
 *     y 294..408   the pad, all of it inside the glass's landing rows:
 *
 *        +-----+          SELECT              (A)
 *        | + + |                          (B)
 *        +-----+          START
 *       x 0..149        x 150..221        x 222..367
 *
 * Two thumbs, the watch in the hand (in its pocket-watch case too). Each
 * finger owns what it landed on until it lifts, as in Doom:
 *
 *  - the cross: the direction is the thumb's angle from the cross's centre,
 *    eight ways, and the thumb keeps the cross wherever it slides. With a
 *    button held too, its height is worked out from both (aos_cross.h);
 *  - B and A are told apart by COLUMN only, not by the drawn circles: the
 *    chip can swap two fingers' X on the ↗↙ diagonal and hand the second
 *    finger the first one's height (docs/GESTURES.md), so the height is not
 *    trusted. A thumb on the seam between them presses both, and a thumb
 *    that rolls from B to A changes button without lifting;
 *  - SELECT and START share the middle column, split by height: they are
 *    pressed alone, with nothing else on the glass to confuse the chip.
 *
 * The cross and the buttons sit level with each other on purpose (the chip
 * pairs two fingers cleanly side by side).
 *
 * That is the pad's own layout. The menu offers two more, with a bigger pad
 * (aos_padview.h): a smaller picture above it, or the pad over the picture.
 *
 * Without a second finger (aos_gesture_multitouch() false) one finger works
 * through LVGL's events, owning things the same way.
 */
#include "gb_app.h"
#include "core/gbx.h"

#include "aos_app.h"
#include "aos_hal.h"
#include "aos_ui.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_gesture.h"
#include "aos_cross.h"
#include "aos_padview.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef AOS_SIM
#include "esp_heap_caps.h"
#endif

#ifdef AOS_SIM
#define PANEL_SWAP      false
#else
#define PANEL_SWAP      true        /* the panel is big-endian */
#endif

#define PAD_TOP         294

/* the cross: three cells of CELL, its centre at (DX, DY) */
#define DX              76
#define DY              350
#define CELL            38
#define DEAD_R          9           /* a thumb this close to the centre: nothing */
#define THUMB_LOW       0           /* with a button held: aos_cross_dirs() */
#define THUMB_BAND      18
#define CROSS_COL_R     150         /* the cross's column ends here */

/* the middle column */
#define MID_X           186
#define SEL_Y           322
#define START_Y         372
#define MID_SPLIT_Y     350
#define BTN_COL_L       222         /* the buttons' column starts here */

/* B low and left, A high and right, as on the Game Boy */
#define B_X             258
#define B_Y             366
#define A_X             328
#define A_Y             338
#define AB_R            32
#define SEAM_L          288         /* between the two circles: both */
#define SEAM_R          298

#define MIN_PRESS_MS    50          /* three frames: a quick tap is seen */
#define MENU_TAP_MS     600         /* a tap on the picture, not a rest */
#define COMBO_MS        900         /* SELECT+START held: the menu */

#define C_BG            0x000000
#define C_CROSS         0x2C2C34
#define C_CROSS_LIT     0x6A6A7A
#define C_BTN           0x8C1C4E    /* the Game Boy's magenta */
#define C_BTN_LIT       0xE0508A
#define C_PILL          0x3A3A44
#define C_PILL_LIT      0x8A8A9A
#define C_TEXT          0xB8B8C8

enum {
    OWN_NONE = -1,
    OWN_CROSS = 1,
    OWN_BUTTONS,                    /* B, A or both, by the finger's column */
    OWN_SELECT,
    OWN_START,
    OWN_PICTURE,
    OWN_MENU,                       /* the strip's: the menu when it lifts */
};

/* the cross's five cells: centre, up, down, left, right */
enum { CC_MID, CC_UP, CC_DOWN, CC_LEFT, CC_RIGHT, CC_N };

struct gp {
    lv_obj_t   *root;
    lv_obj_t   *canvas;             /* the simulator's way to see a frame */
    uint16_t   *cv;
    /* the doubled picture, two buffers in turn: a blit only queues the
     * transfer, so the buffer just sent stays untouched until the next one */
    uint16_t   *big[2];
    int         big_next;
    const uint16_t *big_last;
    lv_obj_t   *touch;
    lv_obj_t   *msg;
    int         view;               /* AOS_PADVIEW_* */
    lv_obj_t   *pad;                /* the drawn pad, built again with the view */
    lv_obj_t   *cell[CC_N];
    lv_obj_t   *btn_a, *btn_b, *sel, *start;

    void      (*on_menu)(void *);
    void       *user;

    bool        multi;
    bool        shown;              /* a frame reached the screen */
    uint8_t     fid[2];             /* the finger's id, 0 = none */
    int         fown[2];
    float       fx[2], fy[2];       /* where it is now */
    aos_cross_t cross;
    uint32_t    fdown_ms[2];

    int         bits;               /* what the console was last told */
    uint32_t    bit_ms[8];          /* when each went down */
    uint32_t    combo_ms;           /* SELECT+START held since */

    /* the one-finger fallback, fed by LVGL's events */
    bool        one_down;
    uint8_t     one_id;
    float       one_x, one_y;

    /* GAMEBOY_PAD, the simulator's scripted buttons */
    char       *script;
    const char *script_at;
    uint32_t    script_t0;
    int         script_bits;

    uint32_t    lit_bits;           /* what the drawing shows */
    bool        tapped;
    uint32_t    blits;
};

/* ---- drawing ---------------------------------------------------------- */

static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, int radius, uint32_t color)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static lv_obj_t *text(lv_obj_t *parent, const char *s, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, s);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

/* The picture's corner and size on the glass. */
static lv_area_t picture(const gp_t *p)
{
    int x = GA_PIC_X, y = GA_PIC_Y, w = GA_PIC_W, h = GA_PIC_H;
    if (p->view == AOS_PADVIEW_SMALL) {
        x = (AOS_SCREEN_W - GA_SMALL_W) / 2;
        y = 6;
        w = GA_SMALL_W;
        h = GA_SMALL_H;
    } else if (p->view == AOS_PADVIEW_OVER) {
        y = 30;
    }
    lv_area_t r = { x, y, x + w - 1, y + h - 1 };
    return r;
}

static void build_pad(gp_t *p)
{
    const bool big = p->view != AOS_PADVIEW_NORMAL;
    const int cx = big ? AOS_PADVIEW_CROSS_X : DX;
    const int arm = big ? AOS_PADVIEW_ARM : 3 * CELL / 2, half = big ? AOS_PADVIEW_ARM_W / 2 : CELL / 2;
    const int rad = big ? AOS_PADVIEW_BTN_R : AB_R;
    int cy = big ? aos_padview_center_y(p->view) : DY;
    int by = big ? cy : B_Y, ay = big ? cy : A_Y;

    if (p->pad) lv_obj_delete(p->pad);
    p->pad = box(p->root, 0, 0, AOS_SCREEN_W, AOS_SCREEN_H, 0, 0);
    lv_obj_set_style_bg_opa(p->pad, LV_OPA_TRANSP, 0);
    lv_obj_move_to_index(p->pad, p->canvas ? 1 : 0);    /* under the message and the touch */
    p->lit_bits = 0;

    lv_obj_t *r = p->pad;
    if (p->view == AOS_PADVIEW_OVER) {
        /* only what is below the picture: gp_tick() draws the rest into it */
        int top = picture(p).y2 + 1;
        r = box(p->pad, 0, top, AOS_SCREEN_W, AOS_SCREEN_H - top, 0, 0);
        lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, 0);
        cy -= top;
        by -= top;
        ay -= top;
    }

    /* the cross: two rounded bars, and over them the four arms, drawn
     * only while lit */
    const int len = arm - half;
    box(r, cx - half, cy - arm, 2 * half, 2 * arm, 8, C_CROSS);
    box(r, cx - arm, cy - half, 2 * arm, 2 * half, 8, C_CROSS);
    const lv_area_t at[CC_N] = {            /* x, y, width, height */
        { cx - half, cy - half, 2 * half, 2 * half },
        { cx - half, cy - arm, 2 * half, len }, { cx - half, cy + half, 2 * half, len },
        { cx - arm, cy - half, len, 2 * half }, { cx + half, cy - half, len, 2 * half },
    };
    static const char *const sym[CC_N] = { "", LV_SYMBOL_UP, LV_SYMBOL_DOWN, LV_SYMBOL_LEFT, LV_SYMBOL_RIGHT };
    for (int i = 0; i < CC_N; i++) {
        p->cell[i] = box(r, at[i].x1, at[i].y1, at[i].x2, at[i].y2, 8, C_CROSS_LIT);
        lv_obj_set_style_bg_opa(p->cell[i], LV_OPA_TRANSP, 0);
        if (sym[i][0]) {
            lv_obj_t *l = text(p->cell[i], sym[i], aos_font_small, 0x70707C);
            lv_obj_center(l);
        }
    }
    lv_obj_t *l;
    if (big) {
        /* the strip: SELECT, START, and a MENU of its own */
        const int y = aos_padview_strip_y(p->view), h = AOS_PADVIEW_PILL_H;
        const char *const name[3] = { "SELECT", "START", _("MENÚ") };
        lv_obj_t *o[3];
        for (int i = 0; i < 3; i++) {
            o[i] = box(p->pad, AOS_PADVIEW_PILL_X(i), y, AOS_PADVIEW_PILL_W, h, h / 2, i < 2 ? C_PILL : 0x1C1C22);
            l = text(o[i], name[i], aos_font_small, C_TEXT);
            lv_obj_center(l);
        }
        lv_obj_set_style_border_color(o[2], lv_color_hex(C_PILL), 0);
        lv_obj_set_style_border_width(o[2], 2, 0);
        p->sel = o[0];
        p->start = o[1];
    } else {
        /* SELECT and START: the Game Boy's slanted pills, flat here */
        p->sel = box(r, MID_X - 26, SEL_Y - 8, 52, 16, 8, C_PILL);
        p->start = box(r, MID_X - 26, START_Y - 8, 52, 16, 8, C_PILL);
        l = text(r, "SELECT", aos_font_small, C_TEXT);
        lv_obj_set_pos(l, 0, 0);
        lv_obj_align_to(l, p->sel, LV_ALIGN_OUT_BOTTOM_MID, 0, 2);
        l = text(r, "START", aos_font_small, C_TEXT);
        lv_obj_align_to(l, p->start, LV_ALIGN_OUT_BOTTOM_MID, 0, 2);
    }

    const int bx = big ? AOS_PADVIEW_B_X : B_X, ax = big ? AOS_PADVIEW_A_X : A_X;
    p->btn_b = box(r, bx - rad, by - rad, 2 * rad, 2 * rad, LV_RADIUS_CIRCLE, C_BTN);
    p->btn_a = box(r, ax - rad, ay - rad, 2 * rad, 2 * rad, LV_RADIUS_CIRCLE, C_BTN);
    l = text(p->btn_b, "B", aos_font_title, 0xF4D8E4);
    lv_obj_center(l);
    l = text(p->btn_a, "A", aos_font_title, 0xF4D8E4);
    lv_obj_center(l);
}

static void lit(lv_obj_t *o, bool on, uint32_t off_c, uint32_t on_c)
{
    lv_obj_set_style_bg_color(o, lv_color_hex(on ? on_c : off_c), 0);
}

/* an arm of the cross: the bars show through while it is off */
static void lit_arm(lv_obj_t *o, bool on)
{
    lv_obj_set_style_bg_opa(o, on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
}

/* Only what changed is restyled: the pad redraws a few small boxes at most. */
static void show_bits(gp_t *p, int bits)
{
    uint32_t ch = (uint32_t)bits ^ p->lit_bits;
    if (!ch) return;
    p->lit_bits = (uint32_t)bits;
    if (ch & GBX_UP)     lit_arm(p->cell[CC_UP], bits & GBX_UP);
    if (ch & GBX_DOWN)   lit_arm(p->cell[CC_DOWN], bits & GBX_DOWN);
    if (ch & GBX_LEFT)   lit_arm(p->cell[CC_LEFT], bits & GBX_LEFT);
    if (ch & GBX_RIGHT)  lit_arm(p->cell[CC_RIGHT], bits & GBX_RIGHT);
    if (ch & GBX_A)      lit(p->btn_a, bits & GBX_A, C_BTN, C_BTN_LIT);
    if (ch & GBX_B)      lit(p->btn_b, bits & GBX_B, C_BTN, C_BTN_LIT);
    if (ch & GBX_SELECT) lit(p->sel, bits & GBX_SELECT, C_PILL, C_PILL_LIT);
    if (ch & GBX_START)  lit(p->start, bits & GBX_START, C_PILL, C_PILL_LIT);
}

/* ---- the fingers ------------------------------------------------------- */

static int claim(const gp_t *p, int x, int y)
{
    if (p->view != AOS_PADVIEW_NORMAL) {
        static const int pills[3] = { OWN_SELECT, OWN_START, OWN_MENU };
        int pill = 0;
        switch (aos_padview_at(p->view, x, y, &pill)) {
        case AOS_PADVIEW_AT_CROSS:   return OWN_CROSS;
        case AOS_PADVIEW_AT_BUTTONS: return OWN_BUTTONS;
        case AOS_PADVIEW_AT_PILL:    return pills[pill];
        default:                     return OWN_PICTURE;
        }
    }
    if (y < PAD_TOP - 14) return OWN_PICTURE;
    if (x < CROSS_COL_R) return OWN_CROSS;
    if (x < BTN_COL_L) return y < MID_SPLIT_Y ? OWN_SELECT : OWN_START;
    return OWN_BUTTONS;
}

/* How high the button under a finger's column is drawn. */
static float button_y(const gp_t *p, float x)
{
    if (p->view != AOS_PADVIEW_NORMAL) return (float)aos_padview_center_y(p->view);
    float t = (x - SEAM_L) / (SEAM_R - SEAM_L);
    return B_Y + (A_Y - B_Y) * LV_CLAMP(0.0f, t, 1.0f);
}

/* Eight ways by angle. The other finger, if any, is needed for the height:
 * called on every pass, with the cross held or not. */
static int cross_bits(gp_t *p)
{
    int c = -1, k = -1;                 /* the finger on the cross, on a button */
    for (int i = 0; i < 2; i++) {
        if (!p->fid[i]) continue;
        if (p->fown[i] == OWN_CROSS) c = i;
        else if (p->fown[i] != OWN_PICTURE && p->fown[i] != OWN_MENU) k = i;
    }
    float y = aos_cross_height(&p->cross, c >= 0, c >= 0 ? p->fy[c] : 0,
                               k >= 0, k >= 0 ? p->fy[k] : 0, k >= 0 ? button_y(p, p->fx[k]) : 0);
    if (c < 0) return 0;
    int h, v, b = 0;
    const bool big = p->view != AOS_PADVIEW_NORMAL;
    aos_cross_dirs(&p->cross, p->fx[c] - (big ? AOS_PADVIEW_CROSS_X : DX),
                   y - (float)(big ? aos_padview_center_y(p->view) : DY), DEAD_R, THUMB_LOW, THUMB_BAND, &h, &v);
    if (h) b |= h < 0 ? GBX_LEFT : GBX_RIGHT;
    if (v) b |= v < 0 ? GBX_UP : GBX_DOWN;
    return b;
}

static int button_bits(const gp_t *p, float x)
{
    if (p->fown[0] == OWN_CROSS || p->fown[1] == OWN_CROSS) x += AOS_CROSS_PULL;
    const bool big = p->view != AOS_PADVIEW_NORMAL;
    if (x < (big ? AOS_PADVIEW_BOTH_X0 : SEAM_L)) return GBX_B;
    if (x > (big ? AOS_PADVIEW_BOTH_X1 : SEAM_R)) return GBX_A;
    return GBX_A | GBX_B;
}

static int owned_bits(const gp_t *p, int own, float x)
{
    switch (own) {
    case OWN_BUTTONS: return button_bits(p, x);
    case OWN_SELECT:  return GBX_SELECT;
    case OWN_START:   return GBX_START;
    default:          return 0;
    }
}

static void apply(gp_t *p)
{
    int want = p->script_bits | cross_bits(p);
    for (int i = 0; i < 2; i++) {
        if (p->fid[i]) want |= owned_bits(p, p->fown[i], p->fx[i]);
    }
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    /* a quick tap is held for MIN_PRESS_MS, so the game sees it */
    for (int b = 0; b < 8; b++) {
        int bit = 1 << b;
        if ((want & bit) && !(p->bits & bit)) p->bit_ms[b] = now;
        if (!(want & bit) && (p->bits & bit) && now - p->bit_ms[b] < MIN_PRESS_MS) want |= bit;
    }
    p->bits = want;
    gr_pad(want);
    show_bits(p, want);

    /* SELECT+START held together: the menu, for a watch with no button */
    if ((want & (GBX_SELECT | GBX_START)) == (GBX_SELECT | GBX_START)) {
        if (!p->combo_ms) p->combo_ms = now ? now : 1;
        else if (now - p->combo_ms > COMBO_MS) {
            p->combo_ms = 0;
            gp_release_all(p);
            if (p->on_menu) p->on_menu(p->user);
        }
    } else {
        p->combo_ms = 0;
    }
}

static void finger_up(gp_t *p, int i)
{
    if ((p->fown[i] == OWN_PICTURE || p->fown[i] == OWN_MENU) && p->fid[i]) {
        uint32_t held = (uint32_t)aos_hal_uptime_ms() - p->fdown_ms[i];
        p->fid[i] = 0;
        p->fown[i] = OWN_NONE;
        if (held < MENU_TAP_MS && p->on_menu) {
            gp_release_all(p);
            p->on_menu(p->user);
        }
        return;
    }
    p->fid[i] = 0;
    p->fown[i] = OWN_NONE;
}

static void fingers(gp_t *p, const aos_touch_point_t pts[2])
{
    for (int i = 0; i < 2; i++) {
        uint8_t id = pts[i].down ? pts[i].id : 0;
        if (id != p->fid[i]) {
            if (p->fid[i]) finger_up(p, i);
            if (id) {
                p->fid[i] = id;
                p->fown[i] = claim(p, (int)pts[i].x, (int)pts[i].y);
                p->fdown_ms[i] = (uint32_t)aos_hal_uptime_ms();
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
    gp_t *p = (gp_t *)lv_event_get_user_data(e);
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) p->tapped = true;
    if (p->multi) return;               /* the fingers are polled */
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

/* ---- the script (simulator) -------------------------------------------- */

/* "ms:buttons,ms:buttons,...": from ms after the first frame on, these are
 * held (a=A b=B s=START e=SELECT u d l r, '-' nothing). */
static void script_step(gp_t *p)
{
    if (!p->script_at || !*p->script_at) return;
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (!p->script_t0) p->script_t0 = now;
    for (;;) {
        const char *s = p->script_at;
        unsigned long t = strtoul(s, (char **)&s, 10);
        if (*s != ':' || now - p->script_t0 < t) return;
        s++;
        int b = 0;
        for (; *s && *s != ','; s++) {
            switch (*s) {
            case 'a': b |= GBX_A; break;
            case 'b': b |= GBX_B; break;
            case 's': b |= GBX_START; break;
            case 'e': b |= GBX_SELECT; break;
            case 'u': b |= GBX_UP; break;
            case 'd': b |= GBX_DOWN; break;
            case 'l': b |= GBX_LEFT; break;
            case 'r': b |= GBX_RIGHT; break;
            default: break;
            }
        }
        p->script_bits = b;
        aos_hal_log("gameboy", "script: %lu ms, buttons 0x%02X", t, (unsigned)b);
        p->script_at = *s == ',' ? s + 1 : s;
        if (!*p->script_at) return;
    }
}

void gp_script(gp_t *p, const char *script)
{
    free(p->script);
    p->script = NULL;
    p->script_at = NULL;
    p->script_t0 = 0;
    if (script && *script) {
        size_t n = strlen(script) + 1;
        p->script = malloc(n);
        if (p->script) {
            memcpy(p->script, script, n);
            p->script_at = p->script;
        }
    }
}

/* ---- the frame --------------------------------------------------------- */

/* 160x144 to 320x288: each pixel twice in a 32-bit store, each row twice.
 * Here, on LVGL's core, and not in the worker: the emulator's core is the
 * one that runs out of time. */
static void doubled(const uint16_t *src, uint16_t *out)
{
    for (int y = 0; y < GBX_H; y++, src += GBX_W, out += 2 * GA_PIC_W) {
        uint32_t *o = (uint32_t *)out;
        for (int x = 0; x < GBX_W; x += 4) {
            uint32_t a = src[x], b = src[x + 1], c = src[x + 2], d = src[x + 3];
            o[x]     = a | (a << 16);
            o[x + 1] = b | (b << 16);
            o[x + 2] = c | (c << 16);
            o[x + 3] = d | (d << 16);
        }
        memcpy(out + GA_PIC_W, out, GA_PIC_W * sizeof(uint16_t));
    }
}

/* Two pixels at once, half of each; both words in the panel's order. */
static inline uint32_t mix_pair(uint32_t a, uint32_t b)
{
    if (PANEL_SWAP) {
        a = (a & 0x00FF00FFu) << 8 | (a >> 8 & 0x00FF00FFu);
        b = (b & 0x00FF00FFu) << 8 | (b >> 8 & 0x00FF00FFu);
    }
    a = (a & b) + (((a ^ b) & 0xF7DEF7DEu) >> 1);
    return PANEL_SWAP ? (a & 0x00FF00FFu) << 8 | (a >> 8 & 0x00FF00FFu) : a;
}

/* 160x144 to 240x216: two pixels to three, the middle one half of each.
 * Every store is a whole word: four pixels in, three words out. */
static void half_again(const uint16_t *src, uint16_t *out)
{
    enum { WORDS = GA_SMALL_W / 2 };
    static uint32_t line[2][WORDS];     /* the two rows, kept out of the PSRAM */
    for (int y = 0; y < GBX_H; y += 2) {
        for (int k = 0; k < 2; k++, src += GBX_W) {
            uint32_t *o = line[k];
            for (int x = 0; x < GBX_W; x += 4, o += 3) {
                uint32_t a = src[x], b = src[x + 1], c = src[x + 2], d = src[x + 3];
                uint32_t m = a == b && c == d ? a | c << 16 : mix_pair(a | c << 16, b | d << 16);
                o[0] = a | m << 16;
                o[1] = b | c << 16;
                o[2] = m >> 16 | d << 16;
            }
        }
        uint32_t *mid = (uint32_t *)out + WORDS;
        memcpy(out, line[0], sizeof line[0]);
        for (int x = 0; x < WORDS; x++) {
            uint32_t a = line[0][x], b = line[1][x];
            mid[x] = a == b ? a : mix_pair(a, b);
        }
        memcpy(mid + WORDS, line[1], sizeof line[1]);
        out += 3 * GA_SMALL_W;
    }
}

/* The console's picture as this view shows it. */
static void render(gp_t *p, const uint16_t *src, uint16_t *out)
{
    if (p->view == AOS_PADVIEW_SMALL) {
        half_again(src, out);
        return;
    }
    doubled(src, out);
    if (p->view == AOS_PADVIEW_OVER) {
        int b = p->bits;
        unsigned on = (b & GBX_UP ? 1u : 0) | (b & GBX_DOWN ? 2u : 0) | (b & GBX_LEFT ? 4u : 0) |
                      (b & GBX_RIGHT ? 8u : 0) | (b & GBX_B ? 16u : 0) | (b & GBX_A ? 32u : 0);
        aos_padview_over(out, GA_PIC_X, picture(p).y1, GA_PIC_W, GA_PIC_H, PANEL_SWAP, on,
                         lv_color_to_u16(lv_color_hex(0x8A8A94)), lv_color_to_u16(lv_color_hex(0xFFFFFF)),
                         lv_color_to_u16(lv_color_hex(C_BTN_LIT)), lv_color_to_u16(lv_color_hex(0xFFC8DC)));
    }
}

static void blit(gp_t *p, const uint16_t *big)
{
    lv_area_t r = picture(p);
    if (big && aos_hal_display_blit(r.x1, r.y1, lv_area_get_width(&r), lv_area_get_height(&r), big)) {
        p->big_last = big;
    }
}

void gp_tick(gp_t *p)
{
    if (p->multi) {
        aos_touch_point_t pts[2];
        aos_touch_points(pts);
        fingers(p, pts);
    } else {
        aos_touch_point_t pts[2];
        memset(pts, 0, sizeof pts);
        pts[0].down = p->one_down;
        pts[0].id = p->one_id;
        pts[0].x = p->one_x;
        pts[0].y = p->one_y;
        fingers(p, pts);
    }
    script_step(p);
    apply(p);

    const uint16_t *f = gr_frame_take();
    if (!f) return;
    if (!p->shown) {
        /* the loading label goes before the first blit, drawn away now:
         * LVGL's own redraw of that area would land on top of the frame */
        p->shown = true;
        lv_obj_add_flag(p->msg, LV_OBJ_FLAG_HIDDEN);
        lv_refr_now(NULL);
    }
    if (p->cv) {
        /* the simulator: straight into the canvas */
        render(p, f, p->cv);
        gr_frame_done();
        lv_obj_invalidate(p->canvas);
    } else if (p->big[0]) {
        uint16_t *b = p->big[p->big_next];
        render(p, f, b);
        gr_frame_done();
        blit(p, b);
        p->big_next ^= 1;
    } else {
        gr_frame_done();
    }
    p->blits++;
}

void gp_set_view(gp_t *p, int view)
{
    p->view = view;
    p->big_last = NULL;             /* the last picture has the other size */
    if (p->canvas) {
        lv_area_t r = picture(p);
        memset(p->cv, 0, (size_t)GA_PIC_W * GA_PIC_H * 2);
        lv_canvas_set_buffer(p->canvas, p->cv, lv_area_get_width(&r), lv_area_get_height(&r),
                             LV_COLOR_FORMAT_RGB565);
        lv_obj_set_pos(p->canvas, r.x1, r.y1);
    }
    build_pad(p);
}

void gp_redraw(gp_t *p)
{
    lv_refr_now(NULL);
    blit(p, p->big_last);
}

void gp_release_all(gp_t *p)
{
    for (int i = 0; i < 2; i++) {
        p->fid[i] = 0;
        p->fown[i] = OWN_NONE;
    }
    memset(&p->cross, 0, sizeof p->cross);
    p->one_down = false;
    p->script_bits = 0;
    memset(p->bit_ms, 0, sizeof p->bit_ms);
    p->bits = 0;
    gr_pad(0);
    show_bits(p, 0);
}

void gp_message(gp_t *p, const char *t)
{
    if (!t) {
        lv_obj_add_flag(p->msg, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_label_set_text(p->msg, t);
    lv_obj_remove_flag(p->msg, LV_OBJ_FLAG_HIDDEN);
}

/* ---- life -------------------------------------------------------------- */

gp_t *gp_create(lv_obj_t *parent, int view, void (*on_menu)(void *), void *user)
{
    gp_t *p = (gp_t *)lv_malloc_zeroed(sizeof(gp_t));
    if (!p) return NULL;
    p->on_menu = on_menu;
    p->user = user;
    p->multi = aos_gesture_multitouch();
    p->fown[0] = p->fown[1] = OWN_NONE;

    p->root = lv_obj_create(parent);
    lv_obj_remove_style_all(p->root);
    lv_obj_set_size(p->root, AOS_SCREEN_W, AOS_SCREEN_H);
    lv_obj_set_style_bg_color(p->root, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_opa(p->root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(p->root, LV_OBJ_FLAG_SCROLLABLE);

#ifndef AOS_SIM
    /* the watch: blitted straight to the panel */
    for (int i = 0; i < 2; i++) {
        p->big[i] = (uint16_t *)heap_caps_malloc((size_t)GA_PIC_W * GA_PIC_H * 2,
                                                 MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (p->big[i]) memset(p->big[i], 0, (size_t)GA_PIC_W * GA_PIC_H * 2);
    }
#else
    /* the simulator has no panel to blit to: the picture goes through a
     * canvas */
    p->cv = (uint16_t *)malloc((size_t)GA_PIC_W * GA_PIC_H * 2);
    if (p->cv) {
        memset(p->cv, 0, (size_t)GA_PIC_W * GA_PIC_H * 2);
        p->canvas = lv_canvas_create(p->root);
        lv_obj_remove_flag(p->canvas, LV_OBJ_FLAG_CLICKABLE);
    }
#endif

    gp_set_view(p, view);

    p->msg = lv_label_create(p->root);
    lv_obj_set_width(p->msg, GA_PIC_W - 40);
    lv_obj_set_pos(p->msg, GA_PIC_X + 20, 100);
    lv_label_set_long_mode(p->msg, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(p->msg, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(p->msg, lv_color_hex(0xD8D8E0), 0);
    lv_obj_set_style_text_font(p->msg, aos_font_body, 0);
    lv_obj_remove_flag(p->msg, LV_OBJ_FLAG_CLICKABLE);
    lv_label_set_text(p->msg, _("Cargando..."));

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

bool gp_tapped(gp_t *p)
{
    bool t = p->tapped;
    p->tapped = false;
    return t;
}

void gp_show(gp_t *p, bool on)
{
    if (on) lv_obj_remove_flag(p->root, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(p->root, LV_OBJ_FLAG_HIDDEN);
}

void gp_destroy(gp_t *p, bool delete_objs)
{
    if (!p) return;
    if (delete_objs && p->root) lv_obj_delete(p->root);
    free(p->script);
    free(p->cv);
    free(p->big[0]);
    free(p->big[1]);
    lv_free(p);
}
