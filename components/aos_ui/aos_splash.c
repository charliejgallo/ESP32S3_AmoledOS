#include "aos_splash.h"
#include "aos_theme.h"
#include "aos_hal.h"

#define BAR_W   200
#define BAR_H   6

static lv_obj_t *s_splash;
static lv_obj_t *s_bar;
static int       s_width;

static void splash_open(void)
{
    /* on the top layer: aos_ui_init() builds the interface under it */
    s_splash = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_splash);
    lv_obj_set_size(s_splash, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_color(s_splash, AOS_C_BG, 0);
    lv_obj_set_style_bg_opa(s_splash, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_splash, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *name = aos_label(s_splash, "AmoledOS", aos_font_huge, AOS_C_TEXT);
    lv_obj_align(name, LV_ALIGN_CENTER, 0, -24);

    lv_obj_t *track = lv_obj_create(s_splash);
    lv_obj_remove_style_all(track);
    lv_obj_set_size(track, BAR_W, BAR_H);
    lv_obj_set_style_radius(track, BAR_H / 2, 0);
    lv_obj_set_style_bg_color(track, AOS_C_CARD2, 0);
    lv_obj_set_style_bg_opa(track, LV_OPA_COVER, 0);
    lv_obj_align(track, LV_ALIGN_CENTER, 0, 36);

    s_bar = lv_obj_create(track);
    lv_obj_remove_style_all(s_bar);
    lv_obj_set_style_radius(s_bar, BAR_H / 2, 0);
    lv_obj_set_style_bg_color(s_bar, AOS_C_ACCENT, 0);
    lv_obj_set_style_bg_opa(s_bar, LV_OPA_COVER, 0);
    lv_obj_set_pos(s_bar, 0, 0);
    s_width = BAR_H;
    lv_obj_set_size(s_bar, s_width, BAR_H);
}

void aos_splash_progress(int done, int total)
{
    if (total <= 0 || !aos_hal_lock(200)) {
        return;                         /* the bar can miss a step */
    }
    if (!s_splash) {
        splash_open();
    }
    int w = done >= total ? BAR_W : BAR_W * done / total;
    if (w > s_width) {
        s_width = w;
        lv_obj_set_width(s_bar, w);
    }
    aos_hal_unlock();
}

void aos_splash_close(void)
{
    if (s_splash) {
        lv_obj_delete(s_splash);
        s_splash = s_bar = NULL;
    }
}
