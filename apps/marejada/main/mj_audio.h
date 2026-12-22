/*
 * MAREJADA - the sound (see mj_audio.c)
 */
#pragma once

#include <stdbool.h>

enum {
    SND_TICK = 0, SND_COUNT, SND_GO, SND_BUOY, SND_MISS, SND_LAP, SND_RELAY, SND_CRASH, SND_BUMP, SND_LAND, SND_SPLASH, SND_TURBO,
    SND_PASS, SND_FINISH, SND_TIMEUP, SND_LOW,
};

void mj_audio_open(void);
void mj_audio_close(void);
bool mj_audio_is_open(void);
/* once a frame: keeps the speaker's ring topped up */
void mj_audio_tick(void);
void mj_snd(int id);
void mj_audio_tone(int hz, int ms);
/* the engine and the water: the gas, the speed, how deep, the slide; 0..1 */
void mj_audio_engine(bool on, float gas, float speed01, float wet, float slide);
