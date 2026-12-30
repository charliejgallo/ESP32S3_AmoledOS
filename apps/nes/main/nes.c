/*
 * AmoledOS - NES.
 *
 * A NES emulator as an app of its own: nofrendo (core/, from P4OS's
 * Emulador) in the app's worker on core 0 (na_run.c), and this file on
 * LVGL's side: the library of games on the card, and the game screen.
 *
 *     y   0..279   the picture, 256 x 224 at the TV's shape (368 x 280),
 *                  blitted straight to the panel from LVGL's task
 *     y 280..447   the pad (na_pad.c): the cross on the left, B and A on
 *                  the right, SELECT, START and MENU between them, all
 *                  level, above where the glass stops reading
 *
 * The games are the user's: .nes files in the card's nes/ folder. The app
 * brings none and downloads none. Battery saves go to nes/saves/<game>.sav
 * (the raw 8 KB other emulators use), the quick save to
 * nes/states/<game>.st0.
 */
#include "aos_app.h"
#include "aos_hal.h"
#include "aos_ui.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_gesture.h"
#include "lvgl.h"

#include "na_app.h"
#include "na_port.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define LIST_Y          58
#define LIST_H          (AOS_TOUCH_Y_MAX + 4 - LIST_Y)
#define ROW_H           54
#define MAX_GAMES       160

/* --------------------------------------------------------------------------
 * Paths
 * -------------------------------------------------------------------------- */

static bool dir_path(char *out, size_t len, const char *sub)
{
    const char *root = aos_hal_path_sd_root();
    if (!root) return false;
    if (sub) snprintf(out, len, "%s/nes/%s", root, sub);
    else     snprintf(out, len, "%s/nes", root);
    return true;
}

static void make_dirs(void)
{
    char p[160];
    if (dir_path(p, sizeof p, NULL)) mkdir(p, 0777);
    if (dir_path(p, sizeof p, "saves")) mkdir(p, 0777);
    if (dir_path(p, sizeof p, "states")) mkdir(p, 0777);
}

/* <card>/nes/<sub>/<game without .nes><ext> */
void na_game_path(char *out, size_t len, const char *sub, const char *file, const char *ext)
{
    char base[NA_NAME_MAX];
    snprintf(base, sizeof base, "%s", file);
    char *dot = strrchr(base, '.');
    if (dot) *dot = '\0';
    char dir[160];
    if (!dir_path(dir, sizeof dir, sub)) {
        out[0] = '\0';
        return;
    }
    snprintf(out, len, "%s/%s%s", dir, base, ext);
}

bool na_file_exists(const char *path)
{
    struct stat st;
    return path[0] && stat(path, &st) == 0;
}

/* --------------------------------------------------------------------------
 * The library
 * -------------------------------------------------------------------------- */

static bool is_nes(const char *name)
{
    size_t n = strlen(name);
    return n > 4 && name[0] != '.' && strcasecmp(name + n - 4, ".nes") == 0;
}

static int cmp_names(const void *a, const void *b)
{
    return strcasecmp((const char *)a, (const char *)b);
}

static void scan_games(app_t *a)
{
    a->n_games = 0;
    char dir[160];
    if (!dir_path(dir, sizeof dir, NULL)) return;
    if (!a->games) {
        a->games = malloc((size_t)MAX_GAMES * NA_NAME_MAX);
        if (!a->games) return;
    }
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL && a->n_games < MAX_GAMES) {
        size_t n = strlen(e->d_name);
        if (!is_nes(e->d_name) || n >= NA_NAME_MAX) continue;
        /* a copy whose length is known (the board's gcc refuses a "%s"
         * into a smaller array) */
        memcpy(a->games + a->n_games * NA_NAME_MAX, e->d_name, n + 1);
        a->n_games++;
    }
    closedir(d);
    qsort(a->games, (size_t)a->n_games, NA_NAME_MAX, cmp_names);

    /* the last one played goes on top */
    char last[NA_NAME_MAX] = "";
    aos_hal_pref_get_str("nes_last", last, sizeof last);
    for (int i = 1; last[0] && i < a->n_games; i++) {
        if (strcmp(a->games + i * NA_NAME_MAX, last) == 0) {
            char tmp[NA_NAME_MAX];
            memcpy(tmp, a->games + i * NA_NAME_MAX, NA_NAME_MAX);
            memmove(a->games + NA_NAME_MAX, a->games, (size_t)i * NA_NAME_MAX);
            memcpy(a->games, tmp, NA_NAME_MAX);
            break;
        }
    }
}

static void row_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    lv_obj_t *row = lv_event_get_current_target(e);
    int i = (int)(intptr_t)lv_obj_get_user_data(row);
    if (i < 0 || i >= a->n_games) return;
    na_play_start(a, a->games + i * NA_NAME_MAX);
}

static lv_obj_t *make_row(app_t *a, lv_obj_t *parent)
{
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, AOS_SCREEN_W - 24, ROW_H - 6);
    lv_obj_set_style_bg_color(row, AOS_C_CARD, 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(row, AOS_C_CARD2, LV_STATE_PRESSED);
    lv_obj_set_style_radius(row, 14, 0);
    lv_obj_set_style_pad_hor(row, 16, 0);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(row, row_cb, LV_EVENT_CLICKED, a);

    lv_obj_t *l = lv_label_create(row);
    lv_obj_set_width(l, AOS_SCREEN_W - 24 - 32);
    lv_obj_set_height(l, lv_font_get_line_height(aos_font_body));
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_font(l, aos_font_body, 0);
    lv_obj_set_style_text_color(l, AOS_C_TEXT, 0);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
    return row;
}

/* Fills the rows from a->games: made once, then reused and hidden. */
static void fill_list(app_t *a)
{
    int shown = 0;
    for (int i = 0; i < a->n_games; i++) {
        if (shown >= a->n_rows) {
            if (a->n_rows >= MAX_GAMES) break;
            a->rows[a->n_rows++] = make_row(a, a->list);
        }
        lv_obj_t *row = a->rows[shown++];
        char name[NA_NAME_MAX];
        snprintf(name, sizeof name, "%s", a->games + i * NA_NAME_MAX);
        char *dot = strrchr(name, '.');
        if (dot) *dot = '\0';
        lv_label_set_text(lv_obj_get_child(row, 0), name);
        lv_obj_set_user_data(row, (void *)(intptr_t)i);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_HIDDEN);
    }
    for (int i = shown; i < a->n_rows; i++) lv_obj_add_flag(a->rows[i], LV_OBJ_FLAG_HIDDEN);

    if (a->n_games == 0) {
        char dir[160] = "nes/";
        dir_path(dir, sizeof dir, NULL);
        char text[400];
        snprintf(text, sizeof text, "%s\n\n%s\n%s",
                 _("No hay juegos"),
                 _("Copiá archivos .nes a la carpeta"), dir);
        lv_label_set_text(a->empty, text);
        lv_obj_remove_flag(a->empty, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(a->empty, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_scroll_to_y(a->list, 0, LV_ANIM_OFF);
}

static void build_library(app_t *a)
{
    a->lib = lv_obj_create(a->root);
    lv_obj_remove_style_all(a->lib);
    lv_obj_set_size(a->lib, AOS_SCREEN_W, AOS_SCREEN_H);
    lv_obj_remove_flag(a->lib, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *t = lv_label_create(a->lib);
    lv_label_set_text(t, "NES");
    lv_obj_set_style_text_font(t, aos_font_title, 0);
    lv_obj_set_style_text_color(t, AOS_C_TEXT, 0);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 14);

    a->list = lv_obj_create(a->lib);
    lv_obj_remove_style_all(a->list);
    lv_obj_set_pos(a->list, 0, LIST_Y);
    lv_obj_set_size(a->list, AOS_SCREEN_W, LIST_H);
    lv_obj_set_flex_flow(a->list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(a->list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(a->list, 6, 0);
    lv_obj_set_style_pad_bottom(a->list, 12, 0);
    lv_obj_set_scroll_dir(a->list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(a->list, LV_SCROLLBAR_MODE_OFF);

    a->empty = lv_label_create(a->lib);
    lv_obj_set_width(a->empty, AOS_SCREEN_W - 48);
    lv_label_set_long_mode(a->empty, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(a->empty, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(a->empty, aos_font_body, 0);
    lv_obj_set_style_text_color(a->empty, AOS_C_DIM, 0);
    lv_obj_align(a->empty, LV_ALIGN_TOP_MID, 0, 120);
    lv_obj_add_flag(a->empty, LV_OBJ_FLAG_HIDDEN);

    /* where the glass does not read: a line to read, nothing to touch */
    a->lib_foot = lv_label_create(a->lib);
    lv_obj_set_style_text_font(a->lib_foot, aos_font_small, 0);
    lv_obj_set_style_text_color(a->lib_foot, AOS_C_DIM, 0);
    lv_obj_align(a->lib_foot, LV_ALIGN_BOTTOM_MID, 0, -14);
}

void na_library_show(app_t *a)
{
    a->mode = NA_MODE_LIBRARY;
    if (a->game) lv_obj_add_flag(a->game, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(a->lib, LV_OBJ_FLAG_HIDDEN);
    make_dirs();
    scan_games(a);
    fill_list(a);
    char foot[64];
    if (a->n_games == 1) snprintf(foot, sizeof foot, "%s", _("1 juego"));
    else snprintf(foot, sizeof foot, _("%d juegos"), a->n_games);
    lv_label_set_text(a->lib_foot, a->n_games ? foot : "");
}

void na_library_hide(app_t *a)
{
    lv_obj_add_flag(a->lib, LV_OBJ_FLAG_HIDDEN);
}

/* --------------------------------------------------------------------------
 * Life cycle
 * -------------------------------------------------------------------------- */

static void frame(lv_timer_t *t)
{
    app_t *a = (app_t *)lv_timer_get_user_data(t);
    if (a->want_exit) {
        a->want_exit = false;
        aos_ui_back();                  /* destroys the app: 'a' is gone */
        return;
    }
    int g = aos_ui_take_gesture();
    if (a->mode == NA_MODE_LIBRARY) {
        if (g == AOS_TOUCH_GESTURE_RIGHT) a->want_exit = true;
        return;
    }
    na_play_frame(a);
}

static bool na_button(aos_app_t *self, void *inst, int action)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a || a->mode == NA_MODE_LIBRARY) return false;  /* leaves, as everywhere */
    if (action == AOS_BUTTON_CLICK) na_play_menu_toggle(a);
    /* the long press stays the system's: back to the watch */
    return action != AOS_BUTTON_LONG;
}

static bool na_back(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a || a->mode == NA_MODE_LIBRARY) return false;
    na_play_menu_toggle(a);
    return true;
}

static void *na_create(aos_app_t *self, lv_obj_t *root)
{
    app_t *a = (app_t *)lv_malloc_zeroed(sizeof(app_t));
    if (!a) return NULL;
    a->self = self;
    a->root = root;
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log("nes", "opening | internal %u B, psram %u B", (unsigned)hi, (unsigned)hp);

    lv_obj_set_style_bg_color(root, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);

    int32_t snd = 1;
    int32_t view = AOS_PADVIEW_NORMAL;
    aos_hal_pref_get_i32("nes_view", &view);
    a->view = view > 0 && view < AOS_PADVIEW_N ? (int)view : AOS_PADVIEW_NORMAL;
    aos_hal_pref_get_i32("nes_sound", &snd);
    a->sound_on = snd != 0;

    build_library(a);
    na_library_show(a);
    a->timer = lv_timer_create(frame, NA_TICK_MS, a);

#ifdef AOS_SIM
    /* NES_ROM=<file in sim_fs/nes> opens that game at once, for scripted
     * screenshots */
    const char *rom = getenv("NES_ROM");
    if (rom && rom[0]) na_play_start(a, rom);
#endif
    return a;
}

static void na_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a) return;
    if (a->timer) lv_timer_delete(a->timer);
    a->timer = NULL;
    na_play_stop(a);
    na_release();
    if (a->root) lv_obj_clean(a->root);
    free(a->games);
    free(a->cv);
    lv_free(a);
}

/* The launcher icon: the pad, grey and black, two red buttons. */
static const uint8_t NES_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER,   0,   0, 84, 40, 6,          AIC_C_LIT(0xC9C9C9), 255),
    AIC_GRAD(AIC_C_LIT(0x8E8E8E), AIC_GRAD_VER),
    AIC_INTO,
    AIC_RECT(AIC_CENTER,   0,   2, 76, 30, 3,          AIC_C_LIT(0x161616), 255),
    AIC_INTO,
    AIC_RECT(AIC_CENTER, -26,   0, 19,  6, 1,          AIC_C_LIT(0x5A5A5A), 255),
    AIC_RECT(AIC_CENTER, -26,   0,  6, 19, 1,          AIC_C_LIT(0x5A5A5A), 255),
    AIC_RECT(AIC_CENTER,  -4,   3,  8,  3, AIC_CIRCLE, AIC_C_LIT(0x6E6E6E), 255),
    AIC_RECT(AIC_CENTER,   6,   3,  8,  3, AIC_CIRCLE, AIC_C_LIT(0x6E6E6E), 255),
    AIC_RECT(AIC_CENTER,  19,   2, 10, 10, AIC_CIRCLE, AIC_C_LIT(0xD8202E), 255),
    AIC_RECT(AIC_CENTER,  31,   2, 10, 10, AIC_CIRCLE, AIC_C_LIT(0xD8202E), 255),
    AIC_OUT,
    AIC_OUT,
    AIC_END
};

static bool na_init(aos_app_t *app)
{
    app->desc.id       = "demo.nes";
    app->desc.name     = "NES";
    app->desc.icon     = LV_SYMBOL_PLAY;
    app->desc.icon_vec = AOS_ICON_NONE;
    aos_icon_set_ops(app, NES_ICON, sizeof NES_ICON);
    app->desc.color_a  = 0x3A3A44;
    app->desc.color_b  = 0x101014;
    app->desc.order    = 163;
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN |
                         AOS_APP_FLAG_NO_SWIPE | AOS_APP_FLAG_LONG_DRAG;

    app->create  = na_create;
    app->destroy = na_destroy;
    app->back    = na_back;
    app->button  = na_button;
    return true;
}

AOS_APP_ENTRY(na_init);
