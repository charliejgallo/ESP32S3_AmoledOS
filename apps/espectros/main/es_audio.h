/*
 * ESPECTROS - the sound
 *
 * One stream to the speaker at 16 kHz: a hum that rises in pitch as the
 * reticle nears the nearest ghost (it can be switched off), and short
 * effects made of gliding tones and a little noise. Fed from LVGL's timer.
 */
#pragma once

#include <stdbool.h>

enum {
    SND_CATCH,
    SND_CATCH_BIG,
    SND_LOCK,
    SND_MISS,
    SND_ESCAPE,
    SND_BIG,
    SND_CLEAR,
    SND_ROUND,
    SND_TICK,
    SND_TIMEUP,
    SND_RECENTER,
};

void es_audio_open(void);
void es_audio_close(void);
void es_snd(int id);
/* closeness 0 (behind) .. 1 (in the reticle); on: playing and wanted */
void es_audio_hum(bool on, float closeness, bool held);
void es_audio_tick(void);
