/*
 * SUDOKU - what the app's files share.
 *
 *   sudoku.c     the entry, the icon, the life cycle
 *   sd_core.c    the engine: solver, techniques, generator (from P4OS, no LVGL)
 *   sd_gen.c     the generator's worker and the stock of ready boards
 *   sd_game.c    a game: placing, notes, undo, hints, the end and its coins
 *   sd_save.c    /data/sudoku: coins, themes, statistics, settings, the game
 *   sd_draw.c    the game screen, one 368x448 canvas painted by hand
 *   sd_ui.c      the screens: menu, levels, game, panels, themes, settings
 *
 * Everything that must outlive the UI lives in the statics declared here:
 * the game (sd_G), the saved data (sd_D). The .so is unloaded when the app
 * closes, so what matters goes to the card as it happens (sd_save.c).
 */
#pragma once

#include "aos_app.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include "sd_core.h"

#include <stdbool.h>
#include <stdint.h>

#define SD_TAG "sudoku"
#define SD_W   368
#define SD_H   448

/* ---- modes ---------------------------------------------------------------- */

enum { SD_M_CLASSIC = 0, SD_M_MINI, SD_M_DIAG, SD_M_KILLER, SD_M_DAILY, SD_MODES };

extern const uint8_t SD_MODE_LEVELS[SD_MODES];
extern const char *const SD_MODE_NAME[SD_MODES];
extern const char *const SD_LEVEL_NAME[SD_LEVELS];
sd_variant_t sd_mode_variant(int mode);

/* ---- the game --------------------------------------------------------------- */

#define SD_UNDO_MAX 1200

typedef struct {
    uint8_t  cell, oldv, newv, more;    /* more: the next entry is the same action */
    uint16_t oldn, newn;
} sd_undo_t;

/* A puzzle as it is kept: the shape is rebuilt from this. */
typedef struct {
    uint8_t n, diag, ncages, level;
    uint8_t cage_of[SD_MAXC];
    uint8_t cage_sum[SD_MAXCAGES];
    uint8_t given[SD_MAXC];
    uint8_t sol[SD_MAXC];
} sd_packed_t;

void sd_pack(const sd_puzzle_t *p, sd_packed_t *out);
void sd_unpack_shape(const sd_packed_t *in, sd_shape_t *s);

typedef struct {
    bool     active;            /* a game in progress (saved, resumable)     */
    bool     won;
    uint8_t  mode, level;
    uint32_t daily;             /* yyyymmdd of a daily challenge, else 0     */
    sd_packed_t puz;
    uint8_t  val[SD_MAXC];      /* given or entered                          */
    uint16_t notes[SD_MAXC];
    uint16_t hint_elim[SD_MAXC];/* candidates the hints already ruled out    */
    uint32_t elapsed_ms;
    uint16_t mistakes, hints;
    bool     assisted;          /* automatic notes were used                 */
    uint16_t nundo, ntop;       /* [0, nundo) done, [nundo, ntop) to redo    */
    sd_undo_t undo[SD_UNDO_MAX];
    int8_t   sel;               /* the selected cell, -1 none                */
    uint8_t  digit;             /* the last digit used: highlighted          */
    bool     notes_mode;
    /* the result, once won */
    uint16_t coins_won;
    uint16_t pay[6];            /* base, no hints, no mistakes, time, no help, streak */
    bool     record;
} sd_game_t;

extern sd_game_t  sd_G;
extern sd_shape_t sd_shape;     /* sd_G.puz unpacked */

/* ---- saved data ------------------------------------------------------------- */

typedef struct {
    uint16_t played, won;
    uint32_t best_s, sum_s;
} sd_stat_t;

typedef struct {
    bool     loaded;
    uint32_t coins, coins_total;
    uint32_t owned;             /* bit per theme                             */
    uint8_t  theme;
    bool     mark_errors, hl_peers, auto_clean, awake;
    sd_stat_t st[SD_MODES][SD_LEVELS];
    uint32_t last_day;          /* days since 1970 of the last game won      */
    uint16_t streak, best_streak;
    uint32_t daily_done;        /* yyyymmdd of the last daily won            */
    uint32_t daily_time_s;
    uint16_t daily_streak;
} sd_data_t;

extern sd_data_t sd_D;

void sd_save_dir(char *out, size_t n);
void sd_data_load(void);
void sd_data_save(void);
bool sd_game_load(void);
void sd_game_save(void);
void sd_game_forget(void);

/* ---- dates ------------------------------------------------------------------- */

bool     sd_today(uint32_t *ymd, int *wday);        /* false: no clock yet */
uint32_t sd_ymd_days(uint32_t ymd);                 /* days since 1970-01-01 */

/* ---- the generator's worker ----------------------------------------------------- */

void sd_gen_start(void);
void sd_gen_stop(void);         /* waits for the worker, writes the stock  */
/* From the UI's timer: the file, the log, and the worker started when there
 * is a board to make and collected when it has returned. */
void sd_gen_pump(void);
/* A board of that mode and level: true and 'out' at once when one is ready
 * in the stock; else false, and it is asked for (sd_gen_poll). */
bool sd_gen_take(int mode, int level, uint32_t daily, sd_packed_t *out);
bool sd_gen_poll(sd_packed_t *out);     /* the one asked for, once ready   */
void sd_gen_cancel(void);               /* the screen stopped waiting      */
int  sd_gen_stocked(void);              /* boards ready, of SD_GEN_SLOTS   */
void sd_daily_pick(uint32_t ymd, int wday, int *mode, int *level);
#define SD_GEN_SLOTS (5 + 2 + 4 + 3)

/* ---- themes ------------------------------------------------------------------ */

typedef struct {
    const char *name;           /* N_()                                      */
    uint16_t    price;
    uint32_t    bg;             /* the screen around the board               */
    uint32_t    board, line, box;           /* cells, thin lines, box lines  */
    uint32_t    given, user, note, err;     /* the digits                    */
    uint32_t    sel, peer, same;            /* the highlights                */
    uint32_t    cage, hint, key, keytext;   /* Killer, hints, the number pad */
    uint32_t    accent, text, dim;          /* the bar and the panels        */
} sd_theme_t;

#define SD_THEMES 6
extern const sd_theme_t SD_THEME[SD_THEMES];
const sd_theme_t *sd_theme(void);

/* ---- the game's rules (sd_game.c) ---------------------------------------------- */

void sd_game_new(int mode, int level, uint32_t daily, const sd_packed_t *p);
void sd_game_restart(void);
void sd_game_input(int digit);          /* a digit on the selection          */
void sd_game_erase(void);
void sd_game_undo(void);
void sd_game_redo(void);
void sd_game_autonotes(void);
/* the next step, from the board as it is; 'cand' gets the candidates it
 * reasoned with (shown in the cells the hint is about) */
bool sd_game_hint(sd_step_t *st, uint16_t *cand);
void sd_game_hint_apply(const sd_step_t *st);
int  sd_game_remaining(int digit);      /* how many of that digit are still to go */
bool sd_game_wrong(int cell);           /* the value there is not the solution's */
void sd_game_tick(uint32_t dt_ms);
uint32_t sd_game_seconds(void);
const char *sd_tech_name(int tech);
void sd_hint_text(const sd_step_t *st, char *out, size_t n);
const char *sd_level_techs(int mode, int level);

/* ---- the game screen's canvas (sd_draw.c) ---------------------------------------- */

/* The layout, in screen pixels. Everything touchable ends above y = 390: the
 * digitiser reports nothing lower (HANDOFF-APPS, "EL TACTIL NO LLEGA HASTA
 * ABAJO"); the strip under the board only shows what is read. */
#define SD_BAR_H     56         /* 0..56: the four buttons                  */
#define SD_BOARD_Y   56         /* 9 x 37 = 333: 56..389                    */
#define SD_INFO_Y    394        /* the line that is only read               */

enum { SD_PAD_NONE = 0, SD_PAD_TOP, SD_PAD_BOTTOM };

typedef struct {
    uint16_t *buf;              /* 368 x 448 RGB565, PSRAM                   */
    int       bx, by, cell, px; /* the board: where, the cell, the side      */
    int       pad;              /* where the number pad is open: SD_PAD_*   */
    int       pad_y, pad_h;
    int       key_w, key_h, key_cols, keys;  /* the pad's keys              */
    /* a hint on show */
    const sd_step_t *hint;
    const uint16_t  *hint_cand;
    int       panel_y0, panel_y1;   /* a panel over the canvas: not drawn    */
} sd_canvas_t;

extern sd_canvas_t sd_C;

void sd_draw_layout(void);              /* from the shape: cell size, pad   */
void sd_draw_all(void);                 /* the whole canvas                 */
/* what is under a touch: a cell (>= 0), a key (SD_HIT_KEY + digit, 0 the
 * eraser), a bar button, or nothing */
enum { SD_HIT_NONE = -1, SD_HIT_KEY = 1000, SD_HIT_BAR = 2000 };
enum { SD_BAR_MENU = 0, SD_BAR_NOTES, SD_BAR_UNDO, SD_BAR_HINT, SD_BAR_N };
int  sd_draw_hit(int x, int y);
void sd_draw_open_pad(void);            /* on the half away from the selection */
/* the theme's swatch board, for the themes screen */
void sd_draw_swatch(uint16_t *buf, int w, int h, int theme);

/* ---- the screens (sd_ui.c) -------------------------------------------------------- */

void sd_ui_create(lv_obj_t *root, aos_app_t *self);
void sd_ui_destroy(void);
bool sd_ui_back(void);
void sd_ui_show(void);
void sd_ui_hide(void);
void sd_ui_toast(const char *msg);
void sd_ui_won(void);
void sd_ui_board_changed(void);         /* the game redraws the canvas      */
