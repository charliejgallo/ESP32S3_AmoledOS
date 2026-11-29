/*
 * AmoledOS - Respirar: guided breathing.
 *
 * A flower that opens on the in-breath, stays open while you hold and closes
 * on the out-breath, with the word and the count. Four patterns (4-7-8, box,
 * coherence and one of your own), sessions of one, three or five minutes, a
 * soft tone at every change if you want it, and at the end a summary and
 * the streak of days, kept in the preferences.
 *
 * What it costs: the flower is drawn by hand into a 300x300 RGB565 canvas
 * (rs_flower.c), and since every pixel's colour depends only on where it is,
 * a frame touches nothing but the thin ring between the old edge and the new
 * one, some 8 % of the screen. It is drawn by distance, not by time: a 33 ms
 * timer looks at where the edge should be and draws only once it has moved
 * STEP since the last frame. So the edge never jumps more than about two
 * pixels, the fast middle of an in-breath runs near LVGL's 30 fps, the slow
 * ends of each breath and the holds cost next to nothing, and on average it
 * is 8 to 12 frames a second (4-7-8, box, coherence). tools/rs_harness.c checks every frame against
 * a full repaint and prints the numbers for each pattern.
 *
 * The screen stays on only while a session runs (KEEP_AWAKE set and cleared
 * live); the menus let it time out as usual.
 */
#include "aos_app.h"
#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include "rs_core.h"
#include "rs_flower.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* A flower of six petals, the way the app draws it: six overlapping discs,
 * translucent, so where they cross they are brighter, and a small heart. */
static const uint8_t RESPIRAR_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER,   0, -15, 34, 34, AIC_CIRCLE, AIC_C_TEXT, 150),
    AIC_RECT(AIC_CENTER,  13,  -8, 34, 34, AIC_CIRCLE, AIC_C_TEXT, 150),
    AIC_RECT(AIC_CENTER,  13,   8, 34, 34, AIC_CIRCLE, AIC_C_TEXT, 150),
    AIC_RECT(AIC_CENTER,   0,  15, 34, 34, AIC_CIRCLE, AIC_C_TEXT, 150),
    AIC_RECT(AIC_CENTER, -13,   8, 34, 34, AIC_CIRCLE, AIC_C_TEXT, 150),
    AIC_RECT(AIC_CENTER, -13,  -8, 34, 34, AIC_CIRCLE, AIC_C_TEXT, 150),
    AIC_RECT(AIC_CENTER,   0,   0, 14, 14, AIC_CIRCLE, AIC_C_TEXT, 255),
    AIC_END
};

#define SCR_W        368
#define SCR_H        448
#define CANVAS_X     34
#define CANVAS_Y     74
#define CX           (CANVAS_X + RF_HALF)
#define CY           (CANVAS_Y + RF_HALF)
#define R_MIN        (58 * RF_SUB)
#define FRAME_MS     33                  /* LVGL's own refresh period      */
#define STEP         16                  /* draw once the edge moved 1 px   */

#define C_MINT       0x79D2C2
#define C_TEAL       0x4FC7B5
#define C_BLUE       0x9FB8F0
#define C_LAVENDER   0xB29CF0
#define C_TILE       0x0E1A1C
#define C_TILE_ON    0x123A3C
#define C_EDGE       0x1E3436
#define C_DIM        0x8E8E93
#define C_KEY        0x1C1C1E

typedef enum { SCR_MENU, SCR_EDIT, SCR_RUN, SCR_DONE } scr_t;

static const char *const PAT_NAME[RS_NPATS] = {
    "4-7-8", N_("Caja"), N_("Coherencia"), N_("Propio"),
};
static const char *const PHASE_WORD[RS_NPHASES] = {
    N_("Inhalá"), N_("Sostené"), N_("Exhalá"), N_("Sostené"),
};
static const char *const EDIT_WORD[RS_NPHASES] = {
    N_("Inhalá"), N_("Sostené"), N_("Exhalá"), N_("Sostené vacío"),
};
static const uint32_t PHASE_COLOR[RS_NPHASES] = { C_MINT, C_BLUE, C_LAVENDER, C_BLUE };
/* soft bell tones, one per change: up for the in-breath, down for the out */
static const uint16_t PHASE_HZ[RS_NPHASES] = { 523, 659, 392, 440 };
static const uint16_t PHASE_MS[RS_NPHASES] = { 700, 450, 900, 450 };
static const int MINUTES[3] = { 1, 3, 5 };
static const uint8_t OWN_MIN[RS_NPHASES] = { 1, 0, 1, 0 };
#define OWN_MAX 12

typedef struct {
    aos_app_t   *self;
    lv_obj_t    *root;
    scr_t        scr;
    bool         closing;

    /* what is kept */
    int          pat;
    int          minutes;
    bool         sound;
    rs_pattern_t own;
    rs_streak_t  st;
    int32_t      total_n, total_s;
    bool         time_ok;

    /* menu */
    lv_obj_t *menu, *tile[RS_NPATS], *tile_sub[RS_NPATS], *dur[3], *dur_lbl[3];
    lv_obj_t *snd_btn, *snd_lbl, *streak_lbl;

    /* own pattern */
    lv_obj_t *edit, *edit_val[RS_NPHASES], *edit_cycle;

    /* session */
    lv_obj_t   *run, *canvas, *phase_lbl, *count_lbl, *left_lbl, *pause;
    uint16_t   *fb;
    rf_t       *fl;
    lv_timer_t *timer;
    rs_plan_t   plan;
    uint64_t    t0, pause_at;
    bool        paused;
    int         last_phase, last_count;
    int32_t     last_left;
    uint32_t    breathed_ms;
    uint32_t    speed;           /* development: RESPIRAR_FAST=n runs n times faster */
    int         breaths;
    bool        completed;

    /* measurements, for the log */
    uint32_t    m_frames, m_ms, m_t0;
    uint64_t    m_px;

    /* summary */
    lv_obj_t *done, *done_line, *done_sub, *done_num, *done_txt, *done_more, *done_total;
} rs_app_t;

/* --------------------------------------------------------------------------
 * Preferences
 * -------------------------------------------------------------------------- */

static int32_t pref_i(const char *key, int32_t def)
{
    int32_t v;
    return aos_hal_pref_get_i32(key, &v) ? v : def;
}

static void prefs_load(rs_app_t *a)
{
    a->pat     = (int)pref_i("resp_pat", RS_PAT_478);
    a->minutes = (int)pref_i("resp_min", 3);
    a->sound   = pref_i("resp_snd", 1) != 0;
    if (a->pat < 0 || a->pat >= RS_NPATS) a->pat = RS_PAT_478;
    if (a->minutes != 1 && a->minutes != 3 && a->minutes != 5) a->minutes = 3;

    int32_t own = pref_i("resp_own", 4 | 2 << 8 | 6 << 16 | 0 << 24);
    for (int i = 0; i < RS_NPHASES; i++) {
        int v = (int)((own >> (8 * i)) & 0xFF);
        if (v < OWN_MIN[i]) v = OWN_MIN[i];
        if (v > OWN_MAX) v = OWN_MAX;
        a->own.sec[i] = (uint8_t)v;
    }
    a->st.last_day = pref_i("resp_day", -1);
    a->st.streak   = pref_i("resp_strk", 0);
    a->st.best     = pref_i("resp_best", 0);
    a->st.today_n  = pref_i("resp_nday", 0);
    a->total_n     = pref_i("resp_tot", 0);
    a->total_s     = pref_i("resp_secs", 0);
}

static void prefs_save_choice(rs_app_t *a)
{
    aos_hal_pref_set_i32("resp_pat", a->pat);
    aos_hal_pref_set_i32("resp_min", a->minutes);
    aos_hal_pref_set_i32("resp_snd", a->sound ? 1 : 0);
    int32_t own = 0;
    for (int i = 0; i < RS_NPHASES; i++) {
        own |= (int32_t)a->own.sec[i] << (8 * i);
    }
    aos_hal_pref_set_i32("resp_own", own);
}

static void prefs_save_record(rs_app_t *a)
{
    aos_hal_pref_set_i32("resp_day", a->st.last_day);
    aos_hal_pref_set_i32("resp_strk", a->st.streak);
    aos_hal_pref_set_i32("resp_best", a->st.best);
    aos_hal_pref_set_i32("resp_nday", a->st.today_n);
    aos_hal_pref_set_i32("resp_tot", a->total_n);
    aos_hal_pref_set_i32("resp_secs", a->total_s);
}

static int32_t today(rs_app_t *a)
{
    if (!a->time_ok) {
        a->time_ok = aos_hal_time_is_valid();
        if (!a->time_ok) {
            return -1;
        }
    }
    struct tm tm;
    aos_hal_time_now(&tm);
    return rs_day_number(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
}

/* --------------------------------------------------------------------------
 * Small builders
 * -------------------------------------------------------------------------- */

static lv_obj_t *page(lv_obj_t *root)
{
    lv_obj_t *p = lv_obj_create(root);
    lv_obj_remove_style_all(p);
    lv_obj_set_size(p, SCR_W, SCR_H);
    lv_obj_set_pos(p, 0, 0);
    lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(p, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(p, LV_OBJ_FLAG_HIDDEN);
    return p;
}

static lv_obj_t *text(lv_obj_t *parent, const char *s, const lv_font_t *font, uint32_t color,
                      int x, int y, int w, int h)
{
    lv_obj_t *l = aos_label_boxed(parent, s, font, lv_color_hex(color), w, h);
    lv_obj_set_pos(l, x, y);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

static lv_obj_t *key(lv_obj_t *parent, int x, int y, int w, int h, int radius, uint32_t bg,
                     lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, radius, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_60, LV_STATE_PRESSED);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    return b;
}

static lv_obj_t *key_label(lv_obj_t *k, const char *s, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *l = lv_label_create(k);
    lv_label_set_text(l, s);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_center(l);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

static void timing_text(const rs_pattern_t *p, char *buf, size_t n)
{
    /* "4 · 7 · 8": in, hold if any, out, empty hold if any */
    int len = snprintf(buf, n, "%d", p->sec[RS_IN]);
    if (p->sec[RS_HOLD]) len += snprintf(buf + len, n - (size_t)len, " \xC2\xB7 %d", p->sec[RS_HOLD]);
    len += snprintf(buf + len, n - (size_t)len, " \xC2\xB7 %d", p->sec[RS_OUT]);
    if (p->sec[RS_HOLD2]) snprintf(buf + len, n - (size_t)len, " \xC2\xB7 %d", p->sec[RS_HOLD2]);
}

static void show(rs_app_t *a, scr_t s);

/* --------------------------------------------------------------------------
 * Menu
 * -------------------------------------------------------------------------- */

static void menu_refresh(rs_app_t *a)
{
    for (int i = 0; i < RS_NPATS; i++) {
        bool on = i == a->pat;
        lv_obj_set_style_bg_color(a->tile[i], lv_color_hex(on ? C_TILE_ON : C_TILE), 0);
        lv_obj_set_style_border_color(a->tile[i], lv_color_hex(on ? C_TEAL : C_EDGE), 0);
        char buf[32];
        rs_pattern_t p = rs_pattern(i, &a->own);
        timing_text(&p, buf, sizeof buf);
        if (i == RS_PAT_OWN && on) {
            size_t l = strlen(buf);
            snprintf(buf + l, sizeof buf - l, "  " LV_SYMBOL_EDIT);
        }
        lv_label_set_text(a->tile_sub[i], buf);
    }
    for (int i = 0; i < 3; i++) {
        bool on = MINUTES[i] == a->minutes;
        lv_obj_set_style_bg_color(a->dur[i], lv_color_hex(on ? C_TEAL : C_KEY), 0);
        lv_obj_set_style_text_color(a->dur_lbl[i], lv_color_hex(on ? 0x000000 : 0xFFFFFF), 0);
    }
    lv_label_set_text(a->snd_lbl, a->sound ? LV_SYMBOL_VOLUME_MAX : LV_SYMBOL_MUTE);
    lv_obj_set_style_text_color(a->snd_lbl, lv_color_hex(a->sound ? C_TEAL : C_DIM), 0);

    char buf[96];
    int32_t now = rs_streak_now(&a->st, today(a));
    if (now == 0 && a->st.best == 0) {
        snprintf(buf, sizeof buf, "%s", _("Todavía sin racha"));
    } else {
        snprintf(buf, sizeof buf, now == 1 ? _("Racha: %d día") : _("Racha: %d días"), (int)now);
        size_t l = strlen(buf);
        snprintf(buf + l, sizeof buf - l, "  \xC2\xB7  ");
        l = strlen(buf);
        snprintf(buf + l, sizeof buf - l, _("mejor: %d"), (int)a->st.best);
    }
    lv_label_set_text(a->streak_lbl, buf);
}

static void tile_cb(lv_event_t *e)
{
    rs_app_t *a = lv_event_get_user_data(e);
    lv_obj_t *t = lv_event_get_current_target(e);
    for (int i = 0; i < RS_NPATS; i++) {
        if (t == a->tile[i]) {
            bool again = a->pat == i;
            a->pat = i;
            prefs_save_choice(a);
            if (i == RS_PAT_OWN && again) {
                show(a, SCR_EDIT);
                return;
            }
        }
    }
    menu_refresh(a);
}

static void dur_cb(lv_event_t *e)
{
    rs_app_t *a = lv_event_get_user_data(e);
    lv_obj_t *t = lv_event_get_current_target(e);
    for (int i = 0; i < 3; i++) {
        if (t == a->dur[i]) {
            a->minutes = MINUTES[i];
        }
    }
    prefs_save_choice(a);
    menu_refresh(a);
}

static void snd_cb(lv_event_t *e)
{
    rs_app_t *a = lv_event_get_user_data(e);
    a->sound = !a->sound;
    prefs_save_choice(a);
    menu_refresh(a);
    if (a->sound) {
        aos_hal_beep(PHASE_HZ[RS_IN], PHASE_MS[RS_IN]);
    }
}

static void start_session(rs_app_t *a);

static void start_cb(lv_event_t *e)
{
    start_session(lv_event_get_user_data(e));
}

static void build_menu(rs_app_t *a)
{
    a->menu = page(a->root);
    text(a->menu, _("Respirar"), aos_font_title, C_MINT, 0, 18, SCR_W, 36);

    for (int i = 0; i < RS_NPATS; i++) {
        int x = 16 + (i % 2) * 172, y = 64 + (i / 2) * 80;
        lv_obj_t *t = key(a->menu, x, y, 164, 72, 18, C_TILE, tile_cb, a);
        lv_obj_set_style_border_width(t, 2, 0);
        lv_obj_set_style_border_color(t, lv_color_hex(C_EDGE), 0);
        a->tile[i] = t;
        lv_obj_t *n = text(t, _(PAT_NAME[i]), aos_font_body, 0xFFFFFF, 0, 10, 160, 26);
        (void)n;
        a->tile_sub[i] = text(t, "", aos_font_small, C_DIM, 0, 40, 160, 22);
    }

    for (int i = 0; i < 3; i++) {
        a->dur[i] = key(a->menu, 16 + i * 116, 230, 104, 52, 26, C_KEY, dur_cb, a);
        char buf[24];
        snprintf(buf, sizeof buf, _("%d min"), MINUTES[i]);
        a->dur_lbl[i] = key_label(a->dur[i], buf, aos_font_body, 0xFFFFFF);
    }

    a->snd_btn = key(a->menu, 16, 298, 88, 80, 28, C_KEY, snd_cb, a);
    a->snd_lbl = key_label(a->snd_btn, LV_SYMBOL_VOLUME_MAX, aos_font_title, C_TEAL);

    lv_obj_t *go = key(a->menu, 116, 298, 236, 80, 40, C_TEAL, start_cb, a);
    key_label(go, _("Empezar"), aos_font_title, 0x000000);

    a->streak_lbl = text(a->menu, "", aos_font_small, C_DIM, 20, 398, SCR_W - 40, 22);
}

/* --------------------------------------------------------------------------
 * Own pattern
 * -------------------------------------------------------------------------- */

static void edit_refresh(rs_app_t *a)
{
    int cycle = 0;
    for (int i = 0; i < RS_NPHASES; i++) {
        char buf[8];
        snprintf(buf, sizeof buf, "%d", a->own.sec[i]);
        lv_label_set_text(a->edit_val[i], buf);
        cycle += a->own.sec[i];
    }
    char buf[48];
    snprintf(buf, sizeof buf, _("Un ciclo: %d s"), cycle);
    lv_label_set_text(a->edit_cycle, buf);
}

static void edit_cb(lv_event_t *e)
{
    rs_app_t *a = lv_event_get_user_data(e);
    lv_obj_t *t = lv_event_get_current_target(e);
    int code = (int)(intptr_t)lv_obj_get_user_data(t);
    int i = code >> 1, d = (code & 1) ? 1 : -1;
    int v = a->own.sec[i] + d;
    if (v < OWN_MIN[i]) v = OWN_MIN[i];
    if (v > OWN_MAX) v = OWN_MAX;
    a->own.sec[i] = (uint8_t)v;
    edit_refresh(a);
}

static void edit_done_cb(lv_event_t *e)
{
    rs_app_t *a = lv_event_get_user_data(e);
    prefs_save_choice(a);
    show(a, SCR_MENU);
}

static void build_edit(rs_app_t *a)
{
    a->edit = page(a->root);
    text(a->edit, _("Propio"), aos_font_title, C_MINT, 0, 18, SCR_W, 36);
    for (int i = 0; i < RS_NPHASES; i++) {
        int y = 66 + i * 66;
        lv_obj_t *w = text(a->edit, _(EDIT_WORD[i]), aos_font_body, PHASE_COLOR[i],
                           16, y + 16, 156, 26);
        lv_obj_set_style_text_align(w, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_t *m = key(a->edit, 176, y, 56, 56, 28, C_KEY, edit_cb, a);
        lv_obj_set_user_data(m, (void *)(intptr_t)(i << 1));
        key_label(m, LV_SYMBOL_MINUS, aos_font_body, 0xFFFFFF);
        a->edit_val[i] = text(a->edit, "", aos_font_title, 0xFFFFFF, 234, y + 12, 60, 34);
        lv_obj_t *p = key(a->edit, 296, y, 56, 56, 28, C_KEY, edit_cb, a);
        lv_obj_set_user_data(p, (void *)(intptr_t)(i << 1 | 1));
        key_label(p, LV_SYMBOL_PLUS, aos_font_body, 0xFFFFFF);
    }
    lv_obj_t *ok = key(a->edit, 96, 334, 176, 52, 26, C_TEAL, edit_done_cb, a);
    key_label(ok, _("Listo"), aos_font_body, 0x000000);
    a->edit_cycle = text(a->edit, "", aos_font_small, C_DIM, 20, 398, SCR_W - 40, 22);
}

/* --------------------------------------------------------------------------
 * Session
 * -------------------------------------------------------------------------- */

static void invalidate_rect(rs_app_t *a, const rf_rect_t *r)
{
    lv_area_t ar = {
        CANVAS_X + r->x1, CANVAS_Y + r->y1, CANVAS_X + r->x2, CANVAS_Y + r->y2,
    };
    lv_obj_invalidate_area(a->canvas, &ar);
}

static void set_keep_awake(rs_app_t *a, bool on)
{
    if (on) {
        a->self->desc.flags |= AOS_APP_FLAG_KEEP_AWAKE;
    } else {
        a->self->desc.flags &= ~(uint32_t)AOS_APP_FLAG_KEEP_AWAKE;
    }
}

static void log_measure(rs_app_t *a, const char *when)
{
    uint32_t secs = ((uint32_t)aos_hal_uptime_ms() - a->m_t0) / 1000u;
    if (secs == 0 || a->m_frames == 0) {
        return;
    }
    uint32_t pct10 = (uint32_t)(a->m_px * 1000u / a->m_frames / (SCR_W * SCR_H));
    aos_hal_log("respirar", "%s: %u frames in %u s (%u.%u/s), %u.%u %% of the screen each, "
                "%u ms drawing the flower",
                when, (unsigned)a->m_frames, (unsigned)secs,
                (unsigned)(a->m_frames * 10u / secs / 10u), (unsigned)(a->m_frames * 10u / secs % 10u),
                (unsigned)(pct10 / 10u), (unsigned)(pct10 % 10u), (unsigned)a->m_ms);
}

static void set_phase_text(rs_app_t *a, int phase)
{
    if (phase < 0) {
        lv_label_set_text(a->phase_lbl, _("Preparate"));
        lv_obj_set_style_text_color(a->phase_lbl, lv_color_hex(C_DIM), 0);
    } else if (phase < RS_NPHASES) {
        lv_label_set_text(a->phase_lbl, _(PHASE_WORD[phase]));
        lv_obj_set_style_text_color(a->phase_lbl, lv_color_hex(PHASE_COLOR[phase]), 0);
    }
}

static void set_left_text(rs_app_t *a, int32_t secs)
{
    char buf[16];
    snprintf(buf, sizeof buf, "%d:%02d", (int)(secs / 60), (int)(secs % 60));
    lv_label_set_text(a->left_lbl, buf);
}

static void start_session(rs_app_t *a)
{
    if (!a->fl) {
        return;
    }
    rs_pattern_t p = rs_pattern(a->pat, &a->own);
    rs_plan(&a->plan, &p, a->minutes);

    rf_full(a->fl, 0);
    lv_obj_invalidate(a->canvas);
    a->t0 = aos_hal_uptime_ms();
    a->paused = false;
    a->last_phase = -2;
    a->last_count = -1;
    a->last_left  = -1;
    a->breathed_ms = 0;
    a->breaths = 0;
    a->completed = false;
    a->m_frames = 0;
    a->m_px = 0;
    a->m_ms = 0;
    a->m_t0 = (uint32_t)a->t0;
    lv_obj_add_flag(a->pause, LV_OBJ_FLAG_HIDDEN);
    show(a, SCR_RUN);
}

static void finish(rs_app_t *a, bool completed);

static void frame_cb(lv_timer_t *t)
{
    rs_app_t *a = lv_timer_get_user_data(t);
    if (a->closing || a->scr != SCR_RUN || a->paused || !a->fl) {
        return;
    }
    uint64_t now = aos_hal_uptime_ms();
    uint32_t ms = (uint32_t)(now - a->t0) * a->speed;
    rs_moment_t m;
    rs_at(&a->plan, ms, &m);

    if (m.done) {
        a->breaths = a->plan.cycles;
        a->breathed_ms = a->plan.total_ms;
        finish(a, true);
        return;
    }
    a->breathed_ms = ms > RS_LEAD_MS ? ms - RS_LEAD_MS : 0;
    a->breaths = m.phase < 0 ? 0 : m.cycle + (m.phase > RS_OUT ? 1 : 0);

    /* the flower, by distance */
    int32_t r = rs_radius(&m, ms, R_MIN, RF_R_MAX);
    int32_t d = r - rf_radius(a->fl);
    if (d < 0) d = -d;
    bool still = m.phase == RS_HOLD || m.phase == RS_HOLD2;
    if (d >= STEP || (d > 0 && still)) {
        rf_rect_t rects[RF_MAX_RECTS];
        uint32_t t_draw = (uint32_t)aos_hal_uptime_ms();
        int n = rf_step(a->fl, r, rects);
        a->m_ms += (uint32_t)aos_hal_uptime_ms() - t_draw;
        for (int i = 0; i < n; i++) {
            invalidate_rect(a, &rects[i]);
        }
        a->m_frames++;
        a->m_px += rf_last_pixels(a->fl);
    }

    /* the words, only when they change */
    if (m.phase != a->last_phase) {
        set_phase_text(a, m.phase);
        if (a->sound && m.phase >= 0 && m.phase < RS_NPHASES) {
            aos_hal_beep(PHASE_HZ[m.phase], PHASE_MS[m.phase]);
        }
        a->last_phase = m.phase;
    }
    if (m.count != a->last_count) {
        char buf[8];
        snprintf(buf, sizeof buf, "%d", m.count);
        lv_label_set_text(a->count_lbl, buf);
        lv_obj_set_style_text_opa(a->count_lbl, m.phase < 0 ? LV_OPA_60 : LV_OPA_COVER, 0);
        a->last_count = m.count;
    }
    int32_t left = (int32_t)((m.left_ms + 999) / 1000);
    if (left != a->last_left) {
        set_left_text(a, left);
        a->last_left = left;
    }
    if (a->m_frames && ((uint32_t)now - a->m_t0) >= 60000u) {
        log_measure(a, "last minute");
        a->m_frames = 0;
        a->m_px = 0;
        a->m_ms = 0;
        a->m_t0 = (uint32_t)now;
    }
}

static void pause_set(rs_app_t *a, bool on)
{
    if (on == a->paused) {
        return;
    }
    uint64_t now = aos_hal_uptime_ms();
    if (on) {
        a->pause_at = now;
        lv_obj_remove_flag(a->pause, LV_OBJ_FLAG_HIDDEN);
    } else {
        a->t0 += now - a->pause_at;
        a->m_t0 += (uint32_t)(now - a->pause_at);
        lv_obj_add_flag(a->pause, LV_OBJ_FLAG_HIDDEN);
    }
    a->paused = on;
}

static void run_tap_cb(lv_event_t *e)
{
    pause_set(lv_event_get_user_data(e), true);
}

static void resume_cb(lv_event_t *e)
{
    pause_set(lv_event_get_user_data(e), false);
}

static void stop_cb(lv_event_t *e)
{
    finish(lv_event_get_user_data(e), false);
}

static void build_run(rs_app_t *a)
{
    a->run = page(a->root);

    a->canvas = lv_canvas_create(a->run);
    lv_canvas_set_buffer(a->canvas, a->fb, RF_BOX, RF_BOX, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_size(a->canvas, RF_BOX, RF_BOX);
    lv_obj_set_pos(a->canvas, CANVAS_X, CANVAS_Y);
    lv_obj_set_style_radius(a->canvas, 0, 0);
    lv_image_set_antialias(a->canvas, false);
    lv_obj_remove_flag(a->canvas, LV_OBJ_FLAG_CLICKABLE);

    a->phase_lbl = text(a->run, "", aos_font_title, C_MINT, 0, 24, SCR_W, 36);
    a->count_lbl = text(a->run, "", aos_font_huge, 0xF2FBF9, CX - 60, CY - 30, 120, 60);
    a->left_lbl  = text(a->run, "", aos_font_body, C_DIM, 0, 392, SCR_W, 28);

    /* the whole screen listens: a tap pauses */
    lv_obj_t *touch = lv_obj_create(a->run);
    lv_obj_remove_style_all(touch);
    lv_obj_set_size(touch, SCR_W, SCR_H);
    lv_obj_add_flag(touch, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(touch, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(touch, run_tap_cb, LV_EVENT_CLICKED, a);

    /* the pause card, on top of everything */
    a->pause = lv_obj_create(a->run);
    lv_obj_remove_style_all(a->pause);
    lv_obj_set_size(a->pause, SCR_W, SCR_H);
    lv_obj_set_style_bg_color(a->pause, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(a->pause, LV_OPA_80, 0);
    lv_obj_add_flag(a->pause, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(a->pause, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(a->pause, LV_OBJ_FLAG_HIDDEN);
    text(a->pause, _("Pausa"), aos_font_title, 0xFFFFFF, 0, 140, SCR_W, 36);
    lv_obj_t *go = key(a->pause, 64, 200, 240, 64, 32, C_TEAL, resume_cb, a);
    key_label(go, _("Seguir"), aos_font_body, 0x000000);
    lv_obj_t *st = key(a->pause, 64, 280, 240, 64, 32, C_KEY, stop_cb, a);
    key_label(st, _("Terminar"), aos_font_body, 0xFFFFFF);
}

/* --------------------------------------------------------------------------
 * Summary
 * -------------------------------------------------------------------------- */

static void again_cb(lv_event_t *e)
{
    start_session(lv_event_get_user_data(e));
}

static void menu_cb(lv_event_t *e)
{
    show(lv_event_get_user_data(e), SCR_MENU);
}

static void build_done(rs_app_t *a)
{
    a->done = page(a->root);
    text(a->done, _("Listo"), aos_font_title, C_MINT, 0, 22, SCR_W, 36);
    a->done_line = text(a->done, "", aos_font_body, 0xFFFFFF, 0, 70, SCR_W, 28);
    a->done_sub  = text(a->done, "", aos_font_small, C_DIM, 0, 100, SCR_W, 22);
    a->done_num  = text(a->done, "", aos_font_huge, C_LAVENDER, 0, 140, SCR_W, 60);
    a->done_txt  = text(a->done, "", aos_font_body, 0xFFFFFF, 10, 206, SCR_W - 20, 28);
    a->done_more = text(a->done, "", aos_font_small, C_DIM, 10, 240, SCR_W - 20, 22);

    lv_obj_t *ag = key(a->done, 16, 300, 164, 64, 32, C_TEAL, again_cb, a);
    key_label(ag, _("Otra vez"), aos_font_body, 0x000000);
    lv_obj_t *mn = key(a->done, 188, 300, 164, 64, 32, C_KEY, menu_cb, a);
    key_label(mn, _("Menú"), aos_font_body, 0xFFFFFF);

    a->done_total = text(a->done, "", aos_font_small, C_DIM, 20, 398, SCR_W - 40, 22);
}

static void finish(rs_app_t *a, bool completed)
{
    if (a->paused) {
        uint64_t now = aos_hal_uptime_ms();
        a->t0 += now - a->pause_at;
        a->m_t0 += (uint32_t)(now - a->pause_at);
        a->paused = false;
    }
    log_measure(a, completed ? "session" : "session cut short");
    a->completed = completed;
    if (completed && a->sound) {
        aos_hal_beep(523, 450);
        aos_hal_beep(659, 450);
        aos_hal_beep(784, 900);
    }

    uint32_t secs = a->breathed_ms / 1000u;
    int32_t day = today(a);
    bool counts = secs >= RS_MIN_COUNTED;
    if (counts) {
        a->total_n++;
        a->total_s += (int32_t)secs;
        if (day >= 0) {
            rs_streak_count(&a->st, day);
        }
        prefs_save_record(a);
    }

    char buf[96];
    int len = snprintf(buf, sizeof buf, "%d:%02d  \xC2\xB7  ", (int)(secs / 60), (int)(secs % 60));
    snprintf(buf + len, sizeof buf - (size_t)len,
             a->breaths == 1 ? _("%d respiración") : _("%d respiraciones"), a->breaths);
    lv_label_set_text(a->done_line, buf);
    char tm[32];
    rs_pattern_t p = rs_pattern(a->pat, &a->own);
    timing_text(&p, tm, sizeof tm);
    snprintf(buf, sizeof buf, "%s  (%s)", _(PAT_NAME[a->pat]), tm);
    lv_label_set_text(a->done_sub, buf);

    int32_t now = rs_streak_now(&a->st, day);
    if (day < 0) {
        lv_label_set_text(a->done_num, "");
        lv_label_set_text(a->done_txt, _("Sin hora no hay racha"));
    } else {
        snprintf(buf, sizeof buf, "%d", (int)now);
        lv_label_set_text(a->done_num, buf);
        lv_label_set_text(a->done_txt, now == 1 ? _("día seguido") : _("días seguidos"));
    }
    if (!counts) {
        lv_label_set_text(a->done_more, _("Menos de un minuto: no suma a la racha"));
    } else if (day >= 0) {
        snprintf(buf, sizeof buf, _("Mejor racha: %d"), (int)a->st.best);
        size_t l = strlen(buf);
        snprintf(buf + l, sizeof buf - l, "  \xC2\xB7  ");
        l = strlen(buf);
        snprintf(buf + l, sizeof buf - l, _("hoy: %d"), (int)a->st.today_n);
        lv_label_set_text(a->done_more, buf);
    } else {
        lv_label_set_text(a->done_more, "");
    }
    snprintf(buf, sizeof buf, a->total_n == 1 ? _("En total: %d sesión, %d min")
                                              : _("En total: %d sesiones, %d min"),
             (int)a->total_n, (int)(a->total_s / 60));
    lv_label_set_text(a->done_total, buf);

    show(a, SCR_DONE);
}

/* --------------------------------------------------------------------------
 * Screens and life cycle
 * -------------------------------------------------------------------------- */

static void show(rs_app_t *a, scr_t s)
{
    a->scr = s;
    lv_obj_t *pages[] = { a->menu, a->edit, a->run, a->done };
    for (int i = 0; i < 4; i++) {
        if (i == (int)s) {
            lv_obj_remove_flag(pages[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(pages[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (s == SCR_MENU) {
        menu_refresh(a);
    } else if (s == SCR_EDIT) {
        edit_refresh(a);
    }
    set_keep_awake(a, s == SCR_RUN);
    if (s == SCR_RUN) {
        lv_timer_resume(a->timer);
    } else {
        lv_timer_pause(a->timer);
    }
}

static void *respirar_create(aos_app_t *self, lv_obj_t *root)
{
    rs_app_t *a = rf_ps_calloc(sizeof *a);                       /* PSRAM */
    if (!a) {
        return NULL;
    }
    a->self = self;
    a->root = root;
    a->time_ok = aos_hal_time_is_valid();
    prefs_load(a);

    lv_obj_set_style_bg_color(root, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);

    a->fb = rf_ps_calloc((size_t)RF_BOX * RF_BOX * sizeof(uint16_t));
    a->fl = a->fb ? rf_create(a->fb) : NULL;
    if (!a->fl) {
        aos_hal_log("respirar", "no memory for the flower");
    }

    build_menu(a);
    build_edit(a);
    if (a->fb) {
        build_run(a);
    } else {
        a->run = page(root);
    }
    build_done(a);

    a->timer = lv_timer_create(frame_cb, FRAME_MS, a);
    show(a, SCR_MENU);

    /* development switches: RESPIRAR_FAST=n runs sessions n times faster,
     * RESPIRAR_RUN=1 starts one straight away */
    a->speed = 1;
    const char *fast = getenv("RESPIRAR_FAST");
    if (fast && fast[0] >= '1' && fast[0] <= '9') {
        a->speed = (uint32_t)atoi(fast);
    }
    const char *dev = getenv("RESPIRAR_RUN");
    if (dev && dev[0] == '1') {
        start_session(a);
    }
    return a;
}

static void respirar_destroy(aos_app_t *self, void *inst)
{
    rs_app_t *a = inst;
    a->closing = true;
    set_keep_awake(a, false);
    if (a->timer) {
        lv_timer_delete(a->timer);
    }
    lv_obj_clean(self->root);
    rf_destroy(a->fl);
    free(a->fb);
    free(a);
}

static bool respirar_back(aos_app_t *self, void *inst)
{
    (void)self;
    rs_app_t *a = inst;
    switch (a->scr) {
    case SCR_EDIT:
        prefs_save_choice(a);
        show(a, SCR_MENU);
        return true;
    case SCR_RUN:
        if (a->paused) {
            finish(a, false);
        } else {
            pause_set(a, true);
        }
        return true;
    case SCR_DONE:
        show(a, SCR_MENU);
        return true;
    default:
        return false;
    }
}

static bool respirar_init(aos_app_t *app)
{
    app->desc.id       = "demo.respirar";
    app->desc.name     = "Respirar";
    app->desc.icon     = "Rs";
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = 0x12867F;
    app->desc.color_b  = 0x26388A;
    app->desc.flags    = AOS_APP_FLAG_FULLSCREEN;
    app->desc.order    = 236;
    aos_icon_set_ops(app, RESPIRAR_ICON, sizeof RESPIRAR_ICON);

    app->create  = respirar_create;
    app->destroy = respirar_destroy;
    app->back    = respirar_back;
    return true;
}

AOS_APP_ENTRY(respirar_init);
