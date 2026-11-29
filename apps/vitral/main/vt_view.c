/*
 * VITRAL - what goes where on the screen, and drawing it
 *
 * Two buffers the size of the screen: the background (bg), with the wall,
 * the frame, the boxes and the glass that has settled, and the frame (fb,
 * the canvas's own buffer), which is the background plus what moves: the
 * falling piece, its ghost, the flashes and the shards. Every frame the
 * tiles that held something moving are copied back from bg, what moves is
 * drawn again, and only the tiles touched are invalidated (vt_gfx.c, "Dirty
 * tiles"; at most two rectangles per band of 48 rows, so at most 20, under
 * LVGL's 32). The settled glass is drawn into bg cell by cell, only where
 * a cell's glass, lead or neighbours changed (key[][]).
 *
 * This is P4OS's vt_view.c for one player on a watch: the layout is new
 * (portrait only, 17-pixel cells, the score in the arch), the rest is the
 * same drawing with the per-player surfaces folded into one.
 *
 * The layout, in screen pixels (the touch reaches y 24..410, x 16..352):
 *
 *     0        77 82                        286 291       368
 *     |  hold   |  arch with the score       |   next      |   y 11..56
 *     |  NIVEL  |                            |   next      |
 *     |  FILAS  |  the well: 12 x 22 cells   |   next      |   y 56..430
 *     | VITRAL. |  of 17 px                  |  RECORD     |
 *     |         |                            |  [pause]    |   y 344..396
 */
#include "vt_app.h"

#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GOLD    0xD9B45A
#define INK     0xF4EEDC

/* the rose window's square: centre (184, 112), radius 96 plus 8 of stone */
#define ROSE_X  (VT_W / 2 - 104)
#define ROSE_Y  (112 - 104)
#define ROSE_S  209

/* the levels' grid */
#define LV_TW   56
#define LV_TH   50
#define LV_X0   28
#define LV_Y0   66
#define LV_DX   64
#define LV_DY   56

/* -------------------------------------------------------------------------- */
/* Layout                                                                      */

void vt_view_init(vt_app_t *a)
{
    vt_layout_t *L = &a->L;
    memset(L, 0, sizeof *L);
    L->cell = 17;
    L->wx = (int16_t)((VT_W - L->cell * VT_COLS_MAX) / 2);     /* 82 */
    L->wy = 56;
    L->arch = 38;
    L->ncell = 8;
    L->nbox = (int16_t)(5 * L->ncell + 6);                     /* 46 */
    int side = L->wx - 5;                                       /* 77 */
    L->hx = (int16_t)((side - L->nbox) / 2);
    L->hy = 78;
    L->nx = (int16_t)(L->wx + L->cell * VT_COLS_MAX + 5 + (side - L->nbox) / 2);
    L->ny = 78;
    L->nstep = (int16_t)(L->nbox + 10);
    L->nn = 3;
    vt_surf_init(&a->sbg, a->bg, VT_W, VT_H, 0, 0, VT_W, VT_H, false);
    vt_surf_init(&a->sfb, a->fb, VT_W, VT_H, 0, 0, VT_W, VT_H, false);
    vt_dirty_init(&a->d_prev, VT_W, VT_H);
    vt_dirty_init(&a->d_cur, VT_W, VT_H);
    vt_dirty_init(&a->d_static, VT_W, VT_H);
    a->board_all = true;
    a->previews_dirty = true;
}

/* -------------------------------------------------------------------------- */
/* To the screen                                                               */

static void push(vt_app_t *a, vt_rect_t r)
{
    if (r.w <= 0 || r.h <= 0) return;
    lv_area_t co;
    lv_obj_get_coords(a->canvas, &co);
    lv_area_t ar;
    ar.x1 = co.x1 + r.x;
    ar.y1 = co.y1 + r.y;
    ar.x2 = co.x1 + r.x + r.w - 1;
    ar.y2 = co.y1 + r.y + r.h - 1;
    lv_obj_invalidate_area(a->canvas, &ar);
    a->push_px += (uint32_t)r.w * (uint32_t)r.h;
}

void vt_present_all(vt_app_t *a)
{
    memcpy(a->fb, a->bg, (size_t)VT_W * VT_H * 2);
    lv_obj_invalidate(a->canvas);
    vt_dirty_clear(&a->d_prev);
    vt_dirty_clear(&a->d_static);
    a->push_px += VT_W * VT_H;
}

/* -------------------------------------------------------------------------- */
/* Cells                                                                       */

static vt_surf_t well_surf(const vt_app_t *a, bool fb)
{
    const vt_layout_t *L = &a->L;
    return vt_sub(fb ? &a->sfb : &a->sbg, L->wx, L->wy, L->cell * a->g.cols, L->cell * VT_VISIBLE);
}

static bool same_piece(const vt_game_t *g, int x, int y, int ox, int oy)
{
    if (ox < 0 || ox >= g->cols || oy < 0 || oy >= VT_ROWS) return false;
    if (g->col[oy][ox] == VT_EMPTY) return false;
    return g->pid[oy][ox] == g->pid[y][x];
}

static uint8_t lead_of(const vt_game_t *g, int x, int y)
{
    uint8_t l = 0;
    bool t = same_piece(g, x, y, x, y - 1), b = same_piece(g, x, y, x, y + 1);
    bool lf = same_piece(g, x, y, x - 1, y), rt = same_piece(g, x, y, x + 1, y);
    if (!t) l |= VT_L_TOP;
    if (!b) l |= VT_L_BOTTOM;
    if (!lf) l |= VT_L_LEFT;
    if (!rt) l |= VT_L_RIGHT;
    if (t && lf && !same_piece(g, x, y, x - 1, y - 1)) l |= VT_L_TL;
    if (t && rt && !same_piece(g, x, y, x + 1, y - 1)) l |= VT_L_TR;
    if (b && rt && !same_piece(g, x, y, x + 1, y + 1)) l |= VT_L_BR;
    if (b && lf && !same_piece(g, x, y, x - 1, y + 1)) l |= VT_L_BL;
    return l;
}

static uint8_t mask_edge(const vt_game_t *g, int x, int y)
{
    uint8_t e = 0;
    if (y == 0 || !g->mask[y - 1][x]) e |= VT_L_TOP;
    if (y == VT_ROWS - 1 || !g->mask[y + 1][x]) e |= VT_L_BOTTOM;
    if (x == 0 || !g->mask[y][x - 1]) e |= VT_L_LEFT;
    if (x == g->cols - 1 || !g->mask[y][x + 1]) e |= VT_L_RIGHT;
    return e;
}

static uint32_t seed_of(uint16_t pid)
{
    return (uint32_t)pid * 2654435761u;
}

/* the lead of a cell of a lone piece (the falling one, the previews) */
static uint8_t piece_lead(const vt_shape_t *s, int rot, int i)
{
    uint8_t l = VT_L_TOP | VT_L_BOTTOM | VT_L_LEFT | VT_L_RIGHT;
    int x = s->c[rot][i].x, y = s->c[rot][i].y;
    bool has[3][3] = { { 0 } };
    for (int j = 0; j < s->n; j++) {
        int dx = s->c[rot][j].x - x, dy = s->c[rot][j].y - y;
        if (dx >= -1 && dx <= 1 && dy >= -1 && dy <= 1) has[dy + 1][dx + 1] = true;
    }
    if (has[0][1]) l &= (uint8_t)~VT_L_TOP;
    if (has[2][1]) l &= (uint8_t)~VT_L_BOTTOM;
    if (has[1][0]) l &= (uint8_t)~VT_L_LEFT;
    if (has[1][2]) l &= (uint8_t)~VT_L_RIGHT;
    if (has[0][1] && has[1][0] && !has[0][0]) l |= VT_L_TL;
    if (has[0][1] && has[1][2] && !has[0][2]) l |= VT_L_TR;
    if (has[2][1] && has[1][2] && !has[2][2]) l |= VT_L_BR;
    if (has[2][1] && has[1][0] && !has[2][0]) l |= VT_L_BL;
    return l;
}

static void draw_board(vt_app_t *a)
{
    vt_game_t *g = &a->g;
    vt_surf_t ws = well_surf(a, false);
    int c = a->L.cell;
    for (int y = VT_HIDDEN; y < VT_ROWS; y++) {
        for (int x = 0; x < g->cols; x++) {
            int col = g->col[y][x];
            uint32_t k;
            uint8_t l = 0;
            if (col == VT_EMPTY) {
                l = g->mask[y][x] ? mask_edge(g, x, y) : 0;
                k = 0x80000000u | (g->mask[y][x] ? 0x100u : 0u) | l;
            } else if (col == VT_STONE) {
                k = 0x40000000u;
            } else {
                l = lead_of(g, x, y);
                k = (uint32_t)col | ((uint32_t)l << 8) | ((uint32_t)(g->pid[y][x] & 0x3FFF) << 16);
            }
            if (!a->board_all && a->key[y][x] == k) continue;
            a->key[y][x] = k;
            int px = x * c, py = (y - VT_HIDDEN) * c;
            if (col == VT_EMPTY) vt_empty_cell(&ws, px, py, c, px, py, g->mask[y][x] != 0, l);
            else vt_glass_cell(&ws, px, py, c, col, l, px, py, col == VT_STONE ? 99 : seed_of(g->pid[y][x]), 0);
            vt_dirty_add(&a->d_static, vt_surf_rect(&ws, px, py, c, c));
        }
    }
    a->board_all = false;
}

static void draw_mini(const vt_surf_t *s, int bx, int by, int box, int nc, int type, int color, uint32_t seed)
{
    if (type < 0 || type >= PC_COUNT) return;
    const vt_shape_t *sh = &vt_shapes[type];
    int x0 = 9, x1 = -1, y0 = 9, y1 = -1;
    for (int i = 0; i < sh->n; i++) {
        if (sh->c[0][i].x < x0) x0 = sh->c[0][i].x;
        if (sh->c[0][i].x > x1) x1 = sh->c[0][i].x;
        if (sh->c[0][i].y < y0) y0 = sh->c[0][i].y;
        if (sh->c[0][i].y > y1) y1 = sh->c[0][i].y;
    }
    int pw = (x1 - x0 + 1) * nc, ph = (y1 - y0 + 1) * nc;
    int ox = bx + (box - pw) / 2, oy = by + (box - ph) / 2;
    for (int i = 0; i < sh->n; i++) {
        int cx = ox + (sh->c[0][i].x - x0) * nc, cy = oy + (sh->c[0][i].y - y0) * nc;
        vt_glass_cell(s, cx, cy, nc, color, piece_lead(sh, 0, i), cx, cy, seed, 10);
    }
}

static void draw_previews(vt_app_t *a)
{
    vt_game_t *g = &a->g;
    const vt_layout_t *L = &a->L;
    uint8_t now[VT_QUEUE * 2 + 2];
    memset(now, 0xFE, sizeof now);
    for (int i = 0; i < L->nn && i < VT_QUEUE; i++) {
        now[2 * i] = g->queue[i].type;
        now[2 * i + 1] = g->queue[i].color;
    }
    now[VT_QUEUE * 2] = g->hold.type;
    now[VT_QUEUE * 2 + 1] = (uint8_t)(g->hold.color | (g->hold_used ? 0x80 : 0));
    if (!a->previews_dirty && !memcmp(now, a->shown_next, sizeof now)) return;
    a->previews_dirty = false;
    memcpy(a->shown_next, now, sizeof now);
    for (int i = 0; i < L->nn; i++) {
        int bx = L->nx, by = L->ny + i * L->nstep;
        vt_box(&a->sbg, bx, by, L->nbox, L->nbox);
        if (g->queue[i].type < PC_COUNT)
            draw_mini(&a->sbg, bx, by, L->nbox, L->ncell, g->queue[i].type, g->queue[i].color, 1234u + (uint32_t)i * 77u);
        vt_dirty_add(&a->d_static, vt_surf_rect(&a->sbg, bx - 3, by - 3, L->nbox + 6, L->nbox + 6));
    }
    if (L->hx >= 0 && g->mode != VT_MODE_PUZZLE) {
        vt_box(&a->sbg, L->hx, L->hy, L->nbox, L->nbox);
        if (g->hold.type < PC_COUNT) {
            draw_mini(&a->sbg, L->hx, L->hy, L->nbox, L->ncell, g->hold.type, g->hold.color, 999);
            if (g->hold_used) vt_tint(&a->sbg, L->hx, L->hy, L->nbox, L->nbox, vt_rgb(10, 11, 22), 150);
        }
        vt_dirty_add(&a->d_static, vt_surf_rect(&a->sbg, L->hx - 3, L->hy - 3, L->nbox + 6, L->nbox + 6));
    }
}

/* -------------------------------------------------------------------------- */
/* Whole backgrounds                                                           */

void vt_view_title(vt_app_t *a)
{
    /* The rose window is ~90 000 pixels of atan2f, sqrtf and cosf: it is
     * drawn once and its square kept (87 KB, PSRAM), so coming back to the
     * title only redraws the wall, which is integers. */
    uint32_t t0 = (uint32_t)aos_hal_uptime_ms();
    vt_wall(&a->sbg);
    bool cached = a->rose != NULL;
    if (cached) {
        for (int y = 0; y < ROSE_S; y++)
            memcpy(a->bg + (size_t)(ROSE_Y + y) * VT_W + ROSE_X, a->rose + (size_t)y * ROSE_S, ROSE_S * 2);
    } else {
        vt_rose(&a->sbg, VT_W / 2, 112, 96);
        a->rose = (uint16_t *)malloc((size_t)ROSE_S * ROSE_S * 2);
        if (a->rose)
            for (int y = 0; y < ROSE_S; y++)
                memcpy(a->rose + (size_t)y * ROSE_S, a->bg + (size_t)(ROSE_Y + y) * VT_W + ROSE_X, ROSE_S * 2);
    }
    a->nparts = 0;
    vt_present_all(a);
    aos_hal_log("vitral", "title drawn in %u ms%s", (unsigned)((uint32_t)aos_hal_uptime_ms() - t0),
                cached ? " (the rose from its copy)" : "");
}

void vt_view_level_box(int i, int *x, int *y, int *w, int *h)
{
    *x = LV_X0 + (i % 5) * LV_DX;
    *y = LV_Y0 + (i / 5) * LV_DY;
    *w = LV_TW;
    *h = LV_TH;
}

int vt_view_level_at(int x, int y)
{
    for (int i = 0; i < VT_PZ_LEVELS; i++) {
        int bx, by, bw, bh;
        vt_view_level_box(i, &bx, &by, &bw, &bh);
        /* the gaps count for the nearest tile: a finger is wider than them */
        if (x >= bx - 4 && x < bx + bw + 4 && y >= by - 3 && y < by + bh + 3) return i;
    }
    return -1;
}

void vt_view_levels(vt_app_t *a)
{
    static const uint8_t TINT[4] = { VT_RUBY, VT_SAPPHIRE, VT_EMERALD, VT_AMBER };
    vt_wall(&a->sbg);
    for (int i = 0; i < VT_PZ_LEVELS; i++) {
        int x, y, w, h;
        vt_view_level_box(i, &x, &y, &w, &h);
        bool open = i < a->pz_open;
        vt_box(&a->sbg, x, y, w, h);
        if (!open) {
            vt_fill(&a->sbg, x, y, w, h, vt_rgb(22, 20, 27));
            continue;
        }
        int s = a->pz_stars[i];
        /* a solved window is glass of one colour, low so the number reads;
         * one still to do is the night with its lattice */
        for (int cy = 0; cy < h; cy += 14) {
            for (int cx = 0; cx < w; cx += 14) {
                int cw = cx + 14 > w ? w - cx : 14, ch = cy + 14 > h ? h - cy : 14;
                vt_surf_t sub = vt_sub(&a->sbg, x + cx, y + cy, cw, ch);
                if (s) vt_glass_cell(&sub, 0, 0, 14, TINT[i & 3], 0, x + cx, y + cy, 7u + (uint32_t)i, -96);
                else vt_empty_cell(&sub, 0, 0, 14, x + cx, y + cy, i == a->pz_level, 0);
            }
        }
        /* the stars on a strip of lead along the bottom */
        vt_fill(&a->sbg, x, y + h - 17, w, 17, vt_rgb(20, 19, 26));
        for (int k = 0; k < 3; k++) vt_star(&a->sbg, x + w / 2 + (k - 1) * 17, y + h - 9, 7, k < s);
    }
    a->nparts = 0;
    vt_present_all(a);
}

void vt_view_game(vt_app_t *a)
{
    const vt_layout_t *L = &a->L;
    vt_wall(&a->sbg);
    int w = L->cell * a->g.cols, h = L->cell * VT_VISIBLE;
    vt_frame(&a->sbg, L->wx, L->wy, w, h, L->arch, false);
    a->board_all = true;
    a->previews_dirty = true;
    draw_board(a);
    draw_previews(a);
    a->nparts = 0;
    vt_present_all(a);
}

/* -------------------------------------------------------------------------- */
/* Particles                                                                   */

static float frand(void)
{
    static uint32_t s = 0x13579BDu;
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return (float)(s & 0xFFFF) / 65535.0f;
}

static void part_add(vt_app_t *a, float x, float y, float vx, float vy, float g, uint16_t col, int life,
                     int size, int kind)
{
    if (a->nparts >= VT_MAX_PARTS) return;
    vt_part_t *q = &a->parts[a->nparts++];
    q->x = x;
    q->y = y;
    q->vx = vx;
    q->vy = vy;
    q->g = g;
    q->color = col;
    q->life = q->max = (uint8_t)(life > 255 ? 255 : life);
    q->size = (uint8_t)size;
    q->kind = (uint8_t)kind;
}

/* a cell of glass breaking: shards that fly up and fall, a few sparks */
static void shatter_cell(vt_app_t *a, int x, int y, int color, bool vit)
{
    vt_surf_t ws = well_surf(a, true);
    int c = a->L.cell;
    float scale = (float)c / 21.0f;
    uint32_t rgb = vt_glass_rgb(color);
    int n = vit ? 5 : 3;
    for (int k = 0; k < n; k++) {
        int lx = x * c + (int)(frand() * (float)c), ly = (y - VT_HIDDEN) * c + (int)(frand() * (float)c);
        int cx, cy;
        vt_to_canvas(&ws, lx, ly, &cx, &cy);
        float vx = (frand() - 0.5f) * 5.0f * scale, vy = (-1.0f - frand() * 3.2f) * scale;
        int lift = (int)(frand() * 90.0f) - 30;
        uint16_t col = vt_rgb((int)((rgb >> 16) & 255) + lift, (int)((rgb >> 8) & 255) + lift, (int)(rgb & 255) + lift);
        part_add(a, (float)cx, (float)cy, vx, vy, 0.22f * scale, col, 34 + (int)(frand() * 30.0f),
                 2 + (int)(frand() * 2.5f * scale), 0);
    }
    if (vit) {
        int cx, cy;
        vt_to_canvas(&ws, x * c + c / 2, (y - VT_HIDDEN) * c + c / 2, &cx, &cy);
        for (int k = 0; k < 2; k++)
            part_add(a, (float)cx, (float)cy, (frand() - 0.5f) * 3.0f, (frand() - 0.8f) * 3.0f, 0.02f,
                     vt_hex(0xFFF2C0), 50 + (int)(frand() * 40.0f), 2, 1);
    }
}

static void parts_step(vt_app_t *a)
{
    int j = 0;
    for (int i = 0; i < a->nparts; i++) {
        vt_part_t *q = &a->parts[i];
        q->vy += q->g;
        q->x += q->vx;
        q->y += q->vy;
        q->vx *= 0.99f;
        if (!q->life || q->x < -8 || q->x > VT_W + 8 || q->y < -8 || q->y > VT_H + 8) continue;
        q->life--;
        a->parts[j++] = *q;
    }
    a->nparts = j;
}

static void parts_draw(vt_app_t *a)
{
    uint16_t *px = a->fb;
    for (int i = 0; i < a->nparts; i++) {
        vt_part_t *q = &a->parts[i];
        int x = (int)q->x, y = (int)q->y, sz = q->size;
        int f = q->life * 256 / (q->max ? q->max : 1);
        if (q->kind == 1) {
            /* a spark: a little cross of light that twinkles */
            int tw = (q->life >> 2) & 1 ? 255 : 150;
            int k = f * tw / 256;
            for (int d = -sz; d <= sz; d++) {
                if (x + d >= 0 && x + d < VT_W && y >= 0 && y < VT_H)
                    px[y * VT_W + x + d] = vt_add(px[y * VT_W + x + d], q->color, k);
                if (d && x >= 0 && x < VT_W && y + d >= 0 && y + d < VT_H)
                    px[(y + d) * VT_W + x] = vt_add(px[(y + d) * VT_W + x], q->color, k);
            }
            vt_dirty_add(&a->d_cur, vt_surf_rect(&a->sfb, x - sz, y - sz, 2 * sz + 1, 2 * sz + 1));
            continue;
        }
        /* a shard: a sliver with a bright edge, turning as it falls */
        bool tall = ((q->life >> 3) + i) & 1;
        int w = tall ? sz : sz + 1, h = tall ? sz + 1 : sz;
        uint16_t c = q->color;
        for (int yy = 0; yy < h; yy++) {
            for (int xx = 0; xx < w; xx++) {
                int X = x + xx, Y = y + yy;
                if (X < 0 || Y < 0 || X >= VT_W || Y >= VT_H) continue;
                uint16_t *d = &px[Y * VT_W + X];
                uint16_t pc = (xx == 0 && yy == 0) ? vt_add(c, vt_hex(0xFFFFFF), 120) : c;
                *d = f > 120 ? pc : vt_mix(*d, pc, f * 2);
            }
        }
        vt_dirty_add(&a->d_cur, vt_surf_rect(&a->sfb, x, y, w, h));
    }
}

/* -------------------------------------------------------------------------- */
/* What moves                                                                  */

static void draw_piece_at(vt_app_t *a, const vt_surf_t *ws, const vt_piece_t *pc, int dy_px, int light, bool ghost)
{
    const vt_shape_t *sh = &vt_shapes[pc->type];
    int c = a->L.cell;
    for (int i = 0; i < sh->n; i++) {
        int x = (pc->x + sh->c[pc->rot][i].x) * c;
        int y = (pc->y + sh->c[pc->rot][i].y - VT_HIDDEN) * c + dy_px;
        if (y + c <= 0) continue;
        uint8_t l = piece_lead(sh, pc->rot, i);
        if (ghost) vt_ghost_cell(ws, x, y, c, pc->color, l);
        else vt_glass_cell(ws, x, y, c, pc->color, l, x, y - dy_px, seed_of(pc->pid), light);
        vt_dirty_add(&a->d_cur, vt_surf_rect(ws, x, y, c, c));
    }
}

static void glow_cells(vt_app_t *a, const vt_surf_t *ws, const vt_piece_t *pc, uint16_t col, int f)
{
    const vt_shape_t *sh = &vt_shapes[pc->type];
    int c = a->L.cell;
    for (int i = 0; i < sh->n; i++) {
        int x = (pc->x + sh->c[pc->rot][i].x) * c, y = (pc->y + sh->c[pc->rot][i].y - VT_HIDDEN) * c;
        vt_dirty_add(&a->d_cur, vt_glow(ws, x, y, c, c, col, f));
    }
}

static void draw_dynamic(vt_app_t *a)
{
    vt_game_t *g = &a->g;
    vt_surf_t ws = well_surf(a, true);
    int c = a->L.cell;

    /* the rows about to break: they light up, a vitral in gold */
    if (g->state == VT_CLEARING && g->clear_t < VT_CLEAR_FLASH_MS) {
        int t = (int)g->clear_t * 256 / VT_CLEAR_FLASH_MS;
        for (int i = 0; i < g->clear_n; i++) {
            int y = (g->clear_row[i] - VT_HIDDEN) * c;
            bool vit = g->clear_vit[i] != 0;
            uint16_t col = vit ? vt_hex(0xFFD878) : vt_hex(0xFFFFFF);
            vt_dirty_add(&a->d_cur, vt_glow(&ws, 0, y, c * g->cols, c, col, 40 + t * 3 / 4));
            if (vit) {
                vt_dirty_add(&a->d_cur, vt_glow(&ws, 0, y - c / 2, c * g->cols, c / 2, col, t / 3));
                vt_dirty_add(&a->d_cur, vt_glow(&ws, 0, y + c, c * g->cols, c / 2, col, t / 3));
            }
        }
    }

    if (g->has_cur && g->state == VT_PLAY && !a->paused) {
        if (a->ghost) {
            vt_piece_t gp = g->cur;
            gp.y = (int8_t)vt_ghost_y(g);
            if (gp.y != g->cur.y) draw_piece_at(a, &ws, &gp, 0, 0, true);
        }
        int frac = vt_fall_frac(g) * c / 256;
        draw_piece_at(a, &ws, &g->cur, frac, 26, false);
    } else if (g->has_cur && g->state == VT_PLAY) {
        draw_piece_at(a, &ws, &g->cur, 0, 0, false);
    }

    /* the drop's trail: light down the columns the piece fell through */
    if (a->trail_t) {
        const vt_shape_t *sh = &vt_shapes[a->trail_p.type];
        uint16_t col = vt_hex(vt_glass_rgb(a->trail_p.color));
        int f0 = a->trail_t * 14;
        for (int i = 0; i < sh->n; i++) {
            int cx = a->trail_p.x + sh->c[a->trail_p.rot][i].x, cy = a->trail_p.y + sh->c[a->trail_p.rot][i].y;
            bool top = true;
            for (int j = 0; j < sh->n; j++)
                if (a->trail_p.x + sh->c[a->trail_p.rot][j].x == cx && a->trail_p.y + sh->c[a->trail_p.rot][j].y < cy)
                    top = false;
            if (!top) continue;
            int y1 = (cy - VT_HIDDEN) * c, y0 = (a->trail_from + sh->c[a->trail_p.rot][i].y - VT_HIDDEN) * c;
            if (y0 < 0) y0 = 0;
            for (int y = y0; y < y1; y++) {
                int f = f0 * (y - y0 + 4) / (y1 - y0 + 4);
                vt_glow(&ws, cx * c + 3, y, c - 6, 1, col, f);
            }
            vt_dirty_add(&a->d_cur, vt_surf_rect(&ws, cx * c, y0, c, y1 - y0));
        }
    }

    /* the piece that just settled flashes */
    if (a->lock_t) glow_cells(a, &ws, &a->lock_p, vt_hex(0xFFFFFF), a->lock_t * 12);

    /* a piece that does not fit there (puzzle): it blinks red where it was */
    if (a->reject_t) {
        vt_piece_t rp = a->reject_p;
        if ((a->reject_t >> 2) & 1) {
            draw_piece_at(a, &ws, &rp, 0, 0, false);
            glow_cells(a, &ws, &rp, vt_hex(0xFF2010), 120);
        }
    }

    /* after a vitral: beams of coloured light across the window */
    if (a->ray_t) {
        int t = a->ray_t;
        int f = t > 40 ? (60 - t) * 6 : t * 3;
        if (f > 120) f = 120;
        int w = c * g->cols, h = c * VT_VISIBLE;
        for (int k = 0; k < 4; k++) {
            int base = w * (k * 2 + 1) / 8 + (60 - t) * (k & 1 ? 1 : -1);
            for (int y = 0; y < h; y += 1) {
                int xc = base + (h - y) / 3 - h / 6;
                vt_glow(&ws, xc - 5, y, 10, 1, a->ray_col, f);
                vt_glow(&ws, xc - 9, y, 4, 1, a->ray_col, f / 3);
                vt_glow(&ws, xc + 5, y, 4, 1, a->ray_col, f / 3);
            }
        }
        vt_dirty_add(&a->d_cur, vt_surf_rect(&ws, 0, 0, w, h));
    }

    /* the hint (puzzle): where the generator put this piece */
    if (a->hint_t && g->mode == VT_MODE_PUZZLE && g->has_cur && g->pz_i < g->pz_n) {
        vt_piece_t hp = g->cur;
        hp.x = g->pz_sol[g->pz_i].x;
        hp.y = g->pz_sol[g->pz_i].y;
        hp.rot = g->pz_sol[g->pz_i].rot;
        if ((a->hint_t >> 3) & 1) draw_piece_at(a, &ws, &hp, 0, 0, true);
        else glow_cells(a, &ws, &hp, vt_hex(0xFFE9A0), 60);
    }
}

/* -------------------------------------------------------------------------- */

void vt_view_pop(vt_app_t *a, const char *text, uint32_t color)
{
    if (!a->lb_pop) return;
    lv_label_set_text(a->lb_pop, text);
    lv_obj_set_style_text_color(a->lb_pop, lv_color_hex(color), 0);
    lv_obj_set_style_translate_y(a->lb_pop, 0, 0);
    lv_obj_set_style_opa(a->lb_pop, LV_OPA_COVER, 0);
    lv_obj_remove_flag(a->lb_pop, LV_OBJ_FLAG_HIDDEN);
    a->pop_until = a->now + 900;
}

void vt_view_events(vt_app_t *a)
{
    vt_game_t *g = &a->g;
    uint32_t ev = g->ev;
    if (!ev) return;

    if (ev & EV_HARD) {
        a->trail_t = 9;
        a->trail_p = g->fx_piece;
        a->trail_from = g->fx_hard_from;
        vt_snd(a, VT_SND_HARD);
    } else if (ev & EV_LOCK) {
        vt_snd(a, VT_SND_LOCK);
    }
    if (ev & EV_LOCK) {
        a->lock_t = 10;
        a->lock_p = g->fx_piece;
    }
    if (ev & EV_ROTATE) vt_snd(a, VT_SND_ROTATE);
    if (ev & EV_HOLD) vt_snd(a, VT_SND_HOLD);
    if (ev & EV_CLEAR) {
        int n = g->fx_rows_n;
        if (ev & EV_VITRAL) vt_snd(a, VT_SND_VITRAL);
        else vt_snd(a, n >= 4 ? VT_SND_CLEAR3 : n >= 2 ? VT_SND_CLEAR2 : VT_SND_CLEAR1);
        /* the points float up */
        char buf[48];
        if (ev & EV_VITRAL) snprintf(buf, sizeof buf, "%s +%u", _("¡Vitral!"), (unsigned)g->fx_points);
        else snprintf(buf, sizeof buf, "+%u", (unsigned)g->fx_points);
        vt_view_pop(a, buf, ev & EV_VITRAL ? 0xFFD870 : 0xFFFFFF);
    }
    if (ev & EV_SHATTER) {
        /* the rows that went, as they were */
        for (int i = 0; i < g->fx_rows_n; i++) {
            for (int x = 0; x < g->cols; x++) {
                int col = g->fx_rows_col[i][x];
                if (col != VT_EMPTY) shatter_cell(a, x, g->fx_rows[i], col, g->fx_rows_vit[i] != 0);
            }
            if (g->fx_rows_vit[i] == 1) {
                int col = VT_CLEAR;
                for (int x = 0; x < g->cols; x++)
                    if (g->fx_rows_col[i][x] != VT_CLEAR) { col = g->fx_rows_col[i][x]; break; }
                a->ray_t = 60;
                uint32_t rgb = vt_glass_rgb(col);
                a->ray_col = vt_rgb((int)((rgb >> 16) & 255) / 2 + 120, (int)((rgb >> 8) & 255) / 2 + 120,
                                    (int)(rgb & 255) / 2 + 120);
            }
        }
    }
    if (ev & EV_LEVEL) {
        /* a level comes with the clear that brought it: the level is the news */
        vt_snd(a, VT_SND_LEVEL);
        char buf[48];
        snprintf(buf, sizeof buf, _("Nivel %d"), g->level);
        vt_view_pop(a, buf, 0xF2D58A);
    }
    if (ev & EV_REJECT) {
        a->reject_t = 16;
        a->reject_p = g->fx_piece;
        vt_snd(a, VT_SND_REJECT);
    }
    if (ev & EV_WON) {
        vt_snd(a, VT_SND_WIN);
        vt_view_burst(a);
    }
    if (ev & EV_UNDO) vt_snd(a, VT_SND_TAP);
    if (ev & EV_KICKFAIL) vt_snd(a, VT_SND_TICK);
    if (ev & EV_OVER) {
        vt_snd(a, VT_SND_OVER);
        /* the glass of the well goes in a last shower */
        for (int y = VT_HIDDEN; y < VT_ROWS; y += 2)
            for (int x = 0; x < g->cols; x += 2)
                if (g->col[y][x] != VT_EMPTY && g->col[y][x] != VT_STONE && a->nparts < VT_MAX_PARTS - 8)
                    shatter_cell(a, x, y, g->col[y][x], false);
    }
}

void vt_view_burst(vt_app_t *a)
{
    vt_game_t *g = &a->g;
    vt_surf_t ws = well_surf(a, true);
    int c = a->L.cell;
    for (int y = VT_HIDDEN; y < VT_ROWS; y++) {
        for (int x = 0; x < g->cols; x++) {
            if (!g->mask[y][x]) continue;
            int cx, cy;
            vt_to_canvas(&ws, x * c + c / 2, (y - VT_HIDDEN) * c + c / 2, &cx, &cy);
            part_add(a, (float)cx, (float)cy, (frand() - 0.5f) * 2.5f, -0.5f - frand() * 2.0f, 0.015f,
                     vt_hex(0xFFF0C0), 60 + (int)(frand() * 60.0f), 2, 1);
        }
    }
    a->ray_t = 60;
    a->ray_col = vt_hex(0xFFE8A8);
}

#ifdef AOS_SIM_BUILTIN
void vt_view_check(vt_app_t *a);
#endif

/* -------------------------------------------------------------------------- */
/* The frame                                                                   */

void vt_view_frame(vt_app_t *a, int ticks)
{
    uint32_t t0 = (uint32_t)aos_hal_uptime_ms();
    vt_dirty_clear(&a->d_cur);
    if (a->screen == SCR_GAME) {
        draw_board(a);
        draw_previews(a);
    }

    /* back to the background where something moved or changed */
    vt_dirty_t back = a->d_prev;
    vt_dirty_or(&back, &a->d_static);
    vt_rect_t rr[24];
    int n = vt_dirty_rects(&back, rr, 24);
    for (int i = 0; i < n; i++) vt_copy(a->fb, a->bg, VT_W, rr[i]);

    if (a->screen == SCR_GAME) draw_dynamic(a);
    if (!a->paused)
        for (int k = 0; k < ticks; k++) parts_step(a);
    parts_draw(a);

    vt_dirty_or(&back, &a->d_cur);
    n = vt_dirty_rects(&back, rr, 24);
    for (int i = 0; i < n; i++) push(a, rr[i]);
    a->d_prev = a->d_cur;
    vt_dirty_clear(&a->d_static);
#ifdef AOS_SIM_BUILTIN
    if (a->check) vt_view_check(a);
#endif

    /* effects count down in 60ths of a second, whatever the frame rate */
    if (!a->paused) {
        for (int k = 0; k < ticks; k++) {
            if (a->lock_t) a->lock_t--;
            if (a->trail_t) a->trail_t--;
            if (a->ray_t) a->ray_t--;
            if (a->reject_t) a->reject_t--;
            if (a->hint_t) a->hint_t--;
        }
    }

    uint32_t dt = (uint32_t)aos_hal_uptime_ms() - t0;
    a->draw_us += dt;
    if (dt > a->draw_max) a->draw_max = dt;
}


#ifdef AOS_SIM_BUILTIN
/* VT_CHECK=1: every frame, the board drawn again from nothing must give the
 * background that was drawn by cells, and the background plus what moves
 * must give what is on screen. A rectangle that was not marked shows up the
 * frame it happens, with where. (Arkanos's bench, inside the simulator.) */
void vt_view_check(vt_app_t *a)
{
    static uint16_t *ref, *keep;
    static uint32_t frames, bad;
    const size_t n = (size_t)VT_W * VT_H;
    if (a->screen != SCR_GAME) return;
    if (!ref) ref = (uint16_t *)malloc(n * 2);
    if (!keep) keep = (uint16_t *)malloc(n * 2);
    if (!ref || !keep) return;
    vt_dirty_t dcur = a->d_cur, dst = a->d_static;
    memcpy(keep, a->bg, n * 2);
    a->board_all = true;
    a->previews_dirty = true;
    draw_board(a);
    draw_previews(a);
    int bx = -1, by = -1, nb = 0;
    for (size_t i = 0; i < n; i++)
        if (keep[i] != a->bg[i]) {
            if (bx < 0) { bx = (int)(i % VT_W); by = (int)(i / VT_W); }
            nb++;
        }
    if (nb) aos_hal_log("vitral", "CHECK bg: %d px differ from a full redraw, first at %d,%d", nb, bx, by);
    memcpy(ref, a->bg, n * 2);
    uint16_t *fb = a->fb;
    a->fb = ref;
    a->sfb.px = ref;
    draw_dynamic(a);
    parts_draw(a);
    a->fb = fb;
    a->sfb.px = fb;
    int fx = -1, fy = -1, nf = 0;
    for (size_t i = 0; i < n; i++)
        if (ref[i] != fb[i]) {
            if (fx < 0) { fx = (int)(i % VT_W); fy = (int)(i / VT_W); }
            nf++;
        }
    if (nf) aos_hal_log("vitral", "CHECK fb: %d px differ from bg + what moves, first at %d,%d", nf, fx, fy);
    a->d_cur = dcur;
    a->d_static = dst;
    frames++;
    if (nb || nf) bad++;
    if (frames % 300 == 0) aos_hal_log("vitral", "CHECK %u frames, %u with differences", (unsigned)frames, (unsigned)bad);
}
#endif

/* -------------------------------------------------------------------------- */
/* The labels                                                                  */

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, uint32_t color, int x, int y, int w, int h)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(l, x, y);
    lv_obj_set_size(l, w, h);
    lv_label_set_text(l, "");
    return l;
}

/* The labels of a game are built once with the app and filled per game:
 * rebuilding objects costs on the board what it never costs on the Mac. */
void vt_view_hud_build(vt_app_t *a)
{
    const vt_layout_t *L = &a->L;
    a->hud = lv_obj_create(a->root);
    lv_obj_remove_style_all(a->hud);
    lv_obj_set_size(a->hud, VT_W, VT_H);
    lv_obj_set_pos(a->hud, 0, 0);
    lv_obj_remove_flag(a->hud, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(a->hud, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(a->hud, LV_OBJ_FLAG_HIDDEN);

    int w = L->cell * VT_COLS_MAX;
    a->lb_score = label(a->hud, &aos_montserrat_28, INK, L->wx, 22, w, 32);
    for (int i = 0; i < 4; i++) {
        int x = i < 3 ? 2 : L->nx - 14;
        int bw = i < 3 ? L->wx - 6 : VT_W - 4 - x;
        a->lb_cap[i] = label(a->hud, &aos_montserrat_14, GOLD, x, 0, bw, 17);
        a->lb_val[i] = label(a->hud, &aos_montserrat_20, INK, x, 0, bw, 24);
    }
    a->lb_cap_next = label(a->hud, &aos_montserrat_14, GOLD, L->nx - 14, L->ny - 20, L->nbox + 28, 17);
    lv_label_set_text(a->lb_cap_next, _("SIGUE"));
    a->lb_cap_hold = label(a->hud, &aos_montserrat_14, GOLD, 2, L->hy - 20, L->wx - 6, 17);
    lv_label_set_text(a->lb_cap_hold, _("RESERVA"));
    a->lb_pop = label(a->hud, &aos_montserrat_28, 0xFFFFFF, L->wx - 20, L->wy + L->cell * 8, w + 40, 34);
    lv_obj_add_flag(a->lb_pop, LV_OBJ_FLAG_HIDDEN);
}

static void place(lv_obj_t *cap, lv_obj_t *val, int y, const char *text)
{
    lv_obj_set_y(cap, y);
    lv_obj_set_y(val, y + 16);
    lv_label_set_text(cap, text);
    lv_label_set_text(val, "");
    lv_obj_remove_flag(cap, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(val, LV_OBJ_FLAG_HIDDEN);
}

static void fmt_num(char *b, size_t n, uint32_t v)
{
    /* thousands apart with a space, like 12 480 */
    if (v >= 1000000) snprintf(b, n, "%u %03u %03u", (unsigned)(v / 1000000), (unsigned)(v / 1000 % 1000), (unsigned)(v % 1000));
    else if (v >= 1000) snprintf(b, n, "%u %03u", (unsigned)(v / 1000), (unsigned)(v % 1000));
    else snprintf(b, n, "%u", (unsigned)v);
}

/* what the labels say in this game */
void vt_hud_setup(vt_app_t *a)
{
    vt_game_t *g = &a->g;
    for (int i = 0; i < 4; i++) {
        lv_obj_add_flag(a->lb_cap[i], LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(a->lb_val[i], LV_OBJ_FLAG_HIDDEN);
        a->shown_val[i] = -1;
    }
    a->shown_score = 0xFFFFFFFF;
    lv_obj_add_flag(a->lb_pop, LV_OBJ_FLAG_HIDDEN);
    if (g->mode == VT_MODE_PUZZLE) {
        place(a->lb_cap[0], a->lb_val[0], 78, _("PIEZAS"));
        place(a->lb_cap[1], a->lb_val[1], 128, _("TIEMPO"));
        lv_obj_add_flag(a->lb_cap_hold, LV_OBJ_FLAG_HIDDEN);
        /* the picture's name in the arch, where the score goes */
        char b[64];
        snprintf(b, sizeof b, "%d. %s", g->pz_level + 1, _(vt_pz_name(g->pz_level)));
        lv_obj_set_style_text_font(a->lb_score, &aos_montserrat_20, 0);
        lv_obj_set_style_text_color(a->lb_score, lv_color_hex(0xF2D58A), 0);
        lv_obj_set_y(a->lb_score, 26);
        lv_label_set_text(a->lb_score, b);
    } else {
        place(a->lb_cap[0], a->lb_val[0], 142, _("NIVEL"));
        place(a->lb_cap[1], a->lb_val[1], 190, _("FILAS"));
        place(a->lb_cap[2], a->lb_val[2], 238, _("VITRALES"));
        place(a->lb_cap[3], a->lb_val[3], 254, g->mode == VT_MODE_TIME ? _("QUEDA") : _("RÉCORD"));
        lv_obj_remove_flag(a->lb_cap_hold, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_text_font(a->lb_score, &aos_montserrat_28, 0);
        lv_obj_set_style_text_color(a->lb_score, lv_color_hex(INK), 0);
        lv_obj_set_y(a->lb_score, 22);
        lv_obj_set_style_text_color(a->lb_val[3], lv_color_hex(INK), 0);
    }
    vt_view_hud(a);
}

static void set_val(vt_app_t *a, int i, int v, const char *text)
{
    if (a->shown_val[i] == v) return;
    a->shown_val[i] = v;
    lv_label_set_text(a->lb_val[i], text);
}

void vt_view_hud(vt_app_t *a)
{
    if (a->screen != SCR_GAME) return;
    vt_game_t *g = &a->g;
    char b[32];
    if (g->mode == VT_MODE_PUZZLE) {
        int left = g->pz_n - g->pz_i;
        snprintf(b, sizeof b, "%d", left);
        set_val(a, 0, left, b);
        int secs = (int)(g->time_ms / 1000);
        snprintf(b, sizeof b, "%d:%02d", secs / 60, secs % 60);
        set_val(a, 1, secs, b);
    } else {
        if (g->score != a->shown_score) {
            a->shown_score = g->score;
            fmt_num(b, sizeof b, g->score);
            lv_label_set_text(a->lb_score, b);
        }
        snprintf(b, sizeof b, "%d", g->level);
        set_val(a, 0, g->level, b);
        snprintf(b, sizeof b, "%d", g->lines);
        set_val(a, 1, g->lines, b);
        snprintf(b, sizeof b, "%d", g->vitrals);
        set_val(a, 2, g->vitrals, b);
        if (g->mode == VT_MODE_TIME) {
            uint32_t ms = g->time_ms < g->time_limit ? g->time_limit - g->time_ms : 0;
            int left = (int)((ms + 999) / 1000);
            if (left != a->shown_val[3]) {
                snprintf(b, sizeof b, "%d:%02d", left / 60, left % 60);
                set_val(a, 3, left, b);
                lv_obj_set_style_text_color(a->lb_val[3], lv_color_hex(left <= 10 ? 0xFF6A50 : INK), 0);
            }
        } else {
            uint32_t hi = a->hi_marathon > g->score ? a->hi_marathon : g->score;
            fmt_num(b, sizeof b, hi);
            set_val(a, 3, (int)hi, b);
        }
    }
    /* the points float up and fade */
    if (!lv_obj_has_flag(a->lb_pop, LV_OBJ_FLAG_HIDDEN)) {
        int32_t left = (int32_t)(a->pop_until - a->now);
        if (left <= 0) {
            lv_obj_add_flag(a->lb_pop, LV_OBJ_FLAG_HIDDEN);
        } else {
            int k = 900 - left;
            lv_obj_set_style_translate_y(a->lb_pop, -k / 8, 0);
            lv_obj_set_style_opa(a->lb_pop, (lv_opa_t)(left > 300 ? 255 : left * 255 / 300), 0);
        }
    }
}
