/*
 * AmoledOS - Arduboy: what the app's files share.
 *
 *   arduboy.c   the app (LVGL's task): the list of games, the menu, life cycle
 *   ab_pad.c    the game's screen (LVGL's task): the picture, the pad
 *   ab_run.c    the machine in the worker (core 0): pacing, sound, saves
 *   ab_files.c  the games on the card and what each needs to run
 *   ab_zip.c    reading .arduboy packages (zip)
 *   ab_avr.c    the machine: CPU, peripherals, display. No watch in it
 *
 * The two tasks talk through plain memory: three slots for the display, the
 * pad's bits and a mask of pending commands.
 */
#pragma once

#include "lvgl.h"
#include "ab_avr.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AB_TAG          "arduboy"
#define AB_PATH_MAX     320
#define AB_REL_MAX      160
#define AB_NAME_MAX     64
#define AB_KEY_MAX      96
#define AB_GAMES_MAX    200             /* rows are LVGL objects: a cap */

/* ---- the card (ab_files.c, ab_zip.c) ---- */

typedef struct {
    char rel[AB_REL_MAX];               /* the .hex or .arduboy, from the folder  */
    char title[AB_NAME_MAX];
    bool pkg;                           /* an .arduboy package                    */
} ab_game_t;

/* What a game needs to run. The FX data has its save area behind it, both
 * padded as in the chip. All of it in PSRAM; ab_image_free() lets it go. */
typedef struct {
    char    *hex;
    size_t   hex_len;
    uint8_t *fx;
    uint32_t fx_len, fx_save_off;
} ab_image_t;

void *ab_psram(size_t n);

/* The games in 'root' and one folder down, A-Z; returns how many. */
int  ab_scan(const char *root, ab_game_t *out, int max);
/* <root>/<sub>/<the game's name for files><ext> */
void ab_game_path(const char *root, const ab_game_t *g, const char *sub, const char *ext, char *out, size_t n);
/* From the worker. false: 'err' is a Spanish key for _(). */
bool ab_image_load(const char *path, bool pkg, const char *fxs, ab_image_t *im, const char **err);
void ab_image_free(ab_image_t *im);
/* A whole file, written beside and renamed: an old one is never left half
 * written over. */
bool ab_file_write(const char *path, const void *p, size_t n);
uint8_t *ab_file_read(const char *path, size_t *n);

typedef struct {
    char     name[128];
    uint32_t method, csize, usize, local;
} ab_zent_t;
int  ab_zip_list(const char *path, ab_zent_t *out, int max);
/* An entry, inflated into 'to' (its usize bytes). */
bool ab_zip_read(const char *path, const ab_zent_t *e, uint8_t *to);

/* ---- the machine in the worker (ab_run.c) ---- */

typedef enum { AB_RUN_IDLE = 0, AB_RUN_LOADING, AB_RUN_RUNNING, AB_RUN_ERROR, AB_RUN_DONE } ab_run_state_t;

typedef struct {
    const char *path;           /* the game                                    */
    bool        pkg;
    const char *eep, *fxs;      /* its EEPROM and its save area in the FX flash */
    const char *st0, *st1;      /* where it was left; the menu's quick save     */
    bool        sound;
    bool        fast_code;      /* the interpreter's loop in internal RAM       */
} ab_start_t;

/* Commands, a bit each: two asked in a row are both done, in this order. */
enum {
    AB_CMD_FLUSH      = 1 << 0,     /* the saves, if they changed            */
    AB_CMD_SAVE_STATE = 1 << 1,
    AB_CMD_LOAD_STATE = 1 << 2,
    AB_CMD_RESET      = 1 << 3,
    AB_CMD_QUIT       = 1 << 4,     /* save everything, then AB_RUN_DONE     */
};

bool        ab_run_start(const ab_start_t *req);
void        ab_run_stop(void);              /* waits; saves what it can      */
ab_run_state_t ab_run_state(void);
const char *ab_run_error(void);             /* a Spanish key for _()         */
void        ab_run_buttons(uint8_t bits);   /* AB_BTN_* held now             */
void        ab_run_pause(bool on);
void        ab_run_sound(bool on);          /* the speaker is the app's to open */
void        ab_run_command(int cmd);
/* The last command that finished: 'seq' moves on with each one. */
void        ab_run_result(uint32_t *seq, int *cmd, bool *ok);
/* The newest display since the last call, or NULL; the app's until done(). */
ab_screen_t *ab_run_screen(void);
void        ab_run_screen_done(void);

/* For the log, all since the start: sixtieths of a second emulated, the
 * worker's busy time, the machine's cycles and those asleep, and times the
 * speaker ran dry. */
typedef struct {
    uint32_t steps, busy_ms, underruns;
    uint32_t mcycles, msleep;               /* in 1/1024 of a million        */
} ab_stats_t;
void        ab_run_stats(ab_stats_t *s);
#define AB_STEP_HZ      60
#define AB_SPK_RATE     16000

/* ---- the game's screen (ab_pad.c) ---- */

enum { AB_PAL_OLED, AB_PAL_BW, AB_PAL_AMBER, AB_PAL_GREEN, AB_PAL_GB, AB_PAL_BLUE, AB_PAL_PAPER, AB_PAL_N };
const char *ab_palette_name(int p);         /* a Spanish key for _()         */

typedef struct ab_pad ab_pad_t;

ab_pad_t *ab_pad_create(lv_obj_t *parent, void (*on_menu)(void *), void *user);
/* delete_objs false when the app's root was already cleaned */
void  ab_pad_destroy(ab_pad_t *p, bool delete_objs);
/* The palette, and the picture at 2.5x or at 2x. */
void  ab_pad_look(ab_pad_t *p, int palette, bool big);
/* Every tick while a game runs: the fingers, then the newest picture. */
void  ab_pad_tick(ab_pad_t *p);
void  ab_pad_release_all(ab_pad_t *p);
/* After something LVGL drew over the picture went away: the picture again. */
void  ab_pad_redraw(ab_pad_t *p);
void  ab_pad_message(ab_pad_t *p, const char *text);
bool  ab_pad_tapped(ab_pad_t *p);           /* a finger landed since the last call */
uint32_t ab_pad_drawn(const ab_pad_t *p);   /* pictures sent to the panel    */
/* Scripted buttons for the simulator: ARDUBOY_PAD="ms:buttons,...". */
void  ab_pad_script(ab_pad_t *p, const char *script);
