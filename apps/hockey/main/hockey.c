/*
 * AmoledOS - Hockey: table air hockey, against the watch or across two.
 *
 * Against the watch the whole table is on the screen: your mallet at the
 * bottom follows the finger, the computer's at the top plays at one of four
 * levels (P4OS's hand, hy_game.c). Across two watches each screen is one
 * half of a long table, as in Pong: the puck leaves the top of one screen
 * and comes down the other one's. Matches to 7.
 *
 * The picture is hy_draw.c: a neon table painted once into a PSRAM buffer,
 * the puck, its trail and the mallets composed on the canvas's own buffer
 * by dirty rectangles, so a frame costs only what moved. While a match is
 * on, LVGL's refresh timer and the touch read run at 15 ms instead of 33
 * (put back on the way out): it is a game of reflexes.
 *
 * Two watches (docs/LINK.md). The lower MAC is the HOST and simulates the
 * match at 240 Hz; 30 times a second it sends the whole state on the fast
 * channel. The GUEST runs the same physics on its own copy, so between
 * states the puck keeps flying instead of jumping: every state it gets is
 * brought up to now (coasted half a round trip) and the difference is
 * smoothed away over a few frames. The guest plays its own hits: in the
 * host's copy the guest's mallet is not solid, and while the guest has
 * touched the puck in the last quarter second its input carries the puck
 * as it sees it, which the host takes. A puck past the guest's line waits
 * a quarter second on the host before it counts, the time for a save to
 * arrive. Each screen only ever shows its own half, where its own watch is
 * the one that knows best, so the corrections happen off screen.
 *
 * Touch: the finger anywhere moves the mallet (it cannot cross the centre
 * line); the touch does not reach the bottom 60 px of the glass, so the
 * finger's height is stretched a little towards the goal.
 */
#include "aos_app.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include "hy_draw.h"
#include "hy_game.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HK_TICK_MS      15          /* the game's timer, and LVGL's refresh while playing */
#define HK_SEND_MS      33          /* states and inputs, 30 a second */
#define HK_GOALS        7
#define HK_PROTO        1
#define HK_TOUCH_MAX    385         /* the lowest a finger reports, with margin */
#define HK_LOST_MS      1500        /* no frames: "no signal" */
#define HK_GONE_MS      8000        /* no frames: the link is gone */
#define HK_CTL_MS       250         /* the guest owns the puck this long after touching it */

enum { SCR_MENU, SCR_PLAY, SCR_PAUSE, SCR_END, SCR_LINK };
enum { MODE_SOLO, MODE_LINK };
enum { LK_SEARCH, LK_NOPARTNER, LK_WAIT, LK_PLAY, LK_GONE };

/* A puck on a table, two mallets. */
static const uint8_t HOCKEY_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, 0, 0, 62, 80, 14, AIC_C_TEXT, 0),            /* the rails */
    AIC_BORDER(4, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, 0, 0, 56, 3, 0, AIC_C_DIM, 255),             /* centre line */
    AIC_RECT(AIC_CENTER, 0, -22, 20, 20, AIC_CIRCLE, AIC_C_PINK, 255), /* their mallet */
    AIC_RECT(AIC_CENTER, 0, 22, 20, 20, AIC_CIRCLE, AIC_C_TEAL, 255),  /* mine */
    AIC_RECT(AIC_CENTER, 9, 6, 12, 12, AIC_CIRCLE, AIC_C_YELLOW, 255), /* the puck */
    AIC_END
};

static const char *const LEVELS[HY_DIFF_N] = { N_("Fácil"), N_("Normal"), N_("Difícil"), N_("Crack") };

/* --- what goes over the air --------------------------------------------- */

enum { MSG_HELLO = 1, MSG_STATE = 2, MSG_INPUT = 3, MSG_BYE = 4 };
enum { F_PAUSED = 1, F_REMATCH = 2, F_CTL = 4, F_PUCK_IN = 8 };

typedef struct __attribute__((packed)) {
    uint8_t  type, proto;
    uint32_t nonce;
    uint8_t  mac[6];
} msg_hello_t;

/* the host's STATE and the guest's INPUT: the same frame */
typedef struct __attribute__((packed)) {
    uint8_t  type, proto;
    uint16_t seq;
    uint32_t ms;                /* the sender's clock */
    uint32_t echo;              /* the other's last ms, plus how long it was held */
    int16_t  px, py;            /* the puck, 0.1 mm (INPUT: only with F_CTL) */
    int16_t  vx, vy;            /* mm/s */
    int16_t  mx, my;            /* the sender's mallet, 0.1 mm */
    uint8_t  score0, score1;
    uint8_t  state, flags;
    uint16_t ack;               /* host: the last guest INPUT whose puck it took */
    uint8_t  serve_side, last_goal;
} msg_frame_t;

typedef struct {
    bool     up;
    int      status;
    bool     is_host, role_known, got_hello;
    uint32_t nonce, their_nonce;
    uint8_t  own_mac[6];
    uint32_t start_ms, last_rx_ms, last_hello_ms, last_send_ms;
    uint16_t seq;
    /* round trip */
    float    rtt;               /* ms */
    uint32_t their_ms, their_ms_at;
    /* host */
    uint16_t ack;               /* the guest INPUT whose puck was taken last */
    uint16_t in_seq;
    /* guest */
    uint16_t st_seq;
    bool     st_seen;
    uint32_t ctl_until, ctl_end_ms;
    uint16_t ctl_seq;
    bool     ctl_wait;
    uint32_t hits_seen;
    float    off_x, off_y;      /* the drawn puck minus the simulated one, mm */
    float    corr_sum, corr_max;  /* the corrections of a puck on this screen, mm */
    unsigned corr_n, snaps, saves;
    uint32_t ctl_applied_ms;
    /* both */
    bool     their_paused, their_rematch;
    uint32_t frames_in, frames_out, rate_t0;
    unsigned rate_in, rate_out;
} hk_link_t;

/* --- the app ---------------------------------------------------------------- */

typedef struct {
    aos_app_t  *self;
    lv_obj_t   *root, *canvas, *touch, *pause_btn;
    lv_obj_t   *menu, *lvl_label, *stats_label, *menu_exit;
    lv_obj_t   *panel, *p_title, *p_sub, *p_a, *p_b;
    lv_obj_t   *goal_label, *note;
    lv_timer_t *timer;
    lv_display_t *disp;
    bool        fast;

    hy_view_t   view;
    hy_game_t   game;
    int         mode, screen, level;
    int         me;             /* the game side at the bottom of this screen */
    float       flip;

    /* the finger */
    bool        finger;
    float       f_x, f_y, f_speed;
    uint32_t    f_ms;

    /* the trail, newest last */
    float       tr_x[HY_TRAIL], tr_y[HY_TRAIL];
    uint32_t    tr_ms[HY_TRAIL];
    int         tr_n;

    /* time */
    uint32_t    last_ms;
    float       acc;

    /* what was last seen of the match, for the effects */
    uint32_t    hits_seen[2];
    int         state_seen, score_seen[2];
    uint32_t    goal_ms;
    int         goal_side;      /* who scored, as a game side */
    uint32_t    end_ms;
    bool        paused;         /* this watch's pause */
    bool        rematch;        /* this watch wants another */
    uint32_t    beep_ms;

    /* stats */
    uint32_t    renders, frames, px_sum, stat_t0, logs;
    unsigned    fps;

    hk_link_t   lk;
    bool        autoplay, auto_again, no_save, leave;
    bool        freeze_goal;    /* HOCKEY_FREEZE_GOAL: stop the picture in the middle of a goal */
    uint32_t    freeze_at;
    int         auto_level;
} hk_t;

static void show_screen(hk_t *h, int scr);
static void start_solo(hk_t *h);
static void start_link(hk_t *h);
static void link_close(hk_t *h);

static uint32_t s_lcg = 0x1234567u;
static uint32_t lcg(void)
{
    s_lcg = s_lcg * 1103515245u + 12345u;
    return s_lcg;
}

static int16_t q10(float v)
{
    float f = v * 10.0f;
    if (f > 32000.0f) f = 32000.0f;
    if (f < -32000.0f) f = -32000.0f;
    return (int16_t)f;
}

static int16_t q1(float v)
{
    if (v > 32000.0f) v = 32000.0f;
    if (v < -32000.0f) v = -32000.0f;
    return (int16_t)v;
}

/* ---- coordinates ------------------------------------------------------------------------- */

static void to_screen(const hk_t *h, float x, float y, float *sx, float *sy)
{
    *sx = h->view.cx + h->flip * x * h->view.S;
    *sy = h->view.cy + h->flip * y * h->view.S;
}

/* the finger's point to the table, stretched towards the goal the touch does not reach */
static void finger_to_table(const hk_t *h, int sx, int sy, float *x, float *y)
{
    float lo = h->view.cy;                              /* the centre line */
    float hi = h->view.cy + h->view.hy - 40.0f * h->view.S;   /* the lowest a mallet goes */
    float fy = (float)sy;
    if (fy > lo) {
        fy = lo + (fy - lo) * (hi - lo) / ((float)HK_TOUCH_MAX - lo);
    }
    *x = (sx - h->view.cx) / h->view.S * h->flip;
    *y = (fy - h->view.cy) / h->view.S * h->flip;
}

/* ---- the LVGL clocks ----------------------------------------------------------------------- */

static void clocks_fast(hk_t *h, bool fast)
{
    if (h->fast == fast || !h->disp) return;
    /* LVGL has no getter for a timer's period in the firmware's table; both
     * are LV_DEF_REFR_PERIOD, and the firmware sets them back to it too */
    uint32_t period = fast ? HK_TICK_MS : LV_DEF_REFR_PERIOD;
    lv_timer_t *refr = lv_display_get_refr_timer(h->disp);
    if (refr) lv_timer_set_period(refr, period);
    for (lv_indev_t *in = lv_indev_get_next(NULL); in; in = lv_indev_get_next(in)) {
        lv_timer_t *read = lv_indev_get_read_timer(in);
        if (read) lv_timer_set_period(read, period);
    }
    h->fast = fast;
}

static void on_render(lv_event_t *e)
{
    hk_t *h = lv_event_get_user_data(e);
    h->renders++;
}

/* ---- the canvas ---------------------------------------------------------------------------- */

static void push(hk_t *h)
{
    lv_area_t c;
    lv_obj_get_coords(h->canvas, &c);
    for (int i = 0; i < h->view.nout; i++) {
        const hy_rect_t *r = &h->view.out[i];
        lv_area_t a = { c.x1 + r->x0, c.y1 + r->y0, c.x1 + r->x1 - 1, c.y1 + r->y1 - 1 };
        lv_obj_invalidate_area(h->canvas, &a);
    }
    h->px_sum += h->view.px_out;
    h->frames++;
}

static void trail_reset(hk_t *h)
{
    h->tr_n = 0;
}

static void trail_push(hk_t *h, float x, float y, uint32_t now)
{
    if (h->tr_n == HY_TRAIL) {
        memmove(h->tr_x, h->tr_x + 1, sizeof(float) * (HY_TRAIL - 1));
        memmove(h->tr_y, h->tr_y + 1, sizeof(float) * (HY_TRAIL - 1));
        memmove(h->tr_ms, h->tr_ms + 1, sizeof(uint32_t) * (HY_TRAIL - 1));
        h->tr_n--;
    }
    h->tr_x[h->tr_n] = x;
    h->tr_y[h->tr_n] = y;
    h->tr_ms[h->tr_n] = now;
    h->tr_n++;
}

/* the scene from the match, as this screen shows it */
static void scene(hk_t *h, hy_scene_t *s, uint32_t now)
{
    const hy_game_t *g = &h->game;
    memset(s, 0, sizeof *s);
    float px = g->px, py = g->py;
    if (h->mode == MODE_LINK && !h->lk.is_host) {
        px += h->lk.off_x;
        py += h->lk.off_y;
    }
    float sx, sy;
    to_screen(h, px, py, &sx, &sy);
    bool on = g->puck_in && sy > -30.0f && sy < HY_H + 30.0f;
    s->puck_on = on;
    s->px = sx;
    s->py = sy;
    if (on && (g->state == HY_ST_PLAY || g->state == HY_ST_PENDING || g->state == HY_ST_GOAL)) {
        trail_push(h, sx, sy, now);
    } else {
        trail_reset(h);
    }
    int n = 0;
    for (int i = 0; i < h->tr_n; i++) {
        uint32_t age = now - h->tr_ms[i];
        if (age >= HY_TRAIL_MS && i + 1 < h->tr_n && now - h->tr_ms[i + 1] >= HY_TRAIL_MS) continue;
        s->tx[n] = h->tr_x[i];
        s->ty[n] = h->tr_y[i];
        s->tage[n] = (uint16_t)(age > 60000 ? 60000 : age);
        n++;
    }
    s->trail_n = n;
    for (int k = 0; k < 2; k++) {
        int side = k == 0 ? h->me : 1 - h->me;
        float mx, my;
        to_screen(h, g->m[side].x, g->m[side].y, &mx, &my);
        s->mx[k] = mx;
        s->my[k] = my;
        s->mallet_on[k] = h->mode == MODE_SOLO || k == 0;
    }
    if (h->mode == MODE_LINK) {
        /* beyond the top edge: the puck when it is near, the other mallet always */
        float beyond = -py * h->flip;            /* mm past the centre line */
        if (g->puck_in && beyond > HY_PUCK_R && beyond < 380.0f) {
            s->edge_puck = true;
            s->edge_puck_x = sx;
            s->edge_puck_b = 1.0f - beyond / 380.0f;
        }
        s->edge_mallet = h->lk.role_known && h->lk.status == LK_PLAY;
        s->edge_mallet_x = s->mx[1];
    }
    if (g->state == HY_ST_GOAL) {
        float t = (now - h->goal_ms) / 1500.0f;
        s->light = t < 1.0f ? 1.0f - t : 0.0f;
        bool mine = h->goal_side == h->me;
        s->light_color = mine ? 0 : 1;
        s->light_top = mine;
        if (h->mode == MODE_LINK && mine) s->light = 0;   /* their goal is on their screen */
    }
}

/* ---- sounds and effects -------------------------------------------------------------------- */

static void sounds(hk_t *h, uint32_t now)
{
    hy_game_t *g = &h->game;
    for (int i = 0; i < g->nsnd; i++) {
        int sd = g->snd[i];
        int vol = g->snd_vol[i];
        switch (sd) {
        case HY_SND_HIT:
            aos_hal_beep(1150 + vol, 14);
            h->beep_ms = now;
            break;
        case HY_SND_HIT_SOFT:
            if (now - h->beep_ms > 40) aos_hal_beep(820 + vol / 2, 10);
            h->beep_ms = now;
            break;
        case HY_SND_WALL:
            if (now - h->beep_ms > 60 && vol > 50) aos_hal_beep(420 + vol, 8);
            h->beep_ms = now;
            break;
        case HY_SND_POST:
            aos_hal_beep(1600, 10);
            h->beep_ms = now;
            break;
        case HY_SND_PLACE:
            aos_hal_beep(600, 18);
            break;
        default:
            break;   /* the goal and the end have their own tunes, in effects() */
        }
    }
    g->nsnd = 0;
}

static void goal_label_show(hk_t *h, bool mine)
{
    lv_label_set_text(h->goal_label, mine ? _("¡GOL!") : _("Gol en contra"));
    lv_obj_set_style_text_font(h->goal_label, mine ? aos_font_huge : aos_font_title, 0);
    lv_obj_set_style_text_color(h->goal_label, mine ? lv_color_hex(0x19E6FF) : lv_color_hex(0xFF3BD4), 0);
    lv_obj_align(h->goal_label, LV_ALIGN_CENTER, 0, h->mode == MODE_SOLO ? 0 : -40);
    lv_obj_remove_flag(h->goal_label, LV_OBJ_FLAG_HIDDEN);
}

static void save_result(hk_t *h, bool won)
{
    if (h->no_save || h->mode != MODE_SOLO) return;
    char key[16];
    int32_t n = 0;
    snprintf(key, sizeof key, "hockey_%c%d", won ? 'w' : 'l', h->level);
    aos_hal_pref_get_i32(key, &n);
    aos_hal_pref_set_i32(key, n + 1);
}

static void end_panel(hk_t *h);

/* what changed in the match since the last frame: sparks, the goal, the end */
static void effects(hk_t *h, uint32_t now)
{
    hy_game_t *g = &h->game;
    hy_view_t *v = &h->view;
    for (int s = 0; s < 2; s++) {
        if (g->hits[s] != h->hits_seen[s]) {
            h->hits_seen[s] = g->hits[s];
            if (g->hit_side == s && g->hit_v > 500.0f) {
                float x, y;
                to_screen(h, g->hit_x, g->hit_y, &x, &y);
                int n = g->hit_v > 1400.0f ? 8 : 4;
                hy_view_burst(v, x, y, n, 2, 120.0f + g->hit_v * 0.08f, 0);
            }
        }
    }
    if (g->score[0] != h->score_seen[0] || g->score[1] != h->score_seen[1]) {
        int scorer = g->score[0] != h->score_seen[0] ? 0 : 1;
        bool fresh = g->score[0] + g->score[1] > h->score_seen[0] + h->score_seen[1];
        h->score_seen[0] = g->score[0];
        h->score_seen[1] = g->score[1];
        hy_view_set_score(v, g->score[h->me], g->score[1 - h->me]);
        if (fresh) {
            bool mine = scorer == h->me;
            if (h->mode == MODE_LINK && h->lk.is_host) {
                aos_hal_log("hockey", "goal %s: %d-%d (last touch %d, the guest's puck taken %u ms before)",
                            mine ? "mine" : "theirs", g->score[h->me], g->score[1 - h->me], g->last_touch,
                            h->lk.ctl_applied_ms ? (unsigned)(now - h->lk.ctl_applied_ms) : 0u);
            } else {
                aos_hal_log("hockey", "goal %s: %d-%d", mine ? "mine" : "theirs", g->score[h->me], g->score[1 - h->me]);
            }
            if (h->freeze_goal) h->freeze_at = now + 350;
            h->goal_ms = now;
            h->goal_side = scorer;
            goal_label_show(h, mine);
            /* the sparks fly out of the goal the puck went into */
            bool top = mine;
            float y = top ? v->cy - v->hy : v->cy + v->hy;
            if (h->mode == MODE_LINK && mine) y = 0;
            hy_view_burst(v, v->cx, y, 30, mine ? 3 : 1, 380.0f, top ? 1.0f : -1.0f);
            if (mine) {
                aos_hal_beep(660, 90);
                aos_hal_beep(880, 90);
                aos_hal_beep(1320, 220);
            } else {
                aos_hal_beep(520, 110);
                aos_hal_beep(390, 110);
                aos_hal_beep(260, 240);
            }
        }
    }
    if (!lv_obj_has_flag(h->goal_label, LV_OBJ_FLAG_HIDDEN) && now - h->goal_ms > 1600) {
        lv_obj_add_flag(h->goal_label, LV_OBJ_FLAG_HIDDEN);
    }
    if (g->state == HY_ST_END && h->state_seen != HY_ST_END) {
        h->end_ms = now;
        bool won = hy_winner(g) == h->me;
        aos_hal_log("hockey", "end: %s %d-%d", won ? "won" : "lost", g->score[h->me], g->score[1 - h->me]);
        save_result(h, won);
        if (won) {
            aos_hal_beep(784, 120);
            aos_hal_beep(988, 120);
            aos_hal_beep(1175, 120);
            aos_hal_beep(1568, 320);
        } else {
            aos_hal_beep(330, 300);
            aos_hal_beep(247, 400);
        }
    }
    if (g->state == HY_ST_END && h->screen == SCR_PLAY && now - h->end_ms > 900) {
        end_panel(h);
    }
    h->state_seen = g->state;
}

/* ---- the panels ---------------------------------------------------------------------------- */

static void btn_text(lv_obj_t *btn, const char *t)
{
    lv_obj_t *l = lv_obj_get_child(btn, 0);
    if (l) lv_label_set_text(l, t);
}

static void panel_set(hk_t *h, const char *title, const char *sub, const char *a, const char *b)
{
    lv_obj_align(h->p_sub, LV_ALIGN_TOP_MID, 0, 88);
    lv_obj_set_style_text_font(h->p_sub, aos_font_small, 0);
    lv_obj_set_style_text_color(h->p_sub, AOS_C_DIM, 0);
    lv_label_set_text(h->p_title, title);
    lv_label_set_text(h->p_sub, sub ? sub : "");
    if (a) {
        btn_text(h->p_a, a);
        lv_obj_remove_flag(h->p_a, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(h->p_a, LV_OBJ_FLAG_HIDDEN);
    }
    if (b) {
        btn_text(h->p_b, b);
        lv_obj_remove_flag(h->p_b, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(h->p_b, LV_OBJ_FLAG_HIDDEN);
    }
}

static void end_panel(hk_t *h)
{
    const hy_game_t *g = &h->game;
    bool won = hy_winner(g) == h->me;
    char sub[24];
    snprintf(sub, sizeof sub, "%d - %d", g->score[h->me], g->score[1 - h->me]);
    h->rematch = false;
    panel_set(h, won ? _("Ganaste") : _("Perdiste"), sub, _("Revancha"), _("Menú"));
    lv_obj_set_style_text_font(h->p_sub, aos_font_title, 0);
    lv_obj_set_style_text_color(h->p_sub, AOS_C_TEXT, 0);
    lv_obj_align(h->p_sub, LV_ALIGN_TOP_MID, 0, 74);
    lv_obj_set_style_text_color(h->p_title, won ? lv_color_hex(0x19E6FF) : lv_color_hex(0xFF3BD4), 0);
    show_screen(h, SCR_END);
}

static void pause_panel(hk_t *h)
{
    char sub[48];
    if (h->mode == MODE_LINK && h->lk.their_paused && !h->paused) {
        snprintf(sub, sizeof sub, "%s", _("Pausó el otro reloj"));
    } else {
        snprintf(sub, sizeof sub, "%u fps", h->fps);
    }
    panel_set(h, _("Pausa"), sub, _("Seguir"), _("Menú"));
    lv_obj_set_style_text_color(h->p_title, AOS_C_TEXT, 0);
}

static void link_panel(hk_t *h)
{
    const char *t = "", *s = NULL;
    switch (h->lk.status) {
    case LK_SEARCH:    t = _("Buscando al otro reloj..."); break;
    case LK_NOPARTNER: t = _("Sin pareja"); s = _("Apareá los relojes en Enlace"); break;
    case LK_WAIT:      t = _("Esperando al otro reloj..."); s = _("Que abra Hockey y elija Entre dos relojes"); break;
    case LK_GONE:      t = _("Se cortó el enlace"); s = _("El otro reloj dejó el partido"); break;
    default:           t = _("Sin señal del otro reloj"); break;
    }
    if (!h->lk.up) {
        t = _("El enlace no arrancó");
        s = NULL;
    }
    panel_set(h, t, s, NULL, _("Menú"));
    lv_obj_set_style_text_color(h->p_title, AOS_C_TEXT, 0);
}

static void show_screen(hk_t *h, int scr)
{
    h->screen = scr;
    bool menu = scr == SCR_MENU;
    bool panel = scr == SCR_PAUSE || scr == SCR_END || scr == SCR_LINK;
    if (menu) lv_obj_remove_flag(h->menu, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(h->menu, LV_OBJ_FLAG_HIDDEN);
    if (panel) lv_obj_remove_flag(h->panel, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(h->panel, LV_OBJ_FLAG_HIDDEN);
    if (scr == SCR_PLAY) lv_obj_remove_flag(h->pause_btn, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(h->pause_btn, LV_OBJ_FLAG_HIDDEN);
    if (scr != SCR_PLAY) lv_obj_add_flag(h->goal_label, LV_OBJ_FLAG_HIDDEN);
    hy_view_set_dim(&h->view, menu);
    clocks_fast(h, scr == SCR_PLAY);
    if (scr == SCR_PLAY) h->last_ms = aos_hal_uptime_ms();
    h->finger = false;
}

static void menu_stats(hk_t *h)
{
    int32_t w = 0, l = 0;
    char key[16], buf[64];
    snprintf(key, sizeof key, "hockey_w%d", h->level);
    aos_hal_pref_get_i32(key, &w);
    snprintf(key, sizeof key, "hockey_l%d", h->level);
    aos_hal_pref_get_i32(key, &l);
    snprintf(buf, sizeof buf, "%s %d  ·  %s %d", _("Ganados"), (int)w, _("Perdidos"), (int)l);
    lv_label_set_text(h->stats_label, buf);
    lv_label_set_text(h->lvl_label, _(LEVELS[h->level]));
}

static void to_menu(hk_t *h)
{
    if (h->mode == MODE_LINK) link_close(h);
    h->mode = MODE_SOLO;
    h->me = 0;
    h->flip = 1.0f;
    h->paused = false;
    if (h->view.kind != HY_VIEW_SOLO) {
        h->view.score[0] = h->view.score[1] = 0;
        h->view.dim = true;
        hy_view_layout(&h->view, HY_VIEW_SOLO, HY_FY_SOLO);
    }
    hy_game_setup(&h->game, HY_FY_SOLO, HK_GOALS);
    h->score_seen[0] = h->score_seen[1] = 0;
    hy_view_set_score(&h->view, 0, 0);
    menu_stats(h);
    show_screen(h, SCR_MENU);
    push(h);
}

/* ---- buttons -------------------------------------------------------------------------------- */

static void on_solo(lv_event_t *e)
{
    start_solo(lv_event_get_user_data(e));
}

static void on_link(lv_event_t *e)
{
    start_link(lv_event_get_user_data(e));
}

static void on_level(lv_event_t *e)
{
    hk_t *h = lv_event_get_user_data(e);
    int d = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_target(e));
    h->level = (h->level + d + HY_DIFF_N) % HY_DIFF_N;
    if (!h->no_save) aos_hal_pref_set_i32("hockey_lvl", h->level);
    menu_stats(h);
}

static void on_quit(lv_event_t *e)
{
    hk_t *h = lv_event_get_user_data(e);
    h->leave = true;            /* on the next tick, not inside the event */
}

static void on_pause(lv_event_t *e)
{
    hk_t *h = lv_event_get_user_data(e);
    if (h->screen != SCR_PLAY) return;
    h->paused = true;
    pause_panel(h);
    show_screen(h, SCR_PAUSE);
}

static void rematch(hk_t *h)
{
    if (h->mode == MODE_SOLO) {
        start_solo(h);
        return;
    }
    h->rematch = true;
    panel_set(h, _("Revancha"), _("Esperando al otro reloj..."), NULL, _("Menú"));
}

static void on_panel_a(lv_event_t *e)
{
    hk_t *h = lv_event_get_user_data(e);
    if (h->screen == SCR_PAUSE) {
        h->paused = false;
        if (!(h->mode == MODE_LINK && h->lk.their_paused)) show_screen(h, SCR_PLAY);
        else pause_panel(h);
    } else if (h->screen == SCR_END) {
        rematch(h);
    }
}

static void on_panel_b(lv_event_t *e)
{
    aos_hal_log("hockey", "panel: menu");
    to_menu(lv_event_get_user_data(e));
}

/* ---- the finger ----------------------------------------------------------------------------- */

static void on_touch(lv_event_t *e)
{
    hk_t *h = lv_event_get_user_data(e);
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        h->finger = false;
        return;
    }
    lv_indev_t *indev = lv_indev_active();
    if (!indev || h->screen != SCR_PLAY) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    float x, y;
    finger_to_table(h, p.x, p.y, &x, &y);
    uint32_t now = aos_hal_uptime_ms();
    hy_mallet_t *m = &h->game.m[h->me];
    if (code == LV_EVENT_PRESSED || !h->finger) {
        h->f_speed = 2500.0f;
    } else {
        /* glide to the new point in the time until the next one comes: the
         * mallet's speed is the finger's, not a jump at each sample */
        uint32_t dt = now - h->f_ms;
        if (dt < 8) dt = 8;
        if (dt > 60) dt = 60;
        float dx = x - m->x, dy = y - m->y;
        float sp = sqrtf(dx * dx + dy * dy) / (dt / 1000.0f) * 1.15f;
        h->f_speed = sp < 600.0f ? 600.0f : sp > 9000.0f ? 9000.0f : sp;
    }
    h->f_x = x;
    h->f_y = y;
    h->f_ms = now;
    h->finger = true;
}

static bool on_button(aos_app_t *self, void *inst, int action)
{
    (void)self;
    hk_t *h = inst;
    if (action == AOS_BUTTON_CLICK) aos_hal_log("hockey", "button (screen %d)", h->screen);
    if (action != AOS_BUTTON_CLICK) return action == AOS_BUTTON_PRESS && h->screen != SCR_MENU;
    switch (h->screen) {
    case SCR_PLAY:
        h->paused = true;
        pause_panel(h);
        show_screen(h, SCR_PAUSE);
        return true;
    case SCR_PAUSE:
        h->paused = false;
        if (!(h->mode == MODE_LINK && h->lk.their_paused)) show_screen(h, SCR_PLAY);
        return true;
    case SCR_END:
    case SCR_LINK:
        to_menu(h);
        return true;
    default:
        return false;           /* the menu: the button leaves */
    }
}

static bool on_back(aos_app_t *self, void *inst)
{
    (void)self;
    hk_t *h = inst;
    aos_hal_log("hockey", "back (screen %d)", h->screen);
    if (h->screen == SCR_MENU) return false;
    to_menu(h);
    return true;
}

/* ---- one watch ------------------------------------------------------------------------------ */

/* HOCKEY_SCORE="6:6": straight to the end of a match (side 0 first) */
static void dev_score(hk_t *h)
{
    const char *sc = getenv("HOCKEY_SCORE");
    int a = 0, b = 0;
    if (sc && sc[0] && sscanf(sc, "%d:%d", &a, &b) == 2) {
        h->game.score[0] = a;
        h->game.score[1] = b;
    }
}

static void start_solo(hk_t *h)
{
    h->mode = MODE_SOLO;
    h->me = 0;
    h->flip = 1.0f;
    if (h->view.kind != HY_VIEW_SOLO) hy_view_layout(&h->view, HY_VIEW_SOLO, HY_FY_SOLO);
    hy_game_setup(&h->game, HY_FY_SOLO, HK_GOALS);
    h->game.rnd ^= lcg();
    int lv = h->level;
    hy_game_start(&h->game, h->autoplay, h->auto_level, true, lv, 0);
    dev_score(h);
    h->score_seen[0] = h->game.score[0];
    h->score_seen[1] = h->game.score[1];
    h->hits_seen[0] = h->hits_seen[1] = 0;
    h->state_seen = h->game.state;
    hy_view_set_score(&h->view, h->game.score[0], h->game.score[1]);
    trail_reset(h);
    h->paused = false;
    show_screen(h, SCR_PLAY);
    aos_hal_beep(700, 60);
    aos_hal_beep(1050, 90);
}

static void my_hand(hk_t *h, hy_hand_t *hand)
{
    hand->on = h->finger;
    hand->x = h->f_x;
    hand->y = h->f_y;
    hand->speed = h->f_speed;
}

static void step_n(hk_t *h, int n)
{
    hy_hand_t mine;
    my_hand(h, &mine);
    for (int i = 0; i < n; i++) {
        if (h->me == 0) hy_game_step(&h->game, &mine, NULL);
        else hy_game_step(&h->game, NULL, &mine);
    }
}

/* ---- two watches ---------------------------------------------------------------------------- */

static void link_send_hello(hk_t *h)
{
    msg_hello_t m = { .type = MSG_HELLO, .proto = HK_PROTO, .nonce = h->lk.nonce };
    memcpy(m.mac, h->lk.own_mac, 6);
    aos_hal_link_send_partner(&m, sizeof m);
    h->lk.last_hello_ms = aos_hal_uptime_ms();
}

static void link_close(hk_t *h)
{
    if (h->lk.up) {
        uint8_t bye[2] = { MSG_BYE, HK_PROTO };
        for (int i = 0; i < 3; i++) aos_hal_link_send_partner(bye, sizeof bye);
        aos_hal_link_offer("");
        aos_hal_link_stop();
    }
    memset(&h->lk, 0, sizeof h->lk);
}

static void link_begin_match(hk_t *h)
{
    hk_link_t *lk = &h->lk;
    h->me = lk->is_host ? 0 : 1;
    h->flip = lk->is_host ? 1.0f : -1.0f;
    hy_game_setup(&h->game, HY_FY_LINK, HK_GOALS);
    h->game.rnd ^= lcg();
    if (lk->is_host) {
        h->game.solid[1] = false;
        h->game.pending_s = 0.25f;
        hy_game_start(&h->game, h->autoplay, h->auto_level, false, 0, -1);
        dev_score(h);
    } else {
        h->game.follower = true;
        h->game.solid[0] = false;
        hy_game_start(&h->game, false, 0, h->autoplay, h->auto_level, 0);
        h->game.puck_in = false;     /* until the host's first state */
    }
    h->score_seen[0] = h->game.score[0];
    h->score_seen[1] = h->game.score[1];
    h->hits_seen[0] = h->hits_seen[1] = 0;
    h->state_seen = h->game.state;
    h->view.score[0] = h->view.score[1] = -1;
    hy_view_set_score(&h->view, h->game.score[h->me], h->game.score[1 - h->me]);
    lk->status = LK_PLAY;
    lk->st_seen = false;
    lk->ctl_until = 0;
    lk->ctl_wait = false;
    lk->off_x = lk->off_y = 0;
    lk->hits_seen = h->game.hits[1];
    h->rematch = false;
    h->paused = false;
    trail_reset(h);
    aos_hal_log("hockey", "match: %s", lk->is_host ? "host" : "guest");
    show_screen(h, SCR_PLAY);
}

static void start_link(hk_t *h)
{
    hk_link_t *lk = &h->lk;
    memset(lk, 0, sizeof *lk);
    h->mode = MODE_LINK;
    h->me = 0;
    h->flip = 1.0f;
    hy_view_layout(&h->view, HY_VIEW_HALF, HY_FY_LINK);
    hy_game_setup(&h->game, HY_FY_LINK, HK_GOALS);
    h->game.puck_in = false;
    lk->up = aos_hal_link_start();
    lk->start_ms = aos_hal_uptime_ms();
    lk->nonce = lcg() ^ lk->start_ms;
    if (lk->nonce == 0) lk->nonce = 1;
    lk->status = LK_SEARCH;
    lk->rtt = 30.0f;
    if (lk->up) {
        aos_hal_link_offer("hockey");
        aos_link_stats_t st;
        aos_hal_link_stats(&st);
        memcpy(lk->own_mac, st.own_mac, 6);
    }
    link_panel(h);
    show_screen(h, SCR_LINK);
}

static void link_frame_fill(hk_t *h, msg_frame_t *f, uint8_t type, uint32_t now)
{
    hy_game_t *g = &h->game;
    hk_link_t *lk = &h->lk;
    memset(f, 0, sizeof *f);
    f->type = type;
    f->proto = HK_PROTO;
    f->seq = ++lk->seq;
    f->ms = now;
    f->echo = lk->their_ms ? lk->their_ms + (now - lk->their_ms_at) : 0;
    f->mx = q10(g->m[h->me].x);
    f->my = q10(g->m[h->me].y);
    f->flags = (uint8_t)((h->paused ? F_PAUSED : 0) | (h->rematch ? F_REMATCH : 0) | (g->puck_in ? F_PUCK_IN : 0));
}

static void link_send(hk_t *h, uint32_t now)
{
    hy_game_t *g = &h->game;
    hk_link_t *lk = &h->lk;
    msg_frame_t f;
    if (lk->is_host) {
        link_frame_fill(h, &f, MSG_STATE, now);
        f.px = q10(g->px);
        f.py = q10(g->py);
        f.vx = q1(g->pvx);
        f.vy = q1(g->pvy);
        f.score0 = (uint8_t)g->score[0];
        f.score1 = (uint8_t)g->score[1];
        f.state = (uint8_t)g->state;
        f.ack = lk->ack;
        f.serve_side = (uint8_t)g->serve_side;
        f.last_goal = (uint8_t)g->last_goal;
    } else {
        link_frame_fill(h, &f, MSG_INPUT, now);
        if ((int32_t)(lk->ctl_until - now) > 0) {
            f.flags |= F_CTL;
            f.px = q10(g->px);
            f.py = q10(g->py);
            f.vx = q1(g->pvx);
            f.vy = q1(g->pvy);
            lk->ctl_seq = f.seq;
        }
    }
    if (aos_hal_link_send_partner(&f, sizeof f)) lk->frames_out++;
    lk->last_send_ms = now;
}

static void link_rtt(hk_link_t *lk, const msg_frame_t *f, uint32_t now)
{
    lk->their_ms = f->ms;
    lk->their_ms_at = now;
    if (f->echo) {
        uint32_t r = now - f->echo;
        if (r < 2000) lk->rtt += ((float)r - lk->rtt) * 0.15f;
    }
}

/* the host's state on the guest */
static void guest_take_state(hk_t *h, const msg_frame_t *f, uint32_t now)
{
    hy_game_t *g = &h->game;
    hk_link_t *lk = &h->lk;
    if (lk->st_seen && (int16_t)(f->seq - lk->st_seq) <= 0) return;   /* an old one */
    lk->st_seq = f->seq;
    bool first = !lk->st_seen;
    lk->st_seen = true;
    g->score[0] = f->score0;
    g->score[1] = f->score1;
    g->serve_side = f->serve_side;
    g->last_goal = f->last_goal;
    int was = g->state;
    g->state = f->state;
    if (g->state == HY_ST_SERVE && (was == HY_ST_GOAL || was == HY_ST_END)) {
        lk->ctl_until = 0;
        lk->ctl_wait = false;
    }
    /* the host's mallet, for the marker at the top edge */
    g->m[0].x = f->mx * 0.1f;
    g->m[0].y = f->my * 0.1f;
    /* the puck: ours while we play it, and until the host says it took it */
    bool ours = (int32_t)(lk->ctl_until - now) > 0;
    if (!ours && lk->ctl_wait) {
        if ((int16_t)(f->ack - lk->ctl_seq) >= 0 || now - lk->ctl_end_ms > 500) lk->ctl_wait = false;
        else ours = true;
    }
    if (ours && g->state != HY_ST_GOAL && g->state != HY_ST_END) return;
    float ox = g->px + lk->off_x, oy = g->py + lk->off_y;
    bool was_in = g->puck_in;
    g->px = f->px * 0.1f;
    g->py = f->py * 0.1f;
    g->pvx = f->vx;
    g->pvy = f->vy;
    g->puck_in = (f->flags & F_PUCK_IN) != 0;
    if (g->state == HY_ST_PLAY || g->state == HY_ST_PENDING) {
        hy_game_coast(g, (lk->rtt * 0.5f) / 1000.0f);
    }
    float dx = ox - g->px, dy = oy - g->py;
    float d = sqrtf(dx * dx + dy * dy);
    bool visible = was_in && oy < HY_PUCK_R;          /* on the guest's half */
    if (visible && !first && g->state != HY_ST_SERVE) {
        lk->corr_sum += d;
        lk->corr_n++;
        if (d > lk->corr_max) lk->corr_max = d;
        if (d > 90.0f) lk->snaps++;
    }
    if (first || !was_in || d > 90.0f || g->state == HY_ST_SERVE) {
        lk->off_x = lk->off_y = 0;
    } else {
        lk->off_x = dx;
        lk->off_y = dy;
    }
}

/* the guest's input on the host */
static void host_take_input(hk_t *h, const msg_frame_t *f)
{
    hy_game_t *g = &h->game;
    hk_link_t *lk = &h->lk;
    if (lk->in_seq && (int16_t)(f->seq - lk->in_seq) <= 0) return;
    lk->in_seq = f->seq;
    g->m[1].x = f->mx * 0.1f;
    g->m[1].y = f->my * 0.1f;
    /* the guest's puck, unless it is already on this side or this mallet
     * has just touched it: then this watch's own hit wins */
    bool theirs = f->py < 10 * (int16_t)HY_PUCK_R && g->m[0].hit_t > 0.15f;
    if (!(f->flags & F_CTL)) return;
    if (theirs && g->state != HY_ST_GOAL && g->state != HY_ST_END) {
        if (g->state == HY_ST_PENDING) lk->saves++;
        lk->ctl_applied_ms = aos_hal_uptime_ms();
        hy_game_set_puck(g, f->px * 0.1f, f->py * 0.1f, f->vx, f->vy);
        hy_game_coast(g, (lk->rtt * 0.5f) / 1000.0f);
    }
    lk->ack = f->seq;           /* heard, taken or not: the guest stops waiting */
}

static void link_drain(hk_t *h, uint32_t now)
{
    hk_link_t *lk = &h->lk;
    aos_link_frame_t fr;
    while (aos_hal_link_recv(&fr) > 0) {
        if (fr.len < 2 || fr.data[1] != HK_PROTO) continue;
        switch (fr.data[0]) {
        case MSG_HELLO:
            if (fr.len >= sizeof(msg_hello_t)) {
                const msg_hello_t *m = (const msg_hello_t *)fr.data;
                lk->last_rx_ms = now;
                if (lk->got_hello && m->nonce != lk->their_nonce) {
                    /* they left and came back: a new match */
                    aos_hal_log("hockey", "the other watch came back");
                    lk->role_known = false;
                    if (lk->status == LK_PLAY) {
                        lk->status = LK_WAIT;
                        link_panel(h);
                        show_screen(h, SCR_LINK);
                    }
                }
                lk->their_nonce = m->nonce;
                if (!lk->got_hello || !lk->role_known) {
                    lk->got_hello = true;
                    lk->is_host = memcmp(lk->own_mac, m->mac, 6) < 0;
                    lk->role_known = true;
                    link_send_hello(h);         /* answer, so the other decides too */
                    aos_hal_log("hockey", "role: %s", lk->is_host ? "host" : "guest");
                    link_begin_match(h);
                }
            }
            break;
        case MSG_STATE:
        case MSG_INPUT:
            if (fr.len >= sizeof(msg_frame_t) && lk->role_known && lk->status == LK_PLAY) {
                msg_frame_t f;
                memcpy(&f, fr.data, sizeof f);
                bool mine = lk->is_host ? f.type == MSG_INPUT : f.type == MSG_STATE;
                if (!mine) break;
                lk->frames_in++;
                lk->last_rx_ms = now;
                link_rtt(lk, &f, now);
                lk->their_paused = (f.flags & F_PAUSED) != 0;
                lk->their_rematch = (f.flags & F_REMATCH) != 0;
                if (lk->is_host) host_take_input(h, &f);
                else guest_take_state(h, &f, now);
            }
            break;
        case MSG_BYE:
            if (lk->status == LK_PLAY || lk->status == LK_WAIT) {
                aos_hal_log("hockey", "the other watch left");
                lk->status = LK_GONE;
                lk->role_known = false;
                lk->got_hello = false;
                link_panel(h);
                show_screen(h, SCR_LINK);
            }
            break;
        default:
            break;
        }
    }
}

/* the link's part of a tick: hello, partner, the clock of the other side */
static void link_tick(hk_t *h, uint32_t now)
{
    hk_link_t *lk = &h->lk;
    if (!lk->up) return;
    link_drain(h, now);
    switch (lk->status) {
    case LK_SEARCH:
    case LK_NOPARTNER:
    case LK_WAIT: {
        aos_link_partner_t p;
        bool partner = aos_hal_link_partner(&p) && p.valid;
        int st = partner ? LK_WAIT : now - lk->start_ms > 2500 ? LK_NOPARTNER : LK_SEARCH;
        if (st != lk->status) {
            lk->status = st;
            link_panel(h);
        }
        if (partner && now - lk->last_hello_ms > 400) link_send_hello(h);
        break;
    }
    case LK_PLAY: {
        if (now - lk->last_hello_ms > 1000) link_send_hello(h);
        /* 30 a second on a 15 ms tick: every other tick */
        if (now - lk->last_send_ms >= HK_SEND_MS - HK_TICK_MS / 2) link_send(h, now);
        uint32_t quiet = lk->last_rx_ms ? now - lk->last_rx_ms : 0;
        if (quiet > HK_GONE_MS) {
            aos_hal_log("hockey", "nothing from the other watch for %u ms", (unsigned)quiet);
            lk->status = LK_GONE;
            lk->role_known = false;
            lk->got_hello = false;
            link_panel(h);
            show_screen(h, SCR_LINK);
        }
        /* the host starts another when both asked for it */
        hy_game_t *g = &h->game;
        if (lk->is_host && g->state == HY_ST_END && h->rematch && lk->their_rematch) {
            link_begin_match(h);
        }
        if (!lk->is_host && h->screen == SCR_END && g->state != HY_ST_END && h->rematch) {
            link_begin_match(h);        /* the host started the new one */
        }
        /* the other paused, or came back from it */
        if (h->screen == SCR_PLAY && lk->their_paused) {
            pause_panel(h);
            show_screen(h, SCR_PAUSE);
        } else if (h->screen == SCR_PAUSE && !lk->their_paused && !h->paused) {
            show_screen(h, SCR_PLAY);
        }
        break;
    }
    default:
        break;
    }
    if (now - lk->rate_t0 >= 1000) {
        lk->rate_in = lk->frames_in;
        lk->rate_out = lk->frames_out;
        lk->frames_in = lk->frames_out = 0;
        lk->rate_t0 = now;
    }
}

/* the guest after its own steps: did it touch the puck? */
static void guest_after_steps(hk_t *h, uint32_t now)
{
    hk_link_t *lk = &h->lk;
    hy_game_t *g = &h->game;
    /* the puck crossed into the host's half: from there on it is the host's */
    if (lk->ctl_until && g->py > HY_PUCK_R) lk->ctl_until = now;
    if (g->hits[1] != lk->hits_seen) {
        lk->hits_seen = g->hits[1];
        bool had = (int32_t)(lk->ctl_until - now) > 0;
        lk->ctl_until = now + HK_CTL_MS;
        lk->off_x = lk->off_y = 0;
        /* the first touch goes out now, not at the next 33 ms */
        if (!had) link_send(h, now);
    } else if (lk->ctl_until && (int32_t)(lk->ctl_until - now) <= 0 && !lk->ctl_wait) {
        lk->ctl_wait = true;
        lk->ctl_end_ms = now;
        lk->ctl_until = 0;
    }
    /* the smoothing of the drawn puck towards the simulated one */
    float k = 0.80f;
    lk->off_x *= k;
    lk->off_y *= k;
    if (fabsf(lk->off_x) < 0.3f) lk->off_x = 0;
    if (fabsf(lk->off_y) < 0.3f) lk->off_y = 0;
}

/* ---- the tick ------------------------------------------------------------------------------- */

static void stats(hk_t *h, uint32_t now)
{
    if (now - h->stat_t0 < 1000) return;
    uint32_t dt = now - h->stat_t0;
    h->fps = (unsigned)((h->renders * 1000u + dt / 2) / dt);
    unsigned pct = h->frames ? (unsigned)(h->px_sum * 100u / h->frames / (HY_W * HY_H)) : 0;
    if (++h->logs % 5 == 0 && h->screen == SCR_PLAY) {
        uint32_t heap_int = 0, heap_ps = 0;
        aos_hal_heap_info(&heap_int, &heap_ps);
        if (h->mode == MODE_LINK) {
            hk_link_t *lk = &h->lk;
            aos_hal_log("hockey", "fps %u, %u%% of the screen per frame, heap int %u psram %u; %s in %u/s out %u/s rtt %d ms",
                        h->fps, pct, (unsigned)heap_int, (unsigned)heap_ps, lk->is_host ? "host" : "guest",
                        lk->rate_in, lk->rate_out, (int)lk->rtt);
            if (lk->is_host) {
                aos_hal_log("hockey", "saves that came in time: %u", lk->saves);
            } else if (lk->corr_n) {
                /* whole millimetres: a double in a log pulls a helper the firmware does not export */
                aos_hal_log("hockey", "puck on screen corrected by %d mm on average, %d at most, %u snaps",
                            (int)(lk->corr_sum / lk->corr_n + 0.5f), (int)(lk->corr_max + 0.5f), lk->snaps);
                lk->corr_sum = lk->corr_max = 0;
                lk->corr_n = 0;
            }
        } else {
            aos_hal_log("hockey", "fps %u, %u%% of the screen per frame, heap int %u psram %u",
                        h->fps, pct, (unsigned)heap_int, (unsigned)heap_ps);
        }
    }
    h->renders = h->frames = h->px_sum = 0;
    h->stat_t0 = now;
}

static void tick(lv_timer_t *t)
{
    hk_t *h = lv_timer_get_user_data(t);
    if (h->leave) {
        h->leave = false;
        aos_ui_back();
        return;
    }
    uint32_t now = aos_hal_uptime_ms();
    if (h->freeze_at && (int32_t)(now - h->freeze_at) >= 0) return;
    uint32_t dms = now - h->last_ms;
    h->last_ms = now;
    if (dms > 50) dms = 50;

    if (h->mode == MODE_LINK) link_tick(h, now);

    bool running = h->screen == SCR_PLAY || h->screen == SCR_END;
    if (h->mode == MODE_LINK) {
        bool quiet = h->lk.last_rx_ms && now - h->lk.last_rx_ms > HK_LOST_MS;
        if (h->lk.status != LK_PLAY || quiet || h->paused || h->lk.their_paused) running = false;
        if (quiet && h->screen == SCR_PLAY && h->lk.status == LK_PLAY) {
            lv_label_set_text(h->note, _("Sin señal del otro reloj"));
            lv_obj_remove_flag(h->note, LV_OBJ_FLAG_HIDDEN);
        } else if (!quiet) {
            lv_obj_add_flag(h->note, LV_OBJ_FLAG_HIDDEN);
        }
    } else if (h->paused) {
        running = false;
    }

    if (running) {
        h->acc += dms / 1000.0f;
        int n = 0;
        while (h->acc >= HY_DT && n < 12) {
            h->acc -= HY_DT;
            n++;
        }
        if (h->acc > HY_DT) h->acc = 0;
        step_n(h, n);
        if (h->mode == MODE_LINK && !h->lk.is_host) guest_after_steps(h, now);
        sounds(h, now);
        effects(h, now);
        /* the computer playing the other side of a finished match asks for another */
        if (h->auto_again && h->screen == SCR_END && now - h->end_ms > 2500 && !h->rematch) rematch(h);
    } else {
        h->game.nsnd = 0;
        h->acc = 0;
    }

    if (h->screen != SCR_MENU) {
        hy_scene_t s;
        scene(h, &s, now);
        hy_view_frame(&h->view, &s, dms / 1000.0f);
        push(h);
    }
    stats(h, now);
}

/* ---- life cycle ----------------------------------------------------------------------------- */

static lv_obj_t *button(lv_obj_t *parent, const char *text, lv_color_t c, int w, int h, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = aos_button(parent, text, c, cb, ud);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_pad_all(b, 0, 0);
    return b;
}

static void build_menu(hk_t *h)
{
    lv_obj_t *m = lv_obj_create(h->root);
    lv_obj_remove_style_all(m);
    lv_obj_set_size(m, HY_W, HY_H);
    lv_obj_remove_flag(m, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(m, LV_OBJ_FLAG_CLICKABLE);
    h->menu = m;

    lv_obj_t *t = aos_label(m, _("HOCKEY"), aos_font_huge, lv_color_hex(0x19E6FF));
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 46);
    lv_obj_t *s = aos_label(m, _("Partido a 7 goles"), aos_font_small, AOS_C_DIM);
    lv_obj_align(s, LV_ALIGN_TOP_MID, 0, 104);

    lv_obj_t *b = button(m, _("Contra el reloj"), lv_color_hex(0x0B6E8A), 270, 54, on_solo, h);
    lv_obj_align(b, LV_ALIGN_TOP_MID, 0, 136);

    lv_obj_t *l = button(m, LV_SYMBOL_LEFT, AOS_C_CARD2, 54, 46, on_level, h);
    lv_obj_set_user_data(l, (void *)(intptr_t)-1);
    lv_obj_align(l, LV_ALIGN_TOP_MID, -104, 202);
    lv_obj_t *r = button(m, LV_SYMBOL_RIGHT, AOS_C_CARD2, 54, 46, on_level, h);
    lv_obj_set_user_data(r, (void *)(intptr_t)1);
    lv_obj_align(r, LV_ALIGN_TOP_MID, 104, 202);
    h->lvl_label = aos_label_boxed(m, "", aos_font_body, AOS_C_TEXT, 140, 28);
    lv_obj_align(h->lvl_label, LV_ALIGN_TOP_MID, 0, 212);

    h->stats_label = aos_label_boxed(m, "", aos_font_small, AOS_C_DIM, 300, 22);
    lv_obj_align(h->stats_label, LV_ALIGN_TOP_MID, 0, 254);

    lv_obj_t *b2 = button(m, _("Entre dos relojes"), lv_color_hex(0x7A1E6C), 270, 54, on_link, h);
    lv_obj_align(b2, LV_ALIGN_TOP_MID, 0, 292);

    lv_obj_t *hint = aos_label(m, _("El mazo sigue al dedo"), aos_font_small, AOS_C_DIM);
    lv_obj_align(hint, LV_ALIGN_TOP_MID, 0, 378);

    h->menu_exit = aos_label(m, LV_SYMBOL_CLOSE, aos_font_body, AOS_C_DIM);
    lv_obj_set_size(h->menu_exit, 60, 48);
    lv_obj_set_style_text_align(h->menu_exit, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_pad_top(h->menu_exit, 14, 0);
    lv_obj_align(h->menu_exit, LV_ALIGN_TOP_LEFT, 30, 20);
    lv_obj_add_flag(h->menu_exit, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(h->menu_exit, on_quit, LV_EVENT_CLICKED, h);
}

static void build_panel(hk_t *h)
{
    lv_obj_t *p = lv_obj_create(h->root);
    lv_obj_remove_style_all(p);
    lv_obj_set_size(p, 300, 250);
    lv_obj_align(p, LV_ALIGN_TOP_MID, 0, 98);
    lv_obj_set_style_bg_color(p, lv_color_hex(0x0A1220), 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(p, 26, 0);
    lv_obj_set_style_border_color(p, lv_color_hex(0x2A6FB0), 0);
    lv_obj_set_style_border_width(p, 2, 0);
    lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE);
    h->panel = p;

    h->p_title = aos_label(p, "", aos_font_title, AOS_C_TEXT);
    lv_obj_set_width(h->p_title, 280);
    lv_label_set_long_mode(h->p_title, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(h->p_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(h->p_title, LV_ALIGN_TOP_MID, 0, 18);

    h->p_sub = aos_label(p, "", aos_font_small, AOS_C_DIM);
    lv_obj_set_width(h->p_sub, 270);
    lv_label_set_long_mode(h->p_sub, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(h->p_sub, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(h->p_sub, LV_ALIGN_TOP_MID, 0, 88);

    h->p_a = button(p, "", lv_color_hex(0x0B6E8A), 220, 50, on_panel_a, h);
    lv_obj_align(h->p_a, LV_ALIGN_TOP_MID, 0, 128);
    h->p_b = button(p, "", AOS_C_CARD2, 220, 46, on_panel_b, h);
    lv_obj_align(h->p_b, LV_ALIGN_TOP_MID, 0, 188);
    lv_obj_add_flag(p, LV_OBJ_FLAG_HIDDEN);
}

static void *create(aos_app_t *self, lv_obj_t *root)
{
    hk_t *h = calloc(1, sizeof *h);
    if (!h) return NULL;
    h->self = self;
    h->root = root;
    lv_obj_set_style_bg_color(root, lv_color_hex(0x000000), 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);

    const char *ev;
    ev = getenv("HOCKEY_AUTO");
    h->autoplay = ev && (ev[0] == '1' || ev[0] == '2');
    h->auto_again = ev && ev[0] == '2';         /* and asks for a rematch by itself */
    ev = getenv("HOCKEY_FREEZE_GOAL");
    h->freeze_goal = ev && ev[0] == '1';
    ev = getenv("HOCKEY_AUTO_LEVEL");
    h->auto_level = ev && ev[0] ? atoi(ev) : HY_HARD;
    h->no_save = h->autoplay || ((ev = getenv("HOCKEY_SCORE")) && ev[0]);

    int32_t lv = HY_NORMAL;
    aos_hal_pref_get_i32("hockey_lvl", &lv);
    ev = getenv("HOCKEY_LEVEL");
    if (ev && ev[0]) lv = atoi(ev);
    h->level = lv < 0 ? 0 : lv >= HY_DIFF_N ? HY_DIFF_N - 1 : (int)lv;

    s_lcg ^= aos_hal_uptime_ms() * 2654435761u;
    if (!hy_view_init(&h->view)) {
        aos_hal_log("hockey", "out of memory for the table");
        hy_view_free(&h->view);
        lv_obj_t *l = aos_label(root, _("Sin memoria"), aos_font_body, AOS_C_TEXT);
        lv_obj_center(l);
        return h;
    }
    uint32_t t0 = aos_hal_uptime_ms();
    h->view.dim = true;
    hy_view_layout(&h->view, HY_VIEW_SOLO, HY_FY_SOLO);
    aos_hal_log("hockey", "table painted in %u ms", (unsigned)(aos_hal_uptime_ms() - t0));

    h->canvas = lv_canvas_create(root);
    lv_canvas_set_buffer(h->canvas, h->view.fb, HY_W, HY_H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_size(h->canvas, HY_W, HY_H);
    lv_obj_set_pos(h->canvas, 0, 0);
    lv_obj_set_style_radius(h->canvas, 0, 0);
    lv_image_set_antialias(h->canvas, false);
    lv_obj_remove_flag(h->canvas, LV_OBJ_FLAG_CLICKABLE);

    h->touch = lv_obj_create(root);
    lv_obj_remove_style_all(h->touch);
    lv_obj_set_size(h->touch, HY_W, HY_H);
    lv_obj_set_pos(h->touch, 0, 0);
    lv_obj_add_flag(h->touch, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(h->touch, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(h->touch, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(h->touch, on_touch, LV_EVENT_PRESSED, h);
    lv_obj_add_event_cb(h->touch, on_touch, LV_EVENT_PRESSING, h);
    lv_obj_add_event_cb(h->touch, on_touch, LV_EVENT_RELEASED, h);
    lv_obj_add_event_cb(h->touch, on_touch, LV_EVENT_PRESS_LOST, h);

    h->goal_label = aos_label(root, "", aos_font_huge, AOS_C_TEXT);
    lv_obj_add_flag(h->goal_label, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(h->goal_label, LV_OBJ_FLAG_CLICKABLE);

    h->note = aos_label(root, "", aos_font_body, AOS_C_TEXT);
    lv_obj_align(h->note, LV_ALIGN_CENTER, 0, 60);
    lv_obj_add_flag(h->note, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(h->note, LV_OBJ_FLAG_CLICKABLE);

    /* pause: a small pair of bars in the top left, and the button */
    h->pause_btn = aos_label(root, LV_SYMBOL_PAUSE, aos_font_small, lv_color_hex(0x5A7A9A));
    lv_obj_set_size(h->pause_btn, 56, 48);
    lv_obj_set_style_text_align(h->pause_btn, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_pad_top(h->pause_btn, 16, 0);
    lv_obj_set_pos(h->pause_btn, 22, 14);
    lv_obj_add_flag(h->pause_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(h->pause_btn, on_pause, LV_EVENT_CLICKED, h);

    build_menu(h);
    build_panel(h);

    h->disp = lv_display_get_default();
    if (h->disp) lv_display_add_event_cb(h->disp, on_render, LV_EVENT_RENDER_READY, h);
    h->stat_t0 = h->last_ms = aos_hal_uptime_ms();
    h->timer = lv_timer_create(tick, HK_TICK_MS, h);

    h->mode = MODE_SOLO;
    h->flip = 1.0f;
    hy_game_setup(&h->game, HY_FY_SOLO, HK_GOALS);
    menu_stats(h);
    show_screen(h, SCR_MENU);
    push(h);

    ev = getenv("HOCKEY_START");
    if (ev && strcmp(ev, "solo") == 0) start_solo(h);
    else if (ev && strcmp(ev, "link") == 0) start_link(h);
    return h;
}

static void destroy(aos_app_t *self, void *inst)
{
    (void)self;
    hk_t *h = inst;
    if (!h) return;
    if (h->timer) lv_timer_delete(h->timer);
    clocks_fast(h, false);
    if (h->disp) lv_display_remove_event_cb_with_user_data(h->disp, on_render, h);
    if (h->mode == MODE_LINK) link_close(h);
    /* what has our callbacks goes before the context does, and the canvas,
     * which points into our buffer, before the buffer */
    lv_obj_t *objs[] = { h->touch, h->pause_btn, h->menu, h->panel, h->canvas };
    for (unsigned i = 0; i < sizeof objs / sizeof objs[0]; i++) {
        if (objs[i]) lv_obj_delete(objs[i]);
    }
    hy_view_free(&h->view);
    free(h);
}

static void hide(aos_app_t *self, void *inst)
{
    (void)self;
    hk_t *h = inst;
    if (h) clocks_fast(h, false);
}

static bool hockey_init(aos_app_t *app)
{
    app->desc.id       = "demo.hockey";
    app->desc.name     = "Hockey";
    app->desc.icon     = "H";
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = 0x0B4F7A;
    app->desc.color_b  = 0x3A0E4A;
    app->desc.order    = 171;
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN |
                         AOS_APP_FLAG_NO_SWIPE | AOS_APP_FLAG_LONG_DRAG;
    aos_icon_set_ops(app, HOCKEY_ICON, sizeof HOCKEY_ICON);
    app->create  = create;
    app->destroy = destroy;
    app->hide    = hide;
    app->back    = on_back;
    app->button  = on_button;
    return true;
}

AOS_APP_ENTRY(hockey_init);
