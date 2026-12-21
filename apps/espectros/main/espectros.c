/*
 * ESPECTROS - ghosts floating all around, caught through a window
 *
 * The screen is a window onto the space around the player: whatever the
 * watch points at is what it shows. Turn the body and move the watch to look
 * around; the ghosts float on a sphere at different angles and distances.
 * The reticle in the middle catches them: in easy, a ghost in it locks on
 * and a touch anywhere catches it; in normal, holding it centred for a
 * second charges the reticle and swallows it. An arrow on the rim points to
 * the ghost nearest to where you look, behind you too, and a hum rises as
 * the reticle nears it.
 *
 * Where the watch points: the gyroscope and the accelerometer through a
 * Mahony filter (es_orient). There is no compass, so the heading drifts: it
 * is recentred at the start of every round and wave, and by the button.
 *
 * The frame does not go through LVGL (the Turbo recipe, APP-GUIDE 6.8): a
 * worker on core 0 steps the game and draws into three PSRAM buffers in the
 * panel's byte order, at 30 frames a second at most, and an 8 ms LVGL timer
 * pushes the newest with aos_hal_display_blit(). The same timer reads the
 * IMU, which needs the samples more often than the frames.
 *
 * In the simulator, which has no gyroscope, the arrow keys turn the view
 * (an SDL event filter of the app's own, while playing).
 *
 * Files: es_orient (the filter), es_game (ghosts, rounds, catching),
 * es_draw (the picture), es_audio (the hum and the effects).
 */
#include "es_audio.h"
#include "es_draw.h"
#include "es_game.h"
#include "es_orient.h"

#include "aos_app.h"
#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef AOS_SIM
#include <SDL2/SDL.h>
#endif

#define TICK_MS       8
#define FRAME_MS      33                /* the cap: 30 frames a second */
#define NFB           3
#define WORKER_STACK  6144
#define PAUSE_X       184
#define PAUSE_Y       40
#define PAUSE_R       36

enum { FB_FREE, FB_READY, FB_SHOWN, FB_DRAWING };
enum { ST_LOADING, ST_MENU, ST_HELP, ST_PLAY, ST_PAUSE, ST_OVER };
enum { CMD_NONE, CMD_NEW, CMD_PREVIEW, CMD_CLEAN };
enum { SEG_KIND, SEG_MODE, SEG_DIFF, SEG_HUM, SEG_N };

typedef struct {
    aos_app_t *self;
    lv_obj_t  *root;
    lv_obj_t  *canvas;
    uint16_t  *cv;
    uint16_t  *fb[NFB];
    volatile uint8_t  fb_state[NFB];
    volatile uint32_t fb_seq[NFB];
    uint32_t   seq;
    int        shown;
    lv_timer_t *timer;

    es_game_t *game;
    es_art_t  *art;
    es_orient_t orient;                 /* LVGL's side */
    uint32_t   imu_ms;

    /* the camera, handed to the worker under a sequence number */
    volatile uint32_t view_seq;
    es_view_t  view_x;
    volatile uint32_t taps, recenters;
    volatile bool finger;

    /* the worker's side */
    volatile bool baked, bake_ok;
    volatile int  cmd;
    volatile bool preview_ready;
    volatile bool playing;
    volatile uint32_t w_frames, w_ms;
    uint64_t   w_last, w_frame_t, w_t0;
    /* what it tells the interface */
    volatile float h_close;
    volatile bool  h_held;
    volatile float n_x, n_y, n_z;       /* the nearest ghost's direction */
    volatile int   n_lock, n_type;      /* easy: what is locked, for the autopilot */

    uint32_t   ev_tail;

    /* settings and records */
    int        kind, mode, diff;
    bool       hum;
    int        best[2][2][2];
    bool       new_best;

    /* panels */
    int        state;
    lv_obj_t  *p_load, *p_menu, *p_help, *p_pause, *p_over;
    lv_obj_t  *seg[SEG_N][2];
    lv_obj_t  *l_best;
    lv_obj_t  *l_over_title, *l_over_score, *l_over_detail, *l_over_best;
    lv_obj_t  *touch;
    bool       want_exit, leaving, closing;

    /* development */
    bool       autoplay;
    float      auto_until;                  /* >1: the autopilot gives up after that many seconds */
    uint32_t   auto_lock_ms;
    int        auto_last_lock;
    bool       autostart;
    int        first;                       /* ESPECTROS_LEVEL: start there */
    float      freeze_at, played;           /* ESPECTROS_FREEZE: stop the game there */
    volatile bool frozen;
#ifdef AOS_SIM
    float      sim_yaw, sim_pitch, sim_drift;
#endif

    uint64_t   fps_t0;
    uint32_t   fps_f0, fps_blits, fps_ms0;
} app_t;

/* --------------------------------------------------------------------------
 * The simulator's keys
 * -------------------------------------------------------------------------- */

#ifdef AOS_SIM
static app_t          *s_app;
static volatile int    s_keys;
static SDL_EventFilter s_prev_filter;
static void           *s_prev_ud;
static bool            s_filter_on;

/* the arrows turn the view while playing; anything else goes on as usual */
static int key_filter(void *ud, SDL_Event *e)
{
    (void)ud;
    if (s_app && s_app->state == ST_PLAY && (e->type == SDL_KEYDOWN || e->type == SDL_KEYUP)) {
        SDL_Keycode k = e->key.keysym.sym;
        int bit = k == SDLK_LEFT ? 1 : k == SDLK_RIGHT ? 2 : k == SDLK_UP ? 4 : k == SDLK_DOWN ? 8 : 0;
        if (bit) {
            if (e->type == SDL_KEYDOWN) s_keys |= bit;
            else s_keys &= ~bit;
            return 0;
        }
    }
    return s_prev_filter ? s_prev_filter(s_prev_ud, e) : 1;
}

static void keys_on(app_t *a)
{
    s_app = a;
    s_keys = 0;
    if (!s_filter_on) {
        if (!SDL_GetEventFilter(&s_prev_filter, &s_prev_ud)) s_prev_filter = NULL;
        SDL_SetEventFilter(key_filter, NULL);
        s_filter_on = true;
    }
}

static void keys_off(void)
{
    if (s_filter_on) SDL_SetEventFilter(s_prev_filter, s_prev_ud);
    s_filter_on = false;
    s_app = NULL;
}
#endif

/* --------------------------------------------------------------------------
 * The worker
 * -------------------------------------------------------------------------- */

static void view_publish(app_t *a, const es_view_t *v)
{
    a->view_seq++;
    __sync_synchronize();
    a->view_x = *v;
    __sync_synchronize();
    a->view_seq++;
}

static void view_read(app_t *a, es_view_t *v)
{
    for (int tries = 0; tries < 50; tries++) {
        uint32_t s1 = a->view_seq;
        __sync_synchronize();
        *v = a->view_x;
        __sync_synchronize();
        if (s1 == a->view_seq && !(s1 & 1)) return;
        aos_hal_worker_sleep(0);
    }
}

/* a view for the menu's picture: ahead, a little up */
static void fixed_view(es_view_t *v)
{
    v->d = es_dir(0, 8 * ES_DEG);
    v->u = es_dir(0, 98 * ES_DEG);
    v->r = es_cross(v->d, v->u);
    v->rate = 0;
}

static int take_free(app_t *a)
{
    for (int i = 0; i < NFB; i++)
        if (a->fb_state[i] == FB_FREE) {
            a->fb_state[i] = FB_DRAWING;
            return i;
        }
    return -1;
}

static void ready(app_t *a, int i)
{
    a->fb_seq[i] = ++a->seq;
    a->fb_state[i] = FB_READY;
}

static void play_frame(app_t *a)
{
    uint64_t now = aos_hal_uptime_ms();
    if (now - a->w_frame_t < FRAME_MS) {
        aos_hal_worker_sleep(1);
        return;
    }
    int i = take_free(a);
    if (i < 0) {
        aos_hal_worker_sleep(1);
        return;
    }
    a->w_frame_t = now;
    float dt = (float)(uint32_t)(now - a->w_last) / 1000.0f;
    a->w_last = now;
    if (dt > 0.1f) dt = 0.1f;

    es_input_t in;
    view_read(a, &in.view);
    in.taps = a->taps;
    in.finger = a->finger;
    in.recenters = a->recenters;
    es_game_t *g = a->game;
    a->played += dt;
    if (a->freeze_at > 0 && a->played >= a->freeze_at) a->frozen = true;
    if (a->autoplay && a->auto_until > 1.0f && a->played >= a->auto_until) {
        a->autoplay = false;
        a->finger = false;
    }
    if (!a->frozen) es_game_step(g, &in, dt);

    /* for the hum and the autopilot */
    a->h_close = g->nearest >= 0 ? 1.0f - g->nearest_ang / ES_PI : 0.0f;
    a->h_held = g->diff == ES_DIFF_EASY ? g->lock >= 0 : g->target >= 0;
    if (g->nearest >= 0) {
        a->n_x = g->g[g->nearest].dir.x;
        a->n_y = g->g[g->nearest].dir.y;
        a->n_z = g->g[g->nearest].dir.z;
    }
    a->n_lock = g->lock;
    a->n_type = g->lock >= 0 ? g->g[g->lock].type : -1;

    es_frame_opts_t o = { .time = (float)(uint32_t)(now - a->w_t0) / 1000.0f, .hud = true, .reticle = true };
    es_render(a->art, g, &in.view, &o, a->fb[i]);
    a->w_ms += (uint32_t)(aos_hal_uptime_ms() - now);
    ready(a, i);
    a->w_frames++;
    aos_hal_worker_sleep(1);
}

static void worker_fn(void *arg)
{
    app_t *a = (app_t *)arg;
    if (!a->baked) {
        uint64_t t0 = aos_hal_uptime_ms();
        a->bake_ok = es_art_bake(a->art);
        aos_hal_log("espectros", "sky baked in %u ms", (unsigned)(aos_hal_uptime_ms() - t0));
        a->baked = true;
    }
    a->w_t0 = aos_hal_uptime_ms();
    while (!aos_hal_worker_should_stop()) {
        if (a->cmd == CMD_NEW) {
            es_game_new(a->game, a->kind, a->mode, a->diff, a->first,
                        a->freeze_at > 0 ? 12345u : (uint32_t)aos_hal_uptime_ms() * 2654435761u | 1u);
            a->played = 0;
            a->w_last = a->w_frame_t = aos_hal_uptime_ms();
            a->cmd = CMD_NONE;
            continue;
        }
        if (a->cmd == CMD_PREVIEW) {
            int i = take_free(a);
            if (i < 0) {
                aos_hal_worker_sleep(2);
                continue;
            }
            es_view_t v;
            fixed_view(&v);
            es_game_demo(a->game, &v);
            es_frame_opts_t o = { .time = 1.0f, .hud = false, .reticle = true };
            es_render(a->art, a->game, &v, &o, a->fb[i]);
            ready(a, i);
            a->cmd = CMD_NONE;
            a->preview_ready = true;
            continue;
        }
        if (a->cmd == CMD_CLEAN) {
            /* the last moment again, without the counters: behind a panel */
            int i = take_free(a);
            if (i < 0) {
                aos_hal_worker_sleep(2);
                continue;
            }
            es_view_t v;
            view_read(a, &v);
            es_frame_opts_t o = { .time = 1.0f, .hud = false, .reticle = false };
            es_render(a->art, a->game, &v, &o, a->fb[i]);
            ready(a, i);
            a->cmd = CMD_NONE;
            a->preview_ready = true;
            continue;
        }
        if (!a->playing || !a->bake_ok) {
            a->w_last = aos_hal_uptime_ms();
            aos_hal_worker_sleep(10);
            continue;
        }
        play_frame(a);
    }
}

/* --------------------------------------------------------------------------
 * Frames to the screen
 * -------------------------------------------------------------------------- */

static void canvas_show(app_t *a, int i)
{
    const uint8_t *s = (const uint8_t *)a->fb[i];
    uint8_t *d = (uint8_t *)a->cv;
    for (int k = 0; k < ES_W * ES_H * 2; k += 2) {
        d[k] = s[k + 1];
        d[k + 1] = s[k];
    }
    lv_obj_invalidate(a->canvas);
}

static int newest_ready(app_t *a)
{
    int best = -1;
    uint32_t bs = 0;
    for (int i = 0; i < NFB; i++)
        if (a->fb_state[i] == FB_READY && (best < 0 || a->fb_seq[i] > bs)) {
            best = i;
            bs = a->fb_seq[i];
        }
    return best;
}

static void push_frame(app_t *a)
{
    int best = newest_ready(a);
    if (best < 0) return;
    for (int i = 0; i < NFB; i++)
        if (i != best && a->fb_state[i] == FB_READY) a->fb_state[i] = FB_FREE;
    if (!aos_hal_display_blit(0, 0, ES_W, ES_H, a->fb[best])) canvas_show(a, best);
    if (a->shown >= 0 && a->shown != best) a->fb_state[a->shown] = FB_FREE;
    a->fb_state[best] = FB_SHOWN;
    a->shown = best;
    a->fps_blits++;
}

/* --------------------------------------------------------------------------
 * Records and settings: the app's preferences
 * -------------------------------------------------------------------------- */

static int32_t pref(const char *key, int32_t def)
{
    int32_t v;
    return aos_hal_pref_get_i32(key, &v) ? v : def;
}

static void best_key(char *out, size_t n, int k, int m, int d)
{
    snprintf(out, n, "esp_best_%c%c%c", k ? 'e' : 'l', m ? 's' : 'p', d ? 'n' : 'f');
}

static void load(app_t *a)
{
    a->kind = pref("esp_kind", 0) ? ES_KIND_ENDLESS : ES_KIND_LEVELS;
    a->mode = pref("esp_mode", 0) ? ES_MODE_SEAT : ES_MODE_STAND;
    a->diff = pref("esp_diff", 0) ? ES_DIFF_NORMAL : ES_DIFF_EASY;
    a->hum = pref("esp_hum", 1) != 0;
    for (int k = 0; k < 2; k++)
        for (int m = 0; m < 2; m++)
            for (int d = 0; d < 2; d++) {
                char key[24];
                best_key(key, sizeof key, k, m, d);
                a->best[k][m][d] = pref(key, 0);
            }
}

static void save_settings(app_t *a)
{
    aos_hal_pref_set_i32("esp_kind", a->kind);
    aos_hal_pref_set_i32("esp_mode", a->mode);
    aos_hal_pref_set_i32("esp_diff", a->diff);
    aos_hal_pref_set_i32("esp_hum", a->hum ? 1 : 0);
}

/* --------------------------------------------------------------------------
 * Text into masks: LVGL renders a string once, the frame bakes it in
 * -------------------------------------------------------------------------- */

static bool text_mask(es_mask_t *m, const char *txt, const lv_font_t *font)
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
    m->a = (uint8_t *)es_malloc((size_t)w * h);
    if (m->a) {
        m->w = (int16_t)w;
        m->h = (int16_t)h;
        for (int y = 0; y < h; y++) memcpy(m->a + (size_t)y * w, db->data + (size_t)y * db->header.stride, (size_t)w);
    }
    lv_obj_delete(c);
    lv_draw_buf_destroy(db);
    return m->a != NULL;
}

/* the biggest font, from 'first', that fits in max_w */
static void text_fit(es_mask_t *m, const char *txt, int max_w, int first)
{
    const lv_font_t *fonts[] = { &aos_montserrat_36, &aos_montserrat_28, &aos_montserrat_20, &aos_montserrat_16,
                                 &aos_montserrat_14 };
    for (int i = first; i < 5; i++) {
        lv_point_t sz;
        lv_text_get_size(&sz, txt, fonts[i], 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        if (sz.x + 2 <= max_w || i == 4) {
            text_mask(m, txt, fonts[i]);
            return;
        }
    }
}

static void masks_build(app_t *a)
{
    es_art_t *art = a->art;
    for (int i = 0; i < 10; i++) {
        char s[2] = { (char)('0' + i), 0 };
        text_mask(&art->d20[i], s, &aos_montserrat_20);
        text_mask(&art->d36[i], s, &aos_montserrat_36);
    }
    text_mask(&art->colon20, ":", &aos_montserrat_20);
    text_mask(&art->slash20, "/", &aos_montserrat_20);
    text_mask(&art->plus36, "+", &aos_montserrat_36);
    text_fit(&art->word[W_LEVEL], _("Nivel"), 260, 0);
    text_fit(&art->word[W_WAVE], _("Oleada"), 260, 0);
    text_fit(&art->word[W_CATCH], _("Atrapá"), 260, 2);
    static const char *const BANNERS[BN_N] = {
        [BN_BIG] = N_("¡El grande!"),
        [BN_CLEAR] = N_("¡Nivel superado!"),
        [BN_TIMEUP] = N_("¡Se acabó el tiempo!"),
        [BN_TOOMANY] = N_("Se escaparon demasiados"),
    };
    for (int i = 0; i < BN_N; i++)
        if (BANNERS[i]) text_fit(&art->banner[i], _(BANNERS[i]), 340, 0);
    static const char *const HINTS[HN_N] = {
        [HN_LOOK] = N_("Mirá alrededor: girá y mové el reloj"),
        [HN_TAP] = N_("¡Enganchado! Tocá la pantalla"),
        [HN_HOLD] = N_("Sostenelo en la mira"),
        [HN_FINGER] = N_("Dejá el dedo apoyado"),
        [HN_STILL] = N_("Quedate quieto"),
        [HN_SHY] = N_("¡Es tímido! Seguilo hasta que se canse"),
        [HN_RECENTER] = N_("Recentrado"),
        [HN_ESCAPED] = N_("¡Se escapó!"),
    };
    for (int i = 0; i < HN_N; i++)
        if (HINTS[i]) text_fit(&art->hint[i], _(HINTS[i]), 330, 2);
}

/* --------------------------------------------------------------------------
 * Panels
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
    lv_obj_set_style_bg_color(p, lv_color_hex(0x02030A), 0);
    lv_obj_set_style_bg_opa(p, (lv_opa_t)dim, 0);
    return p;
}

static lv_obj_t *label(lv_obj_t *parent, const char *text, const lv_font_t *font, uint32_t color, int y, int w)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_pos(l, (AOS_SCREEN_W - w) / 2, y);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

static lv_obj_t *button_at(lv_obj_t *parent, const char *text, int x, int y, int w, int h, uint32_t accent,
                           lv_event_cb_t cb, void *data)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, w, h);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_style_radius(b, h / 2, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x0C1022), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(accent), LV_STATE_PRESSED);
    lv_obj_set_style_border_color(b, lv_color_hex(accent), 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, data);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, aos_font_body, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(0xFFFFFF), 0);
    lv_obj_center(l);
    return b;
}

static lv_obj_t *button(lv_obj_t *parent, const char *text, int y, int w, uint32_t accent, lv_event_cb_t cb, void *data)
{
    return button_at(parent, text, (AOS_SCREEN_W - w) / 2, y, w, 52, accent, cb, data);
}

/* -------------------------------------------------------------------------- */

static void show_only(app_t *a, lv_obj_t *show)
{
    lv_obj_t *all[] = { a->p_load, a->p_menu, a->p_help, a->p_pause, a->p_over };
    for (unsigned i = 0; i < sizeof all / sizeof all[0]; i++)
        if (all[i] && all[i] != show) lv_obj_add_flag(all[i], LV_OBJ_FLAG_HIDDEN);
    if (show) {
        lv_obj_remove_flag(show, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(show);
    }
}

static void seg_paint(app_t *a)
{
    int sel[SEG_N] = { a->kind, a->mode, a->diff, a->hum ? 0 : 1 };
    for (int s = 0; s < SEG_N; s++)
        for (int k = 0; k < 2; k++) {
            lv_obj_t *b = a->seg[s][k];
            if (!b) continue;
            bool on = sel[s] == k;
            lv_obj_set_style_bg_color(b, lv_color_hex(on ? 0x1D5A78 : 0x0C1022), 0);
            lv_obj_set_style_border_color(b, lv_color_hex(on ? 0x5FE6FF : 0x24304A), 0);
            lv_obj_t *l = lv_obj_get_child(b, 0);
            if (l) lv_obj_set_style_text_color(l, lv_color_hex(on ? 0xFFFFFF : 0x7F8EA8), 0);
        }
}

static void menu_refresh(app_t *a)
{
    seg_paint(a);
    char buf[64];
    int b = a->best[a->kind][a->mode][a->diff];
    if (b > 0) snprintf(buf, sizeof buf, "%s: %d", _("Récord"), b);
    else snprintf(buf, sizeof buf, "%s", _("Sin récord todavía"));
    lv_label_set_text(a->l_best, buf);
}

static void set_state(app_t *a, int st)
{
    a->state = st;
    switch (st) {
    case ST_LOADING: show_only(a, a->p_load); break;
    case ST_MENU: menu_refresh(a); show_only(a, a->p_menu); break;
    case ST_HELP: show_only(a, a->p_help); break;
    case ST_PAUSE: show_only(a, a->p_pause); break;
    case ST_OVER: show_only(a, a->p_over); break;
    case ST_PLAY: show_only(a, NULL); break;
    default: break;
    }
}

static void freeze(app_t *a)
{
    a->playing = false;
    a->finger = false;
    if (a->shown >= 0) canvas_show(a, a->shown);
    es_audio_hum(false, 0, false);
}

static void recenter(app_t *a)
{
    es_orient_recenter(&a->orient);
    es_view_t v;
    es_orient_view(&a->orient, &v);
    view_publish(a, &v);
}

static void start_game(app_t *a)
{
    a->new_best = false;
    a->auto_last_lock = -1;
    recenter(a);
    a->cmd = CMD_NEW;
    /* the worker resets the game before the first frame: its events start at 0 */
    a->ev_tail = 0;
    set_state(a, ST_PLAY);
    a->playing = true;
    aos_hal_log("espectros", "game: %s, %s, %s | gyro bias %d.%d %d.%d %d.%d dps",
                a->kind ? "endless" : "levels", a->mode ? "seated" : "standing", a->diff ? "normal" : "easy",
                (int)a->orient.bias[0], abs((int)(a->orient.bias[0] * 10)) % 10, (int)a->orient.bias[1],
                abs((int)(a->orient.bias[1] * 10)) % 10, (int)a->orient.bias[2], abs((int)(a->orient.bias[2] * 10)) % 10);
}

static void pause_show(app_t *a)
{
    if (a->state != ST_PLAY) return;
    freeze(a);
    set_state(a, ST_PAUSE);
}

static void resume(app_t *a)
{
    set_state(a, ST_PLAY);
    a->w_last = aos_hal_uptime_ms();
    a->playing = true;
}

static void to_menu(app_t *a)
{
    a->playing = false;
    es_audio_hum(false, 0, false);
    a->cmd = CMD_PREVIEW;
    set_state(a, ST_MENU);
}

static void over_show(app_t *a)
{
    freeze(a);
    es_game_t *g = a->game;
    int *b = &a->best[a->kind][a->mode][a->diff];
    a->new_best = g->score > *b;
    if (a->new_best) {
        *b = g->score;
        char key[24];
        best_key(key, sizeof key, a->kind, a->mode, a->diff);
        aos_hal_pref_set_i32(key, g->score);
    }
    char buf[96];
    const char *title = g->banner == BN_TOOMANY ? _("Se escaparon demasiados") : _("¡Se acabó el tiempo!");
    lv_point_t sz;
    lv_text_get_size(&sz, title, aos_font_title, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    lv_obj_set_style_text_font(a->l_over_title, sz.x <= 330 ? aos_font_title : aos_font_body, 0);
    lv_label_set_text(a->l_over_title, title);
    a->preview_ready = false;
    a->cmd = CMD_CLEAN;
    snprintf(buf, sizeof buf, "%d", g->score);
    lv_label_set_text(a->l_over_score, buf);
    if (a->kind == ES_KIND_LEVELS)
        snprintf(buf, sizeof buf, "%s %d  ·  %d %s", _("Nivel"), g->level, g->caught_total, _("atrapados"));
    else
        snprintf(buf, sizeof buf, "%s %d  ·  %d %s", _("Oleada"), g->wave, g->caught_total, _("atrapados"));
    lv_label_set_text(a->l_over_detail, buf);
    if (a->new_best) {
        lv_label_set_text(a->l_over_best, _("¡Récord nuevo!"));
        lv_obj_set_style_text_color(a->l_over_best, lv_color_hex(0xFFE08A), 0);
    } else if (*b > 0) {
        snprintf(buf, sizeof buf, "%s: %d", _("Récord"), *b);
        lv_label_set_text(a->l_over_best, buf);
        lv_obj_set_style_text_color(a->l_over_best, lv_color_hex(0x8FA0B8), 0);
    } else {
        lv_label_set_text(a->l_over_best, "");
    }
    aos_hal_log("espectros", "game over: %d points, level %d, wave %d, %d caught, %d escaped", g->score, g->level,
                g->wave, g->caught_total, g->escaped);
    set_state(a, ST_OVER);
}

/* -------------------------------------------------------------------------- */

static void seg_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    if (a->closing) return;
    lv_obj_t *b = lv_event_get_target(e);
    for (int s = 0; s < SEG_N; s++)
        for (int k = 0; k < 2; k++)
            if (a->seg[s][k] == b) {
                switch (s) {
                case SEG_KIND: a->kind = k; break;
                case SEG_MODE: a->mode = k; break;
                case SEG_DIFF: a->diff = k; break;
                case SEG_HUM: a->hum = k == 0; break;
                default: break;
                }
            }
    save_settings(a);
    menu_refresh(a);
}

static void play_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    if (!a->closing) start_game(a);
}

static void help_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    if (!a->closing) set_state(a, ST_HELP);
}

static void menu_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    if (!a->closing) to_menu(a);
}

static void resume_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    if (!a->closing) resume(a);
}

static void recenter_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    if (a->closing) return;
    recenter(a);
    a->recenters++;
    es_snd(SND_RECENTER);
    resume(a);
}

static void seg_row(app_t *a, lv_obj_t *p, int s, int y, const char *t0, const char *t1)
{
    const int W = 148, H = 44, X0 = (AOS_SCREEN_W - 2 * W - 6) / 2;
    for (int k = 0; k < 2; k++) {
        a->seg[s][k] = button_at(p, k ? t1 : t0, X0 + k * (W + 6), y, W, H, 0x5FE6FF, seg_cb, a);
        lv_obj_t *l = lv_obj_get_child(a->seg[s][k], 0);
        lv_obj_set_style_text_font(l, aos_font_body, 0);
    }
}

static void build_panels(app_t *a, lv_obj_t *root)
{
    a->p_load = panel(root, 255);
    label(a->p_load, _("Espectros"), aos_font_title, 0xA8F0FF, 170, 320);
    label(a->p_load, _("Llenando el cielo de fantasmas..."), aos_font_small, 0x8FA0B8, 220, 320);

    a->p_menu = panel(root, 150);
    label(a->p_menu, _("Espectros"), aos_font_title, 0xA8F0FF, 30, 320);
    seg_row(a, a->p_menu, SEG_KIND, 80, _("Niveles"), _("Sin fin"));
    seg_row(a, a->p_menu, SEG_MODE, 132, _("Parado"), _("Sentado"));
    seg_row(a, a->p_menu, SEG_DIFF, 184, _("Fácil"), _("Normal"));
    seg_row(a, a->p_menu, SEG_HUM, 236, _("Zumbido"), _("Silencio"));
    a->l_best = label(a->p_menu, "", aos_font_small, 0xFFE08A, 294, 320);
    button_at(a->p_menu, _("Jugar"), 54, 328, 200, 54, 0x5FE6FF, play_cb, a);
    button_at(a->p_menu, "?", 266, 328, 54, 54, 0x5FE6FF, help_cb, a);

    a->p_help = panel(root, 235);
    lv_obj_t *box = lv_obj_create(a->p_help);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, 330, 276);
    lv_obj_set_pos(box, (AOS_SCREEN_W - 330) / 2, 42);
    lv_obj_add_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(box, LV_DIR_VER);
    lv_obj_t *ht = lv_label_create(box);
    lv_obj_set_width(ht, 322);
    lv_label_set_long_mode(ht, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_font(ht, aos_font_small, 0);
    lv_obj_set_style_text_color(ht, lv_color_hex(0xD8E8F4), 0);
    lv_obj_set_style_text_line_space(ht, 3, 0);
    lv_label_set_text(ht,
        _("La pantalla es una ventana: girá el cuerpo y mové el reloj para mirar alrededor. "
          "Lo que apuntás al empezar es adelante.\n\n"
          "La flecha del borde señala el fantasma más cercano a la mira, aunque esté a tu espalda, "
          "y el zumbido sube cuando te acercás.\n\n"
          "Fácil: con un fantasma en la mira, se engancha; tocá la pantalla en cualquier lado.\n"
          "Normal: sostenelo en la mira hasta que se cargue.\n\n"
          "Tímido: se aleja si lo apuntás; seguilo hasta que se canse. Parpadeante: atrapalo cuando se ve. "
          "Violeta: solo aparece si te quedás quieto. El grande, al final de cada nivel, pide sostenerlo más.\n\n"
          "Sentado: los fantasmas quedan adelante y a los costados.\n\n"
          "El botón recentra la vista; apretado largo, pausa."));
    lv_obj_remove_flag(ht, LV_OBJ_FLAG_CLICKABLE);
    button(a->p_help, _("Volver"), 330, 200, 0x5FE6FF, menu_cb, a);

    a->p_pause = panel(root, 180);
    label(a->p_pause, _("Pausa"), aos_font_title, 0xA8F0FF, 90, 320);
    button(a->p_pause, _("Seguir"), 160, 220, 0x5FE6FF, resume_cb, a);
    button(a->p_pause, _("Recentrar"), 224, 220, 0x5FE6FF, recenter_cb, a);
    button(a->p_pause, _("Menú"), 288, 220, 0x5FE6FF, menu_cb, a);

    a->p_over = panel(root, 190);
    a->l_over_title = label(a->p_over, "", aos_font_title, 0xFF9A8A, 50, 340);
    a->l_over_score = label(a->p_over, "", &aos_montserrat_48, 0xFFFFFF, 112, 330);
    label(a->p_over, _("puntos"), aos_font_small, 0x8FA0B8, 168, 330);
    a->l_over_detail = label(a->p_over, "", aos_font_body, 0xA8F0FF, 202, 340);
    a->l_over_best = label(a->p_over, "", aos_font_body, 0xFFE08A, 236, 330);
    button(a->p_over, _("Otra vez"), 272, 220, 0x5FE6FF, play_cb, a);
    button(a->p_over, _("Menú"), 334, 220, 0x5FE6FF, menu_cb, a);
}

/* --------------------------------------------------------------------------
 * The finger
 * -------------------------------------------------------------------------- */

static void touch_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    if (a->closing || a->state != ST_PLAY) return;
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        lv_point_t p;
        lv_indev_get_point(lv_indev_active(), &p);
        int dx = p.x - PAUSE_X, dy = p.y - PAUSE_Y;
        if (dx * dx + dy * dy < PAUSE_R * PAUSE_R) {
            pause_show(a);
            return;
        }
        a->finger = true;
        a->taps++;
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        a->finger = false;
    }
}

/* --------------------------------------------------------------------------
 * The IMU
 * -------------------------------------------------------------------------- */

#ifdef AOS_SIM
/* no gyroscope here: a watch turned by the arrow keys (or the autopilot),
 * and the sensor's readings made from how it turns, so the same filter runs */
static void sim_imu(app_t *a, float dt, float acc[3], float gyro[3])
{
    float yr = 0, pr = 0;
    int k = s_keys;
    if (k & 1) yr -= 80.0f;
    if (k & 2) yr += 80.0f;
    if (k & 4) pr += 50.0f;
    if (k & 8) pr -= 50.0f;
    if (a->frozen) yr = pr = 0;
    else if (a->autoplay && a->state == ST_PLAY && a->game->state == GM_PLAY && a->game->nearest >= 0) {
        es_view_t v;
        es_orient_view(&a->orient, &v);
        es_v3 n = es_v3_make(a->n_x, a->n_y, a->n_z);
        float x = es_dot(n, v.r), y = es_dot(n, v.u), z = es_dot(n, v.d);
        float ey = atan2f(x, z) / ES_DEG, ep = atan2f(y, sqrtf(x * x + z * z)) / ES_DEG;
        if (fabsf(ey) > 1.2f) yr = es_clampf(ey * 4.0f, -110, 110);
        if (fabsf(ep) > 1.2f) pr = es_clampf(ep * 4.0f, -80, 80);
    }
    a->sim_yaw += yr * dt;
    a->sim_pitch = es_clampf(a->sim_pitch + pr * dt, -80, 80);
    es_v3 D = es_dir(a->sim_yaw * ES_DEG, a->sim_pitch * ES_DEG);
    es_v3 U = es_dir(a->sim_yaw * ES_DEG, (a->sim_pitch + 90.0f) * ES_DEG);
    es_v3 R = es_cross(D, U);
    acc[0] = U.z;
    acc[1] = R.z;
    acc[2] = D.z;
    es_v3 w = es_add(es_scale(es_v3_make(0, 0, -1), yr), es_scale(R, pr)); /* dps, in the world */
    gyro[0] = es_dot(w, U) + a->sim_drift;
    gyro[1] = es_dot(w, R);
    gyro[2] = es_dot(w, D);
}
#endif

static void imu_tick(app_t *a)
{
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    float dt = a->imu_ms ? (float)(now - a->imu_ms) / 1000.0f : 0.0f;
    a->imu_ms = now;
    float acc[3], gyro[3];
#ifdef AOS_SIM
    sim_imu(a, dt, acc, gyro);
#else
    aos_imu_t m;
    if (!aos_hal_imu_read(&m)) return;
    acc[0] = m.ax;
    acc[1] = m.ay;
    acc[2] = m.az;
    gyro[0] = m.gx;
    gyro[1] = m.gy;
    gyro[2] = m.gz;
#endif
    es_orient_update(&a->orient, acc, gyro, dt);
    es_view_t v;
    es_orient_view(&a->orient, &v);
    view_publish(a, &v);
}

/* easy, hands-free: tap a while after the lock (the big one: keep a finger) */
static void autopilot(app_t *a, uint32_t now)
{
    if (!a->autoplay || a->diff != ES_DIFF_EASY || a->frozen) return;
    int L = a->n_lock;
    if (L < 0) {
        a->finger = false;
        a->auto_last_lock = -1;
        return;
    }
    if (L != a->auto_last_lock) {
        a->auto_last_lock = L;
        a->auto_lock_ms = now;
    }
    if (a->n_type == GT_BIG) {
        a->finger = true;
    } else if (now - a->auto_lock_ms > 300) {
        a->taps++;
        a->auto_lock_ms = now + 100000;
    }
}

/* --------------------------------------------------------------------------
 * Sound from the game
 * -------------------------------------------------------------------------- */

static void events(app_t *a)
{
    es_game_t *g = a->game;
    uint32_t head = g->ev_head;
    if (head - a->ev_tail > ES_EV_Q) a->ev_tail = head - ES_EV_Q;
    while (a->ev_tail != head) {
        int e = g->ev[a->ev_tail % ES_EV_Q];
        int arg = g->ev_arg[a->ev_tail % ES_EV_Q];
        a->ev_tail++;
        switch (e) {
        case EV_CATCH: es_snd(arg == GT_BIG ? SND_CATCH_BIG : SND_CATCH); break;
        case EV_LOCK: es_snd(SND_LOCK); break;
        case EV_MISS: es_snd(SND_MISS); break;
        case EV_ESCAPE: es_snd(SND_ESCAPE); break;
        case EV_BIG:
            es_snd(SND_BIG);
            aos_hal_log("espectros", "the big one, at %u.%u s", (unsigned)a->played, (unsigned)(a->played * 10) % 10);
            break;
        case EV_CLEAR:
            es_snd(SND_CLEAR);
            aos_hal_log("espectros", "level %d cleared at %u.%u s, %d points", g->level, (unsigned)a->played,
                        (unsigned)(a->played * 10) % 10, g->score);
            break;
        case EV_ROUND:
            recenter(a);
            es_snd(SND_ROUND);
            aos_hal_log("espectros", "round: level %d wave %d, at %u.%u s | drift corrected", g->level, g->wave,
                        (unsigned)a->played, (unsigned)(a->played * 10) % 10);
            break;
        case EV_TICK: es_snd(SND_TICK); break;
        case EV_TIMEUP: es_snd(SND_TIMEUP); break;
        default: break;
        }
    }
}

/* --------------------------------------------------------------------------
 * The timer
 * -------------------------------------------------------------------------- */

static void fps_log(app_t *a)
{
    uint64_t now = aos_hal_uptime_ms();
    if (!a->fps_t0) {
        a->fps_t0 = now;
        a->fps_f0 = a->w_frames;
        a->fps_ms0 = a->w_ms;
        a->fps_blits = 0;
        return;
    }
    uint32_t el = (uint32_t)(now - a->fps_t0);
    if (el < 5000) return;
    uint32_t fr = a->w_frames - a->fps_f0;
    uint32_t ms = a->w_ms - a->fps_ms0;
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log("espectros", "%u.%u fps drawn, %u.%u shown, %u ms a frame | internal %u B, psram %u B",
                (unsigned)(fr * 1000 / el), (unsigned)(fr * 10000 / el % 10), (unsigned)(a->fps_blits * 1000 / el),
                (unsigned)(a->fps_blits * 10000 / el % 10), (unsigned)(fr ? ms / fr : 0), (unsigned)hi, (unsigned)hp);
    a->fps_t0 = now;
    a->fps_f0 = a->w_frames;
    a->fps_ms0 = a->w_ms;
    a->fps_blits = 0;
}

static void frame(lv_timer_t *t)
{
    app_t *a = (app_t *)lv_timer_get_user_data(t);
    if (a->want_exit) {
        a->want_exit = false;
        aos_ui_back();
        return;
    }
    (void)aos_ui_take_gesture();
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    imu_tick(a);

    switch (a->state) {
    case ST_LOADING:
        if (a->baked) {
            if (!a->bake_ok) {
                aos_ui_toast(_("No hay memoria para el cielo"), 2500);
                a->leaving = true;
                a->want_exit = true;
                break;
            }
            a->cmd = CMD_PREVIEW;
            if (a->autostart) start_game(a);
            else set_state(a, ST_MENU);
        }
        break;
    case ST_MENU:
    case ST_HELP:
    case ST_OVER:
        if (a->preview_ready && a->cmd == CMD_NONE) {
            a->preview_ready = false;
            int i = newest_ready(a);
            if (i >= 0) {
                canvas_show(a, i);
                a->fb_state[i] = FB_FREE;
            }
        }
        break;
    case ST_PLAY: {
        if (a->cmd != CMD_NONE) break;
        autopilot(a, now);
        push_frame(a);
        events(a);
        es_game_t *g = a->game;
        es_audio_hum(a->hum && g->state == GM_PLAY, a->h_close, a->h_held);
        fps_log(a);
        if (g->state == GM_OVER) {
            if (a->autoplay) start_game(a);
            else over_show(a);
        }
        break;
    }
    default:
        break;
    }
    es_audio_tick();
}

/* --------------------------------------------------------------------------
 * Life cycle
 * -------------------------------------------------------------------------- */

static bool app_back(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a || a->leaving) return false;
    switch (a->state) {
    case ST_PLAY: pause_show(a); return true;
    case ST_PAUSE: resume(a); return true;
    case ST_HELP: set_state(a, ST_MENU); return true;
    case ST_OVER: to_menu(a); return true;
    default: return false;
    }
}

/* the button: a click recentres, a long press pauses */
static bool app_button(aos_app_t *self, void *inst, int action)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a) return false;
    if (a->state == ST_PLAY) {
        if (action == AOS_BUTTON_CLICK) {
            recenter(a);
            a->recenters++;
            es_snd(SND_RECENTER);
            return true;
        }
        if (action == AOS_BUTTON_LONG) {
            pause_show(a);
            return true;
        }
        return action == AOS_BUTTON_PRESS;
    }
    if (a->state == ST_PAUSE && action == AOS_BUTTON_CLICK) {
        resume(a);
        return true;
    }
    return false;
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
    a->cv = NULL;
    if (a->art) {
        es_art_free(a->art);
        free(a->art);
    }
    free(a->game);
    a->art = NULL;
    a->game = NULL;
}

static void dev_switches(app_t *a)
{
    /* ESPECTROS_AUTO=1: an autopilot aims (and taps, in easy); =<s>, for
     * s seconds of play and then it lets them go (to see the end).
     * ESPECTROS_FREEZE=<s>: the game stops after s seconds of play, with a
     * fixed seed (for pictures). ESPECTROS_LEVEL=<n>: start at level (or
     * wave) n.
     * ESPECTROS_START=<levels|endless>,<stand|seat>,<easy|normal>: no menu.
     * In the simulator, ESPECTROS_LOOK=<yaw>,<pitch> and ESPECTROS_DRIFT=<dps>
     * (a gyroscope bias, to see the drift and the recentring). */
    const char *v = getenv("ESPECTROS_AUTO");
    a->autoplay = v && v[0] && v[0] != '0';
    a->auto_until = a->autoplay ? strtof(v, NULL) : 0;
    v = getenv("ESPECTROS_LEVEL");
    if (v && v[0]) a->first = atoi(v);
    v = getenv("ESPECTROS_FREEZE");
    if (v && v[0]) a->freeze_at = strtof(v, NULL);
    v = getenv("ESPECTROS_START");
    if (v && v[0]) {
        a->autostart = true;
        a->kind = strstr(v, "endless") ? ES_KIND_ENDLESS : ES_KIND_LEVELS;
        a->mode = strstr(v, "seat") ? ES_MODE_SEAT : ES_MODE_STAND;
        a->diff = strstr(v, "normal") ? ES_DIFF_NORMAL : ES_DIFF_EASY;
    }
#ifdef AOS_SIM
    v = getenv("ESPECTROS_LOOK");
    if (v && v[0]) {
        a->sim_yaw = strtof(v, NULL);
        const char *c = strchr(v, ',');
        if (c) a->sim_pitch = strtof(c + 1, NULL);
    }
    v = getenv("ESPECTROS_DRIFT");
    if (v && v[0]) a->sim_drift = strtof(v, NULL);
#endif
}

static void *app_create(aos_app_t *self, lv_obj_t *root)
{
    app_t *a = (app_t *)lv_malloc_zeroed(sizeof(app_t));
    if (!a) return NULL;
    a->self = self;
    a->root = root;
    a->shown = -1;
    a->auto_last_lock = -1;
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log("espectros", "opening | internal %u B, psram %u B", (unsigned)hi, (unsigned)hp);

    bool ok = true;
    for (int i = 0; i < NFB; i++) {
        a->fb[i] = (uint16_t *)es_malloc((size_t)ES_W * ES_H * 2);
        if (!a->fb[i]) ok = false;
    }
    a->cv = (uint16_t *)es_calloc((size_t)ES_W * ES_H * 2);
    a->game = (es_game_t *)es_calloc(sizeof(es_game_t));
    a->art = (es_art_t *)es_calloc(sizeof(es_art_t));
    if (!ok || !a->cv || !a->game || !a->art) {
        aos_hal_log("espectros", "out of memory");
        free_all(a);
        lv_free(a);
        return NULL;
    }
    es_orient_reset(&a->orient);
    load(a);
    dev_switches(a);

    lv_obj_set_style_bg_color(root, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    a->canvas = lv_canvas_create(root);
    lv_canvas_set_buffer(a->canvas, a->cv, ES_W, ES_H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(a->canvas, 0, 0);
    lv_obj_remove_flag(a->canvas, LV_OBJ_FLAG_CLICKABLE);

    a->touch = lv_obj_create(root);
    lv_obj_remove_style_all(a->touch);
    lv_obj_set_size(a->touch, AOS_SCREEN_W, AOS_SCREEN_H);
    lv_obj_add_flag(a->touch, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(a->touch, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(a->touch, touch_cb, LV_EVENT_PRESSED, a);
    lv_obj_add_event_cb(a->touch, touch_cb, LV_EVENT_RELEASED, a);
    lv_obj_add_event_cb(a->touch, touch_cb, LV_EVENT_PRESS_LOST, a);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_GESTURE_BUBBLE);

    masks_build(a);
    build_panels(a, root);
    set_state(a, ST_LOADING);
    es_audio_open();
    aos_hal_imu_gyro_request(true);
#ifdef AOS_SIM
    keys_on(a);
#endif

    if (!aos_hal_worker_start_on("espectros", worker_fn, a, WORKER_STACK, 0, 3)) {
        aos_hal_log("espectros", "no worker");
        aos_hal_imu_gyro_request(false);
        es_audio_close();
#ifdef AOS_SIM
        keys_off();
#endif
        lv_obj_clean(root);
        free_all(a);
        lv_free(a);
        return NULL;
    }
    a->timer = lv_timer_create(frame, TICK_MS, a);
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log("espectros", "ready | internal %u B, psram %u B", (unsigned)hi, (unsigned)hp);
    return a;
}

static void app_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a) return;
    a->closing = true;
    a->playing = false;
    if (a->timer) lv_timer_delete(a->timer);
    aos_hal_worker_stop();
    es_audio_close();
    aos_hal_imu_gyro_request(false);
#ifdef AOS_SIM
    keys_off();
#endif
    if (a->root) lv_obj_clean(a->root);
    free_all(a);
    lv_free(a);
}

/* The launcher icon: a ghost in the reticle. */
static const uint8_t ESPECTROS_ICON[] = {
    AIC_HEADER,
    AIC_RING(84, 3, AIC_C_LIT(0x5FE6FF), 200),
    AIC_RECT(AIC_CENTER, 0, -43, 3, 10, 0, AIC_C_LIT(0x5FE6FF), 220),
    AIC_RECT(AIC_CENTER, 0, 43, 3, 10, 0, AIC_C_LIT(0x5FE6FF), 220),
    AIC_RECT(AIC_CENTER, -43, 0, 10, 3, 0, AIC_C_LIT(0x5FE6FF), 220),
    AIC_RECT(AIC_CENTER, 43, 0, 10, 3, 0, AIC_C_LIT(0x5FE6FF), 220),
    AIC_RECT(AIC_CENTER, 0, -6, 40, 44, 20, AIC_C_LIT(0xB8F6FF), 255),     /* the body, round on top */
    AIC_RECT(AIC_CENTER, 0, 8, 40, 20, 0, AIC_C_LIT(0xB8F6FF), 255),      /* square below */
    AIC_RECT(AIC_CENTER, -13, 18, 14, 14, AIC_CIRCLE, AIC_C_LIT(0xB8F6FF), 255),  /* the hem */
    AIC_RECT(AIC_CENTER, 0, 18, 14, 14, AIC_CIRCLE, AIC_C_LIT(0xB8F6FF), 255),
    AIC_RECT(AIC_CENTER, 13, 18, 14, 14, AIC_CIRCLE, AIC_C_LIT(0xB8F6FF), 255),
    AIC_RECT(AIC_CENTER, -8, -10, 8, 11, AIC_CIRCLE, AIC_C_LIT(0x1A0E3A), 255),   /* eyes */
    AIC_RECT(AIC_CENTER, 8, -10, 8, 11, AIC_CIRCLE, AIC_C_LIT(0x1A0E3A), 255),
    AIC_RECT(AIC_CENTER, 0, 4, 7, 7, AIC_CIRCLE, AIC_C_LIT(0x1A0E3A), 255),       /* "oooh" */
    AIC_END
};

static bool app_init(aos_app_t *app)
{
    app->desc.id       = "demo.espectros";
    app->desc.name     = "Espectros";
    app->desc.icon     = LV_SYMBOL_EYE_OPEN;
    app->desc.icon_vec = AOS_ICON_NONE;
    aos_icon_set_ops(app, ESPECTROS_ICON, sizeof ESPECTROS_ICON);
    app->desc.color_a  = 0x3A1A78;
    app->desc.color_b  = 0x0A0820;
    app->desc.order    = 178;
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN | AOS_APP_FLAG_NO_SWIPE;

    app->create  = app_create;
    app->destroy = app_destroy;
    app->hide    = app_hide;
    app->back    = app_back;
    app->button  = app_button;
    return true;
}

AOS_APP_ENTRY(app_init);
