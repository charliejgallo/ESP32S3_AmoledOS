/*
 * BASTION - a battle on the screen: the scene (bs_scene.c) and the HUD
 * with what the player does on it (bs_hud.c). Both only fill the frame's
 * list (bs_gfx.h); both run on the battle's thread.
 *
 * The HUD's words are copied when the battle starts and when the app
 * comes back to the front (bs_hud_strings, on LVGL's thread): the
 * catalogue belongs to the app in front and may go while the battle's
 * thread still draws.
 */
#pragma once

#include "bs_art.h"
#include "bs_game.h"
#include "bs_gfx.h"

#include <stdbool.h>
#include <stdint.h>

#define BS_TOP_H    40          /* the bar on top                          */
#define BS_BTN_Y    388         /* the powers and the wave's button, below */
#define BS_MAX_BTN  24

enum {
    ACT_NONE, ACT_SPEED, ACT_PAUSE, ACT_WAVE, ACT_POWER, ACT_PICK, ACT_UPGRADE, ACT_SELL, ACT_MODE
};

enum {
    STR_WAVE, STR_CALL, STR_UPGRADE, STR_SELL, STR_MAX, STR_FIRST, STR_STRONG, STR_WEAK, STR_NEAR, STR_DMG,
    STR_RANGE, STR_KILLS, STR_LEFT, STR_HINT_PAD, STR_HINT_BUILD, STR_HINT_AIM, STR_HINT_WAVE, STR_NO_CREDITS,
    STR_BOSS, STR_JAMMED, STR_PER_WAVE, STR_PER_SEC, STR_LAST, STR_AIR, STR_GROUND, STR_BOOST, STR_FINAL, STR_HINT_AIR,
    STR_MILE, STR_MILE_PAY, STR_HINT_PICK, STR_N
};

typedef struct {
    int16_t x, y, w, h;
    uint8_t act, arg, enabled;
} bs_btn_t;

typedef struct {
    int      sel;               /* the pad chosen, -1 none                 */
    int      pick;              /* the tower chosen in the build grid      */
    int      aim;               /* the power waiting for a place           */
    int      speed;             /* 1..3                                    */
    int      panel_y, panel_h;  /* the chosen pad's panel, h 0: none; it
                                   opens on the half the pad is not in     */
    int      cols, cell_w, cell_h;  /* the build grid's cells              */
    bs_btn_t btn[BS_MAX_BTN];
    int      nbtn;
    bool     want_pause;
    float    t;
    char     hint[120];
    float    hint_t;
    int      seen_wave;         /* for the "wave N" banner                 */
    float    banner_t;
    int      seen_miles;        /* and for a goal's, in the mode without end */
    float    mile_t;
    /* the words, copied (see above) */
    char     str[STR_N][72];
    char     tw_name[TW_N][40], tw_desc[TW_N][96];
    char     al_name[AL_N][28];
    char     pw_name[PW_N][32];
} bs_ui_t;

void bs_ui_init(bs_ui_t *ui);
void bs_hud_strings(bs_ui_t *ui);
/* the buttons of this frame, from what is selected */
void bs_hud_layout(bs_ui_t *ui, const bs_game_t *g);
void bs_hud_tap(bs_ui_t *ui, bs_game_t *g, int x, int y);
void bs_hud_draw(bs_gfx_t *gf, const bs_art_t *art, const bs_ui_t *ui, const bs_game_t *g);
void bs_scene_draw(bs_gfx_t *gf, const bs_art_t *art, const bs_ui_t *ui, const bs_game_t *g);
