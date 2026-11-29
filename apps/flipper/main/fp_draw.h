/*
 * FLIPPER - the picture
 *
 * The table is painted once, when the app opens, into a background of the
 * whole table (368 x 720, RGB565 in the panel's byte order, 518 KB of
 * PSRAM): every wall a neon tube with its halo, the bumpers, the slings,
 * the ramp, and every lamp switched off. Lit lamps, flashes and the drop
 * targets standing are small additive sprites baked at the same time.
 *
 * A frame is the background's rows under the camera (one memcpy: the table
 * is as wide as the screen), then what moves: lamps that are lit, flashes,
 * drop targets, the flippers and the balls (drawn from their shapes, not
 * from sprites), the plunger, and the score, the ball number and the
 * messages on top. Everything is written in the panel's byte order so the
 * frame goes to the panel as it is (aos_hal_display_blit).
 *
 * Text comes in as masks rendered by LVGL from _() strings (flipper.c);
 * nothing here knows LVGL.
 */
#pragma once

#include "fp_game.h"

#define FP_SCR_W 368
#define FP_SCR_H 448

typedef struct {
    uint8_t *a;                 /* alpha, w*h */
    int16_t  w, h;
} fp_mask_t;

/* an additive sprite: native RGB565 added channel by channel (glow) */
typedef struct {
    int16_t   x, y, w, h;       /* table coordinates of its top-left */
    uint16_t *px;
} fp_spr_t;

enum {
    W_BALL,                     /* "BOLA" */
    W_HINT,                     /* drag the plunger down */
    W_LOGO,
    W_N
};

typedef struct {
    uint16_t  *bg;              /* FP_W * FP_H, panel byte order */
    uint8_t   *over;            /* 1 bit a pixel: ramp rails, drawn over a ball under them */
    fp_spr_t   lamp_on[LA_N];
    fp_spr_t   bump_flash[3];
    fp_spr_t   sling_flash[2];
    fp_spr_t   drop_up[3];
    /* text, from the app: masks, and their halos made here */
    fp_mask_t  dig[10];         /* the score's digits */
    fp_mask_t  sdig[11];        /* small digits and 'x' (10) */
    fp_mask_t  ldig[10];        /* lamp digits, baked into the table */
    fp_mask_t  msg[MSG_N];
    fp_mask_t  msg_glow[MSG_N];
    fp_mask_t  word[W_N];
    fp_mask_t  word_glow[W_N];
    bool       ready;
} fp_art_t;

/* paints the table and bakes the sprites; seconds of work on the board,
 * so it runs in the worker. The masks must be in place before. */
bool fp_art_bake(fp_art_t *a, const fp_table_t *t);
void fp_art_free(fp_art_t *a);

typedef struct {
    float cam;                  /* table row at the top of the screen       */
    int   shake_x, shake_y;     /* px, a nudge                              */
    bool  hint;                 /* show how to launch                       */
    bool  hud;                  /* score and ball on top                    */
} fp_view_t;

/* one frame into fb (FP_SCR_W x FP_SCR_H, panel byte order) */
void fp_render(const fp_art_t *a, const fp_game_t *g, const fp_view_t *v, uint16_t *fb);

/* where the camera wants to be for this state of the game */
float fp_cam_target(const fp_game_t *g, float cam);
