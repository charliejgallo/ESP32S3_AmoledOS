/*
 * BOLOS - the sound: a small synthesiser on the streaming speaker
 *
 * The rumble of the ball on the wood (and the hollow one in the gutter),
 * the crack of the ball into the pins, the clatter of pin on pin and on
 * the deck, the pit, the pinsetter, and the alley's cheers. As in Golf:
 * once the speaker is open every beep goes quiet, so all of it is here; if
 * it cannot be opened, a few beeps stand in.
 */
#pragma once

#include <stdbool.h>

enum {
    BS_TICK, BS_ARM, BS_CANCEL, BS_THROW, BS_PIN, BS_PINPIN, BS_FLOOR, BS_WALL, BS_PIT, BS_GUTTER,
    BS_STRIKE, BS_SPARE, BS_SPLIT, BS_SAD, BS_TURKEY, BS_SWEEP, BS_RACK,
};

void bo_audio_open(void);
void bo_audio_close(void);
void bo_audio_mute(bool mute);
/* a sound; v is how hard (m/s) for the knocks */
void bo_snd(int id, float v);
/* the ball rolling: its speed (0 silent), and whether in the gutter */
void bo_audio_roll(float speed, bool gutter);
/* top up the speaker: from the frame timer */
void bo_audio_tick(void);
