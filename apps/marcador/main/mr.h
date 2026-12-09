/*
 * MARCADOR - what every file of the app shares.
 *
 * Five scorekeepers, each with its own score kept on the card: the matches
 * of truco, the beans, tennis, padel and a hand tally counter. The model
 * (mr_model.c) knows the rules and keeps an undo stack of whole snapshots;
 * a scene (mr_<kind>.c) draws its object and asks the model for points. After
 * every change the model's state is the truth and the scene's sync() makes the
 * pieces follow it, so undo, a new game and a score loaded from the card look
 * the same to it.
 *
 *   marcador.c     life cycle, the list, the bar, the menu, the winner
 *   mr_model.c     rules, undo, the file on the card
 *   mr_px.c        pixels: ARGB sprites, the RGB565 canvas, noise, strokes
 *   mr_pieces.c    pieces that land on the canvas: the matches, the beans
 *   mr_<kind>.c    one per scorekeeper
 *
 * Root coordinates: 368 x 418 under the status bar. Every control ends
 * above MR_TOUCH_BOT (the touch panel does not reach the bottom rows), and
 * the strip under it holds text that is only read.
 */
#pragma once

#include "aos_app.h"
#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include <stdbool.h>
#include <stdint.h>

/* in the symbol table, declared only in LVGL's private headers */
void lv_image_cache_drop(const void *src);

#define MR_W         368
#define MR_BAR       40              /* the bar: undo, title, menu            */
#define MR_TOUCH_BOT 358             /* root y: AOS_TOUCH_Y_MAX - status bar  */
#define MR_MAXP      4
#define MR_UNDO      80
#define MR_SETS      5

/* --- the kinds ---------------------------------------------------------- */

enum { MR_TRUCO, MR_POROTOS, MR_TENIS, MR_PADEL, MR_CONTADOR, MR_NMODES };

/* One snapshot of a score: what undo puts back. */
typedef struct {
    int16_t pts[MR_MAXP];       /* points; in tennis the points of the game */
    int16_t wins[MR_MAXP];      /* games won with these players             */
    int8_t  games[2];           /* tennis: games of the set being played    */
    int8_t  sets[2];
    int8_t  done[MR_SETS][2];   /* tennis: the games of every finished set  */
    int8_t  ndone;
    int8_t  server;             /* tennis: who serves this game (in a
                                   tie-break: who served its first point)   */
    int8_t  winner;             /* -1: nobody yet                           */
    int8_t  pad;
} mr_snap_t;

typedef struct {
    mr_snap_t s;
    mr_snap_t undo[MR_UNDO];
    uint8_t   nundo;
    uint8_t   np;               /* players (porotos: 2 to 4)                */
    uint8_t   best;             /* tennis: best of 1, 3 or 5 sets           */
    uint8_t   golden;           /* tennis: golden point at deuce            */
    int16_t   target;           /* truco 15/30, porotos 0 (none)/15/30/40   */
    int16_t   pad;
} mr_mode_t;

typedef struct {
    mr_mode_t m[MR_NMODES];
} mr_book_t;

/* --- pixels --------------------------------------------------------------- */

typedef struct {
    int            w, h;
    uint32_t      *px;          /* ARGB8888, straight alpha, PSRAM         */
    lv_image_dsc_t dsc;
} mr_img_t;

typedef struct {
    int       w, h;
    uint16_t *px;               /* RGB565: what is shown                    */
    uint16_t *bg;               /* RGB565: the bare backdrop, to restore    */
    lv_obj_t *obj;              /* the lv_canvas                            */
} mr_cv_t;

typedef struct {
    int x0, y0, x1, y1;         /* x1, y1 exclusive                         */
} mr_rect_t;

/* --- a scene -------------------------------------------------------------- */

typedef struct mr_scene mr_scene_t;

typedef struct {
    void (*build)(mr_scene_t *s);           /* draw the backdrop, make objects */
    void (*free)(mr_scene_t *s);            /* memory; LVGL objects go alone   */
    void (*sync)(mr_scene_t *s, bool anim); /* follow the model                */
    bool (*frame)(mr_scene_t *s, uint32_t now);   /* true while it moves     */
} mr_scene_ops_t;

struct mr_scene {
    const mr_scene_ops_t *ops;
    int        mode;
    mr_mode_t *m;
    lv_obj_t  *obj;             /* the scene's objects live under it         */
    mr_cv_t   *cv;              /* the canvas, the whole root                */
    int        h;               /* root height                               */
    void      *st;              /* the scene's own state                     */
};

/* --- marcador.c ------------------------------------------------------------- */

typedef struct {
    lv_obj_t   *root;
    int         h;
    lv_timer_t *timer;
    mr_book_t  *book;           /* PSRAM                                     */
    mr_cv_t     cv;
    int         mode;           /* -1: the list                              */
    mr_scene_t  scene;
    bool        scene_on;
    lv_obj_t   *list;
    lv_obj_t   *bar, *bar_title, *bar_undo;
    lv_obj_t   *sheet;          /* the menu or the winner, on top            */
    bool        sound;
    uint32_t    save_due;       /* uptime ms; 0 = nothing to save            */
    bool        anim;           /* a scene asked for frames                  */
    int         slow;           /* MR_SLOW: animations this many times slower */
    mr_img_t    thumbs[MR_NMODES];
} mr_app_t;

extern mr_app_t *mr_A;

uint32_t    mr_ms(void);
uint32_t    mr_ams(void);                       /* the clock of animations  */
void        mr_kick(void);                      /* the scene wants frames   */
void        mr_snd(int kind);                   /* MR_SND_*                 */
const char *mr_mode_name(int mode);
const char *mr_player_name(int mode, int np, int i);
uint32_t    mr_player_color(int mode, int i);
lv_obj_t   *mr_label(lv_obj_t *parent, const lv_font_t *font, uint32_t rgb, const char *txt);
lv_obj_t   *mr_btn(lv_obj_t *parent, int x, int y, int w, int h, const char *txt, uint32_t bg,
                   lv_event_cb_t cb, void *ud);
void        mr_plain(lv_obj_t *o);
/* a transparent rectangle that counts a tap for player 'who' */
lv_obj_t   *mr_zone(mr_scene_t *s, int x, int y, int w, int h, int who);
/* the "−" under a player's column */
lv_obj_t   *mr_minus(mr_scene_t *s, int x, int y, int w, int h, int who);

enum { MR_SND_UP, MR_SND_DOWN, MR_SND_WIN, MR_SND_UNDO };

/* --- mr_model.c ------------------------------------------------------------- */

void  mr_book_defaults(mr_book_t *b);
void  mr_mode_defaults(mr_mode_t *m, int mode);
bool  mr_book_load(mr_book_t *b);
bool  mr_book_save(const mr_book_t *b);
/* every change: true if it changed something (the caller syncs and saves) */
bool  mr_add(mr_mode_t *m, int mode, int who, int delta);
bool  mr_point(mr_mode_t *m, int who);           /* tennis and padel     */
bool  mr_undo(mr_mode_t *m);
bool  mr_new_game(mr_mode_t *m, int mode, bool wins_too);
bool  mr_swap_server(mr_mode_t *m);
void  mr_rejudge(mr_mode_t *m, int mode);        /* after an option changed */
bool  mr_is_tennis(int mode);
bool  mr_tiebreak(const mr_snap_t *s);
int   mr_serving(const mr_snap_t *s);            /* who serves the next point */
int   mr_need_sets(const mr_mode_t *m);
const char *mr_tennis_pts(const mr_mode_t *m, int who);
int   mr_cap(const mr_mode_t *m, int mode);      /* the highest score     */

/* --- mr_px.c ---------------------------------------------------------------- */

void    *mr_alloc(size_t n);                     /* PSRAM, zeroed */
void     mr_free(void *p);

bool     mr_img_new(mr_img_t *im, int w, int h);
void     mr_img_free(mr_img_t *im);
void     mr_img_clear(mr_img_t *im);
void     mr_img_over(mr_img_t *im, int x, int y, uint32_t rgb, float a);
void     mr_img_disc(mr_img_t *im, float cx, float cy, float r, uint32_t rgb, float a);
void     mr_img_capsule(mr_img_t *im, float ax, float ay, float bx, float by, float r, uint32_t rgb,
                        float a);
void     mr_img_rrect(mr_img_t *im, float x, float y, float w, float h, float rad, uint32_t rgb, float a);
void     mr_img_shadow(mr_img_t *im, int dx, int dy, int blur, float a);
void     mr_img_glyph(mr_img_t *im, int ch, float x, float y, float w, float h, float lw, uint32_t rgb);
void     mr_img_text(mr_img_t *im, const char *s, float cx, float y, float h, float lw, uint32_t rgb);
lv_obj_t *mr_img_obj(lv_obj_t *parent, mr_img_t *im);

bool     mr_cv_init(mr_cv_t *cv, lv_obj_t *parent, int w, int h);
void     mr_cv_done(mr_cv_t *cv);
void     mr_cv_fill(mr_cv_t *cv, uint32_t rgb);
void     mr_cv_mix(mr_cv_t *cv, int x, int y, uint32_t rgb, float a);
void     mr_cv_keep(mr_cv_t *cv);                 /* px -> bg: the backdrop is done */
void     mr_cv_restore(mr_cv_t *cv, mr_rect_t r);  /* bg -> px in r             */
void     mr_cv_put(mr_cv_t *cv, const mr_img_t *im, int x, int y, mr_rect_t clip);
void     mr_cv_rrect(mr_cv_t *cv, float x, float y, float w, float h, float rad, uint32_t rgb, float a);
void     mr_cv_dirty(mr_cv_t *cv, mr_rect_t r);
void     mr_cv_all(mr_cv_t *cv);

uint32_t mr_hash(uint32_t x);
float    mr_hashf(int x, int y, uint32_t salt);  /* 0..1 */
float    mr_vnoise(float x, float y, uint32_t salt);
uint32_t mr_rgb_mix(uint32_t a, uint32_t b, float t);
uint32_t mr_rgb_scale(uint32_t c, float k);

static inline uint16_t mr_565(uint32_t c)
{
    return (uint16_t)(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F));
}
static inline uint32_t mr_888(uint16_t c)
{
    uint32_t r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
    return ((r << 3 | r >> 2) << 16) | ((g << 2 | g >> 4) << 8) | (b << 3 | b >> 2);
}
/* fminf and fmaxf are not in the firmware's symbol table */
static inline float mr_minf(float a, float b) { return a < b ? a : b; }
static inline float mr_maxf(float a, float b) { return a > b ? a : b; }
static inline float mr_clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline float mr_smooth(float e0, float e1, float x)
{
    float t = mr_clampf((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
static inline float mr_ease_out(float t)
{
    t = mr_clampf(t, 0, 1);
    return 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
}
static inline mr_rect_t mr_rect(int x, int y, int w, int h)
{
    mr_rect_t r = { x, y, x + w, y + h };
    return r;
}

void     mr_glyphs_free(void);

/* --- mr_pieces.c: pieces that land on the canvas (matches, beans) ------------ */

#define MR_POOL 10

typedef struct {
    float           x, y;       /* centre, root coordinates                   */
    const mr_img_t *im;
    uint8_t         st;
} mr_piece_t;

typedef struct {
    bool      on, out;
    int       p, k;
    uint32_t  t0;
    lv_obj_t *img;
} mr_fly_t;

typedef struct {
    mr_piece_t *pc;             /* np x cap places                             */
    int         np, cap;
    int         in_ms, out_ms;
    float       drop_x, drop_y; /* where a landing piece comes from            */
    mr_fly_t    fly[MR_POOL];
} mr_pcs_t;

bool mr_pcs_init(mr_pcs_t *P, lv_obj_t *parent, int np, int cap);
void mr_pcs_free(mr_pcs_t *P);
void mr_pcs_place(mr_pcs_t *P, int p, int k, float x, float y, const mr_img_t *im);
bool mr_pcs_sync(mr_pcs_t *P, mr_cv_t *cv, int p, int n, bool anim);   /* true: frames wanted */
bool mr_pcs_frame(mr_pcs_t *P, mr_cv_t *cv, uint32_t now);
void mr_pcs_paint_all(mr_pcs_t *P, mr_cv_t *cv);

/* thumbnails for the list, drawn by each scene's file */
void mr_thumb_truco(mr_img_t *im);
void mr_thumb_porotos(mr_img_t *im);
void mr_thumb_tenis(mr_img_t *im, bool padel);
void mr_thumb_contador(mr_img_t *im);

/* --- the scenes ------------------------------------------------------------- */

extern const mr_scene_ops_t mr_fosforos_ops, mr_porotos_ops, mr_tenis_ops, mr_contador_ops;
