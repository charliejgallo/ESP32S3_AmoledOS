/*
 * LUMBRE - one finger
 *
 * P4OS played with a finger on a big screen, a gamepad and a keyboard. The
 * watch has one finger and a 40 px cell, so the map listens to the
 * system's gesture recogniser (aos_gesture.h) and nothing else:
 *
 *   - a tap on a cell next to the hero steps there: walks, attacks what is
 *     there, opens a door or a chest. A tap a little off still counts: any
 *     tap within a cell and a half of the hero is read by its direction (eight
 *     sectors), so a finger that lands on the corner of the right cell is
 *     not a step somewhere else;
 *   - a swipe is one step the way it went, also in diagonal;
 *   - a tap on the hero waits, picks up or takes the stairs;
 *   - a tap further away walks there, over what has been seen, a step every
 *     few frames, and stops when a monster shows up or something hurts
 *     (another tap stops it too);
 *   - a long press says what is there.
 *
 * While aiming a skill the targets pulse, and a tap on one fires; a tap
 * anywhere else gives up. The CST820 also reports swipes of its own (four
 * ways) when it is quick enough to swallow the coordinates; those come from
 * aos_ui_take_gesture() and count unless the recogniser already took the
 * same swipe.
 */
#include "lmb.h"

#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_ui.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define STEP_MS   140            /* a step of a walked path */
#define SWIPE_PX  28             /* a drag at least this long is a swipe */
#define ECHO_MS   400            /* the chip's own report of a swipe we already took */

/* ---- paths ------------------------------------------------------------------- */

void lmb_path_stop(lmb_app_t *a)
{
    a->npath = a->ipath = 0;
}

bool lmb_path_to(lmb_app_t *a, int tx, int ty)
{
    lmb_game_t *g = a->g;
    static int16_t D[LMB_MH][LMB_MW];
    static int16_t qx[LMB_MW * LMB_MH], qy[LMB_MW * LMB_MH];
    if (tx < 0 || ty < 0 || tx >= g->w || ty >= g->h || !(g->map[ty][tx].fl & F_SEEN)) return false;
    for (int y = 0; y < LMB_MH; y++)
        for (int x = 0; x < LMB_MW; x++) D[y][x] = -1;
    /* from the target back to the hero, so the path reads forward */
    int h = 0, t = 0;
    D[ty][tx] = 0;
    qx[t] = (int16_t)tx; qy[t++] = (int16_t)ty;
    int hx = g->e[0].x, hy = g->e[0].y;
    while (h < t && D[hy][hx] < 0) {
        int cx = qx[h], cy = qy[h++];
        for (int dy = -1; dy <= 1; dy++)
            for (int dx = -1; dx <= 1; dx++) {
                if (!dx && !dy) continue;
                int nx = cx + dx, ny = cy + dy;
                if (nx < 0 || ny < 0 || nx >= g->w || ny >= g->h || D[ny][nx] >= 0) continue;
                const lmb_cell_t *c = &g->map[ny][nx];
                if (!(c->fl & F_SEEN)) continue;
                bool ok = lmb_walkable(g, nx, ny, false) || c->t == C_DOOR || (nx == hx && ny == hy);
                if (!ok) continue;
                if (dx && dy && (lmb_opaque(g, nx, cy) || lmb_opaque(g, cx, ny))) continue;
                D[ny][nx] = (int16_t)(D[cy][cx] + 1);
                qx[t] = (int16_t)nx; qy[t++] = (int16_t)ny;
            }
    }
    if (D[hy][hx] < 0) return false;
    a->npath = 0;
    int x = hx, y = hy;
    while ((x != tx || y != ty) && a->npath < (int)(sizeof a->path / sizeof a->path[0])) {
        int bx = x, by = y, bd = D[y][x];
        for (int dy = -1; dy <= 1; dy++)
            for (int dx = -1; dx <= 1; dx++) {
                int nx = x + dx, ny = y + dy;
                if (nx < 0 || ny < 0 || nx >= g->w || ny >= g->h || D[ny][nx] < 0) continue;
                if (dx && dy && (lmb_opaque(g, nx, y) || lmb_opaque(g, x, ny))) continue;
                /* straight steps first, so the walk looks natural */
                if (D[ny][nx] < bd || (D[ny][nx] == bd - 1 && !(dx && dy))) {
                    if (D[ny][nx] < bd || bx == x) {
                        bd = D[ny][nx];
                        bx = nx;
                        by = ny;
                    }
                }
            }
        if (bx == x && by == y) break;
        x = bx;
        y = by;
        a->path[a->npath][0] = (int8_t)x;
        a->path[a->npath][1] = (int8_t)y;
        a->npath++;
    }
    a->ipath = 0;
    a->path_t = a->now;
    return a->npath > 0;
}

static int count_seen(lmb_app_t *a)
{
    lmb_game_t *g = a->g;
    int n = 0;
    for (int i = 1; i < g->ne; i++) {
        lmb_ent_t *e = &g->e[i];
        if (e->alive && !e->submerged && (g->map[e->y][e->x].fl & F_VIS)) n++;
    }
    return n;
}

static void path_step(lmb_app_t *a)
{
    lmb_game_t *g = a->g;
    if (a->ipath >= a->npath) {
        lmb_path_stop(a);
        return;
    }
    int nx = a->path[a->ipath][0], ny = a->path[a->ipath][1];
    int hx = g->e[0].x, hy = g->e[0].y;
    if (lmb_dist(hx, hy, nx, ny) != 1) {
        lmb_path_stop(a);
        return;
    }
    int m = lmb_ent_at(g, nx, ny);
    if (m > 0) {
        /* the path ends on a monster: hit it, walking does not */
        if (a->ipath == a->npath - 1) lmb_act_move(a, nx - hx, ny - hy);
        lmb_path_stop(a);
        return;
    }
    int hp = g->e[0].hp;
    int seen = count_seen(a);
    bool was_door = g->map[ny][nx].t == C_DOOR;
    if (!lmb_act_move(a, nx - hx, ny - hy)) {
        lmb_path_stop(a);
        return;
    }
    if (!was_door) a->ipath++;
    if (g->e[0].hp < hp || count_seen(a) > seen || g->state) lmb_path_stop(a);
    if (g->map[g->e[0].y][g->e[0].x].t == C_STAIRS && a->ipath >= a->npath) lmb_path_stop(a);
}

/* ---- aiming --------------------------------------------------------------------- */

static bool nearest_target(lmb_app_t *a, int k, int *ox, int *oy)
{
    lmb_game_t *g = a->g;
    int hx = g->e[0].x, hy = g->e[0].y;
    for (int d = 0; d <= 7; d++)
        for (int y = hy - d; y <= hy + d; y++)
            for (int x = hx - d; x <= hx + d; x++) {
                if (lmb_dist(hx, hy, x, y) != d) continue;
                if (lmb_skill_target_ok(a, k, x, y)) {
                    *ox = x;
                    *oy = y;
                    return true;
                }
            }
    return false;
}

void lmb_aim_start(lmb_app_t *a, int k)
{
    int x, y;
    if (!nearest_target(a, k, &x, &y)) {
        lmb_msg(a, 0xB0A090, a->g->cls == CL_SHADE ? _("No hay adónde saltar.") : _("No hay a quién apuntarle."));
        return;
    }
    a->aiming = (uint8_t)(k + 1);
    a->hover_x = -1;
    a->hover_y = -1;
    a->hud_dirty = true;
    lmb_msg(a, 0xFFD070, _("Tocá un blanco. Fuera de ellos, se cancela."));
    lmb_snd_play(SND_CLICK, 140);
}

void lmb_aim_cancel(lmb_app_t *a)
{
    if (!a->aiming) return;
    a->aiming = 0;
    a->hud_dirty = true;
}

/* ---- what a finger does on the map ------------------------------------------------ */

static void game_dir(lmb_app_t *a, int dx, int dy)
{
    lmb_game_t *g = a->g;
    if (!dx && !dy) return;
    if (a->now < a->anim_until) return;
    lmb_path_stop(a);
    if (!lmb_act_move(a, dx, dy)) {
        /* blocked on a diagonal: try the straight part that is open */
        if (dx && dy) {
            if (!lmb_act_move(a, dx, 0)) lmb_act_move(a, 0, dy);
        } else if (g->map[g->e[0].y + dy][g->e[0].x + dx].t != C_WALL) {
            lmb_snd_play(SND_MISS, 80);
        }
    }
    a->hud_dirty = true;
}

/* eight sectors of 45 degrees round (dx, dy), screen axes */
static void sector(float dx, float dy, int *sx, int *sy)
{
    float ax = fabsf(dx), ay = fabsf(dy);
    /* tan(22.5) = 0.414: inside that cone it is straight */
    *sx = ax > ay * 0.414f ? (dx > 0 ? 1 : -1) : 0;
    *sy = ay > ax * 0.414f ? (dy > 0 ? 1 : -1) : 0;
}

/* the hero's centre on the screen, from the canvas */
static void hero_on_screen(lmb_app_t *a, float *x, float *y)
{
    *x = (a->vis[0].vx + LMB_T / 2 - a->camx) * LMB_ZOOM;
    *y = (a->vis[0].vy + LMB_T / 2 - a->camy + a->band_y0) * LMB_ZOOM;
}

static bool can_act(lmb_app_t *a)
{
    return a->g && !a->g->state && !a->panel && !a->loading && a->screen == SCR_GAME;
}

static void tap_map(lmb_app_t *a, int sx, int sy)
{
    lmb_game_t *g = a->g;
    if (a->npath) {
        lmb_path_stop(a);
        return;
    }
    if (a->now < a->anim_until) return;
    int x, y;
    if (!lmb_screen_to_cell(a, sx, sy, &x, &y)) return;
#ifdef AOS_SIM_BUILTIN
    if (getenv("LMB_TOUCHLOG") && getenv("LMB_TOUCHLOG")[0])
        aos_hal_log(LMB_TAG, "tap %d,%d -> cell %d,%d (hero %d,%d)", sx, sy, x, y, g->e[0].x, g->e[0].y);
#endif
    if (a->aiming) {
        int k = a->aiming - 1;
        if (lmb_skill_target_ok(a, k, x, y)) {
            a->aiming = 0;
            lmb_skill_use(a, k, x, y);
        } else {
            lmb_aim_cancel(a);
        }
        a->hud_dirty = true;
        return;
    }
    int hx = g->e[0].x, hy = g->e[0].y;
    float px, py;
    hero_on_screen(a, &px, &py);
    float dx = (float)sx - px, dy = (float)sy - py;
    float cell = (float)(LMB_T * LMB_ZOOM);
    if (fabsf(dx) < cell * 0.42f && fabsf(dy) < cell * 0.5f) {
        lmb_act_context(a);
        a->hud_dirty = true;
        return;
    }
    if (dx * dx + dy * dy < cell * cell * 1.5f * 1.5f) {
        int ddx, ddy;
        sector(dx, dy, &ddx, &ddy);
        game_dir(a, ddx, ddy);
        return;
    }
    if (lmb_dist(hx, hy, x, y) == 1) {
        game_dir(a, x - hx, y - hy);
        return;
    }
    if (lmb_path_to(a, x, y)) path_step(a);
    a->hud_dirty = true;
}

static void swipe(lmb_app_t *a, float dx, float dy)
{
    if (a->screen != SCR_GAME) {
        /* the camp: a swipe turns the heroes round the fire */
        if (a->panel || fabsf(dx) < fabsf(dy)) return;
        a->title_sel = (a->title_sel + (dx > 0 ? CL_N - 1 : 1)) % CL_N;
        lmb_snd_play(SND_CLICK, 140);
        lmb_title_ui(a);
        return;
    }
    if (!can_act(a)) return;
    if (a->aiming) {
        lmb_aim_cancel(a);
        return;
    }
    int sx, sy;
    sector(dx, dy, &sx, &sy);
    game_dir(a, sx, sy);
}

static void on_gesture(const aos_gesture_event_t *ev, void *user)
{
    lmb_app_t *a = (lmb_app_t *)user;
    if (!a || a->closing || a->hidden || a->loading) return;
    switch (ev->type) {
    case AOS_GESTURE_TAP:
        if (a->screen != SCR_GAME) {
            /* the camp: the sides of the scene turn the heroes round */
            if (a->panel) return;
            if (ev->y < 282 && (ev->x < 368 / 3 || ev->x > 368 * 2 / 3)) {
                a->title_sel = (a->title_sel + (ev->x < 368 / 3 ? CL_N - 1 : 1)) % CL_N;
                lmb_snd_play(SND_CLICK, 140);
                lmb_title_ui(a);
            }
            return;
        }
        if (can_act(a)) tap_map(a, (int)ev->x, (int)ev->y);
        break;
    case AOS_GESTURE_LONG_PRESS:
        if (can_act(a)) {
            int cx, cy;
            if (lmb_screen_to_cell(a, (int)ev->x, (int)ev->y, &cx, &cy)) {
                lmb_path_stop(a);
                lmb_aim_cancel(a);
                lmb_panel_info(a, cx, cy);
            }
        }
        break;
    case AOS_GESTURE_DRAG_BEGIN:
        a->dragging = !ev->after_long;
        a->drag_x0 = ev->x;
        a->drag_y0 = ev->y;
        a->drag_dx = a->drag_dy = 0;
        break;
    case AOS_GESTURE_DRAG:
        a->drag_dx += ev->dx;
        a->drag_dy += ev->dy;
        break;
    case AOS_GESTURE_DRAG_END:
        if (a->dragging && a->drag_dx * a->drag_dx + a->drag_dy * a->drag_dy >= SWIPE_PX * SWIPE_PX) {
            a->gesture_t = aos_hal_uptime_ms();
            swipe(a, a->drag_dx, a->drag_dy);
        }
        a->dragging = false;
        break;
    default:
        break;
    }
}

void lmb_touch_attach(lmb_app_t *a, lv_obj_t *obj)
{
    a->gest = aos_gesture_attach(obj, AOS_GESTURE_FLAG_FAST_TAP, on_gesture, a);
}

void lmb_input_reset(lmb_app_t *a)
{
    a->dragging = false;
    (void)aos_ui_take_gesture();
}

#ifdef AOS_SIM_BUILTIN
/* LMB_BOT=1: plays by itself, for tests (and with AddressSanitizer, for
 * finding writes out of bounds): fights what is next to it, drinks when
 * low, uses its skills now and then, walks to the stairs once seen or to
 * somewhere it has not been, and starts again when it dies. */
static void bot_frame(lmb_app_t *a)
{
    lmb_game_t *g = a->g;
    static uint32_t rs = 12345;
    bool fresh = false;
    if (a->screen != SCR_GAME) fresh = true;
    else if (g->state && a->now > a->death_t0 + 2500) fresh = true;
    if (fresh) {
        /* each run on a floor of its own, so every theme and guardian gets played */
        lmb_panel_close(a);
        lmb_new_run(a, lmb_rnd(&rs, CL_N), false);
        g->depth = (uint8_t)(getenv("LMB_BOTDEPTH") ? atoi(getenv("LMB_BOTDEPTH")) : 1 + lmb_rnd(&rs, LMB_FLOORS));
        if (g->depth == 1) { lmb_enter_floor(a); aos_hal_log(LMB_TAG, "bot: class %d floor 1", g->cls); return; }
        g->level = (uint8_t)(1 + g->depth / 2);
        g->hpmax0 = (int16_t)(g->hpmax0 + g->depth * 4);
        g->e[0].hp = (int16_t)lmb_hero_hpmax(g);
        lmb_enter_floor(a);
        aos_hal_log(LMB_TAG, "bot: class %d floor %d", g->cls, g->depth);
        return;
    }
    if (g->state) return;
    if (a->panel) {
        lmb_panel_close(a);
        return;
    }
    if (a->now < a->anim_until || a->npath) return;
    lmb_ent_t *h = &g->e[0];
    if (h->hp * 10 < lmb_hero_hpmax(g) * 4) {
        int s = lmb_quick_potion(a);
        if (s >= 0) { lmb_item_use(a, s); return; }
    }
    for (int i = 1; i < g->ne; i++) {
        lmb_ent_t *e = &g->e[i];
        if (e->alive && !e->submerged && lmb_dist(e->x, e->y, h->x, h->y) == 1) {
            if (lmb_rnd(&rs, 100) < 15 && lmb_skill_ready(a, 0, false) && lmb_skill_target_ok(a, 0, e->x, e->y)) {
                lmb_skill_use(a, 0, e->x, e->y);
                return;
            }
            if (lmb_act_move(a, e->x - h->x, e->y - h->y)) return;
        }
    }
    int r = lmb_rnd(&rs, 100);
    if (r < 6) {
        int k = lmb_rnd(&rs, 2);
        if (lmb_skill_ready(a, k, false)) {
            if (!lmb_skill_needs_target(a, k)) { lmb_skill_use(a, k, 0, 0); return; }
            int x, y;
            if (nearest_target(a, k, &x, &y)) { lmb_skill_use(a, k, x, y); return; }
        }
    }
    if (r < 9) {
        /* tries gear and scrolls; unknown potions only when hurt */
        for (int s = 0; s < LMB_INV; s++)
            if (g->inv[s].kind && g->inv[s].kind != IK_POTION && s != g->eq_w && s != g->eq_a && lmb_rnd(&rs, 4) == 0) {
                lmb_item_use(a, s);
                return;
            }
    }
    if (g->map[h->y][h->x].t == C_STAIRS || g->map[h->y][h->x].t == C_ALTAR) {
        if (lmb_act_context(a)) return;
    }
    for (int y = 0; y < g->h; y++)
        for (int x = 0; x < g->w; x++)
            if ((g->map[y][x].t == C_STAIRS || g->map[y][x].t == C_ALTAR) && (g->map[y][x].fl & F_SEEN) && lmb_path_to(a, x, y)) return;
    /* the frontier: a seen cell beside one never seen, the nearest first */
    for (int pass = 0; pass < 2; pass++) {
        int bx = -1, by = -1, bd = 1 << 30;
        for (int y = 1; y < g->h - 1; y++)
            for (int x = 1; x < g->w - 1; x++) {
                if (!(g->map[y][x].fl & F_SEEN) || !lmb_walkable(g, x, y, false)) continue;
                bool edge = false;
                for (int dy = -1; dy <= 1; dy++)
                    for (int dx = -1; dx <= 1; dx++)
                        if (!(g->map[y + dy][x + dx].fl & F_SEEN)) edge = true;
                if (!edge) continue;
                int d = lmb_dist(x, y, h->x, h->y) * 4 + lmb_rnd(&rs, 4);
                if (d > 4 && d < bd) { bd = d; bx = x; by = y; }
            }
        if (bx >= 0 && lmb_path_to(a, bx, by)) return;
        if (bx >= 0) g->map[by][bx].fl &= (uint8_t)~F_SEEN;
    }
    for (int t = 0; t < 30; t++) {
        int x = lmb_rnd(&rs, g->w), y = lmb_rnd(&rs, g->h);
        if (lmb_walkable(g, x, y, false) && lmb_dist(x, y, h->x, h->y) > 4 && lmb_path_to(a, x, y)) return;
    }
    lmb_act_wait(a);
}
#endif

void lmb_input_frame(lmb_app_t *a)
{
#ifdef AOS_SIM_BUILTIN
    if (getenv("LMB_BOT") && getenv("LMB_BOT")[0]) {
        bot_frame(a);
        if (a->npath && a->now >= a->anim_until && a->now >= a->path_t + 30) {
            a->path_t = a->now;
            path_step(a);
        }
        a->hud_dirty = true;
        return;
    }
#endif
    /* the chip's own swipes: four ways, unless the recogniser already had it */
    int cg = aos_ui_take_gesture();
    if (cg != AOS_TOUCH_GESTURE_NONE && aos_hal_uptime_ms() - a->gesture_t > ECHO_MS && !a->panel) {
        a->gesture_t = aos_hal_uptime_ms();
        switch ((aos_touch_gesture_t)cg) {
        case AOS_TOUCH_GESTURE_LEFT: swipe(a, -1, 0); break;
        case AOS_TOUCH_GESTURE_RIGHT: swipe(a, 1, 0); break;
        case AOS_TOUCH_GESTURE_UP: swipe(a, 0, -1); break;
        case AOS_TOUCH_GESTURE_DOWN: swipe(a, 0, 1); break;
        default: break;
        }
    }
    if (a->screen != SCR_GAME) return;
    lmb_game_t *g = a->g;
    if (!g) return;
    if (g->state) {
        if (a->now > a->death_t0 + 1600 && !a->panel) lmb_panel_end(a);
        return;
    }
    /* walking a path */
    if (a->npath && !a->panel && a->now >= a->anim_until && a->now >= a->path_t + STEP_MS) {
        a->path_t = a->now;
        path_step(a);
        a->hud_dirty = true;
    }
}
