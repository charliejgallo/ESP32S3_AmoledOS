/*
 * MAREJADA - what is written over the race
 *
 * The frame goes straight to the panel, so LVGL cannot draw over it: all of
 * this is IN the frame. LVGL renders each word and figure once, when the app
 * opens; here they get a dark edge and are drawn band by band.
 */
#pragma once

#include "mj.h"
#include "mj_game.h"
#include "mj_ras.h"
#include "mj_scene.h"

/* 0: nothing; 1..127: the edge's shade; 128..255: how much of the letter */
typedef struct { uint8_t *a; int16_t w, h; } hmask_t;

#define HG_N 16                     /* 0-9 : . + - / and a space              */
#define HG_CHARS "0123456789:.+-/ "
enum { HF_BIG = 0, HF_MID, HF_SML, HF_FONTS };

enum {                              /* the words, from _() */
    HW_LAP = 0, HW_KMH, HW_GO, HW_LASTLAP, HW_FINISH, HW_MISS, HW_WRONG, HW_RELAY, HW_TIMEUP, HW_LOW, HW_BEST, HW_JUMP, HW_RESCUE,
    HW_TURBO, HW_GATES, HW_LEG, HW_TITLE, HW_N
};

typedef struct {
    hmask_t g[HF_FONTS][HG_N];
    hmask_t w[HW_N];
    /* the course on 64 x 64, 1 bit a pixel in bytes; and its scale */
    uint8_t *map;
    float    map_k, map_x, map_z;
    int      map_place;
    int      banner;                /* HW_* or -1                             */
    float    banner_t;
    uint16_t banner_col;
    float    split;                 /* the last lap's time                    */
    float    split_t;
} hud_t;

enum { HI_MASK = 0, HI_RECT, HI_RING, HI_DOT, HI_MAP, HI_TRI, HI_DROP };
typedef struct {
    uint8_t  kind, alpha;           /* alpha 0..32                            */
    int16_t  x, y, w, h;
    uint16_t col;
    const uint8_t *a;
} hitem_t;

#define HUD_MAX 110
typedef struct { hitem_t it[HUD_MAX]; int n; } hud_frame_t;

/* what the player has under the fingers, to light it */
typedef struct {
    bool  gas, brake, turbo;
    bool  show_gas, show_stick;
    float stick;                    /* -1..1                                  */
    int   fps;                      /* > 0: shown                             */
} hud_in_t;

/* a plain mask (0..255) becomes one with its edge; src is only read */
bool hud_bake(hmask_t *out, const uint8_t *src, int w, int h, int edge);
void hud_free(hud_t *h);
void hud_course(hud_t *h, const game_t *g);
void hud_events(hud_t *h, const game_t *g, uint32_t ev);
void hud_build(hud_t *h, hud_frame_t *f, const game_t *g, const scene_t *s, const hud_in_t *in, float dt);
void hud_band(const hud_frame_t *f, uint16_t *strip, int by0, int by1);

/* where the fingers go */
#define HUD_GAS_X    300
#define HUD_GAS_Y    352
#define HUD_GAS_R    44
#define HUD_BRK_X    66
#define HUD_BRK_Y    360
#define HUD_BRK_R    36
#define HUD_TRB_X    312
#define HUD_TRB_Y    254
#define HUD_TRB_R    32
#define HUD_STK_X    104
#define HUD_STK_Y    352
#define HUD_STK_R    70
