/*
 * AmoledOS - LUMBRE
 *
 * A turn-based roguelike in pixel art, ported from P4OS. Under a ruined
 * village a well goes down twelve floors to the Ascua, the ember that kept
 * the sun alight, and it is going out. Four heroes go down with the only
 * thing they have: light. What the hero sees is what is lit, by the hero's
 * own light or by the torches, candles, mushrooms and lava of the floor.
 *
 *   - floors made from the run's seed: a crypt, caves of glowing
 *     mushrooms, flooded ruins and a forge, three floors each, and a
 *     guardian at the end of each;
 *   - four heroes with two skills each, fourteen monsters with minds of
 *     their own, four bosses; potions and scrolls unknown until used,
 *     weapons, armour, rings, a bag of twelve;
 *   - death for good, but the embers of the Ascua found on the way are
 *     kept and buy heroes and upgrades at the camp;
 *   - the daily run: the same well for everyone that day.
 *
 * What came from P4OS as it was: the rules (lmb_game.c), the floors
 * (lmb_gen.c), sight (lmb_fov.c), the tables (lmb_data.c), the sounds and
 * the art's scripts. What was made again for 368 x 448 and one finger: the
 * picture's size (a cell of 20 px shown x2, lmb_render.c), the HUD and the
 * panels (lmb_ui.c), the hands (lmb_input.c), the save (one file) and this.
 *
 * The canvas is the screen in halves, 184 x 224, in PSRAM, blown up x2
 * into the lv_canvas's 368 x 448 (PSRAM too). The frame is a 50 ms timer;
 * in a run it draws and pushes only the map's band, and when nothing has
 * happened for a few seconds it slows to a frame every 150 ms (the torches
 * still flicker, the battery does not pay for it). The art comes from
 * lumbre.pak (about 1 MB), read off the card by the app's worker while the
 * title says so.
 */
#include "lmb.h"

#include "aos_app.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define FRAME_MS 50
#define IDLE_MS  4000            /* nothing happened for this long: a slower frame */

/* An ember rising out of the well's dark mouth. No rotated shapes: each
 * would cost the launcher a layer. */
static const uint8_t LUMBRE_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, 0, 27, 72, 24, AIC_CIRCLE, AIC_C_LIT(0x6A4A38), 255),
    AIC_RECT(AIC_CENTER, 0, 28, 56, 15, AIC_CIRCLE, AIC_C_LIT(0x0A0608), 255),
    AIC_RECT(AIC_CENTER, 0, -1, 36, 46, 18, AIC_C_LIT(0xE8582A), 255),
    AIC_RECT(AIC_CENTER, 0, -19, 18, 26, 9, AIC_C_LIT(0xF27A30), 255),
    AIC_RECT(AIC_CENTER, 0, 6, 22, 28, 11, AIC_C_LIT(0xFFB040), 255),
    AIC_RECT(AIC_CENTER, 0, 12, 11, 13, 5, AIC_C_LIT(0xFFF2C8), 255),
    AIC_END
};

lmb_app_t *lmb_A;

void lmb_prefs_save(lmb_app_t *a)
{
    lmb_meta_save(a);
}

uint32_t lmb_today(void)
{
    if (!aos_hal_time_is_valid()) return 0;
    struct tm t;
    aos_hal_time_now(&t);
    return (uint32_t)((t.tm_year + 1900) * 10000 + (t.tm_mon + 1) * 100 + t.tm_mday);
}

/* ---- runs and floors ------------------------------------------------------------ */

static void shuffle(uint8_t *v, int n, uint32_t *rs)
{
    for (int i = 0; i < n; i++) v[i] = (uint8_t)i;
    for (int i = n - 1; i > 0; i--) {
        int j = lmb_rnd(rs, i + 1);
        uint8_t t = v[i];
        v[i] = v[j];
        v[j] = t;
    }
}

static int give(lmb_game_t *g, lmb_item_t it)
{
    for (int s = 0; s < LMB_INV; s++)
        if (!g->inv[s].kind) {
            g->inv[s] = it;
            return s;
        }
    return -1;
}

static int potion_of(lmb_game_t *g, int kind)
{
    for (int c = 0; c < PO_N; c++)
        if (g->po_map[c] == kind) return c;
    return 0;
}

void lmb_new_run(lmb_app_t *a, int cls, bool daily)
{
    lmb_game_t *g = a->g;
    memset(g, 0, sizeof *g);
    uint32_t seed;
    if (daily) {
        uint32_t d = lmb_today();
        seed = d * 2654435761u ^ 0xA5C3E1F7u;
        lmb_rng(&seed);
        cls = (int)(seed % CL_N);
        g->daily = 1;
    } else {
        seed = (uint32_t)aos_hal_uptime_ms() * 2654435761u ^ (uint32_t)time(NULL) ^ 0x13579BDFu;
        lmb_rng(&seed);
    }
#ifdef AOS_SIM_BUILTIN
    if (getenv("LMB_SEED") && getenv("LMB_SEED")[0]) seed = (uint32_t)strtoul(getenv("LMB_SEED"), NULL, 0);
#endif
    g->seed = seed;
    g->cls = (uint8_t)cls;
    g->depth = 1;
    g->level = 1;
    const lmb_classdef_t *cd = &lmb_classes[cls];
    bool perks = !daily;
    g->perk_hp = perks ? a->perk_hp : 0;
    g->perk_em = perks ? a->perk_em : 0;
    g->perk_bag = perks ? a->perk_bag : 0;
    g->hpmax0 = (int16_t)(cd->hp + g->perk_hp * 4);
    g->embermax0 = (int16_t)(cd->ember + g->perk_em);
    g->light0 = cd->light;
    g->eq_w = g->eq_a = g->eq_r = -1;
    uint32_t rs = seed ^ 0x9E3779B9u;
    shuffle(g->po_map, PO_N, &rs);
    shuffle(g->sc_map, SC_N, &rs);
    lmb_item_t w = { IK_WEAPON, cd->weapon, 0, 1 }, ar = { IK_ARMOR, cd->armor, 0, 1 };
    g->eq_w = (int8_t)give(g, w);
    g->eq_a = (int8_t)give(g, ar);
    /* a potion of healing, known: the one thing everyone carries down */
    g->po_known[PO_HEAL] = 1;
    lmb_item_t heal = { IK_POTION, (uint8_t)potion_of(g, PO_HEAL), 0, (uint8_t)(1 + (g->perk_bag >= 1)) };
    give(g, heal);
    if (g->perk_bag >= 2) {
        g->sc_known[SC_MAP] = 1;
        uint8_t c = 0;
        for (int k = 0; k < SC_N; k++) if (g->sc_map[k] == SC_MAP) c = (uint8_t)k;
        lmb_item_t sc = { IK_SCROLL, c, 0, 1 };
        give(g, sc);
    }
    if (g->perk_bag >= 3) {
        lmb_item_t rg = { IK_RING, (uint8_t)lmb_rnd(&rs, RG_N), 1, 1 };
        g->eq_r = (int8_t)give(g, rg);
    }
    g->e[0].type = M_HERO;
    g->e[0].alive = 1;
    g->ne = 1;
    g->e[0].hp = g->e[0].hpmax = (int16_t)lmb_hero_hpmax(g);
    g->ember = (int16_t)lmb_hero_embermax(g);
    a->screen = SCR_GAME;
    a->ended = false;
    memset(a->log, 0, sizeof a->log);
    lmb_enter_floor(a);
    lmb_msg(a, 0xFFD080, _("Bajás al pozo. Que no se apague tu luz."));
}

void lmb_show_floor(lmb_app_t *a)
{
    lmb_game_t *g = a->g;
    a->screen = SCR_GAME;
    lmb_panel_close(a);
    memset(a->vis, 0, sizeof a->vis);
    memset(a->fx, 0, sizeof a->fx);
    a->npart = 0;
    a->aiming = 0;
    lmb_path_stop(a);
    a->seq_t = a->anim_until = a->now;
    lmb_ui_build(a);
    lmb_build_albedo(a);
    lmb_lights_rebuild(a);
    lmb_update_sight(a);
    lmb_vis_reset(a);
    lmb_cam_snap(a);
    char sub[64];
    snprintf(sub, sizeof sub, _("Piso %d de %d"), g->depth, LMB_FLOORS);
    lmb_banner(a, _(lmb_theme_names[g->theme]), sub);
    lmb_input_reset(a);
    a->still_t = a->now;
    if (a->g->depth > a->best_depth) {
        a->best_depth = a->g->depth;
        lmb_meta_save(a);
    }
}

void lmb_enter_floor(lmb_app_t *a)
{
    lmb_game_t *g = a->g;
    int hp = g->e[0].hp;
    lmb_ent_t hero = g->e[0];
    lmb_gen_floor(g);
    int8_t x = g->e[0].x, y = g->e[0].y;
    g->e[0] = hero;
    g->e[0].x = x;
    g->e[0].y = y;
    g->e[0].hp = (int16_t)hp;
    g->e[0].poison = g->e[0].burn = 0;
#ifdef AOS_SIM_BUILTIN
    if (getenv("LMB_REVEAL") && getenv("LMB_REVEAL")[0])
        for (int yy = 0; yy < g->h; yy++)
            for (int xx = 0; xx < g->w; xx++) g->map[yy][xx].fl |= F_SEEN;
#endif
    lmb_show_floor(a);
    lmb_save_run(a);
}

void lmb_to_title(lmb_app_t *a)
{
    lmb_panel_close(a);
    a->screen = SCR_TITLE;
    a->npart = 0;
    a->aiming = 0;
    lmb_path_stop(a);
    lmb_meta_load(a);
    lmb_ui_build(a);
}

/* the run is over: the camp keeps its embers and records */
static void run_ended(lmb_app_t *a)
{
    lmb_game_t *g = a->g;
    a->ended = true;
    a->shards = (uint16_t)(a->shards + g->shards + g->depth / 2);
    a->runs++;
    if (g->state == 2) a->wins++;
    if (g->depth > a->best_depth) a->best_depth = g->depth;
    if (g->state == 2) {
        /* the last two heroes come to the camp with the winner */
        a->unlocked = 0x0F;
    }
    if (g->daily) {
        uint32_t d = lmb_today();
        uint32_t sc = (uint32_t)lmb_score(g);
        if (a->daily_date != d) {
            a->daily_date = d;
            a->daily_best = sc;
        } else if (sc > a->daily_best) {
            a->daily_best = sc;
        }
    }
    lmb_meta_save(a);
    lmb_delete_run();
    a->have_run = false;
    aos_hal_log(LMB_TAG, "run over | %s | class %d depth %d level %d score %d", g->state == 2 ? "won" : "dead", g->cls,
                g->depth, g->level, lmb_score(g));
}

/* ---- the frame ------------------------------------------------------------------- */

static void no_pack(lmb_app_t *a)
{
    if (!a->load_lbl) return;
    lv_label_set_text(a->load_lbl, _("Falta el arte de Lumbre (lumbre.pak). Instalalo desde la Tienda junto con el juego."));
    lv_obj_set_style_text_color(a->load_lbl, lv_color_hex(0xF2E8D8), 0);
}

/* the pack is in: the camp by the well */
static void loaded(lmb_app_t *a)
{
    a->loading = false;
    if (a->load_lbl) {
        lv_obj_delete(a->load_lbl);
        a->load_lbl = NULL;
    }
    a->screen = SCR_TITLE;
    lmb_ui_build(a);

#ifdef AOS_SIM_BUILTIN
    /* Shortcuts for the simulator (pictures, tests); none of them saves:
     *   LMB_CLASS=n      starts a run with that hero at once (LMB_DAILY=1: the daily run)
     *   LMB_DEPTH=n      ... on that floor
     *   LMB_SEED=n       ... with that seed
     *   LMB_REVEAL=1     every floor already seen
     *   LMB_NEAR=n       the hero a few steps from the n-th monster, awake
     *   LMB_BOSS=1       the hero next to the floor's guardian, awake
     *   LMB_SHARDS=n     embers to spend at the camp; LMB_UNLOCK=1 all heroes
     *   LMB_PANEL=bag|pause|camp|help|info|end|menu   a panel open, for pictures */
#define ENV(n) (getenv(n) && getenv(n)[0])
    if (ENV("LMB_SHARDS")) a->shards = (uint16_t)atoi(getenv("LMB_SHARDS"));
    if (ENV("LMB_UNLOCK")) a->unlocked = 0x0F;
    if (ENV("LMB_TITLE")) {
        a->title_sel = atoi(getenv("LMB_TITLE")) % CL_N;
        lmb_title_ui(a);
    }
    if (ENV("LMB_CLASS") || ENV("LMB_DAILY")) {
        int cls = ENV("LMB_CLASS") ? atoi(getenv("LMB_CLASS")) % CL_N : 0;
        lmb_new_run(a, cls, ENV("LMB_DAILY"));
        if (ENV("LMB_DEPTH")) {
            a->g->depth = (uint8_t)lmb_clampi(atoi(getenv("LMB_DEPTH")), 1, LMB_FLOORS);
            a->g->level = (uint8_t)(1 + a->g->depth / 2);
            a->g->hpmax0 = (int16_t)(a->g->hpmax0 + a->g->depth * 4);
            a->g->e[0].hp = (int16_t)lmb_hero_hpmax(a->g);
            lmb_enter_floor(a);
        }
        if (ENV("LMB_NEAR")) {
            /* the hero a few steps from the n-th monster of the floor, in a room */
            lmb_game_t *g = a->g;
            int want = atoi(getenv("LMB_NEAR")), seen = 0;
            for (int i = 1; i < g->ne; i++) {
                lmb_ent_t *e = &g->e[i];
                if (!e->alive || (lmb_mons[e->type].flags & MF_BOSS) || ++seen < want) continue;
                bool done = false;
                for (int r = 2; r >= 1 && !done; r--)
                    for (int dy = -r; dy <= r && !done; dy++)
                        for (int dx = -r; dx <= r && !done; dx++) {
                            int x = e->x + dx, y = e->y + dy;
                            if (lmb_dist(x, y, e->x, e->y) != r || !lmb_walkable(g, x, y, false) || lmb_ent_at(g, x, y) >= 0) continue;
                            if (!(g->map[y][x].fl & F_ROOM) || !lmb_los(g, x, y, e->x, e->y)) continue;
                            g->e[0].x = (int8_t)x;
                            g->e[0].y = (int8_t)y;
                            done = true;
                        }
                if (done) {
                    e->sleep = 0;
                    e->awake = 1;
                    break;
                }
            }
            lmb_show_floor(a);
        }
        if (ENV("LMB_BOSS")) {
            lmb_game_t *g = a->g;
            for (int i = 1; i < g->ne; i++)
                if (lmb_mons[g->e[i].type].flags & MF_BOSS) {
                    for (int r = 2; r < 6; r++) {
                        int x = g->e[i].x - r, y = g->e[i].y + 1;
                        if (lmb_walkable(g, x, y, false) && lmb_ent_at(g, x, y) < 0) {
                            g->e[0].x = (int8_t)x;
                            g->e[0].y = (int8_t)y;
                            break;
                        }
                    }
                    g->e[i].awake = 1;
                    break;
                }
            lmb_show_floor(a);
        }
    }
    if (ENV("LMB_PANEL")) {
        const char *p = getenv("LMB_PANEL");
        if (!strcmp(p, "camp")) lmb_panel_camp(a);
        else if (!strcmp(p, "help")) lmb_panel_help(a);
        else if (a->screen == SCR_GAME && !strcmp(p, "bag")) lmb_panel_bag(a);
        else if (a->screen == SCR_GAME && !strcmp(p, "pause")) lmb_panel_pause(a);
        else if (a->screen == SCR_GAME && !strcmp(p, "info")) {
            /* what is the nearest monster */
            lmb_game_t *g = a->g;
            int best = -1, bd = 99;
            for (int i = 1; i < g->ne; i++)
                if (g->e[i].alive && (g->map[g->e[i].y][g->e[i].x].fl & F_VIS) &&
                    lmb_dist(g->e[i].x, g->e[i].y, g->e[0].x, g->e[0].y) < bd) {
                    bd = lmb_dist(g->e[i].x, g->e[i].y, g->e[0].x, g->e[0].y);
                    best = i;
                }
            if (best > 0) lmb_panel_info(a, g->e[best].x, g->e[best].y);
            else lmb_panel_info(a, g->e[0].x, g->e[0].y);
        } else if (a->screen == SCR_GAME && !strcmp(p, "end")) {
            a->g->state = 1;
            a->g->killer = M_SKELETON;
            a->death_t0 = a->now;
        }
    }
#undef ENV
#endif
}

/* is anything moving that the frame has to show? */
static bool busy(lmb_app_t *a)
{
    if (a->now < a->anim_until + 300 || a->npath || a->aiming || a->banner || a->npart > 24) return true;
    for (int i = 0; i < LMB_MAXFX; i++)
        if (a->fx[i].dur && a->now < a->fx[i].t0 + a->fx[i].dur) return true;
    return a->shake && a->now < a->shake_t0 + 300;
}

static void frame(lv_timer_t *t)
{
    lmb_app_t *a = (lmb_app_t *)lv_timer_get_user_data(t);
    if (!a || a->closing || a->hidden) return;
    uint32_t ms = (uint32_t)aos_hal_uptime_ms();
    uint32_t dt = ms - a->last_tick;
    a->last_tick = ms;
    if (dt > 150) dt = 150;            /* a long frame does not jump the game ahead */
    a->now += dt;

    if (a->loading) {
        int st = lmb_pack_poll();
        if (st > 0) loaded(a);
        else if (st < 0) {
            a->loading = false;
            no_pack(a);
        }
        return;
    }
    if (a->want_pause) {
        a->want_pause = false;
        if (a->panel) {
            int kind = a->panel_kind;
            lmb_panel_close(a);
            if (kind == PANEL_CAMP || kind == PANEL_CONFIRM || (kind == PANEL_HELP && a->screen != SCR_GAME)) lmb_title_ui(a);
            else if (kind == PANEL_HELP) lmb_panel_pause(a);
            else if (kind == PANEL_END) lmb_to_title(a);
        } else if (a->screen == SCR_GAME && a->g && !a->g->state) {
            lmb_aim_cancel(a);
            lmb_path_stop(a);
            lmb_panel_pause(a);
        }
    }
    uint32_t turns = a->g ? a->g->turns : 0;
    lmb_input_frame(a);
    if (a->screen == SCR_GAME && a->g) {
        lmb_ui_frame(a);
        if (a->g->state && !a->ended) run_ended(a);
    }
    lmb_snd_pump();

    /* drawing: frozen under a panel; slower when nothing moves */
    if (a->g && a->g->turns != turns) a->still_t = a->now;
    if (busy(a)) a->still_t = a->now;
    bool idle = a->now - a->still_t > IDLE_MS;
    if (a->panel && a->screen == SCR_GAME && a->drawn_t) return;
    if (idle && a->now - a->drawn_t < 150) return;
    uint32_t t0 = (uint32_t)aos_hal_uptime_ms();
    if (a->screen == SCR_GAME) lmb_frame(a);
    else lmb_title_frame(a);
    lmb_present(a);
    a->drawn_t = a->now ? a->now : 1;
    uint32_t us = ((uint32_t)aos_hal_uptime_ms() - t0) * 1000u;
    a->draw_us += us;
    if (us > a->draw_max) a->draw_max = us;
    a->frames++;
    if (ms - a->fps_t0 >= 5000) {
        uint32_t hi = 0, hp = 0;
        aos_hal_heap_info(&hi, &hp);
        unsigned el = ms - a->fps_t0;
        aos_hal_log(LMB_TAG, "%u.%u fps | draw %u ms avg, %u max | %u%% of the screen a frame | lights %d parts %d | heap int %u",
                    (unsigned)(a->frames * 10000u / el / 10), (unsigned)(a->frames * 10000u / el % 10),
                    (unsigned)(a->draw_us / 1000 / (a->frames ? a->frames : 1)), (unsigned)(a->draw_max / 1000),
                    (unsigned)(a->push_px * 100u / (a->frames ? a->frames : 1) / (368u * 448u)), a->nlights, a->npart,
                    (unsigned)hi);
        a->frames = 0;
        a->draw_us = a->draw_max = a->push_px = 0;
        a->fps_t0 = ms;
    }
}

/* ---- life cycle -------------------------------------------------------------------- */

static void *lmb_create(aos_app_t *self, lv_obj_t *root)
{
    (void)self;
    lmb_app_t *a = (lmb_app_t *)lmb_alloc(sizeof *a);
    if (!a) return NULL;
    lmb_A = a;
    a->root = root;
    lv_obj_set_style_bg_color(root, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(root, 255, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_GESTURE_BUBBLE);
    a->g = (lmb_game_t *)lmb_alloc(sizeof(lmb_game_t));
    a->fb = (uint16_t *)lmb_alloc((size_t)LMB_CW * LMB_CH * 2);
    a->big = (uint16_t *)lmb_alloc((size_t)LMB_CW * LMB_ZOOM * LMB_CH * LMB_ZOOM * 2);
    if (!a->g || !a->fb || !a->big || !lmb_render_init(a)) {
        aos_hal_log(LMB_TAG, "out of memory");
        lmb_render_free(a);
        lmb_free(a->g);
        lmb_free(a->fb);
        lmb_free(a->big);
        lmb_free(a);
        lmb_A = NULL;
        return NULL;
    }
    a->canvas = lv_canvas_create(root);
    lv_canvas_set_buffer(a->canvas, a->big, LMB_CW * LMB_ZOOM, LMB_CH * LMB_ZOOM, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_size(a->canvas, LMB_CW * LMB_ZOOM, LMB_CH * LMB_ZOOM);
    lv_obj_set_pos(a->canvas, 0, 0);
    lv_image_set_antialias(a->canvas, false);
    lv_obj_set_style_radius(a->canvas, 0, 0);
    lv_obj_add_flag(a->canvas, LV_OBJ_FLAG_CLICKABLE);
    lmb_touch_attach(a, a->canvas);
    a->px = a->fb;
    a->cw = LMB_CW;
    a->ch = LMB_CH;
    a->band_y0 = 0;
    a->band_h = LMB_CH;
    a->seed_fx = 0x2468ACE1u;
    a->title_sel = CL_GUARD;
    lmb_meta_load(a);
    lmb_snd_enable(a->sound);
    lmb_snd_open();
    a->screen = SCR_TITLE;
    /* the art comes off the card in the worker; until then, a word */
    a->load_lbl = lv_label_create(root);
    lv_label_set_text(a->load_lbl, _("Encendiendo la lumbre…"));
    lv_obj_set_width(a->load_lbl, 300);
    lv_label_set_long_mode(a->load_lbl, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_font(a->load_lbl, aos_font_body, 0);
    lv_obj_set_style_text_color(a->load_lbl, lv_color_hex(0xE6B85C), 0);
    lv_obj_set_style_text_align(a->load_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(a->load_lbl);
    a->loading = true;
    if (!lmb_pack_start()) {
        a->loading = false;
        no_pack(a);
    }
    a->last_tick = (uint32_t)aos_hal_uptime_ms();
    a->fps_t0 = a->last_tick;
    a->timer = lv_timer_create(frame, FRAME_MS, a);
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log(LMB_TAG, "ready | canvas %dx%d x%d | internal %u, psram %u", LMB_CW, LMB_CH, LMB_ZOOM, (unsigned)hi,
                (unsigned)hp);
    return a;
}

static void lmb_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    lmb_app_t *a = (lmb_app_t *)inst;
    if (!a) return;
    a->closing = true;
    if (a->timer) lv_timer_delete(a->timer);
    a->timer = NULL;
    if (!a->loading) {
        lmb_save_run(a);
        lmb_meta_save(a);
    }
    /* the objects go now, with the context still alive for their last events */
    lv_obj_clean(a->root);
    lmb_snd_free();
    lmb_ui_icons_free(a);
    lmb_render_free(a);
    lmb_pack_free();
    lmb_free(a->g);
    lmb_free(a->fb);
    lmb_free(a->big);
    lmb_free(a);
    lmb_A = NULL;
}

static void lmb_hide(aos_app_t *self, void *inst)
{
    (void)self;
    lmb_app_t *a = (lmb_app_t *)inst;
    if (!a) return;
    if (!a->loading && a->screen == SCR_GAME && a->g && !a->g->state && !a->panel) lmb_panel_pause(a);
    if (!a->loading) lmb_save_run(a);
    a->hidden = true;
    lmb_snd_close();
}

static void lmb_show(aos_app_t *self, void *inst)
{
    (void)self;
    lmb_app_t *a = (lmb_app_t *)inst;
    if (!a) return;
    a->hidden = false;
    a->last_tick = (uint32_t)aos_hal_uptime_ms();
    lmb_snd_open();
    lmb_input_reset(a);
}

/* The back gesture is the game's (the map takes every swipe), so "back"
 * here is the physical button's click: it closes a panel, gives up aiming,
 * pauses a run; on the camp it leaves. */
static bool lmb_back(aos_app_t *self, void *inst)
{
    (void)self;
    lmb_app_t *a = (lmb_app_t *)inst;
    if (!a || a->loading) return false;
    if (a->panel) {
        if (a->panel_kind == PANEL_PAUSE) return false;    /* back again from the pause: leave (the run is kept) */
        a->want_pause = true;                              /* closed in the frame, as the button does */
        return true;
    }
    if (a->screen == SCR_GAME) {
        if (a->aiming) {
            lmb_aim_cancel(a);
            return true;
        }
        if (a->g && a->g->state) {
            lmb_to_title(a);
            return true;
        }
        a->want_pause = true;
        return true;
    }
    return false;
}

static bool lmb_init_app(aos_app_t *app)
{
    app->desc.id = "demo.lumbre";
    app->desc.name = "Lumbre";
    app->desc.icon = "L";
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a = 0x4A2418;
    app->desc.color_b = 0x120A0C;
    app->desc.order = 165;
    app->desc.flags = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN | AOS_APP_FLAG_NO_SWIPE | AOS_APP_FLAG_LONG_DRAG;
    aos_icon_set_ops(app, LUMBRE_ICON, sizeof LUMBRE_ICON);
    app->create = lmb_create;
    app->destroy = lmb_destroy;
    app->show = lmb_show;
    app->hide = lmb_hide;
    app->back = lmb_back;
    return true;
}

AOS_APP_ENTRY(lmb_init_app);
