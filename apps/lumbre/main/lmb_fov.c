/*
 * LUMBRE - sight and light
 *
 * Recursive shadowcasting (the eight octants): walls and closed doors stop
 * it; the wall that stops it is itself seen, so a room's faces light up.
 *
 * The hero sees a cell when it is in sight and either inside the hero's
 * own light or lit by something else: a torch-lit hall shows from across
 * a dark room, a dark corner two steps away beyond the lantern does not.
 */
#include "lmb.h"

#include <string.h>

static const int MULT[4][8] = {
    { 1, 0, 0, -1, -1, 0, 0, 1 },
    { 0, 1, -1, 0, 0, -1, 1, 0 },
    { 0, 1, 1, 0, 0, -1, -1, 0 },
    { 1, 0, 0, 1, -1, 0, 0, -1 },
};

static void cast(const lmb_game_t *g, int cx, int cy, int row, float start, float end, int radius,
                 int xx, int xy, int yx, int yy, lmb_fov_fn fn, void *ctx)
{
    if (start < end) return;
    float new_start = 0.0f;
    int r2 = radius * radius + radius;
    for (int j = row; j <= radius; j++) {
        int dx = -j - 1, dy = -j;
        bool blocked = false;
        while (dx <= 0) {
            dx++;
            int X = cx + dx * xx + dy * xy;
            int Y = cy + dx * yx + dy * yy;
            float l_slope = ((float)dx - 0.5f) / ((float)dy + 0.5f);
            float r_slope = ((float)dx + 0.5f) / ((float)dy - 0.5f);
            if (start < r_slope) continue;
            if (end > l_slope) break;
            bool in = X >= 0 && Y >= 0 && X < g->w && Y < g->h;
            if (in && dx * dx + dy * dy <= r2) fn(ctx, X, Y, X - cx, Y - cy);
            bool op = !in || lmb_opaque(g, X, Y);
            if (blocked) {
                if (op) {
                    new_start = r_slope;
                    continue;
                }
                blocked = false;
                start = new_start;
            } else if (op && j < radius) {
                blocked = true;
                cast(g, cx, cy, j + 1, start, l_slope, radius, xx, xy, yx, yy, fn, ctx);
                new_start = r_slope;
            }
        }
        if (blocked) break;
    }
}

void lmb_fov(const lmb_game_t *g, int ox, int oy, int rad, lmb_fov_fn fn, void *ctx)
{
    fn(ctx, ox, oy, 0, 0);
    for (int o = 0; o < 8; o++)
        cast(g, ox, oy, 1, 1.0f, 0.0f, rad, MULT[0][o], MULT[1][o], MULT[2][o], MULT[3][o], fn, ctx);
}

bool lmb_los(const lmb_game_t *g, int x0, int y0, int x1, int y1)
{
    int dx = lmb_absi(x1 - x0), dy = -lmb_absi(y1 - y0);
    int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    int x = x0, y = y0;
    while (!(x == x1 && y == y1)) {
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x += sx; }
        if (e2 <= dx) { err += dx; y += sy; }
        if (x == x1 && y == y1) break;
        if (lmb_opaque(g, x, y)) return false;
    }
    return true;
}

/* ---- a light's reach ---------------------------------------------------- */

static void light_cb(void *ctx, int x, int y, int dx, int dy)
{
    (void)x;
    (void)y;
    lmb_light_t *L = (lmb_light_t *)ctx;
    if (lmb_absi(dx) > LMB_LRAD || lmb_absi(dy) > LMB_LRAD) return;
    L->vis[dy + LMB_LRAD][dx + LMB_LRAD] = 1;
}

void lmb_light_compute(const lmb_game_t *g, lmb_light_t *L)
{
    memset(L->vis, 0, sizeof L->vis);
    int rad = L->rad > LMB_LRAD ? LMB_LRAD : L->rad;
    /* a torch on a wall's face shines from the cell in front of it */
    lmb_fov(g, L->cx, L->cy, rad, light_cb, L);
}

/* ---- the hero's sight --------------------------------------------------------- */

typedef struct {
    lmb_app_t *a;
    int hl;
} sight_t;

static void sight_cb(void *ctx, int x, int y, int dx, int dy)
{
    sight_t *s = (sight_t *)ctx;
    lmb_game_t *g = s->a->g;
    int d2 = dx * dx + dy * dy;
    bool near = d2 <= s->hl * s->hl + s->hl;
    bool lit = s->a->cellvis_light[y][x] >= 40;
    /* a wall is seen when the floor in front of it is lit */
    if (!lit && g->map[y][x].t == C_WALL && y + 1 < g->h && s->a->cellvis_light[y + 1][x] >= 40) lit = true;
    if (near || lit || (lmb_absi(dx) <= 1 && lmb_absi(dy) <= 1)) g->map[y][x].fl |= F_VIS | F_SEEN;
}

void lmb_update_sight(lmb_app_t *a)
{
    lmb_game_t *g = a->g;
    for (int y = 0; y < g->h; y++)
        for (int x = 0; x < g->w; x++) g->map[y][x].fl &= (uint8_t)~F_VIS;
    sight_t s = { a, lmb_hero_light(g) };
    lmb_fov(g, g->e[0].x, g->e[0].y, 14, sight_cb, &s);
}
