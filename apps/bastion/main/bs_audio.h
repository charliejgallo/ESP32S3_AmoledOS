/*
 * BASTION - the sound: every effect and the music synthesised by
 * tools/sounds.py (nothing recorded), IMA ADPCM at 16 kHz in the pack and
 * in memory; a mixer of ten voices over one piece of music, each decoding
 * its own as it plays, on the streaming speaker. Pumped from LVGL's thread.
 */
#pragma once

#include "bs_pak.h"

#include <stdbool.h>

#define BS_MUSIC_MENU 4

/* loads the effects (the pack stays the caller's) */
bool bs_audio_open(bs_pak_t *pak);
void bs_audio_close(void);
void bs_audio_set(bool sfx, bool music);
/* a piece (0..3 the worlds', BS_MUSIC_MENU the menus') out of the pack, for
 * bs_audio_music; it may be read on another thread */
uint8_t *bs_audio_piece(bs_pak_t *pak, int track, uint32_t *len);
/* that piece plays; the sound keeps the block. data NULL: silence */
void bs_audio_music(int track, uint8_t *data, uint32_t len);
int  bs_audio_track(void);
void bs_audio_pause(bool paused);
void bs_audio_play(int snd, int vol);
void bs_audio_pump(void);
