/*
 * Hockey - the picture: a neon table, the puck with its trail, the mallets.
 *
 * Two full-screen RGB565 buffers in PSRAM: 'bg', the table as it stands
 * (surface, rails, lines, the score painted under the ice), and 'fb', the
 * frame, which is the LVGL canvas's own buffer. Everything that moves is a
 * sprite composed on 'fb' by MAX per channel: on a dark table a glow over
 * a glow gives what light would, order does not matter and drawing twice
 * changes nothing. The opaque middle of the puck and of the mallets is
 * copied instead, so the lines do not show through them.
 *
 * Per frame: the rectangles of the last frame are restored from 'bg', the
 * scene is drawn, each piece records its rectangle, and the union of the
 * two lists (merged until it is short) is what LVGL repaints. The table
 * is procedural and drawn per rectangle, so a score that changes repaints
 * its digit and nothing else.
 *
 * Screen pixels everywhere here; hockey.c turns the match's millimetres
 * into them. No LVGL: tools/hy_harness.c checks every frame against a
 * full redraw.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define HY_W 368
#define HY_H 448

enum { HY_VIEW_SOLO, HY_VIEW_HALF };

typedef struct {
    int16_t x0, y0, x1, y1;     /* x1, y1 exclusive */
} hy_rect_t;

typedef struct {
    int16_t   w, h;
    uint16_t *px;               /* RGB565, 0 = nothing */
    uint8_t  *mask;             /* 1 = opaque (copied), 0 = light (MAX); NULL: all light */
} hy_sprite_t;

#define HY_TRAIL     16         /* puck positions kept for the trail */
#define HY_TRAIL_MS  120        /* how long a trail lasts */
#define HY_SPARKS    40
#define HY_RECTS     40

typedef struct {
    float x, y, vx, vy;
    float life, max;
    uint8_t kind;               /* 0 mine, 1 theirs, 2 gold */
} hy_spark_t;

/* what the frame shows, in screen pixels */
typedef struct {
    bool  puck_on;
    float px, py;
    int   trail_n;              /* older first; the last one is the puck */
    float tx[HY_TRAIL], ty[HY_TRAIL];
    uint16_t tage[HY_TRAIL];    /* ms */
    bool  mallet_on[2];         /* [0] mine, [1] theirs */
    float mx[2], my[2];
    float light;                /* 0..1: the goal light */
    int   light_color;          /* 0 mine, 1 theirs */
    bool  light_top;            /* at the top goal (else the bottom one) */
    /* the half view: where the puck and the other mallet are, past the top edge */
    bool  edge_puck;
    float edge_puck_x, edge_puck_b;     /* x, and 0..1 how near */
    bool  edge_mallet;
    float edge_mallet_x;
} hy_scene_t;

typedef struct {
    int   kind;
    float S;                    /* px per mm */
    float cx, cy;               /* the table's centre on screen (cy 0 in the half view) */
    float hx, hy;               /* the surface's half size, px */
    float rc;                   /* corner radius, px */
    float gw;                   /* half the goal's mouth, px */
    uint16_t *bg, *fb;
    int   score[2];             /* [0] mine, [1] theirs, as painted */
    bool  dim;                  /* the table dimmed behind a panel */

    float glow[129];            /* the neon's falloff, a quarter pixel a step */
    hy_sprite_t puck, trail[6], mallet[2], spark[3], light[2], edge[2];
    hy_spark_t sparks[HY_SPARKS];

    hy_rect_t prev[HY_RECTS];
    int   nprev;
    hy_rect_t out[HY_RECTS];    /* what changed this frame */
    int   nout;
    uint32_t px_out;            /* pixels in out[] */
} hy_view_t;

/* buffers and sprites (malloc: PSRAM); false if memory ran out */
bool hy_view_init(hy_view_t *v);
void hy_view_free(hy_view_t *v);
/* the table for one watch (SOLO) or one half (HALF): bg painted whole,
 * fb = bg, the whole screen in out[] */
void hy_view_layout(hy_view_t *v, int kind, float fy_mm);
/* the score under the ice; only the digits that changed are repainted */
void hy_view_set_score(hy_view_t *v, int mine, int theirs);
/* the table dimmed (behind a menu) or not: the whole screen again */
void hy_view_set_dim(hy_view_t *v, bool dim);
/* a burst of sparks */
void hy_view_burst(hy_view_t *v, float x, float y, int n, int kind, float speed, float dir_y);
/* one frame: out[] is what to invalidate */
void hy_view_frame(hy_view_t *v, const hy_scene_t *s, float dt);
/* the whole frame from scratch, as it should look (the harness) */
void hy_view_reference(hy_view_t *v, const hy_scene_t *s, uint16_t *dst);
/* paint a background rectangle (also the harness) */
void hy_view_bg_rect(hy_view_t *v, uint16_t *dst, int x0, int y0, int x1, int y1);
