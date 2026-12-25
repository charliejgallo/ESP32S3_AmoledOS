/*
 * MILA KART - the instruments: the place, the lap, the time, what is in hand,
 * how hot the tyres are, the map, the count, the banners and the controls
 * under the thumbs. Drawn on the strips as they go to the panel, at the
 * screen's own size, over the widened frame.
 */
#pragma once

#include "kt_game.h"
#include "kt_text.h"

#define KH_W (KT_W * 2)

enum { KH_BTN_SLIDE = 0, KH_BTN_THROW, KH_BTN_BRAKE, KH_BTN_PAUSE, KH_BTNS };

typedef struct {
    bool  stick;                /* it is steered with a finger; with it, no button to brake */
    float bx[KH_BTNS], by[KH_BTNS], br[KH_BTNS];    /* a radius of 0: there is none */
    float sx, sy, sr;           /* the stick at rest */
} kth_layout_t;

#define KH_MAP 160
typedef struct {
    int   place, karts, lap, laps;
    int   item;                 /* KI_*; while it is being drawn, each in turn */
    bool  drawing, trial;
    float time, best, heat;
    float box;                  /* seconds of it left */
    bool  sliding;
    int   count;                /* 3, 2, 1; 0 none */
    int   word;                 /* KTT_W_*, -1 none */
    float word_t;               /* since it came up */
    bool  board;                /* the watch drives this one */
} kth_view_t;

typedef struct {
    kth_view_t v;
    /* the map: the circuit and the four */
    int   karts;
    float mx[KG_KARTS + 1], my[KG_KARTS + 1];       /* 0..1 of its box; the last, the ghost */
    uint16_t col[KG_KARTS];
    bool  ghost;
    /* the controls */
    bool  st_on;
    float st_bx, st_x;
    uint8_t held;               /* a bit a button */
    bool  hint;                 /* their names */
    int   fps;
} kth_state_t;

void kth_layout(kth_layout_t *L, bool stick);
void kth_map_make(void);        /* after the circuit is made */
void kth_state(kth_state_t *s, const kg_t *g);
/* over rows y0 to y1 of the screen, KH_W wide, in the CPU's order */
void kth_draw(const kth_layout_t *L, const kth_state_t *s, const ktt_set_t *t, uint16_t *strip, int y0, int y1);
