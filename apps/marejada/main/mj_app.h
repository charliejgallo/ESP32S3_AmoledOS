/*
 * MAREJADA - the app: what marejada.c (the life cycle, the two cores, the
 * race), mj_ui.c (the panels) and mj_link.c (the other watch) share
 *
 * Two cores draw. The worker, on core 0, moves the race and builds frames
 * into two slots; the timer, on LVGL's core, pushes the finished ones to the
 * panel strip by strip. Whoever has nothing else to do takes the next band
 * of 16 rows of the oldest unfinished frame.
 */
#pragma once

#include "lvgl.h"

#include "mj.h"
#include "mj_audio.h"
#include "mj_game.h"
#include "mj_hud.h"
#include "mj_net.h"
#include "mj_ras.h"
#include "mj_scene.h"

#include "aos_app.h"

enum { ST_BOOT = 0, ST_MENU, ST_GARAGE, ST_SETUP, ST_SETTINGS, ST_LOADING, ST_RACE, ST_PAUSE, ST_RESULT, ST_LOBBY, ST_N };
enum { LIVE_OFF = 0, LIVE_MENU, LIVE_GARAGE, LIVE_RACE };
enum { JOB_NONE = 0, JOB_BOOT, JOB_MENU, JOB_RACE, JOB_GHOST };
enum { CT_TILT = 0, CT_TOUCH };

#define SEA_N 4
extern const float g_sigma[SEA_N];
#define WIN_H 220                   /* the live picture over the menus        */

/* The bands on their way to the panel. They are numbered from the first one
 * ever: either core takes the next number, draws it into the cell number %
 * RING_N, and core 1 sends them out in order. There is no frame buffer: what
 * is drawn in internal RAM goes to the panel from internal RAM.
 * The struct is in internal RAM too: the atomic instruction does not work on
 * PSRAM */
#define RING_N   3
#define OUT_ROWS 16                 /* rows of the screen sent at a time      */
typedef struct {
    uint32_t next, out;             /* the next to draw, the next to send     */
    uint32_t ready[RING_N];         /* its number + 1 when it is drawn        */
    uint16_t above[RAS_W];          /* the last row sent, for the one between */
} ring_t;

typedef struct {
    ras_frame_t rf;
    hud_frame_t hf;
    volatile bool built;            /* being drawn                            */
    int      nband;
    uint32_t base;                  /* the number of its first band           */
} slot_t;

/* what the player chose, in the preferences */
typedef struct {
    int mode, place, sky, sea, diff, laps, rev;
    int control, autogas, sens, cam, sfx, fps;
    style_t me;
} opts_t;

typedef struct {
    aos_app_t *self;
    lv_obj_t  *root, *canvas, *touch;
    lv_obj_t  *panel[ST_N];
    lv_timer_t *timer;
    uint16_t  *cv;                  /* the canvas's                           */

    opts_t   o;
    int      state, next;           /* next: a state to enter when it is still */
    bool     closing, want_exit;

    /* ---- shared with the worker ---- */
    volatile int  job, live;
    volatile bool job_done, job_ok, parked;
    scene_t  sc;
    game_t   game;
    hud_t    hud;
    slot_t   slot[2];
    ring_t  *rq;
    uint16_t *cell[RING_N];         /* RAS_W x RAS_BAND                       */
    uint16_t *dma[2];               /* MJ_W x OUT_ROWS: one filling, one going */
    ras_core_t core[2];
    uint32_t tail;                  /* the number the next frame starts at    */
    volatile bool building;         /* core 0 is at a frame's lists           */
    volatile bool look_dirty;
    volatile bool boot_ok;
    int      menu_place;            /* what is loaded                         */
    /* the race asked for: the player's options, or the other watch's */
    int      r_mode, r_place, r_sky, r_sea, r_laps, r_rev;
    uint32_t r_seed;
    volatile float steer;
    volatile bool  gas, brake, turbo;
    volatile float stick;
    volatile uint32_t ev_ring[16];
    volatile uint32_t ev_w;
    uint32_t ev_r;
    bool     pilot;                 /* the pilot drives (measuring)           */
    bool     pilot_rec;             /* ... and what it does counts (simulator) */
    float    menu_dt;

    /* ---- the pushing side ---- */
    int      flip, last;            /* which dma buffer; the last slot shown  */
    int      sent;                  /* rows of the band's cell sent already   */
    uint32_t fps_t0, fps_n;
    int      fps;

    /* ---- input ---- */
    float    zero_ay, stick_x;
    bool     zeroed, stick_on;
    uint32_t imu_ms, gesture_ms, touch_ms;

    /* ---- the numbers ---- */
    uint64_t pc[2][PF_N];
    uint32_t n_built, n_pushed, n_full, stat_t0;
    uint32_t sv, st, min_int, min_ps;

    /* ---- the result ---- */
    int      ghost_have;            /* which one is loaded: key, or -1        */
    bool     ghost_new;
    float    ghost_time;
    uint32_t pause_ms;

    /* ---- the link ---- */
    bool     link_on, link_ours;
    net_t    net;
    char     partner[28];
    bool     link_told;

    /* ---- the panels' parts ---- */
    lv_obj_t *boot_bar, *load_bar, *load_lbl;
    uint32_t  load_from, load_len;
    lv_obj_t *set_val[8], *set_row[8], *set_rec;
    lv_obj_t *cfg_val[8];
    lv_obj_t *gar_name, *gar_chip[5], *gar_sw[PAL_N], *gar_num;
    int       gar_part;
    lv_obj_t *res_title, *res_body;
    lv_obj_t *lobby_lbl, *menu_link;
    lv_obj_t *pause_again, *pause_cam;

    /* ---- measuring on the board ---- */
    int8_t   bench, bench_n;        /* -1, or the place it is at; how many    */
    bool     bench_full;            /* every row drawn, to compare            */
    int      keep_craft;            /* the player's, while the bench rides    */
    uint32_t bench_ms;
} app_t;

/* marejada.c */
void app_go(app_t *a, int st);      /* stops what is moving, then enters      */
void app_job(app_t *a, int job);
void app_live(app_t *a, int live);
void app_race(app_t *a);            /* loads r_* and races                    */
void app_race_opts(app_t *a);       /* r_* from the player's options          */
void app_prefs_save(app_t *a);
void app_snd(const app_t *a, int id);
void app_center(app_t *a);
int32_t rec_get(const char *kind, int place, int rev, int laps);
void rec_set(const char *kind, int place, int rev, int laps, int32_t v);

/* mj_ui.c */
void ui_build(app_t *a);
void ui_masks(app_t *a);
void ui_show(app_t *a, int st);     /* that panel, brought up to date         */
void ui_result(app_t *a);
void ui_loading(app_t *a);          /* the bar                                */
void ui_time(char *b, size_t n, float t);

/* mj_link.c */
bool link_available(app_t *a);
void link_begin(app_t *a);
void link_end(app_t *a);
void link_tick(app_t *a);
void link_loaded(app_t *a);
void link_result(app_t *a);
