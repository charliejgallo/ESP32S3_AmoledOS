/*
 * BOLOS - bowling, thrown with a swing of the arm
 *
 * Aim with the finger (the ball's spot across the lane, and a mark on the
 * arrows), then throw: hold the ball with the thumb, swing, and let go, as
 * a ball is let go. The IMU reads the swing: how fast (the ball's speed),
 * how straight (its angle) and how the wrist turned (the hook). With the
 * watch on the wrist, where the thumb cannot hold it, a tap on the ball
 * arms the throw and the swing itself lets go at the bottom. Or, in the
 * settings, the finger alone: drag the ball and flick it. Ten pins with
 * physics, ten frames on the sheet.
 *
 * The frame does not go through LVGL (the Turbo recipe, APP-GUIDE 6.8): a
 * worker on core 0 steps the game and draws into three PSRAM buffers in the
 * panel's byte order, and an 8 ms LVGL timer pushes the newest with
 * aos_hal_display_blit(). The same timer reads the IMU while a throw is
 * armed, the touch, and feeds the speaker.
 *
 * Files: bo_swing (the swing's reading), bo_synth (a synthetic arm, for the
 * simulator and the bench), bo_phys (ball and pins), bo_game (the sheet),
 * bo_play (a game's flow), bo_draw (the picture), bo_audio (the sound).
 */
#include "bo_audio.h"
#include "bo_draw.h"
#include "bo_play.h"
#include "bo_swing.h"
#include "bo_synth.h"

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

#define TICK_MS       8
#define NFB           3
#define WORKER_STACK  6144
#define HOLD_MS       280               /* still this long under the thumb: armed */
#define MOVE_PX       14                /* moved this far first: an aim, not a hold */
#define WRIST_MS      6000              /* the wrist's window after the tap */
#define BALL_HIT_PX   58                /* a tap this near the ball is a tap on it */
#define TOP_ZONE_Y    250               /* above: the mark on the arrows */

enum { FB_FREE, FB_READY, FB_SHOWN, FB_DRAWING };
enum { ST_LOADING, ST_MENU, ST_HELP, ST_PLAY, ST_PAUSE, ST_OVER };
enum { CMD_NONE, CMD_NEW, CMD_PREVIEW };
enum { TP_NONE, TP_DOWN, TP_HAND, TP_DRAG_BALL, TP_DRAG_TARGET, TP_FINGER };
enum { MODE_SWING, MODE_FINGER };
enum { SRC_IMU, SRC_LIVE, SRC_SCRIPT, SRC_REPLAY };

#define FPTS 48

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

    bo_play_t  *play;
    bo_art_t   *art;
    bo_swing_t *sw;
    bo_synth_t *syn;

    /* the worker's side */
    volatile bool baked, bake_ok;
    volatile int  cmd;
    volatile bool preview_ready;
    volatile uint32_t w_frames, w_ms;
    uint64_t   w_last;
    uint32_t   throw_seen;
    bool       hud_off;                 /* the menu's backdrop: no sheet */
    float      freeze_pins, freeze_msg; /* BOLOS_FREEZE: stop at a moment, for pictures */

    /* the interface's side, read by the worker */
    volatile bool  playing;
    volatile float in_aim, in_target;
    volatile uint32_t throw_seq;
    volatile float th_speed, th_angle, th_spin;
    volatile int   v_armed;
    volatile float v_arm_t, v_arm_left;
    volatile int   v_hint;
    volatile float v_hint_t;

    /* the finger */
    int        tp;
    lv_point_t tp0, tp_pt;
    uint32_t   tp_t0;
    float      tp_aim0;
    int16_t    fx[FPTS], fy[FPTS];
    uint32_t   ft[FPTS];
    int        fn;
    uint32_t   hint_ms, aim_idle_ms;

    /* the swing */
    bool       sampling;
    bool       wrist;
    uint32_t   wrist_t0, arm_t0;
    int        src;
    uint32_t   last_sample;
    /* scripted swings: BOLOS_SWING / BOLOS_AUTO, and BOLOS_REPLAY */
    bool       script_on, autoplay;
    bo_synth_params_t script;
    uint32_t   script_t0, script_wait;
    bool       script_running;
    bo_imu_s  *replay;
    int        replay_n, replay_i;
    uint32_t   replay_lift;
    bool       replay_wrist;

    /* settings and records (bolos.txt in the data folder) */
    int        mode;
    int        ball_kind;
    bool       sfx;
    bool       record, info;
    int        best, games, strikes;
    int        rec_n;

    /* sound */
    uint32_t   snd_tail, pe_tail;

    /* panels */
    int        state;
    lv_obj_t  *p_load, *p_menu, *p_help, *p_pause, *p_over;
    lv_obj_t  *l_best, *l_over_score, *l_over_best;
    lv_obj_t  *l_mode[2], *l_ball[2], *l_sfx[2];
    lv_obj_t  *touch;
    uint32_t   over_ms;
    bool       want_exit, leaving, closing;
    int        test;

    uint64_t   fps_t0;
    uint32_t   fps_f0, fps_blits, fps_ms0;
} app_t;

/* --------------------------------------------------------------------------
 * The worker
 * -------------------------------------------------------------------------- */

static int take_free(app_t *a)
{
    for (int i = 0; i < NFB; i++)
        if (a->fb_state[i] == FB_FREE) {
            a->fb_state[i] = FB_DRAWING;
            return i;
        }
    return -1;
}

static void draw_frame(app_t *a, int i)
{
    bo_view_t v;
    memset(&v, 0, sizeof v);
    bo_play_view(a->play, &v);
    v.ball_kind = a->ball_kind;
    v.no_hud = a->hud_off;
    if (a->play->state == PS_AIM && !a->hud_off) {
        v.armed = a->v_armed;
        v.arm_t = a->v_arm_t;
        v.arm_left = a->v_arm_left;
        v.hint = a->v_hint;
        v.hint_t = a->v_hint_t;
    }
    bo_render(a->art, &v, a->fb[i]);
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
    bo_play_t *g = a->play;
    if (g->state == PS_AIM) {
        g->aim_x = a->in_aim;
        g->target_x = a->in_target;
    }
    if (a->throw_seq != a->throw_seen) {
        a->throw_seen = a->throw_seq;
        bo_play_throw(g, a->th_speed, a->th_angle, a->th_spin);
    }
    bool frozen = (a->freeze_pins > 0 && g->ph.t_deck >= a->freeze_pins && g->state == PS_ROLL) ||
                  (a->freeze_msg > 0 && g->state == PS_RESULT && g->msg_t >= a->freeze_msg);
    if (!frozen) bo_play_step(g, dt);
    draw_frame(a, i);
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
        a->bake_ok = bo_art_bake(a->art);
        aos_hal_log("bolos", "lane waxed in %u ms", (unsigned)(aos_hal_uptime_ms() - t0));
        a->baked = true;
    }
    while (!aos_hal_worker_should_stop()) {
        if (a->cmd == CMD_NEW) {
            a->play->aim_x = a->in_aim;
            a->play->target_x = a->in_target;
            bo_play_new(a->play, (uint32_t)aos_hal_uptime_ms() * 2654435761u | 1u);
            if (a->test == 1) {
                /* straight to the tenth frame: strikes and nine-spares */
                for (int k = 0; k < 9; k++) {
                    if (k & 1) {
                        bo_score_add(&a->play->sc, 10, 0);
                    } else {
                        bo_score_add(&a->play->sc, 9, 0x100);
                        bo_score_add(&a->play->sc, 1, 0);
                    }
                }
            }
            if (a->test == 3) {
                /* a whole game already on the sheet: the end */
                static const int8_t R[] = { 10, 9, 1, 8, 2, 10, 10, 7, 2, 10, 9, 0, 10, 8, 2, 10, 10, 9 };
                for (unsigned k = 0; k < sizeof R && !a->play->sc.over; k++) {
                    uint16_t st = a->play->sc.standing;
                    int n = R[k];
                    uint16_t left = st;
                    for (int i = 0, c = 0; i < 10 && c < n; i++)
                        if (left & (1 << i)) {
                            left &= (uint16_t)~(1 << i);
                            c++;
                        }
                    bo_score_add(&a->play->sc, n, left);
                }
                a->play->state = PS_OVER;
            }
            a->w_last = aos_hal_uptime_ms();
            a->throw_seen = a->throw_seq;
            a->cmd = CMD_NONE;
            continue;
        }
        if (a->cmd == CMD_PREVIEW) {
            int i = take_free(a);
            if (i < 0) {
                aos_hal_worker_sleep(2);
                continue;
            }
            bo_play_new(a->play, 7);
            a->hud_off = true;
            draw_frame(a, i);
            a->hud_off = false;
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

static void canvas_show(app_t *a, int i)
{
    const uint8_t *s = (const uint8_t *)a->fb[i];
    uint8_t *d = (uint8_t *)a->cv;
    for (int k = 0; k < BO_W * BO_H * 2; k += 2) {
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
    if (!aos_hal_display_blit(0, 0, BO_W, BO_H, a->fb[best])) canvas_show(a, best);
    if (a->shown >= 0 && a->shown != best) a->fb_state[a->shown] = FB_FREE;
    a->fb_state[best] = FB_SHOWN;
    a->shown = best;
    a->fps_blits++;
}

/* --------------------------------------------------------------------------
 * Records and settings: one small file in the data folder
 * -------------------------------------------------------------------------- */

static void data_path(char *out, size_t n, const char *name)
{
    snprintf(out, n, "%.100s/%s", aos_hal_path_data(), name);
}

static void save(app_t *a)
{
    if (a->autoplay) return;
    char path[128], buf[512];
    data_path(path, sizeof path, "bolos.txt");
    const bo_swing_cfg_t *c = &a->sw->cfg;
    int n = snprintf(buf, sizeof buf,
                     "best=%d\ngames=%d\nstrikes=%d\nmode=%d\nball=%d\nsfx=%d\naim=%d\ntarget=%d\n"
                     "# the swing's thresholds, to calibrate on the watch\n"
                     "min_dps=%d\nfull_dps=%d\ndir_gain=%d\nspin_gain=%d\nlift_lag=%d\ngyro_sign=%d\n",
                     a->best, a->games, a->strikes, a->mode, a->ball_kind, a->sfx ? 1 : 0, (int)(a->in_aim * 1000.0f),
                     (int)(a->in_target * 1000.0f), (int)c->min_dps, (int)c->full_dps, (int)(c->dir_gain * 1000.0f),
                     (int)(c->spin_gain * 1000.0f), (int)c->lift_lag_ms, c->gyro_sign);
    FILE *f = fopen(path, "w");
    if (!f) return;
    fwrite(buf, 1, (size_t)n, f);
    fclose(f);
}

static void load(app_t *a)
{
    char path[128];
    data_path(path, sizeof path, "bolos.txt");
    FILE *f = fopen(path, "r");
    if (!f) return;
    char buf[768];
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    bo_swing_cfg_t *c = &a->sw->cfg;
    char *p = buf;
    while (*p) {
        char *e = strchr(p, '\n');
        if (e) *e = 0;
        char *eq = strchr(p, '=');
        if (eq && p[0] != '#') {
            *eq = 0;
            int v = atoi(eq + 1);
            if (!strcmp(p, "best")) a->best = v;
            else if (!strcmp(p, "games")) a->games = v;
            else if (!strcmp(p, "strikes")) a->strikes = v;
            else if (!strcmp(p, "mode")) a->mode = v == MODE_FINGER ? MODE_FINGER : MODE_SWING;
            else if (!strcmp(p, "ball")) a->ball_kind = v >= 0 && v < BO_BALLS ? v : 0;
            else if (!strcmp(p, "sfx")) a->sfx = v != 0;
            else if (!strcmp(p, "aim")) a->in_aim = bo_clampf((float)v / 1000.0f, -0.45f, 0.45f);
            else if (!strcmp(p, "target")) a->in_target = bo_clampf((float)v / 1000.0f, -0.5f, 0.5f);
            else if (!strcmp(p, "min_dps") && v > 10) c->min_dps = (float)v;
            else if (!strcmp(p, "full_dps") && v > 30) c->full_dps = (float)v;
            else if (!strcmp(p, "dir_gain")) c->dir_gain = (float)v / 1000.0f;
            else if (!strcmp(p, "spin_gain")) c->spin_gain = (float)v / 1000.0f;
            else if (!strcmp(p, "lift_lag")) c->lift_lag_ms = (float)v;
            else if (!strcmp(p, "gyro_sign")) c->gyro_sign = v > 0 ? 1 : (v < 0 ? -1 : 0);
        }
        if (!e) break;
        p = e + 1;
    }
}

/* every swing to the card, to replay on the Mac (bo_bench replay) */
static void record_swing(app_t *a, uint32_t lift, const bo_throw_t *t)
{
    if (!a->record) return;
    char path[128], name[32];
    snprintf(name, sizeof name, "bolos_swing_%03d.csv", a->rec_n++ % 1000);
    data_path(path, sizeof path, name);
    FILE *f = fopen(path, "w");
    if (!f) return;
    char line[160];
    int n = snprintf(line, sizeof line, "# %s\n# lift %u\n# why %d peak %d sweep %d dir %d twist %d hz %d\n",
                     a->wrist ? "wrist" : "hand", (unsigned)lift, t->why, (int)t->peak_dps, (int)t->sweep_deg,
                     (int)t->dir_deg, (int)t->twist_deg, (int)t->hz);
    fwrite(line, 1, (size_t)n, f);
    bo_swing_t *sw = a->sw;
    for (int i = 0; i < sw->count; i++) {
        const bo_imu_s *s = &sw->s[(sw->head - sw->count + i + 2 * BO_SW_N) % BO_SW_N];
        char v[6][16];
        for (int k = 0; k < 6; k++) {
            float x = k < 3 ? s->a[k] : s->g[k - 3];
            int scale = k < 3 ? 1000 : 10;
            int q = (int)(x * (float)scale + (x < 0 ? -0.5f : 0.5f));
            int aq = q < 0 ? -q : q;
            snprintf(v[k], sizeof v[k], k < 3 ? "%s%d.%03d" : "%s%d.%01d", q < 0 ? "-" : "", aq / scale, aq % scale);
        }
        n = snprintf(line, sizeof line, "%u,%s,%s,%s,%s,%s,%s\n", (unsigned)s->t, v[0], v[1], v[2], v[3], v[4], v[5]);
        fwrite(line, 1, (size_t)n, f);
    }
    fclose(f);
    aos_hal_log("bolos", "swing recorded: %s", name);
}

/* --------------------------------------------------------------------------
 * Text into masks: LVGL renders a string once, the frame bakes it in
 * -------------------------------------------------------------------------- */

static bool text_mask(bo_mask_t *m, const char *txt, const lv_font_t *font)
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
    m->a = (uint8_t *)bo_malloc((size_t)w * h);
    if (m->a) {
        m->w = (int16_t)w;
        m->h = (int16_t)h;
        for (int y = 0; y < h; y++) memcpy(m->a + (size_t)y * w, db->data + (size_t)y * db->header.stride, (size_t)w);
    }
    lv_obj_delete(c);
    lv_draw_buf_destroy(db);
    return m->a != NULL;
}

/* the biggest font that fits in max_w */
static void text_fit(bo_mask_t *m, const char *txt, int max_w, int first)
{
    const lv_font_t *fonts[] = { &aos_montserrat_48, &aos_montserrat_36, &aos_montserrat_28, &aos_montserrat_20,
                                 &aos_montserrat_16, &aos_montserrat_14 };
    for (int i = first; i < 6; i++) {
        lv_point_t sz;
        lv_text_get_size(&sz, txt, fonts[i], 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        if (sz.x + 2 <= max_w || i == 5) {
            text_mask(m, txt, fonts[i]);
            return;
        }
    }
}

static void masks_build(app_t *a)
{
    bo_art_t *art = a->art;
    for (int i = 0; i < 10; i++) {
        char s[2] = { (char)('0' + i), 0 };
        text_mask(&art->mark[i], s, &aos_montserrat_14);
        text_mask(&art->tot[i], s, &aos_montserrat_16);
        text_mask(&art->big[i], s, &aos_montserrat_48);
    }
    text_mask(&art->mark[10], "X", &aos_montserrat_14);
    text_mask(&art->mark[11], "/", &aos_montserrat_14);
    text_mask(&art->mark[12], "-", &aos_montserrat_14);
    static const char *const MSGS[BO_MSG_N] = {
        [BO_MSG_NONE] = NULL,
        [BO_MSG_STRIKE] = N_("¡STRIKE!"),
        [BO_MSG_SPARE] = N_("¡SPARE!"),
        [BO_MSG_SPLIT] = N_("SPLIT"),
        [BO_MSG_GUTTER] = N_("CANALETA"),
        [BO_MSG_DOUBLE] = N_("¡DOBLE!"),
        [BO_MSG_TURKEY] = N_("¡PAVO!"),
        [BO_MSG_PERFECT] = N_("¡JUEGO PERFECTO!"),
        [BO_MSG_COUNT] = NULL,
        [BO_MSG_MISS] = N_("NINGUNO"),
    };
    for (int i = 1; i < BO_MSG_N; i++)
        if (MSGS[i]) text_fit(&art->msg[i], _(MSGS[i]), 340, 0);
    static const char *const HINTS[BO_HINT_N] = {
        [BO_HINT_NONE] = NULL,
        [BO_HINT_HOLD] = N_("Sostené la bola, hacé el envión y soltá"),
        [BO_HINT_SWING] = N_("Atrás, adelante... ¡y soltá!"),
        [BO_HINT_WRIST] = N_("¡Ya! Envión: atrás y adelante"),
        [BO_HINT_FINGER] = N_("Arrastrá la bola hacia los pinos"),
        [BO_HINT_WEAK] = N_("Faltó envión"),
        [BO_HINT_SHORT] = N_("Eso no fue un envión"),
        [BO_HINT_NOSWING] = N_("No hubo envión"),
        [BO_HINT_TAPWRIST] = N_("En la muñeca: tocá la bola y lanzá"),
    };
    for (int i = 1; i < BO_HINT_N; i++) text_fit(&art->hint[i], _(HINTS[i]), 330, 4);
    text_mask(&art->word[BO_WORD_KMH], _("km/h"), &aos_montserrat_14);
    text_mask(&art->word[BO_WORD_PINS], _("pinos"), &aos_montserrat_20);
    text_mask(&art->word[BO_WORD_ONEPIN], _("pino"), &aos_montserrat_20);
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
    lv_obj_set_style_bg_color(p, lv_color_hex(0x05060C), 0);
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

static lv_obj_t *button(lv_obj_t *parent, const char *text, int y, int w, uint32_t accent, lv_event_cb_t cb, void *data)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, w, 50);
    lv_obj_set_pos(b, (AOS_SCREEN_W - w) / 2, y);
    lv_obj_set_style_radius(b, 25, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x1A1308), 0);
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

static lv_obj_t *chip(lv_obj_t *parent, int y, lv_event_cb_t cb, void *data, lv_obj_t **lbl)
{
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, 240, 36);
    lv_obj_set_pos(c, (AOS_SCREEN_W - 240) / 2, y);
    lv_obj_set_style_radius(c, 18, 0);
    lv_obj_set_style_bg_color(c, lv_color_hex(0x231A0C), 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(c, lv_color_hex(0x5A3E12), LV_STATE_PRESSED);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(c, cb, LV_EVENT_CLICKED, data);
    lv_obj_t *l = lv_label_create(c);
    lv_obj_set_style_text_font(l, aos_font_small, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(0xFFD9A0), 0);
    lv_label_set_text(l, "");
    lv_obj_center(l);
    *lbl = l;
    return c;
}

static const char *ball_name(int k)
{
    static const char *const N[BO_BALLS] = { N_("Azul"), N_("Rubí"), N_("Esmeralda"), N_("Ónix") };
    return _(N[k % BO_BALLS]);
}

static void settings_refresh(app_t *a)
{
    char buf[80];
    snprintf(buf, sizeof buf, "%s: %s", _("Lanzar"), a->mode == MODE_SWING ? _("con el envión") : _("con el dedo"));
    for (int i = 0; i < 2; i++)
        if (a->l_mode[i]) lv_label_set_text(a->l_mode[i], buf);
    snprintf(buf, sizeof buf, "%s: %s", _("Bola"), ball_name(a->ball_kind));
    for (int i = 0; i < 2; i++)
        if (a->l_ball[i]) lv_label_set_text(a->l_ball[i], buf);
    snprintf(buf, sizeof buf, "%s: %s", _("Sonido"), a->sfx ? _("Sí") : _("No"));
    for (int i = 0; i < 2; i++)
        if (a->l_sfx[i]) lv_label_set_text(a->l_sfx[i], buf);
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
    char buf[80];
    if (a->best) snprintf(buf, sizeof buf, "%s: %d", _("Récord"), a->best);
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
    if (a->shown >= 0) canvas_show(a, a->shown);
}

static void hint(app_t *a, int h)
{
    if (a->v_hint != h) a->v_hint_t = 0;
    a->v_hint = h;
    a->hint_ms = 0;
}

static void disarm(app_t *a)
{
    a->sampling = false;
    a->wrist = false;
    a->script_running = false;
    a->v_armed = BO_ARM_NONE;
    a->tp = TP_NONE;
    a->fn = 0;
    a->src = SRC_IMU;
}

static void idle_hint(app_t *a)
{
    hint(a, a->mode == MODE_FINGER ? BO_HINT_FINGER : BO_HINT_HOLD);
}

static void start_game(app_t *a)
{
    disarm(a);
    a->snd_tail = a->play->ph.snd_head;
    a->pe_tail = a->play->ev_head;
    a->cmd = CMD_NEW;
    a->over_ms = 0;
    a->aim_idle_ms = 0;
    a->script_wait = 0;
    idle_hint(a);
    set_state(a, ST_PLAY);
    a->playing = true;
    if (a->sfx) bo_audio_open();
}

static void pause_show(app_t *a)
{
    if (a->state != ST_PLAY) return;
    disarm(a);
    freeze(a);
    bo_audio_roll(0, false);
    set_state(a, ST_PAUSE);
}

static void resume(app_t *a)
{
    disarm(a);
    idle_hint(a);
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
    a->cmd = CMD_PREVIEW;
    set_state(a, ST_MENU);
}

static void quit_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    a->playing = false;
    a->leaving = true;
    a->want_exit = true;
}

static void mode_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    a->mode = a->mode == MODE_SWING ? MODE_FINGER : MODE_SWING;
    settings_refresh(a);
    save(a);
}

static void ball_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    a->ball_kind = (a->ball_kind + 1) % BO_BALLS;
    settings_refresh(a);
    save(a);
    if (a->state == ST_MENU) a->cmd = CMD_PREVIEW;
}

static void sfx_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    a->sfx = !a->sfx;
    bo_audio_mute(!a->sfx);
    if (a->sfx) bo_snd(BS_SPARE, 0);
    settings_refresh(a);
    save(a);
}

static void build_panels(app_t *a, lv_obj_t *root)
{
    a->p_load = panel(root, LV_OPA_COVER);
    label(a->p_load, _("Encerando la pista..."), aos_font_body, 0xFFB547, 205, 320);

    a->p_menu = panel(root, 150);
    {
        lv_obj_t *t = label(a->p_menu, _("Bolos"), &aos_montserrat_48, 0xFFE9C2, 60, 340);
        lv_obj_set_style_text_letter_space(t, 2, 0);
        a->l_best = label(a->p_menu, "", aos_font_body, 0xFFB547, 122, 320);
        button(a->p_menu, _("Jugar"), 160, 230, 0xFF9F0A, play_cb, a);
        button(a->p_menu, _("Cómo se juega"), 218, 230, 0xB0713A, help_cb, a);
        chip(a->p_menu, 280, mode_cb, a, &a->l_mode[0]);
        chip(a->p_menu, 322, ball_cb, a, &a->l_ball[0]);
        chip(a->p_menu, 364, sfx_cb, a, &a->l_sfx[0]);
    }

    a->p_help = panel(root, 228);
    {
        label(a->p_help, _("Cómo se juega"), aos_font_title, 0xFFE9C2, 24, 320);
        lv_obj_t *l = label(a->p_help,
                            _("Apuntá con el dedo: abajo, dónde sale la bola; arriba, la marca en las flechas.\n"
                              "En la mano: sostené la bola con el pulgar, hacé el envión (atrás y adelante) y soltá abajo, "
                              "como se suelta una bola.\n"
                              "En la muñeca: tocá la bola y hacé el envión; sale sola.\n"
                              "Girá la muñeca al soltar y la bola dobla para ese lado. Un envión tranquilo alcanza."),
                            aos_font_small, 0xEDE6DA, 62, 320);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_set_style_text_line_space(l, 0, 0);
        button(a->p_help, _("Volver"), 350, 200, 0xB0713A, help_back_cb, a);
    }

    a->p_pause = panel(root, 175);
    {
        label(a->p_pause, _("Pausa"), aos_font_title, 0xFFE9C2, 40, 320);
        button(a->p_pause, _("Seguir"), 86, 240, 0xFF9F0A, resume_cb, a);
        button(a->p_pause, _("Empezar de nuevo"), 144, 240, 0xB0713A, restart_cb, a);
        button(a->p_pause, _("Salir"), 202, 240, 0x7A5A3A, quit_cb, a);
        chip(a->p_pause, 266, mode_cb, a, &a->l_mode[1]);
        chip(a->p_pause, 308, ball_cb, a, &a->l_ball[1]);
        chip(a->p_pause, 350, sfx_cb, a, &a->l_sfx[1]);
    }

    a->p_over = panel(root, 120);
    {
        label(a->p_over, _("Fin del juego"), aos_font_title, 0xFFE9C2, 124, 320);
        a->l_over_score = label(a->p_over, "", &aos_montserrat_48, 0xFFFFFF, 160, 340);
        a->l_over_best = label(a->p_over, "", aos_font_body, 0xFFB547, 222, 320);
        button(a->p_over, _("Otra vez"), 268, 220, 0xFF9F0A, again_cb, a);
        button(a->p_over, _("Menú"), 326, 220, 0xB0713A, to_menu_cb, a);
    }
    settings_refresh(a);
}

static void over_show(app_t *a)
{
    bo_play_t *g = a->play;
    freeze(a);
    int score = bo_score_total(&g->sc);
    char buf[64];
    snprintf(buf, sizeof buf, "%d", score);
    lv_label_set_text(a->l_over_score, buf);
    a->games++;
    if (score > a->best) {
        a->best = score;
        lv_label_set_text(a->l_over_best, _("¡Récord nuevo!"));
    } else {
        snprintf(buf, sizeof buf, "%s: %d", _("Récord"), a->best);
        lv_label_set_text(a->l_over_best, buf);
    }
    save(a);
    set_state(a, ST_OVER);
}

/* --------------------------------------------------------------------------
 * The throw
 * -------------------------------------------------------------------------- */

static void do_throw(app_t *a, float speed, float angle, float spin)
{
    a->th_speed = speed;
    a->th_angle = angle;
    a->th_spin = spin;
    a->throw_seq++;
    a->v_hint = BO_HINT_NONE;
    a->aim_idle_ms = 0;
}

/* a float with its sign and one or two decimals, without printf's %f */
static void fmt1(char *out, size_t n, float v, int scale)
{
    int q = (int)(v * (float)scale + (v < 0 ? -0.5f : 0.5f));
    int aq = q < 0 ? -q : q;
    snprintf(out, n, scale >= 100 ? "%s%d.%02d" : "%s%d.%d", q < 0 ? "-" : "", aq / scale, aq % scale);
}

static void swing_done(app_t *a, const bo_throw_t *t, uint32_t lift)
{
    char sp[12], an[12], hk[12], ag[12];
    fmt1(sp, sizeof sp, t->speed, 10);
    fmt1(an, sizeof an, t->angle / BO_DEG, 10);
    fmt1(hk, sizeof hk, t->spin, 10);
    fmt1(ag, sizeof ag, t->acc_g, 100);
    aos_hal_log("bolos", "%s swing: why %d | %d dps -> %s m/s | sweep %d back %d | dir %d -> %s deg | twist %d"
                " -> hook %s m/s | |a| %s g | clipped %d | gyro %+d%% | %d samples at %d Hz",
                a->wrist ? "wrist" : "hand", t->why, (int)t->peak_dps, sp, (int)t->sweep_deg, (int)t->back_deg,
                (int)t->dir_deg, an, (int)t->twist_deg, hk, ag, t->clipped, (int)(t->gyro_check * 100), t->n, (int)t->hz);
    record_swing(a, lift, t);
    if (t->why == BO_SW_OK) {
        do_throw(a, t->speed, t->angle, t->spin);
    } else {
        hint(a, t->why == BO_SW_WEAK ? BO_HINT_WEAK : (t->why == BO_SW_SHORT ? BO_HINT_SHORT : BO_HINT_NOSWING));
        if (a->sfx) bo_snd(BS_CANCEL, 0);
    }
}

static float ball_dz(void) { return BO_BALL_Y0 + 7.0f; }

static bool ball_screen(app_t *a, float *sx, float *sy)
{
    bo_cam_t c;
    bo_cam_aim(&c);
    float sc;
    return bo_project(&c, a->in_aim, BO_BALL_Y0, BO_BALL_R, sx, sy, &sc);
}

static void start_sampling(app_t *a, uint32_t now)
{
    bo_swing_reset(a->sw, now);
    a->sampling = true;
    a->last_sample = 0;
    a->arm_t0 = now;
#ifdef AOS_SIM
    if (a->src == SRC_IMU) {
        /* the simulator's IMU is the mouse's tilt: a synthetic arm instead,
         * swung by the finger (down is the backswing, up the swing, across
         * the wrist's twist) */
        bo_synth_params_t p;
        bo_synth_defaults(&p);
        p.hold = a->wrist ? BO_HOLD_WRIST : BO_HOLD_HAND;
        bo_synth_init(a->syn, &p);
        a->src = SRC_LIVE;
    }
#endif
}

static void arm_wrist(app_t *a, uint32_t now)
{
    a->wrist = true;
    a->wrist_t0 = now;
    start_sampling(a, now);
    a->v_armed = BO_ARM_WRIST;
    a->v_arm_t = 0;
    a->v_arm_left = 1;
    hint(a, BO_HINT_WRIST);
    if (a->sfx) bo_snd(BS_ARM, 0);
}

static void finger_throw(app_t *a)
{
    /* the flick: the last tenth of a second of the drag */
    if (a->fn < 3) return;
    int last = a->fn - 1, k = last;
    while (k > 0 && a->ft[last] - a->ft[k - 1] < 100) k--;
    float dt = (float)(a->ft[last] - a->ft[k]) / 1000.0f;
    if (dt < 0.02f) return;
    float vx = (float)(a->fx[last] - a->fx[k]) / dt, vy = (float)(a->fy[last] - a->fy[k]) / dt;
    if (-vy < 350.0f) return;
    float sp = 4.2f + bo_clampf((-vy - 350.0f) / 1650.0f, 0, 1) * 5.4f;
    float ang = bo_clampf(atan2f(vx, -vy) * 0.12f, -4.0f * BO_DEG, 4.0f * BO_DEG);
    /* the hook: how much the stroke bent, start against end */
    int mid = a->fn / 2;
    float a0 = atan2f((float)(a->fx[mid] - a->fx[0]), (float)(a->fy[0] - a->fy[mid]) + 1e-3f);
    float a1 = atan2f((float)(a->fx[last] - a->fx[mid]), (float)(a->fy[mid] - a->fy[last]) + 1e-3f);
    float bend = (a1 - a0) / BO_DEG;
    float spin = bo_clampf(bend * 0.05f, -3.0f, 3.0f);
    aos_hal_log("bolos", "flick: %d px/s up, %d across, bend %d deg", (int)-vy, (int)vx, (int)bend);
    do_throw(a, sp, ang, spin);
}

/* --------------------------------------------------------------------------
 * The finger
 * -------------------------------------------------------------------------- */

static void touch_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    if (a->closing || a->state != ST_PLAY || a->play->state != PS_AIM || a->script_running) return;
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *in = lv_indev_active();
    lv_point_t pt = { 0, 0 };
    if (in) lv_indev_get_point(in, &pt);
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    float bx, by;
    ball_screen(a, &bx, &by);
    float dbx = (float)pt.x - bx, dby = (float)pt.y - by;
    bool on_ball = dbx * dbx + dby * dby < BALL_HIT_PX * BALL_HIT_PX;

    if (code == LV_EVENT_PRESSED) {
        if (a->wrist) {
            /* a tap while the wrist waits: never mind */
            disarm(a);
            idle_hint(a);
            if (a->sfx) bo_snd(BS_CANCEL, 0);
            a->tp = TP_NONE;
            return;
        }
        a->tp0 = a->tp_pt = pt;
        a->tp_t0 = now;
        a->tp_aim0 = a->in_aim;
        a->fn = 0;
        a->aim_idle_ms = 0;
        if (a->mode == MODE_FINGER && on_ball) {
            a->tp = TP_FINGER;
            a->v_armed = BO_ARM_FINGER;
        } else {
            a->tp = TP_DOWN;
            if (a->mode == MODE_SWING) start_sampling(a, now);
        }
    } else if (code == LV_EVENT_PRESSING) {
        a->tp_pt = pt;
        int dx = pt.x - a->tp0.x, dy = pt.y - a->tp0.y;
        if (a->tp == TP_DOWN && (dx * dx + dy * dy > MOVE_PX * MOVE_PX)) {
            a->sampling = false;
            a->src = SRC_IMU;
            a->tp = a->tp0.y < TOP_ZONE_Y ? TP_DRAG_TARGET : TP_DRAG_BALL;
        }
        if (a->tp == TP_DRAG_BALL) {
            a->in_aim = bo_clampf(a->tp_aim0 + (float)dx * ball_dz() / 2000.0f, -0.45f, 0.45f);
        } else if (a->tp == TP_DRAG_TARGET) {
            bo_cam_t c;
            bo_cam_aim(&c);
            a->in_target = bo_clampf(bo_unproject_x(&c, (float)pt.x, BO_ARROW_Y), -0.50f, 0.50f);
        } else if (a->tp == TP_FINGER) {
            if (a->fn < FPTS) {
                a->fx[a->fn] = (int16_t)pt.x;
                a->fy[a->fn] = (int16_t)pt.y;
                a->ft[a->fn] = now;
                a->fn++;
            } else {
                memmove(a->fx, a->fx + 1, (FPTS - 1) * sizeof a->fx[0]);
                memmove(a->fy, a->fy + 1, (FPTS - 1) * sizeof a->fy[0]);
                memmove(a->ft, a->ft + 1, (FPTS - 1) * sizeof a->ft[0]);
                a->fx[FPTS - 1] = (int16_t)pt.x;
                a->fy[FPTS - 1] = (int16_t)pt.y;
                a->ft[FPTS - 1] = now;
            }
            /* sideways before it goes up: the ball moves along */
            if (bo_absf((float)dx) > bo_absf((float)dy) * 1.5f && dy > -20)
                a->in_aim = bo_clampf(a->tp_aim0 + (float)dx * ball_dz() / 2000.0f, -0.45f, 0.45f);
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        int tp = a->tp;
        a->tp = TP_NONE;
        if (tp == TP_HAND) {
            bo_throw_t t;
            bo_swing_eval_hand(a->sw, now, &t);
            a->sampling = false;
            a->v_armed = BO_ARM_NONE;
            a->src = SRC_IMU;
            swing_done(a, &t, now);
        } else if (tp == TP_DOWN) {
            /* a short tap: on the ball, the wrist's throw; elsewhere, an aim */
            a->sampling = false;
            a->src = SRC_IMU;
            if (on_ball && a->mode == MODE_SWING) {
                arm_wrist(a, now);
            } else if (a->tp0.y < TOP_ZONE_Y) {
                bo_cam_t c;
                bo_cam_aim(&c);
                a->in_target = bo_clampf(bo_unproject_x(&c, (float)pt.x, BO_ARROW_Y), -0.50f, 0.50f);
            } else {
                bo_cam_t c;
                bo_cam_aim(&c);
                a->in_aim = bo_clampf(bo_unproject_x(&c, (float)pt.x, BO_BALL_Y0), -0.45f, 0.45f);
            }
        } else if (tp == TP_FINGER) {
            a->v_armed = BO_ARM_NONE;
            finger_throw(a);
        }
        if (tp == TP_DRAG_BALL || tp == TP_DRAG_TARGET || tp == TP_DOWN) save(a);
    }
}

/* --------------------------------------------------------------------------
 * The IMU, real or made up
 * -------------------------------------------------------------------------- */

static bool imu_sample(app_t *a, uint32_t now, bo_imu_s *s)
{
    s->t = now;
    switch (a->src) {
    case SRC_LIVE: {
        float dt = a->last_sample ? (float)(now - a->last_sample) / 1000.0f : 0.008f;
        float dy = (float)(a->tp_pt.y - a->tp0.y), dx = (float)(a->tp_pt.x - a->tp0.x);
        bo_synth_live_target(a->syn, bo_clampf(-dy / 95.0f, -1.6f, 1.6f), 0, bo_clampf(dx / 130.0f, -1.0f, 1.0f));
        bo_synth_live_sample(a->syn, bo_clampf(dt, 0.001f, 0.05f), now, s);
        return true;
    }
    case SRC_SCRIPT:
        bo_synth_sample(a->syn, (float)(now - a->script_t0) / 1000.0f, s);
        s->t = now;
        return true;
    case SRC_REPLAY: {
        /* every recorded sample whose time has come goes straight in */
        if (a->replay_i >= a->replay_n) return false;
        uint32_t base = a->replay[0].t;
        while (a->replay_i < a->replay_n && a->replay[a->replay_i].t - base <= now - a->script_t0) {
            bo_imu_s r = a->replay[a->replay_i++];
            r.t = a->script_t0 + (r.t - base);
            if (a->sampling) bo_swing_add(a->sw, &r);
        }
        return false;
    }
    default: {
        aos_imu_t m;
        if (!aos_hal_imu_read(&m)) return false;
        s->a[0] = m.ax;
        s->a[1] = m.ay;
        s->a[2] = m.az;
        s->g[0] = m.gx;
        s->g[1] = m.gy;
        s->g[2] = m.gz;
        return true;
    }
    }
}

static void read_imu(app_t *a, uint32_t now)
{
    if (!a->sampling) return;
    bo_imu_s s;
    if (imu_sample(a, now, &s)) bo_swing_add(a->sw, &s);
    a->last_sample = now;
    if (a->wrist) {
        bo_throw_t t;
        int r = bo_swing_poll_wrist(a->sw, now, WRIST_MS, &t);
        a->v_arm_left = 1.0f - bo_clampf((float)(now - a->wrist_t0) / WRIST_MS, 0, 1);
        if (r != 0) {
            swing_done(a, &t, now);
            disarm(a);
            if (r < 0) hint(a, t.why == BO_SW_TIMEOUT ? BO_HINT_TAPWRIST : BO_HINT_WEAK);
        }
    }
}

/* scripted swings: one per ball once the lane is ready */
static void script_tick(app_t *a, uint32_t now)
{
    if (!a->script_on || a->play->state != PS_AIM || a->tp != TP_NONE) {
        if (a->play->state != PS_AIM) a->script_wait = 0;
        return;
    }
    if (!a->script_running) {
        if (!a->script_wait) a->script_wait = now;
        if (now - a->script_wait < 1100) return;
        bo_synth_params_t p = a->script;
        if (a->autoplay) {
            /* a bot with a human's spread: aim for the pocket, swing about */
            uint32_t r = now * 2654435761u;
            p.omega_dps = 150.0f + (float)(r % 70);
            p.twist_deg = -10.0f - (float)((r >> 8) % 25);
            p.lat_dps = (float)((int)((r >> 16) % 17) - 8);
            p.hold = BO_HOLD_HAND;
            p.seed = r | 1;
            float sp = bo_swing_speed_of(&a->sw->cfg, p.omega_dps);
            float side = p.twist_deg * a->sw->cfg.spin_gain;
            a->in_aim = 0.22f;
            float want = bo_phys_aim(0.22f, 0.065f, sp, side);
            /* the target on the arrows that gives that angle */
            a->in_target = bo_clampf(0.22f + tanf(want) * (BO_ARROW_Y - BO_BALL_Y0), -0.5f, 0.5f);
            if (a->play->sc.standing != 0x3FF) {
                float sx = 0;
                int c = 0;
                for (int i = 0; i < 10; i++)
                    if (a->play->sc.standing & (1 << i)) {
                        sx += bo_pin_spot[i][0];
                        c++;
                    }
                a->in_aim = 0;
                p.twist_deg = 0;
                float want2 = bo_phys_aim(0, c ? sx / c : 0, sp, 0);
                a->in_target = bo_clampf(tanf(want2) * (BO_ARROW_Y - BO_BALL_Y0), -0.5f, 0.5f);
            }
        }
        bo_synth_init(a->syn, &p);
        a->script_t0 = now;
        a->script_running = true;
        a->wrist = p.hold == BO_HOLD_WRIST;
        a->src = a->replay ? SRC_REPLAY : SRC_SCRIPT;
        a->replay_i = 0;
        bo_swing_reset(a->sw, now);
        a->sampling = true;
        a->wrist_t0 = now;
        if (a->replay) a->wrist = a->replay_wrist;
        a->v_armed = a->wrist ? BO_ARM_WRIST : BO_ARM_HAND;
        a->v_arm_t = 0;
        a->v_arm_left = 1;
        hint(a, a->wrist ? BO_HINT_WRIST : BO_HINT_SWING);
        return;
    }
    /* the hand lets go at the bottom (plus its own lateness) */
    if (!a->wrist) {
        uint32_t lift = a->replay ? a->script_t0 + (a->replay_lift - a->replay[0].t)
                                  : a->script_t0 + (uint32_t)(bo_synth_release_t(a->syn) * 1000.0f + a->script.lift_ms);
        if ((int32_t)(now - lift) >= 0) {
            bo_throw_t t;
            bo_swing_eval_hand(a->sw, now, &t);
            swing_done(a, &t, now);
            disarm(a);
            a->script_wait = 0;
        }
    } else if (!a->sampling) {
        a->script_running = false;
        a->script_wait = 0;
    }
}

static void parse_script(app_t *a, const char *spec)
{
    bo_synth_defaults(&a->script);
    a->script.lift_ms = 20;
    if (!spec) return;
    const char *p = spec;
    while (*p) {
        if (!strncmp(p, "v=", 2)) a->script.omega_dps = strtof(p + 2, NULL);
        else if (!strncmp(p, "lat=", 4)) a->script.lat_dps = strtof(p + 4, NULL);
        else if (!strncmp(p, "tw=", 3)) a->script.twist_deg = strtof(p + 3, NULL);
        else if (!strncmp(p, "back=", 5)) a->script.back_deg = strtof(p + 5, NULL);
        else if (!strncmp(p, "lift=", 5)) a->script.lift_ms = strtof(p + 5, NULL);
        else if (!strncmp(p, "wrist", 5)) a->script.hold = BO_HOLD_WRIST;
        else if (!strncmp(p, "rot=", 4)) {
            float d = strtof(p + 4, NULL) * BO_DEG;
            a->script.mount = v3_make(d * 0.6f, d * 0.48f, d * 0.64f);
        }
        const char *c = strchr(p, ',');
        if (!c) break;
        p = c + 1;
    }
}

static void load_replay(app_t *a, const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) {
        aos_hal_log("bolos", "replay: no %s", path);
        return;
    }
    const size_t cap = 64 * 1024;
    char *buf = (char *)bo_malloc(cap);
    if (!buf) {
        fclose(f);
        return;
    }
    size_t n = fread(buf, 1, cap - 1, f);
    fclose(f);
    buf[n] = 0;
    a->replay = (bo_imu_s *)bo_malloc(sizeof(bo_imu_s) * BO_SW_N);
    if (!a->replay) {
        free(buf);
        return;
    }
    a->replay_n = 0;
    char *p = buf;
    while (*p && a->replay_n < BO_SW_N) {
        char *e = strchr(p, '\n');
        if (e) *e = 0;
        unsigned v;
        if (p[0] == '#') {
            if (sscanf(p, "# lift %u", &v) == 1) a->replay_lift = v;
            if (strstr(p, "wrist")) a->replay_wrist = true;
        } else {
            bo_imu_s s;
            unsigned t;
            if (sscanf(p, "%u,%f,%f,%f,%f,%f,%f", &t, &s.a[0], &s.a[1], &s.a[2], &s.g[0], &s.g[1], &s.g[2]) == 7) {
                s.t = t;
                a->replay[a->replay_n++] = s;
            }
        }
        if (!e) break;
        p = e + 1;
    }
    free(buf);
    aos_hal_log("bolos", "replay: %d samples, lift at %u", a->replay_n, (unsigned)a->replay_lift);
    if (a->replay_n < 10) {
        free(a->replay);
        a->replay = NULL;
    }
}

/* --------------------------------------------------------------------------
 * Sound from the game
 * -------------------------------------------------------------------------- */

static void sounds(app_t *a)
{
    bo_play_t *g = a->play;
    bo_audio_roll(a->state == ST_PLAY ? g->roll_speed : 0, g->roll_gutter);
    uint32_t head = g->ph.snd_head;
    if (head - a->snd_tail > BO_SND_Q) a->snd_tail = head - BO_SND_Q;
    int budget = 6;
    while (a->snd_tail != head) {
        int k = g->ph.snd[a->snd_tail % BO_SND_Q];
        float v = g->ph.snd_v[a->snd_tail % BO_SND_Q];
        a->snd_tail++;
        if (!a->sfx || budget <= 0) continue;
        budget--;
        switch (k) {
        case BO_SND_PIN: bo_snd(BS_PIN, v); break;
        case BO_SND_PINPIN: bo_snd(BS_PINPIN, v); break;
        case BO_SND_FLOOR: bo_snd(BS_FLOOR, v); break;
        case BO_SND_WALL: bo_snd(BS_WALL, v); break;
        case BO_SND_PIT: bo_snd(BS_PIT, v); break;
        case BO_SND_GUTTER: bo_snd(BS_GUTTER, v); break;
        default: break;
        }
    }
    uint32_t ph = g->ev_head;
    if (ph - a->pe_tail > BO_PE_Q) a->pe_tail = ph - BO_PE_Q;
    while (a->pe_tail != ph) {
        int e = g->ev[a->pe_tail % BO_PE_Q];
        a->pe_tail++;
        if (e == PE_STRIKE || e == PE_TURKEY || e == PE_PERFECT) a->strikes++;
        if (!a->sfx) continue;
        switch (e) {
        case PE_THROW: bo_snd(BS_THROW, 0); break;
        case PE_STRIKE: bo_snd(BS_STRIKE, 0); break;
        case PE_TURKEY:
        case PE_PERFECT: bo_snd(BS_TURKEY, 0); break;
        case PE_SPARE: bo_snd(BS_SPARE, 0); break;
        case PE_SPLIT: bo_snd(BS_SPLIT, 0); break;
        case PE_GUTTER:
        case PE_MISS: bo_snd(BS_SAD, 0); break;
        case PE_SWEEP: bo_snd(BS_SWEEP, 0); break;
        case PE_RACK: bo_snd(BS_RACK, 0); break;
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
    aos_hal_log("bolos", "%u.%u fps drawn, %u.%u shown, %u ms a frame | internal %u B, psram %u B",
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

    switch (a->state) {
    case ST_LOADING:
        if (a->baked) {
            if (!a->bake_ok) {
                aos_ui_toast(_("No hay memoria para la pista"), 2500);
                a->leaving = true;
                a->want_exit = true;
                break;
            }
            a->cmd = CMD_PREVIEW;
            if (a->autoplay || a->script_on || a->test) start_game(a);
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
        bo_play_t *g = a->play;
        /* a hold that stayed still: armed */
        if (a->tp == TP_DOWN && now - a->tp_t0 >= HOLD_MS && a->mode == MODE_SWING) {
            a->tp = TP_HAND;
            a->v_armed = BO_ARM_HAND;
            a->v_arm_t = 0;
            hint(a, BO_HINT_SWING);
            if (a->sfx) bo_snd(BS_ARM, 0);
        }
        if (a->v_armed != BO_ARM_NONE) a->v_arm_t += TICK_MS / 1000.0f;
        a->v_hint_t += TICK_MS / 1000.0f;
        script_tick(a, now);
        read_imu(a, now);
        if (g->state == PS_AIM && a->tp == TP_NONE && !a->wrist && !a->script_running) {
            a->hint_ms += TICK_MS;
            a->aim_idle_ms += TICK_MS;
            /* a failed swing's word stays two seconds, then the usual line;
             * nobody throwing for a while: how to throw on the wrist */
            bool fail = a->v_hint == BO_HINT_WEAK || a->v_hint == BO_HINT_SHORT || a->v_hint == BO_HINT_NOSWING;
            if (fail && a->hint_ms > 2200) idle_hint(a);
            else if (a->v_hint == BO_HINT_NONE || a->v_hint == BO_HINT_SWING || a->v_hint == BO_HINT_WRIST) idle_hint(a);
            else if (a->mode == MODE_SWING && a->aim_idle_ms > 7000 && a->v_hint == BO_HINT_HOLD) {
                hint(a, BO_HINT_TAPWRIST);
            } else if (a->v_hint == BO_HINT_TAPWRIST && a->hint_ms > 3500) {
                hint(a, BO_HINT_HOLD);
                a->aim_idle_ms = 0;
            }
        }
        push_frame(a);
        sounds(a);
        fps_log(a);
        if (g->state == PS_OVER && a->cmd == CMD_NONE) {
            a->over_ms += TICK_MS;
            if (a->over_ms > 1500) {
                if (a->autoplay || a->script_on) {
                    int s = bo_score_total(&g->sc);
                    aos_hal_log("bolos", "game over: %d", s);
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
    bo_audio_tick();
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
    case ST_OVER:
        a->playing = false;
        a->cmd = CMD_PREVIEW;
        set_state(a, ST_MENU);
        return true;
    default: return false;
    }
}

static bool app_button(aos_app_t *self, void *inst, int action)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a || action != AOS_BUTTON_CLICK) return false;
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
        bo_art_free(a->art);
        free(a->art);
    }
    free(a->play);
    free(a->sw);
    free(a->syn);
    free(a->replay);
    a->art = NULL;
    a->play = NULL;
    a->sw = NULL;
    a->syn = NULL;
    a->replay = NULL;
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
    aos_hal_log("bolos", "opening | internal %u B, psram %u B", (unsigned)hi, (unsigned)hp);

    bool ok = true;
    for (int i = 0; i < NFB; i++) {
        a->fb[i] = (uint16_t *)bo_malloc((size_t)BO_W * BO_H * 2);
        if (!a->fb[i]) ok = false;
    }
    a->cv = (uint16_t *)bo_malloc((size_t)BO_W * BO_H * 2);
    a->play = (bo_play_t *)bo_malloc(sizeof(bo_play_t));
    a->art = (bo_art_t *)bo_malloc(sizeof(bo_art_t));
    a->sw = (bo_swing_t *)bo_malloc(sizeof(bo_swing_t));
    a->syn = (bo_synth_t *)bo_malloc(sizeof(bo_synth_t));
    if (a->art) memset(a->art, 0, sizeof(bo_art_t));
    if (a->play) memset(a->play, 0, sizeof(bo_play_t));
    if (a->sw) memset(a->sw, 0, sizeof(bo_swing_t));
    if (a->syn) memset(a->syn, 0, sizeof(bo_synth_t));
    if (!ok || !a->cv || !a->play || !a->art || !a->sw || !a->syn) {
        aos_hal_log("bolos", "out of memory");
        free_all(a);
        lv_free(a);
        return NULL;
    }
    memset(a->cv, 0, (size_t)BO_W * BO_H * 2);

    bo_swing_defaults(&a->sw->cfg);
#ifndef AOS_SIM
    a->sw->cfg.lift_lag_ms = 100;       /* the touch holds a lifted finger ~0.1 s */
#endif
    a->sfx = true;
    a->in_aim = 0.22f;                  /* a straight ball from here meets the 1-3 pocket */
    a->in_target = 0.18f;
    load(a);

    /* development switches: BOLOS_AUTO=1 a bot throws synthetic swings;
     * BOLOS_SWING="v=170,lat=10,tw=-30[,wrist][,rot=90]" one scripted swing
     * a ball; BOLOS_REPLAY=file.csv a recorded one; BOLOS_TEST=1 the tenth
     * frame. On the board, apps/bolos_dev.txt: auto, record, info. */
    a->autoplay = env_on("BOLOS_AUTO");
    const char *spec = getenv("BOLOS_SWING");
    parse_script(a, spec && spec[0] ? spec : NULL);
    a->script_on = a->autoplay || (spec && spec[0]);
    {
        const char *t = getenv("BOLOS_TEST");
        if (t && t[0]) a->test = atoi(t);
        const char *r = getenv("BOLOS_REPLAY");
        if (r && r[0]) {
            load_replay(a, r);
            if (a->replay) a->script_on = true;
        }
    }
    {
        char path[96], buf[48] = "";
        snprintf(path, sizeof path, "%.80s/bolos_dev.txt", aos_hal_path_apps());
        FILE *f = fopen(path, "r");
        if (f) {
            size_t n = fread(buf, 1, sizeof buf - 1, f);
            buf[n] = 0;
            fclose(f);
            if (strstr(buf, "auto")) a->autoplay = a->script_on = true;
            if (strstr(buf, "record")) a->record = true;
            if (strstr(buf, "info")) a->info = true;
            aos_hal_log("bolos", "dev switches: %s", buf);
        }
        if (env_on("BOLOS_RECORD")) a->record = true;
        /* BOLOS_FREEZE=pins:0.3 stops 0.3 s after the ball reaches the
         * pins; msg:0.6 stops with the result's word 0.6 s old */
        const char *fz = getenv("BOLOS_FREEZE");
        if (fz && !strncmp(fz, "pins:", 5)) a->freeze_pins = strtof(fz + 5, NULL);
        if (fz && !strncmp(fz, "msg:", 4)) a->freeze_msg = strtof(fz + 4, NULL);
    }
    if (a->autoplay) a->ball_kind = (int)(aos_hal_uptime_ms() % BO_BALLS);

    lv_obj_set_style_bg_color(root, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    a->canvas = lv_canvas_create(root);
    lv_canvas_set_buffer(a->canvas, a->cv, BO_W, BO_H, LV_COLOR_FORMAT_RGB565);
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
    bo_audio_mute(!a->sfx);
    aos_hal_imu_gyro_request(true);

    if (!aos_hal_worker_start_on("bolos", worker_fn, a, WORKER_STACK, 0, 3)) {
        aos_hal_log("bolos", "no worker");
        aos_hal_imu_gyro_request(false);
        free_all(a);
        lv_free(a);
        return NULL;
    }
    a->timer = lv_timer_create(frame, TICK_MS, a);
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log("bolos", "ready | internal %u B, psram %u B", (unsigned)hi, (unsigned)hp);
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
    bo_audio_close();
    aos_hal_imu_gyro_request(false);
    if (a->root) lv_obj_clean(a->root);
    free_all(a);
    lv_free(a);
}

/* The launcher icon: a ball rolling at three pins. */
static const uint8_t BOLOS_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, -16, -14, 13, 34, 6, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, -16, -33, 9, 10, AIC_CIRCLE, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, -16, -24, 10, 3, 0, AIC_C_LIT(0xFF453A), 255),
    AIC_RECT(AIC_CENTER, 2, -20, 13, 34, 6, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, 2, -39, 9, 10, AIC_CIRCLE, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, 2, -30, 10, 3, 0, AIC_C_LIT(0xFF453A), 255),
    AIC_RECT(AIC_CENTER, 20, -14, 13, 34, 6, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, 20, -33, 9, 10, AIC_CIRCLE, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, 20, -24, 10, 3, 0, AIC_C_LIT(0xFF453A), 255),
    AIC_RECT(AIC_CENTER, -6, 22, 36, 36, AIC_CIRCLE, AIC_C_LIT(0x4AB8FF), 255),
    AIC_RECT(AIC_CENTER, -1, 12, 5, 5, AIC_CIRCLE, AIC_C_BG, 255),     /* the holes, turned */
    AIC_RECT(AIC_CENTER, 5, 17, 5, 5, AIC_CIRCLE, AIC_C_BG, 255),
    AIC_RECT(AIC_CENTER, -3, 23, 6, 6, AIC_CIRCLE, AIC_C_BG, 255),
    AIC_END
};

static bool app_init(aos_app_t *app)
{
    app->desc.id       = "demo.bolos";
    app->desc.name     = "Bolos";
    app->desc.icon     = LV_SYMBOL_PLAY;
    app->desc.icon_vec = AOS_ICON_NONE;
    aos_icon_set_ops(app, BOLOS_ICON, sizeof BOLOS_ICON);
    app->desc.color_a  = 0x8A4B12;
    app->desc.color_b  = 0x2A1404;
    app->desc.order    = 176;
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN | AOS_APP_FLAG_NO_SWIPE |
                         AOS_APP_FLAG_LONG_DRAG;

    app->create  = app_create;
    app->destroy = app_destroy;
    app->hide    = app_hide;
    app->back    = app_back;
    app->button  = app_button;
    return true;
}

AOS_APP_ENTRY(app_init);
