/*
 * LUMBRE - what every file of the game shares
 *
 * The files:
 *   lumbre.c     the app: life cycle, the canvas, the frame, the screens
 *   lmb_pack.c   the art, read from lumbre.pak into PSRAM by a short task
 *   lmb_data.c   the tables: classes, monsters, items, props, themes
 *   lmb_gen.c    a floor: rooms, caves, water, lava, things, monsters
 *   lmb_fov.c    shadowcasting: what the hero sees, what each light reaches
 *   lmb_game.c   the rules: turns, combat, monsters' minds, items, skills
 *   lmb_render.c the picture: albedo, lights, fog, figures, particles
 *   lmb_ui.c     LVGL over the canvas: the HUD, the bag, the menus
 *   lmb_input.c  one finger: taps, swipes, long presses; aiming; paths
 *   lmb_snd.c    the sounds, synthesised when the app opens
 *   lmb_save.c   the run and the camp, one file on the card
 *
 * Ported from P4OS (apps/lumbre there): the rules, the floors and the art's
 * scripts are the same; the picture, the HUD and the hands are this
 * watch's. A cell is 20 px of the canvas (32 in P4OS), shown x2.
 */
#pragma once

#include "lvgl.h"
#include "aos_gesture.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LMB_TAG      "lumbre"
#define LMB_T        20          /* a cell, in canvas pixels (x2 on the screen) */
#define LMB_S(v)     ((v) * LMB_T / 32.0f)   /* a length of P4OS's 32 px cell, here */
#define LMB_NODE     10          /* light nodes: every half cell */
#define LMB_ZOOM     2           /* canvas pixel -> screen pixels */
#define LMB_CW       184         /* the canvas: the whole screen in halves */
#define LMB_CH       224
#define LMB_MW       40
#define LMB_MH       40
#define LMB_FPS      20          /* the frame timer; turns do not need more */
#define LMB_FLOORS   12
#define LMB_MAXENT   56
#define LMB_MAXFI    72          /* items lying on the floor */
#define LMB_INV      12
#define LMB_MAXLIGHT 72
#define LMB_LRAD     8           /* the furthest a light's visibility mask reaches, in cells */
#define LMB_LOG      2
#define LMB_SAVE_VER 1          /* AmoledOS's own: the camp and the run in one file */

void *lmb_alloc(size_t n);       /* PSRAM, zeroed */
void  lmb_free(void *p);

/* ---- the art (lmb_pack.c) ---------------------------------------------- */

typedef struct {
    int16_t  x, y;
    uint16_t w, h;
    uint32_t data;               /* from the start of the set */
    uint8_t  nglow, pad[3];
    struct { int16_t x, y; uint8_t r, R, G, B; } glow[4];
} lmb_frame_t;

typedef struct {
    uint16_t n, fw, fh;
    int16_t  ax, ay;
    uint16_t flags;
    lmb_frame_t f[];
} lmb_set_t;

static inline const uint16_t *lmb_px(const lmb_set_t *s, int i)
{
    return (const uint16_t *)((const uint8_t *)s + s->f[i].data);
}
static inline const uint8_t *lmb_fl(const lmb_set_t *s, int i)
{
    return (const uint8_t *)((const uint8_t *)s + s->f[i].data) + s->f[i].w * s->f[i].h * 2;
}

void lmb_pack_free(void);
const lmb_set_t *lmb_set(const char *name);       /* NULL if missing */
bool lmb_pack_ok(void);

/* the anims a figure has */
enum { AN_IDLE, AN_MOVE, AN_ATTACK, AN_CAST, AN_HURT, AN_DEATH, AN_N };

/* ---- the world ---------------------------------------------------------- */

enum { TH_CRYPT, TH_CAVES, TH_FLOODED, TH_FORGE, TH_N };

enum {
    C_WALL, C_FLOOR, C_DOOR, C_DOOROPEN, C_STAIRS, C_WATER, C_DEEP, C_LAVA, C_ALTAR,
};

enum {                           /* cell flags */
    F_SEEN = 1, F_VIS = 2, F_ROOM = 4, F_LIT = 8, F_SOLID = 16, F_NOSPAWN = 32, F_BLOOD = 64,
};

enum {
    P_NONE, P_TORCH, P_CANDLES, P_COFFIN, P_BONES, P_ALCOVE, P_COBWEB, P_URN, P_PILLAR,
    P_SHROOMS, P_SHROOMS2, P_CRYSTALS, P_STALAG, P_ROOTS, P_COLUMN, P_STATUE, P_WEED, P_SHELLS,
    P_ANVIL, P_BRAZIER, P_CHAINS, P_BARREL, P_CRATE, P_CHEST, P_CHEST_OPEN, P_LANTERN, P_CAMPFIRE,
    P_N
};

enum { PK_WALL, PK_DECAL, PK_SOLID, PK_FLOOR };   /* where a prop sits */

typedef struct {
    const char *set;             /* "p.torch" */
    uint8_t kind;
    uint8_t anim;                /* frames to loop, 0 still */
    uint8_t lrad;                /* light radius in cells, 0 none */
    uint32_t lrgb;               /* its colour */
    uint8_t lpow;                /* strength x 1/100 */
    uint8_t var;                 /* frames that are variants (bones) */
} lmb_propdef_t;
extern const lmb_propdef_t lmb_props[P_N];

typedef struct {
    uint8_t t, prop, var, fl;
} lmb_cell_t;

/* ---- monsters ------------------------------------------------------------ */

enum {
    M_RAT, M_SKELETON, M_WRAITH, M_BAT, M_SPITCAP, M_SLUG, M_BEETLE, M_DROWNED, M_EEL, M_TOAD,
    M_IMP, M_AUTOMATON, M_SLAG, M_SLAGLING,
    M_ABBESS, M_MYCEL, M_KING, M_SMITH,
    M_N,
    M_HERO = 255,
};

enum {                           /* what a monster is and does */
    MF_FAST = 1, MF_SLOW = 2, MF_FLEE = 4, MF_PHASE = 8, MF_ERRATIC = 16, MF_STILL = 32,
    MF_RANGED = 64, MF_UNDEAD = 128, MF_FLY = 256, MF_SWIM = 512, MF_CHARGE = 1024, MF_SPLIT = 2048,
    MF_LEAP = 4096, MF_BOSS = 8192, MF_REVIVE = 16384, MF_SHY = 32768,
};

typedef struct {
    const char *name;            /* N_() */
    const char *desc;            /* N_(): what it does, for a long press */
    const char *set;             /* "m.rat" */
    int16_t hp;
    uint8_t dmin, dmax, armor;
    uint8_t speed;               /* energy per tick: 10 normal */
    uint8_t acc;                 /* % to hit */
    uint8_t xp;
    uint32_t flags;
    uint8_t themes;              /* bit per theme it lives in */
    uint8_t depth;               /* first floor it shows up */
    uint8_t ghost;               /* drawn see-through */
    uint32_t glow;               /* a light it carries, 0 none */
    uint8_t big;                 /* a boss: twice the size */
} lmb_mondef_t;
extern const lmb_mondef_t lmb_mons[M_N];

/* ---- items ------------------------------------------------------------------ */

enum { IK_NONE, IK_POTION, IK_SCROLL, IK_WEAPON, IK_ARMOR, IK_RING, IK_GOLD, IK_EMBER };
enum { PO_HEAL, PO_EMBER, PO_VIGOR, PO_LIGHT, PO_POISON, PO_BLAST, PO_N };
enum { SC_MAP, SC_JUMP, SC_SLEEP, SC_N };
enum { WP_SWORD, WP_AXE, WP_MACE, WP_DAGGERS, WP_STAFF, WP_HAMMER, WP_N };
enum { AR_LEATHER, AR_MAIL, AR_PLATE, AR_ROBE, AR_N };
enum { RG_LIFE, RG_EMBER, RG_LIGHT, RG_MIGHT, RG_N };

/* the frame of each item's picture in the "items" set */
#define ICO_POTION   0
#define ICO_SCROLL   6
#define ICO_WEAPON   9
#define ICO_ARMOR    15
#define ICO_RING     19
#define ICO_GOLD     23
#define ICO_EMBER    24

typedef struct {
    uint8_t kind, sub;
    int8_t  plus;
    uint8_t qty;
} lmb_item_t;

typedef struct {
    int8_t x, y;
    lmb_item_t it;
} lmb_fitem_t;

/* ---- heroes ------------------------------------------------------------------- */

enum { CL_GUARD, CL_SHADE, CL_WITCH, CL_LAMP, CL_N };

typedef struct {
    const char *name;            /* N_() */
    const char *title;           /* N_() "la Guardiana" */
    const char *desc;            /* N_() */
    const char *set;             /* "h.guard" */
    const char *skill[2];        /* N_() */
    const char *skill_desc[2];   /* N_() */
    uint8_t icon[2];             /* frames of the "icons" set */
    uint8_t cost[2];             /* embers */
    int16_t hp;
    uint8_t ember;
    uint8_t light;
    uint8_t weapon, armor;
    uint32_t glow;               /* the light its gear carries (the staff, the lantern) */
} lmb_classdef_t;
extern const lmb_classdef_t lmb_classes[CL_N];

/* ---- the run ------------------------------------------------------------------- */

typedef struct {
    uint8_t type;                /* M_* or M_HERO */
    uint8_t alive;
    int8_t  x, y;
    int16_t hp, hpmax;
    int16_t energy;
    uint8_t awake, flee;
    uint8_t stun, frozen, poison, burn, sleep;
    uint8_t cd, phase, splits, revive;
    int8_t  tx, ty;              /* where it last saw the hero */
    uint8_t submerged;
    uint8_t pad;
} lmb_ent_t;

typedef struct {
    uint32_t seed;               /* the run's */
    uint8_t  daily;
    uint8_t  cls;
    uint8_t  depth;              /* 1..12 */
    uint8_t  theme;
    uint8_t  state;              /* 0 playing, 1 dead, 2 won */
    uint8_t  w, h;
    lmb_cell_t map[LMB_MH][LMB_MW];
    uint8_t  hazard[LMB_MH][LMB_MW];   /* fire on the floor: turns left */
    lmb_ent_t e[LMB_MAXENT];     /* [0] is the hero */
    int      ne;
    lmb_fitem_t fi[LMB_MAXFI];
    int      nfi;
    /* the hero */
    int16_t  hpmax0;             /* without the ring */
    uint8_t  level;
    uint16_t xp;
    int16_t  ember, embermax0;
    uint8_t  might;              /* potions of strength and levels: + damage */
    uint8_t  light0;
    uint8_t  light_t;            /* turns of the potion of light */
    uint8_t  guard_t, invis_t;
    lmb_item_t inv[LMB_INV];
    int8_t   eq_w, eq_a, eq_r;   /* index into inv, -1 none */
    uint8_t  po_map[PO_N];       /* appearance (colour) -> kind */
    uint8_t  po_known[PO_N];     /* by kind */
    uint8_t  sc_map[SC_N];
    uint8_t  sc_known[SC_N];
    uint16_t gold;
    uint16_t shards;             /* embers of the Ascua: kept after death */
    uint16_t kills;
    uint32_t turns;
    uint16_t regen_hp, regen_em;
    uint8_t  lanterns;           /* placed on this floor */
    uint8_t  boss_alive;
    uint8_t  killer;             /* M_* that ended the run */
    uint8_t  perk_hp, perk_em, perk_bag;
    uint8_t  pad[2];
} lmb_game_t;

/* ---- the app -------------------------------------------------------------------- */

enum { SCR_TITLE, SCR_GAME };

enum {                           /* a figure's animation, on screen */
    FX_NUM, FX_BOLT, FX_BURST, FX_TEXT,
};

typedef struct {
    float vx, vy;                /* drawn here, canvas pixels of the world */
    float lx, ly;                /* a lunge toward a target */
    uint32_t lunge_t0;
    uint8_t anim, facing;        /* facing 1 = left */
    uint32_t anim_t0;
    uint32_t flash_t0;
    uint32_t dead_t0;            /* dissolving */
    uint8_t dying;
    float sx, sy;                /* where the move started */
    uint32_t move_t0;
    uint8_t shown;
} lmb_vis_t;

typedef struct {
    float x, y, vx, vy;
    uint16_t life, age;
    uint32_t rgb;
    uint8_t kind;                /* 0 spark, 1 ember rising, 2 spore, 3 drip, 4 smoke, 5 blood */
} lmb_part_t;

typedef struct {
    uint8_t kind;
    float x0, y0, x1, y1;
    uint32_t t0, dur;
    uint32_t rgb;
    int16_t val;
    char txt[8];
} lmb_fx_t;

typedef struct {
    int16_t x, y;                /* world pixels */
    uint8_t cx, cy;              /* its cell */
    uint8_t rad;                 /* cells */
    uint8_t r, g, b;
    uint8_t pow;                 /* x 1/100 */
    uint8_t flick;
    uint8_t dyn;                 /* moves with someone: recomputed every turn */
    uint8_t vis[2 * LMB_LRAD + 1][2 * LMB_LRAD + 1];
} lmb_light_t;

#define LMB_MAXPART 160
#define LMB_MAXFX   40

typedef struct lmb_app_s {
    lv_obj_t *root;
    int cw, ch;                  /* the canvas being drawn: a band of fb */
    uint16_t *px;                /* its first pixel */
    uint16_t *fb;                /* the canvas, LMB_CW x LMB_CH, RGB565, PSRAM */
    uint16_t *big;               /* x2, the screen's 368 x 448: the lv_canvas's buffer */
    lv_obj_t *canvas;
    int band_y0, band_h;         /* the rows of fb the last frame drew, to blow up */
    lv_timer_t *timer;
    bool hidden;
    bool loading;                /* the pack is still coming off the card */
    bool closing;
    uint8_t screen;
    uint32_t now;                /* ms, game time (stops in the pause) */
    uint32_t last_tick;

    lmb_game_t *g;               /* the run, in PSRAM */
    bool have_run;

    /* the picture */
    uint16_t *alb;               /* the floor's albedo: w*T x h*T */
    int aw, ah;
    bool alb_dirty;
    float camx, camy;
    int viewx, viewy, vieww, viewh; /* the part of the canvas the map shows in */
    lmb_vis_t vis[LMB_MAXENT];
    lmb_light_t *lights;
    int nlights;
    int nstatic;
    lmb_part_t part[LMB_MAXPART];
    int npart;
    lmb_fx_t fx[LMB_MAXFX];
    uint8_t *mist;               /* 128 x 128 */
    uint16_t *nodes;             /* light nodes: r, g, b per node, 8.8 */
    int nodes_cap;
    uint32_t shake_t0;
    uint8_t shake;
    uint32_t anim_until;         /* input waits until the moves are drawn */
    uint32_t seq_t;              /* blows of a turn play one after another from here */
    uint16_t *memlut;            /* RGB565 -> its remembered, dim blue self */
    uint16_t *lava_nodes;        /* the glow of lava, baked for the floor */
    uint32_t seed_fx;
    uint8_t cellvis_light[LMB_MH][LMB_MW]; /* light at each cell, 0..255, for sight */
    uint32_t still_t;            /* since when nothing has moved: the frame slows down */
    uint32_t drawn_t;

    /* input */
    aos_gesture_t *gest;
    uint8_t aiming;              /* 0 no, 1 skill 1, 2 skill 2 */
    int8_t aim_x, aim_y;
    int8_t path[LMB_MW * 2][2];
    int npath, ipath;
    uint32_t path_t;
    float drag_x0, drag_y0, drag_dx, drag_dy;
    bool dragging;
    uint32_t gesture_t;          /* the last swipe, to drop its echo from the chip */
    int8_t hover_x, hover_y;
    bool want_exit;
    bool want_pause;             /* the physical button, acted on in the frame */
    bool ended;

    /* the HUD */
    lv_obj_t *hud_top, *hud_bot;
    lv_obj_t *hp_bar, *hp_lbl, *em_bar, *em_lbl, *depth_lbl;
    lv_obj_t *btn[5];
    lv_obj_t *btn_img[5];
    lv_obj_t *log_lbl[LMB_LOG];
    char log[LMB_LOG][96];
    uint32_t log_t[LMB_LOG];
    uint32_t log_col[LMB_LOG];
    lv_obj_t *panel;
    uint8_t panel_kind;
    int8_t panel_sel;            /* the item picked in the bag */
    lv_obj_t *title_box;
    lv_obj_t *load_lbl;
    lv_obj_t *banner;
    uint32_t banner_t0;
    lv_image_dsc_t icon_dsc[16];
    uint8_t *icon_buf[16];
    lv_image_dsc_t item_dsc[25];
    uint8_t *item_buf[25];
    bool hud_dirty;
    int title_sel;               /* the class on the title */
    uint32_t death_t0;

    /* the camp's progress (in the save file) */
    uint16_t shards;             /* to spend */
    uint8_t unlocked;            /* bit per class */
    uint8_t perk_hp, perk_em, perk_bag;
    uint8_t best_depth, wins;
    uint16_t runs;
    uint32_t daily_date, daily_best;
    bool sound;

    /* measuring */
    uint32_t fps_t0, frames, draw_us, draw_max, push_px;
} lmb_app_t;

extern lmb_app_t *lmb_A;

enum { PANEL_NONE, PANEL_BAG, PANEL_PAUSE, PANEL_INFO, PANEL_END, PANEL_CAMP, PANEL_HELP, PANEL_CONFIRM };

/* lumbre.c */
void lmb_new_run(lmb_app_t *a, int cls, bool daily);
void lmb_to_title(lmb_app_t *a);
void lmb_enter_floor(lmb_app_t *a);
void lmb_show_floor(lmb_app_t *a);
uint32_t lmb_today(void);
void lmb_prefs_save(lmb_app_t *a);

/* lmb_data.c */
const char *lmb_item_name(const lmb_game_t *g, const lmb_item_t *it, char *buf, int n);
const char *lmb_item_desc(const lmb_game_t *g, const lmb_item_t *it, char *buf, int n);
int lmb_item_icon(const lmb_game_t *g, const lmb_item_t *it);
void lmb_weapon_dmg(const lmb_item_t *it, int *lo, int *hi);
int lmb_armor_def(const lmb_item_t *it);
extern const char *const lmb_theme_names[TH_N];
extern const uint32_t lmb_theme_ambient[TH_N];
extern const char *const lmb_theme_sets[TH_N];

/* lmb_gen.c */
uint32_t lmb_rng(uint32_t *s);
int lmb_rnd(uint32_t *s, int n);           /* 0..n-1 */
int lmb_range(uint32_t *s, int lo, int hi); /* lo..hi */
void lmb_gen_floor(lmb_game_t *g);
bool lmb_walkable(const lmb_game_t *g, int x, int y, bool for_monster);
bool lmb_opaque(const lmb_game_t *g, int x, int y);
int lmb_ent_at(const lmb_game_t *g, int x, int y);
int lmb_fitem_at(const lmb_game_t *g, int x, int y);
bool lmb_spawn_mon(lmb_game_t *g, int type, int x, int y);
bool lmb_drop_item(lmb_game_t *g, int x, int y, lmb_item_t it);
lmb_item_t lmb_random_item(lmb_game_t *g, uint32_t *rs);

/* lmb_fov.c */
typedef void (*lmb_fov_fn)(void *ctx, int x, int y, int dx, int dy);
void lmb_fov(const lmb_game_t *g, int ox, int oy, int rad, lmb_fov_fn fn, void *ctx);
bool lmb_los(const lmb_game_t *g, int x0, int y0, int x1, int y1);
void lmb_update_sight(lmb_app_t *a);
void lmb_light_compute(const lmb_game_t *g, lmb_light_t *L);

/* lmb_game.c */
int  lmb_hero_light(const lmb_game_t *g);
int  lmb_hero_hpmax(const lmb_game_t *g);
int  lmb_hero_embermax(const lmb_game_t *g);
void lmb_hero_dmg(const lmb_game_t *g, int *lo, int *hi);
int  lmb_hero_armor(const lmb_game_t *g);
bool lmb_act_move(lmb_app_t *a, int dx, int dy);   /* move, attack, open */
void lmb_act_wait(lmb_app_t *a);
bool lmb_act_context(lmb_app_t *a);                /* pick up, stairs, or wait */
bool lmb_skill_ready(lmb_app_t *a, int k, bool say);
bool lmb_skill_needs_target(lmb_app_t *a, int k);
bool lmb_skill_target_ok(lmb_app_t *a, int k, int x, int y);
void lmb_skill_use(lmb_app_t *a, int k, int x, int y);
void lmb_item_use(lmb_app_t *a, int slot);
void lmb_item_drop(lmb_app_t *a, int slot);
int  lmb_quick_potion(lmb_app_t *a);               /* the slot of the best potion to drink, -1 */
void lmb_after_turn(lmb_app_t *a);
void lmb_msg(lmb_app_t *a, uint32_t rgb, const char *fmt, ...);
bool lmb_monster_seen(lmb_app_t *a);
int  lmb_xp_next(int level);
int  lmb_score(const lmb_game_t *g);

/* lmb_render.c */
bool lmb_render_init(lmb_app_t *a);
void lmb_render_free(lmb_app_t *a);
void lmb_build_albedo(lmb_app_t *a);
void lmb_lights_rebuild(lmb_app_t *a);
void lmb_lights_dynamic(lmb_app_t *a);
void lmb_frame(lmb_app_t *a);
void lmb_title_frame(lmb_app_t *a);
void lmb_present(lmb_app_t *a);       /* blows the band up into the screen */
void lmb_vis_reset(lmb_app_t *a);
void lmb_vis_move(lmb_app_t *a, int i, int fromx, int fromy);
void lmb_vis_lunge(lmb_app_t *a, int i, int tx, int ty);
void lmb_vis_anim(lmb_app_t *a, int i, int anim);
void lmb_vis_hurt(lmb_app_t *a, int i);
void lmb_vis_die(lmb_app_t *a, int i);
void lmb_fx_num(lmb_app_t *a, int cx, int cy, int val, uint32_t rgb, uint32_t delay);
void lmb_fx_bolt(lmb_app_t *a, int x0, int y0, int x1, int y1, uint32_t rgb, uint32_t delay);
void lmb_fx_burst(lmb_app_t *a, int cx, int cy, int rad, uint32_t rgb, uint32_t delay);
void lmb_parts_burst(lmb_app_t *a, float x, float y, int n, uint32_t rgb, uint8_t kind);
void lmb_shake(lmb_app_t *a, int amount);
void lmb_cam_snap(lmb_app_t *a);
bool lmb_screen_to_cell(lmb_app_t *a, int sx, int sy, int *cx, int *cy);
int  lmb_cell_light(lmb_app_t *a, int x, int y);

/* lmb_ui.c */
void lmb_ui_build(lmb_app_t *a);
void lmb_ui_update(lmb_app_t *a);
void lmb_ui_frame(lmb_app_t *a);
void lmb_ui_icons(lmb_app_t *a);
void lmb_ui_icons_free(lmb_app_t *a);
void lmb_panel_close(lmb_app_t *a);
void lmb_panel_bag(lmb_app_t *a);
void lmb_panel_pause(lmb_app_t *a);
void lmb_panel_info(lmb_app_t *a, int x, int y);
void lmb_panel_end(lmb_app_t *a);
void lmb_panel_camp(lmb_app_t *a);
void lmb_panel_help(lmb_app_t *a);
void lmb_title_ui(lmb_app_t *a);
void lmb_banner(lmb_app_t *a, const char *big, const char *small);
void lmb_log_push(lmb_app_t *a, uint32_t rgb, const char *txt);

/* lmb_input.c */
void lmb_input_frame(lmb_app_t *a);
void lmb_input_reset(lmb_app_t *a);
void lmb_aim_start(lmb_app_t *a, int k);
void lmb_aim_cancel(lmb_app_t *a);
void lmb_touch_attach(lmb_app_t *a, lv_obj_t *obj);
bool lmb_path_to(lmb_app_t *a, int tx, int ty);
void lmb_path_stop(lmb_app_t *a);

/* lmb_snd.c */
enum {
    SND_STEP, SND_HIT, SND_MISS, SND_HURT, SND_KILL, SND_PICK, SND_GOLD, SND_DRINK, SND_STAIRS, SND_DOOR,
    SND_FIRE, SND_FROST, SND_FLASH, SND_BLINK, SND_LEVEL, SND_BOSS, SND_DEATH, SND_WIN, SND_SPIT,
    SND_CLICK, SND_BASH, SND_N
};
void lmb_snd_open(void);
void lmb_snd_close(void);
void lmb_snd_free(void);
void lmb_snd_pump(void);         /* from the frame: keeps the speaker fed */
void lmb_snd_enable(bool on);
void lmb_snd_play(int snd, int vol);

/* lmb_pack.c: the loading runs in the app's worker */
bool lmb_pack_start(void);       /* false: no pack on the card */
int  lmb_pack_poll(void);        /* 0 still reading, 1 ready, -1 failed */

/* lmb_save.c */
bool lmb_save_run(lmb_app_t *a);
bool lmb_load_run(lmb_app_t *a);
void lmb_delete_run(void);
void lmb_meta_load(lmb_app_t *a);
void lmb_meta_save(lmb_app_t *a);

/* helpers */
static inline int lmb_clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline int lmb_absi(int v) { return v < 0 ? -v : v; }
static inline int lmb_maxi(int a, int b) { return a > b ? a : b; }
static inline int lmb_mini(int a, int b) { return a < b ? a : b; }
static inline int lmb_dist(int x0, int y0, int x1, int y1)
{
    return lmb_maxi(lmb_absi(x1 - x0), lmb_absi(y1 - y0));
}
static inline uint16_t lmb_rgb565(uint32_t rgb)
{
    return (uint16_t)(((rgb >> 8) & 0xF800) | ((rgb >> 5) & 0x07E0) | ((rgb >> 3) & 0x001F));
}
