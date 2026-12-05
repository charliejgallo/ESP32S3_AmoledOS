/*
 * BOLOS - the sound (see bo_audio.h)
 *
 * Voices of integer arithmetic at 16 kHz: noise through a one-pole filter,
 * tones that glide, and a struck "pin" that is three slightly detuned
 * partials decaying fast (maple rings high and short). The ball's rumble is
 * not a voice: a low noise whose level and brightness follow the ball's
 * speed, frame by frame, with a slow beat for the boards going by.
 */
#include "bo_audio.h"

#include "aos_hal.h"
#include "bo_draw.h"

#include <stdlib.h>
#include <string.h>

#define RATE    16000
#define TARGET  1600                    /* 100 ms queued */
#define VOICES  12

enum { V_OFF = 0, V_NOISE, V_TONE, V_KNOCK, V_CLAPS };

typedef struct {
    uint8_t  kind;
    int32_t  t, dur, amp, attack;
    uint32_t phase[3], step[3], step_end;
    int32_t  lp, lp_k, hp;
    uint8_t  hp_on;
    uint32_t seed;
} voice_t;

static voice_t  s_v[VOICES];
static int16_t *s_buf;                  /* a tick's samples, in PSRAM */
static bool     s_open, s_muted;
static uint32_t s_rng = 0x9E3779B9u;
static int16_t  s_sin[256];
static bool     s_sin_ok;
/* the rumble */
static int32_t  s_roll_amp, s_roll_target, s_roll_k, s_roll_lp, s_roll_lp2, s_roll_beat;
static bool     s_roll_gutter;
static uint32_t s_roll_ph;

static uint32_t rnd(void)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return s_rng;
}

static void sin_init(void)
{
    if (s_sin_ok) return;
    for (int i = 0; i < 256; i++) {
        int q = i & 127, x = q * 2 - 127;
        int y = 32767 - (x * x * 32767) / (127 * 127);
        s_sin[i] = (int16_t)(i < 128 ? y : -y);
    }
    s_sin_ok = true;
}

static uint32_t hz_step(int hz) { return (uint32_t)hz * 1049u; }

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

static void noise(int ms, int amp, int attack_ms, int lp_k, bool hp, int delay_ms)
{
    voice_t *v = voice_get();
    memset(v, 0, sizeof(*v));
    v->kind = V_NOISE;
    v->dur = ms * RATE / 1000;
    v->amp = amp;
    v->attack = attack_ms * RATE / 1000;
    v->lp_k = lp_k;
    v->hp_on = hp;
    v->seed = rnd() | 1;
    v->t = -delay_ms * RATE / 1000;
}

static void tone(int hz, int hz_end, int ms, int amp, int attack_ms, int delay_ms)
{
    voice_t *v = voice_get();
    memset(v, 0, sizeof(*v));
    v->kind = V_TONE;
    v->dur = ms * RATE / 1000;
    v->amp = amp;
    v->attack = attack_ms * RATE / 1000;
    v->step[0] = hz_step(hz);
    v->step_end = hz_step(hz_end);
    v->t = -delay_ms * RATE / 1000;
}

/* a struck pin: three partials, the noise of the hit on top */
static void knock(int hz, int ms, int amp, int delay_ms)
{
    voice_t *v = voice_get();
    memset(v, 0, sizeof(*v));
    v->kind = V_KNOCK;
    v->dur = ms * RATE / 1000;
    v->amp = amp;
    v->step[0] = hz_step(hz);
    v->step[1] = hz_step(hz * 27 / 10);
    v->step[2] = hz_step(hz * 53 / 10);
    v->seed = rnd() | 1;
    v->lp_k = 200;
    v->t = -delay_ms * RATE / 1000;
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

void bo_snd(int id, float vel)
{
    if (s_muted) return;
    int k = clampi((int)(vel * 1000.0f), 0, 12000);
    if (!s_open) {
        switch (id) {
        case BS_TICK: aos_hal_beep(1400, 10); break;
        case BS_ARM: aos_hal_beep(880, 25); break;
        case BS_PIN: aos_hal_beep(1800, 25); break;
        case BS_STRIKE: aos_hal_beep(1047, 60); aos_hal_beep(1568, 60); aos_hal_beep(2093, 120); break;
        case BS_SPARE: aos_hal_beep(1319, 60); aos_hal_beep(1760, 100); break;
        case BS_SAD: aos_hal_beep(392, 120); aos_hal_beep(330, 200); break;
        default: break;
        }
        return;
    }
    switch (id) {
    case BS_TICK:
        tone(1500, 1300, 16, 4000, 1, 0);
        break;
    case BS_ARM:
        tone(660, 880, 70, 5000, 4, 0);
        break;
    case BS_CANCEL:
        tone(500, 380, 90, 4500, 3, 0);
        break;
    case BS_THROW:
        noise(160, 5000, 40, 60, true, 0);              /* the ball leaves the hand */
        tone(90, 70, 120, 9000, 2, 0);                  /* and lands on the wood */
        break;
    case BS_PIN: {
        /* the crack of the ball into the rack */
        int a = clampi(9000 + k * 2, 9000, 26000);
        noise(22, a, 0, 230, true, 0);
        knock(980 + (int)(rnd() % 260), 140, a * 3 / 4, 0);
        tone(150, 90, 90, a / 2, 0, 0);
        break;
    }
    case BS_PINPIN: {
        int a = clampi(2500 + k * 3, 2500, 16000);
        knock(1350 + (int)(rnd() % 900), 70 + (int)(rnd() % 40), a, (int)(rnd() % 12));
        break;
    }
    case BS_FLOOR: {
        int a = clampi(2000 + k * 2, 2000, 12000);
        tone(210 + (int)(rnd() % 60), 130, 45, a, 0, (int)(rnd() % 10));
        noise(18, a / 2, 0, 90, false, 0);
        break;
    }
    case BS_WALL:
        tone(140, 110, 60, clampi(3000 + k * 2, 3000, 12000), 0, 0);
        noise(25, 3000, 0, 120, false, 0);
        break;
    case BS_PIT:
        tone(95, 60, 160, 12000, 2, 0);
        noise(90, 6000, 5, 50, false, 0);
        break;
    case BS_GUTTER:
        tone(300, 250, 60, 7000, 1, 0);
        noise(40, 5000, 0, 140, true, 0);
        break;
    case BS_STRIKE:
    case BS_TURKEY: {
        voice_t *v = voice_get();
        memset(v, 0, sizeof(*v));
        v->kind = V_CLAPS;
        v->dur = (id == BS_TURKEY ? 2600 : 1800) * RATE / 1000;
        v->amp = 9000;
        v->attack = RATE / 6;
        v->lp_k = 190;
        v->hp_on = 1;
        v->seed = rnd() | 1;
        v->t = -RATE / 5;
        tone(1047, 1047, 120, 6000, 3, 0);
        tone(1319, 1319, 120, 6000, 3, 90);
        tone(1568, 1568, 140, 6000, 3, 180);
        tone(2093, 2093, id == BS_TURKEY ? 520 : 320, 6500, 6, 270);
        if (id == BS_TURKEY) {
            tone(1568, 1568, 140, 5000, 3, 560);
            tone(2093, 2093, 600, 6500, 6, 660);
        }
        break;
    }
    case BS_SPARE:
        tone(1319, 1319, 110, 6000, 3, 0);
        tone(1760, 1760, 260, 6000, 10, 100);
        break;
    case BS_SPLIT:
        tone(740, 700, 120, 5000, 3, 0);
        tone(554, 520, 220, 5000, 10, 110);
        break;
    case BS_SAD:
        tone(392, 370, 180, 6000, 4, 0);
        tone(311, 280, 340, 5500, 30, 160);
        break;
    case BS_SWEEP:
        noise(520, 5000, 120, 40, false, 0);
        tone(70, 85, 480, 4000, 80, 0);
        break;
    case BS_RACK:
        tone(160, 110, 80, 6000, 1, 0);
        noise(30, 4000, 0, 160, true, 0);
        break;
    default:
        break;
    }
}

void bo_audio_roll(float speed, bool gutter)
{
    int a = (int)(speed * 900.0f);
    s_roll_target = a > 9000 ? 9000 : a;
    s_roll_k = 18 + (int)(speed * 5.0f);
    s_roll_gutter = gutter;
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
    switch (v->kind) {
    case V_NOISE:
    case V_CLAPS: {
        v->seed ^= v->seed << 13;
        v->seed ^= v->seed >> 17;
        v->seed ^= v->seed << 5;
        int32_t n = (int32_t)(v->seed & 0xFFFF) - 32768;
        v->lp += ((n - v->lp) * v->lp_k) >> 8;
        s = v->lp;
        if (v->hp_on) {
            int32_t hp = s - v->hp;
            v->hp += (s - v->hp) >> 4;
            s = hp;
        }
        if (v->kind == V_CLAPS) {
            int32_t ph = v->t % 700;
            if (ph == 0 && (rnd() & 3)) v->phase[1] = 260 + (rnd() & 255);
            int32_t g = ph < (int32_t)v->phase[1] ? 1024 - ph * 1024 / (int32_t)v->phase[1] : 0;
            s = (s * g) >> 10;
        }
        break;
    }
    case V_TONE: {
        int32_t k = v->dur ? (v->t << 8) / v->dur : 0;
        uint32_t st = v->step[0] + (uint32_t)((((int32_t)v->step_end - (int32_t)v->step[0]) >> 8) * k);
        v->phase[0] += st;
        s = s_sin[(v->phase[0] >> 16) & 255];
        break;
    }
    case V_KNOCK: {
        /* the partials die at different speeds: the high ones first */
        int32_t left = v->dur - v->t;
        int32_t f = (left << 10) / (v->dur ? v->dur : 1);
        int32_t f2 = (f * f) >> 10, f3 = (f2 * f) >> 10;
        v->phase[0] += v->step[0];
        v->phase[1] += v->step[1];
        v->phase[2] += v->step[2];
        s = (s_sin[(v->phase[0] >> 16) & 255] * 1024 + ((s_sin[(v->phase[1] >> 16) & 255] * f2) >> 1) +
             ((s_sin[(v->phase[2] >> 16) & 255] * f3) >> 2)) >> 10;
        if (v->t < RATE / 200) {
            v->seed ^= v->seed << 13;
            v->seed ^= v->seed >> 17;
            v->seed ^= v->seed << 5;
            s += ((int32_t)(v->seed & 0xFFFF) - 32768) >> 1;
        }
        e = (v->amp * f2) >> 10;
        break;
    }
    default:
        break;
    }
    v->t++;
    if (v->t >= v->dur) v->kind = V_OFF;
    return (s * e) >> 15;
}

void bo_audio_open(void)
{
    sin_init();
    memset(s_v, 0, sizeof(s_v));
    if (s_open) return;                 /* a new game: the speaker is already ours */
    s_roll_amp = s_roll_target = 0;
    if (!s_buf) s_buf = (int16_t *)bo_malloc(TARGET * sizeof(int16_t));
    s_open = !s_muted && s_buf && aos_hal_spk_open(RATE);
    if (!s_open) aos_hal_log("bolos", "no speaker: beeps");
}

void bo_audio_close(void)
{
    if (s_open) aos_hal_spk_close();
    s_open = false;
    free(s_buf);
    s_buf = NULL;
}

void bo_audio_mute(bool mute)
{
    s_muted = mute;
    if (mute) bo_audio_close();
    else if (!s_open) bo_audio_open();
}

void bo_audio_tick(void)
{
    if (!s_open) return;
    int queued = aos_hal_spk_queued();
    int need = TARGET - queued;
    if (need <= 0) return;
    if (!s_buf) return;
    int16_t *buf = s_buf;
    if (need > TARGET) need = TARGET;
    for (int i = 0; i < need; i++) {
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
        /* the rumble: two low-passes of noise, a beat for the boards */
        if ((i & 63) == 0) s_roll_amp += (s_roll_target - s_roll_amp) >> 3;
        if (s_roll_amp > 30) {
            int32_t n = (int32_t)(rnd() & 0xFFFF) - 32768;
            s_roll_lp += ((n - s_roll_lp) * s_roll_k) >> 10;
            s_roll_lp2 += ((s_roll_lp - s_roll_lp2) * s_roll_k) >> 10;
            int32_t r = s_roll_lp2 * 4;
            s_roll_beat += 1;
            s_roll_ph += hz_step(s_roll_gutter ? 140 : 55);
            int32_t hum = s_sin[(s_roll_ph >> 16) & 255] >> (s_roll_gutter ? 2 : 3);
            int32_t beat = 900 + (s_sin[(s_roll_beat * 3) & 255] >> 6);
            mix += (((r + hum) >> 2) * s_roll_amp / 9000 * beat) >> 10;
        }
        if (mix > 32767) mix = 32767;
        if (mix < -32767) mix = -32767;
        buf[i] = (int16_t)mix;
    }
    aos_hal_spk_write(buf, need);
}
