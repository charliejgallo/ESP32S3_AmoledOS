/*
 * BOLOS - the picture
 *
 * The lane seen from behind the ball: a camera that looks straight down the
 * lane, so every row of the screen is one distance and the floor is a row
 * of a baked texture stretched across it (the Mode 7 of the old consoles,
 * without the turn). Walls, the pit and the masking unit are planes worked
 * out the same way. On it, back to front: the reflections on the oil, the
 * shadows, the pins (each a stack of shaded slices along its axis, so it
 * can lie, tumble and fly at any angle) and the ball (every pixel of it a
 * normal turned into the ball's own frame, for its swirl and its holes).
 * Then the scoresheet and the words, rendered once into masks.
 *
 * Pixels are RGB565 in the panel's byte order (high byte first), written
 * byte by byte: gcc on the board would otherwise call byte-swap helpers
 * the firmware does not lend.
 */
#pragma once

#include "bo_game.h"
#include "bo_phys.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BO_W 368
#define BO_H 448

void *bo_malloc(size_t n);              /* PSRAM on the board */

typedef struct {
    float cx, cy, h;                    /* where the eye is (x, y along the lane, height) */
    float F;                            /* focal length, px */
    float hz;                           /* the horizon's row (it may be off the screen) */
    float ccol;                         /* the centre's column */
} bo_cam_t;

typedef struct {
    uint8_t *a;
    int16_t  w, h;
} bo_mask_t;

enum {
    BO_MSG_NONE, BO_MSG_STRIKE, BO_MSG_SPARE, BO_MSG_SPLIT, BO_MSG_GUTTER, BO_MSG_DOUBLE, BO_MSG_TURKEY,
    BO_MSG_PERFECT, BO_MSG_COUNT, BO_MSG_MISS, BO_MSG_N
};

enum {
    BO_HINT_NONE, BO_HINT_HOLD, BO_HINT_SWING, BO_HINT_WRIST, BO_HINT_FINGER, BO_HINT_WEAK, BO_HINT_SHORT,
    BO_HINT_NOSWING, BO_HINT_TAPWRIST, BO_HINT_N
};

enum { BO_WORD_KMH, BO_WORD_PINS, BO_WORD_ONEPIN, BO_WORD_N };

#define BO_TEX_ROWS 880
#define BO_TEX_W0   352

typedef struct {
    uint16_t *tex[3];                   /* the floor, three widths, panel order */
    int       tw[3];
    uint16_t *bg;                       /* the empty lane for a camera that stands still */
    bo_cam_t  bg_cam;
    bool      bg_ok;
    /* masks: the sheet's marks, its totals, the big digits, the words */
    bo_mask_t mark[13];                 /* 0-9, X, /, - */
    bo_mask_t tot[10];
    bo_mask_t big[10];
    bo_mask_t msg[BO_MSG_N];
    bo_mask_t hint[BO_HINT_N];
    bo_mask_t word[BO_WORD_N];
    /* scratch for the background, a column each */
    float     colx[BO_W];               /* the ray's slope */
    float     dzw[BO_W];                /* the depth it meets a side wall, or -1 */
    uint8_t   cls[BO_W], fold[BO_W], bulb[BO_W], wave[BO_W];
    uint16_t  wallpal[BO_W][6];
} bo_art_t;

enum { BO_ARM_NONE, BO_ARM_HAND, BO_ARM_WRIST, BO_ARM_FINGER };

typedef struct {
    bo_cam_t cam;
    bool     cam_still;                 /* the background may come from the cache */
    const bo_phys_t  *ph;
    const bo_score_t *sc;
    int      ball_kind;
    bool     show_ball;
    bool     show_aim;
    float    aim_x, target_x;
    int      armed;                     /* BO_ARM_* */
    float    arm_t;                     /* seconds since */
    float    arm_left;                  /* wrist: what is left of the window, 1..0 */
    int      msg;
    float    msg_t;
    int      count;                     /* BO_MSG_COUNT: the pins */
    int      hint;
    float    hint_t;
    float    kmh;                       /* >0: shown */
    bool     show_map;
    uint16_t map_mask;                  /* standing */
    int      cur_frame;
    float    sweep_y, sweep_z;          /* the sweep bar, z < 0 hidden */
    float    lift_z;                    /* standing pins lifted by the pinsetter */
    uint16_t lift_mask;                 /* which */
    float    fade;                      /* 0..1 to black */
    bool     no_hud;                    /* no sheet, no aim (the menu's backdrop) */
} bo_view_t;

bool bo_art_bake(bo_art_t *a);          /* the floor: in the worker, it takes a while */
void bo_art_free(bo_art_t *a);
void bo_render(bo_art_t *a, const bo_view_t *v, uint16_t *fb);
/* where a point of the world lands on the screen; false behind the eye */
bool bo_project(const bo_cam_t *c, float x, float y, float z, float *sx, float *sy, float *sc);
/* the lane's x under a screen column at a distance down the lane */
float bo_unproject_x(const bo_cam_t *c, float sx, float y);
void bo_cam_aim(bo_cam_t *c);
void bo_cam_pins(bo_cam_t *c);
void bo_cam_mix(bo_cam_t *out, const bo_cam_t *a, const bo_cam_t *b, float t);

/* the four balls */
#define BO_BALLS 4
extern const uint32_t bo_ball_col[BO_BALLS][2];
