/*
 * ASTEROIDES - rocks in space in neon: a ship that turns, pushes with
 * inertia and shoots, rocks of five kinds that split, enemies, bosses,
 * powers and crystals; a campaign of twelve sectors with a workshop
 * between them, and an endless arcade with its records. The rules and
 * the content are P4OS's Deriva (apps/asteroides there); the picture and
 * the hands are made again for 368 x 448 and one finger.
 *
 * Everything on the screen is a stroke of light drawn by code: the
 * compositor (ast_gfx.c) redraws only the 16 x 16 tiles whose content
 * changed into a frame buffer in PSRAM, and packs the tiles the panel does
 * not have yet into rectangles that LVGL's timer pushes straight to the
 * panel with aos_hal_display_blit(). LVGL only draws the menus and the
 * panels over a game, from a canvas that shows the same frame buffer.
 *
 * Threads: the app's worker (core 0, below LVGL) makes the menus' still
 * and the music, and runs the game: steps of 1/120 s (ast_game.c), the
 * frame's list (ast_scene.c), the tiles and the packet. LVGL's thread reads
 * the finger and the tilt (ast_input.c), pushes the packets, plays the
 * sounds the worker asks for, and owns the menus (ast_menu.c) and the
 * panels. While LVGL has something over the game the worker is parked.
 */
#include "ast_app.h"

#include "aos_gesture.h"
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

#define TICK_MS      8
#define FRAME_US     16667          /* 60 frames a second at most          */
#define PERF_MS      5000
#define WORKER_STACK (12 * 1024)
#define BRIDGE       1              /* clean tiles sent to join two runs   */
#define ACCENT       0x5CF2FF
#define APP_NAME     _("Asteroides")   /* the title drawn in the frame */

#if defined(AOS_SIM) || defined(AOS_SIM_BUILTIN)
#define SIM 1
#else
#define SIM 0
#endif

static void pause_show(ast_app_t *a);
static void panel_close(ast_app_t *a);

static lv_color_t C(uint32_t rgb)
{
    return lv_color_hex(rgb);
}

uint32_t ast_us(void)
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

/* ---- the settings ------------------------------------------------------------------------------- */

static bool s_no_save;      /* a development switch is on: nothing is written */

static void cfg_path(char *p, size_t n)
{
    const char *d = aos_hal_path_data();
    snprintf(p, n, "%.120s/asteroides.txt", d ? d : ".");
}

static void cfg_defaults(ast_cfg_t *c)
{
    memset(c, 0, sizeof *c);
    c->diff = AG_NORMAL;
    c->sfx = c->music = c->shake = 1;
    c->controls = CTL_FINGER;
}

static const struct {
    const char *k;
    size_t off;
} INTS[] = {
    { "dificultad", offsetof(ast_cfg_t, diff) },       { "sonido", offsetof(ast_cfg_t, sfx) },
    { "musica", offsetof(ast_cfg_t, music) },          { "sacudidas", offsetof(ast_cfg_t, shake) },
    { "controles", offsetof(ast_cfg_t, controls) },
    { "campana_sector", offsetof(ast_cfg_t, camp_sector) }, { "campana_vidas", offsetof(ast_cfg_t, camp_lives) },
    { "campana_puntos", offsetof(ast_cfg_t, camp_score) }, { "campana_cristales", offsetof(ast_cfg_t, camp_crystals) },
    { "campana_dificultad", offsetof(ast_cfg_t, camp_diff) }, { "campana_max", offsetof(ast_cfg_t, camp_max) },
    { "campana_ganada", offsetof(ast_cfg_t, camp_won) },
};

static void cfg_line(ast_cfg_t *c, char *line)
{
    char *eq = strchr(line, '=');
    if (!eq) return;
    *eq = 0;
    char *v = eq + 1;
    for (size_t i = 0; i < sizeof INTS / sizeof INTS[0]; i++) {
        if (!strcmp(line, INTS[i].k)) *(int *)((char *)c + INTS[i].off) = atoi(v);
    }
    if (!strcmp(line, "mejoras")) {
        for (int u = 0; u < UP_N && *v >= '0' && *v <= '9'; u++) {
            c->camp_upg[u] = *v - '0';
            v++;
        }
    } else if (!strncmp(line, "record", 6)) {
        int i = atoi(line + 6);
        if (i >= 0 && i < AST_RECORDS) {
            c->best[i] = atoi(v);
            char *s = strchr(v, ',');
            c->best_wave[i] = s ? atoi(s + 1) : 0;
        }
    }
}

void ast_cfg_load(ast_cfg_t *c)
{
    cfg_defaults(c);
    char p[160];
    cfg_path(p, sizeof p);
    FILE *f = fopen(p, "rb");
    if (!f) return;
    /* the whole file at once and cut in lines: fgets is not lent to apps */
    static char text[2048];
    size_t n = fread(text, 1, sizeof text - 1, f);
    fclose(f);
    text[n] = 0;
    char *s = text;
    while (*s) {
        char *e = s;
        while (*e && *e != '\n' && *e != '\r') e++;
        char keep = *e;
        *e = 0;
        if (*s && *s != '#') cfg_line(c, s);
        if (!keep) break;
        s = e + 1;
    }
    if (c->diff < 0 || c->diff >= AG_DIFF_N) c->diff = AG_NORMAL;
    if (c->controls != CTL_TILT) c->controls = CTL_FINGER;
    if (c->camp_sector < 0 || c->camp_sector > AG_SECTORS) c->camp_sector = 0;
    for (int u = 0; u < UP_N; u++) {
        if (c->camp_upg[u] < 0 || c->camp_upg[u] > ag_upg_max(u)) c->camp_upg[u] = 0;
    }
}

void ast_cfg_save(const ast_cfg_t *c)
{
    if (s_no_save) return;
    char p[160];
    cfg_path(p, sizeof p);
    FILE *f = fopen(p, "wb");
    if (!f) return;
    char line[96];
    fputs("# Asteroides: los ajustes, los records y la campaña (la app lo reescribe)\n", f);
    for (size_t i = 0; i < sizeof INTS / sizeof INTS[0]; i++) {
        snprintf(line, sizeof line, "%s=%d\n", INTS[i].k, *(const int *)((const char *)c + INTS[i].off));
        fputs(line, f);
    }
    char up[UP_N + 1];
    for (int u = 0; u < UP_N; u++) up[u] = (char)('0' + c->camp_upg[u]);
    up[UP_N] = 0;
    snprintf(line, sizeof line, "mejoras=%s\n", up);
    fputs(line, f);
    for (int i = 0; i < AST_RECORDS; i++) {
        if (!c->best[i]) continue;
        snprintf(line, sizeof line, "record%d=%d,%d\n", i, c->best[i], c->best_wave[i]);
        fputs(line, f);
    }
    fclose(f);
}

/* ---- the worker ------------------------------------------------------------------------------------- */

static void sounds_push(ast_app_t *a, ag_game_t *g)
{
    for (int i = 0; i < g->nsnd; i++) {
        uint32_t w = a->snd_w;
        if (w - a->snd_r >= 64) break;
        a->snd[w & 63] = g->snd[i];
        a->snd_vol[w & 63] = g->snd_vol[i];
        a->snd_w = w + 1;
    }
    g->nsnd = 0;
}

static void perf(ast_app_t *a)
{
    uint32_t now = now_ms();
    if (!a->perf_t0) a->perf_t0 = now;
    if (now - a->perf_t0 < PERF_MS || !a->perf_frames) return;
    uint32_t ms = now - a->perf_t0, n = a->perf_frames;
    const ag_game_t *g = a->game;
    uint32_t heap_int = 0, heap_ps = 0;
    aos_hal_heap_info(&heap_int, &heap_ps);
    /* tenths and hundredths by hand: a double in a log line is a call the firmware does not lend */
    uint32_t fps10 = n * 10000u / (ms ? ms : 1);
    uint32_t pushes = a->perf_pushes ? a->perf_pushes : 1;
    aos_hal_log("asteroides",
                "%u.%u fps, a frame %u us (sim %u, list %u, draw %u, pack %u), %u tiles, %u things, %u rects %u KB a frame, "
                "push %u us; heap %u KB internal, %u KB PSRAM free, %u KB held; %s sector %d wave %d, %d rocks",
                (unsigned)(fps10 / 10), (unsigned)(fps10 % 10),
                (unsigned)((a->perf_sim + a->perf_list + a->perf_draw + a->perf_pack) / n), (unsigned)(a->perf_sim / n),
                (unsigned)(a->perf_list / n), (unsigned)(a->perf_draw / n), (unsigned)(a->perf_pack / n),
                (unsigned)(a->perf_tiles / n), (unsigned)(a->perf_items / n), (unsigned)(a->perf_blits / n),
                (unsigned)(a->perf_px * 2u / n / 1024u), (unsigned)(a->perf_push_us / pushes), (unsigned)(heap_int / 1024),
                (unsigned)(heap_ps / 1024), (unsigned)(ast_mem_used() / 1024), g->mode == AG_ARCADE ? "arcade" : "campaign",
                g->sector, g->wave, ag_rocks_on(g));
#if SIM
    extern uint32_t ast_px_count;
    aos_hal_log("asteroides", "%u stroke pixels a frame", (unsigned)(ast_px_count / n));
    ast_px_count = 0;
#endif
    a->perf_frames = a->perf_tiles = a->perf_items = a->perf_blits = a->perf_px = 0;
    a->perf_sim = a->perf_list = a->perf_draw = a->perf_pack = 0;
    a->perf_push_us = a->perf_pushes = 0;
    a->perf_t0 = now;
}

/* a new sky when the sector's colours change; the frame is drawn whole */
static void sky(ast_app_t *a)
{
    int pal = ast_palette(a->game);
    if (pal == a->bg_sector) return;
    ast_bg_make(a, pal);
    a->gfx.salt = (a->gfx.salt + 0x9E3779B9u) | 1u;
    a->fb_full = true;
}

static ast_slot_t *free_slot(ast_app_t *a)
{
    for (int i = 0; i < AST_SLOTS; i++) {
        if (a->slot[i].state == SL_FREE) return &a->slot[i];
    }
    return NULL;
}

/* what changed into a packet; the panel is forgotten if a push failed, and
 * one row of tiles is sent again every frame whatever happened, so anything
 * LVGL or the system painted over the game heals in half a second */
static void pack(ast_app_t *a, ast_slot_t *sl)
{
    if (a->panel_lost != a->lost_seen) {
        a->lost_seen = a->panel_lost;
        memset(a->panel_hash, 0, sizeof(uint32_t) * AST_NT);
    }
    memset(a->panel_hash + a->sweep * AST_TW, 0, sizeof(uint32_t) * AST_TW);
    a->sweep = (a->sweep + 1) % AST_THN;
    sl->nb = ast_gfx_pack(a->fb, a->fb_hash, a->panel_hash, sl->px, AST_SLOT_PX, sl->px != NULL, BRIDGE, sl->b,
                          AST_SLOT_BLITS, &sl->npx);
    sl->seq = ++a->seq;
    sl->state = SL_READY;
}

#if SIM
/* AST_PANEL_CHECK=1: the board's way in the simulator. The packets are
 * made as for the panel (copied, swapped) and laid at once on a panel of
 * pretend; every tile the hashes say the panel has must then be the frame
 * buffer's to the pixel. What the panel lacks (a packet that was full)
 * may differ, and must be sent later. */
static uint16_t *s_vpanel;
static uint32_t s_vbad, s_vframes, s_vbehind;

static void panel_check(ast_app_t *a, const ast_slot_t *sl)
{
    if (!s_vpanel) s_vpanel = (uint16_t *)calloc((size_t)AST_SW * AST_SH, 2);
    if (!s_vpanel || !sl->px) return;
    for (int i = 0; i < sl->nb; i++) {
        const ast_blit_t *b = &sl->b[i];
        const uint16_t *src = sl->px + b->off;
        for (int y = 0; y < b->h; y++) {
            uint16_t *d = s_vpanel + (size_t)(b->y + y) * AST_SW + b->x;
            for (int x = 0; x < b->w; x++, src++) d[x] = (uint16_t)((*src << 8) | (*src >> 8));
        }
    }
    s_vframes++;
    for (int t = 0; t < AST_NT; t++) {
        if (a->panel_hash[t] != a->fb_hash[t]) {
            s_vbehind++;
            continue;
        }
        int x0 = (t % AST_TW) * AST_TILE, y0 = (t / AST_TW) * AST_TILE;
        for (int y = y0; y < y0 + AST_TILE; y++) {
            if (memcmp(s_vpanel + (size_t)y * AST_SW + x0, a->fb + (size_t)y * AST_SW + x0, AST_TILE * 2)) {
                if (s_vbad < 5) aos_hal_log("asteroides", "panel check: tile %d,%d differs (frame %u)", x0, y0, (unsigned)a->seq);
                s_vbad++;
                break;
            }
        }
    }
    if (s_vframes % 300 == 0)
        aos_hal_log("asteroides", "panel check: %u frames, %u tiles wrong, %u tiles behind", (unsigned)s_vframes,
                    (unsigned)s_vbad, (unsigned)s_vbehind);
}
#endif

static void game_frame(ast_app_t *a, ast_slot_t *sl)
{
    ag_game_t *g = a->game;
    uint32_t t0 = ast_us();
    uint32_t now = now_ms();
    float dt = a->clock_reset ? 1.0f / 60.0f : (float)(now - a->last_ms) / 1000.0f;
    a->clock_reset = false;
    a->last_ms = now;
    if (dt > 0.05f) dt = 0.05f;
    a->acc += dt;
    int steps = 0;
    while (a->acc >= AG_DT && steps < 8) {
        ag_hand_t h;
        if (a->demo) ast_bot_hand(&a->bot, g, 0, &h);
        else ast_input_hand(a, &h);
        ag_step(g, &h, NULL);
        sounds_push(a, g);
        a->acc -= AG_DT;
        steps++;
    }
    if (a->acc > AG_DT * 4) a->acc = 0;
    ast_scene_events(a);
    sky(a);
    uint32_t t1 = ast_us();
    ast_scene_draw(a, dt);
    uint32_t t2 = ast_us();
    int tiles = ast_gfx_end(&a->gfx, a->fb, a->fb_hash, a->fb_full);
    a->fb_full = false;
    uint32_t t3 = ast_us();
    pack(a, sl);
#if SIM
    if (sl->px) panel_check(a, sl);
#endif
    uint32_t t4 = ast_us();
    a->thrust_level = g->ship[0].alive ? g->ship[0].thrust : 0;
    a->perf_frames++;
    a->perf_tiles += (uint32_t)tiles;
    a->perf_items += (uint32_t)a->gfx.nitem;
    a->perf_blits += (uint32_t)sl->nb;
    a->perf_px += sl->npx;
    a->perf_sim += t1 - t0;
    a->perf_list += t2 - t1;
    a->perf_draw += t3 - t2;
    a->perf_pack += t4 - t3;
    perf(a);
}

static ast_app_t *s_app;

/* the sounds' and the music's pauses: the worker stays parked for LVGL,
 * and gives the music up when a game wants it */
static bool make_yield(void)
{
    ast_app_t *a = s_app;
    if (!a) return false;
    if (!a->run) a->parked = true;
    aos_hal_worker_sleep(1);
    return !a->run && !a->job && !aos_hal_worker_should_stop();
}

/* the menus' still: a sector's sky, rocks of every kind, the ship, the name */
static void job_still(ast_app_t *a)
{
    int sector = a->cfg.camp_sector > 0 ? a->cfg.camp_sector : 1;
    ag_game_t *g = a->game;
    ag_new(g, AG_CAMPAIGN, 1, AG_NORMAL, AST_FW, AST_FH, 7u);
    ag_title_scene(g, sector);
    ast_bg_make(a, sector);
    a->bg_sector = -1;
    ast_scene_reset(a);
    a->ui->title = true;
    a->gfx.salt = (a->gfx.salt + 0x9E3779B9u) | 1u;
    ast_scene_draw(a, 1.0f / 60.0f);
    ast_gfx_end(&a->gfx, a->fb, a->fb_hash, true);
    a->ui->title = false;
}

static void worker_fn(void *arg)
{
    ast_app_t *a = (ast_app_t *)arg;
    bool made = false;
    uint32_t due = ast_us();
    while (!aos_hal_worker_should_stop()) {
        if (a->job) {
            job_still(a);
            a->job = 0;
            a->job_done = 1;
            continue;
        }
        if (!a->run) {
            a->parked = true;
            if (!made) {
                /* the sounds and the music, after the still, while nobody plays */
                uint32_t t0 = now_ms();
                made = ast_audio_make(make_yield);
                aos_hal_log("asteroides", "sound %s in %u ms", made ? "made" : "put off", (unsigned)(now_ms() - t0));
                continue;
            }
            aos_hal_worker_sleep(4);
            due = ast_us();
            continue;
        }
        a->parked = false;
        if (!a->run) continue;
        ast_slot_t *sl = free_slot(a);
        if (!sl) {
            aos_hal_worker_sleep(1);
            continue;
        }
        game_frame(a, sl);
        /* the next frame is due 1/60 s after this one was; never without a
         * rest (core 0's idle task and the watchdog), and a frame that came
         * late does not make the next ones hurry */
        due += FRAME_US;
        uint32_t now = ast_us();
        int32_t ahead = (int32_t)(due - now);
        if (ahead < -FRAME_US * 3 || ahead > FRAME_US * 2) {
            due = now;
            ahead = 0;
        }
        aos_hal_worker_sleep(ahead > 1500 ? (uint32_t)ahead / 1000u : 1);
    }
    a->parked = true;
}

/* LVGL's side: the worker stops between two frames, and the game is ours */
static void park(ast_app_t *a)
{
    a->run = false;
    if (!a->worker_on) return;
    /* parked may still say true from before it woke: wait for a frame's
     * worth of quiet (the flag is written at the top of every turn) */
    a->parked = false;
    uint32_t t0 = now_ms();
    while (!a->parked && now_ms() - t0 < 400) {
    }
}

/* ---- frames to the panel (LVGL's timer) ------------------------------------------------------------ */

static void push_frames(ast_app_t *a)
{
    for (int k = 0; k < AST_SLOTS; k++) {
        int best = -1;
        for (int i = 0; i < AST_SLOTS; i++) {
            if (a->slot[i].state == SL_READY && (best < 0 || (int32_t)(a->slot[i].seq - a->slot[best].seq) < 0)) best = i;
        }
        if (best < 0) return;
        ast_slot_t *sl = &a->slot[best];
        uint32_t t0 = ast_us();
        if (a->direct && sl->px) {
            bool ok = true;
            for (int i = 0; i < sl->nb && ok; i++) {
                const ast_blit_t *b = &sl->b[i];
                ok = aos_hal_display_blit(b->x, b->y, b->w, b->h, sl->px + b->off);
            }
            if (!ok) a->panel_lost++;
        } else if (a->canvas) {
            lv_area_t c;
            lv_obj_get_coords(a->canvas, &c);
            for (int i = 0; i < sl->nb; i++) {
                const ast_blit_t *b = &sl->b[i];
                lv_area_t ar = { c.x1 + b->x, c.y1 + b->y, c.x1 + b->x + b->w - 1, c.y1 + b->y + b->h - 1 };
                lv_obj_invalidate_area(a->canvas, &ar);
            }
        }
        a->perf_push_us += ast_us() - t0;
        a->perf_pushes++;
        a->pushed = sl->seq;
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

static void slots_reset(ast_app_t *a)
{
    for (int i = 0; i < AST_SLOTS; i++) a->slot[i].state = SL_FREE;
    a->sent = -1;
}

/* the worker stops drawing; LVGL shows the frame from the canvas */
static void game_hold(ast_app_t *a)
{
    if (!a->run) return;
    park(a);
    ast_audio_thrust(0);
}

static void game_resume(ast_app_t *a)
{
    if (a->run || !a->loaded) return;
    a->clock_reset = true;
    a->run = true;
}

/* ---- panels over the game ---------------------------------------------------------------------- */

static lv_obj_t *panel_make(ast_app_t *a, int w)
{
    lv_obj_t *dim = lv_obj_create(a->root);
    lv_obj_remove_style_all(dim);
    lv_obj_set_size(dim, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_color(dim, C(0x000000), 0);
    lv_obj_set_style_bg_opa(dim, LV_OPA_50, 0);
    lv_obj_add_flag(dim, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(dim, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *p = lv_obj_create(dim);
    lv_obj_set_size(p, w, LV_SIZE_CONTENT);
    lv_obj_center(p);
    lv_obj_set_style_radius(p, 24, 0);
    lv_obj_set_style_bg_color(p, C(0x0C1620), 0);
    lv_obj_set_style_bg_grad_color(p, C(0x04070C), 0);
    lv_obj_set_style_bg_grad_dir(p, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(p, 2, 0);
    lv_obj_set_style_border_color(p, C(ACCENT), 0);
    lv_obj_set_style_pad_all(p, 12, 0);
    lv_obj_set_style_pad_row(p, 6, 0);
    lv_obj_set_flex_flow(p, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(p, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE);
    return p;
}

static lv_obj_t *panel_open(ast_app_t *a, int kind, int w)
{
    panel_close(a);
    game_hold(a);
    lv_obj_t *p = panel_make(a, w);
    a->panel = lv_obj_get_parent(p);
    a->panel_kind = kind;
    ast_audio_pause(kind == PN_PAUSE);
    return p;
}

static void panel_close(ast_app_t *a)
{
    if (!a->panel) return;
    lv_obj_delete(a->panel);
    a->panel = NULL;
    a->panel_kind = PN_NONE;
    ast_audio_pause(false);
    /* the timer paints the frame back where the panel was before the
     * worker writes into it again (game_tick) */
    a->repaint = true;
}

static void ev_resume(lv_event_t *e)
{
    ast_app_t *a = (ast_app_t *)lv_event_get_user_data(e);
    panel_close(a);
    ast_input_reset(a);
}

static void ev_menu(lv_event_t *e)
{
    ast_app_t *a = (ast_app_t *)lv_event_get_user_data(e);
    panel_close(a);
    ast_game_quit(a);
    ast_menu_show(a, SC_TITLE);
}

static void ev_toggle(lv_event_t *e)
{
    ast_app_t *a = (ast_app_t *)lv_event_get_user_data(e);
    lv_obj_t *b = lv_event_get_target(e);
    int which = (int)(intptr_t)lv_obj_get_user_data(b);
    ast_cfg_t *c = &a->cfg;
    const char *s = "";
    if (which == 0) {
        c->sfx = !c->sfx;
        s = c->sfx ? _("Sonido: sí") : _("Sonido: no");
    } else if (which == 1) {
        c->music = !c->music;
        s = c->music ? _("Música: sí") : _("Música: no");
    } else {
        c->controls = c->controls == CTL_FINGER ? CTL_TILT : CTL_FINGER;
        s = c->controls == CTL_FINGER ? _("Controles: dedo") : _("Controles: inclinación");
    }
    ast_audio_set(c->sfx, c->music);
    ast_cfg_save(c);
    lv_label_set_text(lv_obj_get_child(b, 0), s);
}

static void ev_retry(lv_event_t *e);

static void pause_show(ast_app_t *a)
{
    if (!a->loaded || a->panel) return;
    const ag_game_t *g = a->game;
    lv_obj_t *p = panel_open(a, PN_PAUSE, 320);
    ast_label(p, _("Pausa"), aos_font_title, ACCENT);
    char line[96];
    if (g->mode == AG_CAMPAIGN) snprintf(line, sizeof line, _("Sector %d, oleada %d de %d  ·  %d puntos"), g->sector, g->wave, g->waves, g->score);
    else snprintf(line, sizeof line, _("Oleada %d  ·  %d puntos"), g->sector, g->score);
    lv_obj_t *l = ast_label(p, line, aos_font_small, 0xC8D0DC);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(l, 290);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    int bw = 290, bh = 40;
    ast_button(p, _("Seguir"), true, bw, bh, ev_resume, a);
    ast_button(p, g->mode == AG_CAMPAIGN ? _("Repetir el sector") : _("Empezar de nuevo"), false, bw, bh, ev_retry, a);
    lv_obj_t *b = ast_button(p, a->cfg.controls == CTL_FINGER ? _("Controles: dedo") : _("Controles: inclinación"), false,
                             bw, bh, ev_toggle, a);
    lv_obj_set_user_data(b, (void *)(intptr_t)2);
    b = ast_button(p, a->cfg.sfx ? _("Sonido: sí") : _("Sonido: no"), false, bw, bh, ev_toggle, a);
    lv_obj_set_user_data(b, (void *)(intptr_t)0);
    b = ast_button(p, a->cfg.music ? _("Música: sí") : _("Música: no"), false, bw, bh, ev_toggle, a);
    lv_obj_set_user_data(b, (void *)(intptr_t)1);
    ast_button(p, _("Salir al menú"), false, bw, bh, ev_menu, a);
}

/* ---- a game comes and goes ----------------------------------------------------------------------- */

static void save_campaign(ast_app_t *a)
{
    ag_game_t *g = a->game;
    ast_cfg_t *c = &a->cfg;
    c->camp_sector = g->sector;
    c->camp_lives = g->ship[0].lives;
    c->camp_score = g->score;
    c->camp_crystals = g->crystals;
    c->camp_diff = g->diff;
    for (int u = 0; u < UP_N; u++) c->camp_upg[u] = g->upg[u];
    if (g->sector > c->camp_max) c->camp_max = g->sector;
    ast_cfg_save(c);
}

/* with the worker parked */
static void sector_go(ast_app_t *a, int sector)
{
    ag_game_t *g = a->game;
    ag_sector_start(g, sector);
    ast_scene_reset(a);
    if (g->mode == AG_CAMPAIGN) save_campaign(a);
    a->over_done = false;
}

static void ev_retry(lv_event_t *e)
{
    ast_app_t *a = (ast_app_t *)lv_event_get_user_data(e);
    ag_game_t *g = a->game;
    panel_close(a);
    park(a);
    if (g->mode == AG_CAMPAIGN) {
        /* the sector again, from how it started */
        int lives = a->cfg.camp_lives > 0 ? a->cfg.camp_lives : (g->diff == AG_EASY ? 4 : 3);
        g->score = a->cfg.camp_score;
        g->ship[0].in_play = true;
        g->ship[0].lives = lives < 3 ? 3 : lives;
        sector_go(a, g->sector);
    } else {
        ast_game_start(a, AG_ARCADE, false);
        return;
    }
    ast_input_reset(a);
}

static void ev_next(lv_event_t *e)
{
    ast_app_t *a = (ast_app_t *)lv_event_get_user_data(e);
    panel_close(a);
    park(a);
    sector_go(a, a->game->sector + 1);
    ast_input_reset(a);
}

static void shop_show(ast_app_t *a)
{
    panel_close(a);
    game_hold(a);
    /* the workshop takes the whole screen: six upgrades and their lines */
    lv_obj_t *dim = lv_obj_create(a->root);
    lv_obj_remove_style_all(dim);
    lv_obj_set_size(dim, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_color(dim, C(0x02040A), 0);
    lv_obj_set_style_bg_opa(dim, LV_OPA_80, 0);
    lv_obj_add_flag(dim, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(dim, LV_OBJ_FLAG_SCROLLABLE);
    a->panel = dim;
    a->panel_kind = PN_SHOP;
    aos_hal_log("asteroides", "the workshop after sector %d: %d crystals", a->game->sector, a->game->crystals);
    ast_shop_fill(a, dim);
    char line[64];
    snprintf(line, sizeof line, _("Al sector %d"), a->game->sector + 1);
    lv_obj_t *b = ast_button(dim, line, true, 260, 46, ev_next, a);
    lv_obj_align(b, LV_ALIGN_BOTTOM_MID, 0, -50);
}

static int record_insert(ast_app_t *a, int score, int wave)
{
    ast_cfg_t *c = &a->cfg;
    for (int i = 0; i < AST_RECORDS; i++) {
        if (score > c->best[i]) {
            for (int j = AST_RECORDS - 1; j > i; j--) {
                c->best[j] = c->best[j - 1];
                c->best_wave[j] = c->best_wave[j - 1];
            }
            c->best[i] = score;
            c->best_wave[i] = wave;
            ast_cfg_save(c);
            return i;
        }
    }
    return -1;
}

static lv_obj_t *wrap_label(lv_obj_t *p, const char *s, const lv_font_t *f, uint32_t col)
{
    lv_obj_t *l = ast_label(p, s, f, col);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(l, 290);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    return l;
}

static void over_show(ast_app_t *a)
{
    ag_game_t *g = a->game;
    lv_obj_t *p = panel_open(a, PN_OVER, 320);
    wrap_label(p, _("Sin naves"), aos_font_title, 0xFF6A6A);
    char line[96];
    int bw = 290, bh = 46;
    if (g->mode == AG_CAMPAIGN) {
        snprintf(line, sizeof line, _("Sector %d  ·  %d puntos"), g->sector, g->score);
        wrap_label(p, line, aos_font_body, 0xFFFFFF);
        wrap_label(p, _("Los cristales y las mejoras quedan"), aos_font_small, 0x9AB0C4);
        ast_button(p, _("Probar el sector otra vez"), true, bw, bh, ev_retry, a);
    } else {
        snprintf(line, sizeof line, _("Oleada %d  ·  %d puntos"), g->sector, g->score);
        wrap_label(p, line, aos_font_body, 0xFFFFFF);
        int r = record_insert(a, g->score, g->sector);
        if (r == 0) {
            wrap_label(p, _("¡Récord nuevo!"), aos_font_body, 0xFFE45C);
        } else if (r > 0) {
            snprintf(line, sizeof line, _("El %d.º mejor"), r + 1);
            wrap_label(p, line, aos_font_small, 0xFFE45C);
        }
        ast_button(p, _("Otra vez"), true, bw, bh, ev_retry, a);
    }
    ast_button(p, _("Menú"), false, bw, bh, ev_menu, a);
    aos_hal_log("asteroides", "game over: %s, sector/wave %d, %d points, %d crystals, %d kills, %d bosses",
                g->mode == AG_CAMPAIGN ? "campaign" : "arcade", g->sector, g->score, g->crystals, g->kills, g->bosses);
}

static void won_show(ast_app_t *a)
{
    ag_game_t *g = a->game;
    a->cfg.camp_won = 1;
    a->cfg.camp_sector = 0;
    a->cfg.camp_max = AG_SECTORS;
    ast_cfg_save(&a->cfg);
    lv_obj_t *p = panel_open(a, PN_WON, 320);
    wrap_label(p, _("¡Campaña completa!"), aos_font_title, 0xFFE45C);
    char line[96];
    snprintf(line, sizeof line, _("%d puntos y %d cristales"), g->score, g->crystals);
    wrap_label(p, line, aos_font_body, 0xFFFFFF);
    wrap_label(p, _("Los doce sectores, limpios. Ahora, el arcade."), aos_font_small, 0x9AB0C4);
    ast_button(p, _("Menú"), true, 290, 46, ev_menu, a);
}

void ast_game_quit(ast_app_t *a)
{
    park(a);
    panel_close(a);
    a->loaded = false;
    a->state = ST_MENU;
    a->snd_r = a->snd_w;
    ast_audio_thrust(0);
    ast_audio_music(1);
    slots_reset(a);
    a->fb_full = true;
    a->job_done = 0;
    a->job = 1;
    if (!a->worker_on) {
        job_still(a);
        a->job = 0;
        a->job_done = 1;
    }
}

void ast_game_start(ast_app_t *a, int mode, bool resume)
{
    park(a);
    uint32_t t0 = now_ms();
    while (a->job && now_ms() - t0 < 3000) {
    }
    ast_menu_free(a);
    ag_game_t *g = a->game;
    a->mode = mode;
    ast_cfg_t *c = &a->cfg;
    int diff = c->diff;
    if (mode == AG_CAMPAIGN && resume && c->camp_sector > 0) diff = c->camp_diff;
    ag_new(g, mode, 1, diff, AST_FW, AST_FH, (uint32_t)ast_us() | 1u);
    int sector = 1;
    if (mode == AG_CAMPAIGN && resume && c->camp_sector > 0) {
        sector = c->camp_sector;
        g->ship[0].lives = c->camp_lives > 0 ? c->camp_lives : 3;
        g->score = c->camp_score;
        g->crystals = c->camp_crystals;
        for (int u = 0; u < UP_N; u++) g->upg[u] = c->camp_upg[u];
    }
#if SIM
    /* AST_SECTOR=<n>: start there, with what the sectors before would have bought */
    if (getenv("AST_SECTOR")) {
        sector = atoi(getenv("AST_SECTOR"));
        if (mode == AG_CAMPAIGN) {
            for (int u = 0; u < UP_N; u++) g->upg[u] = sector > 4 ? ag_upg_max(u) / 2 + (sector > 8) : 0;
            g->crystals = 30 * sector;
        }
    }
#endif
    a->demo = false;
#if SIM
    if (getenv("AST_DEMO")) a->demo = true;
#endif
    ast_bot_init(&a->bot, BOT_GOOD, 17u);
    ag_sector_start(g, sector);
#if SIM
    /* AST_WAVE=<n>: that wave of the sector (the last brings the boss) */
    if (getenv("AST_WAVE")) ag_wave_jump(g, atoi(getenv("AST_WAVE")));
#endif
    ast_input_reset(a);
    memset(a->ui, 0, sizeof *a->ui);
    snprintf(a->ui->s_title, sizeof a->ui->s_title, "%s", APP_NAME);
    ast_scene_strings(a);
    ast_scene_reset(a);
    a->bg_sector = -1;          /* the worker's first frame paints the sky */
    if (mode == AG_CAMPAIGN) save_campaign(a);
    slots_reset(a);
    memset(a->panel_hash, 0, sizeof(uint32_t) * AST_NT);
    a->loaded = true;
    a->over_done = false;
    a->acc = 0;
    a->snd_r = a->snd_w;
    a->perf_t0 = 0;
    a->perf_frames = 0;
    a->fb_full = true;
    ast_audio_music(2);
    a->state = ST_PLAY;
    a->clock_reset = true;
    /* the menu's buttons go; the timer lets LVGL paint the still back
     * under them, and only then the worker writes the frame */
    a->repaint = true;
    aos_hal_log("asteroides", "%s, sector %d, difficulty %d, controls %s, %u KB held", mode == AG_CAMPAIGN ? "campaign" : "arcade",
                sector, diff, c->controls == CTL_TILT ? "tilt" : "finger", (unsigned)(ast_mem_used() / 1024));
}

/* ---- LVGL's side ------------------------------------------------------------------------------------ */

static void sounds_play(ast_app_t *a)
{
    while (a->snd_r != a->snd_w) {
        ast_audio_play(a->snd[a->snd_r & 63], a->snd_vol[a->snd_r & 63]);
        a->snd_r++;
    }
}

static void game_tick(ast_app_t *a)
{
    ag_game_t *g = a->game;
    if (a->panel) return;
    if (!a->run) {
        /* coming back from a panel or the menu: LVGL paints the frame over
         * whatever was there before the worker writes into it again */
        if (a->repaint && a->direct) lv_refr_now(NULL);
        a->repaint = false;
        game_resume(a);
    }
    ast_input_poll(a);
    if (a->button_pause) {
        a->button_pause = false;
        if (g->state != AG_ST_OVER) {
            pause_show(a);
            return;
        }
    }
    push_frames(a);
    sounds_play(a);
    ast_audio_thrust(a->thrust_level);
    ast_audio_music(g->boss.on || g->state == AG_ST_BOSS_IN ? 3 : 2);
    if (!a->worker_on) {
        ast_slot_t *sl = free_slot(a);
        if (sl) game_frame(a, sl);
        push_frames(a);
    }
    if (g->state == AG_ST_DONE && g->state_t > 1.6f && !a->over_done) {
        a->over_done = true;
        bool shop_anyway = false;
#if SIM
        shop_anyway = getenv("AST_SHOP") != NULL;   /* the workshop's screenshot */
#endif
        if (a->demo && !shop_anyway) {
            park(a);
            sector_go(a, g->sector + 1);
            game_resume(a);
        } else {
            shop_show(a);
        }
    } else if (g->state == AG_ST_OVER && g->state_t > 2.2f && !a->over_done) {
        a->over_done = true;
        over_show(a);
    } else if (g->state == AG_ST_WON && g->state_t > 3.0f && !a->over_done) {
        a->over_done = true;
        won_show(a);
    }
}

static bool s_want_exit;

static void timer_cb(lv_timer_t *tm)
{
    ast_app_t *a = (ast_app_t *)lv_timer_get_user_data(tm);
    if (s_want_exit) {
        s_want_exit = false;
        aos_ui_back();
        return;
    }
    int gst = aos_ui_take_gesture();
    if (a->state == ST_PLAY && a->loaded) {
        game_tick(a);
    } else {
        if (a->job_done == 1) {
            a->job_done = 0;
            if (a->canvas) lv_obj_invalidate(a->canvas);
        }
        /* the chip's own swipe (the board's v2 never lets LVGL see a fast one) */
        if (gst == AOS_TOUCH_GESTURE_RIGHT && !ast_menu_back(a)) s_want_exit = true;
    }
    ast_audio_pump();
}

/* a swipe to the right in the menus: back, and from the title, out */
static void gesture_cb(lv_event_t *e)
{
    ast_app_t *a = (ast_app_t *)lv_event_get_user_data(e);
    if (a->state != ST_MENU) return;
    lv_indev_t *in = lv_indev_active();
    if (!in || lv_indev_get_gesture_dir(in) != LV_DIR_RIGHT) return;
    if (!ast_menu_back(a)) s_want_exit = true;
}

static void on_gesture(const aos_gesture_event_t *ev, void *user)
{
    ast_input_gesture((ast_app_t *)user, (int)ev->type, ev->x, ev->y);
}

/* ---- life cycle --------------------------------------------------------------------------------------- */

static void *ast_create(aos_app_t *self, lv_obj_t *root)
{
    ast_app_t *a = (ast_app_t *)ast_calloc(sizeof(ast_app_t));
    if (!a) return NULL;
    a->self = self;
    a->root = root;
    s_app = a;
    a->bg_sector = -1;
    a->sent = -1;
    s_want_exit = false;
    a->game = (ag_game_t *)ast_calloc(sizeof(ag_game_t));
    a->ui = (ast_ui_t *)ast_calloc(sizeof(ast_ui_t));
    size_t px = (size_t)AST_SW * AST_SH;
    a->fb = (uint16_t *)ast_calloc(px * 2);
    a->bg = (uint16_t *)ast_calloc(px * 2);
    a->fb_hash = (uint32_t *)ast_calloc(sizeof(uint32_t) * AST_NT);
    a->panel_hash = (uint32_t *)ast_calloc(sizeof(uint32_t) * AST_NT);
    a->direct = !SIM;
    bool packets = a->direct;
#if SIM
    packets = getenv("AST_PANEL_CHECK") != NULL;
#endif
    bool ok = a->game && a->ui && a->fb && a->bg && a->fb_hash && a->panel_hash && ast_gfx_init(&a->gfx);
    for (int i = 0; i < AST_SLOTS && ok && packets; i++) {
        a->slot[i].px = (uint16_t *)ast_malloc(sizeof(uint16_t) * AST_SLOT_PX);
        ok = a->slot[i].px != NULL;
    }
    lv_obj_set_style_bg_color(root, C(0x000000), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(root, gesture_cb, LV_EVENT_GESTURE, a);
    ast_cfg_load(&a->cfg);
#if SIM
    if (getenv("AST_DIFF")) a->cfg.diff = atoi(getenv("AST_DIFF")) % AG_DIFF_N;
    if (getenv("AST_CONTROLS")) a->cfg.controls = atoi(getenv("AST_CONTROLS")) ? CTL_TILT : CTL_FINGER;
    s_no_save = getenv("AST_PLAY") || getenv("AST_DEMO") || getenv("AST_SECTOR") || getenv("AST_DIFF") ||
                getenv("AST_SHOP") || getenv("AST_WAVE");
#endif
    if (!ok) {
        lv_obj_t *l = ast_label(root, _("No hay memoria para el juego"), aos_font_body, 0xFF6A6A);
        lv_obj_center(l);
        aos_hal_log("asteroides", "no memory");
        return a;
    }
    a->gfx.wk = 0.8f;
    ast_gfx_world(&a->gfx, a->bg);
    snprintf(a->ui->s_title, sizeof a->ui->s_title, "%s", APP_NAME);
    a->canvas = lv_canvas_create(root);
    lv_canvas_set_buffer(a->canvas, a->fb, AST_SW, AST_SH, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_size(a->canvas, AST_SW, AST_SH);
    lv_obj_set_pos(a->canvas, 0, 0);
    lv_image_set_antialias(a->canvas, false);
    lv_obj_remove_flag(a->canvas, LV_OBJ_FLAG_CLICKABLE);
    /* a bare layer over the frame, for the taps: no style, so pressing it
     * never makes LVGL paint anything over the game */
    a->touch = lv_obj_create(root);
    lv_obj_remove_style_all(a->touch);
    lv_obj_set_size(a->touch, AST_SW, AST_SH);
    lv_obj_set_pos(a->touch, 0, 0);
    lv_obj_remove_flag(a->touch, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(a->touch, LV_OBJ_FLAG_GESTURE_BUBBLE);
    aos_gesture_attach(a->touch, AOS_GESTURE_FLAG_FAST_TAP, on_gesture, a);
    ast_audio_set(a->cfg.sfx, a->cfg.music);
    ast_audio_open();
    ast_audio_music(1);
    /* on core 0, below LVGL: it is busy most of the time (aos_hal.h) */
    a->worker_on = aos_hal_worker_start_on("asteroides", worker_fn, a, WORKER_STACK, 0, 3);
    if (!a->worker_on) aos_hal_log("asteroides", "no worker: everything on LVGL's thread");
    a->state = ST_MENU;
    a->job = 1;
    if (!a->worker_on) {
        ast_audio_make(NULL);
        job_still(a);
        a->job = 0;
        a->job_done = 1;
    }
    ast_menu_show(a, SC_TITLE);
    a->timer = lv_timer_create(timer_cb, TICK_MS, a);
#if SIM
    /* AST_PLAY=campaign|arcade starts a game straight away (scripts) */
    const char *play = getenv("AST_PLAY");
    if (play) ast_game_start(a, !strcmp(play, "arcade") ? AG_ARCADE : AG_CAMPAIGN, false);
#endif
    aos_hal_log("asteroides", "open, %s, %u KB held", a->direct ? "frames straight to the panel" : "frames through LVGL",
                (unsigned)(ast_mem_used() / 1024));
    return a;
}

static void ast_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    ast_app_t *a = (ast_app_t *)inst;
    if (!a) return;
    if (a->timer) lv_timer_delete(a->timer);
    a->timer = NULL;
    a->run = false;
    if (a->worker_on) aos_hal_worker_stop();
    a->worker_on = false;
    if (a->state == ST_PLAY && a->loaded && a->game->mode == AG_ARCADE && a->game->state == AG_ST_OVER && !a->over_done)
        record_insert(a, a->game->score, a->game->sector);
    if (a->panel) {
        lv_obj_delete(a->panel);
        a->panel = NULL;
    }
    a->loaded = false;
    ast_menu_free(a);
    if (a->touch) lv_obj_delete(a->touch);
    a->touch = NULL;
    if (a->canvas) lv_obj_delete(a->canvas);
    a->canvas = NULL;
    ast_audio_close();
    ast_gfx_free(&a->gfx);
    for (int i = 0; i < AST_SLOTS; i++) ast_free(a->slot[i].px);
    ast_free(a->fb_hash);
    ast_free(a->panel_hash);
    ast_free(a->fb);
    ast_free(a->bg);
    ast_free(a->game);
    ast_free(a->ui);
    ast_free(a);
    s_app = NULL;
    /* what the app's own allocator still holds: 0 unless something leaked */
    aos_hal_log("asteroides", "closed, %u KB of its own still held", (unsigned)(ast_mem_used() / 1024));
}

static void ast_show(aos_app_t *self, void *inst)
{
    (void)self;
    ast_app_t *a = (ast_app_t *)inst;
    if (!a) return;
    if (a->loaded) ast_scene_strings(a);
    ast_audio_pause(a->panel != NULL && a->panel_kind == PN_PAUSE);
    /* whatever the system drew meanwhile: the panel is not ours any more */
    a->panel_lost++;
}

static void ast_hide(aos_app_t *self, void *inst)
{
    (void)self;
    ast_app_t *a = (ast_app_t *)inst;
    if (!a) return;
    if (a->state == ST_PLAY && a->loaded) {
        if (!a->panel && a->game->state != AG_ST_OVER) pause_show(a);
        game_hold(a);
    }
    ast_audio_pause(true);
}

static bool ast_back(aos_app_t *self, void *inst)
{
    (void)self;
    ast_app_t *a = (ast_app_t *)inst;
    if (!a) return false;
    if (a->state == ST_PLAY) {
        if (a->panel_kind == PN_PAUSE) {
            panel_close(a);
            ast_input_reset(a);
        } else if (!a->panel) {
            pause_show(a);
        }
        return true;
    }
    return ast_menu_back(a);
}

static bool ast_button_cb(aos_app_t *self, void *inst, int action)
{
    (void)self;
    ast_app_t *a = (ast_app_t *)inst;
    if (!a || a->state != ST_PLAY || !a->loaded) return false;
    if (action != AOS_BUTTON_CLICK) return action == AOS_BUTTON_PRESS;
    if (a->panel_kind == PN_PAUSE) {
        panel_close(a);
        ast_input_reset(a);
    } else if (!a->panel) {
        a->button_pause = true;
    }
    return true;
}

/* a neon ship firing past two rocks, on deep blue; the ship is an arrow
 * of rectangles stacked from its base (no turned shapes: they make layers
 * in the menu) */
static const uint8_t AST_ICON[] = {
    AIC_HEADER,
    /* the big rock and a small one, rings of light */
    AIC_RECT(AIC_CENTER, -17, 15, 42, 42, AIC_CIRCLE, AIC_C_LIT(0x0B1830), 0),
    AIC_BORDER(6, AIC_C_LIT(0x5CF2FF), 255),
    AIC_RECT(AIC_CENTER, -20, -24, 18, 18, AIC_CIRCLE, AIC_C_LIT(0x0B1830), 0),
    AIC_BORDER(5, AIC_C_LIT(0xFF5FD2), 255),
    /* the flame, then the ship pointing up, in thin steps */
    AIC_RECT(AIC_CENTER, 17, 24, 6, 8, 3, AIC_C_LIT(0xFFB040), 255),
    AIC_RECT(AIC_CENTER, 17, 18, 30, 4, 2, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, 17, 14, 24, 4, 1, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, 17, 10, 18, 4, 1, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, 17, 6, 13, 4, 1, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, 17, 2, 8, 4, 1, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, 17, -2, 4, 4, 1, AIC_C_TEXT, 255),
    /* its shots */
    AIC_RECT(AIC_CENTER, 17, -14, 4, 8, 2, AIC_C_LIT(0x8AF8FF), 255),
    AIC_RECT(AIC_CENTER, 17, -28, 4, 8, 2, AIC_C_LIT(0x8AF8FF), 190),
    AIC_END
};

static bool ast_init(aos_app_t *app)
{
    app->desc.id       = "demo.asteroides";
    app->desc.name     = "Asteroides";
    app->desc.icon     = LV_SYMBOL_PLAY;
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = 0x123A5C;
    app->desc.color_b  = 0x050A18;
    app->desc.order    = 170;
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN | AOS_APP_FLAG_NO_SWIPE | AOS_APP_FLAG_LONG_DRAG;
    aos_icon_set_ops(app, AST_ICON, sizeof AST_ICON);
    app->create  = ast_create;
    app->destroy = ast_destroy;
    app->show    = ast_show;
    app->hide    = ast_hide;
    app->back    = ast_back;
    app->button  = ast_button_cb;
    return true;
}

AOS_APP_ENTRY(ast_init);
