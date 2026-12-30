/*
 * BASTION - the app's own state, shared by bastion.c (life cycle, the
 * battle's thread, its panels), bs_menu.c (title, campaign, laboratory)
 * and bs_gallery.c.
 */
#pragma once

#include "bs_art.h"
#include "bs_audio.h"
#include "bs_game.h"
#include "bs_gfx.h"
#include "bs_pak.h"
#include "bs_save.h"
#include "bs_view.h"
#include "bs_world.h"

#include "aos_app.h"

#include "lvgl.h"

#if defined(AOS_SIM) || defined(AOS_SIM_BUILTIN)
#define BS_SIM 1
#else
#define BS_SIM 0
#endif

enum { ST_TITLE, ST_MAP, ST_LAB, ST_LOADING, ST_BATTLE, ST_GALLERY };
enum { PN_NONE, PN_PAUSE, PN_RESULT };

#define BS_ACCENT 0x38D8FF

/* the menus' pictures (bs_app_t.img): the first ones, then a portrait a tower */
enum { IMG_CORE, IMG_STAR, IMG_STAR_OFF, IMG_LOCK, IMG_TOWER0, IMG_N = IMG_TOWER0 + TW_N };

/* a world of the pack, for the map */
typedef struct {
    bs_world_t      head;
    uint8_t        *thumb;
    lv_image_dsc_t  thumb_dsc;
} bs_card_t;

typedef struct {
    int16_t  x, y;
} bs_input_t;

/* a packet of tiles for the panel: made by the worker, sent by LVGL's thread */
#define BS_SLOTS        3
#define BS_SLOT_PX      (64 * 1024)
#define BS_SLOT_BLITS   160
enum { SL_FREE, SL_READY, SL_SENT };

typedef struct {
    uint16_t       *px;         /* NULL in the simulator                   */
    bs_blit_t       b[BS_SLOT_BLITS];
    int             nb;
    uint32_t        npx, seq;
    volatile int    state;
} bs_slot_t;

/* what the worker is asked for besides frames */
enum { JOB_NONE, JOB_LOAD };
enum { LOAD_NONE, LOAD_OK, LOAD_FAILED };

typedef struct {
    aos_app_t  *self;
    lv_obj_t   *root;
    int         state;
    bs_save_t   save;
    bs_art_t    art;
    bool        art_ok, hidden;
    lv_timer_t *timer;
    uint32_t    swipe_t;

    /* the menus */
    bs_card_t   card[BS_WORLDS_MAX];
    int         ncard, sel_world, sel_sector;
    int         mode;           /* BS_MODE_*: what the map's buttons start */
    lv_obj_t   *screen, *sheet; /* the page, and a small panel over it      */
    int         lab_tab, lab_back, lab_scroll;
    uint8_t    *page_img;       /* the picture behind the page              */
    lv_image_dsc_t page_dsc;
    int         page_id;        /* -1 the title's, else the world's         */
    uint8_t    *img[IMG_N];
    lv_image_dsc_t img_dsc[IMG_N];

    /* the gallery (bs_gallery.c) */
    int         gal_tab, gal_open, gal_scroll;
    lv_obj_t   *gal_img;
    uint8_t    *gal_frame[4];   /* the card's picture, or its loop's frames */
    lv_image_dsc_t gal_dsc[4];
    int         gal_n, gal_f;
    uint32_t    gal_t;
    uint8_t    *gal_thumb[AL_N];
    lv_image_dsc_t gal_thumb_dsc[AL_N];

    /* the battle */
    bs_world_t  world;
    bool        loaded;
    uint16_t   *bg;
    uint8_t    *depth;
    bs_gfx_t    gfx;
    bs_game_t  *game;
    bs_ui_t    *ui;
    uint16_t   *fb;             /* the frame; LVGL shows it under its panels */
    uint32_t   *fb_hash;        /* what its tiles show                      */
    uint32_t   *panel_hash;     /* what the panel's tiles show, if known    */
    bool        fb_full;
    lv_obj_t   *canvas, *touch, *panel, *loading, *load_bar;
    int         panel_kind;
    bool        button_pause, result_done, repaint;
    int         res_cores, res_new, res_rank;
    bool        res_record;

    /* the worker */
    volatile bool run;          /* frames may be drawn                      */
    volatile bool parked;       /* it is not drawing                        */
    bool        worker_on;
    volatile int job, load_done;
    bool        clock_reset;
    uint32_t    last_ms;
    float       acc;
    uint8_t    *music;          /* the world's, read with it                */
    uint32_t    music_len;
    volatile uint32_t in_w, in_r;
    int16_t down_x, down_y;     /* where the finger went down               */
    bool    down;
    bs_input_t  in[16];
    volatile uint32_t snd_w, snd_r;
    uint8_t     snd[64];

    /* the panel */
    bool        direct;         /* frames go straight to it (the board)     */
    bs_slot_t   slot[BS_SLOTS];
    int         sent;
    uint32_t    seq;
    int         sweep;
    volatile uint32_t panel_lost;
    uint32_t    lost_seen;

    /* the log's line */
    uint32_t    perf_frames, perf_t0, perf_tiles, perf_items, perf_blits, perf_px;
    uint32_t    perf_sim, perf_list, perf_draw, perf_pack, perf_push, perf_worst;
} bs_app_t;

/* bs_menu.c */
void bs_menu_show(bs_app_t *a, int state);
void bs_menu_free(bs_app_t *a);
/* a step back; false from the title (the app closes) */
bool bs_menu_back(bs_app_t *a);
/* a finger's swipe over a menu: dir -1 left, 1 right. False: nothing took it */
bool bs_menu_swipe(bs_app_t *a, int dir);
void bs_menu_tick(bs_app_t *a);
void bs_cards_load(bs_app_t *a);
lv_obj_t *bs_button(lv_obj_t *parent, const char *text, uint32_t accent, bool primary, int w, int h, lv_event_cb_t cb,
                    void *ud);
lv_obj_t *bs_label(lv_obj_t *parent, const char *text, const lv_font_t *f, uint32_t col);
lv_obj_t *bs_wrap(lv_obj_t *parent, const char *text, const lv_font_t *f, uint32_t col, int w);
lv_obj_t *bs_plain(lv_obj_t *parent);
/* a row of 'gap' apart things, as tall as they are */
lv_obj_t *bs_row(lv_obj_t *parent, int w, int gap);
/* a panel over what is behind: returns the box, whose parent is the veil */
lv_obj_t *bs_sheet_panel(lv_obj_t *root, int w, uint32_t accent);
lv_obj_t *bs_star(bs_app_t *a, lv_obj_t *parent, bool on, int size);
uint8_t *bs_pak_image(bs_pak_t *pak, const char *name, lv_image_dsc_t *d);
/* page: the picture behind, -1 the title's or a world's; dim: how dark it goes */
lv_obj_t *bs_menu_screen(bs_app_t *a, int page, int dim);
lv_obj_t *bs_menu_header(bs_app_t *a, lv_obj_t *s, const char *title, lv_event_cb_t back, bool cores);
/* the word for a setting's button, after it changed it if 'flip' */
const char *bs_sfx_text(bs_app_t *a, bool flip);
const char *bs_music_text(bs_app_t *a, bool flip);

/* bs_gallery.c */
void bs_gallery_build(bs_app_t *a);
void bs_gallery_free(bs_app_t *a);
bool bs_gallery_back(bs_app_t *a);
void bs_gallery_tick(bs_app_t *a);

/* bastion.c */
void bs_battle_start(bs_app_t *a, int world, int sector);
void bs_battle_quit(bs_app_t *a);
