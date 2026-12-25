/*
 * AmoledOS - what an alarm sounds like.
 *
 * A generator and not a player: whoever has the speaker when an alarm rings
 * (the tone task, the music's writer or an app's streaming sound,
 * aos_hal_esp32.c) asks it for samples and plays those instead of its own.
 * That is what makes an alarm heard over the music and over a game: before,
 * its beeps were dropped while either of them held the codec.
 *
 * Four built-in tones, or a WAV or MP3 of the card: its first 20 seconds,
 * decoded into PSRAM while it already sounds, over and over. A file that
 * does not open falls back to the first tone: an alarm is never silent.
 * Plain C but for the task; the simulator plays the same samples.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define AOS_ALARM_SND_TONES 4

/* file NULL or "": the built-in tone 0..3 */
void aos_alarm_snd_start(int tone, const char *file);
void aos_alarm_snd_stop(void);
bool aos_alarm_snd_on(void);
void aos_alarm_snd_render(int16_t *out, int n, uint32_t rate);
