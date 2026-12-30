/*
 * AmoledOS - "there is a new version", said by the watch on its own.
 *
 * Once a day, with a network and nothing in front but the clock or the menu,
 * it reads the published manifest (aos_update.h: one small file) and, if
 * what it offers is newer than what runs, says so once per version the next
 * time the screen is lit on the clock. "See" opens Settings > Update, where
 * the person decides: nothing is downloaded or installed from here.
 *
 * Preferences: upd_auto (on unless 0), upd_day (when it last read it) and
 * upd_told (the last version it told about).
 */
#include "aos_apps.h"
#include "aos_alarm_ui.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_notif_ui.h"
#include "aos_theme.h"
#include "aos_internal.h"
#include "aos_ui.h"
#include "aos_update.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define DAY_S       (24 * 3600)
#define RETRY_MS    (60 * 60 * 1000)
#define FIRST_MS    (3 * 60 * 1000)     /* the boot has enough to do */

static lv_obj_t *s_box;
static uint64_t  s_next_ms = FIRST_MS;
static bool      s_asked;               /* the check in hand is ours */

bool aos_update_auto(void)
{
    int32_t v = 1;
    aos_hal_pref_get_i32("upd_auto", &v);
    return v != 0;
}

void aos_update_set_auto(bool on)
{
    aos_hal_pref_set_i32("upd_auto", on ? 1 : 0);
    s_next_ms = 0;
}

static void close_box(void *unused)
{
    (void)unused;
    if (s_box) {
        aos_ui_set_modal(NULL, NULL);
        lv_obj_delete(s_box);
        s_box = NULL;
    }
}

static void back(void)
{
    close_box(NULL);
}

static void later_cb(lv_event_t *e)
{
    (void)e;
    lv_async_call(close_box, NULL);
}

static void see_cb(lv_event_t *e)
{
    (void)e;
    lv_async_call(close_box, NULL);
    aos_settings_open("update");
}

static void tell(const aos_update_status_t *u)
{
    lv_obj_t *box = lv_obj_create(lv_layer_top());
    s_box = box;
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, AOS_SCREEN_W, AOS_SCREEN_H);
    lv_obj_set_style_bg_color(box, AOS_C_BG, 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(box, 24, 0);
    lv_obj_set_style_pad_row(box, 14, 0);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);

    aos_label(box, LV_SYMBOL_DOWNLOAD, aos_font_title, AOS_C_ACCENT);
    lv_obj_t *t = aos_label(box, _("Hay una versión nueva"), aos_font_body, AOS_C_TEXT);
    lv_obj_set_width(t, lv_pct(100));
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
    char buf[80];
    snprintf(buf, sizeof buf, "AmoledOS %s", u->ver);
    aos_label(box, buf, aos_font_title, AOS_C_GREEN);
    t = aos_label(box, _("No se instala sola: la bajás vos desde Ajustes, cuando quieras."),
                  aos_font_note, AOS_C_DIM);
    lv_obj_set_width(t, lv_pct(100));
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
    aos_button(box, _("Ver qué trae"), AOS_C_ACCENT, see_cb, NULL);
    aos_button(box, _("Después"), AOS_C_CARD2, later_cb, NULL);

    aos_ui_set_modal(box, back);
    aos_hal_pref_set_str("upd_told", u->ver);
    aos_hal_log("update", "told about %s", u->ver);
}

static bool face_free(void)
{
#ifdef AOS_SIM
    if (getenv("AOS_SIM_UPDATE_NOTE")) {        /* its veil is always on top */
        return true;
    }
#endif
    return aos_ui_face_unobstructed();
}

void aos_update_note_tick(void)
{
    uint64_t now_ms = aos_hal_uptime_ms();
    static uint64_t s_last;
    if (now_ms - s_last < 2000) {
        return;
    }
#ifdef AOS_SIM
    if (!s_last && getenv("AOS_SIM_UPDATE_NOTE")) {     /* look at once */
        s_next_ms = 0;
    }
#endif
    s_last = now_ms;
    if (s_box || !aos_update_auto() || aos_ui_current_app() || aos_ui_modal_active() ||
        aos_alarm_ui_ringing()) {
        return;
    }
    aos_update_status_t u;
    aos_update_status(&u);
    if (u.state != AOS_UPD_IDLE && u.state != AOS_UPD_FAILED) {
        return;
    }
    if (s_asked && u.state == AOS_UPD_IDLE && u.checked) {
        s_asked = false;
        aos_hal_pref_set_i32("upd_day", (int32_t)time(NULL));
    }
    if (u.checked && u.newer) {
        char told[32] = "";
        aos_hal_pref_get_str("upd_told", told, sizeof told);
        if (strcmp(told, u.ver) != 0 && aos_hal_display_state() == AOS_DISPLAY_ACTIVE &&
            !aos_notif_ui_visible() && face_free()) {
            tell(&u);
            return;
        }
    }
    if (now_ms < s_next_ms || aos_hal_net_state() != AOS_NET_CONNECTED || !aos_hal_time_is_valid()) {
        return;
    }
    s_next_ms = now_ms + RETRY_MS;
    int32_t day = 0;
    aos_hal_pref_get_i32("upd_day", &day);
    int32_t ago = (int32_t)time(NULL) - day;
    if (day && ago >= 0 && ago < DAY_S) {
        return;
    }
    s_asked = aos_update_check();
}
