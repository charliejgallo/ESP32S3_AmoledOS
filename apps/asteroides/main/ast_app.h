/*
 * ASTEROIDES - the app's own state, shared by asteroides.c (life cycle,
 * the worker, the frames to the panel, the panels over a game),
 * ast_menu.c (the menus and the workshop), ast_scene.c (a frame of the
 * game), ast_input.c (the finger and the tilt), ast_bg.c (the sectors'
 * skies) and ast_audio.c (the sound).
 *
 * Two threads and no mutex (the HAL lends none): the worker owns the game
 * while it runs; LVGL's thread parks it (ast_park) before touching the
 * game, and otherwise only reads it or hands it values one writer at a
 * time (the hand, the jump counter, the frames' slots).
 */
#pragma once

#include "ast_bot.h"
#include "ast_game.h"
#include "ast_gfx.h"

#include "aos_app.h"

#include "lvgl.h"

/* The game's field, in its own units: the size P4OS's rules were tuned
 * for, give or take, drawn at AST_K screen pixels a unit. */
#define AST_FW 640.0f
#define AST_FH 779.0f
#define AST_K  0.575f

enum { ST_MENU, ST_PLAY };
enum { PN_NONE, PN_PAUSE, PN_OVER, PN_SHOP, PN_WON };
enum { SC_TITLE, SC_SETTINGS, SC_HELP };
enum { CTL_FINGER, CTL_TILT };

#define AST_RECORDS 5

/* the settings, the records and the campaign, in <data>/asteroides.txt */
typedef struct {
    int diff;               /* AG_EASY .. AG_HARD                         */
    int sfx, music, shake;
    int controls;           /* CTL_FINGER, CTL_TILT                       */
    int best[AST_RECORDS], best_wave[AST_RECORDS];
    /* the campaign goes on from here (0: none started) */
    int camp_sector, camp_lives, camp_score, camp_crystals, camp_diff;
    int camp_upg[UP_N];
    int camp_max;           /* the furthest sector reached                */
    int camp_won;
} ast_cfg_t;

/* the hand, from LVGL's thread to the worker (each field one writer) */
typedef struct {
    volatile bool     stick;    /* the finger is steering                 */
    volatile float    sx, sy;   /* its vector, length 0..1 (more: pushes) */
    volatile float    cx, cy;   /* where it landed, screen pixels         */
    volatile float    turn;     /* the tilt: -1..1                        */
    volatile float    thrust;   /* the tilt mode's finger: 0 or 1         */
    volatile uint32_t jumps;    /* jumps asked for, ever                  */
} ast_in_t;

#define AST_PARTS  600
#define AST_TEXTS  6

typedef struct {
    uint8_t kind;           /* 0 streak, 1 puff, 2 ring, 3 shard          */
    float   x, y, vx, vy, life, max, a, spin, size;
    uint32_t color;
} ast_part_t;

typedef struct {
    float x, y, t;
    char  s[24];
    uint32_t color;
} ast_ftext_t;

/* what a frame shows besides the game (the worker's) */
typedef struct {
    float t, shake, flash;
    float sx, sy;           /* this frame's shake                         */
    ast_part_t part[AST_PARTS];
    int   npart;
    ast_ftext_t text[AST_TEXTS];
    float trail_acc;
    bool  title;            /* the menus' still                           */
    bool  paused;           /* the frame under the pause panel            */
    /* the texts, translated on LVGL's thread */
    char  s_sector[24], s_wave[24], s_clear[40], s_boss[32], s_over[32], s_won[40];
    char  s_sector_name[AG_SECTORS][24];
    char  s_boss_name[4][24];
    char  s_power[PW_N][24];
    char  s_record[16];
    char  s_title[24];
} ast_ui_t;

/* A frame on its way to the panel: what changed, packed by the worker,
 * pushed by LVGL's timer. FREE -> (worker) READY -> (timer) SENT -> FREE
 * once the next one has been pushed (the transfer of the last strip is
 * still going when blit returns). */
enum { SL_FREE, SL_READY, SL_SENT };
#define AST_SLOTS      3
#define AST_SLOT_PX    (AST_SW * AST_SH / 2)
#define AST_SLOT_BLITS 200

typedef struct {
    volatile int state;
    uint32_t     seq;
    int          nb;
    uint32_t     npx;
    ast_blit_t   b[AST_SLOT_BLITS];
    uint16_t    *px;            /* NULL in the simulator: fb is the canvas */
} ast_slot_t;

/* the finger, as ast_input.c follows it */
typedef struct {
    bool     down;
    uint8_t  id;
    float    x0, y0, x, y;
    uint32_t t0;
    bool     moved;             /* it went further than a tap            */
    bool     pause;             /* it landed on the pause button         */
} ast_finger_t;

typedef struct {
    aos_app_t  *self;
    lv_obj_t   *root;
    int         state, screen;
    ast_cfg_t   cfg;
    lv_timer_t *timer;
    int         mode;           /* the game being played                    */

    /* the menus */
    lv_obj_t   *scr;

    /* the game */
    ag_game_t  *game;
    ast_ui_t   *ui;
    ast_gfx_t   gfx;
    ast_bot_t   bot;
    bool        demo;           /* the bot plays (AST_DEMO)                 */
    uint16_t   *bg;             /* the sector's sky                         */
    int         bg_sector;      /* what bg holds (-1 nothing)               */
    uint16_t   *fb;             /* the frame: the canvas under LVGL's panels */
    uint32_t   *fb_hash;        /* what fb holds, a hash a tile             */
    uint32_t   *panel_hash;     /* what the panel holds (0: not known)      */
    bool        fb_full;
    lv_obj_t   *canvas, *panel;
    lv_obj_t   *touch;          /* over the canvas, for aos_gesture's taps  */
    int         panel_kind;
    bool        loaded, button_pause, over_done;
    bool        repaint;        /* LVGL paints the frame before the worker goes on */

    /* the worker */
    volatile bool run;          /* LVGL: play; the worker: parked when false */
    volatile bool parked;
    volatile int  job;          /* 1: the menus' still                      */
    volatile int  job_done;
    bool        worker_on;
    bool        clock_reset;
    uint32_t    last_ms;
    float       acc;
    ast_slot_t  slot[AST_SLOTS];
    uint32_t    seq;            /* the worker's frames                      */
    uint32_t    pushed;         /* the timer's: the last seq pushed         */
    int         sent;           /* the slot on the panel, -1                */
    volatile uint32_t panel_lost;   /* LVGL: a push failed (counts)         */
    uint32_t    lost_seen;
    bool        direct;         /* the board: frames go to the panel        */
    int         sweep;          /* the row of tiles sent again this frame   */
    ast_in_t    in;
    uint32_t    jumps_seen;
    ast_finger_t fing;
    uint8_t     fing_second;    /* the id of a second finger already counted */
    float       zero_ay;        /* the tilt's level                         */
    bool        zeroed;
    int         imu_skip;
    volatile uint32_t snd_w, snd_r;
    uint8_t     snd[64], snd_vol[64];
    float       thrust_level;

    /* measures (the worker's, logged every 5 s) */
    uint32_t    perf_frames, perf_t0, perf_tiles, perf_items, perf_blits, perf_px;
    uint32_t    perf_sim, perf_list, perf_draw, perf_pack;   /* microseconds */
    uint32_t    perf_push_us, perf_pushes;                   /* LVGL's       */
} ast_app_t;

/* asteroides.c */
void ast_cfg_load(ast_cfg_t *c);
void ast_cfg_save(const ast_cfg_t *c);
void ast_game_start(ast_app_t *a, int mode, bool resume);
void ast_game_quit(ast_app_t *a);
uint32_t ast_us(void);

/* ast_menu.c */
void ast_menu_show(ast_app_t *a, int screen);
void ast_menu_free(ast_app_t *a);
bool ast_menu_back(ast_app_t *a);
lv_obj_t *ast_button(lv_obj_t *parent, const char *text, bool primary, int w, int h, lv_event_cb_t cb, void *ud);
lv_obj_t *ast_label(lv_obj_t *parent, const char *text, const lv_font_t *f, uint32_t col);
lv_obj_t *ast_plain(lv_obj_t *parent);
void ast_shop_fill(ast_app_t *a, lv_obj_t *p);

/* ast_scene.c */
void ast_scene_strings(ast_app_t *a);
void ast_scene_reset(ast_app_t *a);
void ast_scene_events(ast_app_t *a);
void ast_scene_draw(ast_app_t *a, float dt);
uint32_t ast_sector_color(int sector, int which);
int  ast_palette(const ag_game_t *g);   /* the sector whose colours are on */
/* the pause button, on the screen */
#define AST_PAUSE_X 184
#define AST_PAUSE_Y 40
#define AST_PAUSE_R 17
#define AST_STICK_R 56

/* ast_bg.c */
void ast_bg_make(ast_app_t *a, int sector);

/* ast_input.c */
void ast_input_poll(ast_app_t *a);      /* LVGL's timer, while playing */
void ast_input_reset(ast_app_t *a);
void ast_input_gesture(ast_app_t *a, int type, float x, float y);   /* aos_gesture's taps */
/* the hand for this step, from what LVGL's thread gathered (worker) */
void ast_input_hand(ast_app_t *a, ag_hand_t *h);

/* ast_audio.c */
bool ast_audio_open(void);           /* the speaker; nothing made yet          */
/* the effects and the music, made once (the worker's, about a second on
 * the board); yield() runs now and then, and false gives the music up for
 * now. true once all is made. */
bool ast_audio_make(bool (*yield)(void));
void ast_audio_close(void);
void ast_audio_set(bool sfx, bool music);
void ast_audio_music(int which);     /* 0 off, 1 the menus, 2 play, 3 a boss */
void ast_audio_thrust(float level);
void ast_audio_pause(bool paused);
void ast_audio_play(int snd, int vol);
void ast_audio_pump(void);
