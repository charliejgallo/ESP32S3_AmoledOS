/*
 * AmoledOS - UI runtime.
 *
 * Structure of the screen:
 *
 *   screen
 *   +-- stage            (368x448, black)
 *   |   +-- watchface    layer 0, always alive
 *   |   +-- launcher     layer 1, created the first time it is used
 *   |   +-- app root     layer 2, one per open or backgrounded app
 *   +-- statusbar        overlaid on top
 *   +-- toast            ephemeral
 *
 * Navigation is by gesture: swipe up from the clock opens the menu, swipe
 * right goes back.
 */
#include "aos_a11y.h"
#include "aos_ui.h"
#include "aos_theme.h"
#include "aos_icon_ops.h"
#include "aos_hal.h"
#include "aos_internal.h"
#include "aos_menu.h"
#include "aos_control.h"
#include "aos_watchface.h"
#include "aos_i18n.h"
#include "aos_notif_ui.h"
#include "aos_pair_ui.h"
#include "aos_alarm_ui.h"
#include "aos_night.h"
#include "aos_lock.h"
#include "aos_access.h"   /* the portal asks the watch to let a browser in */

#include <string.h>
#include <stdio.h>

#define STATUSBAR_H     30
#define ANIM_MS         220

AOS_BSS_PSRAM static aos_app_t  s_apps[AOS_MAX_APPS];
static int        s_app_count;

static lv_obj_t  *s_stage;
static lv_obj_t  *s_statusbar;
static lv_obj_t  *s_sb_time;
static lv_obj_t  *s_sb_batt;
static lv_obj_t  *s_sb_radios;      /* the centred row with wifi and bluetooth */
static lv_obj_t  *s_sb_wifi;
static lv_obj_t  *s_sb_bt;
static lv_obj_t  *s_launcher;
static lv_obj_t  *s_toast;

static aos_app_t *s_current;            /* foreground app, NULL = launcher/clock */
static bool       s_launcher_visible;
static bool       s_launcher_stale;   /* the contents changed with the menu open */

/* Defined further down, next to the rest of the menu handling; used from the
 * app registry, which comes before. */
static void launcher_invalidate(void);
static aos_launcher_style_t s_style = AOS_LAUNCHER_LIST;

/* The HAL reports display state changes from its own task, so we cannot touch
 * LVGL there: we note the news down and apply it on the tick, which already
 * runs with the lock held. */
static volatile aos_display_state_t s_pending_display_state;
static volatile bool s_display_state_dirty;
static bool s_picker_requested;
static char s_lang_requested[AOS_LANG_CODE_MAX];

/* What the portal asked for and has not been applied yet. Small fixed
 * buffers, copied on request: the server's strings live on its stack. */
static char s_open_requested[48];
static char s_face_requested[24];
static char s_toast_requested[64];
static volatile int  s_nav_requested;          /* aos_ui_nav_t */
static volatile int  s_launcher_requested = -1;


static lv_obj_t *s_watchface;

/* The 12-hour clock's helpers (aos_ui.h). */
int aos_ui_hour(int hour24)
{
    if (!aos_hal_clock_12h()) {
        return hour24;
    }
    int h = hour24 % 12;
    return h == 0 ? 12 : h;
}

void aos_ui_time_hm(char *out, size_t len, int hour24, int minute)
{
    if (aos_hal_clock_12h()) {
        snprintf(out, len, "%d:%02d", aos_ui_hour(hour24), minute);
    } else {
        snprintf(out, len, "%02d:%02d", hour24, minute);
    }
}

const char *aos_ui_ampm(int hour24)
{
    if (!aos_hal_clock_12h()) {
        return "";
    }
    return hour24 < 12 ? _("a. m.") : _("p. m.");
}

/* -------------------------------------------------------------------------- */
/* Animations                                                                  */
/* -------------------------------------------------------------------------- */

static void anim_x_cb(void *obj, int32_t value)
{
    lv_obj_set_x((lv_obj_t *)obj, value);
}

static void anim_y_cb(void *obj, int32_t value)
{
    lv_obj_set_y((lv_obj_t *)obj, value);
}

static void slide(lv_obj_t *obj, bool vertical, int32_t from, int32_t to,
                  lv_anim_completed_cb_t done)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, obj);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, aos_motion_ms(ANIM_MS));  /* Settings > Accessibility */
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, vertical ? anim_y_cb : anim_x_cb);
    if (done) {
        lv_anim_set_completed_cb(&a, done);
    }
    lv_anim_start(&a);
}

/* -------------------------------------------------------------------------- */
/* Status bar                                                                  */
/* -------------------------------------------------------------------------- */

static void radios_refresh(void);

static void statusbar_build(lv_obj_t *parent)
{
    s_statusbar = lv_obj_create(parent);
    lv_obj_remove_style_all(s_statusbar);
    /* Covers from y=0 and with an opaque background. It used to be transparent
     * and start at y=4: since an app's root starts at STATUSBAR_H, that top
     * strip was covered by nobody and whatever was behind showed through -a
     * menu row half on its way out, or the face's date-. It is black on black,
     * so it changes nothing about how things look, it just stops letting
     * things through. */
    lv_obj_set_size(s_statusbar, lv_pct(100), STATUSBAR_H + 4);
    lv_obj_align(s_statusbar, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_style_bg_color(s_statusbar, AOS_C_BG, 0);
    lv_obj_set_style_bg_opa(s_statusbar, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_statusbar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(s_statusbar, LV_OBJ_FLAG_CLICKABLE);

    s_sb_time = aos_label(s_statusbar, "--:--", aos_font_small, AOS_C_TEXT);
    lv_obj_align(s_sb_time, LV_ALIGN_LEFT_MID, 26, 0);

    s_sb_batt = aos_label(s_statusbar, "", aos_font_small, AOS_C_DIM);
    lv_obj_align(s_sb_batt, LV_ALIGN_RIGHT_MID, -26, 0);

    /* The two radios go together in a centred row, and they are hidden with
     * LV_OBJ_FLAG_HIDDEN rather than by emptying their text.
     *
     * That is the whole trick: LVGL's flex layout SKIPS hidden children
     * (lv_flex.c), so with a single radio on its icon ends up centred on its
     * own, with both they end up together and centred as a block, and with
     * neither there is no gap. A label with its text set to "" would still
     * take up its place in the row and would knock the other one off centre.
     *
     * The row is content-sized and centred with lv_obj_align, which sets the
     * alignment style rather than the position: when the row changes width
     * because an icon appeared or disappeared, it re-centres itself. (Not to
     * be confused with lv_obj_align_to, which does compute once and does not
     * recompute; see the comment in aos_label_boxed.) */
    s_sb_radios = lv_obj_create(s_statusbar);
    lv_obj_remove_style_all(s_sb_radios);
    lv_obj_set_size(s_sb_radios, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_align(s_sb_radios, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_flex_flow(s_sb_radios, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_sb_radios, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(s_sb_radios, 10, 0);
    lv_obj_remove_flag(s_sb_radios, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(s_sb_radios, LV_OBJ_FLAG_CLICKABLE);

    s_sb_wifi = aos_label(s_sb_radios, LV_SYMBOL_WIFI, aos_font_small, AOS_C_TEXT);
    s_sb_bt   = aos_label(s_sb_radios, LV_SYMBOL_BLUETOOTH, aos_font_small, AOS_C_TEXT);
    lv_obj_add_flag(s_sb_wifi, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_sb_bt,   LV_OBJ_FLAG_HIDDEN);
}

void aos_ui_statusbar_refresh(void)
{
    if (!s_statusbar) {
        return;
    }

    struct tm now;
    aos_hal_time_now(&now);
    char buf[16];
    aos_ui_time_hm(buf, sizeof(buf), now.tm_hour, now.tm_min);   /* 12/24 h */
    lv_label_set_text(s_sb_time, buf);

    aos_battery_t batt;
    if (aos_hal_battery_read(&batt) && batt.percent >= 0) {
        char text[24];
        snprintf(text, sizeof(text), "%s%d%%",
                 batt.charging ? LV_SYMBOL_CHARGE " " : "", batt.percent);
        lv_label_set_text(s_sb_batt, text);
        lv_obj_set_style_text_color(s_sb_batt,
                                    batt.percent <= 15 ? AOS_C_RED : AOS_C_DIM, 0);
    } else {
        lv_label_set_text(s_sb_batt, "");
    }

    radios_refresh();
}

/* State of the two radios. Only text, colour, opacity and visibility: nothing
 * that builds a layer for LVGL. */
static void icono(lv_obj_t *lbl, const char *glifo, lv_color_t color, lv_opa_t opa)
{
    if (!glifo) {
        lv_obj_add_flag(lbl, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_remove_flag(lbl, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(lbl, glifo);
    lv_obj_set_style_text_color(lbl, color, 0);
    lv_obj_set_style_opa(lbl, opa, 0);
}

static void radios_refresh(void)
{
    /* WiFi */
    if (!aos_hal_net_enabled() && !aos_hal_net_ap_active()) {
        icono(s_sb_wifi, NULL, AOS_C_TEXT, LV_OPA_COVER);
    } else if (aos_hal_net_ap_active()) {
        icono(s_sb_wifi, LV_SYMBOL_WIFI, AOS_C_ACCENT, LV_OPA_COVER);
    } else {
        switch (aos_hal_net_state()) {
        case AOS_NET_CONNECTED:
            icono(s_sb_wifi, LV_SYMBOL_WIFI, AOS_C_TEXT, LV_OPA_COVER);
            break;
        case AOS_NET_CONNECTING:
            icono(s_sb_wifi, LV_SYMBOL_WIFI, AOS_C_DIM, LV_OPA_50);
            break;
        default:
            icono(s_sb_wifi, LV_SYMBOL_WARNING, AOS_C_DIM, LV_OPA_60);
            break;
        }
    }

    /* Bluetooth, with the same colour code as WiFi: on and working in white,
     * searching in grey at half opacity, and in the accent colour when there
     * is something to look at on the screen. */
    switch (aos_hal_bt_state()) {
    case AOS_BT_CONNECTED:
        icono(s_sb_bt, LV_SYMBOL_BLUETOOTH, AOS_C_TEXT, LV_OPA_COVER);
        break;
    case AOS_BT_PAIRING:
        icono(s_sb_bt, LV_SYMBOL_BLUETOOTH, AOS_C_ACCENT, LV_OPA_COVER);
        break;
    case AOS_BT_ADVERTISING:
        icono(s_sb_bt, LV_SYMBOL_BLUETOOTH, AOS_C_DIM, LV_OPA_50);
        break;
    default:
        icono(s_sb_bt, NULL, AOS_C_TEXT, LV_OPA_COVER);
        break;
    }
}

void aos_ui_statusbar_set_visible(bool visible)
{
    if (!s_statusbar) {
        return;
    }
    if (visible) {
        lv_obj_remove_flag(s_statusbar, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_statusbar, LV_OBJ_FLAG_HIDDEN);
    }
}

/* -------------------------------------------------------------------------- */
/* Toast                                                                       */
/* -------------------------------------------------------------------------- */

static void toast_done(lv_timer_t *timer)
{
    (void)timer;
    if (s_toast) {
        lv_obj_delete(s_toast);
        s_toast = NULL;
    }
}

void aos_ui_toast(const char *text, uint32_t ms)
{
    if (s_toast) {
        lv_obj_delete(s_toast);
        s_toast = NULL;
    }

    s_toast = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(s_toast);
    lv_obj_set_style_bg_color(s_toast, AOS_C_CARD2, 0);
    lv_obj_set_style_bg_opa(s_toast, LV_OPA_90, 0);
    lv_obj_set_style_radius(s_toast, 22, 0);
    lv_obj_set_style_pad_all(s_toast, 18, 0);
    lv_obj_set_width(s_toast, LV_SIZE_CONTENT);
    lv_obj_set_height(s_toast, LV_SIZE_CONTENT);
    lv_obj_set_style_max_width(s_toast, AOS_SCREEN_W - 80, 0);
    lv_obj_remove_flag(s_toast, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(s_toast, LV_ALIGN_CENTER, 0, 120);

    lv_obj_t *label = aos_label(s_toast, text, aos_font_read, AOS_C_TEXT);
    lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(label, LV_SIZE_CONTENT);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);

    lv_timer_t *timer = lv_timer_create(toast_done, ms ? ms : 1600, NULL);
    lv_timer_set_repeat_count(timer, 1);
}

/* -------------------------------------------------------------------------- */
/* App registry                                                                */
/* -------------------------------------------------------------------------- */

static int app_index(const char *id)
{
    for (int i = 0; i < s_app_count; i++) {
        if (s_apps[i].desc.id && strcmp(s_apps[i].desc.id, id) == 0) {
            return i;
        }
    }
    return -1;
}

static void sort_apps(void)
{
    for (int i = 1; i < s_app_count; i++) {
        aos_app_t key = s_apps[i];
        int j = i - 1;
        while (j >= 0 && s_apps[j].desc.order > key.desc.order) {
            s_apps[j + 1] = s_apps[j];
            j--;
        }
        s_apps[j + 1] = key;
    }
}

bool aos_ui_register_app(const aos_app_t *app)
{
    if (!app || !app->desc.id) {
        return false;
    }
    if (s_app_count >= AOS_MAX_APPS) {
        /* Saying so, because the silence is the bug. An app refused here
         * simply does not appear in the launcher, and from the other side
         * that looks like an app that failed to build. */
        aos_hal_log("ui", "%s does not fit: the launcher holds %d apps and "
                          "they are all taken. Raise AOS_MAX_APPS.",
                    app->desc.id, AOS_MAX_APPS);
        return false;
    }
    if (app_index(app->desc.id) >= 0) {
        aos_hal_log("ui", "duplicate app: %s", app->desc.id);
        return false;
    }

    s_apps[s_app_count] = *app;
    s_apps[s_app_count].inst = NULL;
    s_apps[s_app_count].root = NULL;
    s_apps[s_app_count].running = false;
    s_app_count++;
    sort_apps();

    /* Neither destroy it nor touch s_launcher_visible here: see launcher_invalidate. */
    launcher_invalidate();
    return true;
}

bool aos_ui_unregister_app(const char *id)
{
    int index = id ? app_index(id) : -1;
    if (index < 0) {
        return false;
    }
    aos_app_t *app = &s_apps[index];
    if (s_current == app) {
        aos_ui_home();
    }
    if (app->inst && app->destroy) {
        app->destroy(app, app->inst);
    }
    if (app->root) {
        lv_obj_delete(app->root);
    }
    aos_icon_clear_ops(id);     /* the icon it brought with aos_icon_set_ops() */
    memmove(&s_apps[index], &s_apps[index + 1],
            (size_t)(s_app_count - index - 1) * sizeof(aos_app_t));
    s_app_count--;

    /* Neither destroy it nor touch s_launcher_visible here: see launcher_invalidate. */
    launcher_invalidate();
    return true;
}

int aos_ui_app_count(void)
{
    return s_app_count;
}

const aos_app_t *aos_ui_app_at(int index)
{
    return (index >= 0 && index < s_app_count) ? &s_apps[index] : NULL;
}

aos_app_t *aos_ui_app_find(const char *id)
{
    int index = id ? app_index(id) : -1;
    return index >= 0 ? &s_apps[index] : NULL;
}

/* -------------------------------------------------------------------------- */
/* Navigation                                                                  */
/* -------------------------------------------------------------------------- */

/* --------------------------------------------------------------------------
 * Watchface visibility
 *
 * The face is COVERED by the launcher and by the apps, but it stayed in the
 * draw tree, and that is paid for in two ways:
 *
 *   - The status bar strip (0..STATUSBAR_H) is not covered by the app's root,
 *     which starts just below it. Whatever the face draws up there shows on
 *     top of the app. With the word face, whose date is at y=24, the first few
 *     pixels of the letters poked out.
 *   - Worse: during the 220 ms of the slide, the part of the screen the app
 *     does not yet cover exposes the whole face, and LVGL has to redraw it on
 *     every frame. With 110 labels that does not fit in the budget and the
 *     slide dragged on for more than a second with the menu and the clock
 *     painted underneath. That was the reported symptom.
 *
 * It is shown at the start of any transition that may uncover it, and hidden
 * when the one that covers it FINISHES, so as not to change anything about how
 * the animations look. ---------------------------------------------------- */

/* A screen that covers everything without being an app: the setup assistant
 * (aos_setup.c). It takes "back", and hides while the screen is dimmed or
 * off, which is the face's. */
static lv_obj_t *s_modal;
static void (*s_modal_back)(void);

static bool modal_covers(void)
{
    return s_modal && !lv_obj_has_flag(s_modal, LV_OBJ_FLAG_HIDDEN);
}

bool aos_ui_modal_active(void)
{
    return s_modal != NULL;
}

static void watchface_show(void)
{
    aos_watchface_resume();
    if (s_watchface) {
        lv_obj_remove_flag(s_watchface, LV_OBJ_FLAG_HIDDEN);
    }
}

/* Slide-finished callback: the state is asked for again rather than trusting
 * the one from 220 ms ago, because in between we may have left. */
static void watchface_hide_if_covered(lv_anim_t *anim)
{
    (void)anim;
    if (s_watchface && (s_current || s_launcher_visible || aos_control_visible() || modal_covers())) {
        lv_obj_add_flag(s_watchface, LV_OBJ_FLAG_HIDDEN);
        /* under an app it goes altogether (the launcher and the control
         * centre come and go too quickly to pay for building it again) */
        if (s_current || modal_covers()) {
            aos_watchface_suspend();
        }
    }
}

/* For the watchface host: nothing of the UI's own is drawn over the face
 * (an app, the launcher, the status bar, a toast, anything on lv_layer_top:
 * the control centre, a notification, a pairing or a portal prompt). An
 * animated face pushes its frames straight to the panel only then, since
 * whatever LVGL drew on top would be painted over. */
bool aos_ui_face_unobstructed(void)
{
    if (s_toast || s_current || s_launcher_visible || aos_control_visible() || modal_covers() ||
        (s_statusbar && !lv_obj_has_flag(s_statusbar, LV_OBJ_FLAG_HIDDEN))) {
        return false;
    }
    lv_obj_t *top = lv_layer_top();
    for (uint32_t i = 0; i < lv_obj_get_child_count(top); i++) {
        if (!lv_obj_has_flag(lv_obj_get_child(top, (int32_t)i), LV_OBJ_FLAG_HIDDEN)) {
            return false;
        }
    }
    return true;
}

/* For the control centre (aos_control.c), which covers the face from
 * lv_layer_top and is not one of the states above. */
void aos_ui_face_hide_if_covered(void)
{
    watchface_hide_if_covered(NULL);
}

void aos_ui_face_show(void)
{
    watchface_show();
}

void aos_ui_set_modal(lv_obj_t *box, void (*back)(void))
{
    s_modal = box;
    s_modal_back = back;
    if (box) {
        watchface_hide_if_covered(NULL);
    } else if (!s_current && !s_launcher_visible) {
        watchface_show();
    }
}

/* --------------------------------------------------------------------------
 * The menu's contents changed (an app was registered or removed)
 *
 * What CANNOT be done here is destroying it outright while it is on screen.
 * That left s_launcher NULL with s_launcher_visible true, and that
 * inconsistent pair hangs the interface forever:
 *
 *   - launcher_hide() starts with "if (!s_launcher || !s_launcher_visible)
 *     return", so with the pointer NULL it never closes;
 *   - aos_ui_show_launcher() calls launcher_ensure() -which recreates it
 *     hidden at y=448- and then leaves through "if (s_launcher_visible)
 *     return", so it does not open either;
 *   - and the face hides itself, because the tick covers it when it believes
 *     the menu is up. What is left is a black screen responding to nothing.
 *
 * It was only seen at power-on: aos_dynapp_scan() runs AFTER aos_ui_init(),
 * that is, with the screen and the touch panel already alive, and it registers
 * one .so every ~100 ms for a few seconds. Opening the menu in that window
 * destroyed it halfway through its entry animation. Waiting for it to finish
 * loading it never happened, and that is why it looked like "it has not
 * finished booting yet".
 *
 * The way out is not to touch it while it is on screen: it is marked and
 * rebuilt when it closes. Rebuilding it there and then -which is what
 * aos_ui_launcher_set_style() does, and there it is fine because it happens
 * once- would be twenty rebuilds with their animation in the two seconds of
 * startup.
 * -------------------------------------------------------------------------- */
static void launcher_invalidate(void)
{
    if (!s_launcher) {
        return;
    }
    if (s_launcher_visible) {
        s_launcher_stale = true;
        return;
    }
    lv_obj_delete(s_launcher);
    s_launcher = NULL;
    s_launcher_stale = false;
}

/* ---- the last apps opened ("recents": their ids, comma after comma) ----- */

static char s_recent[AOS_RECENTS][40];
static bool s_recents_loaded, s_recents_on, s_recents_dirty;

static void recents_load(void)
{
    if (s_recents_loaded) {
        return;
    }
    s_recents_loaded = true;
    int32_t on = 1;
    aos_hal_pref_get_i32("recents_on", &on);
    s_recents_on = on != 0;
    char all[AOS_RECENTS * 40] = "";
    aos_hal_pref_get_str("recents", all, sizeof(all));
    int n = 0;
    char *save = NULL;
    for (char *t = strtok_r(all, ",", &save); t && n < AOS_RECENTS; t = strtok_r(NULL, ",", &save)) {
        snprintf(s_recent[n++], sizeof(s_recent[0]), "%s", t);
    }
}

static void recents_add(const char *id)
{
    recents_load();
    if (strcmp(s_recent[0], id) == 0 || strlen(id) >= sizeof(s_recent[0])) {
        return;                     /* the usual case writes nothing */
    }
    int at = 0;
    while (at < AOS_RECENTS - 1 && s_recent[at][0] && strcmp(s_recent[at], id) != 0) {
        at++;
    }
    memmove(s_recent[1], s_recent[0], sizeof(s_recent[0]) * (size_t)at);
    snprintf(s_recent[0], sizeof(s_recent[0]), "%s", id);
    char all[AOS_RECENTS * 40] = "";
    size_t len = 0;
    for (int i = 0; i < AOS_RECENTS && s_recent[i][0]; i++) {
        len += (size_t)snprintf(all + len, sizeof(all) - len, "%s%s", i ? "," : "", s_recent[i]);
    }
    aos_hal_pref_set_str("recents", all);
    s_recents_dirty = true;
}

const char *aos_ui_recent(int i)
{
    recents_load();
    return i >= 0 && i < AOS_RECENTS && s_recent[i][0] ? s_recent[i] : NULL;
}

bool aos_ui_recents_on(void)
{
    recents_load();
    return s_recents_on;
}

void aos_ui_recents_set(bool on)
{
    recents_load();
    if (on != s_recents_on) {
        s_recents_on = on;
        aos_hal_pref_set_i32("recents_on", on ? 1 : 0);
        launcher_invalidate();
    }
}

static void launcher_ensure(void)
{
    if (s_recents_dirty && !s_launcher_visible) {
        s_recents_dirty = false;
        if (s_launcher && !aos_launcher_recents_refresh()) {
            launcher_invalidate();
        }
    }
    /* If it went stale and is no longer on screen, it is rebuilt now. This
     * check is here as well as in the animation-finished callback because a
     * completed_cb does NOT run if the animation is cancelled, and relying on
     * it alone would leave the old menu in place forever. */
    if (s_launcher && s_launcher_stale && !s_launcher_visible) {
        lv_obj_delete(s_launcher);
        s_launcher = NULL;
    }
    if (s_launcher) {
        return;
    }
    s_launcher_stale = false;
    /* Timed and logged: with up to AOS_MAX_APPS entries this is the one piece
     * of the UI whose cost grows with the card, and the number is how the
     * limit was chosen (docs/MENU.md). */
    uint64_t t0 = aos_hal_uptime_ms();
    s_launcher = aos_launcher_create(s_stage, s_style);
    aos_hal_log("ui", "launcher built: %d apps, style %d, %u ms", s_app_count,
                (int)s_style, (unsigned)(aos_hal_uptime_ms() - t0));
    lv_obj_add_flag(s_launcher, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_y(s_launcher, AOS_SCREEN_H);
}

static void launcher_hidden_cb(lv_anim_t *anim)
{
    (void)anim;
    if (!s_launcher_visible && s_launcher) {
        lv_obj_add_flag(s_launcher, LV_OBJ_FLAG_HIDDEN);
        /* Gone to the clock and not to an app: the next time the menu opens
         * it starts at the top, not inside the folder it was left in. */
        if (!s_current) {
            aos_launcher_close_folder(false);
        }
        if (s_launcher_stale) {
            lv_obj_delete(s_launcher);
            s_launcher = NULL;
            s_launcher_stale = false;
        }
    }
}

static void launcher_unlocked(void *unused)
{
    (void)unused;
    aos_ui_show_launcher();
}

void aos_ui_show_launcher(void)
{
    if (!s_launcher_visible && !aos_lock_gate(launcher_unlocked, NULL)) {
        return;
    }
    aos_control_close(false);
    launcher_ensure();
    if (s_launcher_visible) {
        return;
    }
    s_launcher_visible = true;
    watchface_show();               /* the launcher rises and uncovers it */
    lv_obj_remove_flag(s_launcher, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_launcher);
    slide(s_launcher, true, AOS_SCREEN_H, 0, watchface_hide_if_covered);
    aos_ui_statusbar_set_visible(true);
    lv_obj_move_foreground(s_statusbar);
}

static void launcher_hide(void)
{
    if (!s_launcher || !s_launcher_visible) {
        return;
    }
    s_launcher_visible = false;
    /* Only if what is underneath is the clock. If an app is holding the screen
     * -which is the other case where this is called- uncovering the face means
     * paying to draw it underneath something that is going to cover it anyway,
     * and with the word face (110 labels) that is precisely what made the
     * slide drag and the menu show on top of the app. */
    if (!s_current) {
        watchface_show();
    }
    slide(s_launcher, true, 0, AOS_SCREEN_H, launcher_hidden_cb);
}

static void open_unlocked(void *id)
{
    aos_ui_open(id);
}

bool aos_ui_open(const char *id)
{
    aos_app_t *app = aos_ui_app_find(id);
    if (!app) {
        aos_hal_log("ui", "there is no app %s", id ? id : "(null)");
        return false;
    }
    if (s_current == app) {
        return true;
    }
    static char s_wanted[64];               /* the PIN first, if it is locked */
    snprintf(s_wanted, sizeof(s_wanted), "%s", id);
    if (!aos_lock_gate(open_unlocked, s_wanted)) {
        return false;
    }
    /* From the control centre's own tiles (the flashlight, Settings): the app
     * takes the screen, the panel just goes. */
    aos_control_close(false);

    /* the app that was in front goes to the background or dies */
    if (s_current) {
        if (s_current->hide) {
            s_current->hide(s_current, s_current->inst);
        }
        if (s_current->desc.flags & AOS_APP_FLAG_BACKGROUND) {
            lv_obj_add_flag(s_current->root, LV_OBJ_FLAG_HIDDEN);
        } else {
            if (s_current->destroy) {
                s_current->destroy(s_current, s_current->inst);
            }
            lv_obj_delete(s_current->root);
            s_current->root = NULL;
            s_current->inst = NULL;
            s_current->running = false;
        }
        s_current = NULL;
    }

    aos_hal_log("ui", "opening app %s", app->desc.id);
    aos_hal_audio_foreground(app->desc.id);     /* before create(): it may open the speaker */

    bool fullscreen = (app->desc.flags & AOS_APP_FLAG_FULLSCREEN) != 0;

    /* Before create(): that is where the app builds its UI and calls _(). It
     * goes in both paths -creating and coming back from the background-
     * because a live app goes on translating from its tick and its show(). */
    aos_i18n_app_load(app->desc.id);

    if (!app->root) {
        app->root = lv_obj_create(s_stage);
        lv_obj_remove_style_all(app->root);
        lv_obj_set_size(app->root, AOS_SCREEN_W, AOS_SCREEN_H - (fullscreen ? 0 : STATUSBAR_H));
        lv_obj_set_pos(app->root, 0, fullscreen ? 0 : STATUSBAR_H);
        lv_obj_set_style_bg_color(app->root, AOS_C_BG, 0);
        lv_obj_set_style_bg_opa(app->root, LV_OPA_COVER, 0);
        lv_obj_remove_flag(app->root, LV_OBJ_FLAG_SCROLLABLE);
        if (app->create) {
            app->inst = app->create(app, app->root);
        }
        app->running = true;
    } else {
        lv_obj_remove_flag(app->root, LV_OBJ_FLAG_HIDDEN);
    }

    aos_hal_log("ui", "  %s created (inst=%p)", app->desc.id, app->inst);

    lv_obj_move_foreground(app->root);
    slide(app->root, false, AOS_SCREEN_W, 0, watchface_hide_if_covered);
    if (app->show) {
        app->show(app, app->inst);
    }

    s_current = app;
    recents_add(app->desc.id);
    launcher_hide();
    aos_ui_statusbar_set_visible(!fullscreen);
    if (!fullscreen) {
        lv_obj_move_foreground(s_statusbar);
    }
    aos_hal_activity();
    return true;
}

/* The physical button is offered to the front app first: a game wants it as a
 * trigger and not as "back". If it does not consume it, the caller decides
 * (main.c on the board). In the launcher it is never offered. */
bool aos_ui_button(int action)
{
    if (s_launcher_visible || !s_current || !s_current->button || s_modal ||
        aos_alarm_ui_ringing() || aos_lock_pad_visible()) {
        return false;
    }
    return s_current->button(s_current, s_current->inst, action);
}

static void close_current(bool to_home)
{
    if (!s_current) {
        return;
    }
    aos_app_t *app = s_current;
    s_current = NULL;
    aos_hal_audio_foreground(NULL);
    aos_i18n_app_unload();

    if (app->hide) {
        app->hide(app, app->inst);
    }

    if (app->desc.flags & AOS_APP_FLAG_BACKGROUND) {
        lv_obj_add_flag(app->root, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_x(app->root, 0);
    } else {
        if (app->destroy) {
            app->destroy(app, app->inst);
        }
        lv_obj_delete(app->root);
        app->root = NULL;
        app->inst = NULL;
        app->running = false;
    }

    if (to_home) {
        /* Explicitly and not through launcher_hide(): if the app was opened
         * from the clock, the launcher was never visible and that function
         * does nothing. */
        watchface_show();
        launcher_hide();
        aos_watchface_refresh();
    } else {
        aos_ui_show_launcher();
    }
}

void aos_ui_back(void)
{
    if (aos_alarm_ui_ringing()) {
        aos_alarm_ui_snooze();
        return;
    }
    if (aos_lock_pad_visible()) {
        aos_lock_pad_cancel();
        return;
    }
    if (aos_pair_ui_visible()) {
        aos_pair_ui_cancel();
        return;
    }
    if (aos_access_ui_visible()) {
        aos_access_ui_cancel();     /* back refuses the browser */
        return;
    }
    if (aos_notif_ui_visible()) {
        aos_notif_ui_close();
        return;
    }
    if (s_modal) {
        s_modal_back();
        return;
    }
    if (aos_watchface_picker_visible()) {
        aos_watchface_close_picker();
        return;
    }
    if (aos_control_visible()) {
        aos_control_close(true);
        return;
    }
    if (s_current) {
        if (s_current->back && s_current->back(s_current, s_current->inst)) {
            return;     /* the app handled it internally */
        }
        close_current(false);
        return;
    }
    if (s_launcher_visible) {
        if (aos_launcher_close_folder(true)) {
            return;         /* back out of the folder first */
        }
        launcher_hide();
        aos_ui_statusbar_set_visible(false);
    }
}

void aos_ui_home(void)
{
    aos_control_close(false);
    if (s_current) {
        close_current(true);
    }
    launcher_hide();
    /* launcher_hide() does nothing when an app was covering the launcher, and
     * then launcher_hidden_cb() never runs: the folder is forgotten here. */
    if (!s_launcher_visible) {
        aos_launcher_close_folder(false);
    }
    aos_ui_statusbar_set_visible(false);
}

const char *aos_ui_current_app(void)
{
    return s_current ? s_current->desc.id : NULL;
}

void aos_ui_request_watchface_picker(void)
{
    s_picker_requested = true;
}

void aos_ui_request_language(const char *code)
{
    snprintf(s_lang_requested, sizeof(s_lang_requested), "%s", code ? code : "");
}

void aos_ui_request_open(const char *id)
{
    snprintf(s_open_requested, sizeof(s_open_requested), "%s", id ? id : "");
}

static volatile bool s_icons_requested;
static volatile bool s_menu_requested;

void aos_ui_request_menu(void)
{
    s_menu_requested = true;
}

/* menu.txt changed: read it again and rebuild the launcher, the same way the
 * icons do. A folder the new file no longer has closes by itself, since the
 * rebuild only reopens folders it can find. */
static void apply_menu(void)
{
    aos_menu_load();
    bool was_visible = s_launcher_visible;
    if (s_launcher) {
        lv_obj_delete(s_launcher);
        s_launcher = NULL;
        s_launcher_visible = false;
    }
    if (was_visible) {
        aos_ui_show_launcher();
    }
}

void aos_ui_request_icons(void)
{
    s_icons_requested = true;
}

/* Reads the icon files again and throws the launcher away so that it is
 * built afresh, with the new icons, the next time it shows - or right now
 * if it was on screen. Same move as apply_language(): the icons are LVGL
 * objects inside the launcher, and rebuilding the whole thing is simpler
 * and safer than swapping one icon in place while it may be animating. */
static void apply_icons(void)
{
    int n = aos_icon_scan_files();
    bool was_visible = s_launcher_visible;
    if (s_launcher) {
        lv_obj_delete(s_launcher);
        s_launcher = NULL;
        s_launcher_visible = false;
    }
    if (was_visible) {
        aos_ui_show_launcher();
    }
    aos_hal_log("icon", "icons reloaded from files: %d", n);
}

void aos_ui_request_nav(aos_ui_nav_t nav)
{
    s_nav_requested = (int)nav;
}

void aos_ui_request_watchface(const char *id)
{
    snprintf(s_face_requested, sizeof(s_face_requested), "%s", id ? id : "");
}

void aos_ui_request_launcher_style(int style)
{
    s_launcher_requested = style;
}

void aos_ui_request_toast(const char *text)
{
    snprintf(s_toast_requested, sizeof(s_toast_requested), "%s", text ? text : "");
}

/* Applies the portal's notes, on the tick. Order: navigation first, then
 * what opens something, then the decorations. */
static void portal_requests_tick(void)
{
    int nav = s_nav_requested;
    if (nav != AOS_UI_NAV_NONE) {
        s_nav_requested = AOS_UI_NAV_NONE;
        aos_hal_activity();
        if (nav == AOS_UI_NAV_BACK)          aos_ui_back();
        else if (nav == AOS_UI_NAV_HOME)     aos_ui_home();
        else if (nav == AOS_UI_NAV_LAUNCHER) { aos_ui_home(); aos_ui_show_launcher(); }
    }

    if (s_open_requested[0]) {
        char id[sizeof(s_open_requested)];
        snprintf(id, sizeof(id), "%s", s_open_requested);
        s_open_requested[0] = '\0';
        aos_hal_activity();
        if (!aos_ui_open(id)) {
            LV_LOG_WARN("portal asked for an app that does not exist: %s", id);
        }
    }

    if (s_face_requested[0]) {
        char id[sizeof(s_face_requested)];
        snprintf(id, sizeof(id), "%s", s_face_requested);
        s_face_requested[0] = '\0';
        aos_watchface_select(id);
    }

    int style = s_launcher_requested;
    if (style >= 0) {
        s_launcher_requested = -1;
        aos_ui_launcher_set_style((aos_launcher_style_t)style);
    }

    if (s_icons_requested) {
        s_icons_requested = false;
        apply_icons();
    }

    if (s_menu_requested) {
        s_menu_requested = false;
        apply_menu();
    }

    if (s_toast_requested[0]) {
        char text[sizeof(s_toast_requested)];
        snprintf(text, sizeof(text), "%s", s_toast_requested);
        s_toast_requested[0] = '\0';
        aos_hal_activity();
        aos_ui_toast(text, 2000);
    }
}

/* --- Screen capture ------------------------------------------------------
 *
 * One slot, one capture at a time. The states run IDLE -> WANTED -> READY (or
 * FAILED) -> RELEASING -> IDLE, and only the UI task ever touches s_snap_buf:
 * the HTTP task reads the pixels but never allocates or frees them.
 *
 * Deliberately not a mutex or a queue. The transitions are a single word each,
 * every one of them is made by exactly one of the two tasks, and the slot is
 * either free or it is not - a lock here would only make the failure mode
 * "the web server blocks the UI" possible, which is worse than "come back in a
 * second". */
typedef enum {
    SNAP_IDLE = 0,
    SNAP_WANTED,
    SNAP_READY,
    SNAP_FAILED,
    SNAP_RELEASING,
} snap_slot_t;

static volatile snap_slot_t  s_snap_state;
static volatile bool         s_snap_wake_wanted;
static lv_draw_buf_t        *s_snap_buf;
static uint8_t               s_snap_wake_ticks;

bool aos_ui_request_snapshot(bool wake)
{
    if (s_snap_state != SNAP_IDLE) {
        return false;
    }
    s_snap_wake_wanted = wake;
    s_snap_state = SNAP_WANTED;
    return true;
}

aos_snapshot_state_t aos_ui_snapshot_peek(aos_ui_snapshot_t *out)
{
    if (s_snap_state == SNAP_FAILED) {
        return AOS_SNAPSHOT_FAILED;
    }
    if (s_snap_state != SNAP_READY || !s_snap_buf) {
        return AOS_SNAPSHOT_PENDING;
    }
    if (out) {
        out->data   = s_snap_buf->data;
        out->stride = s_snap_buf->header.stride;
        out->w      = (uint16_t)s_snap_buf->header.w;
        out->h      = (uint16_t)s_snap_buf->header.h;
    }
    return AOS_SNAPSHOT_READY;
}

void aos_ui_snapshot_release(void)
{
    if (s_snap_state == SNAP_IDLE || s_snap_state == SNAP_WANTED) {
        return;                     /* nothing to release */
    }
    s_snap_state = SNAP_RELEASING;  /* freed by the tick, not by this task */
}

/* Composites the top layer (ARGB8888) onto the screen capture (RGB565).
 *
 * In memory, LVGL's ARGB8888 comes B, G, R, A -it is an lv_color32_t, that is,
 * little-endian- and RGB565 carries red in the high bits. Writing the order
 * the wrong way round breaks nothing visible in grey or in white: it only
 * shows in a saturated colour, which on this screen is precisely the password
 * in green. */
static void snapshot_blend_top(lv_draw_buf_t *base, const lv_draw_buf_t *top)
{
    int32_t w = LV_MIN(base->header.w, top->header.w);
    int32_t h = LV_MIN(base->header.h, top->header.h);

    for (int32_t y = 0; y < h; y++) {
        uint16_t      *d = (uint16_t *)(base->data + (size_t)y * base->header.stride);
        const uint8_t *s = top->data + (size_t)y * top->header.stride;

        for (int32_t x = 0; x < w; x++, s += 4) {
            uint8_t a = s[3];
            if (a == 0) {
                continue;                       /* empty layer: the background shows */
            }
            uint8_t sb = s[0], sg = s[1], sr = s[2];
            if (a != 255) {
                /* Replicating the high bits, the same as aos_web's BMP
                 * converter: without that the white of the background comes in
                 * as 0xF8 and a semi-transparent layer over white comes out a
                 * dirty grey. */
                uint16_t p   = d[x];
                uint8_t  r5  = (uint8_t)((p >> 11) & 0x1F);
                uint8_t  g6  = (uint8_t)((p >> 5)  & 0x3F);
                uint8_t  b5  = (uint8_t)( p        & 0x1F);
                uint8_t  dr  = (uint8_t)((r5 << 3) | (r5 >> 2));
                uint8_t  dg  = (uint8_t)((g6 << 2) | (g6 >> 4));
                uint8_t  db  = (uint8_t)((b5 << 3) | (b5 >> 2));
                sr = (uint8_t)((sr * a + dr * (255 - a)) / 255);
                sg = (uint8_t)((sg * a + dg * (255 - a)) / 255);
                sb = (uint8_t)((sb * a + db * (255 - a)) / 255);
            }
            d[x] = (uint16_t)(((sr & 0xF8) << 8) | ((sg & 0xFC) << 3) | (sb >> 3));
        }
    }
}

/* Runs from aos_ui_tick(), which is the task that owns LVGL. */
static void snapshot_tick(void)
{
    if (s_snap_state == SNAP_RELEASING) {
        if (s_snap_buf) {
            lv_draw_buf_destroy(s_snap_buf);
            s_snap_buf = NULL;
        }
        s_snap_state = SNAP_IDLE;
        return;
    }

    if (s_snap_state != SNAP_WANTED) {
        return;
    }

    /* Wake the screen and wait. The request arrives on one tick, the state
     * change is applied at the top of this same aos_ui_tick() but only on the
     * NEXT one, and the face comes back with an animation. Five ticks of the
     * main loop are one second, which is plenty; without this wait you
     * photograph the dimmed face just as if you had not woken it. */
    if (s_snap_wake_wanted) {
        s_snap_wake_wanted = false;
        aos_hal_activity();
        s_snap_wake_ticks = 5;
        return;
    }
    if (s_snap_wake_ticks) {
        s_snap_wake_ticks--;
        return;
    }

    /* RGB565 and not RGB888: it is 322 KB instead of 483, and it is also the
     * format the screen is already drawn in, so no precision the panel does
     * not have is invented. With SPIRAM_MALLOC_ALWAYSINTERNAL at 1024 this
     * lands in PSRAM on its own. */
    s_snap_buf = lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_RGB565);
    if (!s_snap_buf) {
        aos_hal_log("ui", "capture: could not take it (memory?)");
        s_snap_state = SNAP_FAILED;
        return;
    }

    /* lv_screen_active() does NOT include lv_layer_top(), which is ANOTHER
     * layer. The three Settings second screens -the access point one, the date
     * and time one, the calibration one- hang off it, so without this the
     * capture photographs what is UNDERNEATH and out comes the settings list.
     *
     * It misled badly: the image is correct, it is well drawn and it is of
     * this screen, only of the wrong layer. It was discovered by asking for a
     * capture of the QR screen with the page open on the board, and the only
     * way to notice was to look at the device next to the image. */
    if (lv_obj_get_child_count(lv_layer_top()) > 0) {
        lv_draw_buf_t *top = lv_snapshot_take(lv_layer_top(),
                                              LV_COLOR_FORMAT_ARGB8888);
        if (top) {
            snapshot_blend_top(s_snap_buf, top);
            lv_draw_buf_destroy(top);
        } else {
            /* With no memory for the top layer what is underneath is delivered
             * anyway: an incomplete capture is more use than a 503, and the
             * warning stays in the log. */
            aos_hal_log("ui", "capture: the top layer did not fit");
        }
    }

    s_snap_state = SNAP_READY;
}

/* Tears down the instance of ALL apps, not just the front one.
 *
 * A backgrounded app (the timer, the music) survives aos_ui_home() with its
 * LVGL objects intact, and those objects have the text already copied inside:
 * on reopening it, it would still be speaking the previous language. Worse
 * still, if it stored a pointer returned by aos_tr() in its own state, that
 * pointer points into a catalogue we are about to free. Changing language is
 * rare and deliberate; tearing down the timers is the price, and the notice
 * says so. */
static void destroy_all_app_instances(void)
{
    for (int i = 0; i < s_app_count; i++) {
        aos_app_t *app = &s_apps[i];
        if (!app->root) {
            continue;
        }
        if (app->destroy) {
            app->destroy(app, app->inst);
        }
        lv_obj_delete(app->root);
        app->root = NULL;
        app->inst = NULL;
        app->running = false;
    }
}

/* Runs from aos_ui_tick(), never from an event callback: it frees the strings
 * the screen being looked at is built from. */
static void apply_language(const char *code)
{
    aos_ui_home();
    destroy_all_app_instances();
    aos_i18n_app_unload();

    if (!aos_i18n_set(code)) {
        aos_ui_toast(_("No pude cargar ese idioma"), 1800);
        return;
    }

    if (s_launcher) {
        lv_obj_delete(s_launcher);
        s_launcher = NULL;
        s_launcher_visible = false;
    }
    /* Built again, not refreshed: a face draws its texts when they change
     * (the date, once a day), so a refresh left the old language on it
     * until then. */
    aos_watchface_remount();
}

void aos_ui_launcher_set_style(aos_launcher_style_t style)
{
    if (style == s_style) {
        return;
    }
    s_style = style;
    aos_hal_pref_set_i32("launcher", (int32_t)style);
    if (s_launcher) {
        bool was_visible = s_launcher_visible;
        lv_obj_delete(s_launcher);
        s_launcher = NULL;
        s_launcher_visible = false;
        if (was_visible) {
            aos_ui_show_launcher();
        }
    }
}

aos_launcher_style_t aos_ui_launcher_get_style(void)
{
    return s_style;
}

/* -------------------------------------------------------------------------- */
/* Global gestures                                                             */
/* -------------------------------------------------------------------------- */

/*
 * LVGL sends the swipe gesture to the object under the finger, and only
 * propagates it to the parent if that object has LV_OBJ_FLAG_GESTURE_BUBBLE.
 * Hanging off the screen is not enough: inside an app the gesture is eaten by
 * the first button or list you touch.
 *
 * Fortunately LVGL also emits the same event to the input device
 * (lv_indev_send_event in indev_gesture), so by hooking there we see every
 * gesture, no matter where the finger started.
 */
/* The action, separated from who detected it: on the board the gesture is
 * reported by the touch controller itself, in the simulator LVGL detects it. */
/* Chip gesture saved for the front app (see aos_ui_tick). */
static aos_touch_gesture_t s_app_gesture;

int aos_ui_take_gesture(void)
{
    int g = (int)s_app_gesture;
    s_app_gesture = AOS_TOUCH_GESTURE_NONE;
    return g;
}

static void handle_gesture(lv_dir_t dir)
{
    aos_hal_log("touch", "  -> action: app=%s launcher=%d",
                s_current ? s_current->desc.id : "(none)", (int)s_launcher_visible);
    aos_hal_activity();

    if (aos_alarm_ui_ringing()) {
        return;                 /* its two buttons and nothing else */
    }
    if (aos_lock_pad_visible()) {
        if (dir == LV_DIR_RIGHT) {
            aos_lock_pad_cancel();
        }
        return;
    }
    /* The pairing request takes the gesture before anybody else: it is the
     * only thing on screen waiting for an answer from the other side. Swiping
     * cancels, just like the button. */
    if (aos_pair_ui_visible()) {
        aos_pair_ui_cancel();
        return;
    }
    /* the portal's "Allow this browser?": the same, a swipe refuses */
    if (aos_access_ui_visible()) {
        aos_access_ui_cancel();
        return;
    }

    /* With the notification on screen, any gesture closes it and that is the
     * end of it.
     *
     * This cut is needed because gesture_cb hangs off the INPUT DEVICE and not
     * off the screen (see aos_ui_init): the gesture arrives anyway even if the
     * overlay covers everything, and without this a swipe right would "go
     * back" in the app underneath, which the user is not even looking at. */
    if (aos_notif_ui_visible()) {
        aos_notif_ui_close();
        return;
    }

    if (s_modal) {
        if (dir == LV_DIR_RIGHT) {
            s_modal_back();
        }
        return;
    }

    /* The control centre goes back up the way it came, and only that way: a
     * swipe right would also be a fast drag of its brightness slider. */
    if (aos_control_visible()) {
        if (dir == LV_DIR_TOP) {
            aos_control_close(true);
        }
        return;
    }

    /* With the picker open a swipe sideways is the next or the previous
     * face, the way watchOS pages them; before, a swipe right was "back" and
     * closed it. */
    if (!s_current && aos_watchface_picker_visible() &&
        (dir == LV_DIR_LEFT || dir == LV_DIR_RIGHT)) {
        aos_watchface_picker_step(dir == LV_DIR_LEFT ? 1 : -1);
        return;
    }

    switch (dir) {
    case LV_DIR_RIGHT:
        if (s_current && (s_current->desc.flags & AOS_APP_FLAG_NO_SWIPE)) {
            return;
        }
        aos_ui_back();
        break;

    case LV_DIR_TOP:
        if (!s_current && !s_launcher_visible) {
            aos_ui_show_launcher();
        }
        break;

    case LV_DIR_BOTTOM:
        if (!s_current && s_launcher_visible) {
            aos_ui_back();
        } else if (!s_current && !aos_watchface_picker_visible()) {
            /* On the watchface: the control centre. From the dimmed face too:
             * the touch that carried the swipe has already woken it. */
            aos_control_open();
        }
        break;

    default:
        break;
    }
}

/* A screen that needs the whole stroke -the raw touch view, the calibration
 * crosses- switches the gesture handler off while it is up. Without this,
 * LVGL declares a gesture after 30 px of drag, the handler below waits for
 * the release (so the screen stops receiving the finger) and a stroke to the
 * right is "back", which closes the very screen doing the measuring. */
static bool s_gesture_block;
static uint64_t s_gesture_unblock_ms;   /* when the last block was let go */

void aos_ui_block_gestures(bool block)
{
    if (s_gesture_block && !block) {
        s_gesture_unblock_ms = aos_hal_uptime_ms();
    }
    s_gesture_block = block;
}

/* The touch chip's own swipe (aos_ui_tick) is reported at the release,
 * which is just when a face that blocked gestures for its finger lets the
 * block go: one arriving that close after it was the blocked finger's
 * (2026-12-21, the Basquet face's throw opened the launcher). */
static bool gestures_blocked_now(void)
{
    return s_gesture_block || aos_hal_uptime_ms() - s_gesture_unblock_ms < 400;
}

static void gesture_cb(lv_event_t *event)
{
    (void)event;
    if (s_gesture_block) {
        return;
    }
    lv_indev_t *indev = lv_indev_active();
    lv_dir_t dir = lv_indev_get_gesture_dir(indev);

    aos_hal_log("touch", "GESTURE dir=%d (1=left 2=right 4=up 8=down) app=%s", (int)dir,
                s_current ? s_current->desc.id : "(launcher/watch)");

    /* On release, LVGL sends LV_EVENT_CLICKED to the object that was under the
     * finger even if it has travelled half the screen: without this, swiping
     * to go back would also open the app that ended up under the finger.
     *
     * An app with AOS_APP_FLAG_LONG_DRAG asked for the opposite: that this
     * global cut leave its in-flight touch alone, because it drags objects
     * further than the 50px that fire this gesture (a car on a board, say) and
     * needs the release to reach it. Skipping it here changes nothing for the
     * rest: handle_gesture() already does nothing useful for an app with
     * NO_SWIPE (see below), so this only avoids the wait_release(). */
    if (s_current && (s_current->desc.flags & AOS_APP_FLAG_LONG_DRAG)) {
        return;
    }

    lv_indev_wait_release(indev);

    handle_gesture(dir);
}

/* Any touch counts as activity. If the screen was dimmed or off, the first
 * touch only wakes: it is discarded so it does not accidentally fire the
 * button that happened to be under the finger. */
static lv_point_t s_press_point;

/* Touch diagnostics: we wrap the driver's read_cb to count reads and presses.
 * When the screen stops responding this separates three causes that look
 * identical from outside: the driver stopped reading, the chip stopped
 * reporting the finger, or the touch arrives and we discard it ourselves. It
 * does not touch the I2C bus: polling it ourselves is precisely what set off
 * the watchdogs last time. */
/* ONE indev is wrapped, and which one is remembered.
 *
 * Wrapping them all and storing the original in a loose variable works on the
 * board by accident, because there is a single pointer there. In the simulator
 * there are two (SDL's mouse and the scripts' virtual pointer): the second
 * overwrote the stored callback and then each indev called the other's driver.
 * SDL's driver looks for its context in the indev it is given, does not find
 * it and blows up. With the indev noted down, the wrapper only calls the
 * callback that belongs to it. */
/* -------------------------------------------------------------------------- */
/* Touch calibration                                                           */
/*                                                                             */
/* Each unit has its own tolerance in how the glass was bonded, and the v2's
 * digitiser has a geometry of its own (below). Rather than hard-coding a
 * number, a linear fit per axis is stored, measured by touching known points:
 *
 *      screen = a * raw + b
 *
 * With a=1 and b=0 nothing is touched, which is the factory state.
 *
 * What the fit does NOT correct, and why (audited 2026-09-11, the whole path
 * from the chip to LVGL read line by line):
 *
 *  - The BSP's 16 px X gap (bsp_display_set_x_gap) is an offset in the
 *    CO5300's memory addressing: the panel driver adds it to CASET on every
 *    flush, so framebuffer column 0 IS the leftmost visible column of the
 *    glass. The touch reports positions on the glass and needs no
 *    compensation for it. (An earlier comment here said the opposite.)
 *  - esp_lcd_touch_cst816s reads the 12-bit X/Y as they come; esp_lcd_touch
 *    has every mirror/swap flag off; the LVGL port multiplies by 1; this
 *    wrapper clamps only to 0..447; LVGL's rotation is 0. Nothing downstream
 *    of the chip clips or shifts a coordinate.
 *  - The v2's CST820 reports raw 0 already ~55 px below the top edge and raw
 *    447 ~53 px above the bottom one: its window is the central 340 rows,
 *    stretched over 0..447 and saturated outside. Hence the fit lands near
 *    a = 0.76, b = 55 in Y, and hence AOS_TOUCH_Y_MIN/MAX in aos_hal.h. A
 *    saturated raw carries no information, so no fit -linear or not- can
 *    bring the two bands back; what the fit chooses is only whether the
 *    340 live rows land aligned (calibrated) or spread over the full height
 *    and misplaced by up to 55 px (identity).                                */
/* -------------------------------------------------------------------------- */

static float s_cal_ax = 1.0f, s_cal_bx = 0.0f;
static float s_cal_ay = 1.0f, s_cal_by = 0.0f;
static bool  s_cal_raw;         /* during calibration they are read raw */

/* In NVS they go as integers: 'a' x10000 and 'b' x100. */
static void cal_load(void)
{
    int32_t v;
    if (aos_hal_pref_get_i32("cal_ax", &v)) s_cal_ax = (float)v / 10000.0f;
    if (aos_hal_pref_get_i32("cal_bx", &v)) s_cal_bx = (float)v / 100.0f;
    if (aos_hal_pref_get_i32("cal_ay", &v)) s_cal_ay = (float)v / 10000.0f;
    if (aos_hal_pref_get_i32("cal_by", &v)) s_cal_by = (float)v / 100.0f;

    /* Never calibrated, on a v2: start from its window (see above) and not
     * from the identity, which puts the finger up to 55 px off. That was a
     * whole row of the setup assistant's list of languages. Not saved: a
     * calibration still replaces it, and a reset to the identity stays. */
    if (!aos_hal_pref_get_i32("cal_ay", &v) && strstr(aos_hal_board_name(), "(v2)")) {
        s_cal_ay = 340.0f / 447.0f;
        s_cal_by = 55.0f;
    }

    /* Logged at boot so the portal's log says whether the panel is calibrated
     * at all: an identity fit is what a wiped or rejected calibration leaves
     * behind, and from the outside it looks like every touch landing off. */
    aos_hal_log("touch", "calibration loaded: x = %d/10000*raw + %d/100, "
                         "y = %d/10000*raw + %d/100%s",
                (int)(s_cal_ax * 10000), (int)(s_cal_bx * 100),
                (int)(s_cal_ay * 10000), (int)(s_cal_by * 100),
                aos_ui_touch_calibration_get(NULL, NULL, NULL, NULL)
                    ? "" : " (identity: NOT calibrated)");
}

bool aos_ui_touch_calibration_get(float *ax, float *bx, float *ay, float *by)
{
    if (ax) *ax = s_cal_ax;
    if (bx) *bx = s_cal_bx;
    if (ay) *ay = s_cal_ay;
    if (by) *by = s_cal_by;
    return s_cal_ax != 1.0f || s_cal_bx != 0.0f ||
           s_cal_ay != 1.0f || s_cal_by != 0.0f;
}

void aos_ui_touch_calibration_save(float ax, float bx, float ay, float by)
{
    s_cal_ax = ax; s_cal_bx = bx;
    s_cal_ay = ay; s_cal_by = by;
    aos_hal_pref_set_i32("cal_ax", (int32_t)(ax * 10000.0f));
    aos_hal_pref_set_i32("cal_bx", (int32_t)(bx * 100.0f));
    aos_hal_pref_set_i32("cal_ay", (int32_t)(ay * 10000.0f));
    aos_hal_pref_set_i32("cal_by", (int32_t)(by * 100.0f));
    aos_hal_log("touch", "calibration saved: x = %d/10000*c + %d/100, "
                         "y = %d/10000*c + %d/100",
                (int)(ax * 10000), (int)(bx * 100),
                (int)(ay * 10000), (int)(by * 100));
}

void aos_ui_touch_calibration_reset(void)
{
    aos_ui_touch_calibration_save(1.0f, 0.0f, 1.0f, 0.0f);
}

void aos_ui_touch_raw(bool raw)
{
    s_cal_raw = raw;
}

static lv_indev_t        *s_counted_indev;
static lv_indev_read_cb_t s_orig_read_cb;
static volatile uint32_t  s_touch_reads;
static volatile uint32_t  s_touch_presses;

/* RAM audit: a tap or a drag injected from the portal (/api/mem?tap=x,y),
 * so that the games can be driven and a page scrolled without a finger while
 * measuring. Pressed for hold_ms, moving in a straight line from (x, y) to
 * (x2, y2) -a tap has both ends equal-, then one released reading. Screen
 * coordinates, no calibration applied. A slow drag scrolls: LVGL takes a
 * swipe as a gesture only above 3 px/ms. */
static volatile int32_t  s_inject_x = -1;
static volatile int32_t  s_inject_y;
static volatile int32_t  s_inject_x2, s_inject_y2;
static volatile uint32_t s_inject_start, s_inject_until;

void aos_ui_inject_drag(int x, int y, int x2, int y2, int hold_ms)
{
    s_inject_y  = y;
    s_inject_x2 = x2;
    s_inject_y2 = y2;
    s_inject_start = lv_tick_get();
    s_inject_until = s_inject_start + (uint32_t)(hold_ms > 0 ? hold_ms : 80);
    s_inject_x  = x;
}

void aos_ui_inject_tap(int x, int y, int hold_ms)
{
    aos_ui_inject_drag(x, y, x, y, hold_ms);
}

static void counting_read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    if (indev != s_counted_indev) {
        return;             /* not ours: we do not invent readings */
    }
    s_touch_reads++;
    if (s_orig_read_cb) {
        s_orig_read_cb(indev, data);
    }
    if (data->state == LV_INDEV_STATE_PRESSED) {
        s_touch_presses++;

        if (!s_cal_raw) {
            aos_ui_touch_map(data->point.x, data->point.y,
                             &data->point.x, &data->point.y);
        }
    }
    if (s_inject_x >= 0) {
        uint32_t now = lv_tick_get();
        if ((int32_t)(now - s_inject_until) < 0) {
            uint32_t span = s_inject_until - s_inject_start;
            uint32_t t    = span ? (now - s_inject_start) : 0;
            data->state   = LV_INDEV_STATE_PRESSED;
            data->point.x = s_inject_x + (s_inject_x2 - s_inject_x) * (int32_t)t / (int32_t)(span ? span : 1);
            data->point.y = s_inject_y + (s_inject_y2 - s_inject_y) * (int32_t)t / (int32_t)(span ? span : 1);
        } else {
            data->state = LV_INDEV_STATE_RELEASED;
            s_inject_x  = -1;
        }
    }
}

/* Measured on the board on 2026-09-11 with the raw view: the CST820 reports
 * 1..447 in Y and 1..367 in X (never 0), and it reaches those values with
 * the finger pressed against the bezel -not before: dragging down to the
 * edge read 441, and only a tap right at the rim read 447. */
#define AOS_TOUCH_RAW_MIN    1
#define AOS_TOUCH_RAW_X_MAX  367
#define AOS_TOUCH_RAW_Y_MAX  447

/* The stored fit applied to a raw point, and what to do near the edges.
 *
 * What the raw view showed (2026-09-11): the chip ALREADY stretches its
 * coordinates so that a finger against the bezel reads 1 or 447. A finger
 * whose visual centre is on the y = 55 cross reads raw ~32, one on the
 * y = 350 cross reads ~398. The five-cross fit measures exactly that and
 * inverts it (a = 0.81, b = 29 on this unit, twice, days apart): between the
 * crosses a touch lands where the fingertip visually is, which is what a
 * button wants -but the same line sends the bezel to y = 30 and y = 390, and
 * the first 30 and the last 58 rows become unreachable. Those "dead bands"
 * were never the chip's; they were the calibration's.
 *
 * So the fit is trusted between two anchor rows inside the cross region and
 * from each anchor a straight ramp takes the raw the rest of the way to the
 * bezel, landing on AOS_TOUCH_LAND_TOP / _BOTTOM (24 / 410; 16 / 352 in X).
 * Continuous and monotonic: a drag towards the edge keeps moving, a tap at
 * the rim lands on a known row, and a bar drawn against the edge that
 * contains that row is hit. The ramp is only slightly steeper than the fit
 * (1.2x at the bottom), so precision out there is nearly the same. A ramp
 * exists only where the fit would otherwise fall short of the landing
 * value; with the identity fit (simulator, uncalibrated board) nothing here
 * changes a coordinate. */
#define AOS_TOUCH_ANCHOR_TOP     60.0f
#define AOS_TOUCH_ANCHOR_BOTTOM 350.0f
#define AOS_TOUCH_ANCHOR_LEFT    55.0f
#define AOS_TOUCH_ANCHOR_RIGHT  313.0f

/* One axis: the fit between the anchors, ramps to the landing values past
 * them. 'raw_lo/raw_hi' are the chip's limits, 'anc_lo/anc_hi' the anchor
 * screen values, 'land_lo/land_hi' where the bezel must land. */
static float map_axis(float raw, float a, float b,
                      float raw_lo, float raw_hi,
                      float anc_lo, float anc_hi,
                      float land_lo, float land_hi)
{
    float v = a * raw + b;
    if (a < 0.05f) {
        return v;                                   /* a broken fit: leave it */
    }
    float r_lo = (anc_lo - b) / a;                  /* raw at the anchors */
    float r_hi = (anc_hi - b) / a;

    if (raw <= r_lo && a * raw_lo + b > land_lo && r_lo > raw_lo + 1.0f) {
        float t = (raw - raw_lo) / (r_lo - raw_lo); /* 0 at the bezel, 1 at the anchor */
        if (t < 0) t = 0;
        v = land_lo + t * (anc_lo - land_lo);
    } else if (raw >= r_hi && a * raw_hi + b < land_hi && r_hi < raw_hi - 1.0f) {
        float t = (raw - r_hi) / (raw_hi - r_hi);   /* 0 at the anchor, 1 at the bezel */
        if (t > 1) t = 1;
        v = anc_hi + t * (land_hi - anc_hi);
    }
    return v;
}

void aos_ui_touch_map(int32_t rx, int32_t ry, int32_t *sx, int32_t *sy)
{
    /* The fit belongs to the glass. With the picture turned the HAL hands
     * the points turned too: back to the chip's axes, fitted, and turned
     * again. */
    bool flipped = aos_hal_display_flipped();
    if (flipped) {
        rx = AOS_SCREEN_W - 1 - rx;
        ry = AOS_SCREEN_H - 1 - ry;
    }
    float x = map_axis((float)rx, s_cal_ax, s_cal_bx,
                       AOS_TOUCH_RAW_MIN, AOS_TOUCH_RAW_X_MAX,
                       AOS_TOUCH_ANCHOR_LEFT, AOS_TOUCH_ANCHOR_RIGHT,
                       AOS_TOUCH_LAND_LEFT, AOS_TOUCH_LAND_RIGHT);
    float y = map_axis((float)ry, s_cal_ay, s_cal_by,
                       AOS_TOUCH_RAW_MIN, AOS_TOUCH_RAW_Y_MAX,
                       AOS_TOUCH_ANCHOR_TOP, AOS_TOUCH_ANCHOR_BOTTOM,
                       AOS_TOUCH_LAND_TOP, AOS_TOUCH_LAND_BOTTOM);

    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x > AOS_SCREEN_W - 1) x = AOS_SCREEN_W - 1;
    if (y > AOS_SCREEN_H - 1) y = AOS_SCREEN_H - 1;
    *sx = (int32_t)(x + 0.5f);
    *sy = (int32_t)(y + 0.5f);
    if (flipped) {
        *sx = AOS_SCREEN_W - 1 - *sx;
        *sy = AOS_SCREEN_H - 1 - *sy;
    }
}

void aos_ui_touch_stats(uint32_t *reads, uint32_t *presses)
{
    if (reads)   *reads   = s_touch_reads;
    if (presses) *presses = s_touch_presses;
}

static void press_cb(lv_event_t *event)
{
    (void)event;
    lv_indev_t *indev = lv_indev_active();
    lv_indev_get_point(indev, &s_press_point);

    if (aos_hal_display_state() != AOS_DISPLAY_ACTIVE) {
        aos_hal_log("touch", "PRESS at %d,%d -> screen asleep, it only wakes",
                    (int)s_press_point.x, (int)s_press_point.y);
        aos_hal_activity();
        lv_indev_wait_release(indev);
        return;
    }
    aos_hal_log("touch", "PRESS at %d,%d", (int)s_press_point.x, (int)s_press_point.y);
    aos_hal_activity();
}

static void release_cb(lv_event_t *event)
{
    (void)event;
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    aos_hal_log("touch", "RELEASE at %d,%d  (travelled %d,%d)",
                (int)p.x, (int)p.y,
                (int)(p.x - s_press_point.x), (int)(p.y - s_press_point.y));
}

static void display_state_cb(aos_display_state_t state)
{
    s_pending_display_state = state;
    s_display_state_dirty = true;
}

/* -------------------------------------------------------------------------- */
/* Phone notifications                                                         */
/* -------------------------------------------------------------------------- */

/* The HAL leaves them in a queue because the provider runs in another task and
 * cannot touch LVGL. This is where a notification turns into pixels, and it is
 * the only place: this runs in the LVGL task, with the lock held.
 *
 * Whether to alert or not is NOT decided here: it arrives already resolved in
 * 'alert' and 'sound', filled in by the HAL's policy (aos_notif.c). This file
 * only draws. */
static void notif_tick(void)
{
    /* What the phone withdrew. If it is exactly what is being looked at, it
     * closes itself: the user has already dealt with it on the other side. */
    uint32_t uid;
    while (aos_hal_notif_pop_removed(&uid)) {
        aos_hal_log("notif", "the phone withdrew #%u", (unsigned)uid);
        if (aos_notif_ui_uid() == uid) {
            aos_notif_ui_close();
        }
    }

    aos_notif_t n;
    while (aos_hal_notif_pop(&n)) {
        aos_hal_log("notif", "#%u %s / %s%s%s", (unsigned)n.uid, n.app, n.title,
                    n.alert ? "  [alerts]" : "  [history only]",
                    n.sound ? "  [sounds]" : "");
        if (!n.alert) {
            continue;
        }

        /* Wake first. With the screen dimmed or off this brings it back to
         * ACTIVE, and the state change arrives through the HAL's callback only
         * on the next tick; by then the overlay is already built, so the face
         * is not seen poking through in between. */
        /* Locked, it says which app and no more; a call says who, because
         * it is answered without the PIN. */
        bool hide = aos_lock_locked() && n.category != AOS_NOTIF_CALL_INCOMING;
        if (hide) {
            snprintf(n.title, sizeof(n.title), "%s", _("Notificación"));
            snprintf(n.message, sizeof(n.message), "%s", _("Desbloqueá el reloj para leerla"));
        }
        aos_hal_activity();
        aos_notif_ui_show(&n, false);
        if (n.sound) {
            aos_hal_beep(1760, 70);
        }
        if (hide) {
            continue;                   /* nor out loud */
        }
        aos_a11y_notif_arrived(n.app, n.title, n.message);  /* Settings > Accessibility */
    }

    /* The phone may accept the action and then be unable to carry it out
     * -answering a call, for instance-. Without this, the screen closes just
     * as if it had gone well and the user believes they answered. */
    if (aos_hal_notif_action_failed()) {
        aos_ui_toast(_("El telefono no pudo"), 2000);
    }

    aos_notif_ui_tick();
}

/* -------------------------------------------------------------------------- */
/* Ticks                                                                       */
/* -------------------------------------------------------------------------- */

void aos_ui_tick(void)
{
    /* Safety net: the menu cannot be "open" and not exist.
     *
     * That pair -s_launcher NULL with s_launcher_visible true- leaves the
     * watch unusable until it is restarted: the menu cannot be opened (because
     * it is believed to be open) nor closed (because there is no object), and
     * the face hides itself. It was caused by registering an app with the menu
     * on screen, which is already fixed in launcher_invalidate(); this stays
     * because the cost of the failure is too high to trust a single fix, and
     * repairing it is setting a flag to false.
     *
     * If this line shows up in the log there is a new path that breaks the
     * invariant: do not ignore it. */
    if (!s_launcher && s_launcher_visible) {
        aos_hal_log("ui", "inconsistent menu (visible with no object): repaired");
        s_launcher_visible = false;
    }

    if (s_display_state_dirty) {
        s_display_state_dirty = false;
        aos_display_state_t state = s_pending_display_state;
        aos_lock_display(state == AOS_DISPLAY_ACTIVE);

        /* the inverted colours are left out of the dimmed face (aos_hal.h) */
        if (aos_hal_display_filter() == AOS_FILTER_INVERT) {
            lv_obj_invalidate(lv_screen_active());
        }

        if (state == AOS_DISPLAY_ACTIVE) {
            aos_watchface_set_aod(false);
            if (s_modal) {
                lv_obj_remove_flag(s_modal, LV_OBJ_FLAG_HIDDEN);
            }
        } else {
            /* on dimming we go back to the clock: the face is the only thing
             * worth leaving lit. The notification is closed: otherwise it
             * hangs underneath the always-on face and reappears out of nowhere
             * on the first touch. */
            aos_notif_ui_close();
            aos_ui_home();
            if (s_modal) {
                lv_obj_add_flag(s_modal, LV_OBJ_FLAG_HIDDEN);
                watchface_show();
            }
            aos_watchface_set_aod(true);
        }
    }

    /* Safety net for the face's visibility.
     *
     * Hiding it depends on an animation-finished callback, and an
     * animation-finished callback does NOT run if the animation is cancelled
     * first -for instance if another one is started on the same object-. If
     * that happens, the face stays visible underneath an app and its drawing
     * is paid for forever, which is an expensive and silent bug. Here it
     * corrects itself: with something covering it and no animation in flight,
     * there is no reason for it to still be visible. Asking about the
     * animations is what avoids cutting a transition short. */
    if (s_watchface && (s_current || s_launcher_visible || aos_control_visible() || modal_covers()) &&
        !lv_obj_has_flag(s_watchface, LV_OBJ_FLAG_HIDDEN) &&
        lv_anim_count_running() == 0) {
        watchface_hide_if_covered(NULL);
    }

    /* Gesture reported by the touch controller (the v2 board detects them
     * itself; see aos_hal_touch_gesture).
     *
     * It is ALWAYS consumed, including when the app keeps the gestures: the
     * chip's register holds only one and if nobody reads it, it stays pending
     * until somebody asks, that is, it reappears on leaving the app as a
     * phantom gesture. When the app asked for NO_SWIPE we keep it for it to
     * collect with aos_ui_take_gesture(); otherwise it is dispatched as usual.
     *
     * It is needed because during a fast swipe the chip stops sending
     * coordinates and LVGL never gathers the 50 px of its own gesture: an app
     * with horizontal pages never finds out through LV_EVENT_GESTURE. */
    aos_touch_gesture_t chip = aos_hal_touch_gesture();
    if (s_current && (s_current->desc.flags & AOS_APP_FLAG_NO_SWIPE)) {
        if (chip != AOS_TOUCH_GESTURE_NONE) {
            s_app_gesture = chip;
            aos_hal_activity();
        }
    } else if (chip != AOS_TOUCH_GESTURE_NONE && gestures_blocked_now()) {
        /* read and dropped: the finger was a face's or an app's own */
    } else {
        switch (chip) {
        case AOS_TOUCH_GESTURE_UP:    handle_gesture(LV_DIR_TOP);    break;
        case AOS_TOUCH_GESTURE_DOWN:  handle_gesture(LV_DIR_BOTTOM); break;
        case AOS_TOUCH_GESTURE_RIGHT: handle_gesture(LV_DIR_RIGHT);  break;
        case AOS_TOUCH_GESTURE_LEFT:  handle_gesture(LV_DIR_LEFT);   break;
        default: break;
        }
    }

    aos_control_tick();
    aos_night_tick();
    aos_lock_tick();

    if (s_picker_requested) {
        s_picker_requested = false;
        aos_ui_home();
        aos_watchface_open_picker();
    }

    if (s_lang_requested[0]) {
        char code[AOS_LANG_CODE_MAX];
        snprintf(code, sizeof(code), "%s", s_lang_requested);
        s_lang_requested[0] = '\0';
        apply_language(code);
    }

    portal_requests_tick();

    /* Before the notifications: if both arrive at once, what needs an answer
     * goes first. */
    aos_pair_ui_tick();
    aos_access_ui_tick();

    notif_tick();

    /* Before the screen-off cut below: with the screen off you still want to
     * be able to look at what is drawn. */
    snapshot_tick();

    /* With the screen off there is nothing to draw. The timers of backgrounded
     * apps go on running all the same. */
    if (aos_hal_display_state() == AOS_DISPLAY_OFF) {
        return;
    }

    /* An app that asked for KEEP_AWAKE keeps the screen awake while it is in
     * the foreground: flashlight, level, anything you stare at without
     * touching the screen. */
    if (s_current && (s_current->desc.flags & AOS_APP_FLAG_KEEP_AWAKE)) {
        aos_hal_activity();
    }

    for (int i = 0; i < s_app_count; i++) {
        aos_app_t *app = &s_apps[i];
        if (!app->tick || !app->running) {
            continue;
        }
        bool foreground = (app == s_current);
        if (foreground || (app->desc.flags & AOS_APP_FLAG_BACKGROUND)) {
            app->tick(app, app->inst);
        }
    }

    if (aos_watchface_is_aod()) {
        aos_watchface_refresh();     /* the face decides how little it repaints */
        return;
    }

    aos_ui_statusbar_refresh();
    if (!s_current && !s_launcher_visible && !modal_covers()) {
        aos_watchface_refresh();
    }
}

/* -------------------------------------------------------------------------- */
/* Startup                                                                     */
/* -------------------------------------------------------------------------- */

void aos_ui_init(void)
{
    /* before the portal starts: its lock is made here, on one task */
    aos_access_init();

    aos_theme_init();
    aos_i18n_init();
    aos_icon_scan_files();      /* <id>.aic files on the card, docs/ICONS.md */
    aos_menu_load();            /* order and folders, docs/MENU.md */

    lv_obj_t *screen = lv_screen_active();
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

    /* A single gesture handler, at the input device level, for the whole UI. */
    for (lv_indev_t *indev = lv_indev_get_next(NULL);
         indev != NULL;
         indev = lv_indev_get_next(indev)) {
        if (lv_indev_get_type(indev) == LV_INDEV_TYPE_POINTER) {
            lv_indev_add_event_cb(indev, gesture_cb, LV_EVENT_GESTURE, NULL);
            /* 50 px by default is a lot for a 368 px screen: with the finger
             * resting the CST820 does not always send that many intermediate
             * points */
            lv_indev_set_gesture_min_distance(indev, 30);
            lv_indev_add_event_cb(indev, press_cb, LV_EVENT_PRESSED, NULL);
            lv_indev_add_event_cb(indev, release_cb, LV_EVENT_RELEASED, NULL);
            if (!s_counted_indev) {
                s_counted_indev = indev;
                cal_load();
                s_orig_read_cb  = lv_indev_get_read_cb(indev);
                lv_indev_set_read_cb(indev, counting_read_cb);
            }

            /* The port leaves the touch panel in EVENT mode: it is only read
             * when the CST820 asserts the interrupt line (GPIO21). If the chip
             * falls asleep and stops asserting it, the read NEVER runs again
             * and the screen is left unresponsive forever, drawing perfectly
             * normally. Measured: with the system idle, zero reads. In TIMER
             * mode LVGL reads on every refresh, so a lost interrupt is no
             * longer fatal. The interrupt is still enabled and fires the read
             * immediately, so we lose no responsiveness. */
            lv_indev_set_mode(indev, LV_INDEV_MODE_TIMER);
        }
    }

    s_stage = lv_obj_create(screen);
    lv_obj_remove_style_all(s_stage);
    lv_obj_set_size(s_stage, AOS_SCREEN_W, AOS_SCREEN_H);
    lv_obj_set_pos(s_stage, 0, 0);
    lv_obj_set_style_bg_color(s_stage, AOS_C_BG, 0);
    lv_obj_set_style_bg_opa(s_stage, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_stage, LV_OBJ_FLAG_SCROLLABLE);

    s_watchface = aos_watchface_create(s_stage);

    statusbar_build(screen);
    aos_ui_statusbar_set_visible(false);

    int32_t saved_style = 0;
    if (aos_hal_pref_get_i32("launcher", &saved_style)) {
        s_style = (aos_launcher_style_t)saved_style;
    }

    aos_hal_set_display_state_cb(display_state_cb);
    aos_ui_statusbar_refresh();
}
