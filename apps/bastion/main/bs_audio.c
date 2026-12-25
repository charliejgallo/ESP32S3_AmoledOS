/*
 * BASTION - the sound (see bs_audio.h)
 */
#include "bs_audio.h"

#include "bs_game.h"

#include "aos_hal.h"

#include <stdio.h>
#include <string.h>

#define RATE        16000
#define TARGET      1800            /* samples kept queued: ~110 ms          */
#define CHUNK       320
#define VOICES      10

static const char *const NAMES[SND_N] = {
    "shot_gatling", "shot_cannon", "laser", "shot_missile", "zap", "cryo", "flame", "shot_rail", "shot_mortar",
    "drone", "emp", "gravity", "boom_s", "boom_m", "boom_l", "hit", "die1", "die2", "die3", "boss_roar",
    "boss_die", "fort_hit", "alarm", "build", "upgrade", "sell", "coin", "wave_start", "wave_clear", "victory",
    "defeat", "tap", "deny", "strike", "freeze", "repair", "star",
};

/* how loud each is against the rest, 0..255 */
static const uint8_t LEVEL[SND_N] = {
    [SND_GATLING] = 90, [SND_CANNON] = 190, [SND_LASER] = 80, [SND_MISSILE] = 150, [SND_ZAP] = 150, [SND_CRYO] = 110,
    [SND_FLAME] = 100, [SND_RAIL] = 220, [SND_MORTAR] = 200, [SND_DRONE] = 70, [SND_EMP] = 200, [SND_GRAVITY] = 200,
    [SND_BOOM_S] = 150, [SND_BOOM_M] = 200, [SND_BOOM_L] = 235, [SND_HIT] = 80, [SND_DIE1] = 120, [SND_DIE2] = 120,
    [SND_DIE3] = 90, [SND_BOSS_ROAR] = 255, [SND_BOSS_DIE] = 255, [SND_FORT_HIT] = 240, [SND_ALARM] = 220,
    [SND_BUILD] = 220, [SND_UPGRADE] = 230, [SND_SELL] = 210, [SND_COIN] = 150, [SND_WAVE_START] = 240,
    [SND_WAVE_CLEAR] = 240, [SND_VICTORY] = 255, [SND_DEFEAT] = 255, [SND_TAP] = 170, [SND_DENY] = 190,
    [SND_STRIKE] = 255, [SND_FREEZE] = 240, [SND_REPAIR] = 230, [SND_STAR] = 230,
};

typedef struct {
    const uint8_t *data;
    uint32_t len, pos;          /* in samples: two to a byte                */
    int      pred, index;
    int      vol, snd;
} voice_t;

static struct {
    bool     open;
    bool     sfx_on, music_on, paused;
    uint8_t *snd[SND_N];
    uint32_t snd_len[SND_N];
    uint8_t *music;
    voice_t  mv;
    int      track;
    voice_t  v[VOICES];
} A;

static const int16_t STEP[89] = {
    7,     8,     9,     10,    11,    12,    13,    14,    16,    17,    19,    21,    23,    25,    28,
    31,    34,    37,    41,    45,    50,    55,    60,    66,    73,    80,    88,    97,    107,   118,
    130,   143,   157,   173,   190,   209,   230,   253,   279,   307,   337,   371,   408,   449,   494,
    544,   598,   658,   724,   796,   876,   963,   1060,  1166,  1282,  1411,  1552,  1707,  1878,  2066,
    2272,  2499,  2749,  3024,  3327,  3660,  4026,  4428,  4871,  5358,  5894,  6484,  7132,  7845,  8630,
    9493,  10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
};
static const int8_t MOVE[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };

static void start(voice_t *v, const uint8_t *data, uint32_t bytes)
{
    v->data = data;
    v->len = bytes * 2;
    v->pos = 0;
    v->pred = v->index = 0;
}

/* n samples of a voice added to the mix */
static void decode(voice_t *v, int32_t *mix, int n, int vol)
{
    int pred = v->pred, index = v->index;
    uint32_t pos = v->pos;
    for (int k = 0; k < n; k++, pos++) {
        int c = v->data[pos >> 1];
        c = (pos & 1) ? c >> 4 : c & 15;
        int step = STEP[index], d = step >> 3;
        if (c & 1) d += step >> 2;
        if (c & 2) d += step >> 1;
        if (c & 4) d += step;
        pred += (c & 8) ? -d : d;
        if (pred > 32767) pred = 32767;
        if (pred < -32768) pred = -32768;
        index += MOVE[c & 7];
        if (index < 0) index = 0;
        if (index > 88) index = 88;
        mix[k] += (pred * vol) >> 8;
    }
    v->pred = pred;
    v->index = index;
    v->pos = pos;
}

bool bs_audio_open(bs_pak_t *pak)
{
    bs_audio_close();
    char name[BS_NAME_LEN];
    for (int i = 0; i < SND_N; i++) {
        snprintf(name, sizeof name, "s_%s", NAMES[i]);
        const bs_entry_t *e = bs_pak_find(pak, name);
        if (!e || e->type != PK_ADPCM) continue;
        A.snd[i] = (uint8_t *)bs_pak_load(pak, e);
        A.snd_len[i] = A.snd[i] ? e->rawlen : 0;
    }
    A.open = aos_hal_spk_open(RATE);
    if (!A.open) aos_hal_log("bastion", "no speaker");
    return A.open;
}

void bs_audio_close(void)
{
    if (A.open) aos_hal_spk_close();
    for (int i = 0; i < SND_N; i++) bs_free(A.snd[i]);
    bs_free(A.music);
    bool sfx = A.sfx_on, mus = A.music_on;
    memset(&A, 0, sizeof A);
    A.sfx_on = sfx;
    A.music_on = mus;
    A.track = -1;
}

void bs_audio_set(bool sfx, bool music)
{
    A.sfx_on = sfx;
    A.music_on = music;
}

uint8_t *bs_audio_piece(bs_pak_t *pak, int track, uint32_t *len)
{
    char name[BS_NAME_LEN];
    if (track == BS_MUSIC_MENU) snprintf(name, sizeof name, "music_menu");
    else snprintf(name, sizeof name, "music%d", track & 3);
    const bs_entry_t *e = bs_pak_find(pak, name);
    *len = 0;
    if (!e || e->type != PK_ADPCM) return NULL;
    uint8_t *d = (uint8_t *)bs_pak_load(pak, e);
    if (d) *len = e->rawlen;
    return d;
}

void bs_audio_music(int track, uint8_t *data, uint32_t len)
{
    bs_free(A.music);
    A.music = data;
    A.track = data ? track : -1;
    start(&A.mv, data, data ? len : 0);
}

int bs_audio_track(void)
{
    return A.track;
}

void bs_audio_pause(bool paused)
{
    A.paused = paused;
}

void bs_audio_play(int snd, int vol)
{
    if (!A.open || !A.sfx_on || snd < 0 || snd >= SND_N || !A.snd[snd]) return;
    vol = vol * (LEVEL[snd] ? LEVEL[snd] : 160) / 255;
    /* the same sound again restarts its voice instead of piling up; with
     * every voice busy, the one nearest its end gives way */
    int pick = -1, idle = -1, most = 0;
    uint32_t best = 0;
    for (int i = 0; i < VOICES; i++) {
        const voice_t *v = &A.v[i];
        if (!v->data) {
            if (idle < 0) idle = i;
            continue;
        }
        if (v->snd == snd && v->pos < 900) {
            pick = i;
            break;
        }
        uint32_t done = v->len ? v->pos / (v->len / 256 + 1) : 256;
        if (done >= best) {
            best = done;
            most = i;
        }
    }
    if (pick < 0) pick = idle >= 0 ? idle : most;
    voice_t *v = &A.v[pick];
    start(v, A.snd[snd], A.snd_len[snd]);
    v->vol = vol;
    v->snd = snd;
}

void bs_audio_pump(void)
{
    if (!A.open) return;
    int guard = 0;
    while (aos_hal_spk_queued() < TARGET && guard++ < 8) {
        int16_t buf[CHUNK];
        int32_t mix[CHUNK];
        memset(mix, 0, sizeof mix);
        if (A.music && A.music_on && A.mv.len && !A.paused) {
            int k = 0;
            while (k < CHUNK) {
                int n = CHUNK - k;
                if (A.mv.pos + (uint32_t)n > A.mv.len) n = (int)(A.mv.len - A.mv.pos);
                decode(&A.mv, mix + k, n, 170);
                k += n;
                if (A.mv.pos >= A.mv.len) start(&A.mv, A.music, A.mv.len / 2);
            }
        }
        /* the effects go on under a pause's panel: its buttons click */
        for (int i = 0; i < VOICES; i++) {
            voice_t *v = &A.v[i];
            if (!v->data) continue;
            int n = CHUNK;
            if (v->pos + (uint32_t)n > v->len) n = (int)(v->len - v->pos);
            decode(v, mix, n, v->vol);
            if (v->pos >= v->len) v->data = NULL;
        }
        for (int k = 0; k < CHUNK; k++) {
            int32_t s = mix[k];
            /* a soft knee instead of a hard clip when many play at once */
            if (s > 22000) s = 22000 + (s - 22000) / 4;
            if (s < -22000) s = -22000 + (s + 22000) / 4;
            if (s > 32767) s = 32767;
            if (s < -32768) s = -32768;
            buf[k] = (int16_t)s;
        }
        if (aos_hal_spk_write(buf, CHUNK) <= 0) break;
    }
}
