/*
 * MILA KART - the app: what milakart.c (the life cycle, the two cores, the
 * hands), kt_menu.c (the screens) and kt_link.c (the other watch) share
 *
 * Two cores draw. The worker, on core 0, moves the race and makes frames
 * into two slots; the timer, on LVGL's core, sends the finished ones to the
 * panel strip by strip. Whoever has nothing else to do takes the next band
 * of the oldest unfinished frame.
 *
 * What is slow (a world, a picture under a menu) is asked for with kta_do():
 * the race stops, the worker does it, and then the screen asked for comes up.
 */
#pragma once

#include "kt_game.h"
#include "kt_hud.h"
#include "kt_mem.h"
#include "kt_net.h"
#include "kt_save.h"
#include "kt_snd.h"
#include "kt_text.h"
#include "kt_theme.h"

#include "aos_app.h"
#include "lvgl.h"

enum { KM_CUP = 0, KM_RACE, KM_TRIAL, KM_LINK, KM_WATCH };
/* the screens; KN_RACE is none of LVGL's */
enum { KN_LOAD = 0, KN_MAIN, KN_WHO, KN_WORLD, KN_CUP, KN_SETTINGS, KN_LOBBY, KN_RACE, KN_PAUSE, KN_RESULT, KN_PODIUM };
/* what the worker is asked for, in this order */
enum { KW_MAKE = 1, KW_BEGIN = 2, KW_STILL = 4 };
enum { CT_TILT = 0, CT_TOUCH };

/* The bands on their way to the panel, numbered from the first one ever:
 * either core takes the next number and draws it into the cell number %
 * RING_N, and core 1 sends them out in order. In internal RAM: the atomic
 * instruction does not work on PSRAM */
#define RING_N 3
typedef struct {
    uint32_t next, out;         /* the next to draw, the next to send */
    uint32_t ready[RING_N];     /* its number + 1 when it is drawn */
    uint16_t above[KT_W];       /* the last row sent, for the one between */
} ring_t;

typedef struct {
    ktr_slot_t *s;
    kth_state_t hs;
    bool     built;             /* being drawn */
    uint32_t base;              /* the number of its first band */
} slot_t;

typedef struct {
    int   who, place;
    bool  done, person;
    float t_end, t_best;
} ka_res_t;

enum { PF_STEP = 0, PF_SCENE, PF_GEO, PF_BANDS, PF_WIDEN, PF_HUD, PF_PUSH, PF_WAIT, PF_N };

typedef struct {
    aos_app_t *self;
    lv_obj_t  *root, *canvas, *touch, *ui;
    lv_obj_t  *load_bar, *load_lbl, *lobby_lbl;
    lv_timer_t *timer;
    uint16_t  *cv;                  /* the canvas's, the size of the screen */
    lv_point_precise_t map[KW_WORLDS][41];
    int   screen;
    bool  closing, want_exit, failed;
    uint32_t gesture_ms, pause_ms;

    /* ---- the choices ---- */
    kt_save_t save;
    int   control, sens;
    bool  snd_on, fps_on;
    int   mode, world, made;        /* made: the world in memory, or -1 */
    unsigned out;                   /* which rival stays at home */
    int   cup_race, cup_pts[KG_KARTS], cup_won[KG_KARTS];
    ka_res_t res[KG_KARTS];
    bool  new_lap, new_total;
    uint8_t pose_who[KG_KARTS];
    int   pose_n;

    /* ---- for the worker ---- */
    int   plan, then;               /* asked for, when it is still; and the screen after it */
    int   want_world;
    volatile int  todo;
    volatile bool live, parked, done, ok;
    volatile int  progress;
    kg_setup_t setup;
    bool  racing;                   /* the game is a race, not the menus' pose */
    bool  demo;

    kg_t   game;
    kg_ghost_t *rec, *play;
    slot_t slot[2];
    ring_t *rq;
    uint16_t *cell[RING_N];         /* KT_W x KT_BAND */
    uint16_t *dma[2];               /* KH_W x KT_BAND: one filling, one going */
    ktr_work_t *work[2];
    uint32_t tail;                  /* the number the next frame starts at */
    volatile bool building;
    volatile bool over;
    ktt_set_t text;
    kth_layout_t lay;

    /* ---- the hands ---- */
    volatile float    steer;        /* 1 left .. -1 right, as the game's */
    volatile uint32_t in_item;      /* how many times it was pressed */
    volatile uint8_t  held;         /* a bit a button */
    volatile bool     st_on;
    volatile float    st_bx, st_x;
    uint32_t item_seen;
    float    left;                  /* time not stepped yet */
    float    zero_ay, tilt;
    bool     zeroed;
    uint32_t imu_ms;
    struct { uint8_t id; int8_t btn; bool stick; } fing[2];
    bool     lv_down;               /* the finger LVGL sees */
    lv_point_t lv_at;
    uint8_t  lv_id;

    /* ---- what sounds ---- */
    volatile uint32_t ev_ring[16], ev_w;
    uint32_t ev_r;
    int      snd_count;

    /* ---- the sending side ---- */
    int      flip, sent;            /* which dma buffer; strips of the band sent already */
    uint32_t fps_t0, fps_n;
    int      fps;

    /* ---- the numbers ---- */
    uint64_t pc[2][PF_N];
    uint32_t n_built, n_pushed, stat_t0, stat_ms, s_tris, s_verts, s_drop, min_int, min_ps;
    int8_t   bench;                 /* the circuit being measured, or -1 */

    /* ---- the other watch ---- */
    float    both_t, all_t;     /* since both arrived, since all did */
    bool     link_on, link_ours, link_told;
    ktp_t    net;
    char     partner[28];
    kg_net_t mine[KG_KARTS];        /* the last of what this one moves */
    int      nmine;
    /* between LVGL's thread and the worker: one writes, the other clears */
    kg_net_t box_in[KG_KARTS], box_out[KG_KARTS];
    bool     in_has[KG_KARTS];
    volatile bool in_full, out_full, gone;
    int      nin;                   /* karts of net.pos still to hand over */
    kg_cast_t cast_in[8], cast_out[8];
    volatile uint32_t ci_w, ci_r, co_w, co_r;
} app_t;

/* milakart.c */
void kta_do(app_t *a, int what, int then);
static inline bool kta_busy(const app_t *a) { return a->plan || a->todo || a->closing; }
void kta_mode(app_t *a, int mode);
void kta_play(app_t *a);            /* the race that was chosen */
void kta_next(app_t *a);            /* the cup's */
void kta_resume(app_t *a);
void kta_to_menu(app_t *a);
void kta_pose(app_t *a, int then);  /* pose_* as the picture */
void kta_center(app_t *a);
void kta_prefs(app_t *a);
void kta_sound(app_t *a, bool on);

/* kt_menu.c */
void ktn_show(app_t *a, int screen);
void ktn_close(app_t *a);
bool ktn_back(app_t *a);            /* false: from here one leaves */

/* kt_link.c */
bool ktl_available(app_t *a);
void ktl_begin(app_t *a);
void ktl_end(app_t *a);
void ktl_tick(app_t *a);
void ktl_loaded(app_t *a);
/* the worker's, round each frame's steps */
void ktl_before(app_t *a);
void ktl_after(app_t *a);
