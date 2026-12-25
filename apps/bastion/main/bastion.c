/*
 * BASTION - a tower defence against the aliens, from above and a little
 * tilted: ten worlds of three sectors, fourteen towers of three tiers,
 * twelve kinds of alien and three bosses, three powers and a laboratory
 * where what is won buys what stays for good.
 *
 * The art is rendered in Blender on the Mac (tools/blender/), packed by
 * tools/pack.py into one file on the card (assets/bastion.pak) and drawn
 * here as sprites with alpha over each world's picture, which carries the
 * depth of every pixel so what walks behind a rock is hidden by it.
 *
 * Two threads. A battle runs in a worker on core 0: it plays the game's
 * steps, lists the frame, draws the tiles that changed into a frame buffer
 * in PSRAM and packs the ones the panel does not have into a packet. A
 * timer on LVGL's thread (core 1) sends the packets with
 * aos_hal_display_blit(), feeds the sound and takes the touch. LVGL has the
 * same frame buffer in a canvas under everything: it is what shows, still,
 * behind a pause or a result. The worker also reads a battle's art from the
 * card, so the loading bar moves.
 */
#include "bs_app.h"

#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if !defined(__XTENSA__)
#include <time.h>
#endif

#define APP_NAME        "Bastión"
#define TICK_MS         8
#define FRAME_US        33000       /* thirty frames a second are enough: the steps are 1/60 s all the same */
#define WORKER_STACK    (12 * 1024)
#define BRIDGE          2           /* clean tiles sent along rather than starting another transfer */
#define PERF_MS         10000

static void panel_close(bs_app_t *a);
static void result_show(bs_app_t *a);

static lv_color_t C(uint32_t rgb)
{
    return lv_color_hex(rgb);
}

static uint32_t bs_us(void)
{
#if defined(__XTENSA__)
    /* CPU cycles at 240 MHz: there is no microsecond clock for apps. It
     * turns over every 17.9 s, which differences of a frame never see. */
    uint32_t c;
    __asm__ volatile("rsr %0, ccount" : "=a"(c));
    return c / 240u;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)((uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u);
#endif
}

static uint32_t now_ms(void)
{
    return (uint32_t)aos_hal_uptime_ms();
}

/* ---- the rings between the two threads -------------------------------------------------- */

static void sounds_push(bs_app_t *a, bs_game_t *g)
{
    for (int i = 0; i < g->nsnd; i++) {
        uint32_t w = a->snd_w;
        if (w - a->snd_r >= 64) break;
        a->snd[w & 63] = g->snd[i];
        a->snd_w = w + 1;
    }
    g->nsnd = 0;
}

static void sounds_play(bs_app_t *a)
{
    while (a->snd_r != a->snd_w) {
        bs_audio_play(a->snd[a->snd_r & 63], 230);
        a->snd_r++;
    }
}

/* ---- the worker: a frame of the battle ---------------------------------------------------- */

static void frame_list(bs_app_t *a)
{
    uint8_t want[TW_N] = { 0 };
    for (int i = 0; i < a->world.npad; i++) {
        const bs_tower_t *t = &a->game->tw[i];
        if (t->on) want[t->type] |= (uint8_t)(1 << t->tier);
    }
    bs_art_towers(&a->art, want);
    bs_hud_layout(a->ui, a->game);
    bs_gfx_begin(&a->gfx);
    bs_scene_draw(&a->gfx, &a->art, a->ui, a->game);
    bs_hud_draw(&a->gfx, &a->art, a->ui, a->game);
}

static void perf(bs_app_t *a)
{
    uint32_t now = now_ms();
    if (!a->perf_t0) a->perf_t0 = now;
    if (now - a->perf_t0 < PERF_MS || !a->perf_frames) return;
    uint32_t ms = now - a->perf_t0, n = a->perf_frames;
    uint32_t heap_int = 0, heap_ps = 0;
    aos_hal_heap_info(&heap_int, &heap_ps);
    /* tenths by hand: a double in a log line is a call the firmware does not lend */
    uint32_t fps10 = n * 10000u / (ms ? ms : 1);
    aos_hal_log("bastion",
                "%u.%u fps, a frame %u us (sim %u, list %u, draw %u, pack %u; the longest %u), %u tiles, %u things, "
                "%u rects %u KB a frame, push %u us; heap %u KB internal, %u KB PSRAM free, %u KB held; %s wave %d, %d aliens",
                (unsigned)(fps10 / 10), (unsigned)(fps10 % 10),
                (unsigned)((a->perf_sim + a->perf_list + a->perf_draw + a->perf_pack) / n), (unsigned)(a->perf_sim / n),
                (unsigned)(a->perf_list / n), (unsigned)(a->perf_draw / n), (unsigned)(a->perf_pack / n),
                (unsigned)a->perf_worst, (unsigned)(a->perf_tiles / n), (unsigned)(a->perf_items / n),
                (unsigned)(a->perf_blits / n), (unsigned)(a->perf_px * 2u / n / 1024u), (unsigned)(a->perf_push / n),
                (unsigned)(heap_int / 1024), (unsigned)(heap_ps / 1024), (unsigned)(bs_mem_used() / 1024), a->world.id,
                a->game->wave + 1, a->game->alive);
    a->perf_frames = a->perf_tiles = a->perf_items = a->perf_blits = a->perf_px = 0;
    a->perf_sim = a->perf_list = a->perf_draw = a->perf_pack = a->perf_push = a->perf_worst = 0;
    a->perf_t0 = now;
}

static bs_slot_t *free_slot(bs_app_t *a)
{
    for (int i = 0; i < BS_SLOTS; i++) {
        if (a->slot[i].state == SL_FREE) return &a->slot[i];
    }
    return NULL;
}

/* what changed into a packet; the panel is forgotten if a push failed, and
 * one row of tiles is sent again every frame whatever happened, so anything
 * LVGL or the system painted over the battle heals in a second */
static void pack(bs_app_t *a, bs_slot_t *sl)
{
    if (a->panel_lost != a->lost_seen) {
        a->lost_seen = a->panel_lost;
        memset(a->panel_hash, 0, sizeof(uint32_t) * BS_NT);
    }
    memset(a->panel_hash + a->sweep * BS_TW, 0, sizeof(uint32_t) * BS_TW);
    a->sweep = (a->sweep + 1) % BS_TH;
    sl->nb = bs_gfx_pack(a->fb, a->fb_hash, a->panel_hash, sl->px, BS_SLOT_PX, sl->px != NULL, BRIDGE, sl->b, BS_SLOT_BLITS,
                         &sl->npx);
    sl->seq = ++a->seq;
    sl->state = SL_READY;
}

#if BS_SIM
/* BS_PANEL_CHECK=1: the board's way in the simulator. The packets are
 * made as for the panel (copied, swapped) and laid at once on a panel of
 * pretend; every tile the hashes say the panel has must then be the frame
 * buffer's to the pixel. What the panel lacks (a packet that was full)
 * may differ, and must be sent later. */
static uint16_t *s_vpanel;
static uint32_t s_vbad, s_vframes, s_vbehind;

static void panel_check(bs_app_t *a, const bs_slot_t *sl)
{
    if (!s_vpanel) s_vpanel = (uint16_t *)calloc((size_t)BS_W * BS_H, 2);
    if (!s_vpanel || !sl->px) return;
    for (int i = 0; i < sl->nb; i++) {
        const bs_blit_t *b = &sl->b[i];
        const uint16_t *src = sl->px + b->off;
        for (int y = 0; y < b->h; y++) {
            uint16_t *d = s_vpanel + (size_t)(b->y + y) * BS_W + b->x;
            for (int x = 0; x < b->w; x++, src++) d[x] = (uint16_t)((*src << 8) | (*src >> 8));
        }
    }
    s_vframes++;
    for (int t = 0; t < BS_NT; t++) {
        if (a->panel_hash[t] != a->fb_hash[t]) {
            s_vbehind++;
            continue;
        }
        int x0 = (t % BS_TW) * BS_TILE, y0 = (t / BS_TW) * BS_TILE;
        for (int y = y0; y < y0 + BS_TILE; y++) {
            if (memcmp(s_vpanel + (size_t)y * BS_W + x0, a->fb + (size_t)y * BS_W + x0, BS_TILE * 2)) {
                if (s_vbad < 5) aos_hal_log("bastion", "panel check: tile %d,%d differs (frame %u)", x0, y0, (unsigned)a->seq);
                s_vbad++;
                break;
            }
        }
    }
    if (s_vframes % 300 == 0)
        aos_hal_log("bastion", "panel check: %u frames, %u tiles wrong, %u tiles behind", (unsigned)s_vframes,
                    (unsigned)s_vbad, (unsigned)s_vbehind);
}
#endif

#if BS_SIM
/* BS_AUTO=1: it plays by itself (scripts, pictures of a crowd): a tower on
 * every pad, all of them raised, the next wave at once */
static void autoplay(bs_game_t *g)
{
    static const uint8_t ORDER[] = { TW_GATLING, TW_CANNON, TW_MISSILE, TW_LASER, TW_CRYO, TW_TESLA, TW_FLAME, TW_MORTAR,
                                     TW_RAIL, TW_GRAVITY, TW_DRONE, TW_EMP, TW_RADAR, TW_GATLING };
    if (g->state != BS_BUILD) return;
    for (int i = 0; i < g->w->npad; i++) {
        int p = (i * 5 + 2) % g->w->npad;
        for (int k = 0; k < (int)sizeof ORDER && !g->tw[p].on; k++) {
            int t = ORDER[(p + k) % (int)sizeof ORDER];
            if (g->kit.owned[t] && !bs_game_build(g, p, t)) break;
        }
    }
    for (int i = 0; i < g->w->npad; i++) {
        if (g->tw[i].on && g->tw[i].tier < BS_TIERS - 1) bs_game_upgrade(g, i);
    }
    if (g->state_t > 0.5f) bs_game_call_wave(g);
}
#endif

static void battle_frame(bs_app_t *a, bs_slot_t *sl)
{
    bs_game_t *g = a->game;
    bs_ui_t *ui = a->ui;
    uint32_t t0 = bs_us(), now = now_ms();
    float dt = a->clock_reset ? 0.033f : (float)(now - a->last_ms) / 1000.0f;
    a->clock_reset = false;
    a->last_ms = now;
    if (dt > 0.06f) dt = 0.06f;

    while (a->in_r != a->in_w) {
        const bs_input_t *e = &a->in[a->in_r & 15];
        bs_hud_tap(ui, g, e->x, e->y);
        a->in_r++;
    }
    a->acc += dt * (float)ui->speed;
    int steps = 0;
    while (a->acc >= BS_DT && steps < 11) {
        bs_game_step(g);
        a->acc -= BS_DT;
        steps++;
    }
    if (a->acc > BS_DT) a->acc = 0;
#if BS_SIM
    if (getenv("BS_AUTO")) autoplay(g);
    /* BS_FAST=<n>: that many steps more a frame */
    for (int i = getenv("BS_FAST") ? atoi(getenv("BS_FAST")) : 0; i > 0; i--) bs_game_step(g);
#endif
    sounds_push(a, g);
    ui->t += dt;
    if (ui->hint_t > 0) ui->hint_t -= dt;
    if (ui->banner_t > 0) ui->banner_t -= dt;
    if (g->state == BS_WAVE && ui->seen_wave != g->wave) {
        ui->seen_wave = g->wave;
        ui->banner_t = 1.8f;
    }
    /* a goal's banner stays four seconds of the clock's, whatever the speed */
    if (ui->mile_t > 0) ui->mile_t -= dt;
    if (g->miles != ui->seen_miles) {
        ui->seen_miles = g->miles;
        ui->mile_t = 4.0f;
    }
    uint32_t t1 = bs_us();
    frame_list(a);
    uint32_t t2 = bs_us();
    int tiles = bs_gfx_end(&a->gfx, a->fb, a->fb_hash, a->fb_full);
    a->fb_full = false;
    uint32_t t3 = bs_us();
    pack(a, sl);
#if BS_SIM
    if (sl->px) panel_check(a, sl);
#endif
    uint32_t t4 = bs_us();
    a->perf_frames++;
    a->perf_tiles += (uint32_t)tiles;
    a->perf_items += (uint32_t)a->gfx.nitem;
    a->perf_blits += (uint32_t)sl->nb;
    a->perf_px += sl->npx;
    a->perf_sim += t1 - t0;
    a->perf_list += t2 - t1;
    a->perf_draw += t3 - t2;
    a->perf_pack += t4 - t3;
    if (t4 - t0 > a->perf_worst) a->perf_worst = t4 - t0;
    perf(a);
}

/* ---- the worker: a battle's art from the card ---------------------------------------------- */

static bool battle_load(bs_app_t *a)
{
    bs_pak_t *pak = &a->art.pak;
    int fails = pak->fails;
    char name[BS_NAME_LEN];
    const char *id = a->card[a->sel_world].head.id;
    const bs_entry_t *e;
    snprintf(name, sizeof name, "w_%s_def", id);
    char *txt = (char *)bs_pak_get(pak, name, NULL);
    bool ok = txt && bs_world_parse(&a->world, txt, false);
    bs_free(txt);
    if (!ok) return false;
    a->fb = (uint16_t *)bs_malloc((size_t)BS_W * BS_H * 2);
    if (!a->fb) return false;
    snprintf(name, sizeof name, "w_%s_bg", id);
    a->bg = (uint16_t *)bs_pak_get(pak, name, &e);
    if (!a->bg || e->w != BS_W || e->h != BS_H) return false;
    snprintf(name, sizeof name, "w_%s_z", id);
    a->depth = (uint8_t *)bs_pak_get(pak, name, &e);
    if (a->depth && (e->w != BS_W || e->h != BS_H)) {
        bs_free(a->depth);
        a->depth = NULL;
    }
    bool packets = a->direct;
#if BS_SIM
    packets = getenv("BS_PANEL_CHECK") != NULL;
#endif
    for (int i = 0; i < BS_SLOTS && packets; i++) {
        a->slot[i].px = (uint16_t *)bs_malloc(sizeof(uint16_t) * BS_SLOT_PX);
        if (!a->slot[i].px) return false;
    }
    bs_kit_t kit;
    bs_save_kit(&a->save, &kit);
    kit.mode = (uint8_t)a->mode;
    bool all = a->mode == BS_MODE_FREE;
#if BS_SIM
    if (getenv("BS_ALL")) all = true;
#endif
    if (all) {
        /* the free mode: every tower and power, whatever the laboratory has */
        memset(kit.owned, 1, sizeof kit.owned);
        for (int i = 0; i < PW_N; i++) {
            if (!kit.power[i]) kit.power[i] = 1;
        }
    }
    /* without end, any alien of the world may come, and its boss */
    uint32_t aliens = bs_world_aliens(&a->world, a->sel_sector);
    if (a->mode == BS_MODE_ENDLESS) {
        for (int k = 0; k < BS_SECTORS; k++) aliens |= bs_world_aliens(&a->world, k);
        aliens |= 1u << a->world.boss;
        if (a->world.boss == AL_QUEEN) aliens |= 1u << AL_GRUB;
    }
    if (!bs_art_battle(&a->art, aliens, a->world.hue)) return false;
    a->music = bs_audio_piece(pak, a->world.music, &a->music_len);
    if (pak->fails != fails) return false;
    bs_gfx_world(&a->gfx, a->bg, a->depth);
    bs_game_start(a->game, &a->world, a->sel_sector, &kit);
#if BS_SIM
    if (getenv("BS_CREDITS")) a->game->credits = atoi(getenv("BS_CREDITS"));
    if (getenv("BS_LIVES")) a->game->lives = atoi(getenv("BS_LIVES"));
    /* BS_MILE=<n>: a goal every n waves of the mode without end (to see one) */
    if (getenv("BS_MILE") && atoi(getenv("BS_MILE")) > 0 && a->game->mile_step) a->game->mile_step = atoi(getenv("BS_MILE"));
    /* BS_SHORT=<n>: the sector ends after n waves (to see a victory) */
    if (getenv("BS_SHORT") && atoi(getenv("BS_SHORT")) > 0 && atoi(getenv("BS_SHORT")) < a->game->nwaves)
        a->game->nwaves = atoi(getenv("BS_SHORT"));
#endif
    return true;
}

static void job_run(bs_app_t *a)
{
    uint32_t t0 = now_ms();
    bool ok = battle_load(a);
    aos_hal_log("bastion", "%s sector %d %s in %u ms, %u KB held", a->card[a->sel_world].head.id, a->sel_sector + 1,
                ok ? "loaded" : "NOT loaded", (unsigned)(now_ms() - t0), (unsigned)(bs_mem_used() / 1024));
    a->load_done = ok ? LOAD_OK : LOAD_FAILED;
    a->job = JOB_NONE;
}

static void worker_fn(void *arg)
{
    bs_app_t *a = (bs_app_t *)arg;
    uint32_t due = bs_us();
    while (!aos_hal_worker_should_stop()) {
        if (a->job) {
            job_run(a);
            continue;
        }
        if (!a->run) {
            a->parked = true;
            aos_hal_worker_sleep(4);
            due = bs_us();
            continue;
        }
        a->parked = false;
        if (!a->run) continue;
        bs_slot_t *sl = free_slot(a);
        if (!sl) {
            aos_hal_worker_sleep(1);
            continue;
        }
        battle_frame(a, sl);
        /* the next frame is due a frame's time after this one was; never
         * without a rest (core 0's idle task and the watchdog), and a frame
         * that came late does not make the next ones hurry */
        due += FRAME_US;
        uint32_t now = bs_us();
        int32_t ahead = (int32_t)(due - now);
        if (ahead < -FRAME_US * 2 || ahead > FRAME_US * 2) {
            due = now;
            ahead = 0;
        }
        aos_hal_worker_sleep(ahead > 1500 ? (uint32_t)ahead / 1000u : 1);
    }
    a->parked = true;
}

/* LVGL's side: the worker stops between two frames, and the battle is ours */
static void park(bs_app_t *a)
{
    a->run = false;
    if (!a->worker_on) return;
    /* parked may still say true from before it woke: wait for a frame's
     * worth of quiet (the flag is written at the top of every turn) */
    a->parked = false;
    uint32_t t0 = now_ms();
    while (!a->parked && now_ms() - t0 < 600) {
    }
}

/* ---- frames to the panel (LVGL's timer) ------------------------------------------------------ */

static void push_frames(bs_app_t *a)
{
    for (int k = 0; k < BS_SLOTS; k++) {
        int best = -1;
        for (int i = 0; i < BS_SLOTS; i++) {
            if (a->slot[i].state == SL_READY && (best < 0 || (int32_t)(a->slot[i].seq - a->slot[best].seq) < 0)) best = i;
        }
        if (best < 0) return;
        bs_slot_t *sl = &a->slot[best];
        uint32_t t0 = bs_us();
        if (a->direct && sl->px) {
            bool ok = true;
            for (int i = 0; i < sl->nb && ok; i++) {
                const bs_blit_t *b = &sl->b[i];
                ok = aos_hal_display_blit(b->x, b->y, b->w, b->h, sl->px + b->off);
            }
            if (!ok) a->panel_lost++;
        } else if (a->canvas) {
            lv_area_t c;
            lv_obj_get_coords(a->canvas, &c);
            for (int i = 0; i < sl->nb; i++) {
                const bs_blit_t *b = &sl->b[i];
                lv_area_t ar = { c.x1 + b->x, c.y1 + b->y, c.x1 + b->x + b->w - 1, c.y1 + b->y + b->h - 1 };
                lv_obj_invalidate_area(a->canvas, &ar);
            }
        }
        a->perf_push += bs_us() - t0;
        /* the one before has surely left: this push waited for it */
        if (a->sent >= 0 && a->sent != best) a->slot[a->sent].state = SL_FREE;
        if (a->direct && sl->px) {
            sl->state = SL_SENT;
            a->sent = best;
        } else {
            sl->state = SL_FREE;
            a->sent = -1;
        }
    }
}

static void slots_reset(bs_app_t *a)
{
    for (int i = 0; i < BS_SLOTS; i++) a->slot[i].state = SL_FREE;
    a->sent = -1;
}

/* the worker stops drawing; LVGL shows the frame from the canvas */
static void battle_hold(bs_app_t *a)
{
    if (a->run) park(a);
}

static void battle_resume(bs_app_t *a)
{
    if (a->run || !a->loaded) return;
    a->clock_reset = true;
    a->run = true;
}

/* ---- panels over the battle ------------------------------------------------------------------ */

static lv_obj_t *panel_open(bs_app_t *a, int kind)
{
    panel_close(a);
    battle_hold(a);
    lv_obj_t *p = bs_sheet_panel(a->root, 336, a->loaded && a->world.accent ? a->world.accent : BS_ACCENT);
    a->panel = lv_obj_get_parent(p);
    a->panel_kind = kind;
    bs_audio_pause(kind == PN_PAUSE);
    if (a->canvas) lv_obj_invalidate(a->canvas);
    return p;
}

static void panel_close(bs_app_t *a)
{
    if (!a->panel) return;
    lv_obj_delete(a->panel);
    a->panel = NULL;
    a->panel_kind = PN_NONE;
    bs_audio_pause(false);
    /* the timer paints the frame back where the panel was before the
     * worker writes into it again (battle_tick) */
    a->repaint = true;
}

static void ev_resume(lv_event_t *e)
{
    panel_close((bs_app_t *)lv_event_get_user_data(e));
}

static void ev_restart(lv_event_t *e)
{
    bs_app_t *a = (bs_app_t *)lv_event_get_user_data(e);
    int w = a->sel_world, s = a->sel_sector;
    bs_battle_quit(a);
    bs_battle_start(a, w, s);
}

static void ev_next(lv_event_t *e)
{
    bs_app_t *a = (bs_app_t *)lv_event_get_user_data(e);
    int w = a->sel_world, s = a->sel_sector + 1;
    if (s >= BS_SECTORS) {
        s = 0;
        w++;
    }
    bs_battle_quit(a);
    if (w < a->ncard && bs_save_open(&a->save, w, s)) bs_battle_start(a, w, s);
    else bs_menu_show(a, ST_MAP);
}

static void ev_map(lv_event_t *e)
{
    bs_app_t *a = (bs_app_t *)lv_event_get_user_data(e);
    bs_battle_quit(a);
    bs_menu_show(a, ST_MAP);
}

static void ev_lab(lv_event_t *e)
{
    bs_app_t *a = (bs_app_t *)lv_event_get_user_data(e);
    bs_battle_quit(a);
    a->lab_back = ST_MAP;
    bs_menu_show(a, ST_LAB);
}

static void ev_sfx(lv_event_t *e)
{
    bs_app_t *a = (bs_app_t *)lv_event_get_user_data(e);
    lv_label_set_text(lv_obj_get_child(lv_event_get_target(e), 0), bs_sfx_text(a, true));
}

static void ev_music(lv_event_t *e)
{
    bs_app_t *a = (bs_app_t *)lv_event_get_user_data(e);
    lv_label_set_text(lv_obj_get_child(lv_event_get_target(e), 0), bs_music_text(a, true));
}

/* the mode without end has no last wave: the player leaves when it suits,
 * and what was held counts as if the fort had fallen there */
static void ev_retire(lv_event_t *e)
{
    bs_app_t *a = (bs_app_t *)lv_event_get_user_data(e);
    panel_close(a);
    result_show(a);
}

static void pause_show(bs_app_t *a)
{
    if (!a->loaded || a->panel) return;
    uint32_t acc = a->world.accent;
    lv_obj_t *p = panel_open(a, PN_PAUSE);
    bs_label(p, _("Pausa"), aos_font_title, acc);
    char line[200];
    if (a->mode == BS_MODE_ENDLESS) snprintf(line, sizeof line, "%.60s · %s", _(a->world.name), _("Supervivencia"));
    else snprintf(line, sizeof line, "%.60s · %s %d%s%s", _(a->world.name), _("Sector"), a->sel_sector + 1,
                  a->mode == BS_MODE_FREE ? " · " : "", a->mode == BS_MODE_FREE ? _("Libre") : "");
    bs_wrap(p, line, aos_font_small, 0xB0B8C8, 300);
    if (a->mode == BS_MODE_ENDLESS) {
        int step = a->game->mile_step > 0 ? a->game->mile_step : BS_MILE_STEP;
        snprintf(line, sizeof line, _("Próxima meta: oleada %d"), (a->game->wave / step + 1) * step);
        bs_wrap(p, line, aos_font_small, 0xFFD23C, 300);
    }
    bs_button(p, _("Seguir"), acc, true, 308, 56, ev_resume, a);
    lv_obj_t *r = bs_row(p, 308, 8);
    bs_button(r, bs_sfx_text(a, false), acc, false, 150, 50, ev_sfx, a);
    bs_button(r, bs_music_text(a, false), acc, false, 150, 50, ev_music, a);
    bs_button(p, _("Empezar de nuevo"), acc, false, 308, 50, ev_restart, a);
    if (a->mode == BS_MODE_ENDLESS) bs_button(p, _("Retirarse y cobrar"), acc, false, 308, 50, ev_retire, a);
    else bs_button(p, _("Salir al mapa"), acc, false, 308, 50, ev_map, a);
}

/* what a battle leaves: stars, cores for the laboratory, experience.
 * The harder purse pays more cores and the easier one fewer; the mode
 * without end pays by the waves held and keeps the record; the free mode
 * leaves nothing. */
static void result_take(bs_app_t *a)
{
    bs_game_t *g = a->game;
    int w = a->sel_world, s = a->sel_sector;
    int level = w * 3 + s;
    static const int PAY[BS_DIFF_N] = { 100, 80, 130 };
    int pay = PAY[a->save.diff < BS_DIFF_N ? a->save.diff : 0];
    a->res_rank = bs_rank_of(a->save.xp);
    a->res_new = 0;
    a->res_cores = 0;
    a->res_record = false;
    if (a->mode == BS_MODE_FREE) {
        /* what was seen is seen, in any mode */
        if (g->seen & ~a->save.seen) {
            a->save.seen |= g->seen;
            bs_save_store(&a->save);
        }
        aos_hal_log("bastion", "%s sector %d, free mode: wave %d/%d, %d lives of %d, %d kills", a->world.id, s + 1, g->wave,
                    g->nwaves, g->lives, g->max_lives, g->kills);
        return;
    }
    if (a->mode == BS_MODE_ENDLESS) {
        /* the waves held, and what the goals reached paid */
        int held = g->wave;
        a->res_cores = (held * (2 + w) / 4 + g->cores_won) * pay / 100;
        if (held > a->save.best[w]) {
            a->save.best[w] = (uint16_t)(held > 65535 ? 65535 : held);
            a->res_record = true;
        }
    } else if (g->state == BS_WON) {
        int old = a->save.stars[w][s];
        if (g->stars > old) {
            a->res_new = g->stars - old;
            a->save.stars[w][s] = (uint8_t)g->stars;
        }
        a->res_cores = (4 + level / 2 + a->res_new * (6 + w)) * pay / 100;
        a->save.wins++;
    } else {
        a->res_cores = g->wave / 2;
    }
    /* a run without end kills thousands: a third of its experience, or
     * two of them would be the whole of the ranks (the user's 49 waves
     * were 6379, a campaign sector is some 500) */
    if (a->mode == BS_MODE_ENDLESS) g->xp /= 3;
    a->save.cores += a->res_cores;
    a->save.xp += g->xp;
    a->save.kills += g->kills;
    a->save.seen |= g->seen;
    bs_save_store(&a->save);
    aos_hal_log("bastion", "%s sector %d mode %d purse %d %s: wave %d/%d, %d lives of %d, %d kills, +%d cores, +%d xp",
                a->world.id, s + 1, a->mode, a->save.diff,
                g->state == BS_WON ? "won" : g->state == BS_LOST ? "lost" : "left", g->wave,
                a->mode == BS_MODE_ENDLESS ? 0 : g->nwaves, g->lives, g->max_lives, g->kills, a->res_cores, g->xp);
}

static void result_show(bs_app_t *a)
{
    if (a->panel || a->result_done) return;
    a->result_done = true;
    battle_hold(a);
    result_take(a);
    bs_game_t *g = a->game;
    bool won = g->state == BS_WON;
    bool endless = a->mode == BS_MODE_ENDLESS, freem = a->mode == BS_MODE_FREE;
    uint32_t acc = a->world.accent;
    lv_obj_t *p = panel_open(a, PN_RESULT);
    bs_wrap(p, endless ? _("Fin de la supervivencia") : won ? _("¡Victoria!") : _("El fuerte cayó"), aos_font_title,
            won || endless ? 0xFFD23C : 0xFF5040, 300);
    char line[200];
    if (won || (endless && g->miles > 0)) {
        lv_obj_t *row = bs_row(p, LV_SIZE_CONTENT, 8);
        for (int i = 0; i < 3; i++) bs_star(a, row, i < g->stars, 52);
    }
    if (endless) snprintf(line, sizeof line, _("Oleadas aguantadas: %d"), g->wave);
    else if (won) snprintf(line, sizeof line, _("Vida del fuerte: %d de %d"), g->lives, g->max_lives);
    else snprintf(line, sizeof line, _("Llegaste a la oleada %d de %d"), g->wave + 1, g->nwaves);
    bs_wrap(p, line, aos_font_body, 0xE0E4EC, 304);
    if (endless) {
        if (a->res_record) snprintf(line, sizeof line, "%s", _("¡Récord nuevo!"));
        else snprintf(line, sizeof line, _("Tu récord en este mundo: %d"), (int)a->save.best[a->sel_world]);
        bs_wrap(p, line, aos_font_small, a->res_record ? 0x60FF90 : 0xB0B8C8, 304);
    }
    if (freem) {
        snprintf(line, sizeof line, _("Bajas: %d"), g->kills);
        bs_wrap(p, line, aos_font_small, 0xB0B8C8, 304);
        bs_wrap(p, _("El modo libre no da núcleos ni experiencia."), aos_font_small, 0xB0B8C8, 304);
    } else {
        snprintf(line, sizeof line, _("Bajas: %d · Núcleos: +%d · Experiencia: +%d"), g->kills, a->res_cores, g->xp);
        bs_wrap(p, line, aos_font_small, 0xB0B8C8, 304);
    }
    int rank = bs_rank_of(a->save.xp);
    if (rank > a->res_rank) {
        snprintf(line, sizeof line, _("¡Subiste al rango %d! Tus torres pegan un 1 %% más."), rank);
        bs_wrap(p, line, aos_font_small, 0x60FF90, 304);
    }
    if (!won && !endless && !freem)
        bs_wrap(p, _("Gastá los núcleos en el laboratorio y volvé más fuerte."), aos_font_small, 0xB0B8C8, 304);
    int w = a->sel_world, s = a->sel_sector + 1;
    if (s >= BS_SECTORS) {
        s = 0;
        w++;
    }
    lv_obj_t *r;
    if (a->mode == BS_MODE_CAMPAIGN && won && w < a->ncard) {
        bs_button(p, s ? _("Sector siguiente") : _("Mundo siguiente"), acc, true, 308, 54, ev_next, a);
        r = bs_row(p, 308, 8);
        bs_button(r, _("Otra vez"), acc, false, 150, 48, ev_restart, a);
        bs_button(r, _("Laboratorio"), acc, false, 150, 48, ev_lab, a);
        bs_button(p, _("Mapa"), acc, false, 308, 48, ev_map, a);
    } else {
        bs_button(p, _("Otra vez"), acc, true, 308, 54, ev_restart, a);
        r = bs_row(p, 308, 8);
        bs_button(r, _("Laboratorio"), acc, false, 150, 48, ev_lab, a);
        bs_button(r, _("Mapa"), acc, false, 150, 48, ev_map, a);
    }
}

/* ---- a battle comes and goes ---------------------------------------------------------------- */

void bs_battle_quit(bs_app_t *a)
{
    park(a);
    /* a battle left half way still showed its aliens: the gallery keeps them */
    if (a->loaded && (a->game->seen & ~a->save.seen)) {
        a->save.seen |= a->game->seen;
        bs_save_store(&a->save);
    }
    panel_close(a);
    a->repaint = false;
    if (a->canvas) lv_obj_delete(a->canvas);
    if (a->touch) lv_obj_delete(a->touch);
    if (a->loading) lv_obj_delete(a->loading);
    a->canvas = a->touch = a->loading = a->load_bar = NULL;
    for (int i = 0; i < BS_SLOTS; i++) {
        bs_free(a->slot[i].px);
        a->slot[i].px = NULL;
    }
    slots_reset(a);
    bs_gfx_world(&a->gfx, NULL, NULL);
    bs_free(a->bg);
    bs_free(a->depth);
    bs_free(a->fb);
    bs_free(a->music);
    a->bg = a->fb = NULL;
    a->depth = a->music = NULL;
    bs_world_free(&a->world);
    bs_art_battle_free(&a->art);
    a->loaded = false;
    a->in_r = a->in_w;
    a->snd_r = a->snd_w;
}

/* a finger on the field: where it lifts, still and short */
/* A tap is any press that lifts near where it began. Not aos_gesture: that one
 * drops a press of 300 to 550 ms, one that rolls 10 px, and hands the second of
 * two quick taps as a double one; here all three are somebody building a tower.
 * What counts is where the finger went down: it is where they aimed. */
#define TAP_SLIDE 30

static void ev_touch(lv_event_t *e)
{
    bs_app_t *a = (bs_app_t *)lv_event_get_user_data(e);
    lv_indev_t *in = lv_indev_active();
    if (!in) return;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    if (lv_event_get_code(e) == LV_EVENT_PRESSED) {
        a->down_x = (int16_t)p.x;
        a->down_y = (int16_t)p.y;
        a->down = true;
        return;
    }
    if (!a->down) return;
    a->down = false;
    if (lv_event_get_code(e) != LV_EVENT_RELEASED || !a->run) return;
    if (abs((int)p.x - a->down_x) > TAP_SLIDE || abs((int)p.y - a->down_y) > TAP_SLIDE) return;
    uint32_t w = a->in_w;
    if (w - a->in_r >= 16) return;
    a->in[w & 15].x = a->down_x;
    a->in[w & 15].y = a->down_y;
    a->in_w = w + 1;
}

static void battle_begin(bs_app_t *a)
{
    bs_ui_init(a->ui);
    bs_hud_strings(a->ui);
    a->ui->speed = a->save.speed >= 1 && a->save.speed <= 3 ? a->save.speed : 1;
    bs_audio_music(a->world.music, a->music, a->music_len);
    a->music = NULL;
    a->result_done = false;
    a->acc = 0;
    a->in_r = a->in_w;
    a->snd_r = a->snd_w;
    a->perf_t0 = a->perf_frames = 0;
    slots_reset(a);
    memset(a->panel_hash, 0, sizeof(uint32_t) * BS_NT);
    /* the first frame now, on this thread, for LVGL to paint whole */
    frame_list(a);
    bs_gfx_end(&a->gfx, a->fb, a->fb_hash, true);
    a->fb_full = false;
    if (a->loading) lv_obj_delete(a->loading);
    a->loading = a->load_bar = NULL;
    a->canvas = lv_canvas_create(a->root);
    lv_canvas_set_buffer(a->canvas, a->fb, BS_W, BS_H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_size(a->canvas, BS_W, BS_H);
    lv_obj_set_pos(a->canvas, 0, 0);
    lv_image_set_antialias(a->canvas, false);
    lv_obj_remove_flag(a->canvas, LV_OBJ_FLAG_CLICKABLE);
    /* a bare layer over the frame, for the taps: no style, so pressing it
     * never makes LVGL paint anything over the battle */
    a->touch = lv_obj_create(a->root);
    lv_obj_remove_style_all(a->touch);
    lv_obj_set_size(a->touch, BS_W, BS_H);
    lv_obj_set_pos(a->touch, 0, 0);
    lv_obj_remove_flag(a->touch, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(a->touch, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(a->touch, ev_touch, LV_EVENT_PRESSED, a);
    lv_obj_add_event_cb(a->touch, ev_touch, LV_EVENT_RELEASED, a);
    lv_obj_add_event_cb(a->touch, ev_touch, LV_EVENT_PRESS_LOST, a);
    a->down = false;
    a->loaded = true;
    a->state = ST_BATTLE;
    a->button_pause = false;
    a->repaint = true;
    aos_hal_log("bastion", "%s sector %d, mode %d, purse %d: %d waves, %d pads, %u KB held, depth %d", a->world.id,
                a->sel_sector + 1, a->mode, a->save.diff, a->mode == BS_MODE_ENDLESS ? 0 : a->game->nwaves, a->world.npad,
                (unsigned)(bs_mem_used() / 1024), a->depth != NULL);
}

void bs_battle_start(bs_app_t *a, int world, int sector)
{
    if (world < 0 || world >= a->ncard || a->state == ST_LOADING) return;
    a->sel_world = world;
    a->sel_sector = sector;
    a->state = ST_LOADING;
    /* the menus' pictures go before the battle's come in */
    bs_menu_free(a);
    const bs_world_t *w = &a->card[world].head;
    a->loading = bs_plain(a->root);
    lv_obj_set_size(a->loading, lv_pct(100), lv_pct(100));
    lv_obj_t *l = bs_wrap(a->loading, _(w->name), aos_font_title, w->accent, 320);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, -56);
    char line[80];
    if (a->mode == BS_MODE_ENDLESS) snprintf(line, sizeof line, "%s", _("Supervivencia"));
    else snprintf(line, sizeof line, "%s %d", _("Sector"), sector + 1);
    l = bs_label(a->loading, line, aos_font_body, 0xE0E4EC);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, -6);
    l = bs_label(a->loading, _("Desplegando defensas..."), aos_font_small, 0x8088A0);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, 30);
    a->load_bar = lv_bar_create(a->loading);
    lv_obj_set_size(a->load_bar, 220, 8);
    lv_obj_align(a->load_bar, LV_ALIGN_CENTER, 0, 64);
    lv_obj_set_style_bg_color(a->load_bar, C(0x283040), 0);
    lv_obj_set_style_bg_opa(a->load_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(a->load_bar, C(w->accent), LV_PART_INDICATOR);
    a->art.step = 0;
    a->art.steps = 0;
    a->load_done = LOAD_NONE;
    a->job = JOB_LOAD;
}

/* ---- LVGL's side ----------------------------------------------------------------------------- */

static void loading_tick(bs_app_t *a)
{
    /* without a worker the reading is done here, once the page is up */
    if (a->job && !a->worker_on) {
        lv_refr_now(NULL);
        job_run(a);
    }
    if (a->load_bar && a->art.steps > 0) lv_bar_set_value(a->load_bar, a->art.step * 100 / a->art.steps, LV_ANIM_OFF);
    if (a->load_done == LOAD_NONE || a->hidden) return;
    bool ok = a->load_done == LOAD_OK;
    a->load_done = LOAD_NONE;
    if (ok) {
        battle_begin(a);
        return;
    }
    bs_battle_quit(a);
    bs_menu_show(a, ST_MAP);
    aos_ui_toast(_("No se pudo cargar la batalla: puede faltar memoria"), 4000);
}

static void battle_tick(bs_app_t *a)
{
    bs_game_t *g = a->game;
    if (a->panel || a->hidden) return;
    if (!a->run) {
        /* coming in, or back from a panel: LVGL paints the frame over
         * whatever was there before the worker writes into it again */
        if (a->repaint && a->direct) lv_refr_now(NULL);
        a->repaint = false;
        battle_resume(a);
    }
    if (a->button_pause || a->ui->want_pause) {
        a->button_pause = false;
        a->ui->want_pause = false;
        if (g->state == BS_BUILD || g->state == BS_WAVE) {
            pause_show(a);
            return;
        }
    }
    push_frames(a);
    sounds_play(a);
    if (!a->worker_on) {
        bs_slot_t *sl = free_slot(a);
        if (sl) battle_frame(a, sl);
        push_frames(a);
    }
    if ((g->state == BS_WON || g->state == BS_LOST) && g->state_t > 2.4f) {
        if (a->ui->speed != a->save.speed) a->save.speed = (uint8_t)a->ui->speed;
        result_show(a);
    }
}

static bool s_want_exit;

/* a swipe in the menus: the map's worlds, or back; from the title, out */
static void swiped(bs_app_t *a, int dir)
{
    if (a->state == ST_BATTLE || a->state == ST_LOADING) return;
    /* the chip and LVGL may both tell of the same one */
    uint32_t now = lv_tick_get();
    if (a->swipe_t && now - a->swipe_t < 350) return;
    a->swipe_t = now ? now : 1;
    if (bs_menu_swipe(a, dir)) return;
    if (dir > 0 && !bs_menu_back(a)) s_want_exit = true;
}

static void gesture_cb(lv_event_t *e)
{
    lv_indev_t *in = lv_indev_active();
    if (!in) return;
    lv_dir_t d = lv_indev_get_gesture_dir(in);
    if (d == LV_DIR_RIGHT) swiped((bs_app_t *)lv_event_get_user_data(e), 1);
    else if (d == LV_DIR_LEFT) swiped((bs_app_t *)lv_event_get_user_data(e), -1);
}

static void timer_cb(lv_timer_t *tm)
{
    bs_app_t *a = (bs_app_t *)lv_timer_get_user_data(tm);
    if (s_want_exit) {
        s_want_exit = false;
        aos_ui_back();
        return;
    }
    int gst = aos_ui_take_gesture();
    if (a->state == ST_BATTLE && a->loaded) {
        battle_tick(a);
    } else if (a->state == ST_LOADING) {
        loading_tick(a);
    } else {
        if (gst == AOS_TOUCH_GESTURE_RIGHT) swiped(a, 1);
        else if (gst == AOS_TOUCH_GESTURE_LEFT) swiped(a, -1);
        bs_menu_tick(a);
    }
    bs_audio_pump();
}

/* ---- life cycle --------------------------------------------------------------------------------- */

static void *bastion_create(aos_app_t *self, lv_obj_t *root)
{
    bs_app_t *a = (bs_app_t *)bs_calloc(sizeof(bs_app_t));
    if (!a) return NULL;
    a->self = self;
    a->root = root;
    a->sent = -1;
    a->direct = !BS_SIM;
    s_want_exit = false;
    a->game = (bs_game_t *)bs_calloc(sizeof(bs_game_t));
    a->ui = (bs_ui_t *)bs_calloc(sizeof(bs_ui_t));
    a->fb_hash = (uint32_t *)bs_calloc(sizeof(uint32_t) * BS_NT);
    a->panel_hash = (uint32_t *)bs_calloc(sizeof(uint32_t) * BS_NT);
    bool ok = a->game && a->ui && a->fb_hash && a->panel_hash && bs_gfx_init(&a->gfx);
    lv_obj_set_style_bg_color(root, C(0x05070C), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(root, gesture_cb, LV_EVENT_GESTURE, a);
    bs_save_load(&a->save);
    a->mode = a->save.mode;
#if BS_SIM
    if (getenv("BS_CORES")) a->save.cores = atoi(getenv("BS_CORES"));
    if (getenv("BS_SEEN")) a->save.seen = (uint32_t)strtoul(getenv("BS_SEEN"), NULL, 16);
#endif
    char path[200];
    snprintf(path, sizeof path, "%.150s/bastion.pak", aos_hal_path_apps() ? aos_hal_path_apps() : ".");
    a->art_ok = ok && bs_art_open(&a->art, path);
    if (a->art_ok) {
        bs_audio_set(a->save.sfx, a->save.music);
        bs_audio_open(&a->art.pak);
        bs_cards_load(a);
        /* on core 0, below LVGL: it is busy most of a battle (aos_hal.h) */
        a->worker_on = aos_hal_worker_start_on("bastion", worker_fn, a, WORKER_STACK, 0, 3);
        if (!a->worker_on) aos_hal_log("bastion", "no worker: everything on LVGL's thread");
    }
    bs_menu_show(a, ST_TITLE);
    a->timer = lv_timer_create(timer_cb, TICK_MS, a);
#if BS_SIM
    /* BS_WORLD=<n> [BS_SECTOR=<k>] opens that battle straight away (scripts) */
    if (getenv("BS_MODE")) a->mode = atoi(getenv("BS_MODE")) % BS_MODE_N;
    if (getenv("BS_DIFF")) a->save.diff = (uint8_t)(atoi(getenv("BS_DIFF")) % BS_DIFF_N);
    if (getenv("BS_WORLD") && a->ncard) {
        bs_battle_start(a, atoi(getenv("BS_WORLD")) % a->ncard, getenv("BS_SECTOR") ? atoi(getenv("BS_SECTOR")) % 3 : 0);
    }
#endif
    aos_hal_log("bastion", "open, %d worlds, %u KB held", a->ncard, (unsigned)(bs_mem_used() / 1024));
    return a;
}

static void bastion_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    bs_app_t *a = (bs_app_t *)inst;
    if (!a) return;
    if (a->timer) lv_timer_delete(a->timer);
    a->timer = NULL;
    a->run = false;
    a->art.stop = true;             /* a load half way gives up */
    if (a->worker_on) aos_hal_worker_stop();
    a->worker_on = false;
    bs_battle_quit(a);
    bs_menu_free(a);
    for (int i = 0; i < a->ncard; i++) bs_free(a->card[i].thumb);
    bs_audio_close();
    bs_art_close(&a->art);
    bs_gfx_free(&a->gfx);
    bs_free(a->fb_hash);
    bs_free(a->panel_hash);
    bs_free(a->game);
    bs_free(a->ui);
    bs_free(a);
    /* what the app's own allocator still holds: 0 unless something leaked */
    aos_hal_log("bastion", "closed, %u bytes of its own still held", (unsigned)bs_mem_used());
}

static void bastion_show(aos_app_t *self, void *inst)
{
    (void)self;
    bs_app_t *a = (bs_app_t *)inst;
    if (!a) return;
    a->hidden = false;
    /* the catalogue may have been read again while we were away */
    if (a->loaded && !a->run) bs_hud_strings(a->ui);
    bs_audio_pause(a->panel != NULL && a->panel_kind == PN_PAUSE);
    /* whatever the system drew meanwhile: the panel is not ours any more */
    a->panel_lost++;
}

static void bastion_hide(aos_app_t *self, void *inst)
{
    (void)self;
    bs_app_t *a = (bs_app_t *)inst;
    if (!a) return;
    a->hidden = true;
    if (a->state == ST_BATTLE && a->loaded) {
        battle_hold(a);
        if (!a->panel && (a->game->state == BS_BUILD || a->game->state == BS_WAVE)) pause_show(a);
    }
    bs_audio_pause(true);
}

static bool bastion_back(aos_app_t *self, void *inst)
{
    (void)self;
    bs_app_t *a = (bs_app_t *)inst;
    if (!a) return false;
    if (a->state == ST_LOADING) return true;
    if (a->state == ST_BATTLE) {
        if (a->panel_kind == PN_PAUSE) {
            panel_close(a);
        } else if (!a->panel) {
            battle_hold(a);
            if (a->game->state == BS_BUILD || a->game->state == BS_WAVE) pause_show(a);
        }
        return true;
    }
    return bs_menu_back(a);
}

static bool bastion_button(aos_app_t *self, void *inst, int action)
{
    (void)self;
    bs_app_t *a = (bs_app_t *)inst;
    if (!a || a->state != ST_BATTLE || !a->loaded || a->panel_kind == PN_RESULT) return false;
    if (action != AOS_BUTTON_CLICK) return action == AOS_BUTTON_PRESS;
    if (a->panel_kind == PN_PAUSE) panel_close(a);
    else a->button_pause = true;
    return true;
}

/* a fort's keep under its shield, and three lit shots going out */
static const uint8_t BASTION_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, 0, -6, 60, 60, AIC_CIRCLE, AIC_C_LIT(0x38D8FF), 70),
    AIC_BORDER(3, AIC_C_LIT(0x38D8FF), 255),
    AIC_RECT(AIC_CENTER, 0, 14, 44, 26, 6, AIC_C_LIT(0x5D6883), 255),
    AIC_GRAD(AIC_C_LIT(0x2A3044), AIC_GRAD_VER),
    AIC_RECT(AIC_CENTER, 0, -8, 26, 30, 5, AIC_C_LIT(0x8A96B4), 255),
    AIC_GRAD(AIC_C_LIT(0x3A4256), AIC_GRAD_VER),
    AIC_RECT(AIC_CENTER, 0, -10, 12, 12, AIC_CIRCLE, AIC_C_LIT(0xFFD23C), 255),
    AIC_RECT(AIC_CENTER, -30, -30, 9, 9, AIC_CIRCLE, AIC_C_LIT(0xFF3BD4), 255),
    AIC_RECT(AIC_CENTER, 31, -26, 9, 9, AIC_CIRCLE, AIC_C_LIT(0x9BE830), 255),
    AIC_RECT(AIC_CENTER, 22, 34, 8, 8, AIC_CIRCLE, AIC_C_LIT(0xFF7A1A), 255),
    AIC_END
};

static bool bastion_init(aos_app_t *app)
{
    app->desc.id       = "demo.bastion";
    app->desc.name     = "Bastión";
    app->desc.icon     = LV_SYMBOL_PLAY;
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = 0x1B3A6E;
    app->desc.color_b  = 0x070A18;
    app->desc.order    = 159;
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN |
                         AOS_APP_FLAG_NO_SWIPE | AOS_APP_FLAG_LONG_DRAG;
    aos_icon_set_ops(app, BASTION_ICON, sizeof BASTION_ICON);
    app->create  = bastion_create;
    app->destroy = bastion_destroy;
    app->show    = bastion_show;
    app->hide    = bastion_hide;
    app->back    = bastion_back;
    app->button  = bastion_button;
    return true;
}

AOS_APP_ENTRY(bastion_init);
