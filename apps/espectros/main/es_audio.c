/*
 * ESPECTROS - the sound (see es_audio.h)
 */
#include "es_audio.h"

#include "aos_hal.h"
#include "es_common.h"

#include <stdlib.h>
#include <string.h>

#define RATE    16000
#define TARGET  1280                    /* 80 ms queued */
#define VOICES  10

enum { V_OFF, V_TONE, V_NOISE };

typedef struct {
    uint8_t  kind;
    int32_t  t, dur, amp, attack;
    uint32_t phase, step, step_end;
    int32_t  lp, lp_k;
    uint32_t seed;
} voice_t;

static voice_t  s_v[VOICES];
static int16_t *s_buf;
static bool     s_open;
static int16_t  s_sin[256];
static bool     s_sin_ok;

/* the hum */
static float    s_hum_f = 110.0f, s_hum_ft = 110.0f;
static float    s_hum_a, s_hum_at;
static bool     s_hum_held;
static uint32_t s_hum_ph, s_hum_ph2, s_trem_ph, s_vib_ph;

static void sin_init(void)
{
    if (s_sin_ok) return;
    for (int i = 0; i < 256; i++) s_sin[i] = (int16_t)(sinf((float)i * (2.0f * ES_PI / 256.0f)) * 32767.0f);
    s_sin_ok = true;
}

static uint32_t hz_step(float hz) { return (uint32_t)(hz * (65536.0f * 256.0f / RATE)); }

static voice_t *voice_get(void)
{
    for (int i = 0; i < VOICES; i++)
        if (s_v[i].kind == V_OFF) return &s_v[i];
    int best = 0, left = 0x7FFFFFFF;
    for (int i = 0; i < VOICES; i++) {
        int l = s_v[i].dur - s_v[i].t;
        if (l < left) {
            left = l;
            best = i;
        }
    }
    return &s_v[best];
}

static void tone(float hz, float hz_end, int ms, int amp, int attack_ms, int delay_ms)
{
    voice_t *v = voice_get();
    memset(v, 0, sizeof(*v));
    v->kind = V_TONE;
    v->dur = ms * RATE / 1000;
    v->amp = amp;
    v->attack = attack_ms * RATE / 1000;
    v->step = hz_step(hz);
    v->step_end = hz_step(hz_end);
    v->t = -delay_ms * RATE / 1000;
}

static void noise(int ms, int amp, int lp_k, int delay_ms)
{
    voice_t *v = voice_get();
    memset(v, 0, sizeof(*v));
    v->kind = V_NOISE;
    v->dur = ms * RATE / 1000;
    v->amp = amp;
    v->attack = RATE / 100;
    v->lp_k = lp_k;
    v->seed = 0x9E3779B9u ^ (uint32_t)(ms * 7919);
    v->t = -delay_ms * RATE / 1000;
}

void es_snd(int id)
{
    if (!s_open) return;
    switch (id) {
    case SND_CATCH:
        /* gulp: a fast slide up, then two sparks */
        tone(380, 1500, 170, 9000, 8, 0);
        tone(1900, 2500, 70, 4200, 4, 150);
        tone(2500, 3200, 70, 3200, 4, 205);
        break;
    case SND_CATCH_BIG:
        tone(180, 1300, 420, 10000, 20, 0);
        noise(380, 3000, 40, 0);
        tone(1800, 2400, 80, 4200, 4, 400);
        tone(2400, 3000, 80, 3600, 4, 470);
        tone(3000, 3600, 90, 3000, 4, 540);
        break;
    case SND_LOCK: tone(1250, 1350, 45, 3800, 3, 0); break;
    case SND_MISS: tone(260, 170, 90, 5000, 4, 0); break;
    case SND_ESCAPE:
        tone(900, 220, 420, 6000, 10, 0);
        noise(320, 2600, 30, 0);
        break;
    case SND_BIG:
        tone(110, 92, 700, 8000, 60, 0);
        tone(165, 140, 700, 5000, 60, 0);
        break;
    case SND_CLEAR:
        tone(523, 523, 110, 6500, 5, 0);
        tone(659, 659, 110, 6500, 5, 110);
        tone(784, 784, 110, 6500, 5, 220);
        tone(1047, 1047, 260, 7000, 5, 330);
        break;
    case SND_ROUND:
        tone(660, 660, 90, 5000, 5, 0);
        tone(880, 880, 120, 5000, 5, 140);
        break;
    case SND_TICK: tone(1000, 1000, 35, 4500, 2, 0); break;
    case SND_TIMEUP:
        tone(523, 523, 170, 6500, 5, 0);
        tone(392, 392, 170, 6500, 5, 190);
        tone(262, 250, 380, 7000, 5, 380);
        break;
    case SND_RECENTER:
        tone(740, 740, 50, 4000, 3, 0);
        tone(990, 990, 60, 4000, 3, 70);
        break;
    default: break;
    }
}

void es_audio_hum(bool on, float closeness, bool held)
{
    float c = es_clampf(closeness, 0, 1);
    s_hum_ft = 85.0f + 560.0f * c * c * c;
    s_hum_at = on ? 900.0f + 2600.0f * c * c : 0.0f;
    s_hum_held = held;
}

static inline int32_t env(const voice_t *v)
{
    if (v->t < v->attack) return v->amp * v->t / (v->attack ? v->attack : 1);
    int32_t left = v->dur - v->t, span = v->dur - v->attack;
    if (span <= 0) return 0;
    int32_t f = (left << 10) / span;
    return ((v->amp * f) >> 10) * f >> 10;
}

static int32_t voice_sample(voice_t *v)
{
    int32_t e = env(v), s = 0;
    if (v->kind == V_TONE) {
        int32_t k = v->dur ? (v->t << 8) / v->dur : 0;
        uint32_t st = v->step + (uint32_t)((((int32_t)v->step_end - (int32_t)v->step) >> 8) * k);
        v->phase += st;
        s = s_sin[(v->phase >> 16) & 255];
    } else {
        v->seed ^= v->seed << 13;
        v->seed ^= v->seed >> 17;
        v->seed ^= v->seed << 5;
        int32_t n = (int32_t)(v->seed & 0xFFFF) - 32768;
        v->lp += ((n - v->lp) * v->lp_k) >> 8;
        s = v->lp;
    }
    v->t++;
    if (v->t >= v->dur) v->kind = V_OFF;
    return (s * e) >> 15;
}

void es_audio_open(void)
{
    sin_init();
    memset(s_v, 0, sizeof(s_v));
    s_hum_a = s_hum_at = 0;
    if (s_open) return;
    if (!s_buf) s_buf = (int16_t *)es_malloc(TARGET * sizeof(int16_t));
    s_open = s_buf && aos_hal_spk_open(RATE);
    if (!s_open) aos_hal_log("espectros", "no speaker");
}

void es_audio_close(void)
{
    if (s_open) aos_hal_spk_close();
    s_open = false;
    free(s_buf);
    s_buf = NULL;
}

void es_audio_tick(void)
{
    if (!s_open || !s_buf) return;
    int need = TARGET - aos_hal_spk_queued();
    if (need <= 0) return;
    if (need > TARGET) need = TARGET;
    for (int i = 0; i < need; i++) {
        if ((i & 31) == 0) {
            s_hum_f += (s_hum_ft - s_hum_f) * 0.03f;
            s_hum_a += (s_hum_at - s_hum_a) * 0.02f;
        }
        int32_t mix = 0;
        for (int k = 0; k < VOICES; k++) {
            voice_t *v = &s_v[k];
            if (v->kind == V_OFF) continue;
            if (v->t < 0) {
                v->t++;
                continue;
            }
            mix += voice_sample(v);
        }
        if (s_hum_a > 8.0f) {
            /* a theremin: a sine with its octave, a slow vibrato, and a
             * fast tremolo while a ghost sits in the reticle */
            s_vib_ph += hz_step(5.0f);
            int32_t vib = s_sin[(s_vib_ph >> 16) & 255];
            uint32_t st = hz_step(s_hum_f);
            st += (uint32_t)((((int32_t)(st >> 10)) * vib) >> 11);   /* +-1.5 % */
            s_hum_ph += st;
            s_hum_ph2 += st * 2;
            int32_t s = s_sin[(s_hum_ph >> 16) & 255] + (s_sin[(s_hum_ph2 >> 16) & 255] >> 2);
            int32_t a = (int32_t)s_hum_a;
            if (s_hum_held) {
                s_trem_ph += hz_step(11.0f);
                a = (a * (24576 + (s_sin[(s_trem_ph >> 16) & 255] >> 2))) >> 15;
            }
            mix += (s * a) >> 15;
        }
        if (mix > 32767) mix = 32767;
        if (mix < -32767) mix = -32767;
        s_buf[i] = (int16_t)mix;
    }
    aos_hal_spk_write(s_buf, need);
}
