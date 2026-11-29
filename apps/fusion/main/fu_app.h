/*
 * AmoledOS - Fusión: what the files share
 *
 *   fusion.c    the entry, the life cycle and the icon
 *   fu_ui.c     the screens (menu, game, panels), the input and the timer
 *   fu_core.c   the rules: sliding a line, merging, spawning, stones
 *   fu_art.c    the colours and the tiles, drawn by code into sprites
 *   fu_draw.c   the compositor: one RGB565 screen, repainted where it moved
 *   fu_save.c   preferences, records, achievements, the game in course
 *   fu_snd.c    the beeps, queued
 *
 * The rules and the logic of the game come from P4OS's Fusión (apps/sumar);
 * the drawing, the layout and the sizes are this screen's own: 368x448, one
 * finger, a touch window that ends at y = 390.
 *
 * A tile is stored as its exponent: 1 is a 2, 2 a 4, 11 a 2048. 0 is an
 * empty cell and FU_BLOCK a stone that never moves (the Bloques mode).
 *
 * fu_core.c and fu_draw.c do not know LVGL: tools/fu_harness.c builds them
 * with cc alone and checks the rules and that the dirty-rectangle repaint
 * gives the same pixels as a full one.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define FU_SCR_W     368
#define FU_SCR_H     448

#define FU_NMIN      3
#define FU_NMAX      5
#define FU_CELLS     (FU_NMAX * FU_NMAX)
#define FU_BLOCK     0xFF
#define FU_EXP_MAX   17          /* 131072: as far as a 5x5 could ever go */
#define FU_UNDO_DEPTH 4
#define FU_UNDO_MAX  5

/* The board on screen: the same square for every size, only the cells
 * change. The HUD is the band above it; nothing below it is touched. */
#define FU_BX        16
#define FU_BY        96
#define FU_BS        336

enum { FU_UP, FU_DOWN, FU_LEFT, FU_RIGHT };

enum {
    FU_MODE_CLASSIC = 0,
    FU_MODE_TIME,
    FU_MODE_BLOCKS,
    FU_MODES
};

/* ---- the rules (fu_core.c) ---- */

typedef struct {
    uint8_t  v[FU_NMAX][FU_NMAX];   /* exponent, 0 empty, FU_BLOCK */
    uint16_t id[FU_NMAX][FU_NMAX];  /* which view shows that tile */
} fu_grid_t;

/* One tile's travel in a move. 'gone' is the one swallowed by a merge: it
 * slides into the other and disappears; the one it joins grows. */
typedef struct {
    uint16_t id;
    int8_t   r0, c0, r1, c1;
    bool     gone;
} fu_slide_t;

typedef struct {
    uint16_t id;                    /* the tile that stays and grows */
    int8_t   r, c;
    uint8_t  exp;                   /* what it becomes */
} fu_merge_t;

typedef struct {
    bool       moved;
    int        nslides, nmerges;
    fu_slide_t slide[FU_CELLS];
    fu_merge_t merge[FU_CELLS / 2];
    uint32_t   points;
    uint8_t    top;                 /* biggest exponent made in this move */
} fu_move_t;

void     fu_rng_seed(uint32_t seed);
uint32_t fu_rng(void);
uint16_t fu_new_id(void);
void     fu_ids_above(uint16_t top);
bool     fu_core_move(fu_grid_t *g, int n, int dir, fu_move_t *out);
bool     fu_core_spawn(fu_grid_t *g, int n, int *r, int *c);
bool     fu_core_can_move(const fu_grid_t *g, int n);
int      fu_core_top(const fu_grid_t *g, int n);
void     fu_core_blocks(fu_grid_t *g, int n, int count);

/* ---- the game in course ---- */

typedef struct {
    fu_grid_t g;
    uint32_t  score;
    uint32_t  moves;
} fu_snap_t;

typedef struct {
    bool      active;               /* a game is on (or paused) */
    bool      over;
    uint8_t   n, mode;
    fu_grid_t g;
    uint32_t  score;
    uint32_t  moves;
    uint8_t   goal;                 /* the exponent to reach next */
    uint8_t   level;                /* goals reached */
    uint8_t   undo_left;
    bool      used_undo;            /* since the last goal (an achievement) */
    int32_t   time_ms;              /* left, in the timed mode */
    uint8_t   nundo;
    fu_snap_t undo[FU_UNDO_DEPTH];
} fu_game_t;

extern fu_game_t fu_G;

void    fu_game_new(int n, int mode, uint32_t seed);
uint8_t fu_goal_first(int n, int mode);
void    fu_value_text(uint8_t exp, int n, char *out, int len);

/* ---- colours and tiles (fu_art.c) ---- */

enum { FU_TH_CANDY, FU_TH_NEON, FU_THEMES };

/* A sprite: RGB565 and an alpha plane of the same size. */
typedef struct {
    int       w, h;
    uint16_t *px;
    uint8_t  *a;
} fu_sprite_t;

typedef struct {
    int S;                          /* a tile's side */
    int gap;                        /* between tiles, and to the board's rim */
    int ox;                         /* first tile's offset inside the board */
    int margin;                     /* a sprite is S + 2*margin: halo, shadow */
} fu_geom_t;

void        fu_geom(int n, fu_geom_t *out);
const char *fu_theme_name(int t);                   /* N_(): _() at the use */
uint32_t    fu_tile_rgb(int theme, uint8_t exp);    /* a tile's main colour */
uint32_t    fu_goal_rgb(uint8_t exp);               /* legible on black */

/* The tile sprites of one theme at one size, made on first use. */
void               fu_art_setup(int theme, int n);
const fu_sprite_t *fu_art_tile(uint8_t exp);
void               fu_art_free(void);
/* A tile with a letter instead of a number, for the menu's title. Freed by
 * the caller with fu_sprite_free(). */
bool fu_art_letter(fu_sprite_t *out, const char *utf8_glyph, int side, uint32_t rgb);
void fu_sprite_free(fu_sprite_t *s);

/* ---- the compositor (fu_draw.c) ---- */

typedef struct { int16_t x0, y0, x1, y1; } fu_rect_t;   /* x1, y1 exclusive */

#define FU_MAX_RECTS 12
#define FU_NVIEWS    (FU_CELLS * 2)

enum { FU_POP_NONE, FU_POP_MERGE, FU_POP_SPAWN };

/* What the compositor draws of one tile: the sprite, where its top-left
 * goes (of the tile, not of the sprite with its margin) and how big. */
typedef struct {
    const fu_sprite_t *spr;
    int16_t x, y;
    uint16_t scale;                 /* 256 = 1 */
    uint8_t  layer;                 /* drawn in order: 0 still, 1 moving, 2 popping */
    bool     on;
} fu_vis_t;

typedef struct {
    uint16_t *fb, *bg;              /* FU_SCR_W x FU_SCR_H */
    int       margin;
    fu_vis_t  now[FU_NVIEWS], drawn[FU_NVIEWS];
    fu_rect_t dirty[FU_MAX_RECTS];
    int       ndirty;
    bool      all;                  /* repaint everything next time */
} fu_comp_t;

void fu_comp_init(fu_comp_t *c, uint16_t *fb, uint16_t *bg);
void fu_comp_mark(fu_comp_t *c, fu_rect_t r);           /* bg changed there */
/* Repaints what changed between 'drawn' and 'now' plus what was marked;
 * returns how many rectangles, written to out, for the screen to flush. */
int  fu_comp_frame(fu_comp_t *c, fu_rect_t *out, int max);
void fu_comp_full(fu_comp_t *c);                         /* the whole screen from scratch */

/* Painting on a buffer (the background): */
void fu_fill(uint16_t *buf, int x0, int y0, int w, int h, uint32_t rgb);
void fu_rrect(uint16_t *buf, int x0, int y0, int w, int h, int rad, uint32_t rgb, int opa);
void fu_rring(uint16_t *buf, int x0, int y0, int w, int h, int rad, int th, uint32_t rgb, int opa);
void fu_blit(uint16_t *buf, const fu_sprite_t *s, int x, int y, int scale256, fu_rect_t clip);
void fu_icon_pause(uint16_t *buf, int cx, int cy, int size, uint32_t rgb);
void fu_icon_undo(uint16_t *buf, int cx, int cy, int size, uint32_t rgb);
uint16_t fu_565(uint32_t rgb);

/* ---- sounds (fu_snd.c) ---- */

enum { FU_S_SLIDE, FU_S_MERGE, FU_S_SPAWN, FU_S_GOAL, FU_S_OVER, FU_S_UNDO, FU_S_DENY,
       FU_S_TICK, FU_S_TAP, FU_S_RECORD };
void fu_snd_enable(bool on);
void fu_snd_play(int snd, int arg);         /* arg: the exponent for merges */
void fu_snd_tick(void);
void fu_snd_stop(void);

/* ---- saved things (fu_save.c) ---- */

typedef struct {
    uint8_t  n, mode, theme;
    bool     sound;
    uint32_t ach;                   /* achievements, a bit each */
    uint8_t  themes_used;
} fu_prefs_t;

extern fu_prefs_t fu_P;

void     fu_prefs_load(void);
void     fu_prefs_save(void);
uint32_t fu_record(int n, int mode);
uint8_t  fu_record_tile(int n, int mode);
bool     fu_record_offer(int n, int mode, uint32_t score, uint8_t tile);  /* true: new record */
void     fu_game_save(void);
bool     fu_game_load(void);
void     fu_game_forget(void);
bool     fu_game_saved(void);

enum {
    FU_ACH_128, FU_ACH_512, FU_ACH_1024, FU_ACH_2048, FU_ACH_POCKET, FU_ACH_CLEAN,
    FU_ACH_TRIPLE, FU_ACH_CLOCK, FU_ACH_STONES, FU_ACH_MARATHON, FU_ACH_THEMES,
    FU_ACHS
};
const char *fu_ach_title(int i);            /* N_(): _() at the use */
const char *fu_ach_text(int i);
