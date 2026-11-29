/*
 * GECKO - an endless runner: the app
 *
 * gk_world.c   the causeway ahead: runs, corners, gaps, what stands on them
 * gk_game.c    the gecko, the camera, the score; the bot
 * gk_render.c  the frame, in bands
 * gk_tex.c     the worlds' textures and scenery (made in code for now)
 * gk_hud.c     the HUD inside the frame
 * gecko.c      this: the worker, the timer that pushes frames, touch, the
 *              IMU, the panels, the preferences
 *
 * While running nothing of LVGL is on screen: the worker (core 0) steps the
 * game and renders into PSRAM frame buffers in bands of internal RAM; the
 * LVGL timer (core 1) pushes the newest to the panel with
 * aos_hal_display_blit(). The panels are LVGL objects over a canvas showing
 * the last frame. Turbo's recipe (apps/turbo/README.md).
 *
 * Every word on screen goes through _(): the panels directly, the words in
 * the frame rendered from _() into masks when the app opens.
 */
#include "gk_art.h"
#include "gk_game.h"
#include "gk_gfx.h"
#include "gk_hud.h"
#include "gk_pak.h"
#include "gk_render.h"
#include "gk_tex.h"
#include "gk_world.h"

#include "aos_app.h"
#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TICK_MS         8
#define WORKER_STACK    (8 * 1024)      /* internal RAM: aos_hal.h says 8 KB runs the video decoder */
#define NFB             4               /* at most; the 4th if PSRAM allows   */
#define FB_SPARE        (600 * 1024)
#define ACCENT          0x6AD04A
#define SWIPE_PX        24

#define KEY_BEST    "gk_best"
#define KEY_COINS   "gk_coins"
#define KEY_AXIS    "gk_axis"
#define KEY_SFX     "gk_sfx"
#define KEY_SKIN    "gk_skin"

enum { FB_FREE = 0, FB_BUSY, FB_READY, FB_SHOWN };
enum { ST_BOOT = 0, ST_MENU, ST_SETTINGS, ST_RUN, ST_RESULT };
enum { JOB_NONE = 0, JOB_BOOT, JOB_NEW, JOB_SCENE };
enum { AX_XP = 0, AX_XM, AX_YP, AX_YM, AX_N };

typedef struct {
    aos_app_t  *self;
    lv_obj_t   *root, *canvas, *touch;

    uint16_t   *fb[NFB];
    uint16_t   *cv;
    uint16_t   *band;               /* GK_BAND rows in internal RAM, or NULL */
    uint8_t    *mask;               /* the band's mask                        */
    volatile uint8_t  fb_state[NFB];
    volatile uint32_t fb_seq[NFB];
    uint32_t    seq;
    int         shown;
    volatile int nfb;
    bool        spare_checked;

    /* the worker */
    volatile int  job;
    volatile bool job_done;
    volatile bool running;          /* step and render                       */
    volatile bool paused;
    volatile bool scene_ready;      /* a still frame for the menu is in fb 0  */
    uint64_t    w_last_ms;
    uint32_t    w_frames;
    uint64_t    w_cyc[GK_PROF_N];
    uint64_t    w_t0;
    uint32_t    seed;
    float       start_dist;

    gk_theme_t  th[TH_N];
    gk_art_t    art;                /* the gecko from gecko.pak               */
    gk_coins_t  coin_art;           /* the coins' sprites                     */
    gk_world_t  *world;
    gk_game_t   game;
    gk_render_t *ren;
    gk_hud_t    hud;
    gk_hud_state_t hs;

    /* worker -> UI */
    volatile uint32_t ev_acc;
    volatile bool over;

    /* UI -> worker: inputs */
    volatile int  in_ring[16];
    volatile uint32_t in_w;
    uint32_t    in_r;

    /* touch and tilt */
    lv_point_t  p0;
    bool        pressed, swiped;
    uint32_t    last_swipe_ms;
    float       tilt_zero;
    bool        tilt_zeroed, tilt_armed;
    int         imu_skip;
    bool        autoplay;

    /* preferences */
    int32_t     best, coins;
    int         axis;
    bool        sfx;
    int         skin;

    /* LVGL */
    lv_obj_t   *p_boot, *boot_bar;
    lv_obj_t   *p_menu, *m_best, *m_coins;
    lv_obj_t   *p_settings, *chip_axis, *chip_sfx, *chip_skin;
    lv_obj_t   *p_pause, *chip_axis2;
    lv_obj_t   *p_result, *r_title, *r_body, *r_rec;

    int         state;
    uint32_t    st_ms;
    bool        want_exit, closing;
    uint64_t    prev_ms;
    lv_timer_t *timer;
    bool        fell;               /* the run ended off the edge             */
} app_t;

/* --------------------------------------------------------------------------
 * Preferences, sounds
 * -------------------------------------------------------------------------- */

static void prefs_load(app_t *a)
{
    int32_t v;
    a->best = aos_hal_pref_get_i32(KEY_BEST, &v) ? v : 0;
    a->coins = aos_hal_pref_get_i32(KEY_COINS, &v) ? v : 0;
    a->axis = aos_hal_pref_get_i32(KEY_AXIS, &v) && v >= 0 && v < AX_N ? v : AX_YM;
    a->sfx = !(aos_hal_pref_get_i32(KEY_SFX, &v) && v == 0);
    a->skin = aos_hal_pref_get_i32(KEY_SKIN, &v) && v >= 0 && v < GA_SKINS ? v : 0;
}

static void prefs_save(app_t *a)
{
    aos_hal_pref_set_i32(KEY_BEST, a->best);
    aos_hal_pref_set_i32(KEY_COINS, a->coins);
    aos_hal_pref_set_i32(KEY_AXIS, a->axis);
    aos_hal_pref_set_i32(KEY_SFX, a->sfx ? 1 : 0);
    aos_hal_pref_set_i32(KEY_SKIN, a->skin);
}

static void sounds(app_t *a, uint32_t ev)
{
    if (!a->sfx) return;
    if (ev & (EV_CRASH | EV_FALL)) aos_hal_beep(180, 220);
    else if (ev & EV_RECORD) aos_hal_beep(1320, 120);
    else if (ev & EV_TURN) aos_hal_beep(660, 30);
    else if (ev & EV_COIN) aos_hal_beep(1760, 25);
    else if (ev & EV_JUMP) aos_hal_beep(520, 35);
}

/* --------------------------------------------------------------------------
 * The worker
 * -------------------------------------------------------------------------- */

static uint64_t s_last_yield;
static uint32_t s_wait_cyc;

static void worker_yield(void)
{
    uint64_t now = aos_hal_uptime_ms();
    if ((uint32_t)(now - s_last_yield) > 1000) {
        /* once a second keeps the idle task fed (the watchdog waits 5 s);
         * a 2 ms sleep would be vTaskDelay(0) at 100 Hz */
        uint32_t w0 = gk_cycles();
        aos_hal_worker_sleep(10);
        s_wait_cyc += gk_cycles() - w0;
        s_last_yield = aos_hal_uptime_ms();
    }
}

static void render_into(app_t *a, uint16_t *fb, bool hud)
{
    gk_render_t *r = a->ren;
    uint32_t *cyc = gk_render_cycles(r);
    gk_render_prepare(r, &a->game);
    gk_hud_prepare(&a->hs, &a->game);
    for (int y0 = 0; y0 < GK_H; y0 += GK_BAND) {
        int y1 = y0 + GK_BAND > GK_H ? GK_H : y0 + GK_BAND;
        gk_img_t im;
        if (a->band) {
            gk_img_init(&im, a->band - (size_t)y0 * GK_W, GK_W, GK_H);
        } else {
            gk_img_init(&im, fb, GK_W, GK_H);
        }
        gk_img_clip(&im, 0, y0, GK_W, y1);
        gk_render_band(r, &im, a->mask, y0, y1);
        uint32_t k1 = gk_cycles();
        if (hud) gk_hud_draw(&a->hud, &im, &a->hs);
        uint32_t k2 = gk_cycles();
        if (a->band) memcpy(fb + (size_t)y0 * GK_W, a->band, (size_t)(y1 - y0) * GK_W * 2);
        cyc[GK_PROF_HUD] += k2 - k1;
        cyc[GK_PROF_COPY] += gk_cycles() - k2;
    }
}

static void new_run(app_t *a)
{
    a->seed = a->seed * 1664525u + 1013904223u;
    if (!gk_world_init(a->world, a->seed | 1u, a->start_dist)) return;
    gk_game_init(&a->game, a->world, a->seed, (float)a->best);
    memset(&a->hs, 0, sizeof a->hs);
    a->hs.banner = -1;
    a->game.bot = a->autoplay;
}

static void run_job(app_t *a, int j)
{
    if (j == JOB_BOOT) {
        uint64_t t0 = aos_hal_uptime_ms();
        char path[96];
        snprintf(path, sizeof path, "%s/gecko.pak", aos_hal_path_apps());
        if (gk_pak_open(path) && gk_art_load(&a->art)) {
            gk_art_skin(&a->art, a->skin);
            gk_render_gecko(a->ren, gk_art_draw_gecko, &a->art);
        }
        aos_hal_log("gecko", "pack %s, the gecko %s in %u ms", gk_pak_ok() ? "open" : "MISSING",
                    a->art.ok ? "rendered" : "in shapes", (unsigned)(uint32_t)(aos_hal_uptime_ms() - t0));
        t0 = aos_hal_uptime_ms();
        int from_pak = 0;
        for (int t = 0; t < TH_N; t++) {
            if (!a->th[t].ok) {
                /* the rendered world, or (no pack, or not in it) the prototype's */
                if (gk_pak_ok() && gk_tex_load(&a->th[t], t)) from_pak++;
                else {
                    gk_tex_free(&a->th[t]);
                    if (!gk_tex_make(&a->th[t], t)) aos_hal_log("gecko", "world %d: out of memory", t);
                }
            }
            worker_yield();
        }
        if (gk_pak_ok() && gk_coins_load(&a->coin_art)) gk_render_coins(a->ren, &a->coin_art);
        uint32_t hi = 0, hp = 0;
        aos_hal_heap_info(&hi, &hp);
        aos_hal_log("gecko", "worlds: %d of %d from the pack, in %u ms | internal %u, psram %u B free", from_pak, TH_N,
                    (unsigned)(uint32_t)(aos_hal_uptime_ms() - t0), (unsigned)hi, (unsigned)hp);
        gk_render_themes(a->ren, a->th);
    }
    /* JOB_BOOT and JOB_NEW: a fresh path, the gecko waiting at its start;
     * JOB_SCENE: the same, drawn again */
    if (j != JOB_SCENE) new_run(a);
    gk_game_step(&a->game, 0.0f);
    a->fb_state[0] = FB_BUSY;
    render_into(a, a->fb[0], false);
    a->fb_state[0] = FB_FREE;
    a->scene_ready = true;
}

static int free_fb(app_t *a)
{
    for (int i = 0; i < a->nfb; i++)
        if (a->fb_state[i] == FB_FREE) return i;
    return -1;
}

static void spare_frame(app_t *a)
{
    a->spare_checked = true;
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    if (!a->fb[3] && hp > (uint32_t)(GK_W * GK_H * 2) + FB_SPARE) {
        uint16_t *f = (uint16_t *)gk_malloc((size_t)GK_W * GK_H * 2);
        if (f) {
            a->fb_state[3] = FB_FREE;
            a->fb[3] = f;
            a->nfb = 4;
        }
    }
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log("gecko", "run with %d frame buffers | internal %u, psram %u B free", a->nfb, (unsigned)hi, (unsigned)hp);
}

static void run_frame(app_t *a)
{
    int i = free_fb(a);
    if (i < 0) {
        uint32_t w0 = gk_cycles();
        aos_hal_worker_sleep(10);
        s_last_yield = aos_hal_uptime_ms();
        s_wait_cyc += gk_cycles() - w0;
        return;
    }
    a->fb_state[i] = FB_BUSY;
    uint32_t ks = gk_cycles();
    uint64_t now = aos_hal_uptime_ms();
    float dt = a->w_last_ms ? (float)(uint32_t)(now - a->w_last_ms) / 1000.0f : 0.033f;
    if (dt > 0.1f) dt = 0.1f;
    a->w_last_ms = now;
    gk_game_t *g = &a->game;
    while (a->in_r != a->in_w) {
        gk_game_input(g, a->in_ring[a->in_r & 15]);
        a->in_r++;
    }
    if (g->bot) gk_game_bot(g);
    gk_game_step(g, dt);
    uint32_t *cyc = gk_render_cycles(a->ren);
    cyc[GK_PROF_STEP] += gk_cycles() - ks;
    uint32_t ev = g->events;
    g->events = 0;
    gk_hud_events(&a->hs, g, ev, dt);
    a->ev_acc |= ev;
    if (ev & EV_OVER) a->over = true;
    render_into(a, a->fb[i], true);
    cyc[GK_PROF_WAIT] += s_wait_cyc;
    s_wait_cyc = 0;
    for (int k = 0; k < GK_PROF_N; k++) {
        a->w_cyc[k] += cyc[k];
        cyc[k] = 0;
    }
    a->w_frames++;
    a->fb_seq[i] = ++a->seq;
    a->fb_state[i] = FB_READY;
    if (!a->spare_checked) spare_frame(a);
    worker_yield();
}

static void worker_fn(void *arg)
{
    app_t *a = (app_t *)arg;
    gk_set_yield(worker_yield);
    while (!aos_hal_worker_should_stop()) {
        if (a->job) {
            s_last_yield = aos_hal_uptime_ms();
            run_job(a, a->job);
            a->job = JOB_NONE;
            a->job_done = true;
            continue;
        }
        if (a->running && !a->paused && !a->over) {
            run_frame(a);
            continue;
        }
        a->w_last_ms = 0;
        aos_hal_worker_sleep(20);
    }
    gk_set_yield(NULL);
}

static void job(app_t *a, int j)
{
    if (j == JOB_NEW) a->scene_ready = false;
    a->job_done = false;
    a->job = j;
}

/* --------------------------------------------------------------------------
 * Interface pieces (Turbo's)
 * -------------------------------------------------------------------------- */

static app_t *app_of(lv_event_t *e) { return (app_t *)lv_event_get_user_data(e); }

static lv_obj_t *panel(lv_obj_t *parent, int dim)
{
    lv_obj_t *p = lv_obj_create(parent);
    lv_obj_remove_style_all(p);
    lv_obj_set_size(p, AOS_SCREEN_W, AOS_SCREEN_H);
    lv_obj_set_pos(p, 0, 0);
    lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(p, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(p, LV_OBJ_FLAG_HIDDEN);
    if (dim) {
        lv_obj_set_style_bg_color(p, lv_color_hex(0x000000), 0);
        lv_obj_set_style_bg_opa(p, (lv_opa_t)dim, 0);
    }
    return p;
}

static lv_obj_t *label(lv_obj_t *parent, const char *text, const lv_font_t *font, uint32_t color, int x, int y, int w)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(l, w);
    lv_obj_set_pos(l, x, y);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

static lv_obj_t *button(lv_obj_t *parent, const char *text, int x, int y, int w, int h, lv_event_cb_t cb, void *data,
                        lv_obj_t **lbl_out)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, w, h);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x102414), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_80, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(ACCENT), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_radius(b, 16, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(ACCENT), 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, data);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, h >= 50 ? aos_font_title : aos_font_body, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(l, w - 12);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_center(l);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    if (lbl_out) *lbl_out = l;
    return b;
}

static void show_panel(app_t *a, lv_obj_t *show)
{
    lv_obj_t *const p[] = { a->p_boot, a->p_menu, a->p_settings, a->p_pause, a->p_result };
    for (size_t i = 0; i < sizeof p / sizeof p[0]; i++)
        if (p[i] && p[i] != show) lv_obj_add_flag(p[i], LV_OBJ_FLAG_HIDDEN);
    if (show) {
        lv_obj_remove_flag(show, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(show);
    }
}

/* the canvas shows this frame under the panels; LVGL 9.5 draws nothing from
 * an RGB565_SWAPPED canvas, so the panel-order frame is swapped into the
 * canvas's own buffer, byte by byte (a word swap would call __bswapsi2,
 * which the firmware does not export) */
static void canvas_show(app_t *a, int i)
{
    const uint8_t *s = (const uint8_t *)a->fb[i];
    uint8_t *d = (uint8_t *)a->cv;
    for (int k = 0; k < GK_W * GK_H * 2; k += 2) {
        uint8_t hi = s[k];
        d[k] = s[k + 1];
        d[k + 1] = hi;
    }
    lv_obj_invalidate(a->canvas);
}

/* --------------------------------------------------------------------------
 * Text in the frame: LVGL renders it once into masks, the HUD bakes them
 * -------------------------------------------------------------------------- */

static bool text_mask(gk_mask_t *m, const char *txt, const lv_font_t *font)
{
    lv_point_t sz;
    lv_text_get_size(&sz, txt, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int w = sz.x + 2, h = sz.y;
    memset(m, 0, sizeof(*m));
    if (w <= 2 || h <= 0) return false;
    lv_draw_buf_t *db = lv_draw_buf_create((uint32_t)w, (uint32_t)h, LV_COLOR_FORMAT_L8, 0);
    if (!db) return false;
    lv_obj_t *c = lv_canvas_create(lv_layer_top());
    lv_obj_add_flag(c, LV_OBJ_FLAG_HIDDEN);
    lv_canvas_set_draw_buf(c, db);
    lv_canvas_fill_bg(c, lv_color_hex(0x000000), LV_OPA_COVER);
    lv_layer_t layer;
    lv_canvas_init_layer(c, &layer);
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.color = lv_color_hex(0xFFFFFF);
    d.font = font;
    d.text = txt;
    lv_area_t area = { 1, 0, w - 1, h - 1 };
    lv_draw_label(&layer, &d, &area);
    lv_canvas_finish_layer(c, &layer);
    m->a = (uint8_t *)gk_malloc((size_t)w * h);
    if (m->a) {
        m->w = (int16_t)w;
        m->h = (int16_t)h;
        for (int y = 0; y < h; y++) memcpy(m->a + (size_t)y * w, db->data + (size_t)y * db->header.stride, (size_t)w);
    }
    lv_obj_delete(c);
    lv_draw_buf_destroy(db);
    return m->a != NULL;
}

static void bake_text(gk_sprite_t *out, const char *txt, const lv_font_t *font, uint32_t top, uint32_t bot, int ol)
{
    gk_mask_t m;
    if (text_mask(&m, txt, font)) {
        gk_hud_bake(out, &m, top, bot, ol);
        free(m.a);
    }
}

static void hud_build(app_t *a)
{
    static const char glyphs[GK_GLYPHS + 1] = "0123456789m";
    gk_hud_t *h = &a->hud;
    for (int i = 0; i < GK_GLYPHS; i++) {
        char s[2] = { glyphs[i], 0 };
        bake_text(&h->big[i], s, i == 10 ? &aos_montserrat_28 : &aos_montserrat_36, 0xFFFFFF, 0xC8F0B0, 3);
        bake_text(&h->sml[i], s, &aos_montserrat_28, 0xFFF0A0, 0xFFC830, 2);
    }
    bake_text(&h->word[TX_RECORD], _("¡NUEVO RÉCORD!"), &aos_montserrat_28, 0xFFF45A, 0xFF8A1E, 3);
    bake_text(&h->word[TX_TURN], _("¡GIRÁ!"), &aos_montserrat_36, 0xFFF45A, 0xFFB020, 3);
    bake_text(&h->word[TX_JUNGLE], _("La selva"), &aos_montserrat_28, 0xD8FFB0, 0x6AD04A, 3);
    bake_text(&h->word[TX_TEMPLE], _("El templo"), &aos_montserrat_28, 0xF0E0FF, 0xB090D0, 3);
    bake_text(&h->word[TX_DESERT], _("El desierto"), &aos_montserrat_28, 0xFFF0C0, 0xF0A050, 3);
    h->ok = true;
}

/* --------------------------------------------------------------------------
 * States
 * -------------------------------------------------------------------------- */

static const char *axis_name(int ax)
{
    static const char *n[AX_N] = { "X+", "X-", "Y+", "Y-" };
    return n[ax];
}

static void menu_refresh(app_t *a)
{
    char b[64];
    snprintf(b, sizeof b, _("Récord: %d m"), (int)a->best);
    lv_label_set_text(a->m_best, b);
    snprintf(b, sizeof b, _("Monedas: %d"), (int)a->coins);
    lv_label_set_text(a->m_coins, b);
}

static void chips_refresh(app_t *a)
{
    char b[48];
    snprintf(b, sizeof b, _("Giro: %s"), axis_name(a->axis));
    if (a->chip_axis) lv_label_set_text(lv_obj_get_child(a->chip_axis, 0), b);
    if (a->chip_axis2) lv_label_set_text(lv_obj_get_child(a->chip_axis2, 0), b);
    if (a->chip_sfx) lv_label_set_text(lv_obj_get_child(a->chip_sfx, 0), a->sfx ? _("Sonido: sí") : _("Sonido: no"));
    if (a->chip_skin) {
        static const char *const skins[] = { N_("Piel: leopardo"), N_("Piel: verde"), N_("Piel: naranja"), N_("Piel: azul") };
        lv_label_set_text(lv_obj_get_child(a->chip_skin, 0), _(skins[a->skin & 3]));
        if (a->art.ok) lv_obj_remove_flag(a->chip_skin, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(a->chip_skin, LV_OBJ_FLAG_HIDDEN);
    }
}

static void set_state(app_t *a, int st)
{
    a->state = st;
    a->st_ms = 0;
    switch (st) {
    case ST_MENU:
        a->running = false;
        a->paused = false;
        menu_refresh(a);
        show_panel(a, a->p_menu);
        if (a->scene_ready && a->job == JOB_NONE) canvas_show(a, 0);
        break;
    case ST_SETTINGS:
        chips_refresh(a);
        show_panel(a, a->p_settings);
        break;
    case ST_RUN:
        show_panel(a, NULL);
        break;
    case ST_RESULT:
        show_panel(a, a->p_result);
        break;
    default:
        break;
    }
}

static void run_go(app_t *a)
{
    /* the path was made while the menu showed it: the gecko just starts */
    a->in_r = a->in_w = 0;
    a->over = false;
    a->fell = false;
    for (int i = 0; i < NFB; i++) a->fb_state[i] = FB_FREE;
    a->shown = -1;
    a->ev_acc = 0;
    a->tilt_zeroed = false;
    a->tilt_armed = true;
    a->w_frames = 0;
    memset(a->w_cyc, 0, sizeof a->w_cyc);
    a->w_t0 = aos_hal_uptime_ms();
    gk_game_start(&a->game);
    a->paused = false;
    a->running = true;
    set_state(a, ST_RUN);
}

static void pause_show(app_t *a)
{
    if (a->state != ST_RUN || a->paused) return;
    a->paused = true;
    chips_refresh(a);
    if (a->shown >= 0) canvas_show(a, a->shown);
    show_panel(a, a->p_pause);
}

static void resume(app_t *a)
{
    a->paused = false;
    a->tilt_zeroed = false;
    show_panel(a, NULL);
}

static void log_run(app_t *a)
{
    uint32_t ms = (uint32_t)(aos_hal_uptime_ms() - a->w_t0);
    if (!a->w_frames || !ms) return;
    char line[200];
    int n = snprintf(line, sizeof line, "run %dm %u frames %u.%u fps ms/frame:", (int)a->game.dist,
                     (unsigned)a->w_frames, (unsigned)(a->w_frames * 1000u / ms),
                     (unsigned)(a->w_frames * 10000u / ms % 10u));
    static const char *nm[GK_PROF_N] = { "step", "prep", "sky", "wall", "floor", "sprite", "hud", "copy", "wait" };
    for (int k = 0; k < GK_PROF_N && n < (int)sizeof line - 16; k++)
        n += snprintf(line + n, sizeof line - (size_t)n, " %s %u", nm[k],
                      (unsigned)(a->w_cyc[k] / 240000u / a->w_frames));
    aos_hal_log("gecko", "%s", line);
    char path[96];
    snprintf(path, sizeof path, "%s/gecko_stats.txt", aos_hal_path_apps());
    FILE *f = fopen(path, "a");
    if (f) {
        fprintf(f, "%s\n", line);
        fclose(f);
    }
}

static void result_show(app_t *a)
{
    a->running = false;
    log_run(a);
    gk_game_t *g = &a->game;
    int dist = (int)g->dist;
    bool rec = dist > a->best;
    if (rec) a->best = dist;
    a->coins += g->coins;
    prefs_save(a);
    lv_label_set_text(a->r_title, a->fell ? _("¡Te caíste!") : _("¡Chocaste!"));
    char b[96];
    snprintf(b, sizeof b, _("%d m\n%d monedas"), dist, g->coins);
    lv_label_set_text(a->r_body, b);
    if (rec) lv_label_set_text(a->r_rec, _("¡Nuevo récord!"));
    else {
        snprintf(b, sizeof b, _("Récord: %d m"), (int)a->best);
        lv_label_set_text(a->r_rec, b);
    }
    if (a->shown >= 0) canvas_show(a, a->shown);
    set_state(a, ST_RESULT);
    /* the next path, while the result shows */
    job(a, JOB_NEW);
}

/* --------------------------------------------------------------------------
 * Input
 * -------------------------------------------------------------------------- */

static void push_input(app_t *a, int in)
{
#ifdef AOS_SIM_BUILTIN
    if (getenv("GK_TRACE")) aos_hal_log("gecko", "input %d", in);
#endif
    a->in_ring[a->in_w & 15] = in;
    a->in_w++;
}

static int swipe_input(int dx, int dy)
{
    if (abs(dx) > abs(dy)) return dx > 0 ? IN_RIGHT : IN_LEFT;
    return dy > 0 ? IN_DOWN : IN_UP;
}

static void touch_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    if (a->closing || a->state != ST_RUN || a->paused) return;
    lv_indev_t *indev = lv_indev_active();
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        a->p0 = p;
        a->pressed = true;
        a->swiped = false;
        return;
    }
    if (!a->pressed) return;
    if (code == LV_EVENT_PRESSING) {
        int dx = p.x - a->p0.x, dy = p.y - a->p0.y;
        if (!a->swiped && dx * dx + dy * dy >= SWIPE_PX * SWIPE_PX) {
            push_input(a, swipe_input(dx, dy));
            a->swiped = true;
            a->last_swipe_ms = lv_tick_get();
        }
        return;
    }
    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        a->pressed = false;
        if (!a->swiped && code == LV_EVENT_RELEASED && a->p0.x < GK_PAUSE_R && a->p0.y < GK_PAUSE_R) pause_show(a);
    }
}

/* the chip's own swipes: on the board a fast one never reaches LVGL */
static void take_gesture(app_t *a)
{
    int gst = aos_ui_take_gesture();
    if (gst == AOS_TOUCH_GESTURE_NONE) return;
    if (a->state != ST_RUN) {
        if (gst == AOS_TOUCH_GESTURE_RIGHT) {
            if (a->state == ST_SETTINGS || a->state == ST_RESULT) set_state(a, ST_MENU);
            else if (a->state == ST_MENU) a->want_exit = true;
        }
        return;
    }
    if (a->paused || (uint32_t)(lv_tick_get() - a->last_swipe_ms) < 250) return;
    push_input(a, gst == AOS_TOUCH_GESTURE_UP ? IN_UP : gst == AOS_TOUCH_GESTURE_DOWN ? IN_DOWN
                  : gst == AOS_TOUCH_GESTURE_LEFT ? IN_LEFT : IN_RIGHT);
    a->last_swipe_ms = lv_tick_get();
}

static void gesture_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    lv_indev_t *indev = lv_indev_active();
    if (a->closing || !indev || a->state == ST_RUN) return;
    if (lv_indev_get_gesture_dir(indev) == LV_DIR_RIGHT) {
        if (a->state == ST_SETTINGS || a->state == ST_RESULT) set_state(a, ST_MENU);
        else if (a->state == ST_MENU) a->want_exit = true;
    }
}

/* the twist: one axis and sign (the setting), against the zero taken when
 * the run starts; past 0.30 g it is a turn, and it must come back under
 * 0.15 g before the next. The zero follows the wrist slowly while it rests. */
static void read_tilt(app_t *a)
{
    if (a->imu_skip > 0) {
        a->imu_skip--;
        return;
    }
    a->imu_skip = 2;                    /* every third tick: ~40 Hz */
    aos_imu_t imu;
    if (!aos_hal_imu_read(&imu)) return;
    float v = a->axis < AX_YP ? imu.ax : imu.ay;
    if (a->axis == AX_XM || a->axis == AX_YM) v = -v;
    if (!a->tilt_zeroed) {
        a->tilt_zero = v;
        a->tilt_zeroed = true;
        a->tilt_armed = true;
        return;
    }
    float rel = v - a->tilt_zero;
    if (a->tilt_armed) {
        if (rel > 0.30f) {
            push_input(a, IN_TILT_R);
            a->tilt_armed = false;
        } else if (rel < -0.30f) {
            push_input(a, IN_TILT_L);
            a->tilt_armed = false;
        } else if (fabsf(rel) < 0.10f) {
            a->tilt_zero += rel * 0.02f;
        }
    } else if (fabsf(rel) < 0.15f) {
        a->tilt_armed = true;
    }
}

static void push_frame(app_t *a)
{
    int best = -1;
    uint32_t bs = 0;
    for (int i = 0; i < a->nfb; i++) {
        if (a->fb_state[i] == FB_READY && (best < 0 || a->fb_seq[i] > bs)) {
            best = i;
            bs = a->fb_seq[i];
        }
    }
    if (best < 0) return;
    for (int i = 0; i < a->nfb; i++)
        if (i != best && a->fb_state[i] == FB_READY) a->fb_state[i] = FB_FREE;
    if (!aos_hal_display_blit(0, 0, GK_W, GK_H, a->fb[best])) canvas_show(a, best);
    if (a->shown >= 0 && a->shown != best) a->fb_state[a->shown] = FB_FREE;
    a->fb_state[best] = FB_SHOWN;
    a->shown = best;
}

/* --------------------------------------------------------------------------
 * Panels
 * -------------------------------------------------------------------------- */

static void play_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    if (a->job != JOB_NONE || !a->scene_ready) return;
    run_go(a);
}
static void settings_cb(lv_event_t *e) { set_state(app_of(e), ST_SETTINGS); }
static void back_cb(lv_event_t *e) { set_state(app_of(e), ST_MENU); }
static void axis_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    a->axis = (a->axis + 1) % AX_N;
    a->tilt_zeroed = false;
    prefs_save(a);
    chips_refresh(a);
}
static void sfx_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    a->sfx = !a->sfx;
    prefs_save(a);
    chips_refresh(a);
}
static void skin_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    if (!a->art.ok) return;
    a->skin = (a->skin + 1) % (a->art.nskin ? a->art.nskin : 1);
    gk_art_skin(&a->art, a->skin);
    prefs_save(a);
    chips_refresh(a);
    if (a->job == JOB_NONE) job(a, JOB_SCENE);     /* the menu's gecko in its new skin */
}
static void resume_cb(lv_event_t *e) { resume(app_of(e)); }
static void quit_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    a->running = false;
    a->paused = false;
    log_run(a);
    a->coins += a->game.coins;
    if ((int)a->game.dist > a->best) a->best = (int)a->game.dist;
    prefs_save(a);
    job(a, JOB_NEW);
    set_state(a, ST_MENU);
}
static void again_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    if (a->job != JOB_NONE || !a->scene_ready) return;
    run_go(a);
}

static void build_panels(app_t *a, lv_obj_t *root)
{
    const int W = AOS_SCREEN_W;
    /* loading */
    a->p_boot = panel(root, 255);
    label(a->p_boot, "GECKO", &aos_montserrat_48, ACCENT, 0, 150, W);
    a->boot_bar = lv_bar_create(a->p_boot);
    lv_obj_set_size(a->boot_bar, 200, 10);
    lv_obj_set_pos(a->boot_bar, (W - 200) / 2, 250);
    lv_obj_set_style_bg_color(a->boot_bar, lv_color_hex(0x203020), LV_PART_MAIN);
    lv_obj_set_style_bg_color(a->boot_bar, lv_color_hex(ACCENT), LV_PART_INDICATOR);
    lv_bar_set_range(a->boot_bar, 0, 100);

    /* the menu, over the gecko waiting at the start */
    a->p_menu = panel(root, 0);
    lv_obj_t *card = lv_obj_create(a->p_menu);
    lv_obj_remove_style_all(card);
    lv_obj_set_size(card, W - 60, 140);
    lv_obj_set_pos(card, 30, 28);
    lv_obj_set_style_bg_color(card, lv_color_hex(0x06140A), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_60, 0);
    lv_obj_set_style_radius(card, 20, 0);
    lv_obj_remove_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *t = label(a->p_menu, "GECKO", &aos_montserrat_48, 0xFFFFFF, 0, 40, W);
    lv_obj_set_style_text_color(t, lv_color_hex(0xE8FFD0), 0);
    a->m_best = label(a->p_menu, "", aos_font_body, 0xFFF0A0, 0, 100, W);
    a->m_coins = label(a->p_menu, "", aos_font_body, 0xFFD040, 0, 128, W);
    button(a->p_menu, _("Correr"), 64, 318, W - 128, 60, play_cb, a, NULL);
    button(a->p_menu, _("Ajustes"), 104, 388, W - 208, 44, settings_cb, a, NULL);

    /* settings */
    a->p_settings = panel(root, 200);
    label(a->p_settings, _("Ajustes"), aos_font_title, 0xFFFFFF, 0, 40, W);
    a->chip_skin = button(a->p_settings, "", 54, 96, W - 108, 46, skin_cb, a, NULL);
    a->chip_axis = button(a->p_settings, "", 54, 152, W - 108, 46, axis_cb, a, NULL);
    label(a->p_settings, _("Para girar en las esquinas: el eje y el sentido del giro de la muñeca. Y- es inclinar a la derecha para girar a la derecha."),
          aos_font_body, 0xB0B8B0, 30, 204, W - 60);
    a->chip_sfx = button(a->p_settings, "", 54, 318, W - 108, 46, sfx_cb, a, NULL);
    button(a->p_settings, _("Volver"), 104, 380, W - 208, 46, back_cb, a, NULL);

    /* pause */
    a->p_pause = panel(root, 170);
    label(a->p_pause, _("Pausa"), aos_font_title, 0xFFFFFF, 0, 70, W);
    button(a->p_pause, _("Seguir"), 64, 150, W - 128, 60, resume_cb, a, NULL);
    a->chip_axis2 = button(a->p_pause, "", 74, 230, W - 148, 48, axis_cb, a, NULL);
    button(a->p_pause, _("Salir"), 104, 310, W - 208, 48, quit_cb, a, NULL);

    /* the result */
    a->p_result = panel(root, 150);
    a->r_title = label(a->p_result, "", aos_font_title, 0xFFFFFF, 0, 60, W);
    a->r_body = label(a->p_result, "", &aos_montserrat_36, 0xFFFFFF, 0, 120, W);
    a->r_rec = label(a->p_result, "", aos_font_body, 0xFFF0A0, 0, 230, W);
    button(a->p_result, _("Otra vez"), 64, 300, W - 128, 60, again_cb, a, NULL);
    button(a->p_result, _("Menú"), 104, 374, W - 208, 44, back_cb, a, NULL);
}

/* --------------------------------------------------------------------------
 * The timer
 * -------------------------------------------------------------------------- */

static void boot_tick(app_t *a)
{
    int v = (int)lv_bar_get_value(a->boot_bar);
    if (v < 90) lv_bar_set_value(a->boot_bar, v + 2, LV_ANIM_OFF);
    if (a->job_done && a->job == JOB_NONE) {
        a->job_done = false;
        canvas_show(a, 0);
        set_state(a, ST_MENU);
#ifdef AOS_SIM_BUILTIN
        /* GK_PLAY=1 straight into a run; GK_AUTO=1 the bot runs */
        const char *e = getenv("GK_PLAY");
        if ((e && e[0]) || a->autoplay) run_go(a);
#endif
    }
}

static void frame(lv_timer_t *t)
{
    app_t *a = (app_t *)lv_timer_get_user_data(t);
    if (a->want_exit) {
        a->want_exit = false;
        aos_ui_back();
        return;
    }
    take_gesture(a);
    uint64_t now = aos_hal_uptime_ms();
    int dt = a->prev_ms ? (int)(uint32_t)(now - a->prev_ms) : TICK_MS;
    if (dt > 100) dt = 100;
    a->prev_ms = now;
    a->st_ms += (uint32_t)dt;

    switch (a->state) {
    case ST_BOOT:
        boot_tick(a);
        break;
    case ST_MENU:
    case ST_RESULT:
    case ST_SETTINGS:
        if (a->job_done && a->job == JOB_NONE) {
            a->job_done = false;
            if (a->state != ST_RESULT) canvas_show(a, 0);
        }
        break;
    case ST_RUN:
        if (!a->paused) {
            read_tilt(a);
            push_frame(a);
            uint32_t ev = a->ev_acc;
            a->ev_acc = 0;
            if (ev) sounds(a, ev);
#ifdef AOS_SIM_BUILTIN
            if (ev && getenv("GK_TRACE"))
                aos_hal_log("gecko", "ev %03x at %d m lane %d turns %d", (unsigned)ev, (int)a->game.dist, a->game.lane,
                            a->game.turns_done);
#endif
            if (ev & EV_FALL) a->fell = true;
            if (ev & EV_CRASH) a->fell = false;
            if (a->over) result_show(a);
        }
        break;
    default:
        break;
    }
}

/* --------------------------------------------------------------------------
 * Life cycle
 * -------------------------------------------------------------------------- */

static bool app_back(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a) return false;
    switch (a->state) {
    case ST_MENU:
    case ST_BOOT:
        return false;
    case ST_RUN:
        if (a->paused) resume(a);
        else pause_show(a);
        return true;
    default:
        set_state(a, ST_MENU);
        return true;
    }
}

static bool app_button(aos_app_t *self, void *inst, int action)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a || a->state != ST_RUN) return false;
    if (action == AOS_BUTTON_CLICK) {
        if (a->paused) resume(a);
        else pause_show(a);
        return true;
    }
    return action == AOS_BUTTON_PRESS;
}

static void app_hide(aos_app_t *self, void *inst)
{
    (void)self;
    if (inst) pause_show((app_t *)inst);
}

static void free_all(app_t *a)
{
    for (int i = 0; i < NFB; i++) {
        free(a->fb[i]);
        a->fb[i] = NULL;
    }
    free(a->cv);
    free(a->band);
    free(a->mask);
    a->cv = a->band = NULL;
    a->mask = NULL;
    if (a->world) {
        gk_world_free(a->world);
        free(a->world);
        a->world = NULL;
    }
    gk_render_free(a->ren);
    a->ren = NULL;
    gk_hud_free(&a->hud);
    for (int t = 0; t < TH_N; t++) gk_tex_free(&a->th[t]);
    gk_art_free(&a->art);
    gk_coins_free(&a->coin_art);
    gk_pak_close();
}

static void *gecko_create(aos_app_t *self, lv_obj_t *root)
{
    app_t *a = (app_t *)gk_calloc(1, sizeof(app_t));
    if (!a) return NULL;
    a->self = self;
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log("gecko", "opening | internal %u B, psram %u B", (unsigned)hi, (unsigned)hp);
    bool ok = true;
    for (int i = 0; i < 3; i++) {
        a->fb[i] = (uint16_t *)gk_malloc((size_t)GK_W * GK_H * 2);
        if (!a->fb[i]) ok = false;
    }
    a->nfb = 3;
    a->cv = (uint16_t *)gk_malloc((size_t)GK_W * GK_H * 2);
    /* no band in internal RAM: the frame is drawn straight into its PSRAM
     * buffer (Turbo measured that the band by itself sped nothing up, and
     * it saves the 5 ms copy); the band's mask is in PSRAM too */
    a->band = NULL;
    a->mask = (uint8_t *)gk_malloc((size_t)GK_W * GK_BAND);
    a->world = (gk_world_t *)gk_calloc(1, sizeof(gk_world_t));
    a->ren = gk_render_new();
    if (!ok || !a->cv || !a->mask || !a->world || !a->ren) {
        aos_hal_log("gecko", "out of memory");
        free_all(a);
        free(a);
        return NULL;
    }
    memset(a->fb[0], 0, (size_t)GK_W * GK_H * 2);
    a->shown = -1;
    a->root = root;
    a->seed = (uint32_t)aos_hal_uptime_ms() * 2654435761u;
    prefs_load(a);
#ifdef AOS_SIM_BUILTIN
    {
        const char *e;
        if ((e = getenv("GK_AUTO")) && e[0]) a->autoplay = true;
        if ((e = getenv("GK_SEED")) && e[0]) a->seed = (uint32_t)atoi(e);
        if ((e = getenv("GK_DIST")) && e[0]) a->start_dist = (float)atoi(e);
    }
#endif
    gk_render_gecko(a->ren, gk_render_gecko_shapes, NULL);

    lv_obj_set_style_bg_color(root, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    a->canvas = lv_canvas_create(root);
    memset(a->cv, 0, (size_t)GK_W * GK_H * 2);
    lv_canvas_set_buffer(a->canvas, a->cv, GK_W, GK_H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(a->canvas, 0, 0);
    lv_obj_remove_flag(a->canvas, LV_OBJ_FLAG_CLICKABLE);

    a->touch = lv_obj_create(root);
    lv_obj_remove_style_all(a->touch);
    lv_obj_set_size(a->touch, AOS_SCREEN_W, AOS_SCREEN_H);
    lv_obj_add_flag(a->touch, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(a->touch, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(a->touch, touch_cb, LV_EVENT_PRESSED, a);
    lv_obj_add_event_cb(a->touch, touch_cb, LV_EVENT_PRESSING, a);
    lv_obj_add_event_cb(a->touch, touch_cb, LV_EVENT_RELEASED, a);
    lv_obj_add_event_cb(a->touch, touch_cb, LV_EVENT_PRESS_LOST, a);

    hud_build(a);
    build_panels(a, root);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(root, gesture_cb, LV_EVENT_GESTURE, a);

    a->state = ST_BOOT;
    show_panel(a, a->p_boot);
    a->job = JOB_BOOT;
    /* core 0: LVGL is pinned to core 1 and pushes the frames */
    if (!aos_hal_worker_start_on("gecko", worker_fn, a, WORKER_STACK, 0, 5)) aos_hal_log("gecko", "no worker");
    a->timer = lv_timer_create(frame, TICK_MS, a);
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log("gecko", "ready | internal %u B, psram %u B", (unsigned)hi, (unsigned)hp);
    return a;
}

static void gecko_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a) return;
    a->closing = true;
    a->running = false;
    if (a->timer) lv_timer_delete(a->timer);
    aos_hal_worker_stop();
    if (a->root) lv_obj_clean(a->root);
    prefs_save(a);
    free_all(a);
    free(a);
}

/* The launcher icon: a green gecko from above, on a stone path. */
static const uint8_t GECKO_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER,   0,   0, 52, 92, 8,          AIC_C_LIT(0x6E6450), 255),
    AIC_RECT(AIC_CENTER,   0,   0, 40, 92, 4,          AIC_C_LIT(0x8A7E64), 255),
    AIC_RECT(AIC_CENTER,   0,  30,  8, 34, 4,          AIC_C_LIT(0x3E9A2A), 255),   /* tail      */
    AIC_RECT(AIC_CENTER, -15, -14, 14,  6, 3,          AIC_C_LIT(0x3E9A2A), 255),   /* fore legs */
    AIC_RECT(AIC_CENTER,  15, -14, 14,  6, 3,          AIC_C_LIT(0x3E9A2A), 255),
    AIC_RECT(AIC_CENTER, -15,  12, 14,  6, 3,          AIC_C_LIT(0x3E9A2A), 255),   /* hind legs */
    AIC_RECT(AIC_CENTER,  15,  12, 14,  6, 3,          AIC_C_LIT(0x3E9A2A), 255),
    AIC_RECT(AIC_CENTER,   0,   0, 20, 38, 10,         AIC_C_LIT(0x5CCB3C), 255),   /* body      */
    AIC_RECT(AIC_CENTER,   0, -24, 24, 20, 10,         AIC_C_LIT(0x5CCB3C), 255),   /* head      */
    AIC_RECT(AIC_CENTER,  -9, -28,  8,  8, AIC_CIRCLE, AIC_C_LIT(0xF0C020), 255),   /* eyes      */
    AIC_RECT(AIC_CENTER,   9, -28,  8,  8, AIC_CIRCLE, AIC_C_LIT(0xF0C020), 255),
    AIC_RECT(AIC_CENTER,  -4,  -4,  5,  5, AIC_CIRCLE, AIC_C_LIT(0x1E4A18), 255),   /* spots     */
    AIC_RECT(AIC_CENTER,   4,   6,  5,  5, AIC_CIRCLE, AIC_C_LIT(0x1E4A18), 255),
    AIC_END
};

static bool gecko_init(aos_app_t *app)
{
    app->desc.id       = "demo.gecko";
    app->desc.name     = "Gecko";
    app->desc.icon     = LV_SYMBOL_PLAY;
    app->desc.icon_vec = AOS_ICON_NONE;
    aos_icon_set_ops(app, GECKO_ICON, sizeof GECKO_ICON);
    app->desc.color_a  = 0x3E9A2A;
    app->desc.color_b  = 0x123A20;
    app->desc.order    = 166;
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN |
                         AOS_APP_FLAG_NO_SWIPE | AOS_APP_FLAG_LONG_DRAG;
    app->create  = gecko_create;
    app->destroy = gecko_destroy;
    app->hide    = app_hide;
    app->back    = app_back;
    app->button  = app_button;
    return true;
}

AOS_APP_ENTRY(gecko_init);
