/*
 * SDR - a receive only radio scanner for AmoledOS (apps/sdr/README.md): a
 * 2.4 GHz spectrum with a waterfall, and a finder of Bluetooth devices,
 * trackers, Wi-Fi networks and smart home things around.
 */
#include "ui.h"

#include "aos_icon_ops.h"

#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
#include "esp_heap_caps.h"
#endif

#define C_APP   0x14B8A6

/* A signal spreading: a dot and three arcs over it. */
static const uint8_t SDR_ICON[] = {
    AIC_HEADER,
    AIC_ARC(AIC_CENTER, 0, 8, 64, 0, 6, 0, 360, 215, 325, 0, AIC_C_TEXT, 0, AIC_C_TEXT, 255),
    AIC_ARC(AIC_CENTER, 0, 8, 42, 0, 6, 0, 360, 215, 325, 0, AIC_C_TEXT, 0, AIC_C_TEXT, 255),
    AIC_ARC(AIC_CENTER, 0, 8, 20, 0, 5, 0, 360, 215, 325, 0, AIC_C_TEXT, 0, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, 0, 12, 12, 12, AIC_CIRCLE, AIC_C_TEXT, 255),
    AIC_END
};

static struct {
    aos_app_t *self;
    lv_obj_t *root, *page_obj, *sheet;
    lv_timer_t *timer;
    page_t page;
    bool covered, hidden;
    volatile bool pressed;      /* BOOT, noted by the HAL's task */
} A;

page_t ui_page(void) { return A.page; }
lv_obj_t *ui_root(void) { return A.root; }

void *ui_psram(size_t n)
{
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
    void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    void *p = malloc(n);
#endif
    if (p) memset(p, 0, n);
    return p;
}

int32_t ui_pref(const char *key, int32_t def)
{
    int32_t v;
    return aos_hal_pref_get_i32(key, &v) ? v : def;
}

void ui_pref_set(const char *key, int32_t v)
{
    if (ui_pref(key, ~v) != v) aos_hal_pref_set_i32(key, v);
}

/* -------------------------------------------------------------------------- */
/* Widgets                                                                     */
/* -------------------------------------------------------------------------- */

lv_obj_t *ui_box(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

lv_obj_t *ui_label(lv_obj_t *parent, const char *text, const lv_font_t *f, lv_color_t c)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, c, 0);
    return l;
}

lv_obj_t *ui_button(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h,
                    const char *text, lv_color_t bg, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = ui_box(parent, x, y, w, h);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(b, 14, 0);
    lv_obj_set_style_bg_color(b, bg, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_70, LV_STATE_PRESSED);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    lv_obj_center(ui_label(b, text, aos_font_small, AOS_C_TEXT));
    return b;
}

void ui_button_text(lv_obj_t *b, const char *text)
{
    lv_obj_t *l = lv_obj_get_child(b, 0);
    if (strcmp(lv_label_get_text(l), text)) lv_label_set_text(l, text);
}

void ui_button_color(lv_obj_t *b, lv_color_t bg)
{
    lv_obj_set_style_bg_color(b, bg, 0);
}

#define SHEET_Y     78

static void sheet_back_cb(lv_event_t *e)
{
    (void)e;
    ui_sheet_close();
}

lv_obj_t *ui_sheet_open(const char *title)
{
    ui_sheet_close();
    lv_obj_t *s = lv_obj_create(A.root);
    lv_obj_remove_style_all(s);
    lv_obj_set_size(s, SCR_W, SCR_H);
    lv_obj_set_style_bg_color(s, AOS_C_BG, 0);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
    lv_obj_add_flag(s, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(s, LV_OBJ_FLAG_SCROLLABLE);
    A.sheet = s;

    ui_button(s, SIDE + 6, ROW_TOP + 4, 52, 44, LV_SYMBOL_LEFT, AOS_C_CARD2, sheet_back_cb, NULL);
    lv_obj_t *h = ui_label(s, title, aos_font_body, AOS_C_TEXT);
    lv_obj_set_pos(h, SIDE + 68, ROW_TOP + 15);

    lv_obj_t *body = ui_box(s, 0, SHEET_Y, SCR_W, SCR_H - SHEET_Y);
    lv_obj_add_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(body, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(body, LV_DIR_VER);
    lv_obj_set_style_pad_bottom(body, SCR_H - ROW_BOTTOM + 6, 0);
    return body;
}

void ui_sheet_close(void)
{
    /* Async: it is often closed from one of its own buttons. */
    if (A.sheet) lv_obj_delete_async(A.sheet);
    A.sheet = NULL;
}

bool ui_sheet_is_open(void) { return A.sheet != NULL; }

/* -------------------------------------------------------------------------- */
/* Pages                                                                       */
/* -------------------------------------------------------------------------- */

static void open_spectrum_cb(lv_event_t *e) { (void)e; ui_go(PAGE_SPECTRUM); }
static void open_scan_cb(lv_event_t *e) { (void)e; ui_go(PAGE_SCAN); }

static void tile(lv_obj_t *page, int32_t y, const char *title, const char *text, uint32_t color,
                 lv_event_cb_t cb)
{
    lv_obj_t *t = ui_box(page, SIDE + 6, y, SCR_W - 2 * (SIDE + 6), 170);
    lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(t, 26, 0);
    lv_obj_set_style_bg_color(t, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(t, LV_OPA_70, LV_STATE_PRESSED);
    lv_obj_add_event_cb(t, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *h = ui_label(t, title, aos_font_title, AOS_C_TEXT);
    lv_obj_align(h, LV_ALIGN_TOP_MID, 0, 46);
    lv_obj_t *s = ui_label(t, text, aos_font_small, AOS_C_TEXT);
    lv_obj_set_width(s, SCR_W - 2 * SIDE - 60);
    lv_label_set_long_mode(s, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(s, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s, LV_ALIGN_TOP_MID, 0, 94);
}

static void home_build(lv_obj_t *page)
{
    lv_obj_t *t = ui_label(page, "SDR", aos_font_title, AOS_C_TEXT);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, ROW_TOP + 8);
    tile(page, 80, _("Espectro"), _("2,4 GHz en vivo, con cascada"), 0x0F766E, open_spectrum_cb);
    tile(page, 262, _("Buscar"), _("Bluetooth, rastreadores, Wi-Fi, casa"), 0x1D4ED8, open_scan_cb);
}

static void leave(page_t from, page_t to)
{
    if (from == PAGE_SPECTRUM) spec_leave();
    bool was_scan = from == PAGE_SCAN || from == PAGE_DETAIL || from == PAGE_FIND;
    bool is_scan = to == PAGE_SCAN || to == PAGE_DETAIL || to == PAGE_FIND;
    if (was_scan && !is_scan) scan_leave();
}

void ui_go(page_t page)
{
    leave(A.page, page);
    A.page = page;
    ui_sheet_close();
    if (A.page_obj) lv_obj_delete_async(A.page_obj);
    A.page_obj = ui_box(A.root, 0, 0, SCR_W, SCR_H);
    switch (page) {
    case PAGE_SPECTRUM: spec_build(A.page_obj); break;
    case PAGE_SCAN:     scan_build(A.page_obj); break;
    case PAGE_DETAIL:   scan_detail_build(A.page_obj); break;
    case PAGE_FIND:     scan_find_build(A.page_obj); break;
    default:            home_build(A.page_obj); break;
    }
}

/* -------------------------------------------------------------------------- */
/* The app                                                                     */
/* -------------------------------------------------------------------------- */

/* Hidden (another app over this one) or the screen switched off with the power
 * button, which the runtime does not tell apps about: the radios are given
 * back either way, and taken again when the page is seen. */
static void seen(void)
{
    bool hidden = A.covered || aos_hal_display_state() == AOS_DISPLAY_OFF;
    if (hidden == A.hidden) return;
    A.hidden = hidden;
    if (A.page == PAGE_SPECTRUM) spec_hidden(hidden);
    else if (A.page != PAGE_HOME) scan_hidden(hidden);
}

static bool sdr_back(aos_app_t *self, void *inst);

static void timer_cb(lv_timer_t *t)
{
    (void)t;
    seen();
    if (A.hidden) return;
    if (A.pressed) {
        A.pressed = false;
        sdr_back(A.self, &A);
    }
    if (A.page == PAGE_SPECTRUM) spec_tick();
    if (A.page == PAGE_SCAN || A.page == PAGE_DETAIL || A.page == PAGE_FIND) scan_tick(A.page);
}

static void *sdr_create(aos_app_t *self, lv_obj_t *root)
{
    memset(&A, 0, sizeof A);
    A.self = self;
    A.root = root;
    lv_obj_set_style_bg_color(root, AOS_C_BG, 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    if (!scan_init()) {
        lv_obj_center(ui_label(root, _("No hay memoria"), aos_font_body, AOS_C_DIM));
        return NULL;
    }
    ui_go(PAGE_HOME);
    A.timer = lv_timer_create(timer_cb, TICK_MS, NULL);
    return &A;
}

static void sdr_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    if (A.timer) lv_timer_delete(A.timer);
    A.timer = NULL;
    /* Both give the radio back; neither minds being called for nothing. */
    spec_leave();
    scan_leave();
    scan_free();
    A.sheet = NULL;
    A.page_obj = NULL;
}

static void sdr_hide(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    A.covered = true;
    seen();
}

static void sdr_show(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    A.covered = false;
    seen();
}

static bool sdr_back(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    if (A.sheet) {
        ui_sheet_close();
        return true;
    }
    if (A.page == PAGE_HOME) return false;
    ui_go(A.page == PAGE_SPECTRUM ? PAGE_HOME : scan_back(A.page));
    return true;
}

static bool sdr_button(aos_app_t *self, void *inst, int action)
{
    (void)self;
    (void)inst;
    /* BOOT is back, as everywhere. Inside the app it is done from the timer:
     * leaving a tool waits for the radio and builds a page, too much for the
     * HAL's task, where this runs. From home the system closes the app. */
    if (action != AOS_BUTTON_CLICK || (!A.sheet && A.page == PAGE_HOME)) return false;
    A.pressed = true;
    return true;
}

static bool sdr_init(aos_app_t *app)
{
    app->desc.id = "aos.sdr";              /* literal: tools/gen_lang.py reads it */
    app->desc.name = "SDR";
    app->desc.icon = LV_SYMBOL_WIFI;
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a = C_APP;
    app->desc.color_b = 0x0F4C45;
    app->desc.order = 173;
    app->desc.flags = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN;
    aos_icon_set_ops(app, SDR_ICON, sizeof SDR_ICON);
    app->create = sdr_create;
    app->destroy = sdr_destroy;
    app->hide = sdr_hide;
    app->show = sdr_show;
    app->back = sdr_back;
    app->button = sdr_button;
    return true;
}

AOS_APP_ENTRY(sdr_init);
