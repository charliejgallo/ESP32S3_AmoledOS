/*
 * LUMBRE - the sounds, synthesised when the app opens (no pack)
 *
 * Short noises and tones built from a few pieces (a swept tone, filtered
 * noise, an envelope), rendered once into PSRAM at 16 kHz and mixed in
 * eight voices. P4OS's system pulled them from a thread; here the app
 * pushes them: the streaming speaker (aos_hal_spk_*) keeps a ring of a
 * second, and every frame lmb_snd_pump() tops it up to TARGET ahead. A
 * frame on the board can take 100 ms, so TARGET is 160 ms: the latency of
 * a blow, and no gap when a frame runs long. Everything runs in LVGL's
 * task, so the voices need no lock.
 *
 * The speaker is opened on the first frame that has sound to make, not in
 * create(): opening waits for the codec (up to a second if the microphone
 * had it). With the sound off it is never opened, and the music of the
 * player keeps playing.
 */
#include "lmb.h"

#include "aos_hal.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define RATE     16000
#define VOICES   8
#define CHUNK    320             /* 20 ms */
#define TARGET   2560            /* 160 ms ahead */

typedef struct {
    const int16_t *data;
    uint32_t len, pos;
    int vol;
    int snd;
} voice_t;

#ifdef AOS_SIM_BUILTIN
static uint32_t s_asked, s_loud;   /* what went out: logged on closing */
#endif

static struct {
    bool open, on, built, tried, want;
    int16_t *pcm[SND_N];
    uint32_t len[SND_N];
    voice_t v[VOICES];
    uint32_t rng;
} A = { .on = true };

static float frnd(void)
{
    uint32_t x = A.rng ? A.rng : 0x1234567u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    A.rng = x;
    return (float)(x & 0xFFFF) / 32768.0f - 1.0f;
}

typedef struct {
    float *b;
    int n;
} buf_t;

/* a tone sweeping f0 -> f1; wave 0 sine, 1 square, 2 saw, 3 triangle */
static void tone(buf_t *b, float at, float dur, float f0, float f1, float amp, int wave, float attack, float decay_pow)
{
    int s = (int)(at * RATE), n = (int)(dur * RATE);
    float ph = 0;
    for (int i = 0; i < n; i++) {
        int k = s + i;
        if (k >= b->n) break;
        float t = (float)i / (float)n;
        float f = f0 + (f1 - f0) * t;
        ph += 6.2831853f * f / RATE;
        if (ph > 6.2831853f) ph -= 6.2831853f;
        float v;
        switch (wave) {
        case 1: v = sinf(ph) > 0 ? 0.6f : -0.6f; break;
        case 2: v = (ph / 3.14159265f - 1.0f) * 0.6f; break;
        case 3: v = (ph < 3.14159265f ? ph / 3.14159265f * 2 - 1 : 3 - ph / 3.14159265f * 2) * 0.9f; break;
        default: v = sinf(ph); break;
        }
        float env = i < attack * RATE ? (float)i / (attack * RATE) : powf(1 - t, decay_pow);
        b->b[k] += v * amp * env;
    }
}

/* noise through a one-pole low-pass that slides lp0 -> lp1 (0..1) */
static void noise(buf_t *b, float at, float dur, float amp, float lp0, float lp1, float decay_pow, bool hp)
{
    int s = (int)(at * RATE), n = (int)(dur * RATE);
    float y = 0, prev = 0;
    for (int i = 0; i < n; i++) {
        int k = s + i;
        if (k >= b->n) break;
        float t = (float)i / (float)n;
        float a = lp0 + (lp1 - lp0) * t;
        float x = frnd();
        y += (x - y) * a;
        float v = hp ? y - prev : y;
        prev = y;
        float env = i < 40 ? (float)i / 40 : powf(1 - t, decay_pow);
        b->b[k] += v * amp * env * (hp ? 3.0f : 1.0f);
    }
}

static const float SEMI[13] = { 1.0f, 1.0595f, 1.1225f, 1.1892f, 1.2599f, 1.3348f, 1.4142f, 1.4983f, 1.5874f, 1.6818f,
                                1.7818f, 1.8877f, 2.0f };

static void build(void)
{
    if (A.built) return;
    A.rng = 0xC0FFEE;
    static const float DUR[SND_N] = {
        [SND_STEP] = 0.07f, [SND_HIT] = 0.16f, [SND_MISS] = 0.16f, [SND_HURT] = 0.22f, [SND_KILL] = 0.45f,
        [SND_PICK] = 0.25f, [SND_GOLD] = 0.3f, [SND_DRINK] = 0.35f, [SND_STAIRS] = 0.8f, [SND_DOOR] = 0.35f,
        [SND_FIRE] = 0.45f, [SND_FROST] = 0.6f, [SND_FLASH] = 0.5f, [SND_BLINK] = 0.3f, [SND_LEVEL] = 0.8f,
        [SND_BOSS] = 1.2f, [SND_DEATH] = 1.4f, [SND_WIN] = 1.6f, [SND_SPIT] = 0.2f, [SND_CLICK] = 0.04f,
        [SND_BASH] = 0.3f,
    };
    for (int s = 0; s < SND_N; s++) {
        int n = (int)(DUR[s] * RATE) + 64;
        float *f = (float *)lmb_alloc((size_t)n * sizeof(float));
        if (!f) continue;
        buf_t b = { f, n };
        switch (s) {
        case SND_STEP:
            noise(&b, 0, 0.06f, 0.35f, 0.06f, 0.02f, 2.0f, false);
            tone(&b, 0, 0.05f, 90, 60, 0.25f, 0, 0.002f, 2);
            break;
        case SND_HIT:
            noise(&b, 0, 0.1f, 0.7f, 0.5f, 0.08f, 2.5f, false);
            tone(&b, 0, 0.14f, 160, 70, 0.5f, 0, 0.001f, 2);
            break;
        case SND_MISS:
            noise(&b, 0, 0.15f, 0.5f, 0.05f, 0.4f, 1.5f, true);
            break;
        case SND_HURT:
            tone(&b, 0, 0.2f, 140, 70, 0.4f, 1, 0.005f, 1.5f);
            noise(&b, 0, 0.12f, 0.4f, 0.3f, 0.05f, 2, false);
            break;
        case SND_KILL:
            for (int k = 0; k < 6; k++) noise(&b, k * 0.05f, 0.12f, 0.45f - k * 0.05f, 0.4f, 0.1f, 2, false);
            tone(&b, 0, 0.35f, 220, 60, 0.3f, 2, 0.005f, 2);
            break;
        case SND_PICK:
            tone(&b, 0, 0.12f, 880, 880, 0.35f, 0, 0.002f, 2);
            tone(&b, 0.07f, 0.16f, 1320, 1320, 0.3f, 0, 0.002f, 2);
            break;
        case SND_GOLD:
            tone(&b, 0, 0.12f, 1760, 1760, 0.3f, 0, 0.001f, 3);
            tone(&b, 0, 0.12f, 2640, 2640, 0.15f, 0, 0.001f, 3);
            tone(&b, 0.09f, 0.2f, 2093, 2093, 0.3f, 0, 0.001f, 3);
            tone(&b, 0.09f, 0.2f, 3140, 3140, 0.12f, 0, 0.001f, 3);
            break;
        case SND_DRINK:
            for (int k = 0; k < 3; k++) tone(&b, k * 0.1f, 0.09f, 300 + k * 40, 180, 0.45f, 0, 0.01f, 1.5f);
            break;
        case SND_STAIRS:
            for (int k = 0; k < 5; k++) {
                tone(&b, k * 0.13f, 0.22f, 392 / SEMI[k * 2 % 12], 392 / SEMI[k * 2 % 12], 0.3f, 3, 0.005f, 2);
                noise(&b, k * 0.13f, 0.05f, 0.2f, 0.08f, 0.03f, 2, false);
            }
            break;
        case SND_DOOR: {
            int st = 0, n2 = (int)(0.3f * RATE);
            float ph = 0;
            for (int i = 0; i < n2 && st + i < n; i++) {
                float t = (float)i / n2;
                float fr = 210 - 80 * t + 30 * sinf(t * 40);
                ph += 6.2831853f * fr / RATE;
                f[i] += (ph - floorf(ph / 6.2831853f) * 6.2831853f - 3.14159f) / 3.14159f * 0.25f *
                        (0.5f + 0.5f * sinf(t * 90)) * (1 - t);
            }
            noise(&b, 0.24f, 0.08f, 0.4f, 0.2f, 0.05f, 2, false);
            break;
        }
        case SND_FIRE:
            noise(&b, 0, 0.42f, 0.7f, 0.03f, 0.35f, 1.2f, false);
            tone(&b, 0, 0.3f, 90, 180, 0.25f, 0, 0.03f, 1.5f);
            break;
        case SND_FROST:
            for (int k = 0; k < 7; k++) {
                float fr = 1800 + frnd() * 900;
                tone(&b, k * 0.06f, 0.25f, fr, fr * 1.01f, 0.18f, 0, 0.001f, 3);
            }
            noise(&b, 0, 0.3f, 0.25f, 0.6f, 0.9f, 2, true);
            break;
        case SND_FLASH:
            noise(&b, 0, 0.35f, 0.6f, 0.9f, 0.2f, 2, false);
            tone(&b, 0, 0.45f, 1200, 600, 0.25f, 0, 0.002f, 1.5f);
            break;
        case SND_BLINK:
            noise(&b, 0, 0.28f, 0.45f, 0.4f, 0.03f, 0.6f, true);
            tone(&b, 0, 0.25f, 300, 1200, 0.15f, 0, 0.1f, 1);
            break;
        case SND_LEVEL:
            for (int k = 0; k < 4; k++) {
                static const int NOTE[4] = { 0, 4, 7, 12 };
                tone(&b, k * 0.11f, 0.4f, 523 * SEMI[NOTE[k]], 523 * SEMI[NOTE[k]], 0.25f, 3, 0.005f, 1.5f);
            }
            break;
        case SND_BOSS:
            tone(&b, 0, 1.1f, 70, 45, 0.6f, 2, 0.15f, 1.2f);
            tone(&b, 0, 1.1f, 105, 66, 0.3f, 1, 0.2f, 1.2f);
            noise(&b, 0, 1.0f, 0.4f, 0.04f, 0.02f, 1, false);
            break;
        case SND_DEATH:
            for (int k = 0; k < 3; k++) {
                static const int NOTE[3] = { 7, 3, 0 };
                tone(&b, k * 0.3f, 0.7f, 220 * SEMI[NOTE[k]], 220 * SEMI[NOTE[k]] * 0.97f, 0.35f, 3, 0.01f, 1.3f);
            }
            break;
        case SND_WIN:
            for (int k = 0; k < 5; k++) {
                static const int NOTE[5] = { 0, 4, 7, 12, 12 };
                float t0 = k < 4 ? k * 0.14f : 0.6f;
                tone(&b, t0, k < 4 ? 0.3f : 0.9f, 392 * SEMI[NOTE[k]], 392 * SEMI[NOTE[k]], 0.25f, 3, 0.005f, 1.2f);
                if (k == 4) tone(&b, t0, 0.9f, 392 * SEMI[7], 392 * SEMI[7], 0.15f, 0, 0.005f, 1.2f);
            }
            break;
        case SND_SPIT:
            tone(&b, 0, 0.15f, 500, 140, 0.4f, 0, 0.002f, 1.5f);
            noise(&b, 0, 0.1f, 0.3f, 0.3f, 0.1f, 2, false);
            break;
        case SND_CLICK:
            tone(&b, 0, 0.03f, 1400, 1100, 0.25f, 0, 0.001f, 2);
            break;
        case SND_BASH:
            noise(&b, 0, 0.2f, 0.8f, 0.3f, 0.04f, 2, false);
            tone(&b, 0, 0.25f, 110, 50, 0.7f, 0, 0.001f, 1.6f);
            break;
        }
        int16_t *p = (int16_t *)lmb_alloc((size_t)n * 2);
        if (p) {
            for (int i = 0; i < n; i++) {
                float x = f[i];
                if (x > 1) x = 1;
                if (x < -1) x = -1;
                p[i] = (int16_t)(x * 26000.0f);
            }
        }
        lmb_free(f);
        A.pcm[s] = p;
        A.len[s] = p ? (uint32_t)n : 0;
    }
    A.built = true;
}

/* n samples of the eight voices */
static void fill(int16_t *out, int n)
{
    for (int k = 0; k < n; k++) {
        int32_t m = 0;
        for (int i = 0; i < VOICES; i++) {
            voice_t *v = &A.v[i];
            if (!v->data) continue;
            m += (v->data[v->pos] * v->vol) >> 8;
            if (++v->pos >= v->len) v->data = NULL;
        }
        if (m > 24000) m = 24000 + (m - 24000) / 4;
        if (m < -24000) m = -24000 + (m + 24000) / 4;
        if (m > 32767) m = 32767;
        if (m < -32768) m = -32768;
        out[k] = (int16_t)m;
#ifdef AOS_SIM_BUILTIN
        if (m > 300 || m < -300) s_loud++;
#endif
    }
#ifdef AOS_SIM_BUILTIN
    s_asked += (uint32_t)n;
#endif
}

static void voices_clear(void)
{
    for (int i = 0; i < VOICES; i++) A.v[i].data = NULL;
}

/* the app wants sound: the speaker opens on the next pump */
void lmb_snd_open(void)
{
    A.want = true;
}

void lmb_snd_pump(void)
{
    if (!A.want || !A.on) return;
    if (!A.open) {
        if (A.tried) return;             /* once per open(): a failure is not retried every frame */
        A.tried = true;
        build();
        voices_clear();
        A.open = aos_hal_spk_open(RATE);
        if (!A.open) aos_hal_log(LMB_TAG, "no speaker");
        if (!A.open) return;
    }
    int16_t out[CHUNK];
    int guard = 0;
    while (aos_hal_spk_queued() < TARGET && guard++ < 12) {
        fill(out, CHUNK);
        if (aos_hal_spk_write(out, CHUNK) <= 0) break;
    }
}

void lmb_snd_close(void)
{
    if (A.open && aos_hal_spk_is_open()) aos_hal_spk_close();
#ifdef AOS_SIM_BUILTIN
    if (A.open) aos_hal_log(LMB_TAG, "sound: %u samples out, %u loud", (unsigned)s_asked, (unsigned)s_loud);
    s_asked = s_loud = 0;
#endif
    A.open = false;
    A.want = false;
    A.tried = false;
    voices_clear();
}

void lmb_snd_free(void)
{
    lmb_snd_close();
    for (int s = 0; s < SND_N; s++) {
        lmb_free(A.pcm[s]);
        A.pcm[s] = NULL;
        A.len[s] = 0;
    }
    A.built = false;
}

/* off gives the codec back (and the music its speaker); on opens it again */
void lmb_snd_enable(bool on)
{
    A.on = on;
    if (!on) {
        bool want = A.want;
        lmb_snd_close();
        A.want = want;
    } else {
        A.tried = false;
    }
}

void lmb_snd_play(int snd, int vol)
{
    if (!A.open || !A.on || snd < 0 || snd >= SND_N || !A.pcm[snd]) return;
    int pick = -1;
    for (int i = 0; i < VOICES; i++)
        if (A.v[i].data && A.v[i].snd == snd && A.v[i].pos < 500) {
            if (vol > A.v[i].vol) A.v[i].vol = vol;
            return;
        }
    for (int i = 0; i < VOICES && pick < 0; i++)
        if (!A.v[i].data) pick = i;
    if (pick < 0) {
        uint32_t best = 0;
        for (int i = 0; i < VOICES; i++) {
            uint32_t done = A.v[i].len ? A.v[i].pos * 256 / A.v[i].len : 256;
            if (pick < 0 || done > best) {
                best = done;
                pick = i;
            }
        }
    }
    voice_t *v = &A.v[pick];
    v->data = A.pcm[snd];
    v->len = A.len[snd];
    v->pos = 0;
    v->vol = vol;
    v->snd = snd;
}
