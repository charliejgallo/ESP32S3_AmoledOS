/*
 * AmoledOS - QR: codes for somebody else's phone to scan.
 *
 * A stack of full-screen cards, one under the other, paged with a vertical
 * swipe (a swipe right is still "back"):
 *
 *   1. My Wi-Fi. The app never draws that one: the firmware does
 *      (aos_wifi_share.h), so the network's password never reaches a .so.
 *      The card shows the network's name and a button that opens it.
 *   2. My contact, as a vCard, if the portal page has one saved.
 *   3. Up to five links, each with its title.
 *
 * What the page saves goes to the app's own preferences file on the card
 * (<card>/data/qr.prefs): the page writes it with POST /api/respaldo and
 * "@qr" lines, which go through the HAL's in-memory copy of the file, and
 * bumps qr_gen. The app re-reads qr_gen every two seconds and rebuilds its
 * cards when it moves, so a link saved on the computer shows on the watch
 * while it is open.
 *
 * A QR is read by a camera off a glowing screen: the app raises the
 * brightness to the top and keeps the screen on while it is open, and puts
 * the brightness back on the way out, as the flashlight does. Black modules
 * on white with a quiet zone, never inverted: half the phones do not read an
 * inverted code.
 */
#include "aos_app.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_theme.h"
#include "aos_ui.h"
#include "aos_wifi_share.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* From LVGL's QR library (exported by the firmware): which QR version a
 * text needs, to size the code to whole pixels per module. 1 = ECC medium,
 * the level lv_qrcode_update() encodes with. */
extern int qrcodegen_getMinFitVersion(int ecl, size_t len);
#define QR_ECC_MEDIUM 1

#define SCR_W      368
#define SCR_H      448
#define MAX_LINKS  5
#define MAX_CARDS  (2 + MAX_LINKS)
#define PLATE_MAX  328          /* the white square, quiet zone included */
#define STR_LEN    512          /* a preference string, with its 0 */
#define TEXT_LEN   1800         /* a vCard of three full fields, escaped */
#define GEN_TICKS  10           /* qr_gen is re-read every 2 s */

/* A QR code: three finder squares and a scatter of modules. */
static const uint8_t QR_ICON[] = {
    AIC_HEADER,
    /* finders: white square, black ring, white eye */
    AIC_RECT(AIC_CENTER, -15, -15, 24, 24, 3, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, -15, -15, 16, 16, 2, AIC_C_BG,   255),
    AIC_RECT(AIC_CENTER, -15, -15,  9,  9, 1, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER,  15, -15, 24, 24, 3, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER,  15, -15, 16, 16, 2, AIC_C_BG,   255),
    AIC_RECT(AIC_CENTER,  15, -15,  9,  9, 1, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, -15,  15, 24, 24, 3, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, -15,  15, 16, 16, 2, AIC_C_BG,   255),
    AIC_RECT(AIC_CENTER, -15,  15,  9,  9, 1, AIC_C_TEXT, 255),
    /* data modules in the fourth corner */
    AIC_RECT(AIC_CENTER,   7,   7,  8,  8, 1, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER,  23,   7,  8,  8, 1, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER,  15,  15,  8,  8, 1, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER,   7,  23,  8,  8, 1, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER,  23,  23,  8,  8, 1, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER,   0,   0,  6,  6, 1, AIC_C_TEXT, 255),
    AIC_END
};

typedef struct {
    aos_app_t *self;
    lv_obj_t  *root;
    lv_obj_t  *pager;               /* the column of cards, scrolled one at a time */
    lv_obj_t  *dots_box;
    lv_obj_t  *dots[MAX_CARDS];
    lv_obj_t  *wifi_msg;            /* "no network saved", when it says so */
    int        ncards;
    int        current;
    int32_t    gen;
    int        ticks;
    int        poke;                /* QR_POKE: ticks until a fake save (development) */
    int        saved_bright;
    bool       bright_up;
    char      *a, *b, *c, *text;    /* scratch: three preference strings and a QR's text */
} qr_ctx_t;

/* ---- preferences ---------------------------------------------------------- */

static bool pref_str(const char *key, char *out)
{
    out[0] = '\0';
    return aos_hal_pref_get_str(key, out, STR_LEN) && out[0];
}

static int32_t pref_gen(void)
{
    int32_t g = 0;
    aos_hal_pref_get_i32("qr_gen", &g);
    return g;
}

/* ---- brightness ----------------------------------------------------------- */

static void bright_raise(qr_ctx_t *ctx)
{
    if (ctx->bright_up) {
        return;
    }
    ctx->saved_bright = aos_hal_brightness_get();
    if (ctx->saved_bright < 100) {
        aos_hal_brightness_set(100);
        ctx->bright_up = true;
    }
}

static void bright_restore(qr_ctx_t *ctx)
{
    if (ctx->bright_up) {
        aos_hal_brightness_set(ctx->saved_bright);
        ctx->bright_up = false;
    }
}

/* ---- the vCard ------------------------------------------------------------ */

/* Appends s with vCard 3.0's escaping: \ , ; and a newline. */
static size_t vc_put(char *out, size_t pos, size_t cap, const char *s, size_t n)
{
    for (size_t i = 0; i < n && s[i] && pos + 3 < cap; i++) {
        char c = s[i];
        if (c == '\\' || c == ',' || c == ';') {
            out[pos++] = '\\';
            out[pos++] = c;
        } else if (c == '\n' || c == '\r') {
            out[pos++] = ' ';
        } else {
            out[pos++] = c;
        }
    }
    out[pos] = '\0';
    return pos;
}

static size_t vc_raw(char *out, size_t pos, size_t cap, const char *s)
{
    while (*s && pos + 1 < cap) {
        out[pos++] = *s++;
    }
    out[pos] = '\0';
    return pos;
}

/* BEGIN:VCARD ... END:VCARD, with N split at the last space ("Ana María
 * Pérez" -> family "Pérez", given "Ana María"): the phones file a contact by
 * N and show FN. */
static void vcard_build(char *out, size_t cap, const char *name, const char *tel,
                        const char *mail)
{
    size_t p = vc_raw(out, 0, cap, "BEGIN:VCARD\r\nVERSION:3.0\r\n");
    if (name[0]) {
        const char *sp = strrchr(name, ' ');
        p = vc_raw(out, p, cap, "N:");
        if (sp && sp[1]) {
            p = vc_put(out, p, cap, sp + 1, strlen(sp + 1));
            p = vc_raw(out, p, cap, ";");
            p = vc_put(out, p, cap, name, (size_t)(sp - name));
        } else {
            p = vc_raw(out, p, cap, ";");
            p = vc_put(out, p, cap, name, strlen(name));
        }
        p = vc_raw(out, p, cap, ";;;\r\nFN:");
        p = vc_put(out, p, cap, name, strlen(name));
        p = vc_raw(out, p, cap, "\r\n");
    }
    if (tel[0]) {
        p = vc_raw(out, p, cap, "TEL;TYPE=CELL:");
        p = vc_put(out, p, cap, tel, strlen(tel));
        p = vc_raw(out, p, cap, "\r\n");
    }
    if (mail[0]) {
        p = vc_raw(out, p, cap, "EMAIL:");
        p = vc_put(out, p, cap, mail, strlen(mail));
        p = vc_raw(out, p, cap, "\r\n");
    }
    vc_raw(out, p, cap, "END:VCARD\r\n");
}

/* ---- cards ---------------------------------------------------------------- */

static lv_obj_t *card_new(qr_ctx_t *ctx)
{
    lv_obj_t *c = lv_obj_create(ctx->pager);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, SCR_W, SCR_H);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(c, LV_OBJ_FLAG_SNAPPABLE);
    ctx->ncards++;
    return c;
}

static lv_obj_t *line_label(lv_obj_t *parent, const char *text, const lv_font_t *font,
                            lv_color_t color, int32_t y)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_size(l, SCR_W - 48, lv_font_get_line_height(font));
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, y);
    return l;
}

/* The code on its white square. The square is (modules + 2 quiet) x scale,
 * with the scale the largest whole number that fits in PLATE_MAX and a quiet
 * zone of four modules, or down to two when four would cost a pixel per
 * module. The QR canvas is exactly modules x scale, so LVGL adds no margin
 * of its own. */
static void qr_plate(lv_obj_t *card, const char *text)
{
    size_t len = strlen(text);
    int ver = qrcodegen_getMinFitVersion(QR_ECC_MEDIUM, len);
    if (ver <= 0) {
        line_label(card, _("Demasiado largo para un QR"), aos_font_body, AOS_C_DIM, 200);
        return;
    }
    int mods  = ver * 4 + 17;
    int scale = PLATE_MAX / (mods + 4);
    int quiet = (PLATE_MAX / scale - mods) / 2;
    if (quiet > 4) {
        quiet = 4;
    }
    int side  = mods * scale;
    int plate = side + 2 * quiet * scale;

    lv_obj_t *w = lv_obj_create(card);
    lv_obj_remove_style_all(w);
    lv_obj_set_size(w, plate, plate);
    lv_obj_set_style_bg_color(w, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(w, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(w, 10, 0);
    lv_obj_remove_flag(w, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(w, LV_ALIGN_TOP_MID, 0, 52 + (PLATE_MAX - plate) / 2);

    lv_obj_t *qr = lv_qrcode_create(w);
    lv_qrcode_set_size(qr, side);
    lv_qrcode_set_dark_color(qr, lv_color_black());
    lv_qrcode_set_light_color(qr, lv_color_white());
    lv_obj_center(qr);
    if (lv_qrcode_update(qr, text, (uint32_t)len) != LV_RESULT_OK) {
        lv_obj_delete(w);
        line_label(card, _("Demasiado largo para un QR"), aos_font_body, AOS_C_DIM, 200);
        return;
    }
    aos_hal_log("qr", "%u bytes: version %d, %d px per module, quiet %d", (unsigned)len,
                ver, scale, quiet);
}

static void share_cb(lv_event_t *e)
{
    qr_ctx_t *ctx = lv_event_get_user_data(e);
    if (!aos_ui_wifi_share_open()) {
        lv_label_set_text(ctx->wifi_msg, _("El reloj no tiene una red guardada"));
        lv_obj_remove_flag(ctx->wifi_msg, LV_OBJ_FLAG_HIDDEN);
    }
}

static void wifi_card(qr_ctx_t *ctx, bool alone)
{
    lv_obj_t *c = card_new(ctx);
    line_label(c, _("Mi WiFi"), aos_font_title, AOS_C_TEXT, 14);

    lv_obj_t *disc = lv_obj_create(c);
    lv_obj_remove_style_all(disc);
    lv_obj_set_size(disc, 120, 120);
    lv_obj_set_style_radius(disc, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(disc, AOS_C_CARD2, 0);
    lv_obj_set_style_bg_opa(disc, LV_OPA_COVER, 0);
    lv_obj_remove_flag(disc, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(disc, LV_ALIGN_TOP_MID, 0, 74);
    lv_obj_t *ico = lv_label_create(disc);
    lv_label_set_text(ico, LV_SYMBOL_WIFI);
    lv_obj_set_style_text_font(ico, aos_font_huge, 0);
    lv_obj_set_style_text_color(ico, AOS_C_ACCENT, 0);
    lv_obj_center(ico);

    const char *ssid = aos_hal_net_ssid();
    bool on = aos_hal_net_state() == AOS_NET_CONNECTED && ssid && ssid[0];
    line_label(c, on ? ssid : _("Sin conexión"), aos_font_title, on ? AOS_C_TEXT : AOS_C_DIM,
               212);

    lv_obj_t *btn = aos_button(c, _("Mostrar QR"), AOS_C_ACCENT, share_cb, ctx);
    lv_obj_set_width(btn, 240);
    lv_obj_align(btn, LV_ALIGN_TOP_MID, 0, 268);

    ctx->wifi_msg = line_label(c, "", aos_font_small, AOS_C_ORANGE, 348);
    lv_obj_add_flag(ctx->wifi_msg, LV_OBJ_FLAG_HIDDEN);

    if (alone) {
        /* nothing else saved: where to add it */
        line_label(c, _("Tu contacto y tus enlaces se cargan en"), aos_font_small, AOS_C_DIM,
                   384);
        char url[64];
        snprintf(url, sizeof url, "http://%s.local/qr", aos_hal_device_name());
        line_label(c, url, aos_font_body, AOS_C_TEAL, 408);
    } else {
        char more[96];
        snprintf(more, sizeof more, LV_SYMBOL_UP "  %s", _("Deslizá hacia arriba para ver más"));
        line_label(c, more, aos_font_small, AOS_C_DIM, 404);
    }
}

static void contact_card(qr_ctx_t *ctx, const char *name, const char *tel, const char *mail)
{
    lv_obj_t *c = card_new(ctx);
    line_label(c, _("Mi contacto"), aos_font_title, AOS_C_TEXT, 10);
    vcard_build(ctx->text, TEXT_LEN, name, tel, mail);
    qr_plate(c, ctx->text);
    line_label(c, name[0] ? name : tel[0] ? tel : mail, aos_font_body, AOS_C_DIM, 392);
}

static void link_card(qr_ctx_t *ctx, const char *title, const char *url)
{
    lv_obj_t *c = card_new(ctx);
    line_label(c, title[0] ? title : _("Enlace"), aos_font_title, AOS_C_TEXT, 10);
    qr_plate(c, url);
    const char *shown = url;
    if (strncmp(shown, "https://", 8) == 0) {
        shown += 8;
    } else if (strncmp(shown, "http://", 7) == 0) {
        shown += 7;
    }
    line_label(c, shown, aos_font_body, AOS_C_DIM, 392);
}

static void dots_update(qr_ctx_t *ctx)
{
    for (int i = 0; i < ctx->ncards; i++) {
        bool on = i == ctx->current;
        lv_obj_set_style_bg_color(ctx->dots[i], on ? AOS_C_TEXT : AOS_C_CARD2, 0);
        lv_obj_set_height(ctx->dots[i], on ? 18 : 8);
    }
}

static void scroll_cb(lv_event_t *e)
{
    qr_ctx_t *ctx = lv_event_get_user_data(e);
    int i = (int)((lv_obj_get_scroll_y(ctx->pager) + SCR_H / 2) / SCR_H);
    if (i < 0) {
        i = 0;
    }
    if (i >= ctx->ncards) {
        i = ctx->ncards - 1;
    }
    if (i != ctx->current) {
        ctx->current = i;
        dots_update(ctx);
    }
}

/* (Re)builds every card from the saved preferences. */
static void build(qr_ctx_t *ctx)
{
    if (ctx->pager) {
        lv_obj_delete(ctx->pager);
    }
    if (ctx->dots_box) {
        lv_obj_delete(ctx->dots_box);
    }
    ctx->ncards = 0;
    ctx->gen    = pref_gen();

    ctx->pager = lv_obj_create(ctx->root);
    lv_obj_remove_style_all(ctx->pager);
    lv_obj_set_size(ctx->pager, SCR_W, SCR_H);
    lv_obj_set_flex_flow(ctx->pager, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(ctx->pager, LV_DIR_VER);
    lv_obj_set_scroll_snap_y(ctx->pager, LV_SCROLL_SNAP_START);
    lv_obj_add_flag(ctx->pager, LV_OBJ_FLAG_SCROLL_ONE);
    lv_obj_remove_flag(ctx->pager, LV_OBJ_FLAG_SCROLL_ELASTIC);
    lv_obj_set_scrollbar_mode(ctx->pager, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_event_cb(ctx->pager, scroll_cb, LV_EVENT_SCROLL, ctx);

    char *name = ctx->a, *tel = ctx->b, *mail = ctx->c;
    pref_str("qr_name", name);
    pref_str("qr_tel", tel);
    pref_str("qr_mail", mail);
    bool contact = name[0] || tel[0] || mail[0];

    int32_t nlinks = 0;
    aos_hal_pref_get_i32("qr_n", &nlinks);
    if (nlinks < 0) {
        nlinks = 0;
    }
    if (nlinks > MAX_LINKS) {
        nlinks = MAX_LINKS;
    }
    /* how many links actually have a URL, for "alone" */
    int with_url = 0;
    for (int i = 0; i < nlinks; i++) {
        char key[16];
        snprintf(key, sizeof key, "qr_u%d", i);
        if (pref_str(key, ctx->text)) {
            with_url++;
        }
    }

    wifi_card(ctx, !contact && with_url == 0);

    if (contact) {
        contact_card(ctx, name, tel, mail);
    }
    for (int i = 0; i < nlinks; i++) {
        char key[16];
        snprintf(key, sizeof key, "qr_u%d", i);
        if (!pref_str(key, ctx->text)) {
            continue;
        }
        snprintf(key, sizeof key, "qr_t%d", i);
        pref_str(key, ctx->a);
        link_card(ctx, ctx->a, ctx->text);
    }

    /* page dots down the right edge, only when there is more than one card */
    ctx->dots_box = lv_obj_create(ctx->root);
    lv_obj_remove_style_all(ctx->dots_box);
    lv_obj_set_size(ctx->dots_box, 8, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(ctx->dots_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(ctx->dots_box, 6, 0);
    lv_obj_remove_flag(ctx->dots_box, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(ctx->dots_box, LV_ALIGN_RIGHT_MID, -6, 0);
    for (int i = 0; i < ctx->ncards; i++) {
        lv_obj_t *d = lv_obj_create(ctx->dots_box);
        lv_obj_remove_style_all(d);
        lv_obj_set_size(d, 8, 8);
        lv_obj_set_style_radius(d, 4, 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
        ctx->dots[i] = d;
    }
    if (ctx->ncards < 2) {
        lv_obj_add_flag(ctx->dots_box, LV_OBJ_FLAG_HIDDEN);
    }

    if (ctx->current >= ctx->ncards) {
        ctx->current = ctx->ncards - 1;
    }
    lv_obj_update_layout(ctx->pager);
    lv_obj_scroll_to_y(ctx->pager, ctx->current * SCR_H, LV_ANIM_OFF);
    dots_update(ctx);
}

/* ---- life cycle ----------------------------------------------------------- */

static void *qr_create(aos_app_t *self, lv_obj_t *root)
{
    qr_ctx_t *ctx = lv_malloc_zeroed(sizeof(qr_ctx_t));
    if (!ctx) {
        return NULL;
    }
    /* one block for the scratch strings: PSRAM on the board */
    ctx->a = malloc(3 * STR_LEN + TEXT_LEN);
    if (!ctx->a) {
        lv_free(ctx);
        return NULL;
    }
    ctx->b    = ctx->a + STR_LEN;
    ctx->c    = ctx->b + STR_LEN;
    ctx->text = ctx->c + STR_LEN;
    ctx->self = self;
    ctx->root = root;

    lv_obj_set_style_bg_color(root, AOS_C_BG, 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);

    const char *start = getenv("QR_CARD");     /* development: open on card N */
    if (start && start[0]) {
        ctx->current = atoi(start);
    }
    const char *poke = getenv("QR_POKE");      /* development: a fake save from the page */
    if (poke && poke[0]) {
        ctx->poke = 5 * atoi(poke);
    }
    build(ctx);
    bright_raise(ctx);
    return ctx;
}

static void qr_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    qr_ctx_t *ctx = inst;
    aos_ui_wifi_share_close();
    if (!ctx) {
        return;
    }
    bright_restore(ctx);
    free(ctx->a);
    lv_free(ctx);
}

static bool qr_back(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    return aos_ui_wifi_share_close();          /* a swipe back closes the QR first */
}

static void qr_hide(aos_app_t *self, void *inst)
{
    (void)self;
    if (inst) {
        bright_restore(inst);
    }
}

static void qr_show(aos_app_t *self, void *inst)
{
    (void)self;
    if (inst) {
        bright_raise(inst);
    }
}

static void qr_tick(aos_app_t *self, void *inst)
{
    (void)self;
    qr_ctx_t *ctx = inst;
    if (!ctx) {
        return;
    }
    if (ctx->poke > 0 && --ctx->poke == 0) {
        aos_hal_pref_set_str("qr_t0", "Cambiado");
        aos_hal_pref_set_i32("qr_gen", ctx->gen + 1);
    }
    if (++ctx->ticks < GEN_TICKS) {
        return;
    }
    ctx->ticks = 0;
    if (pref_gen() != ctx->gen) {
        aos_hal_log("qr", "the page saved: rebuilding the cards");
        aos_ui_wifi_share_close();
        build(ctx);
    }
}

static bool qr_init(aos_app_t *app)
{
    app->desc.id       = "aos.qr";
    app->desc.name     = "QR";
    app->desc.icon     = LV_SYMBOL_IMAGE;
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = 0x3A3A8C;
    app->desc.color_b  = 0x14143C;
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN;
    app->desc.order    = 200;
    aos_icon_set_ops(app, QR_ICON, sizeof QR_ICON);

    app->create  = qr_create;
    app->destroy = qr_destroy;
    app->back    = qr_back;
    app->hide    = qr_hide;
    app->show    = qr_show;
    app->tick    = qr_tick;
    return true;
}

AOS_APP_ENTRY(qr_init);
