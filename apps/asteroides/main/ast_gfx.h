/*
 * ASTEROIDES - the picture: a tile compositor with neon strokes
 *
 * A frame is a list of things to draw (ast_line, ast_glow, ast_ring ...)
 * over the sector's background picture. Nobody says what changed: the
 * screen is cut in 16 x 16 tiles and each tile's list of things is hashed;
 * a tile whose hash is the one the frame buffer already holds is left
 * alone, the rest get the background's pixels back and their things drawn
 * again, clipped to them.
 *
 * Everything is light: a stroke is a capsule whose brightness falls off
 * with the distance to the segment (a thin white-hot core and a coloured
 * halo), added to what is under it, so the order of the list does not
 * matter and crossings glow brighter, as on a vector screen.
 *
 * The frame buffer is the whole screen (368 x 448, RGB565 in LVGL's byte
 * order), and LVGL shows it from a canvas under its panels. What reaches
 * the panel during play does not go through LVGL: ast_gfx_pack() takes the
 * tiles the panel does not have yet (a second set of hashes, the panel's),
 * cuts them in runs along each row of tiles and copies each run into a
 * packet, in the panel's byte order, for aos_hal_display_blit().
 *
 * Ported from P4OS's Deriva (apps/asteroides/main/ast_gfx.c there, itself
 * Bastion's and Metegol's compositor); the turned strips and the two
 * cores of the P4 are gone, the packets are new.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AST_TILE      16
#define AST_SW        368
#define AST_SH        448
#define AST_TW        (AST_SW / AST_TILE)   /* 23 */
#define AST_THN       (AST_SH / AST_TILE)   /* 28 */
#define AST_NT        (AST_TW * AST_THN)    /* 644 */
#define AST_MAX_ITEMS 2400

enum {
    AST_F_CAP0   = 1,       /* line: round end at its start                   */
    AST_F_CAP1   = 2,       /* line: round end at its end                     */
    AST_F_CAPS   = 3,
    AST_F_ADD    = 4,       /* ring/disc/rect: light added instead of blended */
    AST_F_CENTER = 16,      /* text: x is its middle                          */
    AST_F_RIGHT  = 32,      /* text: x is its right end                       */
};

typedef struct {
    int16_t x0, y0, x1, y1;
} ast_rect_t;

typedef struct {
    uint8_t  kind, flags, a, aux;
    int16_t  x0, y0, x1, y1;        /* what it covers, inside the screen      */
    int16_t  p[6];
    uint16_t color, color2;
    uint32_t hash;
} ast_item_t;

/* one rectangle of a packet: w x h pixels at px[off], row after row */
typedef struct {
    int16_t  x, y, w, h;
    uint32_t off;
} ast_blit_t;

typedef struct {
    int        W, H, TW, TH;        /* the screen, and in tiles               */
    const uint16_t *bg;             /* W x H, or NULL (black)                 */
    uint32_t   salt;                /* mixed into every tile's hash           */
    ast_rect_t clip;                /* what ast_gfx_clip() keeps things inside */
    bool       clip_on;
    float      wk;                  /* every stroke's width, times this       */

    ast_item_t *item;
    int        nitem;
    bool       overflow;

    uint32_t  *cur;                 /* this frame's hash of every tile        */
    uint8_t   *need;
    uint16_t  *band_ix;
    int        band_cap;
    int        band_at[AST_THN + 1];
    uint8_t    glow[64 * 64];
    uint8_t    lut_h[256], lut_c[256];  /* a stroke's halo and core by 4 d^2  */

    int        drawn_tiles;
    uint16_t  *fb;
} ast_gfx_t;

static inline uint16_t ast_rgb(uint32_t rgb)
{
    return (uint16_t)(((rgb >> 8) & 0xF800) | ((rgb >> 5) & 0x07E0) | ((rgb >> 3) & 0x001F));
}

/* the app's own allocator: PSRAM or nothing, and what it still holds */
void  *ast_malloc(size_t n);
void  *ast_calloc(size_t n);
void   ast_free(void *p);
size_t ast_mem_used(void);

bool ast_gfx_init(ast_gfx_t *g);
void ast_gfx_free(ast_gfx_t *g);
void ast_gfx_world(ast_gfx_t *g, const uint16_t *bg);

void ast_gfx_begin(ast_gfx_t *g);
/* what comes next stays inside this rectangle, or not; one rectangle a
 * frame (off leaves it as it was for what is already listed) */
void ast_gfx_clip(ast_gfx_t *g, bool on, int x0, int y0, int x1, int y1);
/* a neon stroke; ends in pixels (fractions count); w is the thickness
 * (1 = the usual), k its brightness 0..255. Long strokes are cut in pieces
 * that meet flat, so the hashes stay local and the joints do not glow. */
void ast_line(ast_gfx_t *g, float ax, float ay, float bx, float by, uint32_t rgb, float w, int k, int caps);
/* a closed outline through n points, each joint lit once */
void ast_poly(ast_gfx_t *g, const float *xy, int n, uint32_t rgb, float w, int k);
void ast_glow(ast_gfx_t *g, float x, float y, int r, uint32_t rgb, int k);
void ast_ring(ast_gfx_t *g, int cx, int cy, int rx, int ry, int thick, uint32_t rgb, int a, int flags);
void ast_disc(ast_gfx_t *g, int cx, int cy, int rx, int ry, uint32_t rgb, int a, int flags);
void ast_rect(ast_gfx_t *g, int x, int y, int w, int h, uint32_t rgb, int a, int flags);

/* the vector font (ast_font.c): UTF-8, upper case, the Latin letters with
 * their accents; u is the size of a unit (a capital is 4 x 6 units).
 * Returns the width in pixels. */
float ast_text(ast_gfx_t *g, float x, float y, const char *s, float u, uint32_t rgb, int k, int flags);
float ast_text_width(const char *s, float u);

/* Draws the frame into fb, whose tiles' hashes are in 'shown' (AST_NT of
 * them, updated); full: draw it all. Returns the tiles drawn. */
int  ast_gfx_end(ast_gfx_t *g, uint16_t *fb, uint32_t *shown, bool full);

/* The tiles where 'panel' differs from 'shown', in runs along each row of
 * tiles (gaps of up to 'bridge' clean tiles are sent too, it is cheaper
 * than another transfer), copied from fb into px (cap pixels) and swapped
 * to the panel's byte order if 'swap'; px NULL: only the rectangles (the
 * simulator, which shows fb itself). 'panel' takes the hashes of what was
 * packed; what does not fit stays for the next packet. Returns how many
 * rectangles, *pixels how many pixels they hold. */
int  ast_gfx_pack(const uint16_t *fb, const uint32_t *shown, uint32_t *panel, uint16_t *px, uint32_t cap, bool swap,
                  int bridge, ast_blit_t *out, int max_out, uint32_t *pixels);
