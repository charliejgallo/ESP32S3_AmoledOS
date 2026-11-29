/*
 * VITRAL - what the app's files share
 *
 *   vt_game.c   the rules, from P4OS as they were (no LVGL)
 *   vt_gfx.c    glass, lead and stone, drawn by code; the dirty tiles
 *   vt_view.c   where things go on the 368x448 screen, the well, the effects
 *   vt_input.c  one finger, the touch chip's own flicks, and the tilt
 *   vt_menu.c   the panels: title, levels, options, help, pause, the ends
 *   vitral.c    the life cycle, the frame, the records, the sound, the icon
 *
 * The screen is one RGB565 canvas of 368x448 shown 1:1 (no upscaling: the
 * glass is drawn at this size), plus a background buffer of the same size.
 * Both through malloc(), so both in PSRAM: 330 KB each.
 */
#pragma once

#include "lvgl.h"

#include "vt_game.h"
#include "vt_gfx.h"

#define VT_W            368
#define VT_H            448
#define VT_VIEW_HZ      60          /* the effects count in 60ths of a second */
#define VT_MAX_PARTS    320

typedef enum {
    SCR_TITLE,                      /* the rose window and the modes */
    SCR_LEVELS,                     /* the puzzle's thirty windows    */
    SCR_GAME,
} vt_screen_t;

typedef enum {
    PANEL_NONE, PANEL_OPTIONS, PANEL_HELP, PANEL_PAUSE, PANEL_OVER, PANEL_WON, PANEL_STUCK,
    PANEL_COUNT
} vt_panel_t;

/* where things go, in screen pixels */
typedef struct {
    int16_t wx, wy;                 /* the glass of the visible rows */
    int16_t cell, arch;
    int16_t nx, ny, nbox, nstep, nn, ncell;   /* the previews: a column of boxes */
    int16_t hx, hy;                 /* the held piece's box (-1: none) */
} vt_layout_t;

typedef struct {
    float    x, y, vx, vy, g;
    uint16_t color;
    uint8_t  life, max, size, kind;
} vt_part_t;

/* the finger, from when a drag starts to when it lifts */
typedef struct {
    bool     on;
    bool     acted;                 /* moved or lowered something */
    bool     spent;                 /* dropped or held: nothing more until it lifts */
    float    x0, y0, ax, ay, x, y;  /* where it began, the anchors, now */
    float    hx[8], hy[8];
    uint32_t ht[8];
    uint8_t  hn;
} vt_finger_t;

typedef struct {
    vt_game_t   g;
    vt_layout_t L;
    uint16_t   *bg;                 /* what is behind what moves          */
    uint16_t   *fb;                 /* the canvas's buffer: what is shown */
    uint16_t   *rose;               /* the title's rose window, once drawn */
    vt_surf_t   sbg, sfb;           /* both as whole-screen surfaces      */
    uint32_t    key[VT_ROWS][VT_COLS_MAX];   /* what bg holds per cell     */
    bool        board_all;          /* redraw every cell                  */
    uint8_t     shown_next[VT_QUEUE * 2 + 2];
    bool        previews_dirty;
    vt_dirty_t  d_prev, d_cur, d_static;
    vt_part_t   parts[VT_MAX_PARTS];
    int         nparts;

    vt_screen_t screen;
    vt_mode_t   mode;
    bool        paused, over, hidden, closing, leaving, want_exit;
    uint32_t    now;                /* ms of game time, for the effects   */
    uint32_t    view_acc;           /* ms not yet turned into view ticks  */

    /* effects, in view ticks (60ths of a second) */
    uint8_t     lock_t, trail_t, ray_t, reject_t;
    vt_piece_t  lock_p, trail_p, reject_p;
    int8_t      trail_from;
    uint16_t    ray_col;
    int         hint_t;

    /* the finger, the chip's flicks, the tilt */
    vt_finger_t f;
    uint32_t    last_flick_ms;      /* a drop or hold by a flick, ours or the chip's */
    uint32_t    last_gesture_ms;
    uint32_t    f_end_ms;           /* when the last drag ended */
    bool        tilt_zeroed;
    float       tilt_zero;
    int8_t      tilt_dir;
    uint32_t    tilt_next;
    uint8_t     imu_skip;

    /* settings */
    bool        tilt;               /* move the piece by tilting the watch */
    bool        ghost;
    bool        sound;
    int         start_level;

    /* records */
    uint32_t    hi_marathon, hi_time;
    uint8_t     pz_open;            /* levels unlocked */
    uint8_t     pz_stars[VT_PZ_LEVELS];
    int         pz_level;

    /* the end */
    int32_t     end_t;              /* ms until the end panel shows (-1: none) */
    bool        new_record;
    int         stars_now;

    /* LVGL */
    lv_obj_t   *root, *canvas, *touch;
    lv_obj_t   *btn_pause, *btn_undo, *btn_hint;
    lv_obj_t   *hud;                /* the labels of a game */
    lv_obj_t   *lb_score, *lb_cap[4], *lb_val[4], *lb_cap_next, *lb_cap_hold, *lb_pop;
    uint32_t    shown_score;
    int         shown_val[4];
    uint32_t    pop_until;
    lv_obj_t   *title;              /* the title's buttons and words      */
    lv_obj_t   *lb_rec[3];
    lv_obj_t   *levels;             /* the puzzle's levels, over the canvas */
    lv_obj_t   *lb_lvl[VT_PZ_LEVELS];
    lv_obj_t   *panel[PANEL_COUNT];
    vt_panel_t  panel_kind, panel_from;
    lv_timer_t *timer;

    /* the frame's pace (Burbujas's) */
    uint64_t    prev_ms;
    uint32_t    frames;
    int16_t     period, real_ms, fps10;
    uint8_t     tune_t;
    uint32_t    log_t0, log_frames, draw_us, draw_max, push_px;   /* draw_* in ms */
    uint32_t    games;

    /* the simulator's switches */
    int         demo;               /* VT_AUTO: a bot plays every piece */
    bool        check;              /* VT_CHECK: every frame against a full redraw */
    bool        no_save;            /* a switch is on: records are not kept */
} vt_app_t;

extern vt_app_t *vt_A;

/* the sounds: beeps, so the user's music is never paused */
enum {
    VT_SND_ROTATE, VT_SND_LOCK, VT_SND_HARD, VT_SND_HOLD, VT_SND_CLEAR1, VT_SND_CLEAR2,
    VT_SND_CLEAR3, VT_SND_VITRAL, VT_SND_LEVEL, VT_SND_OVER, VT_SND_REJECT, VT_SND_WIN,
    VT_SND_TAP, VT_SND_TICK,
};
void vt_snd(vt_app_t *a, int snd);

/* vt_view.c */
void vt_view_init(vt_app_t *a);             /* the layout, the surfaces */
void vt_view_title(vt_app_t *a);            /* the title's background */
void vt_view_levels(vt_app_t *a);           /* the levels' background */
void vt_view_game(vt_app_t *a);             /* a game's background, all of it */
void vt_view_frame(vt_app_t *a, int ticks); /* one frame: what changed */
void vt_view_events(vt_app_t *a);           /* effects and sounds of the game's events */
void vt_view_hud_build(vt_app_t *a);       /* once, with the app */
void vt_hud_setup(vt_app_t *a);            /* what the labels say in this game */
void vt_view_hud(vt_app_t *a);              /* the labels, when their numbers change */
void vt_view_burst(vt_app_t *a);            /* a puzzle won: the window lights up */
void vt_view_pop(vt_app_t *a, const char *text, uint32_t color);
/* the level tile under a point of the screen, -1 none */
int  vt_view_level_at(int x, int y);
void vt_view_level_box(int i, int *x, int *y, int *w, int *h);

/* vt_input.c */
void vt_input_attach(vt_app_t *a);          /* the gesture recogniser on the touch layer */
void vt_input_frame(vt_app_t *a, int chip_gesture);   /* every frame: the chip's flicks, the tilt */
void vt_input_reset(vt_app_t *a);
#ifdef AOS_SIM_BUILTIN
void vt_input_selftest(vt_app_t *a);
#endif

/* vt_menu.c */
void vt_menu_build(vt_app_t *a);            /* every panel, once, hidden */
void vt_menu_show(vt_app_t *a, vt_panel_t k);
void vt_menu_hide(vt_app_t *a);
void vt_menu_title_show(vt_app_t *a, bool on);
void vt_menu_levels_show(vt_app_t *a, bool on);
bool vt_menu_back(vt_app_t *a);

/* vitral.c */
void vt_start(vt_app_t *a, vt_mode_t mode, int level);
void vt_go_title(vt_app_t *a);
void vt_go_levels(vt_app_t *a);
void vt_prefs_save(vt_app_t *a);
void vt_set_paused(vt_app_t *a, bool p);
void vt_present_all(vt_app_t *a);
void vt_game_buttons(vt_app_t *a, bool on);  /* pause, and undo and hint in a puzzle */
