/*
 * AmoledOS - NES: what nes.c (life cycle, the library) and na_pad.c (the
 * game screen) share. LVGL's side only; the worker's is na_port.h.
 */
#ifndef NA_APP_H
#define NA_APP_H

#include "aos_app.h"
#include "lvgl.h"
#include "aos_cross.h"
#include "aos_padview.h"
#include "na_port.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NA_TICK_MS      8           /* the frame timer: polls the pad, blits */
#define NA_NAME_MAX     96          /* a game's file name */

typedef enum {
    NA_MODE_LIBRARY = 0,
    NA_MODE_GAME,
    NA_MODE_MENU,
} na_mode_t;

/* What a finger holds, from the moment it lands until it lifts. */
enum {
    NA_OWN_NONE = -1,
    NA_OWN_DPAD = 0,
    NA_OWN_AB,              /* the A/B side: follows the finger between them */
    NA_OWN_SELECT,
    NA_OWN_START,
    NA_OWN_MENU,
};

#define NA_PAD_PARTS    8   /* the lit parts: 4 arrows, B, A, SELECT, START */

typedef struct {
    aos_app_t  *self;
    lv_obj_t   *root;
    lv_timer_t *timer;
    na_mode_t   mode;
    bool        want_exit;

    /* the library */
    lv_obj_t   *lib, *list, *empty, *lib_foot;
    lv_obj_t   *rows[160];
    int         n_rows;
    char       *games;              /* n_games names of NA_NAME_MAX, PSRAM */
    int         n_games;

    /* the game screen */
    lv_obj_t   *game;
    lv_obj_t   *canvas;             /* the simulator's way to see a frame */
    uint16_t   *cv;
    lv_obj_t   *touch;
    lv_obj_t   *msg;                /* loading, errors, over the picture */
    lv_obj_t   *status;             /* a line under the pad, to read only */
    int         view;               /* AOS_PADVIEW_*, the setting */
    lv_obj_t   *pad;                /* the drawn pad, built again with the view */
    lv_obj_t   *part[NA_PAD_PARTS];
    bool        part_lit[NA_PAD_PARTS];
    lv_obj_t   *menu;
    lv_obj_t   *menu_load, *menu_sound, *menu_view;
    char        playing[NA_NAME_MAX];
    char        state_path[192];
    bool        running;
    bool        shown_any;
    bool        exit_on_tap;
    bool        multi;
    bool        sound_on;           /* the setting */
    bool        spk_open;           /* the speaker, as the app opened it */
    bool        spk_closing;        /* waiting for the worker to go quiet */
    bool        cmd_pending;
    na_cmd_t    cmd;
    uint32_t    status_until;

    /* fingers: what each slot of aos_touch_points() holds */
    uint8_t     fid[2];
    int         fown[2];
    uint8_t     fbits[2];           /* what each finger presses now, the cross aside */
    float       fx[2], fy[2];       /* where it is */
    aos_cross_t cross;
    uint8_t     sent;               /* the bits the console was last given */
    uint32_t    bit_ms[8];          /* when each bit went down */
    int         single_owner;       /* one finger through LVGL (fallback) */

    /* the log */
    uint32_t    log_ms, log_emu, log_drawn, log_busy, blits, log_blits;
} app_t;

/* nes.c */
void na_library_show(app_t *a);
void na_library_hide(app_t *a);
void na_game_path(char *out, size_t len, const char *sub, const char *file, const char *ext);
bool na_file_exists(const char *path);

/* na_pad.c */
void na_play_start(app_t *a, const char *file);
void na_play_stop(app_t *a);
void na_play_frame(app_t *a);
void na_play_menu_toggle(app_t *a);

#endif
