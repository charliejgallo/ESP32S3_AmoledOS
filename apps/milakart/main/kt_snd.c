/*
 * MILA KART - the sound (see kt_snd.h); Explorador's voices
 */
#include "kt_snd.h"

#include "aos_hal.h"

#include <math.h>
#include <string.h>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

#define RATE     16000
#define STEP     (1.0f / RATE)
#define TARGET   1600           /* samples queued: 100 ms. A frame may hold LVGL's thread for 60 */
#define VOICES   12

enum { K_TONE = 0, K_NOISE, K_BOOM, K_SQUARE };

typedef struct {
    bool  on;
    int   kind;
    float f0, f1;
    float amp, ph, lp, lp2;
    int   t, dur, delay;
    float inv;                  /* 1 / dur */
} voice_t;

static bool    s_open, s_on = true;
static voice_t s_v[VOICES];
static float   s_speed, s_slide, s_push, s_dust, s_drive, s_pitch = 1;
static float   s_eng_ph, s_eng_ph2, s_eng_a, s_eng_f, s_eng_lp;
static float   s_sq_ph, s_sq_a, s_sq_lp, s_sq_f;        /* the screech */
static float   s_dust_lp, s_dust_lp2, s_dust_a;
static float   s_push_lp, s_push_a;
static uint32_t s_rng = 0x2545F491u;
static float   s_sin[256];
static bool    s_sin_ok;

static inline float minf(float a, float b)
{
    return a < b ? a : b;
}

static inline float noise(void)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return (float)(int32_t)s_rng * (1.0f / 2147483648.0f);
}

/* a sine from a table, the phase in turns */
static inline float tsin(float ph)
{
    int i = (int)(ph * 256.0f) & 255;
    return s_sin[i];
}

void kz_enable(bool on)
{
    s_on = on;
}

void kz_open(void)
{
    if (s_open) return;
    if (!s_sin_ok) {
        for (int i = 0; i < 256; i++) s_sin[i] = sinf((float)i * (6.2831853f / 256.0f));
        s_sin_ok = true;
    }
    memset(s_v, 0, sizeof s_v);
    s_open = aos_hal_spk_open(RATE);
    if (!s_open) aos_hal_log("milakart", "no speaker");
}

void kz_close(void)
{
    if (!s_open) return;
    aos_hal_spk_close();
    s_open = false;
}

void kz_set(float speed, float slide, float push, float dust, float pitch, bool driving)
{
    s_speed = speed;
    s_slide = slide;
    s_push = push;
    s_dust = dust;
    s_pitch = pitch;
    s_drive = driving ? 1.0f : 0.0f;
}

static void voice(int kind, float f0, float f1, float amp, int ms, int delay_ms)
{
    int k = 0;
    for (int i = 0; i < VOICES; i++)
        if (!s_v[i].on) {
            k = i;
            break;
        }
    voice_t *v = &s_v[k];
    memset(v, 0, sizeof *v);
    v->on = true;
    v->kind = kind;
    v->f0 = f0;
    v->f1 = f1;
    v->amp = amp;
    v->dur = ms * (RATE / 1000);
    v->inv = 1.0f / (float)v->dur;
    v->delay = delay_ms * (RATE / 1000);
}

void kz_cue(int id)
{
    if (!s_on || !s_open) return;
    switch (id) {
    case KZ_COUNT: voice(K_TONE, 660, 660, 0.22f, 160, 0); break;
    case KZ_GO:
        voice(K_TONE, 1320, 1320, 0.24f, 420, 0);
        voice(K_TONE, 1980, 1980, 0.10f, 420, 0);
        break;
    case KZ_LAP:
        voice(K_TONE, 988, 988, 0.17f, 110, 0);
        voice(K_TONE, 1318, 1318, 0.17f, 220, 90);
        break;
    case KZ_LAST:
        for (int i = 0; i < 3; i++) voice(K_TONE, 1175, 1175, 0.18f, 90, i * 130);
        voice(K_TONE, 1568, 1568, 0.18f, 300, 390);
        break;
    case KZ_END:
        voice(K_TONE, 784, 784, 0.18f, 200, 0);
        voice(K_TONE, 1175, 1175, 0.18f, 400, 160);
        break;
    case KZ_WON:
        voice(K_TONE, 784, 784, 0.2f, 150, 0);
        voice(K_TONE, 988, 988, 0.2f, 150, 140);
        voice(K_TONE, 1175, 1175, 0.2f, 150, 280);
        voice(K_TONE, 1568, 1568, 0.22f, 620, 420);
        voice(K_TONE, 1976, 1976, 0.10f, 620, 420);
        break;
    case KZ_LOST:
        voice(K_TONE, 660, 610, 0.17f, 240, 0);
        voice(K_TONE, 523, 470, 0.17f, 420, 210);
        break;
    case KZ_RECORD:
        for (int i = 0; i < 4; i++) voice(K_TONE, 1046 + 262 * (float)i, 1046 + 262 * (float)i, 0.16f, 140, 90 * i);
        break;
    case KZ_PICK:
        voice(K_NOISE, 5200, 1800, 0.12f, 90, 0);
        voice(K_TONE, 1318, 1760, 0.12f, 110, 0);
        break;
    case KZ_DRAWN: voice(K_TONE, 1976, 1976, 0.12f, 130, 0); break;
    case KZ_THROW:
        voice(K_NOISE, 1200, 4200, 0.16f, 190, 0);
        voice(K_TONE, 420, 900, 0.09f, 160, 0);
        break;
    case KZ_PUSH:
        voice(K_NOISE, 900, 4600, 0.22f, 480, 0);
        voice(K_SQUARE, 150, 330, 0.05f, 320, 0);
        break;
    case KZ_HIT:
        voice(K_BOOM, 2600, 300, 0.35f, 240, 0);
        voice(K_TONE, 900, 260, 0.16f, 520, 0);
        voice(K_TONE, 860, 240, 0.10f, 520, 90);
        break;
    case KZ_YUCK:
        voice(K_SQUARE, 210, 90, 0.08f, 340, 0);
        voice(K_NOISE, 900, 300, 0.24f, 340, 0);
        break;
    case KZ_BOX:
        voice(K_BOOM, 1500, 500, 0.28f, 110, 0);
        voice(K_BOOM, 1100, 400, 0.24f, 110, 110);
        break;
    case KZ_SAVED:
        voice(K_BOOM, 3400, 500, 0.4f, 300, 0);
        voice(K_TONE, 1175, 1568, 0.12f, 220, 90);
        break;
    case KZ_HOP: voice(K_TONE, 330, 520, 0.09f, 90, 0); break;
    case KZ_HOT: voice(K_TONE, 1500, 2100, 0.09f, 110, 0); break;
    case KZ_LAND: voice(K_BOOM, 900, 100, 0.32f, 230, 0); break;
    case KZ_SPLASH:
        voice(K_NOISE, 5200, 700, 0.34f, 620, 0);
        voice(K_BOOM, 800, 120, 0.3f, 350, 0);
        break;
    case KZ_BUMP: voice(K_BOOM, 1900, 260, 0.30f, 130, 0); break;
    case KZ_CLICK: voice(K_TONE, 1700, 1700, 0.10f, 25, 0); break;
    default: break;
    }
}

static void render(int16_t *out, int n)
{
    float sp = s_speed < 0 ? -s_speed : s_speed;
    /* the engine has gears: it climbs, falls a little and climbs again */
    float gear = sp * (1 / 9.5f), in = gear - (float)(int)gear;
    if (gear >= 3) gear = 2, in = 1 + (sp - 28.5f) * 0.05f;
    float want_f = (46.0f + 15.0f * (float)(int)gear + 44.0f * in + s_push * 26.0f) * s_pitch;
    float want_a = s_drive * (0.105f + minf(1.0f, sp * 0.05f) * 0.035f + s_push * 0.03f);
    float want_sq = s_drive * s_slide * 0.055f, want_dust = s_drive * s_dust * minf(1.0f, sp * (1 / 12.0f)) * 0.16f, want_push = s_drive * s_push * 0.09f;
    for (int i = 0; i < n; i++) {
        s_eng_f += (want_f - s_eng_f) * 0.0011f;
        s_eng_a += (want_a - s_eng_a) * 0.001f;
        s_sq_a += (want_sq - s_sq_a) * 0.002f;
        s_dust_a += (want_dust - s_dust_a) * 0.001f;
        s_push_a += (want_push - s_push_a) * 0.001f;
        /* two pulses a little apart through a low-pass: a small engine */
        s_eng_ph += s_eng_f * STEP;
        if (s_eng_ph >= 1) s_eng_ph -= 1;
        s_eng_ph2 += s_eng_f * 2.01f * STEP;
        if (s_eng_ph2 >= 1) s_eng_ph2 -= 1;
        float pulse = (s_eng_ph < 0.28f ? 1.0f : -0.39f) + (s_eng_ph2 < 0.4f ? 0.45f : -0.3f);
        s_eng_lp += (pulse - s_eng_lp) * 0.13f;
        float x = s_eng_lp * s_eng_a, nz = noise();
        /* rubber: a note that shivers */
        s_sq_lp += (nz - s_sq_lp) * 0.01f;
        s_sq_f = 760.0f + s_slide * 160.0f + s_sq_lp * 2600.0f;
        s_sq_ph += s_sq_f * STEP;
        if (s_sq_ph >= 1) s_sq_ph -= 1;
        x += (tsin(s_sq_ph) + 0.5f * tsin(s_sq_ph * 2)) * s_sq_a;
        s_dust_lp += (nz - s_dust_lp) * 0.14f;
        s_dust_lp2 += (s_dust_lp - s_dust_lp2) * 0.14f;
        x += s_dust_lp2 * s_dust_a * 3.0f;
        s_push_lp += (nz - s_push_lp) * 0.35f;
        x += s_push_lp * s_push_a;
        for (int k = 0; k < VOICES; k++) {
            voice_t *v = &s_v[k];
            if (!v->on) continue;
            if (v->delay > 0) {
                v->delay--;
                continue;
            }
            float t = (float)v->t * v->inv;
            float f = v->f0 + (v->f1 - v->f0) * t;
            float env = 1.0f - t;
            env *= env;
            if (v->t < 60) env *= (float)v->t * (1 / 60.0f);
            float s;
            if (v->kind == K_TONE || v->kind == K_SQUARE) {
                v->ph += f * STEP;
                if (v->ph >= 1) v->ph -= 1;
                s = v->kind == K_TONE ? tsin(v->ph) : (v->ph < 0.5f ? 1.0f : -1.0f);
            } else {
                /* noise through a falling low-pass; a boom twice */
                float k1 = f * (1 / 6000.0f);
                if (k1 > 0.9f) k1 = 0.9f;
                v->lp += (noise() - v->lp) * k1;
                v->lp2 += (v->lp - v->lp2) * k1;
                s = v->kind == K_BOOM ? v->lp2 * 4.0f : v->lp * 2.5f;
            }
            x += s * v->amp * env;
            if (++v->t >= v->dur) v->on = false;
        }
        if (x > 1) x = 1;
        if (x < -1) x = -1;
        out[i] = (int16_t)(x * 26000.0f);
    }
}

/* what is missing of the queue. LVGL's thread, every tick */
void kz_tick(void)
{
    static int16_t buf[256];
    if (!s_open) return;
    int need = TARGET - aos_hal_spk_queued();
    while (need > 0) {
        int n = need < 256 ? need : 256;
        if (s_on) render(buf, n);
        else memset(buf, 0, sizeof buf);
        if (aos_hal_spk_write(buf, n) < n) break;
        need -= n;
    }
}
