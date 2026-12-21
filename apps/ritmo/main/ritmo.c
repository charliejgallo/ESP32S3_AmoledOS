/*
 * RITMO - notes that come down to the beat, touched in time
 *
 * Five songs of our own, synthesised on the watch, each in three
 * difficulties. The notes come down four lanes of a neon highway and are
 * touched when they cross the line: Perfect, Good, Early or Late, or a
 * miss; long notes are held, doubles take two fingers. Combo, score,
 * records per song and difficulty.
 *
 * The time is the sound's. The music is written into the streaming speaker
 * (aos_hal_spk_*) about 150 ms ahead, and where the song is NOW is what was
 * written less what is still queued less the codec's own delay: a smoothed
 * clock, the Metronomo's (apps/metronomo, heard_pos()). The notes are drawn
 * and judged on that clock, never on a timer. The touch samples carry the
 * time they were read (aos_hal_touch_frames), so a press is judged at the
 * moment it happened, not when the frame got to it. What the clock cannot
 * know (the speaker's latency beyond the ring, the touch chip's, the ear's)
 * the calibration measures: the user taps along to clicks and the median
 * offset is kept and taken off every press and every frame.
 *
 * The frame does not go through LVGL (APP-GUIDE 6.8): rt_draw renders into
 * a PSRAM buffer in the panel's byte order and aos_hal_display_blit() pushes
 * it, 30 frames a second at most, from the same LVGL timer that feeds the
 * speaker and reads the touches. In the simulator there is no blit: a
 * canvas shows the same frame. The menus, the pause card and the results
 * are LVGL objects.
 *
 * Files: rt_songs.c (the five songs), rt_song.c (events and note maps),
 * rt_synth.c (the sound), rt_draw.c (the picture).
 */
#include "rt_draw.h"
#include "rt_song.h"

#include "aos_app.h"
#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef AOS_SIM_BUILTIN
#include <time.h>
#endif

#define TICK_MS       5
#define FRAME_MS      33                /* 30 frames a second at most */
#define LEAD_MS       150               /* the speaker's ring is kept this far ahead */
/* The ring's tail to the air: the I2S DMA buffers and the codec, which the
 * HAL does not report (there is no aos_hal_spk_latency_ms, and the firmware
 * session chose not to add one: it is a constant of the board). 30 ms is the
 * Metronomo's figure; whatever the board really has, the calibration takes
 * off, either way (taps up to 250 ms early or late count). Once Charlie has
 * calibrated on the watch, the default can move toward what it measured. */
#define OUT_LAT_MS    30
#define VIS_LEAD_MS   20                /* a frame reaches the panel this much after it is drawn */
#define PREROLL_MS    2000              /* silence before the music: the first notes come in */
#define REWIND_MS     2000              /* resuming goes back this much */
#define PCM_CHUNK     320               /* written 20 ms at a time: queued() stays fine-grained */
#define MAX_NOTES_ALL 1100
#define CAL_BPM       100
#define CAL_TAPS      16
#define CAL_BEATS     (CAL_TAPS + 6)
#define CAL_RANGE     200               /* the scale's ends, ms */

#define C_BG          0x000000
#define C_CARD        0x0B0B14
#define C_DIM         0x8A8FA8
#define C_TEXT        0xFFFFFF
#define C_PINK        0xFF2BD6
#define C_CYAN        0x22E4FF

enum { ST_MENU, ST_SONG, ST_PLAY, ST_PAUSE, ST_OVER, ST_CAL };

/* the windows, ms either side: perfect, good, still a hit */
static const int16_t WIN[RT_DIFFS][3] = { { 55, 100, 150 }, { 45, 90, 140 }, { 40, 80, 130 } };
static const int16_t APPROACH[RT_DIFFS] = { 1900, 1500, 1200 };
static const int16_t SCORE[J_N] = { 0, 300, 200, 100, 100, 0 };
static const int16_t ACC[J_N] = { 0, 100, 70, 40, 40, 0 };

static const char *const DIFF_NAME[RT_DIFFS] = { N_("Fácil"), N_("Normal"), N_("Difícil") };

typedef struct {
    aos_app_t *self;
    lv_obj_t  *root;
    lv_timer_t *timer;
    int        state;
    bool       closing, want_exit;

    /* the frame */
    uint16_t  *fb[2];
    int        fb_next;
    uint16_t  *cv;                      /* the simulator's canvas, native byte order */
    lv_obj_t  *canvas;
    bool       use_canvas;
    rt_art_t   art;
    uint32_t   next_frame;

    /* the song */
    rt_song_t  song;
    bool       built;
    int        song_i, diff;
    uint8_t   *nstate;
    bool       doubles;

    /* the sound and its clock */
    bool       spk;
    int16_t    pcm[PCM_CHUNK];
    int32_t    pos;                     /* the next song sample to write */
    float      lag;
    uint32_t   lag_ms;
    int32_t    lag_pos;
    bool       lag_ok;
    uint32_t   clk_ms;                  /* when the clock was last read */
    float      clk_song;                /* the song's ms at clk_ms */
    uint32_t   wall0;                   /* no speaker: the song runs on this */
    int32_t    paused_at;

    /* the game */
    int        first;
    bool       down[RT_LANES];
    int        holding[RT_LANES];
    int32_t    burst_t[RT_LANES];
    uint8_t    burst_j[RT_LANES];
    int        judge;
    int32_t    judge_t;
    int        score, combo, max_combo;
    int        count[J_N];
    int        holds_ok, holds_broken;
    int32_t    acc_sum;
    uint32_t   tseq;
    bool       touch_pause;
    int32_t    cal;                     /* ms taken off every press and frame */

    /* records */
    int32_t    best[RT_SONGS][RT_DIFFS];
    int32_t    best_acc[RT_SONGS][RT_DIFFS];
    bool       new_best;

    /* calibration */
    int16_t    cal_off[CAL_TAPS];
    int        cal_n;
    int        cal_last_beat;
    int32_t    cal_result;
    bool       cal_done;

    /* panels */
    lv_obj_t  *p_menu, *p_song, *p_pause, *p_over, *p_cal;
    lv_obj_t  *row_rank[RT_SONGS][RT_DIFFS];
    lv_obj_t  *menu_cal;
    lv_obj_t  *s_name, *s_info, *s_rec[RT_DIFFS], *s_notes[RT_DIFFS], *s_cal;
    lv_obj_t  *o_title, *o_rank, *o_score, *o_best, *o_lines;
    lv_obj_t  *c_count, *c_hint, *c_result, *c_prev, *c_ticks[CAL_TAPS], *c_buttons, *c_fine;

    /* development */
    bool       autoplay, autoplay_human;
    int        autostart_song, autostart_diff;
    bool       autostart_cal;
    bool       chain;                   /* RITMO_START=all: every song and difficulty */
    uint32_t   chain_at;
    int32_t    freeze_at;
    uint32_t   rnd, rnd_seed;

    /* measurement */
    uint32_t   m_t0, m_frames, m_render_us, m_blit_us, m_render_max;
} app_t;

/* --------------------------------------------------------------------------
 * Small things
 * -------------------------------------------------------------------------- */

static uint32_t now_ms(void)
{
    return (uint32_t)aos_hal_uptime_ms();
}

/* microseconds, for timing a frame: the CPU's cycle counter on the board */
static uint32_t us_now(void)
{
#ifdef AOS_SIM_BUILTIN
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000000u + ts.tv_nsec / 1000);
#else
    uint32_t c;
    __asm__ volatile("rsr %0, ccount" : "=r"(c));
    return c / 240;
#endif
}

static int32_t pref(const char *key, int32_t def)
{
    int32_t v;
    return aos_hal_pref_get_i32(key, &v) ? v : def;
}

static uint32_t rnd(app_t *a)
{
    a->rnd ^= a->rnd << 13;
    a->rnd ^= a->rnd >> 17;
    a->rnd ^= a->rnd << 5;
    return a->rnd;
}

static const char *rank_of(int acc_permille)
{
    if (acc_permille >= 950) return "S";
    if (acc_permille >= 880) return "A";
    if (acc_permille >= 780) return "B";
    if (acc_permille >= 650) return "C";
    return "D";
}

static void load_records(app_t *a)
{
    a->cal = pref("rit_cal", 0);
    for (int s = 0; s < RT_SONGS; s++)
        for (int d = 0; d < RT_DIFFS; d++) {
            char k[16];
            snprintf(k, sizeof k, "rit_s%d%d", s, d);
            a->best[s][d] = pref(k, 0);
            snprintf(k, sizeof k, "rit_a%d%d", s, d);
            a->best_acc[s][d] = pref(k, -1);
        }
}

/* --------------------------------------------------------------------------
 * The sound and its clock
 * -------------------------------------------------------------------------- */

static void audio_open(app_t *a)
{
    if (a->spk) return;
    a->spk = aos_hal_spk_open(RT_RATE);
    if (!a->spk) {
        aos_hal_log("ritmo", "no speaker: the songs run silent on the system clock");
        aos_ui_toast(_("Sin sonido: el parlante está ocupado"), 2500);
    }
}

/* Keep the ring LEAD_MS ahead. What did not fit is lost, the position is not. */
static void audio_fill(app_t *a)
{
    if (!a->spk || !a->built) return;
    int want = RT_RATE * LEAD_MS / 1000 - aos_hal_spk_queued();
    while (want > 0) {
        int n = want < PCM_CHUNK ? want : PCM_CHUNK;
        rt_song_render(&a->song, a->pos, a->pcm, n);
        aos_hal_spk_write(a->pcm, n);
        a->pos += n;
        want -= n;
    }
}

/* Start (or restart) the song at 'song_ms'. */
static void audio_start(app_t *a, int32_t song_ms)
{
    a->pos = (int32_t)((int64_t)song_ms * RT_RATE / 1000);
    rt_song_seek(&a->song, a->pos);
    a->lag_ok = false;
    a->wall0 = now_ms() - (uint32_t)song_ms;
    a->clk_ms = now_ms();
    a->clk_song = (float)song_ms;
    audio_fill(a);
}

/* Where the song is now, in ms: what was written less what is queued less
 * the codec's delay. The queue drains in 20 ms blocks, so the lag is
 * followed by a clock that runs by itself and is nudged to each reading
 * (the Metronomo's heard_pos()). */
static void clock_update(app_t *a)
{
    uint32_t t = now_ms();
    if (!a->spk) {
        a->clk_ms = t;
        a->clk_song = (float)(int32_t)(t - a->wall0);
        return;
    }
    float meas = (float)aos_hal_spk_queued() + (float)(RT_RATE * OUT_LAT_MS / 1000);
    if (!a->lag_ok) {
        a->lag = meas;
        a->lag_ok = true;
    } else {
        float written = (float)(a->pos - a->lag_pos);
        float played = (float)(int32_t)(t - a->lag_ms) * (float)RT_RATE / 1000.0f;
        a->lag += written - played;
        float e = meas - a->lag;
        if (e > 1600.0f || e < -1600.0f || a->lag < 0) a->lag = meas;
        else a->lag += e * 0.08f;
    }
    a->lag_ms = t;
    a->lag_pos = a->pos;
    a->clk_ms = t;
    a->clk_song = ((float)a->pos - a->lag) * 1000.0f / (float)RT_RATE;
}

/* the song's ms at uptime t (t near the last clock reading) */
static int32_t song_at(app_t *a, uint32_t t)
{
    return (int32_t)(a->clk_song + (float)(int32_t)(t - a->clk_ms));
}

/* --------------------------------------------------------------------------
 * The game
 * -------------------------------------------------------------------------- */

static int multiplier(int combo)
{
    int m = 1 + combo / 10;
    return m > 4 ? 4 : m;
}

static void show_judge(app_t *a, int j, int lane, int32_t t)
{
    a->judge = j;
    a->judge_t = t;
    if (lane >= 0) {
        a->burst_t[lane] = t;
        a->burst_j[lane] = (uint8_t)j;
    }
}

static void miss(app_t *a, int lane, int32_t t)
{
    a->combo = 0;
    show_judge(a, J_MISS, lane, t);
}

/* a lane pressed at song time ts (calibration already taken off) */
static void press(app_t *a, int lane, int32_t ts)
{
    const rt_note_t *n = a->song.notes[a->diff];
    int cnt = a->song.nnotes[a->diff];
    const int16_t *w = WIN[a->diff];
    int best = -1;
    int32_t bd = 0;
    for (int i = a->first; i < cnt; i++) {
        if (n[i].t - ts > w[2]) break;
        if (a->nstate[i] != NS_WAIT || n[i].lane != lane) continue;
        int32_t d = ts - n[i].t;
        if (d < -w[2] || d > w[2]) continue;
        if (best < 0 || abs(d) < abs(bd)) {
            best = i;
            bd = d;
        }
    }
    if (best < 0) return;                   /* a touch with nothing to hit costs nothing */
    int ad = abs(bd);
    int j = ad <= w[0] ? J_PERFECT : (ad <= w[1] ? J_GOOD : (bd < 0 ? J_EARLY : J_LATE));
    a->count[j]++;
    a->acc_sum += ACC[j];
    a->combo++;
    if (a->combo > a->max_combo) a->max_combo = a->combo;
    a->score += SCORE[j] * multiplier(a->combo);
    show_judge(a, j, lane, ts);
    if (n[best].flags & RT_NF_HOLD) {
        a->nstate[best] = NS_HOLDING;
        a->holding[lane] = best;
    } else {
        a->nstate[best] = NS_HIT;
    }
}

static void hold_done(app_t *a, int i, int32_t ts)
{
    a->nstate[i] = NS_HELD;
    a->holds_ok++;
    a->acc_sum += 100;
    a->score += 150 * multiplier(a->combo);
    int lane = a->song.notes[a->diff][i].lane;
    a->burst_t[lane] = ts;
    a->burst_j[lane] = J_PERFECT;
}

static void release(app_t *a, int lane, int32_t ts)
{
    int i = a->holding[lane];
    if (i < 0) return;
    a->holding[lane] = -1;
    if (a->nstate[i] != NS_HOLDING) return;
    if (ts >= a->song.notes[a->diff][i].end - 160) {
        hold_done(a, i, ts);
    } else {
        a->nstate[i] = NS_BROKEN;
        a->holds_broken++;
        miss(a, lane, ts);
    }
}

/* what time did to the notes: misses, finished holds, the window's start */
static void advance(app_t *a, int32_t ts)
{
    const rt_note_t *n = a->song.notes[a->diff];
    int cnt = a->song.nnotes[a->diff];
    int late = WIN[a->diff][2];
    for (int i = a->first; i < cnt && n[i].t <= ts; i++) {
        if (a->nstate[i] == NS_WAIT && ts - n[i].t > late) {
            a->nstate[i] = NS_MISS;
            a->count[J_MISS]++;
            miss(a, n[i].lane, n[i].t + late);
        } else if (a->nstate[i] == NS_HOLDING && ts >= n[i].end) {
            a->holding[n[i].lane] = -1;
            hold_done(a, i, n[i].end);
        }
    }
    while (a->first < cnt && a->nstate[a->first] != NS_WAIT && a->nstate[a->first] != NS_HOLDING &&
           ts - n[a->first].end > 1500)
        a->first++;
}

/* the touches since the last tick, each at the time it was read */
static void touches(app_t *a)
{
    aos_touch_frame_t fr[16];
    uint32_t n = aos_hal_touch_frames(a->tseq, fr, 16);
    for (uint32_t k = 0; k < n; k++) {
        a->tseq = fr[k].seq;
        bool now[RT_LANES] = { false };
        bool pause = false;
        for (int f = 0; f < fr[k].count && f < 2; f++) {
            int x = fr[k].x[f], y = fr[k].y[f];
            if (y < RT_HUD_Y) {
                if (x > 270) pause = true;
                continue;
            }
            int l = x * RT_LANES / RT_W;
            if (l < 0) l = 0;
            if (l >= RT_LANES) l = RT_LANES - 1;
            now[l] = true;
        }
        /* touch_pause is the finger on the pause sign; tick() pauses on its arrival */
        if (pause) a->touch_pause = true;
        else if (!fr[k].count || fr[k].y[0] >= RT_HUD_Y) a->touch_pause = false;
        if (a->autoplay) continue;
        int32_t ts = song_at(a, fr[k].t_ms) - a->cal;
        for (int l = 0; l < RT_LANES; l++) {
            if (now[l] && !a->down[l]) press(a, l, ts);
            if (!now[l] && a->down[l]) release(a, l, ts);
            a->down[l] = now[l];
        }
    }
}

/* RITMO_AUTO: plays by itself, a little off now and then */
static void autoplay(app_t *a, int32_t ts)
{
    const rt_note_t *n = a->song.notes[a->diff];
    int cnt = a->song.nnotes[a->diff];
    for (int i = a->first; i < cnt && n[i].t <= ts; i++) {
        if (a->nstate[i] == NS_WAIT) {
            /* RITMO_AUTO=2 plays like a person: up to 120 ms off, and misses one in fifteen */
            bool human = a->autoplay_human;
            uint32_t h = ((uint32_t)i * 2654435761u) ^ a->rnd_seed;
            h ^= h >> 15;
            h *= 2246822519u;
            h ^= h >> 13;
            if (human && h % 15 == 0) {
                a->nstate[i] = NS_MISS;
                a->count[J_MISS]++;
                miss(a, n[i].lane, n[i].t);
                continue;
            }
            /* each note its own error, not a new one every tick */
            int32_t jit = human ? (int32_t)((h >> 4) % 241) - 120 : (int32_t)((h >> 4) % 61) - 30;
            if (ts >= n[i].t + jit) {
                press(a, n[i].lane, n[i].t + jit);
                a->down[n[i].lane] = true;
            }
        }
    }
    for (int l = 0; l < RT_LANES; l++) {
        int h = a->holding[l];
        if (h >= 0 && ts >= n[h].end) release(a, l, n[h].end);
        if (a->down[l] && a->holding[l] < 0 && ts - a->burst_t[l] > 90) a->down[l] = false;
    }
}

/* --------------------------------------------------------------------------
 * Frames
 * -------------------------------------------------------------------------- */

static void push(app_t *a, uint16_t *fb)
{
    if (!a->use_canvas && aos_hal_display_blit(0, 0, RT_W, RT_H, fb)) return;
    if (!a->use_canvas) {
        /* no panel to blit to (the simulator): a canvas, made now */
        a->cv = (uint16_t *)rt_alloc((size_t)RT_W * RT_H * 2);
        if (!a->cv) return;
        a->use_canvas = true;
        lv_canvas_set_buffer(a->canvas, a->cv, RT_W, RT_H, LV_COLOR_FORMAT_RGB565);
        lv_obj_remove_flag(a->canvas, LV_OBJ_FLAG_HIDDEN);
    }
    const uint8_t *s = (const uint8_t *)fb;
    uint8_t *d = (uint8_t *)a->cv;
    for (int k = 0; k < RT_W * RT_H * 2; k += 2) {
        d[k] = s[k + 1];
        d[k + 1] = s[k];
    }
    lv_obj_invalidate(a->canvas);
}

static void draw(app_t *a, int32_t vis)
{
    rt_view_t v;
    memset(&v, 0, sizeof v);
    v.now = vis;
    v.approach = APPROACH[a->diff];
    v.notes = a->song.notes[a->diff];
    v.state = a->nstate;
    v.nnotes = a->song.nnotes[a->diff];
    v.first = a->first;
    for (int l = 0; l < RT_LANES; l++) {
        v.down[l] = a->down[l];
        v.burst_t[l] = a->burst_t[l];
        v.burst_j[l] = a->burst_j[l];
    }
    v.beat_x1000 = a->song.beat_ms_x1000;
    v.song_ms = a->song.ms - RT_TAIL_MS;
    v.score = a->score;
    v.combo = a->combo;
    v.mult = multiplier(a->combo);
    v.judge = a->judge;
    v.judge_t = a->judge_t;
    v.color = a->song.def->color;
    uint16_t *fb = a->fb[a->fb_next];
    a->fb_next ^= 1;
    uint32_t t0 = us_now();
    rt_draw_frame(fb, &v, &a->art);
    uint32_t t1 = us_now();
    push(a, fb);
    uint32_t t2 = us_now();
    a->m_frames++;
    a->m_render_us += t1 - t0;
    a->m_blit_us += t2 - t1;
    if (t1 - t0 > a->m_render_max) a->m_render_max = t1 - t0;
}

static void measure_log(app_t *a)
{
    uint32_t t = now_ms();
    if (!a->m_t0) {
        a->m_t0 = t;
        return;
    }
    uint32_t el = t - a->m_t0;
    if (el < 5000) return;
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    uint32_t f = a->m_frames ? a->m_frames : 1;
    aos_hal_log("ritmo", "%u.%u fps | render %u us (max %u), push %u us | lag %d ms, cal %d | internal %u, psram %u",
                (unsigned)(a->m_frames * 1000 / el), (unsigned)(a->m_frames * 10000 / el % 10),
                (unsigned)(a->m_render_us / f), (unsigned)a->m_render_max, (unsigned)(a->m_blit_us / f),
                (int)(a->lag * 1000.0f / RT_RATE), (int)a->cal, (unsigned)hi, (unsigned)hp);
    a->m_t0 = t;
    a->m_frames = a->m_render_us = a->m_blit_us = a->m_render_max = 0;
}

/* --------------------------------------------------------------------------
 * Text into masks: LVGL renders a string once, the frame bakes it in
 * (Espectros' text_mask())
 * -------------------------------------------------------------------------- */

static bool text_mask(rt_mask_t *m, const char *txt, const lv_font_t *font)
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
    m->a = (uint8_t *)rt_alloc((size_t)w * h);
    if (m->a) {
        m->w = (int16_t)w;
        m->h = (int16_t)h;
        for (int y = 0; y < h; y++) memcpy(m->a + (size_t)y * w, db->data + (size_t)y * db->header.stride, (size_t)w);
    }
    lv_obj_delete(c);
    lv_draw_buf_destroy(db);
    return m->a != NULL;
}

static void masks_build(app_t *a)
{
    const char *words[MK_N] = { _("¡Perfecto!"), _("Bien"), _("Temprano"), _("Tarde"), _("Fallo"), _("combo") };
    for (int i = 0; i < MK_N; i++) text_mask(&a->art.word[i], words[i], i == MK_COMBO ? &aos_montserrat_16 : &aos_montserrat_28);
    for (int i = 0; i < 10; i++) {
        char s[2] = { (char)('0' + i), 0 };
        text_mask(&a->art.big[i], s, &aos_montserrat_48);
        text_mask(&a->art.small[i], s, &aos_montserrat_28);
    }
    text_mask(&a->art.small[10], "x", &aos_montserrat_28);
}

static void masks_free(app_t *a)
{
    for (int i = 0; i < MK_N; i++) rt_free(a->art.word[i].a);
    for (int i = 0; i < 10; i++) rt_free(a->art.big[i].a);
    for (int i = 0; i < 11; i++) rt_free(a->art.small[i].a);
    memset(&a->art, 0, sizeof a->art);
}

/* --------------------------------------------------------------------------
 * Panels
 * -------------------------------------------------------------------------- */

static app_t *app_of(lv_event_t *e)
{
    return (app_t *)lv_event_get_user_data(e);
}

static lv_obj_t *box(lv_obj_t *p, int x, int y, int w, int h, uint32_t border, uint32_t bg)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, 14, 0);
    if (border) {
        lv_obj_set_style_border_color(o, lv_color_hex(border), 0);
        lv_obj_set_style_border_width(o, 2, 0);
    }
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static lv_obj_t *text(lv_obj_t *p, const char *s, const lv_font_t *f, uint32_t col)
{
    lv_obj_t *l = lv_label_create(p);
    lv_label_set_text(l, s);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

static lv_obj_t *panel(app_t *a)
{
    lv_obj_t *p = box(a->root, 0, 0, RT_W, RT_H, 0, C_BG);
    lv_obj_set_style_radius(p, 0, 0);
    lv_obj_add_flag(p, LV_OBJ_FLAG_HIDDEN);
    return p;
}

static lv_obj_t *button(lv_obj_t *p, const char *s, int x, int y, int w, int h, uint32_t col, lv_event_cb_t cb,
                        app_t *a, int id)
{
    lv_obj_t *b = box(p, x, y, w, h, col, C_CARD);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x1A1A2E), LV_STATE_PRESSED);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, a);
    lv_obj_set_user_data(b, (void *)(intptr_t)id);
    if (s) {
        lv_obj_t *l = text(b, s, &aos_montserrat_20, C_TEXT);
        lv_obj_center(l);
    }
    return b;
}

static void hide_all(app_t *a)
{
    lv_obj_t *ps[] = { a->p_menu, a->p_song, a->p_pause, a->p_over, a->p_cal };
    for (unsigned i = 0; i < sizeof ps / sizeof ps[0]; i++)
        if (ps[i]) lv_obj_add_flag(ps[i], LV_OBJ_FLAG_HIDDEN);
}

static void show(app_t *a, lv_obj_t *p, int st)
{
    hide_all(a);
    if (p) lv_obj_remove_flag(p, LV_OBJ_FLAG_HIDDEN);
    a->state = st;
    /* whatever the blit left on the panel, LVGL paints over it */
    lv_obj_invalidate(a->root);
}

static void fmt_cal(char *buf, size_t n, int32_t v)
{
    snprintf(buf, n, "%+d ms", (int)v);
}

/* ---- the songs ---------------------------------------------------------- */

static void menu_refresh(app_t *a)
{
    for (int s = 0; s < RT_SONGS; s++)
        for (int d = 0; d < RT_DIFFS; d++) {
            int acc = a->best_acc[s][d];
            lv_label_set_text(a->row_rank[s][d], acc >= 0 ? rank_of(acc) : "-");
            lv_obj_set_style_text_color(a->row_rank[s][d], lv_color_hex(acc >= 0 ? RT_SONG_DEFS[s].color : 0x40445A), 0);
        }
    char buf[64], c[16];
    fmt_cal(c, sizeof c, a->cal);
    snprintf(buf, sizeof buf, _("Calibrar · %s"), c);
    lv_label_set_text(a->menu_cal, buf);
}

static void song_open(app_t *a, int s);
static void cal_open(app_t *a);

static void menu_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    if (a->closing) return;
    int id = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    if (id < RT_SONGS) song_open(a, id);
    else cal_open(a);
}

static void build_menu(app_t *a)
{
    lv_obj_t *p = a->p_menu = panel(a);
    lv_obj_t *t = text(p, "Ritmo", &aos_montserrat_28, C_PINK);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 16);
    for (int s = 0; s < RT_SONGS; s++) {
        const rt_song_def_t *d = &RT_SONG_DEFS[s];
        lv_obj_t *b = button(p, NULL, 24, 60 + s * 62, 320, 56, d->color, menu_cb, a, s);
        lv_obj_t *n = text(b, d->name, &aos_montserrat_20, d->color);
        lv_obj_set_pos(n, 16, 6);
        char buf[24];
        snprintf(buf, sizeof buf, "%d BPM", d->bpm);
        lv_obj_t *i = text(b, buf, &aos_montserrat_14, C_DIM);
        lv_obj_set_pos(i, 16, 31);
        for (int k = 0; k < RT_DIFFS; k++) {
            lv_obj_t *r = box(b, 186 + k * 42, 11, 34, 30, 0x2A2D40, C_BG);
            lv_obj_set_style_radius(r, 8, 0);
            lv_obj_set_style_border_width(r, 1, 0);
            a->row_rank[s][k] = text(r, "-", &aos_montserrat_20, C_DIM);
            lv_obj_center(a->row_rank[s][k]);
        }
    }
    lv_obj_t *cb = button(p, NULL, 74, 372, 220, 36, C_CYAN, menu_cb, a, RT_SONGS);
    a->menu_cal = text(cb, "", &aos_montserrat_16, C_CYAN);
    lv_obj_center(a->menu_cal);
}

/* ---- one song: its difficulties ------------------------------------------ */

static void play_start(app_t *a);

static void song_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    if (a->closing) return;
    a->diff = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    aos_hal_pref_set_i32("rit_diff", a->diff);
    play_start(a);
}

static void build_song(app_t *a)
{
    lv_obj_t *p = a->p_song = panel(a);
    a->s_name = text(p, "", &aos_montserrat_36, C_TEXT);
    lv_obj_align(a->s_name, LV_ALIGN_TOP_MID, 0, 22);
    a->s_info = text(p, "", &aos_montserrat_16, C_DIM);
    lv_obj_align(a->s_info, LV_ALIGN_TOP_MID, 0, 70);
    static const uint32_t COL[RT_DIFFS] = { 0x8CFF3A, 0x22E4FF, 0xFF2BD6 };
    for (int d = 0; d < RT_DIFFS; d++) {
        lv_obj_t *b = button(p, NULL, 34, 104 + d * 88, 300, 78, COL[d], song_cb, a, d);
        lv_obj_t *n = text(b, _(DIFF_NAME[d]), &aos_montserrat_28, COL[d]);
        lv_obj_set_pos(n, 16, 6);
        a->s_rec[d] = text(b, "", &aos_montserrat_14, C_TEXT);
        lv_obj_set_pos(a->s_rec[d], 16, 46);
        a->s_notes[d] = text(b, "", &aos_montserrat_14, C_DIM);
        lv_obj_align(a->s_notes[d], LV_ALIGN_TOP_RIGHT, -14, 14);
    }
    a->s_cal = text(p, "", &aos_montserrat_14, C_DIM);
    lv_obj_align(a->s_cal, LV_ALIGN_TOP_MID, 0, 374);
}

static bool song_load(app_t *a, int s)
{
    if (a->built && a->song_i == s) return true;
    if (a->built) rt_song_free(&a->song);
    a->built = false;
    uint32_t t0 = now_ms();
    if (!rt_song_build(&a->song, s, a->doubles)) {
        aos_ui_toast(_("No hay memoria para la canción"), 2500);
        return false;
    }
    aos_hal_log("ritmo", "%s built in %u ms: %d/%d/%d notes", RT_SONG_DEFS[s].name, (unsigned)(now_ms() - t0),
                a->song.nnotes[0], a->song.nnotes[1], a->song.nnotes[2]);
    a->built = true;
    a->song_i = s;
    return true;
}

static void song_open(app_t *a, int s)
{
    if (!song_load(a, s)) return;
    aos_hal_pref_set_i32("rit_song", s);
    const rt_song_def_t *d = &RT_SONG_DEFS[s];
    lv_label_set_text(a->s_name, d->name);
    lv_obj_set_style_text_color(a->s_name, lv_color_hex(d->color), 0);
    int secs = (a->song.ms - RT_TAIL_MS) / 1000;
    lv_label_set_text_fmt(a->s_info, "%d BPM · %d:%02d", d->bpm, secs / 60, secs % 60);
    for (int k = 0; k < RT_DIFFS; k++) {
        char buf[64];
        if (a->best_acc[s][k] >= 0)
            snprintf(buf, sizeof buf, _("Récord %d · %s"), (int)a->best[s][k], rank_of(a->best_acc[s][k]));
        else
            snprintf(buf, sizeof buf, "%s", _("Sin récord"));
        lv_label_set_text(a->s_rec[k], buf);
        snprintf(buf, sizeof buf, _("%d notas"), a->song.nnotes[k]);
        lv_label_set_text(a->s_notes[k], buf);
    }
    char c[16], buf[64];
    fmt_cal(c, sizeof c, a->cal);
    snprintf(buf, sizeof buf, _("Calibración %s"), c);
    lv_label_set_text(a->s_cal, buf);
    show(a, a->p_song, ST_SONG);
}

/* ---- playing -------------------------------------------------------------- */

static void play_reset(app_t *a)
{
    memset(a->nstate, NS_WAIT, MAX_NOTES_ALL);
    a->first = 0;
    for (int l = 0; l < RT_LANES; l++) {
        a->down[l] = false;
        a->holding[l] = -1;
        a->burst_t[l] = -100000;
        a->burst_j[l] = J_NONE;
    }
    a->judge = J_NONE;
    a->score = a->combo = a->max_combo = 0;
    memset(a->count, 0, sizeof a->count);
    a->holds_ok = a->holds_broken = 0;
    a->acc_sum = 0;
    a->new_best = false;
    aos_touch_frame_t f;
    a->touch_pause = false;
    if (aos_hal_touch_frame(&f)) {
        a->tseq = f.seq;
        a->touch_pause = f.count > 0;   /* the finger that started it is not a pause */
    }
}

static void play_start(app_t *a)
{
    if (!a->built) return;
    audio_open(a);
    play_reset(a);
    show(a, NULL, ST_PLAY);
    a->next_frame = now_ms();
    a->m_t0 = 0;
    a->m_frames = a->m_render_us = a->m_blit_us = a->m_render_max = 0;
    audio_start(a, -PREROLL_MS);
    aos_hal_log("ritmo", "playing %s, %s, cal %d ms", a->song.def->name, DIFF_NAME[a->diff], (int)a->cal);
}

static void pause_show(app_t *a)
{
    if (a->state != ST_PLAY) return;
    a->paused_at = (int32_t)a->clk_song;
    for (int l = 0; l < RT_LANES; l++) {
        int h = a->holding[l];
        if (h >= 0 && a->nstate[h] == NS_HOLDING) {
            a->holding[l] = -1;
            hold_done(a, h, a->paused_at);
        }
        a->down[l] = false;
    }
    /* the last frame stays behind the card */
    draw(a, a->paused_at - a->cal);
    show(a, a->p_pause, ST_PAUSE);
}

static void resume(app_t *a)
{
    int32_t at = a->paused_at - REWIND_MS;
    if (at < -PREROLL_MS) at = -PREROLL_MS;
    show(a, NULL, ST_PLAY);
    aos_touch_frame_t f;
    a->touch_pause = false;
    if (aos_hal_touch_frame(&f)) {
        a->tseq = f.seq;
        a->touch_pause = f.count > 0;
    }
    a->next_frame = now_ms();
    audio_start(a, at);
}

static void pause_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    if (a->closing) return;
    int id = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    if (id == 0) resume(a);
    else if (id == 1) play_start(a);
    else {
        menu_refresh(a);
        show(a, a->p_menu, ST_MENU);
    }
}

static void build_pause(app_t *a)
{
    lv_obj_t *p = a->p_pause = box(a->root, 54, 100, 260, 250, C_PINK, C_CARD);
    lv_obj_add_flag(p, LV_OBJ_FLAG_HIDDEN);
    lv_obj_t *t = text(p, _("Pausa"), &aos_montserrat_28, C_PINK);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 14);
    static const char *const L[3] = { N_("Seguir"), N_("Reiniciar"), N_("Canciones") };
    for (int i = 0; i < 3; i++) button(p, _(L[i]), 20, 62 + i * 60, 216, 50, i ? 0x40445A : C_CYAN, pause_cb, a, i);
}

/* ---- the results ---------------------------------------------------------- */

static void over_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    if (a->closing) return;
    int id = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    if (id == 0) play_start(a);
    else {
        menu_refresh(a);
        show(a, a->p_menu, ST_MENU);
    }
}

static void build_over(app_t *a)
{
    lv_obj_t *p = a->p_over = panel(a);
    a->o_title = text(p, "", &aos_montserrat_20, C_TEXT);
    lv_obj_align(a->o_title, LV_ALIGN_TOP_MID, 0, 18);
    a->o_rank = text(p, "", &aos_montserrat_48, C_TEXT);
    lv_obj_align(a->o_rank, LV_ALIGN_TOP_MID, 0, 50);
    a->o_score = text(p, "", &aos_montserrat_36, C_TEXT);
    lv_obj_align(a->o_score, LV_ALIGN_TOP_MID, 0, 112);
    a->o_best = text(p, "", &aos_montserrat_16, 0xFFC040);
    lv_obj_align(a->o_best, LV_ALIGN_TOP_MID, 0, 158);
    a->o_lines = text(p, "", &aos_montserrat_16, C_DIM);
    lv_obj_set_style_text_align(a->o_lines, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_line_space(a->o_lines, 4, 0);
    lv_obj_align(a->o_lines, LV_ALIGN_TOP_MID, 0, 186);
    button(p, _("Otra vez"), 30, 344, 148, 50, C_CYAN, over_cb, a, 0);
    button(p, _("Canciones"), 190, 344, 148, 50, 0x40445A, over_cb, a, 1);
}

static void over_show(app_t *a)
{
    int s = a->song_i, d = a->diff;
    int total = a->song.nnotes[d] + a->song.nholds[d];
    int acc = total ? (int)(a->acc_sum * 10 / total) : 0;
    bool fc = a->count[J_MISS] == 0 && a->holds_broken == 0;
    a->new_best = a->score > a->best[s][d] || a->best_acc[s][d] < 0;
    if (a->new_best) {
        char k[16];
        a->best[s][d] = a->score;
        snprintf(k, sizeof k, "rit_s%d%d", s, d);
        aos_hal_pref_set_i32(k, a->score);
    }
    if (acc > a->best_acc[s][d]) {
        char k[16];
        a->best_acc[s][d] = acc;
        snprintf(k, sizeof k, "rit_a%d%d", s, d);
        aos_hal_pref_set_i32(k, acc);
    }
    uint32_t col = a->song.def->color;
    lv_label_set_text_fmt(a->o_title, "%s · %s", a->song.def->name, _(DIFF_NAME[d]));
    lv_label_set_text(a->o_rank, rank_of(acc));
    lv_obj_set_style_text_color(a->o_rank, lv_color_hex(col), 0);
    lv_label_set_text_fmt(a->o_score, "%d", a->score);
    lv_label_set_text(a->o_best, a->new_best ? _("¡Récord!") : (fc ? _("Combo completo") : ""));
    char buf[256];
    snprintf(buf, sizeof buf, _("Precisión %d,%d %%\nCombo máximo %d\nPerfecto %d · Bien %d\nTemprano/Tarde %d · Fallo %d"),
             acc / 10, acc % 10, a->max_combo, a->count[J_PERFECT], a->count[J_GOOD],
             a->count[J_EARLY] + a->count[J_LATE], a->count[J_MISS] + a->holds_broken);
    lv_label_set_text(a->o_lines, buf);
    show(a, a->p_over, ST_OVER);
    if (a->chain) a->chain_at = now_ms() + 1500;
    aos_hal_log("ritmo", "%s %s: %d points, %d.%d %%, combo %d, P%d G%d E%d L%d M%d, holds %d/%d",
                a->song.def->name, DIFF_NAME[d], a->score, acc / 10, acc % 10, a->max_combo, a->count[J_PERFECT],
                a->count[J_GOOD], a->count[J_EARLY], a->count[J_LATE], a->count[J_MISS], a->holds_ok,
                a->song.nholds[d]);
}

/* ---- calibration ------------------------------------------------------------ */

static void cal_set_result(app_t *a)
{
    char c[16], buf[64];
    fmt_cal(c, sizeof c, a->cal_result);
    snprintf(buf, sizeof buf, _("Desfase %s"), c);
    lv_label_set_text(a->c_result, buf);
}

static int cmp16(const void *x, const void *y)
{
    return *(const int16_t *)x - *(const int16_t *)y;
}

static void cal_finish(app_t *a)
{
    a->cal_done = true;
    if (a->cal_n < CAL_TAPS / 2) {
        lv_label_set_text(a->c_count, "");
        lv_label_set_text(a->c_result, _("Pocos toques: probá de nuevo"));
        lv_obj_remove_flag(a->c_buttons, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    int16_t s[CAL_TAPS];
    memcpy(s, a->cal_off, sizeof(int16_t) * (size_t)a->cal_n);
    qsort(s, (size_t)a->cal_n, sizeof(int16_t), cmp16);
    /* the median of the middle half: one stray tap moves nothing */
    int lo = a->cal_n / 4, hi = a->cal_n - a->cal_n / 4, sum = 0;
    for (int i = lo; i < hi; i++) sum += s[i];
    a->cal_result = sum / (hi - lo);
    lv_label_set_text(a->c_hint, _("Listo. Guardalo, o ajustalo de a 5 ms."));
    lv_label_set_text(a->c_count, "");
    cal_set_result(a);
    lv_obj_remove_flag(a->c_buttons, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(a->c_fine, LV_OBJ_FLAG_HIDDEN);
    aos_hal_log("ritmo", "calibration: %d taps, %d ms (was %d)", a->cal_n, (int)a->cal_result, (int)a->cal);
}

static void cal_start(app_t *a)
{
    if (a->built) rt_song_free(&a->song);
    a->built = false;
    if (!rt_song_build_clicks(&a->song, CAL_BPM, CAL_BEATS)) {
        aos_ui_toast(_("No hay memoria para la canción"), 2500);
        return;
    }
    a->built = true;
    a->song_i = -1;
    a->cal_n = 0;
    a->cal_done = false;
    a->cal_last_beat = -1;
    for (int i = 0; i < CAL_TAPS; i++) lv_obj_add_flag(a->c_ticks[i], LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(a->c_buttons, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(a->c_fine, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(a->c_hint, _("Tocá la pantalla al ritmo de los golpes que vas a escuchar."));
    lv_label_set_text(a->c_result, "");
    lv_label_set_text(a->c_count, "");
    audio_open(a);
    aos_touch_frame_t f;
    a->down[0] = false;
    if (aos_hal_touch_frame(&f)) {
        a->tseq = f.seq;
        a->down[0] = f.count > 0;       /* the finger that opened it is not a tap */
    }
    show(a, a->p_cal, ST_CAL);
    audio_start(a, -800);
}

static void cal_open(app_t *a)
{
    char c[16], buf[48];
    fmt_cal(c, sizeof c, a->cal);
    snprintf(buf, sizeof buf, _("Antes %s"), c);
    lv_label_set_text(a->c_prev, buf);
    cal_start(a);
}

static void cal_tap(app_t *a, int32_t ts)
{
    if (a->cal_done || a->cal_n >= CAL_TAPS) return;
    const rt_note_t *n = a->song.notes[RT_EASY];
    int cnt = a->song.nnotes[RT_EASY], best = -1;
    int32_t bd = 0;
    for (int i = 4; i < cnt; i++) {
        int32_t d = ts - n[i].t;
        if (best < 0 || abs(d) < abs(bd)) {
            best = i;
            bd = d;
        }
    }
    if (best < 0 || abs(bd) > 250 || best == a->cal_last_beat) return;
    a->cal_last_beat = best;
    a->cal_off[a->cal_n] = (int16_t)bd;
    int x = 184 + (bd < -CAL_RANGE ? -CAL_RANGE : (bd > CAL_RANGE ? CAL_RANGE : bd)) * 140 / CAL_RANGE;
    lv_obj_set_x(a->c_ticks[a->cal_n], x - 2);
    lv_obj_remove_flag(a->c_ticks[a->cal_n], LV_OBJ_FLAG_HIDDEN);
    a->cal_n++;
    lv_label_set_text_fmt(a->c_count, "%d / %d", a->cal_n, CAL_TAPS);
    if (a->cal_n >= CAL_TAPS) cal_finish(a);
}

static void cal_tick(app_t *a)
{
    clock_update(a);
    int32_t now = (int32_t)a->clk_song;
    const rt_note_t *n = a->song.notes[RT_EASY];
    if (!a->cal_done && a->cal_n == 0) {
        /* the count-in, from what is heard */
        int beat = -1;
        for (int i = 0; i < 4; i++)
            if (now >= n[i].t) beat = i;
        if (beat >= 0) lv_label_set_text_fmt(a->c_count, "%d", 4 - beat);
        if (now >= n[4].t - 100) lv_label_set_text_fmt(a->c_count, "0 / %d", CAL_TAPS);
    }
    aos_touch_frame_t fr[16];
    uint32_t k = aos_hal_touch_frames(a->tseq, fr, 16);
    for (uint32_t i = 0; i < k; i++) {
        a->tseq = fr[i].seq;
        bool d = fr[i].count > 0;
        if (d && !a->down[0] && !a->cal_done && !a->autoplay) cal_tap(a, song_at(a, fr[i].t_ms));
        a->down[0] = d;
    }
    if (a->autoplay && !a->cal_done) {
        /* taps 45 ms after each click, give or take: the result should say +45 */
        for (int i = 4; i < a->song.nnotes[RT_EASY]; i++)
            if (i > a->cal_last_beat && now >= n[i].t + 45) {
                cal_tap(a, n[i].t + 45 + (int32_t)(rnd(a) % 21) - 10);
                break;
            }
    }
    if (!a->cal_done && now > a->song.ms - 300) cal_finish(a);
}

static void cal_cb(lv_event_t *e)
{
    app_t *a = app_of(e);
    if (a->closing) return;
    int id = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    switch (id) {
    case 0: cal_start(a); break;
    case 1:
        if (a->cal_n >= CAL_TAPS / 2) {
            a->cal = a->cal_result;
            aos_hal_pref_set_i32("rit_cal", a->cal);
            if (a->built) rt_song_free(&a->song);
            a->built = false;
            menu_refresh(a);
            show(a, a->p_menu, ST_MENU);
        }
        break;
    case 2:
    case 3:
        a->cal_result += id == 2 ? -5 : 5;
        if (a->cal_result < -250) a->cal_result = -250;
        if (a->cal_result > 250) a->cal_result = 250;
        cal_set_result(a);
        break;
    }
}

static void build_cal(app_t *a)
{
    lv_obj_t *p = a->p_cal = panel(a);
    lv_obj_t *t = text(p, _("Calibrar"), &aos_montserrat_28, C_CYAN);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 16);
    a->c_hint = text(p, "", &aos_montserrat_16, C_TEXT);
    lv_obj_set_width(a->c_hint, 300);
    lv_obj_set_style_text_align(a->c_hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(a->c_hint, LV_LABEL_LONG_WRAP);
    lv_obj_align(a->c_hint, LV_ALIGN_TOP_MID, 0, 58);
    a->c_count = text(p, "", &aos_montserrat_36, C_PINK);
    lv_obj_align(a->c_count, LV_ALIGN_TOP_MID, 0, 116);
    /* the scale: early to the left, late to the right */
    lv_obj_t *line = box(p, 44, 214, 280, 2, 0, 0x40445A);
    lv_obj_set_style_radius(line, 0, 0);
    lv_obj_t *mid = box(p, 183, 200, 2, 30, 0, C_TEXT);
    lv_obj_set_style_radius(mid, 0, 0);
    lv_obj_t *l1 = text(p, _("antes"), &aos_montserrat_14, C_DIM);
    lv_obj_set_pos(l1, 44, 234);
    lv_obj_t *l2 = text(p, _("después"), &aos_montserrat_14, C_DIM);
    lv_obj_align(l2, LV_ALIGN_TOP_RIGHT, -44, 234);
    for (int i = 0; i < CAL_TAPS; i++) {
        a->c_ticks[i] = box(p, 184, 203, 4, 24, 0, C_PINK);
        lv_obj_set_style_radius(a->c_ticks[i], 2, 0);
        lv_obj_set_style_bg_opa(a->c_ticks[i], LV_OPA_70, 0);
        lv_obj_add_flag(a->c_ticks[i], LV_OBJ_FLAG_HIDDEN);
    }
    a->c_result = text(p, "", &aos_montserrat_20, C_TEXT);
    lv_obj_align(a->c_result, LV_ALIGN_TOP_MID, 0, 262);
    a->c_prev = text(p, "", &aos_montserrat_14, C_DIM);
    lv_obj_align(a->c_prev, LV_ALIGN_TOP_MID, 0, 290);
    a->c_fine = box(p, 0, 0, 1, 1, 0, C_BG);        /* a holder for the two fine buttons */
    lv_obj_set_style_bg_opa(a->c_fine, LV_OPA_TRANSP, 0);
    lv_obj_set_size(a->c_fine, RT_W, 46);
    lv_obj_set_pos(a->c_fine, 0, 252);
    button(a->c_fine, "-5", 34, 2, 60, 40, 0x40445A, cal_cb, a, 2);
    button(a->c_fine, "+5", 274, 2, 60, 40, 0x40445A, cal_cb, a, 3);
    a->c_buttons = box(p, 0, 320, RT_W, 56, 0, C_BG);
    lv_obj_set_style_bg_opa(a->c_buttons, LV_OPA_TRANSP, 0);
    button(a->c_buttons, _("Repetir"), 30, 4, 148, 50, 0x40445A, cal_cb, a, 0);
    button(a->c_buttons, _("Guardar"), 190, 4, 148, 50, C_CYAN, cal_cb, a, 1);
}

/* --------------------------------------------------------------------------
 * The timer
 * -------------------------------------------------------------------------- */

static void go_back(app_t *a)
{
    switch (a->state) {
    case ST_MENU: a->want_exit = true; break;
    case ST_SONG:
        menu_refresh(a);
        show(a, a->p_menu, ST_MENU);
        break;
    case ST_PLAY: pause_show(a); break;
    case ST_PAUSE: resume(a); break;
    case ST_OVER:
    case ST_CAL:
        if (a->state == ST_CAL && a->built) {
            rt_song_free(&a->song);
            a->built = false;
        }
        menu_refresh(a);
        show(a, a->p_menu, ST_MENU);
        break;
    }
}

static void play_tick(app_t *a)
{
    audio_fill(a);
    clock_update(a);
    touches(a);
    int32_t ts = (int32_t)a->clk_song - a->cal;
    if (a->freeze_at && ts > a->freeze_at) ts = a->freeze_at;
    if (a->autoplay) autoplay(a, ts);
    advance(a, ts);
    uint32_t t = now_ms();
    if ((int32_t)(t - a->next_frame) >= 0) {
        a->next_frame += FRAME_MS;
        if ((int32_t)(t - a->next_frame) > FRAME_MS) a->next_frame = t + FRAME_MS;
        int32_t vis = song_at(a, t + VIS_LEAD_MS) - a->cal;
        if (a->freeze_at && vis > a->freeze_at) vis = a->freeze_at;
        draw(a, vis);
    }
    measure_log(a);
    if (!a->freeze_at && ts > a->song.ms) over_show(a);
}

static void tick(lv_timer_t *t)
{
    app_t *a = (app_t *)lv_timer_get_user_data(t);
    if (a->closing) return;
    if (a->want_exit) {
        a->want_exit = false;
        a->closing = true;
        aos_ui_back();
        return;
    }
    int g = aos_ui_take_gesture();
    if (g == AOS_TOUCH_GESTURE_RIGHT && a->state != ST_PLAY && a->state != ST_CAL) go_back(a);
    switch (a->state) {
    case ST_PLAY: {
        bool was = a->touch_pause;
        play_tick(a);
        if (a->state == ST_PLAY && a->touch_pause && !was) pause_show(a);
        break;
    }
    case ST_CAL:
        audio_fill(a);
        cal_tick(a);
        break;
    case ST_OVER:
        if (a->chain && a->chain_at && (int32_t)(now_ms() - a->chain_at) >= 0) {
            a->chain_at = 0;
            int k = a->song_i * RT_DIFFS + a->diff + 1;
            if (k < RT_SONGS * RT_DIFFS && song_load(a, k / RT_DIFFS)) {
                a->diff = k % RT_DIFFS;
                play_start(a);
            } else {
                aos_hal_log("ritmo", "all songs played");
            }
        }
        break;
    default: break;
    }
}

/* --------------------------------------------------------------------------
 * Life cycle
 * -------------------------------------------------------------------------- */

static bool app_back(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a || a->closing) return false;
    if (a->state == ST_MENU) return false;
    go_back(a);
    return true;
}

static bool app_button(aos_app_t *self, void *inst, int action)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a || a->closing) return false;
    if (a->state == ST_PLAY) {
        if (action == AOS_BUTTON_CLICK) pause_show(a);
        return true;
    }
    return false;
}

static void app_hide(aos_app_t *self, void *inst)
{
    (void)self;
    if (inst) pause_show((app_t *)inst);
}

static void dev_switches(app_t *a)
{
    /* RITMO_AUTO=1: it plays by itself (and calibrates by itself, 45 ms late).
     * RITMO_START=<song 0-4>,<diff 0-2>: straight into a song. RITMO_START=cal:
     * straight into the calibration. RITMO_START=all: every song in every
     * difficulty, one after another (with RITMO_AUTO). RITMO_FREEZE=<ms>: the song stops there
     * (for pictures). RITMO_CAL=<ms>: a calibration, not saved. */
    const char *v = getenv("RITMO_AUTO");
    a->autoplay = v && v[0] && v[0] != '0';
    a->autoplay_human = v && v[0] == '2';
    a->autostart_song = -1;
    v = getenv("RITMO_START");
    if (v && v[0]) {
        if (v[0] == 'c') a->autostart_cal = true;
        else if (v[0] == 'a') {
            a->chain = true;
            a->autostart_song = 0;
            a->autostart_diff = 0;
        } else {
            a->autostart_song = atoi(v) % RT_SONGS;
            const char *c = strchr(v, ',');
            a->autostart_diff = c ? atoi(c + 1) % RT_DIFFS : 0;
        }
    }
    v = getenv("RITMO_FREEZE");
    if (v && v[0]) a->freeze_at = atoi(v);
    v = getenv("RITMO_CAL");
    if (v && v[0]) a->cal = atoi(v);
}

static void *app_create(aos_app_t *self, lv_obj_t *root)
{
    app_t *a = (app_t *)rt_alloc(sizeof(app_t));
    if (!a) return NULL;
    memset(a, 0, sizeof(*a));
    a->self = self;
    a->root = root;
    a->rnd = 0x2545F491u ^ now_ms();
    a->rnd_seed = a->rnd;
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    aos_hal_log("ritmo", "opening | internal %u B, psram %u B", (unsigned)hi, (unsigned)hp);

    a->fb[0] = (uint16_t *)rt_alloc((size_t)RT_W * RT_H * 2);
    a->fb[1] = (uint16_t *)rt_alloc((size_t)RT_W * RT_H * 2);
    a->nstate = (uint8_t *)rt_alloc(MAX_NOTES_ALL);
    if (!a->fb[0] || !a->fb[1] || !a->nstate || !rt_synth_init()) {
        rt_free(a->fb[0]);
        rt_free(a->fb[1]);
        rt_free(a->nstate);
        rt_synth_free();
        rt_free(a);
        aos_ui_toast(_("No hay memoria para Ritmo"), 2500);
        return NULL;
    }
    rt_draw_init();
    a->doubles = aos_hal_touch_multi();
    load_records(a);
    dev_switches(a);
    a->diff = pref("rit_diff", 0) % RT_DIFFS;

    lv_obj_set_style_bg_color(root, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    a->canvas = lv_canvas_create(root);
    lv_obj_set_size(a->canvas, RT_W, RT_H);
    lv_obj_set_pos(a->canvas, 0, 0);
    lv_obj_remove_flag(a->canvas, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(a->canvas, LV_OBJ_FLAG_HIDDEN);
    masks_build(a);
    build_menu(a);
    build_song(a);
    build_over(a);
    build_cal(a);
    build_pause(a);
    menu_refresh(a);
    show(a, a->p_menu, ST_MENU);
    if (a->autostart_cal) cal_open(a);
    else if (a->autostart_song >= 0 && song_load(a, a->autostart_song)) {
        a->diff = a->autostart_diff;
        play_start(a);
    }
    a->timer = lv_timer_create(tick, TICK_MS, a);
    return a;
}

static void app_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    app_t *a = (app_t *)inst;
    if (!a) return;
    a->closing = true;
    if (a->timer) lv_timer_delete(a->timer);
    lv_obj_clean(a->root);
    if (a->spk) aos_hal_spk_close();
    if (a->built) rt_song_free(&a->song);
    masks_free(a);
    rt_synth_free();
    rt_free(a->fb[0]);
    rt_free(a->fb[1]);
    rt_free(a->cv);
    rt_free(a->nstate);
    rt_free(a);
}

/* The launcher icon: three lanes, two notes coming down and the line. */
static const uint8_t RITMO_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, -11,  -4,  2, 56,  1,          AIC_C_TEXT, 70),    /* lanes */
    AIC_RECT(AIC_CENTER,  11,  -4,  2, 56,  1,          AIC_C_TEXT, 70),
    AIC_RECT(AIC_CENTER,  22, -16,  6, 26,  3,          AIC_C_TEXT, 140),   /* a hold's tail */
    AIC_RECT(AIC_CENTER, -22, -14, 18,  9,  3,          AIC_C_TEXT, 255),   /* notes */
    AIC_RECT(AIC_CENTER,   0,   4, 18,  9,  3,          AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER,  22,  -2, 18,  9,  3,          AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER,   0,  22, 66,  4,  2,          AIC_C_TEXT, 255),   /* the line */
    AIC_END
};

static bool app_init(aos_app_t *app)
{
    app->desc.id       = "demo.ritmo";
    app->desc.name     = "Ritmo";
    app->desc.icon     = LV_SYMBOL_AUDIO;
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = 0x5A1070;
    app->desc.color_b  = 0x101850;
    app->desc.order    = 179;
    aos_icon_set_ops(app, RITMO_ICON, sizeof RITMO_ICON);
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN | AOS_APP_FLAG_NO_SWIPE;
    app->create  = app_create;
    app->destroy = app_destroy;
    app->back    = app_back;
    app->button  = app_button;
    app->hide    = app_hide;
    return true;
}

AOS_APP_ENTRY(app_init);
