/*
 * SOLITARIO - what the app's files share
 *
 *   solitario.c   life, the frame, touch, the flow of a hand, what is kept
 *   sl_view.c     the table: layouts, stamping cards, flying cards, rings
 *   sl_ui.c       the bars, the menu and the panels
 *   sl_game.c     the rules (no LVGL), sl_solve.c the solver,
 *   sl_seeds.c    deals the solver has won
 *   sl_art.c      the cards and the felt, drawn in code (no LVGL)
 *
 * How the table is drawn: the felt is an RGB565 buffer drawn once per game,
 * and the table a second one, shown by one canvas, where every card that is
 * still is STAMPED (blended from its RGB565A8 image). Only a card that moves
 * is an object: a flyer, an lv_image from a small pool, sharing the card's
 * image. When it lands it is stamped and its flyer goes back to the pool. A
 * repaint is a rectangle: the felt copied back and every still card that
 * touches it stamped again, in order. So fifty-two cards on the table are
 * one object, and a move repaints two card-sized rectangles.
 */
#pragma once

#include "aos_app.h"

#include "sl_art.h"
#include "sl_game.h"
#include "sl_solve.h"

#include <stdbool.h>
#include <stdint.h>

#define SL_TAG      "solitario"
#define SL_FLYERS   24
#define SL_DIRTY    12
#define FRAME_MS    25

/* --- what is kept ------------------------------------------------------------ */

typedef struct {
    uint8_t mode;
    uint8_t scoring;        /* sl_scoring_t                              */
    uint8_t limited;        /* Pyramid: three passes through the stock   */
    uint8_t solvable;       /* deal only hands with a solution           */
    uint8_t sound;
} sl_set_t;

typedef struct {
    uint32_t played, won, streak, best_streak;
    uint32_t best_time;     /* seconds, 0 = none yet                     */
    int32_t  best_score;
    uint32_t total_time;
    uint8_t  has_score, pad[3];
} sl_stat_t;

typedef struct {
    sl_stat_t st[SL_NMODES];
    uint32_t  daily_won;    /* the last day's hand won, as yyyymmdd      */
} sl_data_t;

/* --- the table ---------------------------------------------------------------- */

typedef struct {
    int16_t x, y;           /* the first card's top-left                 */
    int16_t dx, dy;         /* the fan                                   */
    int16_t bottom;         /* a column fans no lower than this          */
    int8_t  mark;           /* SL_MARK_*, or -1: nothing on the felt     */
    bool    stacked;        /* every card on the same spot               */
} sl_pl_t;

typedef struct {
    float   x, y;           /* where it is drawn now (the card's corner) */
    float   fx, fy;         /* where its flight started                  */
    int16_t tx, ty;         /* where it belongs                          */
    int16_t t, dur, delay;  /* the flight; delay counts down first       */
    int16_t hop;            /* how high the flight arcs                  */
    int16_t pop;            /* ms left of the bump on landing home       */
    int16_t shake;          /* ms left of a shiver                       */
    uint8_t up, to_up;      /* the face shown, and the one it lands with */
    int8_t  fl;             /* its flyer, or -1: stamped on the table    */
    bool    moving;         /* a flight is pending or under way          */
    bool    drag;           /* it follows the finger                     */
    bool    lift;           /* held up: larger                           */
    bool    gone;           /* the ending threw it off the table         */
    uint8_t pile, idx;      /* where the game has it (last sync)         */
} sl_cv_t;

typedef struct {
    sl_size_t      z;
    int            iw, ih;              /* an image: the card and SL_PAD     */
    int            mode;                /* the deck below is for this game   */
    uint8_t       *img[SL_NFACES];      /* RGB565A8, PSRAM                   */
    lv_image_dsc_t dsc[SL_NFACES];
    uint16_t      *felt, *bg;           /* full screen RGB565, PSRAM         */
    lv_obj_t      *cv;
    lv_obj_t      *layer;              /* the flyers live here              */
    lv_obj_t      *fly[SL_FLYERS];
    int8_t         fly_card[SL_FLYERS];
    int16_t        fly_face[SL_FLYERS];
    int16_t        fly_scale[SL_FLYERS];
    sl_pl_t        pl[SL_MAXPILES];
    sl_cv_t        c[SL_MAXCARDS];
    int16_t        ox, oy;              /* where the deck comes from         */
    lv_area_t      dirty[SL_DIRTY];
    int            ndirty;
    int8_t         hint_from, hint_idx;    /* the hint: a card, ringed      */
    int8_t         hint_to, hint_to2;      /* ... and where it goes, or -1  */
    uint32_t       targets;             /* piles ringed as drop targets     */
    bool           busy;                /* something flies                  */
    bool           landed_home;         /* a card reached home this frame   */
} sl_view_t;

/* --- the ending ------------------------------------------------------------------ */

typedef struct {
    int8_t card;
    float  x, y, vx, vy;
} sl_bounce_t;

/* --- panels ----------------------------------------------------------------------- */

enum {
    SL_PANEL_NONE = 0,
    SL_PANEL_MENU,
    SL_PANEL_STATS,
    SL_PANEL_RULES,
    SL_PANEL_WON,
    SL_PANEL_STUCK,
};

typedef struct sl_app_s {
    sl_game_t   g;
    sl_view_t   v;
    sl_set_t    set;
    sl_data_t   data;
    lv_obj_t   *root;
    lv_obj_t   *touch;
    lv_timer_t *timer;

    /* the bars */
    lv_obj_t   *lbl_top, *lbl_bot, *lbl_stock, *lbl_toast;
    lv_obj_t   *btn_menu, *btn_undo, *btn_hint, *btn_new;
    uint16_t    toast_ms;
    char        last_top[64], last_bot[96];
    int         last_stock;

    /* the panels */
    int         panel;
    lv_obj_t   *pnl[SL_PANEL_STUCK + 1];
    lv_obj_t   *game_btn[SL_NMODES];
    lv_obj_t   *opt_solv, *opt_score, *opt_limit, *opt_sound;
    lv_obj_t   *lbl_stats, *lbl_stats_title, *stats_btn[SL_NMODES];
    int         stats_mode;
    lv_obj_t   *lbl_rules_title, *lbl_rules;
    lv_obj_t   *lbl_won, *lbl_won_stats;
    lv_obj_t   *lbl_stuck;

    /* the hand */
    bool        started, finished, used_help, daily;
    bool        stuck_seen;         /* the "no moves" panel was shown   */
    uint32_t    daily_day;
    uint32_t    elapsed_ms;
    uint32_t    save_ms;            /* time since the hand was last saved */
    bool        dirty_save;

    /* looking for a deal with a solution, or a hint */
    sl_solver_t *solver;
    bool        dealing;            /* the cards gather while it looks   */
    int         deal_mode;
    uint32_t    deal_seed, deal_t;
    int         deal_tries;
    bool        hinting;
    int         hint_ms;
    bool        autoplay;           /* FreeCell's finish, card by card   */
    int         auto_wait;

    /* touch */
    bool        pressed, dragging, lifted;
    int         px, py, press_x, press_y;
    int         pick_pile, pick_idx;
    int         grab_dx, grab_dy;
    int         sel_pile;           /* Pyramid: the card held, or -1     */
    int         last_tap_card;
    uint64_t    last_tap_ms;

    /* the ending */
    bool        winning;
    sl_bounce_t bnc[4];
    int         bnc_next, bnc_wait;
    int8_t      bnc_order[SL_MAXCARDS];
    int         bnc_n;

    bool        want_exit, leaving, closing;
    uint64_t    prev_ms;
    uint32_t    seq;
} sl_app_t;

/* sl_view.c */
bool sl_view_init(sl_app_t *a);
void sl_view_free(sl_app_t *a);
bool sl_view_set_mode(sl_app_t *a);                 /* layout, deck, felt  */
void sl_view_snap(sl_app_t *a);                     /* every card in place */
void sl_view_sync(sl_app_t *a, int dur, int stagger);
void sl_view_deal(sl_app_t *a);                     /* from the deck, dealt */
void sl_view_gather(sl_app_t *a);                   /* back to the deck     */
void sl_view_tick(sl_app_t *a, int dt);
void sl_view_flush(sl_app_t *a);
bool sl_view_hit(const sl_app_t *a, int x, int y, int *pile, int *idx);
int  sl_view_drop_pile(const sl_app_t *a, int x, int y);
void sl_view_lift(sl_app_t *a, int pile, int idx, bool on);
void sl_view_drag(sl_app_t *a, int x, int y);
void sl_view_shake(sl_app_t *a, int pile, int idx);
void sl_view_rings(sl_app_t *a, int from, int idx, int to, int to2, uint32_t targets);
void sl_view_repaint_all(sl_app_t *a);
void sl_view_pile_pos(const sl_app_t *a, int p, int idx, int *x, int *y);
void sl_view_bounce_stamp(sl_app_t *a, int card, int x, int y);

/* sl_ui.c */
void sl_ui_build(sl_app_t *a);
void sl_ui_refresh(sl_app_t *a);
void sl_ui_toast(sl_app_t *a, const char *text, int ms);
void sl_ui_panel(sl_app_t *a, int panel);
void sl_ui_tick(sl_app_t *a, int dt);

/* solitario.c: what the panels ask for */
void sl_new_hand(sl_app_t *a, int mode, bool daily);
void sl_restart_hand(sl_app_t *a);
void sl_do_undo(sl_app_t *a);
void sl_do_hint(sl_app_t *a);
void sl_set_save(const sl_set_t *s);
void sl_beep(sl_app_t *a, int kind);
uint32_t sl_today(void);
