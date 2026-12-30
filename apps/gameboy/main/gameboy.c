/*
 * AmoledOS - Game Boy.
 *
 * A Game Boy and Game Boy Color emulator as an app of the card: gnuboy
 * (core/, GPL-2.0, from P4OS's Emulador) in the app's worker on core 0
 * (gb_run.c), the picture doubled to 320x288 at the top of the screen and a
 * pad below it (gb_pad.c). This file is the rest: the list of games, the
 * menu, the settings and the life cycle.
 *
 * The games are the user's own, on the card: the app brings none and
 * downloads none.
 *
 *     <card>/gb/                   the games, .gb .gbc (.cgb)
 *     <card>/gb/saves/<name>.sav   battery saves, the .sav other emulators use
 *     <card>/gb/states/<name>.st0  where the game was left, written on the way out
 *     <card>/gb/states/<name>.st1  the menu's quick save
 *
 * The side button (or a tap on the picture, or SELECT+START held) opens the
 * menu: go on, quick save and load, sound, palette, reset, leave.
 */
#include "gb_app.h"
#include "aos_padview.h"
#include "core/gbx.h"

#include "aos_app.h"
#include "aos_hal.h"
#include "aos_ui.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_gesture.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define TICK_MS         8
#define MAX_GAMES       150         /* rows are LVGL objects: a cap */
#define DIR_MAX_GB      80          /* <card>/gb: the card's root is short */
#define PATH_MAX_GB     256
#define NAME_MAX_GB     96

#define C_BG            0x000000
#define C_ROW           0x16161C
#define C_ROW_LAST      0x1E2A1A
#define C_TEXT          0xF0F0F4
#define C_DIM           0x8E8E98
#define C_GB            0x8BAC0F    /* the first Game Boy's green */
#define C_GBC           0x7A4FD0
#define C_MENU_BTN      0x24242C
#define C_MENU_MAIN     0x2E5A1C

/* preferences, in <card>/data/gameboy.prefs */
#define PREF_SOUND      "gb_sound"
#define PREF_PALETTE    "gb_pal"
#define PREF_LAST       "gb_last"
#define PREF_VIEW       "gb_view"

typedef struct {
    char name[NAME_MAX_GB];         /* the file's name, extension included */
    bool color;                     /* .gbc / .cgb */
} game_t;

enum { MB_GO, MB_SAVE, MB_LOAD, MB_SOUND, MB_PALETTE, MB_VIEW, MB_RESET, MB_QUIT, MB_N };

typedef struct {
    aos_app_t  *self;
    lv_obj_t   *root;
    lv_timer_t *timer;

    /* the list */
    lv_obj_t   *list_scr;
    game_t     *games;
    int         n_games;
    char        dir[DIR_MAX_GB];    /* <card>/gb */
    bool        card;

    /* the game */
    gp_t       *pad;
    int         playing;            /* index into games, -1 none */
    bool        in_game;
    bool        error_shown;
    bool        quitting;
    bool        remembered;         /* PREF_LAST says this game: it started */
    char        title[NAME_MAX_GB];

    /* the menu */
    lv_obj_t   *menu;
    lv_obj_t   *mbtn[MB_N];
    lv_obj_t   *mlabel[MB_N];
    lv_obj_t   *mcaption[MB_N];     /* Sonido and Paleta: the name above the value */
    lv_obj_t   *mstatus;
    bool        menu_open;
    uint32_t    reset_armed_ms;
    uint32_t    result_seq;

    bool        sound;              /* the setting */
    bool        spk_open;
    int         palette;
    int         view;               /* AOS_PADVIEW_* */

    bool        want_menu;          /* from the button's task */
    uint32_t    log_ms, log_emulated, log_drawn, log_busy;
} app_t;

static const char *const PALETTE_NAMES[GBX_PAL_N] = {
    N_("Color"), N_("Verde"), N_("Gris"), N_("Pocket"),
};

static const char *const VIEW_NAMES[AOS_PADVIEW_N] = {
    N_("Normal"), N_("Pantalla chica"), N_("Controles encima"),
};

static void open_game(app_t *a, int index);
static void close_game(app_t *a);
static void menu_show(app_t *a, bool on);

/* ---- small things -------------------------------------------------------- */

static lv_obj_t *label(lv_obj_t *parent, const char *t, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, t);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    return l;
}

static bool has_ext(const char *name, bool *color)
{
    const char *dot = strrchr(name, '.');
    if (!dot) return false;
    if (strcasecmp(dot, ".gb") == 0) { *color = false; return true; }
    if (strcasecmp(dot, ".gbc") == 0 || strcasecmp(dot, ".cgb") == 0) { *color = true; return true; }
    return false;
}

/* "Tetris DX.gbc" -> "Tetris DX" */
static void base_name(const char *file, char *out, size_t n)
{
    snprintf(out, n, "%s", file);
    char *dot = strrchr(out, '.');
    if (dot && dot != out) *dot = '\0';
}

static void game_path(app_t *a, int i, const char *sub, const char *ext, char *out, size_t n)
{
    if (!sub) {
        snprintf(out, n, "%s/%s", a->dir, a->games[i].name);
        return;
    }
    char base[NAME_MAX_GB];
    base_name(a->games[i].name, base, sizeof base);
    snprintf(out, n, "%s/%s/%s%s", a->dir, sub, base, ext);
}

static void make_dirs(app_t *a)
{
    char p[PATH_MAX_GB];
    mkdir(a->dir, 0777);
    snprintf(p, sizeof p, "%s/saves", a->dir);
    mkdir(p, 0777);
    snprintf(p, sizeof p, "%s/states", a->dir);
    mkdir(p, 0777);
}

static int cmp_games(const void *x, const void *y)
{
    return strcasecmp(((const game_t *)x)->name, ((const game_t *)y)->name);
}

static void scan(app_t *a)
{
    a->n_games = 0;
    DIR *d = opendir(a->dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL && a->n_games < MAX_GAMES) {
        bool color;
        if (e->d_name[0] == '.' || !has_ext(e->d_name, &color)) continue;
        size_t len = strlen(e->d_name);
        if (len >= NAME_MAX_GB) continue;       /* the paths would not fit */
        game_t *g = &a->games[a->n_games++];
        memcpy(g->name, e->d_name, len + 1);
        g->color = color;
    }
    closedir(d);
    qsort(a->games, (size_t)a->n_games, sizeof(game_t), cmp_games);
}

/* ---- the speaker ---------------------------------------------------------- */

static void sound_apply(app_t *a)
{
    if (a->sound && !a->spk_open) {
        a->spk_open = aos_hal_spk_open(GBX_SAMPLE_RATE);
        if (!a->spk_open) aos_hal_log("gameboy", "no speaker: playing silent");
    } else if (!a->sound && a->spk_open) {
        gr_sound(false);
        aos_hal_spk_close();
        a->spk_open = false;
    }
    gr_sound(a->sound && a->spk_open);
}

/* ---- the list ------------------------------------------------------------- */

static void row_cb(lv_event_t *e)
{
    app_t *a = (app_t *)lv_event_get_user_data(e);
    lv_obj_t *row = lv_event_get_current_target(e);
    int i = (int)(intptr_t)lv_obj_get_user_data(row);
    if (i >= 0 && i < a->n_games) open_game(a, i);
}

static lv_obj_t *add_row(app_t *a, lv_obj_t *list, int i, bool last)
{
    const game_t *g = &a->games[i];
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

    lv_obj_t *chip = lv_obj_create(row);
    lv_obj_remove_style_all(chip);
    lv_obj_set_size(chip, 46, 26);
    lv_obj_set_style_radius(chip, 8, 0);
    lv_obj_set_style_bg_color(chip, lv_color_hex(g->color ? C_GBC : C_GB), 0);
    lv_obj_set_style_bg_opa(chip, LV_OPA_COVER, 0);
    lv_obj_remove_flag(chip, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(chip, LV_ALIGN_LEFT_MID, 12, 0);
    lv_obj_t *cl = label(chip, g->color ? "GBC" : "GB", aos_font_small, 0x101010);
    lv_obj_center(cl);

    char base[NAME_MAX_GB];
    base_name(g->name, base, sizeof base);
    lv_obj_t *l = label(row, base, aos_font_body, C_TEXT);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(l, 316 - 74 - 12);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    if (last) {
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 70, -11);
        lv_obj_t *s = label(row, _("Continuar"), aos_font_small, C_GB);
        lv_obj_remove_flag(s, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_align(s, LV_ALIGN_LEFT_MID, 70, 15);
    } else {
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 70, 0);
    }
    return row;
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

    lv_obj_t *t = label(s, "Game Boy", aos_font_title, C_TEXT);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 22);

    if (!a->card || a->n_games == 0) {
        lv_obj_t *m = lv_label_create(s);
        char text[400];
        if (!a->card) {
            snprintf(text, sizeof text, "%s", _("No hay tarjeta"));
        } else {
            snprintf(text, sizeof text, "%s\n\n%s\n%s\n\n%s", _("No hay juegos"),
                     _("Copiá archivos .gb o .gbc a la carpeta"), a->dir,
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
    char last[NAME_MAX_GB] = "";
    aos_hal_pref_get_str(PREF_LAST, last, sizeof last);
    int li = -1;
    for (int i = 0; i < a->n_games && last[0]; i++) {
        if (strcmp(a->games[i].name, last) == 0) li = i;
    }
    if (li >= 0) add_row(a, list, li, true);
    for (int i = 0; i < a->n_games; i++) {
        if (i != li) add_row(a, list, i, false);
    }
}

/* ---- the menu ------------------------------------------------------------- */

static void menu_texts(app_t *a)
{
    lv_label_set_text(a->mlabel[MB_SOUND], a->sound ? _("Sí") : _("No"));
    lv_label_set_text(a->mlabel[MB_PALETTE], _(PALETTE_NAMES[a->palette]));
    lv_label_set_text(a->mlabel[MB_VIEW], _(VIEW_NAMES[a->view]));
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
    if (b != MB_RESET) a->reset_armed_ms = 0;

    switch (b) {
    case MB_GO:
        menu_show(a, false);
        return;
    case MB_SAVE:
        status(a, _("Guardando..."));
        gr_command(GR_CMD_SAVE_STATE);
        break;
    case MB_LOAD:
        status(a, _("Cargando..."));
        gr_command(GR_CMD_LOAD_STATE);
        break;
    case MB_SOUND:
        a->sound = !a->sound;
        aos_hal_pref_set_i32(PREF_SOUND, a->sound);
        sound_apply(a);
        status(a, a->sound && !a->spk_open ? _("El parlante está ocupado") : NULL);
        break;
    case MB_PALETTE:
        a->palette = (a->palette + 1) % GBX_PAL_N;
        aos_hal_pref_set_i32(PREF_PALETTE, a->palette);
        gr_set_palette(a->palette);
        gr_command(GR_CMD_PALETTE);
        if (gr_kind() == GBX_KIND_COLOR) status(a, _("Este juego es solo de color"));
        else if (gr_kind() == GBX_KIND_BOTH) status(a, _("Para este juego vale al volver a abrirlo"));
        else status(a, NULL);
        break;
    case MB_VIEW:
        a->view = (a->view + 1) % AOS_PADVIEW_N;
        aos_hal_pref_set_i32(PREF_VIEW, a->view);
        gp_set_view(a->pad, a->view);
        status(a, NULL);
        break;
    case MB_RESET:
        if (!a->reset_armed_ms || now - a->reset_armed_ms > 4000) {
            a->reset_armed_ms = now ? now : 1;
            status(a, _("Tocá otra vez para reiniciar"));
        } else {
            a->reset_armed_ms = 0;
            gr_command(GR_CMD_RESET);
            menu_texts(a);
            menu_show(a, false);
            return;
        }
        break;
    case MB_QUIT:
        status(a, _("Guardando..."));
        a->quitting = true;
        gr_command(GR_CMD_QUIT);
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

    lv_obj_t *t = label(m, a->title, aos_font_body, C_DIM);
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(t, 300);
    lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 28);

    const int L = 26, W2 = 154, G = 8, H = 50;
    menu_button(a, MB_GO, L, 52, 2 * W2 + G, H, C_MENU_MAIN);
    lv_label_set_text(a->mlabel[MB_GO], _("Seguir"));

    lv_obj_t *q = label(m, _("Guardado rápido"), aos_font_small, C_DIM);
    lv_obj_set_pos(q, L + 6, 108);
    menu_button(a, MB_SAVE, L, 128, W2, H, C_MENU_BTN);
    menu_button(a, MB_LOAD, L + W2 + G, 128, W2, H, C_MENU_BTN);
    lv_label_set_text(a->mlabel[MB_SAVE], _("Guardar"));
    lv_label_set_text(a->mlabel[MB_LOAD], _("Cargar"));

    menu_button(a, MB_SOUND, L, 184, W2, H, C_MENU_BTN);
    menu_button(a, MB_PALETTE, L + W2 + G, 184, W2, H, C_MENU_BTN);
    /* two lines: what it is, small, and what it is set to */
    menu_button(a, MB_VIEW, L, 240, 2 * W2 + G, H, C_MENU_BTN);
    static const char *const caption[3] = { N_("Sonido"), N_("Paleta"), N_("Vista") };
    static const int captioned[3] = { MB_SOUND, MB_PALETTE, MB_VIEW };
    for (int k = 0; k < 3; k++) {
        int id = captioned[k];
        lv_obj_t *c = label(a->mbtn[id], _(caption[k]), aos_font_small, C_DIM);
        lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_align(c, LV_ALIGN_TOP_MID, 0, 3);
        lv_obj_align(a->mlabel[id], LV_ALIGN_BOTTOM_MID, 0, -4);
        a->mcaption[id] = c;
    }
    menu_button(a, MB_RESET, L, 296, W2, H, C_MENU_BTN);
    menu_button(a, MB_QUIT, L + W2 + G, 296, W2, H, 0x4A1C24);
    lv_label_set_text(a->mlabel[MB_QUIT], _("Salir"));

    a->mstatus = label(m, "", aos_font_small, C_DIM);
    lv_obj_set_width(a->mstatus, 316);
    lv_label_set_long_mode(a->mstatus, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(a->mstatus, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(a->mstatus, LV_ALIGN_TOP_MID, 0, 356);
    menu_texts(a);
}

static void menu_show(app_t *a, bool on)
{
    if (!a->in_game || !a->menu || on == a->menu_open) return;
    a->menu_open = on;
    a->reset_armed_ms = 0;
    if (on) {
        gp_release_all(a->pad);
        gr_pause(true);
        status(a, gr_describe());
        menu_texts(a);
        lv_obj_remove_flag(a->menu, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(a->menu);
    } else {
        lv_obj_add_flag(a->menu, LV_OBJ_FLAG_HIDDEN);
        gp_redraw(a->pad);                  /* the pad by LVGL, then the picture */
        gr_pause(false);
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
    char rom[PATH_MAX_GB + NAME_MAX_GB], sav[PATH_MAX_GB + NAME_MAX_GB];
    char st0[PATH_MAX_GB + NAME_MAX_GB], st1[PATH_MAX_GB + NAME_MAX_GB];
    game_path(a, i, NULL, NULL, rom, sizeof rom);
    game_path(a, i, "saves", ".sav", sav, sizeof sav);
    game_path(a, i, "states", ".st0", st0, sizeof st0);
    game_path(a, i, "states", ".st1", st1, sizeof st1);
    make_dirs(a);
    base_name(a->games[i].name, a->title, sizeof a->title);

    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log("gameboy", "opening %s | internal %u B, psram %u B", rom, (unsigned)hi, (unsigned)hp);

    a->playing = i;
    a->in_game = true;
    a->error_shown = false;
    a->quitting = false;
    a->remembered = false;
    a->menu_open = false;
    lv_obj_add_flag(a->list_scr, LV_OBJ_FLAG_HIDDEN);
    a->pad = gp_create(a->root, a->view, on_pad_menu, a);
    build_menu(a);
    gr_result(&a->result_seq, &(int){0}, &(bool){false});

    sound_apply(a);
    gr_start_t req = {
        .rom = rom, .sav = sav, .auto_state = st0,
        .palette = a->palette, .sound = a->sound && a->spk_open, .resume = true,
    };
    if (!gr_start(&req, st1)) {
        aos_hal_log("gameboy", "could not start: %s", gr_error());
    }
    sound_apply(a);

    const char *script = getenv("GAMEBOY_PAD");
    if (script && *script && a->pad) gp_script(a->pad, script);
    a->log_ms = 0;
}

static void close_game(app_t *a)
{
    if (!a->in_game) return;
    gr_stop();
    if (a->spk_open) {
        aos_hal_spk_close();
        a->spk_open = false;
    }
    if (a->menu) lv_obj_delete(a->menu);
    a->menu = NULL;
    gp_destroy(a->pad, true);
    a->pad = NULL;
    a->in_game = false;
    a->menu_open = false;
    a->playing = -1;
    build_list(a);                  /* "Continuar" moves to this game */
}

static void show_error(app_t *a)
{
    char text[300];
    snprintf(text, sizeof text, "%s\n\n%s\n\n%s", _("No se pudo abrir el juego"),
             gr_error()[0] ? _(gr_error()) : "", _("Tocá para volver"));
    gp_message(a->pad, text);
    a->error_shown = true;
}

/* Every few seconds while playing: what the board does, for /api/log. */
static void log_rates(app_t *a)
{
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    uint32_t em, dr, busy, under;
    gr_counters(&em, &dr, &busy, &under);
    if (!a->log_ms) {
        a->log_ms = now;
        a->log_emulated = em;
        a->log_drawn = dr;
        a->log_busy = busy;
        return;
    }
    uint32_t dt = now - a->log_ms;
    if (dt < 5000) return;
    uint32_t e = em - a->log_emulated, d = dr - a->log_drawn, b = busy - a->log_busy;
    uint32_t fi = 0, fp = 0;
    aos_hal_heap_info(&fi, &fp);
    aos_hal_log("gameboy", "%u.%u fps emulated, %u.%u drawn, %u ms a frame, worker %u%% busy, "
                "%u speaker underruns | internal %u B, psram %u B",
                (unsigned)(e * 10000 / dt / 10), (unsigned)(e * 10000 / dt % 10),
                (unsigned)(d * 10000 / dt / 10), (unsigned)(d * 10000 / dt % 10),
                (unsigned)(e ? b / e : 0), (unsigned)(b * 100 / dt), (unsigned)under,
                (unsigned)fi, (unsigned)fp);
    a->log_ms = now;
    a->log_emulated = em;
    a->log_drawn = dr;
    a->log_busy = busy;
}

static void results(app_t *a)
{
    uint32_t seq;
    int cmd;
    bool ok;
    gr_result(&seq, &cmd, &ok);
    if (seq == a->result_seq) return;
    a->result_seq = seq;
    switch (cmd) {
    case GR_CMD_SAVE_STATE:
        status(a, ok ? _("Partida guardada") : _("No se pudo guardar"));
        break;
    case GR_CMD_LOAD_STATE:
        if (ok) menu_show(a, false);
        else status(a, _("No hay nada guardado"));
        break;
    case GR_CMD_QUIT:
        a->quitting = false;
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
    if (a->want_menu) {
        a->want_menu = false;
        if (gr_state() == GR_RUNNING) menu_show(a, !a->menu_open);
    }
    results(a);
    if (!a->in_game) return;            /* the quit just finished */

    gr_state_t st = gr_state();
    if (st == GR_ERROR) {
        if (!a->error_shown) {
            show_error(a);
            gp_tapped(a->pad);                      /* only taps from now on */
        }
        if (gp_tapped(a->pad)) close_game(a);       /* any tap goes back */
        return;
    }
    if (st != GR_RUNNING || a->menu_open) return;
    if (!a->remembered) {
        a->remembered = true;               /* "Continuar" only for a game that runs */
        aos_hal_pref_set_str(PREF_LAST, a->games[a->playing].name);
    }
    gp_tick(a->pad);
    log_rates(a);
}

/* ---- life cycle ------------------------------------------------------------- */

static bool gb_button(aos_app_t *self, void *inst, int action)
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

static bool gb_back(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a || !a->in_game) return false;
    a->want_menu = true;
    return true;
}

static void gb_hide(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a || !a->in_game) return;
    if (gr_state() == GR_RUNNING) {
        menu_show(a, true);                 /* back to a paused game */
        gr_command(GR_CMD_FLUSH);
    }
}

static void *gb_create(aos_app_t *self, lv_obj_t *root)
{
    app_t *a = (app_t *)lv_malloc_zeroed(sizeof(app_t));
    if (!a) return NULL;
    a->self = self;
    a->root = root;
    a->playing = -1;
    lv_obj_set_style_bg_color(root, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);

    int32_t v = 1;
    a->sound = aos_hal_pref_get_i32(PREF_SOUND, &v) ? v != 0 : true;
    v = GBX_PAL_AUTO;
    int32_t view = AOS_PADVIEW_NORMAL;
    aos_hal_pref_get_i32(PREF_VIEW, &view);
    a->view = view > 0 && view < AOS_PADVIEW_N ? (int)view : AOS_PADVIEW_NORMAL;
    aos_hal_pref_get_i32(PREF_PALETTE, &v);
    a->palette = v >= 0 && v < GBX_PAL_N ? (int)v : GBX_PAL_AUTO;

    const char *sd = aos_hal_path_sd_root();
    a->card = sd != NULL;
    snprintf(a->dir, sizeof a->dir, "%s/gb", sd ? sd : "");
    a->games = (game_t *)malloc(sizeof(game_t) * MAX_GAMES);
    if (a->card && a->games) {
        make_dirs(a);
        scan(a);
    }
    aos_hal_log("gameboy", "%d games in %s", a->n_games, a->dir);
    build_list(a);

    a->timer = lv_timer_create(tick, TICK_MS, a);

    /* GAMEBOY_ROM=<file name>: straight into that game (simulator) */
    const char *want = getenv("GAMEBOY_ROM");
    if (want && *want) {
        for (int i = 0; i < a->n_games; i++) {
            if (strcmp(a->games[i].name, want) == 0) open_game(a, i);
        }
    }
    return a;
}

static void gb_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a) return;
    if (a->timer) lv_timer_delete(a->timer);
    a->timer = NULL;
    gr_stop();                              /* waits; saves where the game was */
    if (a->spk_open) aos_hal_spk_close();
    if (a->root) lv_obj_clean(a->root);
    gp_destroy(a->pad, false);
    free(a->games);
    lv_free(a);
}

/* The launcher icon: a Game Boy, cream body, green screen, the cross and
 * the two magenta buttons. */
static const uint8_t GB_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER,   0,   2, 50, 70, 8,          AIC_C_LIT(0xD8D4CA), 255),
    AIC_GRAD(AIC_C_LIT(0xA8A49A), AIC_GRAD_VER),
    AIC_INTO,
    AIC_RECT(AIC_TOP_MID,  0,   6, 40, 30, 4,          AIC_C_LIT(0x4C4C5A), 255),
    AIC_INTO,
    AIC_RECT(AIC_CENTER,   0,   0, 28, 22, 1,          AIC_C_LIT(0x9BBC0F), 255),
    AIC_GRAD(AIC_C_LIT(0x306230), AIC_GRAD_VER),
    AIC_OUT,
    AIC_RECT(AIC_CENTER, -12,  14, 14,  4, 1,          AIC_C_LIT(0x26262C), 255),
    AIC_RECT(AIC_CENTER, -12,  14,  4, 14, 1,          AIC_C_LIT(0x26262C), 255),
    AIC_RECT(AIC_CENTER,   8,  17,  8,  8, AIC_CIRCLE, AIC_C_LIT(0x9C1D58), 255),
    AIC_RECT(AIC_CENTER,  17,  12,  8,  8, AIC_CIRCLE, AIC_C_LIT(0x9C1D58), 255),
    AIC_OUT,
    AIC_END
};

static bool gb_init(aos_app_t *app)
{
    app->desc.id       = "demo.gameboy";
    app->desc.name     = "Game Boy";
    app->desc.icon     = LV_SYMBOL_PLAY;
    app->desc.icon_vec = AOS_ICON_NONE;
    aos_icon_set_ops(app, GB_ICON, sizeof GB_ICON);
    app->desc.color_a  = 0x2E4A1A;
    app->desc.color_b  = 0x0C1408;
    app->desc.order    = 177;
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN |
                         AOS_APP_FLAG_NO_SWIPE | AOS_APP_FLAG_LONG_DRAG;

    app->create  = gb_create;
    app->destroy = gb_destroy;
    app->back    = gb_back;
    app->button  = gb_button;
    app->hide    = gb_hide;
    return true;
}

AOS_APP_ENTRY(gb_init);
