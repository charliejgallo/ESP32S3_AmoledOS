/*
 * RITMO - the synthesiser (see rt_song.h)
 *
 * Four channels. The lead is a pulse over a triangle with a vibrato that
 * comes in late; the bass a saw, bright enough for a watch speaker to give
 * its pitch; the arpeggio a short square pluck or a slow pad. The drums are
 * one-shot tables made once when the app opens (a kick with its pitch
 * falling, noise for the snare and the cymbals, the calibration's clicks).
 *
 * Each event is computed from its own start, so a sample needs no history:
 * phase = samples since the start times the step, wrapping at 2^32. The
 * tones go through a gentle low-pass, the one piece of state, which a seek
 * clears.
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
#include "rt_song.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN) && !defined(RT_HARNESS)
#include "esp_heap_caps.h"
#endif

#define CHUNK 256

void *rt_alloc(size_t n)
{
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN) && !defined(RT_HARNESS)
    return heap_caps_malloc(n ? n : 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return malloc(n ? n : 1);
#endif
}

void rt_free(void *p)
{
    free(p);
}

/* --------------------------------------------------------------------------
 * Tables
 * -------------------------------------------------------------------------- */

static const float DRUM_SECS[DR_N] = { 0.30f, 0.22f, 0.06f, 0.30f, 1.0f, 0.05f, 0.05f };

static int16_t *s_drum[DR_N];
static int      s_drum_len[DR_N];
static int16_t *s_sine;                 /* 256 entries, Q15 */
static uint32_t s_inc[128];

uint32_t rt_midi_inc(int midi)
{
    if (midi < 0) midi = 0;
    if (midi > 127) midi = 127;
    return s_inc[midi];
}

static uint32_t noise(uint32_t *s)
{
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

static float nf(uint32_t *s)
{
    return (float)(int32_t)noise(s) / 2147483648.0f;
}

static void make_drum(int k, int16_t *o, int n)
{
    uint32_t seed = 0x9E3779B9u ^ (uint32_t)(k * 7919);
    float ph = 0, prev = 0, hp = 0, lp = 0;
    const float dt = 1.0f / RT_RATE;
    for (int i = 0; i < n; i++) {
        float t = (float)i * dt, v = 0;
        switch (k) {
        case DR_KICK: {
            float f = 52.0f + 135.0f * expf(-t / 0.028f);
            ph += f * dt;
            v = sinf(6.2831853f * ph) * expf(-t / 0.11f);
            if (i < 48) v += nf(&seed) * 0.35f * (1.0f - (float)i / 48.0f);
            v *= 0.95f;
            break;
        }
        case DR_SNARE: {
            float w = nf(&seed);
            hp = w - prev;
            prev = w;
            lp += (hp - lp) * 0.55f;
            ph += 182.0f * dt;
            v = lp * 0.85f * expf(-t / 0.055f) + sinf(6.2831853f * ph) * 0.45f * expf(-t / 0.035f);
            break;
        }
        case DR_HAT:
        case DR_OPEN:
        case DR_CRASH: {
            float w = nf(&seed);
            hp = w - prev;
            prev = w;
            float tau = k == DR_HAT ? 0.012f : (k == DR_OPEN ? 0.07f : 0.32f);
            v = hp * 0.5f * expf(-t / tau);
            break;
        }
        case DR_CLICK:
        case DR_CLICK_HI: {
            float f = k == DR_CLICK ? 1650.0f : 2500.0f;
            v = sinf(6.2831853f * f * t) * expf(-t / 0.009f);
            break;
        }
        }
        if (v > 1) v = 1;
        if (v < -1) v = -1;
        /* the last 5 ms fade, so a table never ends on a step */
        int left = n - i;
        if (left < RT_RATE / 200) v *= (float)left / (RT_RATE / 200);
        o[i] = (int16_t)(v * 32000.0f);
    }
}

bool rt_synth_init(void)
{
    if (s_sine) return true;
    s_sine = (int16_t *)rt_alloc(256 * sizeof(int16_t));
    if (!s_sine) return false;
    for (int i = 0; i < 256; i++) s_sine[i] = (int16_t)(sinf((float)i * 6.2831853f / 256.0f) * 32767.0f);
    float f = 8.1757989f;               /* MIDI 0 */
    for (int m = 0; m < 128; m++) {
        s_inc[m] = (uint32_t)(f * (4294967296.0f / RT_RATE));
        f *= 1.0594631f;
    }
    for (int k = 0; k < DR_N; k++) {
        s_drum_len[k] = (int)(DRUM_SECS[k] * RT_RATE);
        s_drum[k] = (int16_t *)rt_alloc((size_t)s_drum_len[k] * sizeof(int16_t));
        if (!s_drum[k]) {
            rt_synth_free();
            return false;
        }
        make_drum(k, s_drum[k], s_drum_len[k]);
    }
    return true;
}

void rt_synth_free(void)
{
    for (int k = 0; k < DR_N; k++) {
        rt_free(s_drum[k]);
        s_drum[k] = NULL;
    }
    rt_free(s_sine);
    s_sine = NULL;
}

/* --------------------------------------------------------------------------
 * Voices
 * -------------------------------------------------------------------------- */

#define MS(x) ((uint32_t)((x) * RT_RATE / 1000))

/* how long an event sounds after its gate */
static uint32_t release(int ch, const rt_ev_t *e)
{
    switch (ch) {
    case RT_CH_LEAD: return MS(70);
    case RT_CH_BASS: return MS(30);
    case RT_CH_ARP: return e->kind == ARP_PAD ? MS(300) : MS(25);
    default: return (uint32_t)s_drum_len[e->kind < DR_N ? e->kind : 0];
    }
}

static uint32_t ev_end(int ch, const rt_ev_t *e)
{
    return e->start + (ch == RT_CH_DRUM ? 0 : e->len) + release(ch, e);
}

/* attack, then a decay toward 'sus' that never quite gets there (1/x: no exp
 * per sample) */
static inline float env_ad(uint32_t k, uint32_t att, float sus, float tau)
{
    if (k < att) return (float)k / (float)att;
    float x = (float)(k - att);
    return sus + (1.0f - sus) * tau / (tau + x);
}

static inline float env(int ch, const rt_ev_t *e, uint32_t k)
{
    uint32_t att;
    float sus, tau, rel;
    switch (ch) {
    case RT_CH_LEAD: att = MS(5); sus = 0.62f; tau = (float)MS(90); rel = (float)MS(70); break;
    case RT_CH_BASS: att = MS(3); sus = 0.55f; tau = (float)MS(110); rel = (float)MS(30); break;
    default:
        if (e->kind == ARP_PAD) {
            att = MS(220); sus = 1.0f; tau = 1.0f; rel = (float)MS(300);
        } else {
            att = MS(2); sus = 0.0f; tau = (float)MS(45); rel = (float)MS(25);
        }
        break;
    }
    if (k < e->len) return env_ad(k, att, sus, tau);
    float v = env_ad(e->len, att, sus, tau);
    float r = 1.0f - (float)(k - e->len) / rel;
    return r > 0 ? v * r : 0;
}

/* Q15 waveforms from a phase */
static inline int32_t tri(uint32_t ph)
{
    int32_t s = (int32_t)(ph >> 15);               /* 0..131071 */
    return s < 65536 ? s - 32768 : 98303 - s;
}

static inline int32_t saw(uint32_t ph)
{
    return (int32_t)ph >> 16;
}

static inline int32_t sq(uint32_t ph, uint32_t duty)
{
    return ph < duty ? 26000 : -26000;
}

static void voice(int ch, const rt_ev_t *e, int32_t pos, int32_t *acc, int n, int32_t *drums)
{
    int32_t a = (int32_t)e->start - pos, b = (int32_t)ev_end(ch, e) - pos;
    if (a < 0) a = 0;
    if (b > n) b = n;
    if (a >= b) return;
    uint32_t k = (uint32_t)(pos + a - (int32_t)e->start);
    if (ch == RT_CH_DRUM) {
        const int16_t *t = s_drum[e->kind];
        int32_t g = e->vel;
        for (int i = a; i < b; i++, k++) drums[i] += (t[k] * g) >> 8;
        return;
    }
    float vel = (float)e->vel / 255.0f;
    switch (ch) {
    case RT_CH_LEAD: {
        /* vibrato: phase modulation, +-0.4 % of the pitch at 5.5 Hz, after 180 ms */
        float vamp = (float)e->inc * (RT_RATE * 0.004f / (6.2831853f * 5.5f));
        uint32_t vstep = (uint32_t)(5.5f * 4294967296.0f / RT_RATE);
        for (int i = a; i < b; i++, k++) {
            uint32_t ph = k * e->inc;
            if (k > MS(180)) {
                float depth = k > MS(400) ? 1.0f : (float)(k - MS(180)) / (float)MS(220);
                ph += (uint32_t)(int32_t)(vamp * depth * (float)s_sine[(k * vstep) >> 24] * (1.0f / 32767.0f));
            }
            int32_t w = (sq(ph, 0x50000000u) * 5 + tri(ph) * 6) / 11;
            acc[i] += (int32_t)((float)w * env(ch, e, k) * vel * 0.30f);
        }
        break;
    }
    case RT_CH_BASS:
        for (int i = a; i < b; i++, k++) {
            uint32_t ph = k * e->inc;
            int32_t w = (saw(ph) * 3 + sq(ph, 0x80000000u)) / 4;
            acc[i] += (int32_t)((float)w * env(ch, e, k) * vel * 0.30f);
        }
        break;
    default:
        if (e->kind == ARP_PAD) {
            uint32_t inc2 = e->inc + e->inc / 400;
            for (int i = a; i < b; i++, k++) {
                int32_t w = (tri(k * e->inc) + tri(k * inc2)) / 2;
                acc[i] += (int32_t)((float)w * env(ch, e, k) * vel * 0.07f);
            }
        } else {
            for (int i = a; i < b; i++, k++) {
                int32_t w = sq(k * e->inc, 0x80000000u);
                acc[i] += (int32_t)((float)w * env(ch, e, k) * vel * 0.085f);
            }
        }
        break;
    }
}

void rt_song_seek(rt_song_t *s, int32_t pos)
{
    for (int c = 0; c < RT_CH_N; c++) {
        int i = 0;
        while (i < s->nev[c] && (int32_t)ev_end(c, &s->ev[c][i]) <= pos) i++;
        s->cur[c] = i;
    }
    s->lp = 0;
}

static void render_chunk(rt_song_t *s, int32_t pos, int16_t *out, int n)
{
    int32_t acc[CHUNK], drums[CHUNK];
    memset(acc, 0, sizeof(int32_t) * (size_t)n);
    memset(drums, 0, sizeof(int32_t) * (size_t)n);
    for (int c = 0; c < RT_CH_N; c++) {
        int i = s->cur[c];
        while (i < s->nev[c] && (int32_t)ev_end(c, &s->ev[c][i]) <= pos) i++;
        s->cur[c] = i;
        for (; i < s->nev[c] && (int32_t)s->ev[c][i].start < pos + n; i++) voice(c, &s->ev[c][i], pos, acc, n, drums);
    }
    int32_t lp = s->lp;
    for (int i = 0; i < n; i++) {
        /* the tones through a one-pole low-pass (~3.5 kHz), the drums not */
        lp += ((acc[i] << 4) - lp) * 3 / 5;
        int32_t v = (lp >> 4) + drums[i] * 11 / 20;
        /* a soft knee above 24000 instead of a hard clip */
        if (v > 24000) v = 24000 + (v - 24000) / 4;
        if (v < -24000) v = -24000 + (v + 24000) / 4;
        if (v > 32767) v = 32767;
        if (v < -32768) v = -32768;
        out[i] = (int16_t)v;
    }
    s->lp = lp;
}

void rt_song_render(rt_song_t *s, int32_t pos, int16_t *out, int n)
{
    while (n > 0) {
        int m = n < CHUNK ? n : CHUNK;
        if (pos + m <= 0 || pos >= (int32_t)s->samples) {
            memset(out, 0, sizeof(int16_t) * (size_t)m);
        } else {
            render_chunk(s, pos, out, m);
        }
        pos += m;
        out += m;
        n -= m;
    }
}
