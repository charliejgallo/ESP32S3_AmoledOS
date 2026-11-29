/*
 * METRONOMO - a metronome whose tempo is counted in samples
 *
 * The beat is not a timer. The app opens the streaming speaker
 * (aos_hal_spk_*) at 16 kHz and writes the whole sound, clicks AND the
 * silence between them, keeping the HAL's ring about 100 ms ahead of what
 * is playing. Every tick lands on an exact sample: the interval is
 * 960000 / (bpm * subdivision) samples, kept as a quotient and a remainder
 * (Bresenham), so after any number of beats the position is the exact one
 * and nothing accumulates. The tempo is then the codec's clock, the
 * crystal the I2S runs on, and no LVGL timer, render or touch can move a
 * click: they can only make the ring run dry, and when that happens the
 * HAL's silence is measured against the system clock and the grid is moved
 * back onto it (guard()).
 *
 * Why not a timer and aos_hal_beep(), the first idea: measured in the
 * simulator (README.md, "How precise"), a periodic lv_timer drifts because
 * LVGL restarts its period from when it ran, not from when it was due
 * (lv_timer.c: last_run = lv_tick_get()), and a beep can only start where
 * the tone task's next buffer starts. Scheduling against the clock fixes
 * the drift but not the jitter. The stream fixes both.
 *
 * The pendulum follows what is being heard, not what was written: the
 * ring's fill (aos_hal_spk_queued) says how far behind the speaker is, and
 * a smoothed clock turns that into a position between two beats.
 *
 * Screen (root coordinates, the status bar above): the tempo and its
 * Italian name, a dot per beat of the bar, the wooden metronome whose hub
 * starts and stops it, a thumbwheel for the tempo, and four buttons: time
 * signature, subdivision, sound and tap tempo.
 */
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

#ifdef AOS_SIM_BUILTIN
#include <time.h>
#endif

#define MT_RATE         16000
#define MT_LEAD_MS      100             /* how far ahead of the speaker the ring is kept */
#define MT_VIS_LAT_MS   30              /* the ring's tail to the air, for the pendulum */
#define MT_SND_N        800             /* 50 ms per sound */
#define MT_CHUNK        256
#define MT_TICK_MS      10
#define MT_BPM_MIN      30
#define MT_BPM_MAX      250
#define MT_BPM_DEF      100
#define MT_MAX_BEATS    12
#define MT_HIST         8
#define MT_TAPS         6
#define MT_TAP_RESET_MS 2000
#define MT_FLASH_MS     110
#define MT_GSTEP        (MT_RATE * 8 / 1000)    /* 8 ms of lost time: put it back */

/* geometry, in root coordinates (the root starts under the 30 px status bar;
 * the touch reaches root y 380) */
#define BODY_X      64
#define BODY_Y      104
#define BODY_W      240
#define BODY_H      164
#define PIV_X       184
#define PIV_Y       246
#define ARM_LEN     142
#define SWING_DEG   26.0f
#define HUB_D       52
#define WHEEL_X     24
#define WHEEL_Y     278
#define WHEEL_W     320
#define WHEEL_H     40
#define WHEEL_STEP  12                  /* px between ticks */
#define WHEEL_PX    6                   /* px of drag per BPM */
#define ROW_Y       328
#define ROW_H       52
#define BTN_W       78
#define BTN_GAP     8

enum { SND_CLICK = 0, SND_WOOD, SND_BEEP, SND_COUNT };
enum { LVL_ACC = 0, LVL_MID, LVL_BEAT, LVL_SUB, LVL_COUNT };

/* A metronome at rest: the pyramid in steps that share their base, the arm
 * standing up and its weight. No rotated shapes (they cost a layer per icon
 * on every frame of the launcher's scroll). */
static const uint8_t MT_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, 0,  28, 56, 6, 2, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, 0,  23, 52, 6, 0, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, 0,  18, 49, 6, 0, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, 0,  13, 46, 6, 0, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, 0,   8, 43, 6, 0, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, 0,   3, 40, 6, 0, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, 0,  -2, 37, 6, 0, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, 0,  -7, 34, 6, 0, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, 0, -12, 31, 6, 0, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, 0, -17, 28, 6, 0, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, 0, -22, 25, 6, 2, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, 0,  -6, 6, 60, 3, AIC_C_LIT(0x4A2A12), 255),   /* the arm    */
    AIC_RECT(AIC_CENTER, 0, -14, 16, 10, 3, AIC_C_ORANGE, 255),         /* the weight */
    AIC_RECT(AIC_CENTER, 0,  22, 10, 10, AIC_CIRCLE, AIC_C_LIT(0x4A2A12), 255),
    AIC_ARC(AIC_CENTER, 0, 2, 84, 0, 3, 0, 360, 235, 305, 0,
            AIC_C_TEXT, 0, AIC_C_TEXT, 150),                             /* the swing  */
    AIC_END
};

/* The bars, with their accents: A the first beat, M a secondary one (where
 * a group of the compound and odd meters starts), '.' the rest. In x/8 each
 * click is an eighth and the BPM counts eighths. */
typedef struct {
    const char *label;
    uint8_t     beats;
    const char *accents;
} mt_meter_t;

static const mt_meter_t METERS[] = {
    { "4/4",  4,  "A..." },
    { "3/4",  3,  "A.." },
    { "2/4",  2,  "A." },
    { "6/8",  6,  "A..M.." },
    { "5/4",  5,  "A..M." },            /* 3 + 2 */
    { "7/8",  7,  "A.M.M.." },          /* 2 + 2 + 3 */
    { "9/8",  9,  "A..M..M.." },
    { "12/8", 12, "A..M..M..M.." },
    { "1/4",  1,  "." },                /* no bar, no accent */
};
#define METER_COUNT ((int)(sizeof METERS / sizeof METERS[0]))

static const char *const SOUND_NAMES[SND_COUNT] = { N_("Clic"), N_("Madera"), N_("Bip") };

typedef struct {
    uint32_t pos;                       /* sample where the beat starts */
    uint32_t count;                     /* beats since start */
    uint8_t  beat;                      /* 0..beats-1 in the bar */
} mt_beat_t;

typedef struct {
    int16_t  snd[SND_COUNT][LVL_COUNT][MT_SND_N];      /* 19 KB: the ctx goes to PSRAM */
    int16_t  chunk[MT_CHUNK];

    /* settings */
    int      bpm, meter, sub, sound;
    bool     running;

    /* the stream */
    bool     spk;
    uint32_t pos;                       /* samples written since the speaker opened */
    uint32_t next_tick;                 /* sample of the next tick */
    uint32_t step_q, step_r, step_d, err;
    int      tick_in_beat;              /* of the next tick, 0..sub-1 */
    int      beat_in_bar;               /* of the next main beat */
    uint32_t beat_count;
    int      pend_meter, pend_sub;      /* applied on the next main beat */
    const int16_t *voice;
    int      voice_left;
    uint32_t run_ms;                    /* when it started */
    uint32_t underruns;
    uint32_t last_log_ms;

    /* the underrun guard: silence the HAL played of its own, against the
     * system clock (see guard()) */
    uint32_t g_t0, g_c0;
    int32_t  g_floor, g_comp;
    bool     g_floor_ok;
    uint32_t g_fixes;
    bool     no_guard;                  /* METRO_NOGUARD, simulator only */

    /* what is being heard */
    mt_beat_t hist[MT_HIST];
    int      hist_head, hist_n;
    float    lag;                       /* pos - heard, in samples, smoothed */
    uint32_t lag_ms, lag_pos;
    bool     lag_ok;

    /* taps */
    uint32_t taps[MT_TAPS];
    int      tap_n;

    /* the screen */
    lv_obj_t *root, *bpm_lbl, *name_lbl, *status_lbl;
    lv_obj_t *dots[MT_MAX_BEATS];
    lv_obj_t *body, *wheel, *hub, *hub_lbl;
    lv_obj_t *arm, *weight;
    lv_obj_t *btn_val[4];
    lv_point_precise_t arm_pts[2], weight_pts[2];
    uint16_t *body_buf, *wheel_buf;
    int      shown_angle10, shown_wpos, shown_beat, shown_dots;
    uint32_t shown_count;
    uint32_t flash_until;
    bool     flash_on;
    int      wheel_x0, wheel_bpm0;
    bool     wheel_drag;
    lv_timer_t *timer;
    bool     leave;

#ifdef AOS_SIM_BUILTIN
    int      bench;                     /* 0 off, 1 timer, 2 sched, 3 stream */
    lv_timer_t *bench_timer, *load_timer;
    uint64_t bench_t0, bench_next, bench_end;
    uint32_t bench_n;
    double   bench_sum_err, bench_max_err, bench_last_err;
    int      load_ms;
    FILE    *bench_csv;
#endif
} mt_t;

static mt_t *s_m;

static uint32_t now_ms(void)
{
    return (uint32_t)aos_hal_uptime_ms();
}

/* fminf and fmaxf are not in the firmware's symbol table: two lines here
 * instead of growing it for one app */
static float mt_min(float a, float b) { return a < b ? a : b; }
static float mt_max(float a, float b) { return a > b ? a : b; }

static uint16_t rgb565(uint32_t rgb)
{
    return (uint16_t)((((rgb >> 16) & 0xF8) << 8) | (((rgb >> 8) & 0xFC) << 3) | ((rgb & 0xFF) >> 3));
}

static uint32_t mix(uint32_t a, uint32_t b, float t)
{
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    int ra = (a >> 16) & 0xFF, ga = (a >> 8) & 0xFF, ba = a & 0xFF;
    int rb = (b >> 16) & 0xFF, gb = (b >> 8) & 0xFF, bb = b & 0xFF;
    int r = ra + (int)((rb - ra) * t), g = ga + (int)((gb - ga) * t), bl = ba + (int)((bb - ba) * t);
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)bl;
}

/* --------------------------------------------------------------------------
 * The sounds, synthesised once at open: three voices, four levels each.
 * The speaker is small: nothing under ~600 Hz is heard, so the woodblock is
 * pitched where a real one has its bright partials.
 * -------------------------------------------------------------------------- */
static void synth_all(mt_t *m)
{
    static const float gain[LVL_COUNT] = { 1.0f, 0.82f, 0.64f, 0.40f };
    static const float f_click[LVL_COUNT] = { 3200.0f, 2700.0f, 2400.0f, 1900.0f };
    static const float f_wood[LVL_COUNT]  = { 1250.0f, 1060.0f, 920.0f, 760.0f };
    static const float f_beep[LVL_COUNT]  = { 1760.0f, 1320.0f, 1100.0f, 880.0f };
    const float tau = 6.2831853f;
    uint32_t rnd = 0x1234567u;

    for (int s = 0; s < SND_COUNT; s++) {
        for (int l = 0; l < LVL_COUNT; l++) {
            int16_t *out = m->snd[s][l];
            float g = gain[l] * 15000.0f;
            for (int i = 0; i < MT_SND_N; i++) {
                float t = (float)i / (float)MT_RATE;
                rnd = rnd * 1664525u + 1013904223u;
                float noise = (float)((int32_t)((rnd >> 8) & 0xFFFF) - 32768) / 32768.0f;
                float v = 0.0f;
                if (s == SND_CLICK) {
                    float f = f_click[l];
                    v = (0.8f * sinf(tau * f * t) + 0.5f * noise * expf(-t / 0.0008f))
                        * expf(-t / 0.0035f);
                } else if (s == SND_WOOD) {
                    float f = f_wood[l];
                    v = 0.75f * sinf(tau * f * t) * expf(-t / 0.011f)
                      + 0.35f * sinf(tau * 2.61f * f * t) * expf(-t / 0.005f)
                      + 0.15f * sinf(tau * 4.23f * f * t) * expf(-t / 0.0025f)
                      + 0.35f * noise * expf(-t / 0.0006f);
                } else {
                    float f = f_beep[l];
                    float env = (t < 0.002f) ? t / 0.002f : expf(-(t - 0.002f) / 0.03f);
                    v = (0.85f * sinf(tau * f * t) + 0.15f * sinf(3.0f * tau * f * t)) * env;
                }
                if (i < 4) v *= (float)(i + 1) / 5.0f;                 /* no hard edge */
                if (i > MT_SND_N - 48) v *= (float)(MT_SND_N - i) / 48.0f;
                float x = v * g;
                if (x > 32000.0f) x = 32000.0f;
                if (x < -32000.0f) x = -32000.0f;
                out[i] = (int16_t)x;
            }
        }
    }
}

/* --------------------------------------------------------------------------
 * The clock in samples
 * -------------------------------------------------------------------------- */
static void step_set(mt_t *m)
{
    m->step_d = (uint32_t)(m->bpm * m->sub);
    m->step_q = (uint32_t)(MT_RATE * 60) / m->step_d;
    m->step_r = (uint32_t)(MT_RATE * 60) % m->step_d;
    m->err = 0;
}

static int level_of(const mt_t *m, int beat)
{
    char c = METERS[m->meter].accents[beat];
    return c == 'A' ? LVL_ACC : c == 'M' ? LVL_MID : LVL_BEAT;
}

/* The tick at next_tick has just been started: work out the one after. Bar
 * and subdivision changes wait for a main beat, so a bar never comes out
 * with a stray half beat in it. */
static void tick_advance(mt_t *m)
{
    m->next_tick += m->step_q;
    m->err += m->step_r;
    if (m->err >= m->step_d) {
        m->err -= m->step_d;
        m->next_tick++;
    }
    if (++m->tick_in_beat >= m->sub) {
        m->tick_in_beat = 0;
        if (++m->beat_in_bar >= METERS[m->meter].beats) {
            m->beat_in_bar = 0;
        }
        if (m->pend_meter != m->meter) {
            m->meter = m->pend_meter;
            m->beat_in_bar = 0;
        }
        if (m->pend_sub != m->sub) {
            m->sub = m->pend_sub;
            step_set(m);
        }
    }
}

static void hist_push(mt_t *m, uint32_t pos, int beat)
{
    mt_beat_t *h = &m->hist[m->hist_head];
    h->pos = pos;
    h->beat = (uint8_t)beat;
    h->count = m->beat_count++;
    m->hist_head = (m->hist_head + 1) % MT_HIST;
    if (m->hist_n < MT_HIST) m->hist_n++;
}

static void render(mt_t *m, int16_t *out, int n)
{
    for (int i = 0; i < n; i++) {
        uint32_t p = m->pos + (uint32_t)i;
        if (m->running && (int32_t)(p - m->next_tick) >= 0) {
            int lvl;
            if (m->tick_in_beat == 0) {
                lvl = level_of(m, m->beat_in_bar);
                hist_push(m, p, m->beat_in_bar);
            } else {
                lvl = LVL_SUB;
            }
            m->voice = m->snd[m->sound][lvl];
            m->voice_left = MT_SND_N;
            tick_advance(m);
        }
        if (m->voice) {
            out[i] = *m->voice++;
            if (--m->voice_left <= 0) m->voice = NULL;
        } else {
            out[i] = 0;
        }
    }
}

/* The one way the stream loses time: the ring runs dry (LVGL's thread
 * starved for longer than MT_LEAD_MS) and the HAL plays silence of its own,
 * which pushes every later click back by that much, for good. This puts it
 * back.
 *
 * The speaker has consumed pos - q samples; the system clock says it should
 * have consumed (now - t0) * 16. Their difference ('lost') is a sawtooth:
 * the HAL takes the ring a block at a time, so it climbs between takes and
 * drops a block at each. Its lowest reading ('floor') only moves when
 * silence was inserted. Acting on the sawtooth alone fired falsely on the
 * Mac, whose audio thread takes blocks irregularly (-49 ms in a clean
 * minute), so it only acts on proof: a ring found EMPTY. An underrun always
 * leaves it empty until the next refill, so none is missed. Then the time
 * lost is this reading less the floor less half a block (where in the
 * sawtooth it sits is unknown: 10 ms either way), and the grid is moved that
 * much earlier, skipping in silence any tick that fell inside the gap. The
 * beat stays on the clock's grid instead of sliding after it. On the board
 * both clocks are the same crystal. */
static void guard(mt_t *m, int q)
{
    uint32_t t = now_ms();
    int32_t lost = (int32_t)((t - m->g_t0) * (MT_RATE / 1000))
                 - (int32_t)((m->pos - (uint32_t)q) - m->g_c0) - m->g_comp;
    if (q > 0) {
        if (!m->g_floor_ok || lost < m->g_floor) {
            m->g_floor = lost;
            m->g_floor_ok = true;
        }
        return;
    }
    if (!m->g_floor_ok) return;
    int32_t d = lost - m->g_floor - (int32_t)(MT_RATE / 100);
    if (d < MT_GSTEP) return;
    m->g_comp += d;
    m->g_fixes++;
    m->next_tick -= (uint32_t)d;
    while ((int32_t)(m->next_tick - m->pos) < 0) {
        tick_advance(m);                /* fell inside the gap: not played */
    }
    aos_hal_log("metronomo", "the speaker ran dry: %ld ms put back",
                (long)(d * 1000 / MT_RATE));
}

static void guard_reset(mt_t *m)
{
    m->g_t0 = now_ms();
    m->g_c0 = m->pos - (uint32_t)aos_hal_spk_queued();
    m->g_comp = 0;
    m->g_floor_ok = false;
}

/* Keep the ring MT_LEAD_MS ahead of the speaker. Silence is written too:
 * an empty ring is filled with silence by the HAL a block at a time, and
 * that block would push every later click back. */
static void audio_fill(mt_t *m)
{
    if (!m->spk) return;
    int q = aos_hal_spk_queued();
    if (!m->running && !m->voice) {
        return;                         /* nothing to say: let it run dry */
    }
    if (m->running && q == 0 && now_ms() - m->run_ms > 500) {
        m->underruns++;                 /* the speaker played silence of its own */
    }
    if (m->running && !m->no_guard) guard(m, q);
    int want = MT_RATE * MT_LEAD_MS / 1000 - q;
    while (want > 0) {
        int n = want < MT_CHUNK ? want : MT_CHUNK;
        render(m, m->chunk, n);
        aos_hal_spk_write(m->chunk, n);
        m->pos += (uint32_t)n;          /* what did not fit is lost, the clock is not */
        want -= n;
    }
}

/* How far behind what was written the speaker is: the ring's fill plus the
 * codec's own buffers. The fill moves in blocks of 20 ms as the HAL's task
 * takes them, so it is followed by a clock that advances by itself and is
 * nudged toward each reading. */
static uint32_t heard_pos(mt_t *m)
{
    uint32_t t = now_ms();
    float meas = (float)aos_hal_spk_queued() + (float)(MT_RATE * MT_VIS_LAT_MS / 1000);
    if (!m->lag_ok) {
        m->lag = meas;
        m->lag_ok = true;
    } else {
        float written = (float)(int32_t)(m->pos - m->lag_pos);
        float played = (float)(t - m->lag_ms) * (float)MT_RATE / 1000.0f;
        m->lag += written - played;
        float e = meas - m->lag;
        if (e > 1600.0f || e < -1600.0f) m->lag = meas;
        else m->lag += e * 0.08f;
    }
    m->lag_ms = t;
    m->lag_pos = m->pos;
    return m->pos - (uint32_t)(int32_t)m->lag;
}

/* --------------------------------------------------------------------------
 * Drawing
 * -------------------------------------------------------------------------- */
static const char *tempo_name(int bpm)
{
    /* the Italian markings are the same word in every language */
    if (bpm < 40)  return "Grave";
    if (bpm < 60)  return "Largo";
    if (bpm < 66)  return "Larghetto";
    if (bpm < 76)  return "Adagio";
    if (bpm < 108) return "Andante";
    if (bpm < 120) return "Moderato";
    if (bpm < 156) return "Allegro";
    if (bpm < 176) return "Vivace";
    if (bpm < 200) return "Presto";
    return "Prestissimo";
}

static void body_draw(mt_t *m)
{
    uint16_t *b = m->body_buf;
    const int W = BODY_W, H = BODY_H;
    const int top = 6, bot = H - 14;            /* the pyramid, over the foot */
    const float tw = 34.0f, bw = 90.0f;         /* half widths */
    const int ptop = 20, pbot = bot - 8;        /* the scale plate */
    const float ptw = 15.0f, pbw = 52.0f;

    for (int y = 0; y < H; y++) {
        float fy = (float)(y - top) / (float)(bot - top);
        float hw = tw + (bw - tw) * fy;
        float pfy = (float)(y - ptop) / (float)(pbot - ptop);
        float phw = ptw + (pbw - ptw) * pfy;
        for (int x = 0; x < W; x++) {
            float dx = (float)x - W / 2.0f + 0.5f;
            uint32_t c = 0x000000;
            if (y >= bot && y < H - 2 && fabsf(dx) < bw + 8.0f) {
                c = mix(0x4A2A12, 0x2A1708, (float)(y - bot) / 12.0f);   /* the foot */
            } else if (y >= top && y < bot && fabsf(dx) < hw) {
                float edge = fabsf(dx) / hw;
                c = mix(0x9A6232, 0x5E3618, edge * edge * 0.9f + fy * 0.25f);
                if (fabsf(dx) > hw - 1.0f) c = mix(c, 0x000000, 0.5f);    /* soft edge */
                if (y >= ptop && y < pbot && fabsf(dx) < phw) {
                    c = mix(0xEADFC4, 0xC9B990, pfy * 0.6f);
                    /* the scale: a tick every 8 rows, longer every 32 */
                    int r = pbot - 4 - y;
                    if (r >= 0 && r % 8 == 0 && r < (pbot - ptop - 10)) {
                        float len = (r % 32 == 0) ? 12.0f : 6.0f;
                        if (fabsf(dx) > phw - 4.0f - len && fabsf(dx) < phw - 4.0f) {
                            c = 0x6A5030;
                        }
                    }
                    if (fabsf(dx) > phw - 1.0f) c = 0x7A5A34;
                }
            }
            b[y * W + x] = rgb565(c);
        }
    }
    lv_obj_invalidate(m->body);
}

static void wheel_draw(mt_t *m)
{
    uint16_t *b = m->wheel_buf;
    const int W = WHEEL_W, H = WHEEL_H;
    const float R = W * 0.5f * 1.04f;
    /* the wheel's turn is the tempo: the same BPM shows the same ticks */
    int off = (m->bpm * WHEEL_PX) % WHEEL_STEP;
    for (int x = 0; x < W; x++) {
        float u = ((float)x + 0.5f - W / 2.0f) / R;          /* sin of the angle */
        float shade = sqrtf(mt_max(0.0f, 1.0f - u * u));
        uint32_t base = mix(0x0A0A0C, 0x4A4A50, shade);
        for (int y = 0; y < H; y++) {
            float vy = fabsf((float)y - H / 2.0f) / (H / 2.0f);
            uint32_t c = mix(base, 0x000000, vy * vy * 0.6f);
            if (y == 0 || y == H - 1) c = 0x000000;
            b[y * W + x] = rgb565(c);
        }
    }
    /* ticks on the cylinder: equally spaced in angle, packed toward the edges */
    for (int k = -40; k <= 40; k++) {
        float arc = (float)(k * WHEEL_STEP - off) / R;      /* radians */
        if (arc <= -1.5f || arc >= 1.5f) continue;
        float sx = sinf(arc) * R + W / 2.0f;
        float shade = cosf(arc);
        int x0 = (int)sx;
        if (x0 < 1 || x0 >= W - 2) continue;
        uint32_t c = mix(0x202024, 0xD8D8DE, shade);
        for (int y = 8; y < H - 8; y++) {
            b[y * W + x0] = rgb565(c);
            if (shade > 0.6f) b[y * W + x0 + 1] = rgb565(mix(c, 0x000000, 0.45f));
        }
    }
    /* the marker */
    for (int y = 2; y < H - 2; y++) {
        b[y * W + W / 2 - 1] = rgb565(0xFF9F0A);
        b[y * W + W / 2] = rgb565(0xFF9F0A);
    }
    lv_obj_invalidate(m->wheel);
}

static void line_box(lv_obj_t *line, lv_point_precise_t *pts, float x0, float y0,
                     float x1, float y1, int width)
{
    int pad = width / 2 + 2;
    int lx = (int)mt_min(x0, x1) - pad, ly = (int)mt_min(y0, y1) - pad;
    int hx = (int)mt_max(x0, x1) + pad, hy = (int)mt_max(y0, y1) + pad;
    pts[0].x = (lv_value_precise_t)(x0 - lx);
    pts[0].y = (lv_value_precise_t)(y0 - ly);
    pts[1].x = (lv_value_precise_t)(x1 - lx);
    pts[1].y = (lv_value_precise_t)(y1 - ly);
    lv_obj_set_pos(line, lx, ly);
    lv_obj_set_size(line, hx - lx + 1, hy - ly + 1);
    lv_line_set_points(line, pts, 2);
}

/* where the weight sits on the arm: up for slow, down for fast, as on a
 * real one */
static float weight_frac(int bpm)
{
    return 0.32f + 0.58f * (float)(MT_BPM_MAX - bpm) / (float)(MT_BPM_MAX - MT_BPM_MIN);
}

static void pendulum_set(mt_t *m, float deg)
{
    int a10 = (int)(deg * 10.0f);
    int wp = (int)(weight_frac(m->bpm) * 100.0f);
    if (a10 == m->shown_angle10 && wp == m->shown_wpos) return;
    m->shown_angle10 = a10;
    m->shown_wpos = wp;
    float r = deg * 3.14159265f / 180.0f;
    float sx = sinf(r), cy = cosf(r);
    float tx = PIV_X + sx * ARM_LEN, ty = PIV_Y - cy * ARM_LEN;
    line_box(m->arm, m->arm_pts, PIV_X, PIV_Y, tx, ty, 6);
    float f = weight_frac(m->bpm) * ARM_LEN;
    float w0 = f - 11.0f, w1 = f + 11.0f;
    line_box(m->weight, m->weight_pts, PIV_X + sx * w0, PIV_Y - cy * w0,
             PIV_X + sx * w1, PIV_Y - cy * w1, 22);
}

static void dots_layout(mt_t *m)
{
    int n = METERS[m->meter].beats;
    int gap = n > 8 ? 22 : 28;
    int x0 = 184 - (n - 1) * gap / 2;
    for (int i = 0; i < MT_MAX_BEATS; i++) {
        if (i < n) {
            lv_obj_remove_flag(m->dots[i], LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_pos(m->dots[i], x0 + i * gap - 7, 86);
        } else {
            lv_obj_add_flag(m->dots[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
    m->shown_dots = n;
    m->shown_beat = -2;
}

static void dots_show(mt_t *m, int beat, bool flash)
{
    int n = METERS[m->meter].beats;
    for (int i = 0; i < n; i++) {
        char c = METERS[m->meter].accents[i];
        bool on = (i == beat);
        uint32_t col = on ? (c == 'A' ? 0xFF9F0A : c == 'M' ? 0xFFD60A : 0xFFFFFF)
                          : (c == 'A' ? 0x5A3A10 : c == 'M' ? 0x4A4420 : 0x3A3A3C);
        int d = (on && flash) ? 20 : 14;
        lv_obj_set_style_bg_color(m->dots[i], lv_color_hex(col), 0);
        lv_obj_set_size(m->dots[i], d, d);
        int gap = n > 8 ? 22 : 28;
        int x0 = 184 - (n - 1) * gap / 2;
        lv_obj_set_pos(m->dots[i], x0 + i * gap - d / 2, 93 - d / 2);
    }
}

static void labels_refresh(mt_t *m)
{
    char buf[24];
    snprintf(buf, sizeof buf, "%d", m->bpm);
    lv_label_set_text(m->bpm_lbl, buf);
    lv_label_set_text(m->name_lbl, tempo_name(m->bpm));
    lv_label_set_text(m->btn_val[0], METERS[m->pend_meter].label);
    snprintf(buf, sizeof buf, "\xC3\x97%d", m->pend_sub);         /* ×n */
    lv_label_set_text(m->btn_val[1], buf);
    lv_label_set_text(m->btn_val[2], _(SOUND_NAMES[m->sound]));
}

static void status_set(mt_t *m, const char *text)
{
    lv_label_set_text(m->status_lbl, text);
}

static void hub_refresh(mt_t *m)
{
    lv_label_set_text(m->hub_lbl, m->running ? LV_SYMBOL_STOP : LV_SYMBOL_PLAY);
    lv_obj_set_style_text_align(m->hub_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(m->hub_lbl, LV_ALIGN_CENTER, m->running ? 0 : 2, 0);
}

/* --------------------------------------------------------------------------
 * Controls
 * -------------------------------------------------------------------------- */
static void save(mt_t *m)
{
    aos_hal_pref_set_i32("mt_bpm", m->bpm);
    aos_hal_pref_set_i32("mt_meter", m->pend_meter);
    aos_hal_pref_set_i32("mt_sub", m->pend_sub);
    aos_hal_pref_set_i32("mt_snd", m->sound);
}

static void bpm_set(mt_t *m, int bpm)
{
    if (bpm < MT_BPM_MIN) bpm = MT_BPM_MIN;
    if (bpm > MT_BPM_MAX) bpm = MT_BPM_MAX;
    if (bpm == m->bpm) return;
    m->bpm = bpm;
    step_set(m);                        /* from the next tick on */
    labels_refresh(m);
    wheel_draw(m);
}

static void start(mt_t *m)
{
    if (m->running) return;
    if (!m->spk) {
        m->spk = aos_hal_spk_open(MT_RATE);
        if (!m->spk) {
            status_set(m, _("El parlante está ocupado"));
            return;
        }
        m->pos = 0;
    }
    m->meter = m->pend_meter;
    m->sub = m->pend_sub;
    step_set(m);
    m->tick_in_beat = 0;
    m->beat_in_bar = 0;
    m->hist_n = 0;
    m->lag_ok = false;
    m->next_tick = m->pos;              /* the first click is the next sample written */
    m->running = true;
    m->run_ms = now_ms();
    m->underruns = 0;
    m->g_fixes = 0;
    guard_reset(m);
    m->shown_count = (uint32_t)-1;
    hub_refresh(m);
    status_set(m, "");
    audio_fill(m);
    aos_hal_log("metronomo", "start %d BPM %s x%d", m->bpm, METERS[m->meter].label, m->sub);
}

static void stop(mt_t *m)
{
    if (!m->running) return;
    m->running = false;
    hub_refresh(m);
    dots_show(m, -1, false);
    m->shown_beat = -1;
    aos_hal_log("metronomo", "stop after %lu beats, %lu underruns",
                (unsigned long)m->beat_count, (unsigned long)m->underruns);
}

static void toggle_cb(lv_event_t *e)
{
    mt_t *m = lv_event_get_user_data(e);
    if (m->running) stop(m);
    else start(m);
}

static void plus_cb(lv_event_t *e)
{
    mt_t *m = lv_event_get_user_data(e);
    int d = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_target(e));
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_RELEASED) {
        save(m);
        return;
    }
    if (code == LV_EVENT_LONG_PRESSED_REPEAT) d *= 5;
    bpm_set(m, m->bpm + d);
}

static void wheel_cb(lv_event_t *e)
{
    mt_t *m = lv_event_get_user_data(e);
    lv_event_code_t code = lv_event_get_code(e);
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    if (code == LV_EVENT_PRESSED) {
        m->wheel_x0 = p.x;
        m->wheel_bpm0 = m->bpm;
        m->wheel_drag = true;
    } else if (code == LV_EVENT_PRESSING && m->wheel_drag) {
        bpm_set(m, m->wheel_bpm0 + (p.x - m->wheel_x0) / WHEEL_PX);
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        m->wheel_drag = false;
        save(m);
    }
}

static void meter_cb(lv_event_t *e)
{
    mt_t *m = lv_event_get_user_data(e);
    m->pend_meter = (m->pend_meter + 1) % METER_COUNT;
    if (!m->running) m->meter = m->pend_meter;
    labels_refresh(m);
    if (!m->running) {
        dots_layout(m);
        dots_show(m, -1, false);
    }
    save(m);
}

static void sub_cb(lv_event_t *e)
{
    mt_t *m = lv_event_get_user_data(e);
    m->pend_sub = m->pend_sub % 4 + 1;
    if (!m->running) {
        m->sub = m->pend_sub;
        step_set(m);
    }
    labels_refresh(m);
    save(m);
}

static void sound_cb(lv_event_t *e)
{
    mt_t *m = lv_event_get_user_data(e);
    m->sound = (m->sound + 1) % SND_COUNT;
    labels_refresh(m);
    save(m);
    if (!m->running && m->spk) {
        /* a taste of it, in the stream's own timeline */
        m->voice = m->snd[m->sound][LVL_ACC];
        m->voice_left = MT_SND_N;
        audio_fill(m);
    } else if (!m->running) {
        aos_hal_beep(1000, 30);
    }
}

/* Tap tempo, on the press and not the release: the press is when the
 * finger meant the beat. The last few taps are averaged, and while it runs
 * the next beat is moved onto the next tap. */
static void tap_cb(lv_event_t *e)
{
    mt_t *m = lv_event_get_user_data(e);
    uint32_t t = now_ms();
    if (m->tap_n > 0 && t - m->taps[m->tap_n - 1] > MT_TAP_RESET_MS) m->tap_n = 0;
    if (m->tap_n == MT_TAPS) {
        memmove(m->taps, m->taps + 1, (MT_TAPS - 1) * sizeof m->taps[0]);
        m->tap_n--;
    }
    m->taps[m->tap_n++] = t;
    char buf[48];
    if (m->tap_n < 2) {
        snprintf(buf, sizeof buf, "%s", _("Seguí tocando al tempo"));
        status_set(m, buf);
        return;
    }
    uint32_t span = m->taps[m->tap_n - 1] - m->taps[0];
    int bpm = (int)((60000u * (uint32_t)(m->tap_n - 1) + span / 2) / span);
    bpm_set(m, bpm);
    snprintf(buf, sizeof buf, _("%d toques: %d BPM"), m->tap_n, m->bpm);
    status_set(m, buf);
    if (m->running && m->spk) {
        /* the next main beat one interval after this tap, as heard */
        uint32_t heard = heard_pos(m);
        uint32_t beat = (uint32_t)(MT_RATE * 60 / m->bpm);
        uint32_t target = heard + beat;
        if ((int32_t)(target - m->pos) > 0) {
            m->next_tick = target;
            m->tick_in_beat = 0;
            m->err = 0;
        }
    }
    save(m);
}

static void gesture_cb(lv_event_t *e)
{
    mt_t *m = lv_event_get_user_data(e);
    if (m->wheel_drag) return;
    if (lv_indev_get_gesture_dir(lv_indev_active()) == LV_DIR_RIGHT) {
        m->leave = true;                /* acted on from the timer: back destroys the app */
    }
}

/* --------------------------------------------------------------------------
 * The frame
 * -------------------------------------------------------------------------- */
static void frame_cb(lv_timer_t *t)
{
    mt_t *m = lv_timer_get_user_data(t);
    if (m->leave) {
        m->leave = false;
        aos_ui_back();
        return;
    }
#ifdef AOS_SIM_BUILTIN
    if (m->bench == 1 || m->bench == 2) return;
#endif
    audio_fill(m);

    uint32_t tnow = now_ms();
    if (m->running && m->spk && m->hist_n > 0) {
        uint32_t heard = heard_pos(m);
        /* the last beat already heard, and the one after it */
        const mt_beat_t *last = NULL, *next = NULL;
        for (int k = 0; k < m->hist_n; k++) {
            const mt_beat_t *h = &m->hist[(m->hist_head - 1 - k + MT_HIST) % MT_HIST];
            if ((int32_t)(heard - h->pos) >= 0) { last = h; break; }
            next = h;
        }
        if (last) {
            uint32_t span = next ? next->pos - last->pos
                                 : (uint32_t)(MT_RATE * 60 / m->bpm);
            float ph = (float)(heard - last->pos) / (float)span;
            if (ph > 1.0f) ph = 1.0f;
            float side = (last->count & 1) ? -1.0f : 1.0f;
            pendulum_set(m, -side * SWING_DEG * cosf(3.14159265f * ph));
            if (last->count != m->shown_count) {
                m->shown_count = last->count;
                m->shown_beat = last->beat;
                m->flash_until = tnow + MT_FLASH_MS;
                m->flash_on = true;
                dots_show(m, last->beat, true);
                lv_obj_set_style_bg_color(m->hub, lv_color_hex(last->beat == 0 &&
                    METERS[m->meter].accents[0] == 'A' ? 0xB06A20 : 0x6A4424), 0);
            } else if (m->flash_on && (int32_t)(tnow - m->flash_until) >= 0) {
                m->flash_on = false;
                dots_show(m, m->shown_beat, false);
                lv_obj_set_style_bg_color(m->hub, lv_color_hex(0x3A2412), 0);
            }
        } else {
            pendulum_set(m, -SWING_DEG);   /* waiting for the first click to sound */
        }
        if (METERS[m->meter].beats != m->shown_dots) dots_layout(m);
        if (tnow - m->last_log_ms > 30000) {
            m->last_log_ms = tnow;
            aos_hal_log("metronomo", "%lu beats, %lu underruns, %lu put back (%ld ms), ring %d",
                        (unsigned long)m->beat_count, (unsigned long)m->underruns,
                        (unsigned long)m->g_fixes, (long)(m->g_comp * 1000 / MT_RATE),
                        aos_hal_spk_queued());
        }
    } else if (!m->running) {
        pendulum_set(m, 0.0f);
        if (m->flash_on) {
            m->flash_on = false;
            lv_obj_set_style_bg_color(m->hub, lv_color_hex(0x3A2412), 0);
        }
    }
}

/* --------------------------------------------------------------------------
 * Measuring, in the simulator only
 *
 * METRO_BENCH=timer   a periodic lv_timer of 60000/bpm ms calls aos_hal_beep()
 * METRO_BENCH=sched   a 5 ms lv_timer beeps when the clock passes the next
 *                     beat, the beats counted from the start (absolute)
 * METRO_BENCH=stream  the app as it is, started by itself
 * METRO_BENCH_S       seconds to run (60), then it prints and exits
 * METRO_BPM           the tempo for the run
 * METRO_LOAD_MS       busy-wait this long every 33 ms, a board's frame
 * METRO_CSV           where the timer modes write each call's error
 * METRO_VOL           the simulator's volume for the run (0..100)
 * METRO_NOGUARD       without the underrun guard, to see what it does
 *
 * The timer modes time the CALL; what is heard is measured on
 * AOS_SIM_TONE_TAP / AOS_SIM_SPK_TAP by apps/metronomo/bench/onsets.py.
 * -------------------------------------------------------------------------- */
#ifdef AOS_SIM_BUILTIN
static uint64_t bench_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}

static void bench_note(mt_t *m, uint64_t t)
{
    double ideal = (double)m->bench_t0 + (double)m->bench_n * 60e6 / m->bpm;
    double err = ((double)t - ideal) / 1000.0;          /* ms */
    if (m->bench_csv) fprintf(m->bench_csv, "%u,%.3f\n", (unsigned)m->bench_n, err);
    m->bench_last_err = err;
    m->bench_n++;
}

static void bench_finish(mt_t *m)
{
    if (m->bench_csv) fclose(m->bench_csv);
    printf("[metro-bench] mode %d, %u calls, last call %.2f ms off the ideal grid\n",
           m->bench, (unsigned)m->bench_n, m->bench_last_err);
    if (m->spk) {
        printf("[metro-bench] stream: %lu beats, %lu underruns seen by the app, "
               "%lu put back (%ld ms)\n",
               (unsigned long)m->beat_count, (unsigned long)m->underruns,
               (unsigned long)m->g_fixes, (long)(m->g_comp * 1000 / MT_RATE));
        aos_hal_spk_close();
    }
    fflush(stdout);
    exit(0);
}

static void bench_timer_cb(lv_timer_t *t)
{
    mt_t *m = lv_timer_get_user_data(t);
    uint64_t now = bench_us();
    if (now >= m->bench_end) bench_finish(m);
    if (m->bench == 1) {
        aos_hal_beep(1000, 30);
        bench_note(m, now);
    } else if (m->bench == 2) {
        if (now >= m->bench_next) {
            aos_hal_beep(1000, 30);
            bench_note(m, now);
            m->bench_next = m->bench_t0 + (uint64_t)((double)m->bench_n * 60e6 / m->bpm);
        }
    }
}

static void bench_load_cb(lv_timer_t *t)
{
    mt_t *m = lv_timer_get_user_data(t);
    uint64_t until = bench_us() + (uint64_t)m->load_ms * 1000u;
    while (bench_us() < until) {
    }
}

static void bench_start(mt_t *m)
{
    const char *mode = getenv("METRO_BENCH");
    if (!mode) return;
    m->bench = strcmp(mode, "timer") == 0 ? 1 : strcmp(mode, "sched") == 0 ? 2 : 3;
    const char *v = getenv("METRO_BPM");
    if (v) bpm_set(m, atoi(v));
    v = getenv("METRO_BENCH_S");
    uint64_t secs = v ? (uint64_t)atoi(v) : 60;
    v = getenv("METRO_LOAD_MS");
    m->load_ms = v ? atoi(v) : 0;
    m->no_guard = getenv("METRO_NOGUARD") != NULL;
    v = getenv("METRO_VOL");
    if (v) aos_hal_volume_set(atoi(v));         /* the simulator's, in memory */
    v = getenv("METRO_CSV");
    m->bench_csv = v ? fopen(v, "w") : NULL;
    m->bench_t0 = bench_us();
    m->bench_next = m->bench_t0;
    m->bench_end = m->bench_t0 + secs * 1000000u;
    if (m->load_ms > 0) m->load_timer = lv_timer_create(bench_load_cb, 33, m);
    if (m->bench == 1) {
        m->bench_timer = lv_timer_create(bench_timer_cb, (uint32_t)(60000 / m->bpm), m);
        bench_timer_cb(m->bench_timer);
    } else if (m->bench == 2) {
        m->bench_timer = lv_timer_create(bench_timer_cb, 5, m);
    } else {
        m->bench_timer = lv_timer_create(bench_timer_cb, 100, m);
        start(m);
    }
    printf("[metro-bench] mode %s, %d BPM, %u s, load %d ms\n", mode, m->bpm,
           (unsigned)secs, m->load_ms);
}
#endif

/* --------------------------------------------------------------------------
 * Building the screen
 * -------------------------------------------------------------------------- */
static lv_obj_t *round_btn(lv_obj_t *parent, int x, int y, int d, const char *sym)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, d, d);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x2C2C2E), 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x48484A), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, sym);
    lv_obj_set_style_text_font(l, aos_font_body, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(0xFFFFFF), 0);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_center(l);
    return b;
}

static lv_obj_t *row_btn(mt_t *m, int i, const char *caption, lv_event_cb_t cb,
                         lv_event_code_t code)
{
    lv_obj_t *b = lv_obj_create(m->root);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, BTN_W, ROW_H);
    lv_obj_set_pos(b, 16 + i * (BTN_W + BTN_GAP), ROW_Y);
    lv_obj_set_style_radius(b, 14, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(i == 3 ? 0x5A3414 : 0x1C1C1E), 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(i == 3 ? 0x8A5222 : 0x3A3A3C), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, cb, code, m);

    if (caption) {
        lv_obj_t *c = lv_label_create(b);
        lv_label_set_text(c, caption);
        lv_obj_set_style_text_font(c, &aos_montserrat_14, 0);
        lv_obj_set_style_text_color(c, lv_color_hex(0x8E8E93), 0);
        lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_align(c, LV_ALIGN_TOP_MID, 0, 5);
        lv_obj_t *v = lv_label_create(b);
        lv_label_set_text(v, "");
        lv_obj_set_style_text_font(v, aos_font_small, 0);
        lv_obj_set_style_text_color(v, lv_color_hex(0xFFFFFF), 0);
        lv_obj_remove_flag(v, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_align(v, LV_ALIGN_BOTTOM_MID, 0, -7);
        m->btn_val[i] = v;
    } else {
        lv_obj_t *v = lv_label_create(b);
        lv_label_set_text(v, _("Toque"));
        lv_obj_set_style_text_font(v, aos_font_body, 0);
        lv_obj_set_style_text_color(v, lv_color_hex(0xFFFFFF), 0);
        lv_obj_remove_flag(v, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_center(v);
        m->btn_val[i] = v;
    }
    return b;
}

static lv_obj_t *line_new(lv_obj_t *parent, int width, uint32_t color)
{
    lv_obj_t *l = lv_line_create(parent);
    lv_obj_set_style_line_width(l, width, 0);
    lv_obj_set_style_line_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_line_rounded(l, true, 0);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

static void *mt_create(aos_app_t *self, lv_obj_t *root)
{
    (void)self;
    mt_t *m = lv_malloc_zeroed(sizeof(mt_t));
    if (!m) return NULL;
    m->body_buf = lv_malloc(BODY_W * BODY_H * 2);
    m->wheel_buf = lv_malloc(WHEEL_W * WHEEL_H * 2);
    if (!m->body_buf || !m->wheel_buf) {
        lv_free(m->body_buf);
        lv_free(m->wheel_buf);
        lv_free(m);
        return NULL;
    }
    s_m = m;
    m->root = root;

    int32_t v;
    m->bpm   = aos_hal_pref_get_i32("mt_bpm", &v) ? (int)v : MT_BPM_DEF;
    m->meter = aos_hal_pref_get_i32("mt_meter", &v) ? (int)v : 0;
    m->sub   = aos_hal_pref_get_i32("mt_sub", &v) ? (int)v : 1;
    m->sound = aos_hal_pref_get_i32("mt_snd", &v) ? (int)v : SND_WOOD;
    if (m->bpm < MT_BPM_MIN || m->bpm > MT_BPM_MAX) m->bpm = MT_BPM_DEF;
    if (m->meter < 0 || m->meter >= METER_COUNT) m->meter = 0;
    if (m->sub < 1 || m->sub > 4) m->sub = 1;
    if (m->sound < 0 || m->sound >= SND_COUNT) m->sound = SND_WOOD;
    m->pend_meter = m->meter;
    m->pend_sub = m->sub;
    step_set(m);
    synth_all(m);
    m->shown_angle10 = 99999;
    m->shown_beat = -1;

    lv_obj_set_style_bg_color(root, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(root, gesture_cb, LV_EVENT_GESTURE, m);

    /* the tempo */
    m->bpm_lbl = lv_label_create(root);
    lv_obj_set_style_text_font(m->bpm_lbl, aos_font_huge, 0);
    lv_obj_set_style_text_color(m->bpm_lbl, lv_color_hex(0xFFFFFF), 0);
    lv_obj_align(m->bpm_lbl, LV_ALIGN_TOP_MID, 0, 2);
    lv_obj_t *unit = lv_label_create(root);
    lv_label_set_text(unit, "BPM");
    lv_obj_set_style_text_font(unit, &aos_montserrat_14, 0);
    lv_obj_set_style_text_color(unit, lv_color_hex(0x8E8E93), 0);
    lv_obj_align(unit, LV_ALIGN_TOP_MID, 0, 52);
    m->name_lbl = lv_label_create(root);
    lv_obj_set_style_text_font(m->name_lbl, aos_font_small, 0);
    lv_obj_set_style_text_color(m->name_lbl, lv_color_hex(0xC9B990), 0);
    lv_obj_align(m->name_lbl, LV_ALIGN_TOP_MID, 0, 66);

    lv_obj_t *minus = round_btn(root, 28, 10, 58, LV_SYMBOL_MINUS);
    lv_obj_set_user_data(minus, (void *)(intptr_t)-1);
    lv_obj_t *plus = round_btn(root, 368 - 28 - 58, 10, 58, LV_SYMBOL_PLUS);
    lv_obj_set_user_data(plus, (void *)(intptr_t)1);
    lv_obj_add_event_cb(minus, plus_cb, LV_EVENT_PRESSED, m);
    lv_obj_add_event_cb(minus, plus_cb, LV_EVENT_LONG_PRESSED_REPEAT, m);
    lv_obj_add_event_cb(plus, plus_cb, LV_EVENT_PRESSED, m);
    lv_obj_add_event_cb(plus, plus_cb, LV_EVENT_LONG_PRESSED_REPEAT, m);
    lv_obj_add_event_cb(minus, plus_cb, LV_EVENT_RELEASED, m);
    lv_obj_add_event_cb(plus, plus_cb, LV_EVENT_RELEASED, m);

    /* a dot per beat */
    for (int i = 0; i < MT_MAX_BEATS; i++) {
        lv_obj_t *d = lv_obj_create(root);
        lv_obj_remove_style_all(d);
        lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
        lv_obj_remove_flag(d, LV_OBJ_FLAG_CLICKABLE);
        m->dots[i] = d;
    }

    /* the metronome: the body is a canvas drawn once; the arm and its weight
     * are two lines over it whose boxes follow them, so a frame redraws a
     * strip and not the body */
    m->body = lv_canvas_create(root);
    lv_canvas_set_buffer(m->body, m->body_buf, BODY_W, BODY_H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(m->body, BODY_X, BODY_Y);
    lv_obj_add_flag(m->body, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(m->body, toggle_cb, LV_EVENT_CLICKED, m);
    body_draw(m);

    m->arm = line_new(root, 6, 0xD8D8E0);
    m->weight = line_new(root, 22, 0xE0A030);

    m->hub = lv_obj_create(root);
    lv_obj_remove_style_all(m->hub);
    lv_obj_set_size(m->hub, HUB_D, HUB_D);
    lv_obj_set_pos(m->hub, PIV_X - HUB_D / 2, PIV_Y - HUB_D / 2);
    lv_obj_set_style_radius(m->hub, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(m->hub, lv_color_hex(0x3A2412), 0);
    lv_obj_set_style_bg_opa(m->hub, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(m->hub, lv_color_hex(0xD8D8E0), 0);
    lv_obj_set_style_border_width(m->hub, 3, 0);
    lv_obj_add_flag(m->hub, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(m->hub, toggle_cb, LV_EVENT_CLICKED, m);
    m->hub_lbl = lv_label_create(m->hub);
    lv_obj_set_style_text_font(m->hub_lbl, aos_font_body, 0);
    lv_obj_set_style_text_color(m->hub_lbl, lv_color_hex(0xFFFFFF), 0);
    lv_obj_remove_flag(m->hub_lbl, LV_OBJ_FLAG_CLICKABLE);
    hub_refresh(m);

    /* the thumbwheel */
    m->wheel = lv_canvas_create(root);
    lv_canvas_set_buffer(m->wheel, m->wheel_buf, WHEEL_W, WHEEL_H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(m->wheel, WHEEL_X, WHEEL_Y);
    lv_obj_add_flag(m->wheel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(m->wheel, wheel_cb, LV_EVENT_PRESSED, m);
    lv_obj_add_event_cb(m->wheel, wheel_cb, LV_EVENT_PRESSING, m);
    lv_obj_add_event_cb(m->wheel, wheel_cb, LV_EVENT_RELEASED, m);
    lv_obj_add_event_cb(m->wheel, wheel_cb, LV_EVENT_PRESS_LOST, m);

    /* the row */
    row_btn(m, 0, _("Compás"), meter_cb, LV_EVENT_CLICKED);
    row_btn(m, 1, _("Subdiv."), sub_cb, LV_EVENT_CLICKED);
    row_btn(m, 2, _("Sonido"), sound_cb, LV_EVENT_CLICKED);
    row_btn(m, 3, NULL, tap_cb, LV_EVENT_PRESSED);

    m->status_lbl = lv_label_create(root);
    lv_label_set_text(m->status_lbl, "");
    lv_obj_set_style_text_font(m->status_lbl, &aos_montserrat_14, 0);
    lv_obj_set_style_text_color(m->status_lbl, lv_color_hex(0x8E8E93), 0);
    lv_obj_set_width(m->status_lbl, 300);
    lv_obj_set_style_text_align(m->status_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(m->status_lbl, LV_ALIGN_TOP_MID, 0, 386);

    labels_refresh(m);
    wheel_draw(m);
    dots_layout(m);
    dots_show(m, -1, false);
    pendulum_set(m, 0.0f);

    m->timer = lv_timer_create(frame_cb, MT_TICK_MS, m);

    /* The speaker is opened now, not on the first start: opening it waits
     * for the codec (up to 0.8 s on the board), and a start that waits is a
     * start that comes late. */
#ifdef AOS_SIM_BUILTIN
    const char *bench = getenv("METRO_BENCH");
    if (!bench || strcmp(bench, "stream") == 0)
#endif
    {
        m->spk = aos_hal_spk_open(MT_RATE);
        if (!m->spk) aos_hal_log("metronomo", "speaker did not open");
    }
#ifdef AOS_SIM_BUILTIN
    bench_start(m);
#endif
    return m;
}

static void mt_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    mt_t *m = inst;
    if (!m) return;
    if (m->timer) lv_timer_delete(m->timer);
#ifdef AOS_SIM_BUILTIN
    if (m->bench_timer) lv_timer_delete(m->bench_timer);
    if (m->load_timer) lv_timer_delete(m->load_timer);
#endif
    if (m->running) stop(m);
    if (m->spk) aos_hal_spk_close();
    save(m);
    lv_free(m->body_buf);
    lv_free(m->wheel_buf);
    lv_free(m);
    s_m = NULL;
}

static bool mt_init(aos_app_t *app)
{
    app->desc.id       = "aos.metronome";        /* before the icon: it is keyed by id */
    app->desc.name     = "Metrónomo";
    app->desc.icon     = LV_SYMBOL_AUDIO;
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = 0x8A5226;
    app->desc.color_b  = 0x3A1E0A;
    app->desc.order    = 79;
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_NO_SWIPE |
                         AOS_APP_FLAG_LONG_DRAG;
    aos_icon_set_ops(app, MT_ICON, sizeof MT_ICON);

    app->create  = mt_create;
    app->destroy = mt_destroy;
    return true;
}

AOS_APP_ENTRY(mt_init);
