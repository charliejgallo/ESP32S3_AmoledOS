/*
 * AmoledOS - "Share this network". See aos_wifi_share.h.
 *
 * The password is read here, inside the firmware, and only turned into the
 * QR's modules: no call hands it to anyone. The screen hangs off
 * lv_layer_top, like the setup network's, so it covers Settings or an app
 * alike and the screen captures show it.
 */
#include "aos_wifi_share.h"
#include "aos_wifi_qr.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_theme.h"

#include <string.h>

static lv_obj_t *s_box;

static void done_cb(lv_event_t *e)
{
    (void)e;
    aos_ui_wifi_share_close();
}

bool aos_ui_wifi_share_close(void)
{
    if (!s_box) {
        return false;
    }
    lv_obj_delete(s_box);
    s_box = NULL;
    return true;
}

bool aos_ui_wifi_share_open(void)
{
    if (s_box) {
        return true;
    }
    char ssid[33] = "";
    char pass[65] = "";
    if (!aos_hal_pref_get_str("wifi_ssid", ssid, sizeof ssid) || !ssid[0]) {
        return false;
    }
    aos_hal_pref_get_str("wifi_pass", pass, sizeof pass);
    char text[160];
    bool ok = aos_wifi_qr_text(text, sizeof text, ssid, pass);
    memset(pass, 0, sizeof pass);
    if (!ok) {
        return false;
    }

    lv_obj_t *box = lv_obj_create(lv_layer_top());
    s_box = box;
    lv_obj_set_size(box, AOS_SCREEN_W, AOS_SCREEN_H);
    lv_obj_set_style_bg_color(box, AOS_C_BG, 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(box, 0, 0);
    lv_obj_set_style_radius(box, 0, 0);
    lv_obj_set_style_pad_all(box, 12, 0);
    lv_obj_set_style_pad_row(box, 8, 0);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);

    aos_label(box, _("Compartir esta red"), aos_font_small, AOS_C_DIM);
    lv_obj_t *name = aos_label(box, ssid, aos_font_body, AOS_C_TEXT);
    lv_obj_set_width(name, AOS_SCREEN_W - 40);
    lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_align(name, LV_TEXT_ALIGN_CENTER, 0);

    /* White background and black modules, with its quiet zone, as on the
     * setup network's screen: an inverted QR fails on half the phones. */
    lv_obj_t *qr = lv_qrcode_create(box);
    lv_qrcode_set_size(qr, 220);
    lv_qrcode_set_dark_color(qr, lv_color_black());
    lv_qrcode_set_light_color(qr, lv_color_white());
    lv_obj_set_style_border_color(qr, lv_color_white(), 0);
    lv_obj_set_style_border_width(qr, 8, 0);
    lv_qrcode_update(qr, text, (uint32_t)strlen(text));
    memset(text, 0, sizeof text);

    lv_obj_t *help = aos_label(box, _("Escaneá el QR con la cámara para conectarte"),
                               aos_font_small, AOS_C_DIM);
    lv_obj_set_width(help, AOS_SCREEN_W - 40);
    lv_label_set_long_mode(help, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(help, LV_TEXT_ALIGN_CENTER, 0);

    aos_button(box, _("Listo"), AOS_C_CARD2, done_cb, NULL);
    return true;
}
