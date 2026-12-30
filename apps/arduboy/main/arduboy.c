/*
 * AmoledOS - Arduboy.
 *
 * The Arduboy's games from the card: the machine (ab_avr.c, P4OS's with its
 * interpreter made anew for this chip) in the app's worker on core 0
 * (ab_run.c), its 128x64 picture at 2.5x at the top of the screen and a pad
 * below it (ab_pad.c). This file is the rest: the list of games, the menu,
 * the settings and the life cycle.
 *
 * The games are the user's own, on the card (ab_files.c says where): the
 * app brings none and downloads none.
 *
 * The side button, a tap on the picture or the button between the cross and
 * the letters open the menu: go on, quick save and load, sound, palette,
 * size, reset, leave.
 */
#include "ab_app.h"

#include "aos_app.h"
#include "aos_hal.h"
#include "aos_ui.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_gesture.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>


#define TICK_MS         8

#define C_BG            0x000000
#define C_ROW           0x16161C
#define C_ROW_LAST      0x0E2A30
#define C_TEXT          0xF0F0F4
#define C_DIM           0x8E8E98
#define C_ACCENT        0x35C5D8
#define C_MENU_BTN      0x24242C
#define C_MENU_MAIN     0x0F5560

/* preferences, in <card>/data/arduboy.prefs */
#define PREF_SOUND      "ab_sound"
#define PREF_PALETTE    "ab_pal"
#define PREF_BIG        "ab_big"
#define PREF_LAST       "ab_last"
/* 0: the interpreter runs from PSRAM even when internal RAM is to spare. No
 * control for it: it is there to measure the difference on the watch. */
#define PREF_FAST       "ab_fast"

enum { MB_GO, MB_SAVE, MB_LOAD, MB_SOUND, MB_PALETTE, MB_SIZE, MB_RESET, MB_QUIT, MB_N };

typedef struct {
    aos_app_t  *self;
    lv_obj_t   *root;
    lv_timer_t *timer;

    /* the list */
    lv_obj_t   *list_scr;
    ab_game_t  *games;
    int         n_games;
    char        dir[80];            /* <card>/arduboy */
    bool        card;

    /* the game */
    ab_pad_t   *pad;
    int         playing;            /* index into games, -1 none */
    bool        in_game, error_shown, quitting;
    bool        remembered;         /* PREF_LAST says this game: it started */

    /* the menu */
    lv_obj_t   *menu;
    lv_obj_t   *mbtn[MB_N];
    lv_obj_t   *mlabel[MB_N];
    lv_obj_t   *mstatus;
    bool        menu_open;
    uint32_t    reset_armed_ms;
    uint32_t    result_seq;

    bool        sound, spk_open, big, fast;
    int         palette;

    bool        want_menu;          /* from the button's task */
    uint32_t    log_ms, log_drawn;
    ab_stats_t  log_was;
} app_t;

static void open_game(app_t *a, int index);
static void menu_show(app_t *a, bool on);

static lv_obj_t *label(lv_obj_t *parent, const char *t, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, t);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    return l;
}

/* ---- the speaker ---------------------------------------------------------- */

static void sound_apply(app_t *a)
{
    if (a->sound && !a->spk_open) {
        a->spk_open = aos_hal_spk_open(AB_SPK_RATE);
        if (!a->spk_open) aos_hal_log(AB_TAG, "no speaker: playing silent");
    } else if (!a->sound && a->spk_open) {
        ab_run_sound(false);
        aos_hal_spk_close();
        a->spk_open = false;
    }
    ab_run_sound(a->sound && a->spk_open);
}

/* ---- the list ------------------------------------------------------------- */

static void row_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    int i = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    if (i >= 0 && i < a->n_games) open_game(a, i);
}

static void add_row(app_t *a, lv_obj_t *list, int i, bool last)
{
    lv_obj_t *row = lv_obj_create(list);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, 316, last ? 76 : 58);
    lv_obj_set_style_radius(row, 14, 0);
    lv_obj_set_style_bg_color(row, lv_color_hex(last ? C_ROW_LAST : C_ROW), 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(row, lv_color_hex(0x343440), LV_STATE_PRESSED);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_user_data(row, (void *)(intptr_t)i);
    lv_obj_add_event_cb(row, row_cb, LV_EVENT_CLICKED, a);

    lv_obj_t *l = label(row, a->games[i].title, aos_font_body, C_TEXT);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_size(l, 316 - 40, lv_font_get_line_height(aos_font_body));
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 20, last ? -12 : 0);
    if (last) {
        lv_obj_t *s = label(row, _("Continuar"), aos_font_small, C_ACCENT);
        lv_obj_remove_flag(s, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_align(s, LV_ALIGN_LEFT_MID, 20, 15);
    }
}

static void build_list(app_t *a)
{
    if (a->list_scr) lv_obj_delete(a->list_scr);
    lv_obj_t *s = lv_obj_create(a->root);
    a->list_scr = s;
    lv_obj_remove_style_all(s);
    lv_obj_set_size(s, AOS_SCREEN_W, AOS_SCREEN_H);
    lv_obj_set_style_bg_color(s, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s, LV_OBJ_FLAG_GESTURE_BUBBLE);

    lv_obj_t *t = label(s, "Arduboy", aos_font_title, C_TEXT);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 22);

    if (!a->card || a->n_games == 0) {
        lv_obj_t *m = lv_label_create(s);
        char text[480];
        if (!a->card) {
            snprintf(text, sizeof text, "%s", _("No hay tarjeta"));
        } else {
            snprintf(text, sizeof text, "%s\n\n%s\n%s\n%s\n\n%s", _("No hay juegos"),
                     _("Copiá tus juegos a la carpeta"), a->dir, _("Archivos .hex o .arduboy"),
                     _("La app no trae juegos: usá los tuyos."));
        }
        lv_label_set_text(m, text);
        lv_obj_set_width(m, 300);
        lv_label_set_long_mode(m, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_text_align(m, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_font(m, aos_font_body, 0);
        lv_obj_set_style_text_color(m, lv_color_hex(C_DIM), 0);
        lv_obj_align(m, LV_ALIGN_TOP_MID, 0, 110);
        return;
    }

    lv_obj_t *list = lv_obj_create(s);
    lv_obj_remove_style_all(list);
    lv_obj_set_size(list, AOS_SCREEN_W, AOS_SCREEN_H - 66);
    lv_obj_set_pos(list, 0, 66);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(list, 8, 0);
    lv_obj_set_style_pad_bottom(list, 70, 0);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(list, LV_OBJ_FLAG_GESTURE_BUBBLE);

    /* the last game played first, then all of them A-Z */
    char last[AB_REL_MAX] = "";
    aos_hal_pref_get_str(PREF_LAST, last, sizeof last);
    int li = -1;
    for (int i = 0; i < a->n_games && last[0]; i++)
        if (strcmp(a->games[i].rel, last) == 0) li = i;
    if (li >= 0) add_row(a, list, li, true);
    for (int i = 0; i < a->n_games; i++)
        if (i != li) add_row(a, list, i, false);
}

/* ---- the menu ------------------------------------------------------------- */

static void menu_texts(app_t *a)
{
    lv_label_set_text(a->mlabel[MB_SOUND], a->sound ? _("Sí") : _("No"));
    lv_label_set_text(a->mlabel[MB_PALETTE], _(ab_palette_name(a->palette)));
    lv_label_set_text(a->mlabel[MB_SIZE], a->big ? _("Grande") : _("Nítido"));
    lv_label_set_text(a->mlabel[MB_RESET], a->reset_armed_ms ? _("¿Seguro?") : _("Reiniciar"));
}

static void status(app_t *a, const char *t)
{
    lv_label_set_text(a->mstatus, t ? t : "");
}

static void menu_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    int b = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (a->quitting) return;
    if (b != MB_RESET) a->reset_armed_ms = 0;
    status(a, NULL);

    switch (b) {
    case MB_GO:
        menu_show(a, false);
        return;
    case MB_SAVE:
        status(a, _("Guardando..."));
        ab_run_command(AB_CMD_SAVE_STATE);
        break;
    case MB_LOAD:
        status(a, _("Cargando..."));
        ab_run_command(AB_CMD_LOAD_STATE);
        break;
    case MB_SOUND:
        a->sound = !a->sound;
        aos_hal_pref_set_i32(PREF_SOUND, a->sound);
        sound_apply(a);
        if (a->sound && !a->spk_open) status(a, _("El parlante está ocupado"));
        break;
    case MB_PALETTE:
        a->palette = (a->palette + 1) % AB_PAL_N;
        aos_hal_pref_set_i32(PREF_PALETTE, a->palette);
        ab_pad_look(a->pad, a->palette, a->big);
        break;
    case MB_SIZE:
        a->big = !a->big;
        aos_hal_pref_set_i32(PREF_BIG, a->big);
        ab_pad_look(a->pad, a->palette, a->big);
        break;
    case MB_RESET:
        if (!a->reset_armed_ms || now - a->reset_armed_ms > 4000) {
            a->reset_armed_ms = now ? now : 1;
            status(a, _("Tocá otra vez para reiniciar"));
        } else {
            ab_run_command(AB_CMD_RESET);
            menu_show(a, false);
            return;
        }
        break;
    case MB_QUIT:
        status(a, _("Guardando..."));
        a->quitting = true;
        ab_run_command(AB_CMD_QUIT);
        break;
    default:
        break;
    }
    menu_texts(a);
}

static lv_obj_t *menu_button(app_t *a, int id, int x, int y, int w, int h, uint32_t color)
{
    lv_obj_t *b = lv_obj_create(a->menu);
    lv_obj_remove_style_all(b);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, 16, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x4A4A58), LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_user_data(b, (void *)(intptr_t)id);
    lv_obj_add_event_cb(b, menu_cb, LV_EVENT_CLICKED, a);
    lv_obj_t *l = label(b, "", aos_font_body, C_TEXT);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(l, w - 12);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_center(l);
    a->mbtn[id] = b;
    a->mlabel[id] = l;
    return b;
}

static void build_menu(app_t *a)
{
    lv_obj_t *m = lv_obj_create(a->root);
    a->menu = m;
    lv_obj_remove_style_all(m);
    lv_obj_set_size(m, AOS_SCREEN_W, AOS_SCREEN_H);
    lv_obj_set_style_bg_color(m, lv_color_hex(0x08080C), 0);
    lv_obj_set_style_bg_opa(m, LV_OPA_COVER, 0);
    lv_obj_remove_flag(m, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(m, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *t = label(m, a->games[a->playing].title, aos_font_body, C_DIM);
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_size(t, 280, lv_font_get_line_height(aos_font_body));
    lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 26);

    const int L = 26, W2 = 154, WS = 80, WT = 92, G = 8, H = 60;
    menu_button(a, MB_GO, L, 62, 2 * W2 + G, H, C_MENU_MAIN);
    menu_button(a, MB_SAVE, L, 130, W2, H, C_MENU_BTN);
    menu_button(a, MB_LOAD, L + W2 + G, 130, W2, H, C_MENU_BTN);
    menu_button(a, MB_SOUND, L, 198, WS, H, C_MENU_BTN);
    menu_button(a, MB_SIZE, L + WS + G, 198, WT, H, C_MENU_BTN);
    menu_button(a, MB_PALETTE, L + WS + WT + 2 * G, 198, 2 * W2 - WS - WT - G, H, C_MENU_BTN);
    menu_button(a, MB_RESET, L, 266, W2, H, C_MENU_BTN);
    menu_button(a, MB_QUIT, L + W2 + G, 266, W2, H, 0x4A1C24);
    lv_label_set_text(a->mlabel[MB_GO], _("Seguir"));
    lv_label_set_text(a->mlabel[MB_SAVE], _("Guardar"));
    lv_label_set_text(a->mlabel[MB_LOAD], _("Cargar"));
    lv_label_set_text(a->mlabel[MB_QUIT], _("Salir"));
    /* two lines: what it is, small, and what it is set to */
    static const struct { int id; const char *name; } TWO[] = {
        { MB_SOUND, N_("Sonido") }, { MB_SIZE, N_("Tamaño") }, { MB_PALETTE, N_("Paleta") },
    };
    for (int k = 0; k < 3; k++) {
        lv_obj_t *c = label(a->mbtn[TWO[k].id], _(TWO[k].name), aos_font_small, C_DIM);
        lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_align(c, LV_ALIGN_TOP_MID, 0, 7);
        lv_obj_t *v = a->mlabel[TWO[k].id];
        lv_obj_set_style_text_font(v, aos_font_small, 0);
        lv_obj_set_height(v, lv_font_get_line_height(aos_font_small));
        lv_obj_align(v, LV_ALIGN_BOTTOM_MID, 0, -8);
    }

    a->mstatus = label(m, "", aos_font_small, C_DIM);
    lv_obj_set_width(a->mstatus, 300);
    lv_label_set_long_mode(a->mstatus, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(a->mstatus, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(a->mstatus, LV_ALIGN_TOP_MID, 0, 346);
    menu_texts(a);
}

static void menu_show(app_t *a, bool on)
{
    if (!a->in_game || !a->menu || on == a->menu_open) return;
    a->menu_open = on;
    a->reset_armed_ms = 0;
    if (on) {
        ab_pad_release_all(a->pad);
        ab_run_pause(true);
        status(a, NULL);
        menu_texts(a);
        lv_obj_remove_flag(a->menu, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(a->menu);
    } else {
        lv_obj_add_flag(a->menu, LV_OBJ_FLAG_HIDDEN);
        ab_pad_redraw(a->pad);              /* the pad by LVGL, then the picture */
        ab_run_pause(false);
        a->log_ms = 0;                      /* the pause is not the game's time */
    }
}

static void on_pad_menu(void *user)
{
    menu_show((app_t *)user, true);
}

/* ---- a game ---------------------------------------------------------------- */

static void open_game(app_t *a, int i)
{
    if (a->in_game) return;
    const ab_game_t *g = &a->games[i];
    char path[AB_PATH_MAX], eep[AB_PATH_MAX], fxs[AB_PATH_MAX], st0[AB_PATH_MAX], st1[AB_PATH_MAX];
    snprintf(path, sizeof path, "%s/%s", a->dir, g->rel);
    ab_game_path(a->dir, g, "saves", ".eep", eep, sizeof eep);
    ab_game_path(a->dir, g, "saves", ".fxs", fxs, sizeof fxs);
    ab_game_path(a->dir, g, "states", ".st0", st0, sizeof st0);
    ab_game_path(a->dir, g, "states", ".st1", st1, sizeof st1);

    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log(AB_TAG, "opening %s | internal %u B, psram %u B", path, (unsigned)hi, (unsigned)hp);

    a->pad = ab_pad_create(a->root, on_pad_menu, a);
    if (!a->pad) return;
    a->playing = i;
    a->in_game = true;
    a->error_shown = a->quitting = a->remembered = a->menu_open = false;
    lv_obj_add_flag(a->list_scr, LV_OBJ_FLAG_HIDDEN);
    ab_pad_look(a->pad, a->palette, a->big);
    build_menu(a);
    ab_run_result(&a->result_seq, &(int){0}, &(bool){false});

    sound_apply(a);
    ab_start_t req = {
        .path = path, .pkg = g->pkg, .eep = eep, .fxs = fxs, .st0 = st0, .st1 = st1,
        .sound = a->sound && a->spk_open, .fast_code = a->fast,
    };
    if (!ab_run_start(&req)) aos_hal_log(AB_TAG, "could not start: %s", ab_run_error());

    const char *script = getenv("ARDUBOY_PAD");
    if (script && *script) ab_pad_script(a->pad, script);
    a->log_ms = 0;
}

static void close_game(app_t *a)
{
    if (!a->in_game) return;
    ab_run_stop();
    if (a->spk_open) {
        aos_hal_spk_close();
        a->spk_open = false;
    }
    if (a->menu) lv_obj_delete(a->menu);
    a->menu = NULL;
    ab_pad_destroy(a->pad, true);
    a->pad = NULL;
    a->in_game = false;
    a->menu_open = false;
    a->playing = -1;
    build_list(a);                  /* "Continuar" moves to this game */
}

/* Every few seconds while playing: what the board does, for /api/log. */
static void log_rates(app_t *a)
{
    uint32_t now = (uint32_t)aos_hal_uptime_ms(), drawn = ab_pad_drawn(a->pad);
    ab_stats_t s;
    ab_run_stats(&s);
    if (a->log_ms) {
        uint32_t dt = now - a->log_ms;
        if (dt < 5000) return;
        const ab_stats_t *w = &a->log_was;
        uint32_t steps = s.steps - w->steps, cyc = s.mcycles - w->mcycles;
        uint32_t fi = 0, fp = 0, d = (drawn - a->log_drawn) * 10000 / dt;
        aos_hal_heap_info(&fi, &fp);
        aos_hal_log(AB_TAG, "speed %u%%, %u.%u pictures/s drawn, core 0 busy %u%%, game asleep %u%%, "
                    "%u speaker underruns | internal %u B, psram %u B",
                    (unsigned)((steps * (100000 / AB_STEP_HZ) + dt / 2) / dt), (unsigned)(d / 10), (unsigned)(d % 10),
                    (unsigned)((s.busy_ms - w->busy_ms) * 100 / dt),
                    (unsigned)(cyc ? (uint32_t)((uint64_t)(s.msleep - w->msleep) * 100 / cyc) : 0),
                    (unsigned)(s.underruns - w->underruns), (unsigned)fi, (unsigned)fp);
    }
    a->log_ms = now ? now : 1;
    a->log_drawn = drawn;
    a->log_was = s;
}

static void results(app_t *a)
{
    uint32_t seq;
    int cmd;
    bool ok;
    ab_run_result(&seq, &cmd, &ok);
    if (seq == a->result_seq) return;
    a->result_seq = seq;
    switch (cmd) {
    case AB_CMD_SAVE_STATE:
        status(a, ok ? _("Partida guardada") : _("No se pudo guardar"));
        break;
    case AB_CMD_LOAD_STATE:
        if (ok) menu_show(a, false);
        else status(a, _("No hay nada guardado"));
        break;
    case AB_CMD_QUIT:
        close_game(a);
        break;
    default:
        break;
    }
}

static void tick(lv_timer_t *t)
{
    app_t *a = (app_t *)lv_timer_get_user_data(t);
    int g = aos_ui_take_gesture();
    if (!a->in_game) {
        if (g == AOS_TOUCH_GESTURE_RIGHT) aos_ui_back();
        return;
    }
    ab_run_state_t st = ab_run_state();
    if (a->want_menu) {
        a->want_menu = false;
        if (st == AB_RUN_RUNNING) menu_show(a, !a->menu_open);
        else if (st == AB_RUN_ERROR) {
            close_game(a);
            return;
        }
    }
    results(a);
    if (!a->in_game) return;                /* the quit just finished */

    if (st == AB_RUN_ERROR) {
        if (!a->error_shown) {
            char text[300];
            snprintf(text, sizeof text, "%s\n\n%s", _(ab_run_error()), _("Tocá para volver"));
            ab_pad_message(a->pad, text);
            a->error_shown = true;
            ab_pad_tapped(a->pad);                      /* only taps from now on */
        }
        if (ab_pad_tapped(a->pad)) close_game(a);       /* any tap goes back */
        return;
    }
    if (st != AB_RUN_RUNNING || a->menu_open) return;
    if (!a->remembered) {
        a->remembered = true;               /* "Continuar" only for a game that runs */
        aos_hal_pref_set_str(PREF_LAST, a->games[a->playing].rel);
    }
    ab_pad_tick(a->pad);
    log_rates(a);
}

/* ---- life cycle ------------------------------------------------------------- */

static bool ab_button(aos_app_t *self, void *inst, int action)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a || !a->in_game) return false;    /* the list: the button leaves */
    if (action == AOS_BUTTON_CLICK) {
        a->want_menu = true;
        return true;
    }
    return action != AOS_BUTTON_LONG;       /* a long press: to the clock */
}

static bool ab_back(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a || !a->in_game) return false;
    a->want_menu = true;
    return true;
}

static void ab_hide(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (a && a->in_game && ab_run_state() == AB_RUN_RUNNING) {
        menu_show(a, true);                 /* back to a paused game */
        ab_run_command(AB_CMD_FLUSH);
    }
}

static void *ab_create(aos_app_t *self, lv_obj_t *root)
{
    app_t *a = (app_t *)lv_malloc_zeroed(sizeof(app_t));
    if (!a) return NULL;
    a->self = self;
    a->root = root;
    a->playing = -1;
    lv_obj_set_style_bg_color(root, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);

    int32_t v;
    a->sound = aos_hal_pref_get_i32(PREF_SOUND, &v) ? v != 0 : true;
    a->big = aos_hal_pref_get_i32(PREF_BIG, &v) ? v != 0 : true;
    a->fast = aos_hal_pref_get_i32(PREF_FAST, &v) ? v != 0 : true;
    a->palette = aos_hal_pref_get_i32(PREF_PALETTE, &v) && v >= 0 && v < AB_PAL_N ? (int)v : AB_PAL_OLED;

    const char *sd = aos_hal_path_sd_root();
    a->card = sd != NULL;
    snprintf(a->dir, sizeof a->dir, "%s/arduboy", sd ? sd : "");
    a->games = (ab_game_t *)ab_psram(sizeof(ab_game_t) * AB_GAMES_MAX);
    if (a->card && a->games) {
        char p[AB_PATH_MAX];
        mkdir(a->dir, 0777);
        snprintf(p, sizeof p, "%s/saves", a->dir);
        mkdir(p, 0777);
        snprintf(p, sizeof p, "%s/states", a->dir);
        mkdir(p, 0777);
        a->n_games = ab_scan(a->dir, a->games, AB_GAMES_MAX);
    }
    aos_hal_log(AB_TAG, "%d games in %s", a->n_games, a->dir);
    build_list(a);

    a->timer = lv_timer_create(tick, TICK_MS, a);

    /* ARDUBOY_GAME=<path in the folder>: straight into that game (simulator) */
    const char *want = getenv("ARDUBOY_GAME");
    for (int i = 0; want && i < a->n_games; i++) {
        if (strcmp(a->games[i].rel, want) == 0) {
            open_game(a, i);
            break;
        }
    }
    return a;
}

static void ab_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a) return;
    if (a->timer) lv_timer_delete(a->timer);
    ab_run_stop();                          /* waits; saves where the game was */
    if (a->spk_open) aos_hal_spk_close();
    if (a->root) lv_obj_clean(a->root);
    ab_pad_destroy(a->pad, false);
    free(a->games);
    lv_free(a);
}

/* The launcher icon: a white card of a console, its little screen with a
 * ship and a star of big pixels, the cross and the two buttons. */
static const uint8_t AB_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER,   0,   0, 46, 70, 7,          AIC_C_LIT(0xF4F6F8), 255),
    AIC_GRAD(AIC_C_LIT(0xB9C2CC), AIC_GRAD_VER),
    AIC_INTO,
    AIC_RECT(AIC_TOP_MID,  0,   6, 38, 26, 3,          AIC_C_LIT(0x0A0C10), 255),
    AIC_INTO,
    AIC_RECT(AIC_CENTER,  -9,   0,  3,  9, 0,          AIC_C_LIT(0xE8F4FF), 255),
    AIC_RECT(AIC_CENTER,  -6,   0,  3,  6, 0,          AIC_C_LIT(0xE8F4FF), 255),
    AIC_RECT(AIC_CENTER,  -3,   0,  3,  3, 0,          AIC_C_LIT(0xE8F4FF), 255),
    AIC_RECT(AIC_CENTER,   4,   0,  3,  3, 0,          AIC_C_LIT(0xE8F4FF), 255),
    AIC_RECT(AIC_CENTER,  11,  -6,  3,  3, 0,          AIC_C_LIT(0xE8F4FF), 255),
    AIC_RECT(AIC_CENTER,  11,   5,  3,  6, 0,          AIC_C_LIT(0xE8F4FF), 255),
    AIC_OUT,
    AIC_RECT(AIC_CENTER, -10,  15, 15,  5, 1,          AIC_C_LIT(0x20242A), 255),
    AIC_RECT(AIC_CENTER, -10,  15,  5, 15, 1,          AIC_C_LIT(0x20242A), 255),
    AIC_RECT(AIC_CENTER,   7,  19,  8,  8, AIC_CIRCLE, AIC_C_LIT(0xC8322F), 255),
    AIC_RECT(AIC_CENTER,  15,  11,  8,  8, AIC_CIRCLE, AIC_C_LIT(0xC8322F), 255),
    AIC_OUT,
    AIC_END
};

static bool ab_app_init(aos_app_t *app)
{
    app->desc.id       = "demo.arduboy";
    app->desc.name     = "Arduboy";
    app->desc.icon     = LV_SYMBOL_PLAY;
    app->desc.icon_vec = AOS_ICON_NONE;
    aos_icon_set_ops(app, AB_ICON, sizeof AB_ICON);
    app->desc.color_a  = 0x0F6E7C;
    app->desc.color_b  = 0x062A33;
    app->desc.order    = 177;
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN |
                         AOS_APP_FLAG_NO_SWIPE | AOS_APP_FLAG_LONG_DRAG;

    app->create  = ab_create;
    app->destroy = ab_destroy;
    app->back    = ab_back;
    app->button  = ab_button;
    app->hide    = ab_hide;
    return true;
}

AOS_APP_ENTRY(ab_app_init);
