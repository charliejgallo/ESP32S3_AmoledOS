/*
 * MILA KART - the sound, made as it plays (Explorador's way): the engine, whose
 * note climbs with the speed; the tyres when they slide; the wind of a
 * push; and the cues. 16 kHz, topped up from LVGL's timer (kz_tick). All of it
 * on that one thread. No music.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

enum {
    KZ_COUNT = 0, KZ_GO, KZ_LAP, KZ_LAST, KZ_END, KZ_WON, KZ_LOST, KZ_PICK, KZ_DRAWN, KZ_THROW, KZ_PUSH, KZ_HIT, KZ_YUCK, KZ_BOX,
    KZ_SAVED, KZ_HOP, KZ_HOT, KZ_LAND, KZ_SPLASH, KZ_BUMP, KZ_CLICK, KZ_RECORD,
};

void kz_open(void);
void kz_close(void);
void kz_enable(bool on);
void kz_tick(void);
/* speed m/s; slide 0..1 how much it screeches; push, dust 0..1; driving false: quiet */
void kz_set(float speed, float slide, float push, float dust, float pitch, bool driving);      /* pitch: each engine's */
void kz_cue(int id);
