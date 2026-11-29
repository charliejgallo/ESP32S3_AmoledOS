/*
 * FLIPPER - a 2D pinball, upright like the screen
 *
 * The table is a screen and a half tall and the camera follows the ball.
 * The left half of the screen is the left flipper and the right half the
 * right one, both at once with two fingers (aos_touch_points). A ball on
 * the plunger is launched by dragging down in the lane, on the right edge:
 * how far is how hard. Shoving the watch nudges the table (the IMU), and
 * shoving it too much is TILT.
 *
 * The frame does not go through LVGL (the Turbo recipe, APP-GUIDE 6.8): a
 * worker on core 0 steps the physics and draws into three PSRAM buffers in
 * the panel's byte order, and an 8 ms LVGL timer pushes the newest with
 * aos_hal_display_blit(). LVGL only draws the panels (menu, pause, the end)
 * over a copy of the last frame in a canvas; the simulator, which has no
 * panel, shows every frame through that canvas.
 *
 * Files: fp_table (the layout), fp_phys (the ball), fp_game (the rules),
 * fp_draw (the picture). tools/fp_harness.c plays them without LVGL.
 */
#include "fp_draw.h"

#include "aos_app.h"
#include "aos_fonts.h"
#include "aos_gesture.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TICK_MS       8
#define NFB           3
#define WORKER_STACK  6144
#define PULL_PX       90.0f     /* a drag this long is a full launch */
#define LANE_X        300       /* a touch right of this takes the plunger */

enum { FB_FREE, FB_READY, FB_SHOWN, FB_DRAWING };
enum { ST_LOADING, ST_MENU, ST_HELP, ST_PLAY, ST_PAUSE, ST_OVER };
enum { OWN_NONE, OWN_LEFT, OWN_RIGHT, OWN_PLUNGER };
enum { CMD_NONE, CMD_NEW, CMD_PREVIEW };

/* how hard a shove has to be (g of change) to nudge: off, soft, normal, hard */
static const float SHAKE_G[4] = { 99.0f, 0.32f, 0.48f, 0.70f };

typedef struct {
    aos_app_t *self;
    lv_obj_t  *root;
    lv_obj_t  *canvas;
    uint16_t  *cv;                      /* the canvas, LVGL's byte order */
    uint16_t  *fb[NFB];
    volatile uint8_t  fb_state[NFB];
    volatile uint32_t fb_seq[NFB];
    uint32_t   seq;
    int        shown;
    lv_timer_t *timer;

    fp_table_t *table;
    fp_game_t  *game;
    fp_art_t   *art;

    /* the worker's side (it writes these) */
    volatile bool baked, bake_ok;
    volatile int  cmd;
    volatile bool preview_ready;
    volatile uint32_t w_frames;
    volatile uint32_t w_ms;             /* ms spent stepping and drawing */
    float      cam;
    uint64_t   w_last;
    uint32_t   launch_seen, nudge_seen;

    /* the LVGL side (it writes these) */
    volatile bool  playing;             /* the worker steps and draws */
    volatile bool  in_flip[2];
    volatile float in_pull;
    volatile uint32_t launch_seq;
    volatile float launch_power;
    volatile uint32_t nudge_seq;
    volatile float nudge_x, nudge_y;
    volatile bool  hint;

    /* fingers */
    uint8_t    fid[2];
    uint8_t    fown[2];
    float      pull_y0[2];
    bool       multi;
    bool       lv_down;                 /* one finger through LVGL (fallback) */
    lv_point_t lv_pt;
    uint8_t    lv_id;
    uint32_t   idle_ms;                 /* a ball waiting and nobody touching */

    /* the IMU */
    float      lp_x, lp_y;
    bool       imu_init;
    int        imu_skip;
    uint32_t   nudge_ms;
    bool       imu_on;

    /* sound */
    uint32_t   snd_tail;
    uint64_t   snd_busy;
    bool       sfx;

    /* panels */
    int        state;
    lv_obj_t  *p_load, *p_menu, *p_help, *p_pause, *p_over;
    lv_obj_t  *l_best, *l_over_score, *l_over_best;
    lv_obj_t  *l_shake[2];
    lv_obj_t  *l_sfx[2];
    lv_obj_t  *touch;
    int        shake;                   /* 0..3 */
    uint32_t   best;
    uint32_t   over_ms;
    bool       want_exit;
    bool       leaving;                 /* Salir: back() lets the app go */
    bool       closing;
    bool       autoplay;
    int        test;                    /* FLIP_TEST: 1 multiball, 2 lamps */

    /* measuring */
    uint64_t   fps_t0;
    uint32_t   fps_f0, fps_blits, fps_ms0;
} app_t;

/* --------------------------------------------------------------------------
 * The worker
 * -------------------------------------------------------------------------- */

static int take_free(app_t *a)
{
    for (int i = 0; i < NFB; i++) {
        if (a->fb_state[i] == FB_FREE) {
            a->fb_state[i] = FB_DRAWING;
            return i;
        }
    }
    return -1;
}

static void draw_frame(app_t *a, int i, bool hud)
{
    fp_game_t *g = a->game;
    fp_view_t v;
    v.cam = a->cam;
    v.shake_x = v.shake_y = 0;
    if (g->shake > 0) {
        float k = g->shake / 0.14f * 5.0f;
        v.shake_x = (int)(g->shake_x * k);
        v.shake_y = (int)(g->shake_y * k);
    }
    v.hint = a->hint;
    v.hud = hud;
    fp_render(a->art, g, &v, a->fb[i]);
}

static void play_frame(app_t *a)
{
    int i = take_free(a);
    if (i < 0) {
        aos_hal_worker_sleep(1);
        return;
    }
    uint64_t now = aos_hal_uptime_ms();
    float dt = (float)(uint32_t)(now - a->w_last) / 1000.0f;
    a->w_last = now;
    if (dt > 0.05f) dt = 0.05f;
    fp_game_t *g = a->game;

    fp_input_t in;
    memset(&in, 0, sizeof in);
    if (a->autoplay) {
        static fp_input_t bot;
        fp_game_bot(g, &bot, dt);
        in = bot;
    } else {
        in.flip[0] = a->in_flip[0];
        in.flip[1] = a->in_flip[1];
        in.pull = a->in_pull;
        if (a->launch_seq != a->launch_seen) {
            a->launch_seen = a->launch_seq;
            in.launch = true;
            in.power = a->launch_power;
        }
    }
    if (a->nudge_seq != a->nudge_seen) {
        a->nudge_seen = a->nudge_seq;
        fp_game_nudge(g, a->nudge_x, a->nudge_y);
    }
    fp_game_step(g, dt, &in);

    float target = fp_cam_target(g, a->cam);
    float k = dt * 7.0f;
    if (k > 1) k = 1;
    a->cam += (target - a->cam) * k;

    draw_frame(a, i, true);
    a->w_ms += (uint32_t)(aos_hal_uptime_ms() - now);
    a->fb_seq[i] = ++a->seq;
    a->fb_state[i] = FB_READY;
    a->w_frames++;
    aos_hal_worker_sleep(1);
}

static void worker_fn(void *arg)
{
    app_t *a = (app_t *)arg;
    if (!a->baked) {
        uint64_t t0 = aos_hal_uptime_ms();
        a->bake_ok = fp_art_bake(a->art, a->table);
        aos_hal_log("flipper", "table painted in %u ms", (unsigned)(aos_hal_uptime_ms() - t0));
        a->baked = true;
    }
    while (!aos_hal_worker_should_stop()) {
        if (a->cmd == CMD_NEW) {
            fp_game_new(a->game);
            if (a->test) fp_game_cheat(a->game, a->test);
            a->cam = (float)(FP_H - FP_SCR_H);
            a->w_last = aos_hal_uptime_ms();
            a->launch_seen = a->launch_seq;
            a->nudge_seen = a->nudge_seq;
            a->cmd = CMD_NONE;
            continue;
        }
        if (a->cmd == CMD_PREVIEW) {
            /* the table behind the menu: the middle of it, no score */
            int i = take_free(a);
            if (i < 0) {
                aos_hal_worker_sleep(2);
                continue;
            }
            a->cam = 150;
            draw_frame(a, i, false);
            a->fb_seq[i] = ++a->seq;
            a->fb_state[i] = FB_READY;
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

/* the canvas shows frame i under the panels (and every frame in the
 * simulator); byte by byte, or gcc calls __bswapsi2 */
static void canvas_show(app_t *a, int i)
{
    const uint8_t *s = (const uint8_t *)a->fb[i];
    uint8_t *d = (uint8_t *)a->cv;
    for (int k = 0; k < FP_SCR_W * FP_SCR_H * 2; k += 2) {
        uint8_t hi = s[k];
        d[k] = s[k + 1];
        d[k + 1] = hi;
    }
    lv_obj_invalidate(a->canvas);
}

static int newest_ready(app_t *a)
{
    int best = -1;
    uint32_t bs = 0;
    for (int i = 0; i < NFB; i++) {
        if (a->fb_state[i] == FB_READY && (best < 0 || a->fb_seq[i] > bs)) {
            best = i;
            bs = a->fb_seq[i];
        }
    }
    return best;
}

static void push_frame(app_t *a)
{
    int best = newest_ready(a);
    if (best < 0) return;
    for (int i = 0; i < NFB; i++)
        if (i != best && a->fb_state[i] == FB_READY) a->fb_state[i] = FB_FREE;
    if (!aos_hal_display_blit(0, 0, FP_SCR_W, FP_SCR_H, a->fb[best])) canvas_show(a, best);
    if (a->shown >= 0 && a->shown != best) a->fb_state[a->shown] = FB_FREE;
    a->fb_state[best] = FB_SHOWN;
    a->shown = best;
    a->fps_blits++;
}

/* --------------------------------------------------------------------------
 * Sound
 * -------------------------------------------------------------------------- */

static void play_sound(app_t *a, int s)
{
    if (!a->sfx) return;
    uint64_t now = aos_hal_uptime_ms();
    /* the tone queue plays one after another: a bumper's chatter must not
     * pile up behind itself, so small sounds wait for silence */
    bool big = s == SND_JACKPOT || s == SND_MULTI || s == SND_DRAIN || s == SND_TILT || s == SND_EXTRA ||
               s == SND_RAMP || s == SND_WARN;
    if (!big && now < a->snd_busy) return;
    int ms = 0;
    switch (s) {
    case SND_FLIP:    aos_hal_beep(140, 14); ms = 14; break;
    case SND_BUMP:    aos_hal_beep(1568, 18); ms = 18; break;
    case SND_SLING:   aos_hal_beep(988, 16); ms = 16; break;
    case SND_DROP:    aos_hal_beep(660, 22); ms = 22; break;
    case SND_DROPS:   aos_hal_beep(660, 40); aos_hal_beep(880, 40); aos_hal_beep(1320, 60); ms = 140; break;
    case SND_LANE:    aos_hal_beep(2093, 20); ms = 20; break;
    case SND_ORBIT:   aos_hal_beep(1319, 30); aos_hal_beep(1760, 40); ms = 70; break;
    case SND_LAUNCH:  aos_hal_beep(330, 40); ms = 40; break;
    case SND_SAUCER:  aos_hal_beep(196, 60); ms = 60; break;
    case SND_KICK:    aos_hal_beep(220, 50); aos_hal_beep(440, 40); ms = 90; break;
    case SND_WALL:    aos_hal_beep(110, 10); ms = 10; break;
    case SND_TICK:    aos_hal_beep(1760, 12); ms = 12; break;
    case SND_RAMP:    aos_hal_beep(784, 50); aos_hal_beep(1047, 50); aos_hal_beep(1568, 90); ms = 190; break;
    case SND_JACKPOT: aos_hal_beep(1047, 70); aos_hal_beep(1319, 70); aos_hal_beep(1568, 70); aos_hal_beep(2093, 160); ms = 370; break;
    case SND_MULTI:   aos_hal_beep(523, 80); aos_hal_beep(659, 80); aos_hal_beep(784, 80); aos_hal_beep(1047, 200); ms = 440; break;
    case SND_EXTRA:   aos_hal_beep(1568, 60); aos_hal_beep(2093, 120); ms = 180; break;
    case SND_DRAIN:   aos_hal_beep(392, 150); aos_hal_beep(262, 300); ms = 450; break;
    case SND_TILT:    aos_hal_beep(110, 600); ms = 600; break;
    case SND_WARN:    aos_hal_beep(220, 120); ms = 120; break;
    default: break;
    }
    if (ms) a->snd_busy = now + (uint64_t)ms;
}

static void sounds(app_t *a)
{
    fp_game_t *g = a->game;
    uint32_t head = g->snd_head;
    if (head - a->snd_tail > FP_SND_Q) a->snd_tail = head - FP_SND_Q;
    while (a->snd_tail != head) {
        play_sound(a, g->snd[a->snd_tail % FP_SND_Q]);
        a->snd_tail++;
    }
}

/* --------------------------------------------------------------------------
 * Text into masks: LVGL renders a string once, the frame bakes it in
 * -------------------------------------------------------------------------- */

static bool text_mask(fp_mask_t *m, const char *txt, const lv_font_t *font)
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
    m->a = (uint8_t *)fp_malloc((size_t)w * h);
    if (m->a) {
        m->w = (int16_t)w;
        m->h = (int16_t)h;
        for (int y = 0; y < h; y++) memcpy(m->a + (size_t)y * w, db->data + (size_t)y * db->header.stride, (size_t)w);
    }
    lv_obj_delete(c);
    lv_draw_buf_destroy(db);
    return m->a != NULL;
}

/* the biggest of the fonts that fits in max_w */
static void text_fit(fp_mask_t *m, const char *txt, int max_w)
{
    const lv_font_t *fonts[] = { &aos_montserrat_28, &aos_montserrat_20, &aos_montserrat_16, &aos_montserrat_14 };
    for (int i = 0; i < 4; i++) {
        lv_point_t sz;
        lv_text_get_size(&sz, txt, fonts[i], 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        if (sz.x + 2 <= max_w || i == 3) {
            text_mask(m, txt, fonts[i]);
            return;
        }
    }
}

static void masks_build(app_t *a)
{
    fp_art_t *art = a->art;
    for (int i = 0; i < 10; i++) {
        char s[2] = { (char)('0' + i), 0 };
        text_mask(&art->dig[i], s, &aos_montserrat_28);
        text_mask(&art->sdig[i], s, &aos_montserrat_20);
        text_mask(&art->ldig[i], s, &aos_montserrat_14);
    }
    text_mask(&art->sdig[10], "x", &aos_montserrat_20);
    static const char *const MSGS[MSG_N] = {
        [MSG_NONE] = NULL,
        [MSG_MULTIBALL] = N_("¡MULTIBOLA!"),
        [MSG_JACKPOT] = N_("¡JACKPOT!"),
        [MSG_EXTRA_BALL] = N_("¡BOLA EXTRA!"),
        [MSG_EXTRA_LIT] = N_("BOLA EXTRA ENCENDIDA"),
        [MSG_LOCK_LIT] = N_("TRABA ENCENDIDA"),
        [MSG_LOCKED] = N_("BOLA TRABADA"),
        [MSG_SKILL] = N_("¡TIRO PERFECTO!"),
        [MSG_SAVED] = N_("¡SALVADA!"),
        [MSG_WARNING] = N_("¡CUIDADO!"),
        [MSG_TILT] = N_("TILT"),
        [MSG_BONUS] = N_("BONO"),
        [MSG_SHOOT_AGAIN] = N_("¡TIRÁ DE NUEVO!"),
        [MSG_MULT] = N_("MULTIPLICADOR"),
        [MSG_COMBO] = N_("¡COMBO!"),
        [MSG_KICKBACK] = N_("REBOTE LISTO"),
        [MSG_BALL] = N_("BOLA"),
        [MSG_GAME_OVER] = N_("FIN DEL JUEGO"),
    };
    for (int i = 1; i < MSG_N; i++) text_fit(&art->msg[i], _(MSGS[i]), 330);
    text_mask(&art->word[W_BALL], _("BOLA"), &aos_montserrat_16);
    /* the hint sits left of the lane */
    {
        const char *h = _("Arrastrá hacia abajo");
        lv_point_t sz;
        lv_text_get_size(&sz, h, &aos_montserrat_16, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        text_mask(&art->word[W_HINT], h, sz.x <= 250 ? &aos_montserrat_16 : &aos_montserrat_14);
    }
    /* the machine's name on the playfield: a name, not translated */
    text_mask(&art->word[W_LOGO], "FLIPPER", &aos_montserrat_28);
}

/* --------------------------------------------------------------------------
 * Panels
 * -------------------------------------------------------------------------- */

static app_t *app_of(lv_event_t *e)
{
    return (app_t *)lv_event_get_user_data(e);
}

static lv_obj_t *panel(lv_obj_t *parent, int dim)
{
    lv_obj_t *p = lv_obj_create(parent);
    lv_obj_remove_style_all(p);
    lv_obj_set_size(p, AOS_SCREEN_W, AOS_SCREEN_H);
    lv_obj_set_pos(p, 0, 0);
    lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(p, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(p, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_color(p, lv_color_hex(0x000000), 0);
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

static lv_obj_t *button(lv_obj_t *parent, const char *text, int y, int w, uint32_t accent, lv_event_cb_t cb, void *data,
                        lv_obj_t **lbl_out)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, w, 50);
    lv_obj_set_pos(b, (AOS_SCREEN_W - w) / 2, y);
    lv_obj_set_style_radius(b, 25, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x100A24), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(accent), LV_STATE_PRESSED);
    lv_obj_set_style_border_color(b, lv_color_hex(accent), 0);
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_shadow_color(b, lv_color_hex(accent), 0);
    lv_obj_set_style_shadow_width(b, 14, 0);
    lv_obj_set_style_shadow_opa(b, LV_OPA_50, 0);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, data);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, aos_font_body, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(0xFFFFFF), 0);
    lv_obj_center(l);
    if (lbl_out) *lbl_out = l;
    return b;
}

static const char *shake_name(int s)
{
    static const char *const N[4] = { N_("No"), N_("Suave"), N_("Normal"), N_("Fuerte") };
    return _(N[s & 3]);
}

static void settings_refresh(app_t *a)
{
    char buf[64];
    snprintf(buf, sizeof buf, "%s: %s", _("Sacudir"), shake_name(a->shake));
    for (int i = 0; i < 2; i++)
        if (a->l_shake[i]) lv_label_set_text(a->l_shake[i], buf);
    snprintf(buf, sizeof buf, "%s: %s", _("Sonido"), a->sfx ? _("Sí") : _("No"));
    for (int i = 0; i < 2; i++)
        if (a->l_sfx[i]) lv_label_set_text(a->l_sfx[i], buf);
}

static void prefs_save(app_t *a)
{
    aos_hal_pref_set_i32("flip_shake", a->shake);
    aos_hal_pref_set_i32("flip_sfx", a->sfx ? 1 : 0);
}

static void best_save(app_t *a)
{
    if (a->autoplay) return;
    aos_hal_pref_set_i32("flip_best", (int32_t)a->best);
}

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

static void menu_refresh(app_t *a)
{
    char buf[64];
    if (a->best) snprintf(buf, sizeof buf, "%s: %lu", _("Récord"), (unsigned long)a->best);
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

/* stop the worker drawing, and keep the last frame on the canvas under a panel */
static void freeze(app_t *a)
{
    a->playing = false;
    if (a->shown >= 0) canvas_show(a, a->shown);
}

static void release_fingers(app_t *a)
{
    a->in_flip[0] = a->in_flip[1] = false;
    a->in_pull = 0;
    a->fid[0] = a->fid[1] = 0;
    a->fown[0] = a->fown[1] = OWN_NONE;
}

static void start_game(app_t *a)
{
    release_fingers(a);
    a->snd_tail = a->game->snd_head;
    a->game->best = a->best;
    a->cmd = CMD_NEW;
    a->idle_ms = 0;
    a->imu_init = false;
    a->over_ms = 0;
    set_state(a, ST_PLAY);
    a->playing = true;
}

static void pause_show(app_t *a)
{
    if (a->state != ST_PLAY) return;
    release_fingers(a);
    freeze(a);
    set_state(a, ST_PAUSE);
}

static void resume(app_t *a)
{
    release_fingers(a);
    a->w_last = aos_hal_uptime_ms();
    set_state(a, ST_PLAY);
    a->playing = true;
}

static void play_cb(lv_event_t *e) { start_game(app_of(e)); }
static void help_cb(lv_event_t *e) { set_state(app_of(e), ST_HELP); }
static void help_back_cb(lv_event_t *e) { set_state(app_of(e), ST_MENU); }
static void resume_cb(lv_event_t *e) { resume(app_of(e)); }
static void restart_cb(lv_event_t *e) { start_game(app_of(e)); }
static void again_cb(lv_event_t *e) { start_game(app_of(e)); }

static void to_menu_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    a->playing = false;
    set_state(a, ST_MENU);
}

static void quit_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    a->playing = false;
    a->leaving = true;
    a->want_exit = true;
}

static void shake_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    a->shake = (a->shake + 1) & 3;
    a->imu_init = false;
    settings_refresh(a);
    prefs_save(a);
}

static void sfx_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    a->sfx = !a->sfx;
    settings_refresh(a);
    prefs_save(a);
}

static lv_obj_t *chip(lv_obj_t *parent, int y, lv_event_cb_t cb, void *data, lv_obj_t **lbl)
{
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, 220, 38);
    lv_obj_set_pos(c, (AOS_SCREEN_W - 220) / 2, y);
    lv_obj_set_style_radius(c, 19, 0);
    lv_obj_set_style_bg_color(c, lv_color_hex(0x1A1036), 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(c, lv_color_hex(0x3A2070), LV_STATE_PRESSED);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(c, cb, LV_EVENT_CLICKED, data);
    lv_obj_t *l = lv_label_create(c);
    lv_obj_set_style_text_font(l, aos_font_small, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(0xC8B8FF), 0);
    lv_label_set_text(l, "");
    lv_obj_center(l);
    *lbl = l;
    return c;
}

static void build_panels(app_t *a, lv_obj_t *root)
{
    a->p_load = panel(root, LV_OPA_COVER);
    label(a->p_load, _("Preparando la mesa..."), aos_font_body, 0x9D5CFF, 205, 320);

    a->p_menu = panel(root, 150);
    {
        lv_obj_t *t = label(a->p_menu, "Flipper", &aos_montserrat_48, 0xFFB8F0, 44, 340);
        lv_obj_set_style_text_letter_space(t, 2, 0);
        lv_obj_set_style_shadow_width(t, 0, 0);
        a->l_best = label(a->p_menu, "", aos_font_body, 0x22E5FF, 112, 320);
        button(a->p_menu, _("Jugar"), 160, 220, 0xFF2BD6, play_cb, a, NULL);
        button(a->p_menu, _("Cómo se juega"), 222, 220, 0x9D5CFF, help_cb, a, NULL);
        chip(a->p_menu, 290, shake_cb, a, &a->l_shake[0]);
        chip(a->p_menu, 336, sfx_cb, a, &a->l_sfx[0]);
    }

    a->p_help = panel(root, 215);
    {
        label(a->p_help, _("Cómo se juega"), aos_font_title, 0xFFB8F0, 34, 320);
        lv_obj_t *l = label(a->p_help,
                            _("Tocá a la izquierda o a la derecha: las paletas. Con dos dedos, las dos.\n"
                              "Con la bola en el lanzador, arrastrá hacia abajo en el borde derecho y soltá.\n"
                              "Sacudí el reloj para mover la mesa: si te pasás, es TILT.\n"
                              "El botón pausa."),
                            aos_font_small, 0xE0E0F0, 78, 312);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_set_style_text_line_space(l, 4, 0);
        button(a->p_help, _("Volver"), 352, 200, 0x9D5CFF, help_back_cb, a, NULL);
    }

    a->p_pause = panel(root, 170);
    {
        label(a->p_pause, _("Pausa"), aos_font_title, 0xFFB8F0, 46, 320);
        button(a->p_pause, _("Seguir"), 96, 230, 0xFF2BD6, resume_cb, a, NULL);
        button(a->p_pause, _("Empezar de nuevo"), 156, 230, 0x9D5CFF, restart_cb, a, NULL);
        button(a->p_pause, _("Salir"), 216, 230, 0x22B8FF, quit_cb, a, NULL);
        chip(a->p_pause, 286, shake_cb, a, &a->l_shake[1]);
        chip(a->p_pause, 332, sfx_cb, a, &a->l_sfx[1]);
    }

    a->p_over = panel(root, 205);
    {
        label(a->p_over, _("Fin del juego"), aos_font_title, 0xFFB8F0, 50, 320);
        a->l_over_score = label(a->p_over, "", &aos_montserrat_48, 0xFFFFFF, 98, 340);
        a->l_over_best = label(a->p_over, "", aos_font_body, 0x22E5FF, 160, 320);
        button(a->p_over, _("Otra vez"), 214, 220, 0xFF2BD6, again_cb, a, NULL);
        button(a->p_over, _("Menú"), 276, 220, 0x9D5CFF, to_menu_cb, a, NULL);
    }
    settings_refresh(a);
}

static void over_show(app_t *a)
{
    fp_game_t *g = a->game;
    freeze(a);
    char buf[64];
    snprintf(buf, sizeof buf, "%lu", (unsigned long)g->score);
    lv_label_set_text(a->l_over_score, buf);
    if (g->score > a->best) {
        a->best = g->score;
        best_save(a);
        lv_label_set_text(a->l_over_best, _("¡Récord nuevo!"));
    } else {
        snprintf(buf, sizeof buf, "%s: %lu", _("Récord"), (unsigned long)a->best);
        lv_label_set_text(a->l_over_best, buf);
    }
    set_state(a, ST_OVER);
}

/* --------------------------------------------------------------------------
 * Fingers and the IMU
 * -------------------------------------------------------------------------- */

static int claim(app_t *a, float x, float y)
{
    (void)y;
    fp_game_t *g = a->game;
    if (x >= LANE_X && fp_phys_on_plunger(&g->ph) >= 0 && g->auto_t <= 0) return OWN_PLUNGER;
    return x < AOS_SCREEN_W / 2 ? OWN_LEFT : OWN_RIGHT;
}

static void finger(app_t *a, int slot, bool down, uint8_t id, float x, float y)
{
    uint8_t nid = down ? id : 0;
    if (nid != a->fid[slot]) {
        if (a->fown[slot] == OWN_PLUNGER) {
            /* let go: launch with however far it was drawn */
            float pull = a->in_pull;
            a->in_pull = 0;
            if (pull > 0.04f) {
                a->launch_power = pull;
                a->launch_seq++;
            }
        }
        a->fown[slot] = nid ? (uint8_t)claim(a, x, y) : (uint8_t)OWN_NONE;
        a->fid[slot] = nid;
        a->pull_y0[slot] = y;
    }
    if (a->fown[slot] == OWN_PLUNGER && down) {
        float p = (y - a->pull_y0[slot]) / PULL_PX;
        a->in_pull = p < 0 ? 0 : (p > 1 ? 1 : p);
    }
}

static void read_touch(app_t *a)
{
    if (a->multi) {
        aos_touch_point_t pts[2];
        aos_touch_points(pts);
        for (int i = 0; i < 2; i++) finger(a, i, pts[i].down, pts[i].id, pts[i].x, pts[i].y);
    } else {
        finger(a, 0, a->lv_down, a->lv_id, (float)a->lv_pt.x, (float)a->lv_pt.y);
    }
    bool l = false, r = false, any = false;
    for (int i = 0; i < 2; i++) {
        if (a->fown[i] == OWN_LEFT) l = true;
        if (a->fown[i] == OWN_RIGHT) r = true;
        if (a->fown[i] != OWN_NONE) any = true;
    }
    a->in_flip[0] = l;
    a->in_flip[1] = r;
    /* a ball waiting on the plunger and nobody at it: say how */
    fp_game_t *g = a->game;
    if (fp_phys_on_plunger(&g->ph) >= 0 && g->auto_t <= 0 && !any && g->state == GS_PLAY) a->idle_ms += TICK_MS;
    else a->idle_ms = 0;
    a->hint = a->idle_ms > 1800;
}

/* one finger through LVGL, for touch chips without the multi-finger frames */
static void touch_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    if (a->closing) return;
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *in = lv_indev_active();
    if (code == LV_EVENT_PRESSED) {
        a->lv_down = true;
        a->lv_id = (uint8_t)(a->lv_id == 255 ? 1 : a->lv_id + 1);
        if (in) lv_indev_get_point(in, &a->lv_pt);
    } else if (code == LV_EVENT_PRESSING) {
        if (in) lv_indev_get_point(in, &a->lv_pt);
    } else {
        a->lv_down = false;
    }
}

static void read_imu(app_t *a)
{
    if (!a->imu_on || a->shake == 0) return;
    if (a->imu_skip > 0) {
        a->imu_skip--;
        return;
    }
    a->imu_skip = 2;                    /* every third tick: ~40 Hz */
    aos_imu_t imu;
    if (!aos_hal_imu_read(&imu)) return;
    /* HARDWARE.md: down the screen is +ax, its right is -ay */
    float sx = -imu.ay, sy = imu.ax;
    if (!a->imu_init) {
        a->lp_x = sx;
        a->lp_y = sy;
        a->imu_init = true;
        return;
    }
    float dx = sx - a->lp_x, dy = sy - a->lp_y;
    /* the slow part is how the watch is held; what is left is the shove */
    a->lp_x += dx * 0.10f;
    a->lp_y += dy * 0.10f;
    float m = sqrtf(dx * dx + dy * dy);
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (m > SHAKE_G[a->shake] && now - a->nudge_ms > 300) {
        a->nudge_ms = now;
        a->nudge_x = dx;
        a->nudge_y = dy;
        a->nudge_seq++;
        aos_hal_log("flipper", "nudge %d,%d cg", (int)(dx * 100), (int)(dy * 100));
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
    aos_hal_log("flipper", "%u.%u fps drawn, %u.%u shown, %u ms a frame | internal %u B, psram %u B",
                (unsigned)(fr * 1000 / el), (unsigned)(fr * 10000 / el % 10), (unsigned)(a->fps_blits * 1000 / el),
                (unsigned)(a->fps_blits * 10000 / el % 10), (unsigned)(fr ? ms / fr : 0), (unsigned)hi,
                (unsigned)hp);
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
    (void)aos_ui_take_gesture();        /* the chip's own swipes: not ours */

    switch (a->state) {
    case ST_LOADING:
        if (a->baked) {
            if (!a->bake_ok) {
                aos_ui_toast(_("No hay memoria para la mesa"), 2500);
                a->leaving = true;
                a->want_exit = true;
                break;
            }
            a->cmd = CMD_PREVIEW;
            if (a->autoplay) start_game(a);
            else set_state(a, ST_MENU);
        }
        break;
    case ST_MENU:
    case ST_HELP:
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
        if (!a->autoplay) read_touch(a);
        read_imu(a);
        push_frame(a);
        sounds(a);
        fps_log(a);
        fp_game_t *g = a->game;
        if (g->state == GS_OVER && a->cmd == CMD_NONE) {
            a->over_ms += TICK_MS;
            if (a->over_ms > 1600) {
                if (a->autoplay) {
                    if (g->score > a->best) a->best = g->score;
                    start_game(a);
                } else {
                    over_show(a);
                }
            }
        }
        break;
    }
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
    /* leaving: aos_ui_back() asks here first, and must be let through */
    if (!a || a->leaving) return false;
    switch (a->state) {
    case ST_PLAY: pause_show(a); return true;
    case ST_PAUSE: resume(a); return true;
    case ST_HELP:
    case ST_OVER: a->playing = false; set_state(a, ST_MENU); return true;
    default: return false;
    }
}

static bool app_button(aos_app_t *self, void *inst, int action)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a || action != AOS_BUTTON_CLICK) return false;
    /* the side button pauses and resumes; elsewhere it is the system's */
    if (a->state == ST_PLAY) {
        pause_show(a);
        return true;
    }
    if (a->state == ST_PAUSE) {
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
        fp_art_free(a->art);
        free(a->art);
    }
    if (a->game) {
        fp_game_free(a->game);
        free(a->game);
    }
    free(a->table);
    a->art = NULL;
    a->game = NULL;
    a->table = NULL;
}

static bool env_on(const char *name)
{
    const char *v = getenv(name);
    return v && v[0] && v[0] != '0';
}

static void *app_create(aos_app_t *self, lv_obj_t *root)
{
    app_t *a = (app_t *)lv_malloc_zeroed(sizeof(app_t));
    if (!a) return NULL;
    a->self = self;
    a->root = root;
    a->shown = -1;
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log("flipper", "opening | internal %u B, psram %u B", (unsigned)hi, (unsigned)hp);

    bool ok = true;
    for (int i = 0; i < NFB; i++) {
        a->fb[i] = (uint16_t *)fp_malloc((size_t)FP_SCR_W * FP_SCR_H * 2);
        if (!a->fb[i]) ok = false;
    }
    a->cv = (uint16_t *)fp_malloc((size_t)FP_SCR_W * FP_SCR_H * 2);
    a->table = (fp_table_t *)fp_malloc(sizeof(fp_table_t));
    a->game = (fp_game_t *)fp_malloc(sizeof(fp_game_t));
    a->art = (fp_art_t *)fp_malloc(sizeof(fp_art_t));
    if (a->art) memset(a->art, 0, sizeof(fp_art_t));
    if (!ok || !a->cv || !a->table || !a->game || !a->art) {
        aos_hal_log("flipper", "out of memory");
        free_all(a);
        lv_free(a);
        return NULL;
    }
    fp_table_build(a->table);
    if (!fp_game_init(a->game, a->table)) {
        free(a->game);
        a->game = NULL;
        free_all(a);
        lv_free(a);
        return NULL;
    }
    a->game->ph.rng = (uint32_t)aos_hal_uptime_ms() * 2654435761u | 1u;
    memset(a->cv, 0, (size_t)FP_SCR_W * FP_SCR_H * 2);

    int32_t v = 0;
    a->shake = aos_hal_pref_get_i32("flip_shake", &v) ? (int)(v & 3) : 2;
    a->sfx = aos_hal_pref_get_i32("flip_sfx", &v) ? v != 0 : true;
    a->best = aos_hal_pref_get_i32("flip_best", &v) && v > 0 ? (uint32_t)v : 0;
    a->multi = aos_gesture_multitouch();
#ifdef AOS_SIM
    /* in the simulator the mouse is also the tilt: every move would shove */
    a->imu_on = env_on("FLIP_IMU");
#else
    a->imu_on = true;
#endif
    /* development switches: FLIP_AUTO=1 lets the bot play (the simulator);
     * on the board, "auto" in apps/flipper_dev.txt does the same */
    a->autoplay = env_on("FLIP_AUTO");
    {
        const char *t = getenv("FLIP_TEST");
        if (t && t[0]) a->test = atoi(t);
    }
    {
        char path[96], buf[32] = "";
        snprintf(path, sizeof path, "%s/flipper_dev.txt", aos_hal_path_apps());
        FILE *f = fopen(path, "r");
        if (f) {
            size_t n = fread(buf, 1, sizeof buf - 1, f);
            buf[n] = 0;
            fclose(f);
            if (strstr(buf, "auto")) a->autoplay = true;
            aos_hal_log("flipper", "dev switches: %s", buf);
        }
    }

    lv_obj_set_style_bg_color(root, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    a->canvas = lv_canvas_create(root);
    lv_canvas_set_buffer(a->canvas, a->cv, FP_SCR_W, FP_SCR_H, LV_COLOR_FORMAT_RGB565);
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
    lv_obj_remove_flag(root, LV_OBJ_FLAG_GESTURE_BUBBLE);

    masks_build(a);
    build_panels(a, root);
    set_state(a, ST_LOADING);

    /* core 0: LVGL is pinned to core 1 and pushes the frames. Priority 3:
     * the worker is busy most of the time (APP-API, "A background task") */
    if (!aos_hal_worker_start_on("flipper", worker_fn, a, WORKER_STACK, 0, 3)) {
        aos_hal_log("flipper", "no worker");
        free_all(a);
        lv_free(a);
        return NULL;
    }
    a->timer = lv_timer_create(frame, TICK_MS, a);
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log("flipper", "ready | internal %u B, psram %u B", (unsigned)hi, (unsigned)hp);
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
    if (a->root) lv_obj_clean(a->root);
    free_all(a);
    lv_free(a);
}

/* The launcher icon: two flippers under a ball, two bumpers over them. */
static const uint8_t FLIPPER_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, -12, -24, 28, 28, AIC_CIRCLE, AIC_C_LIT(0xFF4FD8), 255),
    AIC_RECT(AIC_CENTER, -12, -24, 12, 12, AIC_CIRCLE, AIC_C_BG,            255),
    AIC_RECT(AIC_CENTER,  20, -16, 16, 16, AIC_CIRCLE, AIC_C_LIT(0x22E5FF), 255),
    AIC_RECT(AIC_CENTER,  20, -16,  6,  6, AIC_CIRCLE, AIC_C_BG,            255),
    AIC_RECT(AIC_CENTER,   0,   6, 16, 16, AIC_CIRCLE, AIC_C_TEXT,          255),
    AIC_RECT(AIC_CENTER, -21,  28, 30,  9, 4,          AIC_C_LIT(0x7FF6FF), 255),
    AIC_RECT(AIC_CENTER,  21,  28, 30,  9, 4,          AIC_C_LIT(0x7FF6FF), 255),
    AIC_RECT(AIC_CENTER, -36,  28, 12, 12, AIC_CIRCLE, AIC_C_TEXT,          255),
    AIC_RECT(AIC_CENTER,  36,  28, 12, 12, AIC_CIRCLE, AIC_C_TEXT,          255),
    AIC_END
};

static bool app_init(aos_app_t *app)
{
    app->desc.id       = "demo.flipper";
    app->desc.name     = "Flipper";
    app->desc.icon     = LV_SYMBOL_PLAY;
    app->desc.icon_vec = AOS_ICON_NONE;
    aos_icon_set_ops(app, FLIPPER_ICON, sizeof FLIPPER_ICON);
    app->desc.color_a  = 0x6A1B9A;
    app->desc.color_b  = 0x12063A;
    app->desc.order    = 175;
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN |
                         AOS_APP_FLAG_NO_SWIPE | AOS_APP_FLAG_LONG_DRAG;

    app->create  = app_create;
    app->destroy = app_destroy;
    app->hide    = app_hide;
    app->back    = app_back;
    app->button  = app_button;
    return true;
}

AOS_APP_ENTRY(app_init);
