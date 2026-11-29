/*
 * SUDOKU - the game screen: one 368 x 448 canvas, painted by hand.
 *
 * The layout is decided by the digitiser, not by taste. It reports nothing
 * below y = 395 and is only accurate between 56 and 390 (HANDOFF-APPS, APP-API),
 * so the board takes exactly that band:
 *
 *     0..56     the bar: menu, notes, undo, hint (and the time, a label)
 *    56..389    the board: 9 cells of 37 px (6 of 55 in the 6x6)
 *   394..448    the mode, the level and the mistakes: only read
 *
 * There is no room left for a row of digits under the board inside the
 * band that can be touched, so the number pad comes up OVER the board when
 * a cell is chosen: two rows of keys of 63 x 52 px (four times the area of a
 * cell), on the half of the board away from the chosen cell, so the cell,
 * its row and most of its column stay in sight. Placing a digit closes it;
 * in notes mode it stays open and its keys show the cell's notes lit, at
 * the size of a key, which is also how the notes of a 37 px cell are read
 * comfortably.
 *
 * The finger is about as wide as a cell, so choosing one follows the finger
 * while it is down: the cell under it, with its row and column, lights up
 * as it moves, and the choice is made where it lifts. A finger that landed
 * one cell off slides there before lifting.
 *
 * Nothing on the board uses LVGL's text: a note in a 9x9 cell is a slot of
 * 12 px and the firmware's fonts stop at 14. The digits are 8-bit masks of
 * Rubik at five sizes (sd_digits.h, tools/gen_digits.py), blended straight
 * into the RGB565 buffer; lines, discs and rounded boxes are drawn the
 * same way. A sudoku stands still between two touches, so every change
 * repaints the whole canvas (~165 k pixels) and invalidates it: no dirty
 * rectangles to keep right, and nothing runs while nobody touches.
 */
#include "sd_app.h"
#include "sd_digits.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

sd_canvas_t sd_C;

/* the cell under a finger that is down, -1 none (sd_ui.c sets it) */
int sd_draw_preview = -1;
/* the key or bar button pressed, -1 none */
int sd_draw_pressed = -1;

/* ==========================================================================
 * Pixels
 * ========================================================================== */

/* fminf and fmaxf are not in the firmware's symbol table */
static inline float minf(float a, float b)
{
    return a < b ? a : b;
}

static inline float maxf(float a, float b)
{
    return a > b ? a : b;
}

static inline uint16_t c565(uint32_t c)
{
    return (uint16_t)(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F));
}

static inline uint16_t blend565(uint16_t d, uint16_t s, unsigned a)
{
    if (a >= 255) return s;
    if (a == 0) return d;
    /* the classic trick: green in the high half, red and blue in the low one */
    uint32_t dd = (d | ((uint32_t)d << 16)) & 0x07E0F81Fu;
    uint32_t ss = (s | ((uint32_t)s << 16)) & 0x07E0F81Fu;
    uint32_t a5 = (a + 4) >> 3;
    uint32_t r = (dd + (((ss - dd) * a5) >> 5)) & 0x07E0F81Fu;
    return (uint16_t)(r | (r >> 16));
}

static inline void plot(int x, int y, uint16_t c, unsigned a)
{
    if ((unsigned)x >= SD_W || (unsigned)y >= SD_H) return;
    uint16_t *p = &sd_C.buf[y * SD_W + x];
    *p = blend565(*p, c, a);
}

static void fill(int x0, int y0, int x1, int y1, uint32_t color, unsigned a)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > SD_W) x1 = SD_W;
    if (y1 > SD_H) y1 = SD_H;
    if (x0 >= x1 || y0 >= y1) return;
    uint16_t c = c565(color);
    for (int y = y0; y < y1; y++) {
        uint16_t *p = &sd_C.buf[y * SD_W + x0];
        if (a >= 255) {
            for (int x = x0; x < x1; x++) *p++ = c;
        } else {
            for (int x = x0; x < x1; x++, p++) *p = blend565(*p, c, a);
        }
    }
}

/* A box with round corners, its edge smoothed. */
static void rbox(int x0, int y0, int x1, int y1, int r, uint32_t color, unsigned a)
{
    int w = x1 - x0, h = y1 - y0;
    if (w <= 0 || h <= 0) return;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    fill(x0, y0 + r, x1, y1 - r, color, a);
    uint16_t c = c565(color);
    for (int j = 0; j < r; j++) {
        /* the row's distance to the corner's centre, at the pixel's middle */
        float dy = (float)r - j - 0.5f;
        for (int i = 0; i < r; i++) {
            float dx = (float)r - i - 0.5f;
            float d = sqrtf(dx * dx + dy * dy);
            float cov = (float)r - d + 0.5f;
            if (cov <= 0) continue;
            unsigned aa = cov >= 1 ? a : (unsigned)(cov * a);
            plot(x0 + i, y0 + j, c, aa);
            plot(x1 - 1 - i, y0 + j, c, aa);
            plot(x0 + i, y1 - 1 - j, c, aa);
            plot(x1 - 1 - i, y1 - 1 - j, c, aa);
        }
        fill(x0 + r, y0 + j, x1 - r, y0 + j + 1, color, a);
        fill(x0 + r, y1 - 1 - j, x1 - r, y1 - j, color, a);
    }
}

/* A frame of width t around a box with round corners. */
static void rframe(int x0, int y0, int x1, int y1, int r, int t, uint32_t color, unsigned a)
{
    uint16_t c = c565(color);
    float ro = (float)r, ri = (float)(r - t);
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            /* distance from the rounded box's inner rectangle */
            float cx = x < x0 + r ? (float)(x0 + r) - (x + 0.5f) : x >= x1 - r ? (x + 0.5f) - (float)(x1 - r) : 0;
            float cy = y < y0 + r ? (float)(y0 + r) - (y + 0.5f) : y >= y1 - r ? (y + 0.5f) - (float)(y1 - r) : 0;
            float d;
            if (cx > 0 && cy > 0) d = sqrtf(cx * cx + cy * cy);
            else {
                /* on a straight side: how far from the outer edge */
                int e = x - x0;
                if (x1 - 1 - x < e) e = x1 - 1 - x;
                if (y - y0 < e) e = y - y0;
                if (y1 - 1 - y < e) e = y1 - 1 - y;
                if (e >= t) continue;
                plot(x, y, c, a);
                continue;
            }
            float cov = minf(ro - d + 0.5f, d - ri + 0.5f);
            if (cov <= 0) continue;
            plot(x, y, c, cov >= 1 ? a : (unsigned)(cov * a));
        }
    }
}

static void disc(float cx, float cy, float r, uint32_t color, unsigned a)
{
    uint16_t c = c565(color);
    int x0 = (int)floorf(cx - r - 1), x1 = (int)ceilf(cx + r + 1);
    int y0 = (int)floorf(cy - r - 1), y1 = (int)ceilf(cy + r + 1);
    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
            float cov = r - sqrtf(dx * dx + dy * dy) + 0.5f;
            if (cov <= 0) continue;
            plot(x, y, c, cov >= 1 ? a : (unsigned)(cov * a));
        }
    }
}

/* A thick line with round ends, solid or dashed (dash: the length of a dash
 * and of a gap, 0 solid). Drawn as the distance to the segment, so it is
 * smooth at any angle. */
static void line(float ax, float ay, float bx, float by, float w, uint32_t color, unsigned a, int dash)
{
    uint16_t c = c565(color);
    float r = w / 2;
    int x0 = (int)floorf(minf(ax, bx) - r - 1), x1 = (int)ceilf(maxf(ax, bx) + r + 1);
    int y0 = (int)floorf(minf(ay, by) - r - 1), y1 = (int)ceilf(maxf(ay, by) + r + 1);
    float vx = bx - ax, vy = by - ay;
    float len2 = vx * vx + vy * vy;
    float len = sqrtf(len2);
    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            float px = x + 0.5f - ax, py = y + 0.5f - ay;
            float t = len2 > 0 ? (px * vx + py * vy) / len2 : 0;
            if (t < 0) t = 0;
            if (t > 1) t = 1;
            if (dash) {
                float along = t * len;
                if (((int)(along / dash)) & 1) continue;
            }
            float dx = px - t * vx, dy = py - t * vy;
            float cov = r - sqrtf(dx * dx + dy * dy) + 0.5f;
            if (cov <= 0) continue;
            plot(x, y, c, cov >= 1 ? a : (unsigned)(cov * a));
        }
    }
}

/* A digit of a set, centred on (cx, cy). */
static void digit(const sd_digits_t *set, int d, int cx, int cy, uint32_t color, unsigned a)
{
    if (d < 0 || d > 9) return;
    const sd_glyph_t *g = &set->g[d];
    const uint8_t *m = set->a + g->off;
    int x0 = cx - g->w / 2, y0 = cy - g->h / 2;
    uint16_t c = c565(color);
    for (int j = 0; j < g->h; j++) {
        int y = y0 + j;
        if ((unsigned)y >= SD_H) continue;
        for (int i = 0; i < g->w; i++) {
            unsigned v = m[j * g->w + i];
            if (!v) continue;
            plot(x0 + i, y, c, a >= 255 ? v : v * a / 255);
        }
    }
}

/* A number of several digits (a cage's sum), its top left at (x, y). */
static int number_w(const sd_digits_t *set, int v)
{
    int w = 0;
    char s[4];
    int n = 0;
    do {
        s[n++] = (char)(v % 10);
        v /= 10;
    } while (v && n < 3);
    for (int k = 0; k < n; k++) w += set->g[(int)s[k]].w + 1;
    return w - 1;
}

static void number(const sd_digits_t *set, int v, int x, int y, uint32_t color)
{
    char s[4];
    int n = 0;
    do {
        s[n++] = (char)(v % 10);
        v /= 10;
    } while (v && n < 3);
    for (int k = n - 1; k >= 0; k--) {
        const sd_glyph_t *g = &set->g[(int)s[k]];
        digit(set, s[k], x + g->w / 2, y + set->h / 2, color, 255);
        x += g->w + 1;
    }
}

/* ==========================================================================
 * Layout
 * ========================================================================== */

void sd_draw_layout(void)
{
    int n = sd_shape.n ? sd_shape.n : 9;
    sd_C.cell = n == 9 ? 37 : 55;
    sd_C.px = sd_C.cell * n;
    sd_C.bx = (SD_W - sd_C.px) / 2;
    /* centred in the band 56..390 */
    sd_C.by = SD_BOARD_Y + (334 - sd_C.px) / 2;
    sd_C.keys = n + 1;          /* the digits and the eraser */
    sd_C.key_cols = n == 9 ? 5 : 4;
    sd_C.key_h = 52;
    sd_C.key_w = (352 - (sd_C.key_cols + 1) * 6) / sd_C.key_cols;
    sd_C.pad_h = 2 * sd_C.key_h + 3 * 6;
}

void sd_draw_open_pad(void)
{
    int n = sd_shape.n;
    int c = sd_G.sel;
    if (c < 0) {
        sd_C.pad = SD_PAD_NONE;
        return;
    }
    int row = c / n;
    /* the half away from the cell; the middle row of a 9x9 goes below */
    if (row * 2 < n - 1 || (n == 9 && row == 4)) {
        sd_C.pad = SD_PAD_BOTTOM;
        sd_C.pad_y = 388 - sd_C.pad_h;
    } else {
        sd_C.pad = SD_PAD_TOP;
        sd_C.pad_y = 60;
    }
}

static void key_rect(int k, int *x0, int *y0, int *x1, int *y1)
{
    int col = k % sd_C.key_cols, row = k / sd_C.key_cols;
    /* the second row is centred when it is shorter */
    int in_row = row == 0 ? sd_C.key_cols : sd_C.keys - sd_C.key_cols;
    int span = in_row * sd_C.key_w + (in_row - 1) * 6;
    int left = (SD_W - span) / 2;
    *x0 = left + col * (sd_C.key_w + 6);
    *y0 = sd_C.pad_y + 6 + row * (sd_C.key_h + 6);
    *x1 = *x0 + sd_C.key_w;
    *y1 = *y0 + sd_C.key_h;
}

/* the keys: 1..n, then the eraser (key index n, digit 0) */
static int key_digit(int k)
{
    return k < sd_shape.n ? k + 1 : 0;
}

/* The bar's four buttons: 56 px squares, two at each side of the time. */
static const int BAR_X[SD_BAR_N] = { 22, 80, 232, 290 };
#define BAR_BW 56

int sd_draw_hit(int x, int y)
{
    if (y < SD_BAR_H) {
        /* the nearest button, if the touch is within 34 px of its centre */
        int best = SD_HIT_NONE, bd = 35;
        for (int b = 0; b < SD_BAR_N; b++) {
            int d = abs(x - (BAR_X[b] + BAR_BW / 2));
            if (d < bd) {
                bd = d;
                best = SD_HIT_BAR + b;
            }
        }
        return best;
    }
    if (sd_C.pad != SD_PAD_NONE && y >= sd_C.pad_y && y < sd_C.pad_y + sd_C.pad_h) {
        /* inside the pad a touch always means a key: the nearest one */
        int best = -1, bd = 1 << 30;
        for (int k = 0; k < sd_C.keys; k++) {
            int x0, y0, x1, y1;
            key_rect(k, &x0, &y0, &x1, &y1);
            int dx = x < x0 ? x0 - x : x >= x1 ? x - x1 + 1 : 0;
            int dy = y < y0 ? y0 - y : y >= y1 ? y - y1 + 1 : 0;
            int d = dx * dx + dy * dy;
            if (d < bd) {
                bd = d;
                best = k;
            }
        }
        return best >= 0 && bd < 20 * 20 ? SD_HIT_KEY + key_digit(best) : SD_HIT_NONE;
    }
    int n = sd_shape.n;
    int cx = (x - sd_C.bx), cy = (y - sd_C.by);
    if (cx < -6 || cy < -6 || cx >= sd_C.px + 6 || cy >= sd_C.px + 6) return SD_HIT_NONE;
    int col = cx / sd_C.cell, row = cy / sd_C.cell;
    if (cx < 0) col = 0;
    if (cy < 0) row = 0;
    if (col >= n) col = n - 1;
    if (row >= n) row = n - 1;
    return row * n + col;
}

/* ==========================================================================
 * The board
 * ========================================================================== */

static void cell_box(int c, int *x0, int *y0)
{
    int n = sd_shape.n;
    *x0 = sd_C.bx + (c % n) * sd_C.cell;
    *y0 = sd_C.by + (c / n) * sd_C.cell;
}

/* where note d of cell c is drawn */
static void note_pos(int c, int d, float *x, float *y)
{
    int x0, y0;
    cell_box(c, &x0, &y0);
    int cols = 3, rows = sd_shape.n == 9 ? 3 : 2;
    /* Killer: the top 9 px are the corner where a cage writes its sum */
    int top = sd_shape.ncages ? 9 : 0;
    float sw = (float)sd_C.cell / cols, sh = (float)(sd_C.cell - top) / rows;
    int k = d - 1;
    *x = x0 + sw * (k % cols + 0.5f);
    *y = y0 + top + sh * (k / cols + 0.5f);
}

static bool in_hint_cells(int c)
{
    const sd_step_t *h = sd_C.hint;
    if (!h) return false;
    for (int k = 0; k < h->ncells; k++)
        if (h->cells[k] == c) return true;
    return false;
}

static bool hint_unit_has(int u, int c)
{
    if (u == 0xFF || u >= sd_shape.nunits) return false;
    for (int k = 0; k < sd_shape.unit_len[u]; k++)
        if (sd_shape.unit_cell[u][k] == c) return true;
    return false;
}

static bool hint_elim(int c, int d)
{
    const sd_step_t *h = sd_C.hint;
    if (!h) return false;
    for (int k = 0; k < h->nelim; k++)
        if (h->elim_cell[k] == c && h->elim_digit[k] == d) return true;
    return false;
}

static bool hint_touches(int c)
{
    const sd_step_t *h = sd_C.hint;
    if (!h) return false;
    if (h->cell == c || in_hint_cells(c)) return true;
    for (int k = 0; k < h->nelim; k++)
        if (h->elim_cell[k] == c) return true;
    for (int k = 0; k < h->nchain; k++)
        if ((h->chain[k] >> 4) == c) return true;
    return false;
}

/* A cell in two passes: its ground (fg false), then, over the grid and the
 * cages, its digit or its notes (fg true). */
static void draw_cell(int c, bool fg)
{
    const sd_theme_t *t = sd_theme();
    int n = sd_shape.n;
    int x0, y0;
    cell_box(c, &x0, &y0);
    int cs = sd_C.cell;
    int sel = sd_draw_preview >= 0 ? sd_draw_preview : sd_G.sel;
    int v = sd_G.val[c];
    int focus = 0;              /* the digit everything is about */
    if (sel >= 0 && sd_G.val[sel]) focus = sd_G.val[sel];
    else if (sd_draw_preview < 0 && sd_G.digit) focus = sd_G.digit;
    if (sd_C.hint) focus = 0;

    bool wrong = v && !sd_G.puz.given[c] && sd_game_wrong(c) && sd_D.mark_errors;
    if (!fg) {
        /* the diagonals of the X variant, a shade */
        bool on_diag = sd_shape.diag && ((c / n) == (c % n) || (c / n) + (c % n) == n - 1);
        fill(x0, y0, x0 + cs, y0 + cs, t->board, 255);
        if (on_diag) fill(x0, y0, x0 + cs, y0 + cs, t->peer, 150);

        if (sd_C.hint) {
            const sd_step_t *h = sd_C.hint;
            if (hint_unit_has(h->unit, c) || hint_unit_has(h->unit2, c)) fill(x0, y0, x0 + cs, y0 + cs, t->peer, 255);
            if (in_hint_cells(c)) fill(x0, y0, x0 + cs, y0 + cs, t->hint, 90);
            if (h->cell == c) fill(x0, y0, x0 + cs, y0 + cs, t->hint, 110);
        } else if (sel >= 0) {
            if (c == sel) {
                fill(x0, y0, x0 + cs, y0 + cs, t->sel, 255);
            } else if (sd_D.hl_peers && sd_sees(&sd_shape, c, sel)) {
                fill(x0, y0, x0 + cs, y0 + cs, t->peer, 255);
            }
            if (c != sel && focus && v == focus) fill(x0, y0, x0 + cs, y0 + cs, t->same, 255);
        } else if (focus && v == focus) {
            fill(x0, y0, x0 + cs, y0 + cs, t->same, 255);
        }

        if (wrong) fill(x0 + 2, y0 + 2, x0 + cs - 2, y0 + cs - 2, t->err, 60);
        return;
    }

    const sd_digits_t *big = n == 9 ? &SD_BIG9 : &SD_BIG6;
    const sd_digits_t *small = sd_shape.ncages ? &SD_NOTEK : n == 9 ? &SD_NOTE9 : &SD_NOTE6;
    int dy = sd_shape.ncages ? 3 : 0;   /* a Killer cell leaves the corner to the sum */
    if (v) {
        uint32_t col = sd_G.puz.given[c] ? t->given : wrong ? t->err : t->user;
        digit(big, v, x0 + cs / 2, y0 + cs / 2 + 1 + dy, col, 255);
        return;
    }

    /* the notes: the player's, or in a hint the candidates it reasons with */
    uint16_t m = sd_G.notes[c];
    bool hint_cell = sd_C.hint && sd_C.hint_cand && hint_touches(c);
    if (hint_cell) m = sd_C.hint_cand[c];
    for (int d = 1; d <= n; d++) {
        if (!(m & (1u << d))) continue;
        float px, py;
        note_pos(c, d, &px, &py);
        uint32_t col = t->note;
        if (hint_cell) {
            bool el = hint_elim(c, d);
            bool key = (sd_C.hint->digits & (1u << d)) || (sd_C.hint->digit == d);
            if (el) {
                disc(px, py, small->h * 0.62f, t->err, 200);
                col = t->board;
            } else if ((key && in_hint_cells(c)) || (sd_C.hint->cell == c && sd_C.hint->digit == d)) {
                disc(px, py, small->h * 0.62f, t->hint, 220);
                col = t->board;
            }
        } else if (focus == d) {
            disc(px, py, small->h * 0.62f, t->accent, 255);
            col = 0xFFFFFF;
        }
        digit(small, d, (int)px, (int)py, col, 255);
    }
}

/* the grid over the cells: thin lines, the boxes thick */
static void draw_grid(void)
{
    const sd_theme_t *t = sd_theme();
    int n = sd_shape.n, cs = sd_C.cell;
    int bx = sd_C.bx, by = sd_C.by, px = sd_C.px;
    for (int k = 1; k < n; k++) {
        bool vbox = k % sd_shape.bw == 0, hbox = k % sd_shape.bh == 0;
        if (!vbox) fill(bx + k * cs, by, bx + k * cs + 1, by + px, t->line, 255);
        if (!hbox) fill(bx, by + k * cs, bx + px, by + k * cs + 1, t->line, 255);
    }
    for (int k = 0; k <= n; k++) {
        if (k % sd_shape.bw == 0) fill(bx + k * cs - 1, by - 1, bx + k * cs + 1, by + px + 1, t->box, 255);
        if (k % sd_shape.bh == 0) fill(bx - 1, by + k * cs - 1, bx + px + 1, by + k * cs + 1, t->box, 255);
    }
}

/* Killer: every cage ringed by a dashed line 3 px inside its cells, its sum
 * in the corner of its first cell */
static void draw_cages(void)
{
    if (!sd_shape.ncages) return;
    const sd_theme_t *t = sd_theme();
    int n = sd_shape.n, cs = sd_C.cell;
    const int in = 3;
    uint16_t col = c565(t->cage);
    for (int c = 0; c < sd_shape.ncells; c++) {
        int g = sd_shape.cage_of[c];
        if (g == 0xFF) continue;
        int r = c / n, q = c % n;
        int x0, y0;
        cell_box(c, &x0, &y0);
        int x1 = x0 + cs - 1, y1 = y0 + cs - 1;
        bool up = r > 0 && sd_shape.cage_of[c - n] == g;
        bool dn = r < n - 1 && sd_shape.cage_of[c + n] == g;
        bool lf = q > 0 && sd_shape.cage_of[c - 1] == g;
        bool rt = q < n - 1 && sd_shape.cage_of[c + 1] == g;
        /* dashes of 3 on, 2 off, phased by the screen coordinate so they
         * meet across cells */
        if (!up)
            for (int x = lf ? x0 : x0 + in; x <= (rt ? x1 : x1 - in); x++)
                if (x % 5 < 3) plot(x, y0 + in, col, 255);
        if (!dn)
            for (int x = lf ? x0 : x0 + in; x <= (rt ? x1 : x1 - in); x++)
                if (x % 5 < 3) plot(x, y1 - in, col, 255);
        if (!lf)
            for (int y = up ? y0 : y0 + in; y <= (dn ? y1 : y1 - in); y++)
                if (y % 5 < 3) plot(x0 + in, y, col, 255);
        if (!rt)
            for (int y = up ? y0 : y0 + in; y <= (dn ? y1 : y1 - in); y++)
                if (y % 5 < 3) plot(x1 - in, y, col, 255);
        /* the inner corners where two sides of the cage go on */
        if (up && lf && sd_shape.cage_of[c - n - 1] != g) plot(x0 + in, y0 + in, col, 255);
        if (up && rt && sd_shape.cage_of[c - n + 1] != g) plot(x1 - in, y0 + in, col, 255);
        if (dn && lf && sd_shape.cage_of[c + n - 1] != g) plot(x0 + in, y1 - in, col, 255);
        if (dn && rt && sd_shape.cage_of[c + n + 1] != g) plot(x1 - in, y1 - in, col, 255);
    }
    /* the sums, on a patch of the cell's colour so the dashes do not cross them */
    for (int g = 0; g < sd_shape.ncages; g++) {
        int first = 255;
        for (int k = 0; k < sd_shape.cage_len[g]; k++)
            if (sd_shape.cage_cell[g][k] < first) first = sd_shape.cage_cell[g][k];
        if (first == 255) continue;
        int x0, y0;
        cell_box(first, &x0, &y0);
        int w = number_w(&SD_CAGE, sd_shape.cage_sum[g]);
        /* the patch takes the cell's colour, read off the middle of the cell */
        uint16_t under = sd_C.buf[(y0 + sd_C.cell / 2) * SD_W + x0 + 6];
        uint32_t u = ((uint32_t)(under & 0xF800) << 8) | ((uint32_t)(under & 0x07E0) << 5) | ((under & 0x1F) << 3);
        fill(x0 + 1, y0 + 1, x0 + 4 + w, y0 + 1 + SD_CAGE.h, u, 255);
        number(&SD_CAGE, sd_shape.cage_sum[g], x0 + 2, y0 + 1, t->cage);
    }
}

/* the chain of a hint, over everything: solid where one of the two ends
 * must be true, dashed where both cannot */
static void draw_chain(void)
{
    const sd_step_t *h = sd_C.hint;
    if (!h || h->nchain < 2) return;
    const sd_theme_t *t = sd_theme();
    for (int k = 0; k + 1 < h->nchain; k++) {
        float ax, ay, bx, by;
        note_pos(h->chain[k] >> 4, h->chain[k] & 15, &ax, &ay);
        note_pos(h->chain[k + 1] >> 4, h->chain[k + 1] & 15, &bx, &by);
        bool strong = (k % 2) == 0;
        line(ax, ay, bx, by, 2.5f, strong ? t->hint : t->err, 230, strong ? 0 : 5);
    }
    for (int k = 0; k < h->nchain; k++) {
        float cx, cy;
        note_pos(h->chain[k] >> 4, h->chain[k] & 15, &cx, &cy);
        float r = sd_C.cell / 6.5f;
        disc(cx, cy, r + 1.5f, t->hint, 255);
        disc(cx, cy, r, k % 2 ? t->hint : t->board, 255);
        digit(sd_shape.n == 9 ? &SD_NOTE9 : &SD_NOTE6, h->chain[k] & 15, (int)cx, (int)cy,
              k % 2 ? t->board : t->user, 255);
    }
}

/* ==========================================================================
 * The bar's icons, drawn as shapes
 * ========================================================================== */

static void icon_menu(int cx, int cy, uint32_t col)
{
    for (int k = -1; k <= 1; k++) rbox(cx - 11, cy + k * 7 - 2, cx + 11, cy + k * 7 + 2, 2, col, 255);
}

static void icon_pencil(int cx, int cy, uint32_t col, uint32_t bg)
{
    /* the body along the diagonal, the tip at the lower left */
    line(cx - 5.5f, cy + 5.5f, cx + 8, cy - 8, 8, col, 255, 0);
    line(cx + 4.5f, cy - 4.5f, cx + 6.5f, cy - 6.5f, 9, bg, 255, 0);    /* the ferrule's gap */
    line(cx + 6, cy - 6, cx + 9, cy - 9, 8, col, 255, 0);
    /* the sharpened end */
    for (int k = 0; k < 7; k++) {
        float f = k / 6.0f;
        line(cx - 5.5f - f * 5, cy + 5.5f + f * 5, cx - 5.5f - f * 5, cy + 5.5f + f * 5, 8 * (1 - f) + 1, col, 255, 0);
    }
}

static void icon_undo(int cx, int cy, uint32_t col)
{
    /* three quarters of a circle and an arrowhead at its start */
    float r = 9;
    float px = 0, py = 0;
    for (int k = 0; k <= 24; k++) {
        float a = (float)M_PI * (-0.15f + 1.3f * k / 24.0f);
        float x = cx + 2 + r * cosf(a), y = cy + 2 - r * sinf(a);
        if (k) line(px, py, x, y, 3.2f, col, 255, 0);
        px = x;
        py = y;
    }
    /* the head, at the left end, pointing down */
    float hx = px, hy = py;
    line(hx - 5, hy - 3, hx, hy + 4, 3.2f, col, 255, 0);
    line(hx + 5, hy - 2, hx, hy + 4, 3.2f, col, 255, 0);
}

static void icon_hint(int cx, int cy, uint32_t col, uint32_t bg)
{
    /* a bulb: a disc, its neck and the screw */
    disc(cx, cy - 4, 9, col, 255);
    rbox(cx - 5, cy + 2, cx + 6, cy + 9, 1, col, 255);
    fill(cx - 5, cy + 6, cx + 6, cy + 7, bg, 255);
    rbox(cx - 3, cy + 9, cx + 4, cy + 12, 1, col, 255);
    /* the glint */
    line(cx - 4, cy - 6, cx - 2, cy - 9, 2, bg, 200, 0);
}

static void draw_bar(void)
{
    const sd_theme_t *t = sd_theme();
    int cy = 30;
    for (int b = 0; b < SD_BAR_N; b++) {
        int x0 = BAR_X[b], cx = x0 + BAR_BW / 2;
        bool on = b == SD_BAR_NOTES && sd_G.notes_mode;
        bool pressed = sd_draw_pressed == SD_HIT_BAR + b;
        uint32_t face = on ? t->accent : t->key;
        rbox(x0 + 4, 6, x0 + BAR_BW - 4, 54, 14, face, pressed ? 150 : 255);
        uint32_t ink = on ? 0xFFFFFF : t->keytext;
        bool dim = (b == SD_BAR_UNDO && !sd_G.nundo) || sd_G.won;
        uint32_t col = dim ? t->line : ink;
        switch (b) {
        case SD_BAR_MENU: icon_menu(cx, cy, col); break;
        case SD_BAR_NOTES: icon_pencil(cx, cy, col, face); break;
        case SD_BAR_UNDO: icon_undo(cx, cy, col); break;
        default: icon_hint(cx, cy, col, face); break;
        }
    }
}

/* ==========================================================================
 * The number pad
 * ========================================================================== */

static void icon_erase(int cx, int cy, uint32_t col, uint32_t bg)
{
    /* a backspace key: a box with a point to the left and an x inside */
    rbox(cx - 8, cy - 10, cx + 14, cy + 10, 3, col, 255);
    for (int k = 0; k <= 10; k++) {
        float f = k / 10.0f;
        fill(cx - 8 - (int)(9 * (1 - f)), cy - 10 + k, cx - 8, cy - 10 + k + 1, col, 255);
        fill(cx - 8 - (int)(9 * (1 - f)), cy + 10 - k - 1, cx - 8, cy + 10 - k, col, 255);
    }
    line(cx - 3, cy - 5, cx + 8, cy + 5, 3, bg, 255, 0);
    line(cx - 3, cy + 5, cx + 8, cy - 5, 3, bg, 255, 0);
}

static void draw_pad(void)
{
    if (sd_C.pad == SD_PAD_NONE || sd_C.hint) return;
    const sd_theme_t *t = sd_theme();
    int y0 = sd_C.pad_y, y1 = y0 + sd_C.pad_h;
    /* a shadow, so the pad reads as above the board */
    rbox(4, y0 - 2, SD_W - 4, y1 + 4, 20, 0x000000, 150);
    rbox(8, y0, SD_W - 8, y1, 18, t->bg == 0x000000 ? 0x0B0C10 : t->bg, 245);
    rframe(8, y0, SD_W - 8, y1, 18, 2, t->box, 160);
    int c = sd_G.sel;
    uint16_t notes = c >= 0 ? sd_G.notes[c] : 0;
    int val = c >= 0 ? sd_G.val[c] : 0;
    for (int k = 0; k < sd_C.keys; k++) {
        int x0, ky0, x1, ky1;
        key_rect(k, &x0, &ky0, &x1, &ky1);
        int d = key_digit(k);
        bool lit = d && (sd_G.notes_mode ? (notes & (1u << d)) != 0 : val == d);
        bool done = d && sd_game_remaining(d) <= 0;
        bool pressed = sd_draw_pressed == SD_HIT_KEY + d;
        uint32_t face = lit ? t->accent : t->key;
        rbox(x0, ky0, x1, ky1, 12, face, pressed ? 140 : 255);
        if (pressed) rframe(x0, ky0, x1, ky1, 12, 2, t->accent, 255);
        int cx = (x0 + x1) / 2, cy = (ky0 + ky1) / 2;
        if (!d) {
            icon_erase(cx, cy, t->keytext, face);
            continue;
        }
        uint32_t ink = lit ? 0xFFFFFF : done ? t->line : t->keytext;
        if (sd_G.notes_mode) {
            /* a note key: the digit smaller, up in its corner, like a note */
            digit(&SD_NOTE6, d, cx - sd_C.key_w / 2 + 12, cy - sd_C.key_h / 2 + 12, ink, 255);
            digit(&SD_BIG9, d, cx + 4, cy + 3, ink, 255);
        } else {
            digit(&SD_BIG6, d, cx, cy + 1, ink, 255);
        }
        /* how many are still to go, small at the bottom right */
        int left = sd_game_remaining(d);
        if (left > 0 && !sd_G.notes_mode) number(&SD_CAGE, left, x1 - 12, ky1 - 14, lit ? 0xFFFFFF : t->note);
    }
}

/* ==========================================================================
 * The canvas
 * ========================================================================== */

void sd_draw_all(void)
{
    if (!sd_C.buf || !sd_shape.n) return;
    const sd_theme_t *t = sd_theme();
    fill(0, 0, SD_W, SD_H, t->bg, 255);
    draw_bar();
    /* the board's frame, a little wider than the board */
    rbox(sd_C.bx - 4, sd_C.by - 4, sd_C.bx + sd_C.px + 4, sd_C.by + sd_C.px + 4, 8, t->box, 255);
    for (int c = 0; c < sd_shape.ncells; c++) draw_cell(c, false);
    draw_grid();
    draw_cages();
    if (sd_shape.diag) {
        /* the X: two thin lines under the digits, besides the shade */
        float x0 = sd_C.bx + 3, y0 = sd_C.by + 3, x1 = sd_C.bx + sd_C.px - 3, y1 = sd_C.by + sd_C.px - 3;
        line(x0, y0, x1, y1, 1.6f, t->box, 110, 0);
        line(x1, y0, x0, y1, 1.6f, t->box, 110, 0);
    }
    for (int c = 0; c < sd_shape.ncells; c++) draw_cell(c, true);
    /* the chosen cell, ringed */
    int sel = sd_draw_preview >= 0 ? sd_draw_preview : sd_G.sel;
    if (sel >= 0 && !sd_C.hint) {
        int x0, y0;
        cell_box(sel, &x0, &y0);
        rframe(x0 - 1, y0 - 1, x0 + sd_C.cell + 1, y0 + sd_C.cell + 1, 4, 3, t->accent, 255);
    }
    if (sd_C.hint && sd_C.hint->cell >= 0) {
        int x0, y0;
        cell_box(sd_C.hint->cell, &x0, &y0);
        rframe(x0 - 1, y0 - 1, x0 + sd_C.cell + 1, y0 + sd_C.cell + 1, 4, 3, t->hint, 255);
    }
    draw_chain();
    draw_pad();
}

/* A small board in the theme's colours, for the themes screen: a box of a
 * 9x9 with givens, entered digits, notes, the selection and an error.
 * 'w' and 'h' are equal. It draws into its own buffer, not the canvas. */
static void swatch_digit(uint16_t *buf, int w, const sd_digits_t *set, int d, int cx, int cy, uint32_t color)
{
    const sd_glyph_t *g = &set->g[d];
    uint16_t c = c565(color);
    for (int j = 0; j < g->h; j++)
        for (int i = 0; i < g->w; i++) {
            unsigned a = set->a[g->off + j * g->w + i];
            int x = cx - g->w / 2 + i, y = cy - g->h / 2 + j;
            if (a && x >= 0 && x < w && y >= 0 && y < w) buf[y * w + x] = blend565(buf[y * w + x], c, a);
        }
}

void sd_draw_swatch(uint16_t *buf, int w, int h, int theme)
{
    (void)h;
    const sd_theme_t *t = &SD_THEME[theme];
    int cs = w / 3;
    for (int k = 0; k < 9; k++) {
        uint32_t col = k == 4 ? t->sel : (k % 3 == 1 || k / 3 == 1) ? t->peer : t->board;
        uint16_t c = c565(col);
        for (int y = (k / 3) * cs; y < (k / 3 + 1) * cs; y++)
            for (int x = (k % 3) * cs; x < (k % 3 + 1) * cs; x++) buf[y * w + x] = c;
    }
    uint16_t lc = c565(t->line), bc = c565(t->box);
    for (int k = 1; k < 3; k++)
        for (int q = 0; q < w; q++) buf[q * w + k * cs] = lc, buf[(k * cs) * w + q] = lc;
    for (int q = 0; q < w; q++) {
        buf[q * w] = buf[q * w + w - 1] = bc;
        buf[q] = buf[(w - 1) * w + q] = bc;
    }
    /* 5 3 . / . 7 . / 9 . 1: givens white, 7 entered, 9 wrong, notes */
    static const uint8_t V[9] = { 5, 3, 0, 0, 7, 0, 9, 0, 1 };
    static const uint8_t GIVEN[9] = { 1, 1, 0, 0, 0, 0, 0, 0, 1 };
    for (int k = 0; k < 9; k++) {
        int cx = (k % 3) * cs + cs / 2, cy = (k / 3) * cs + cs / 2 + 1;
        if (V[k]) {
            uint32_t col = k == 6 ? t->err : GIVEN[k] ? t->given : t->user;
            swatch_digit(buf, w, &SD_NOTE6, V[k], cx, cy, col);
        } else if (k == 2 || k == 7) {
            swatch_digit(buf, w, &SD_NOTEK, k == 2 ? 2 : 4, cx - 4, cy - 4, t->note);
            swatch_digit(buf, w, &SD_NOTEK, k == 2 ? 8 : 6, cx + 4, cy + 4, t->note);
        }
    }
}
