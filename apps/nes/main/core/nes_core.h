/*
 * AmoledOS - NES: the console, as the rest of the app sees it.
 *
 * nofrendo (core/nofrendo) behind a handful of plain functions. Everything
 * here is called from the app's worker (na_run.c), one call at a time; it
 * never touches LVGL, the panel or the speaker. The app's other files see
 * only this header, never nofrendo's own, so nofrendo's thousand globals
 * stay inside core/.
 */
#ifndef NES_CORE_H
#define NES_CORE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The pad, one bit per button (what nofrendo calls NES_PAD_*, but the app
 * does not see nofrendo's headers). */
enum {
    NCORE_A      = 1u << 0,
    NCORE_B      = 1u << 1,
    NCORE_SELECT = 1u << 2,
    NCORE_START  = 1u << 3,
    NCORE_UP     = 1u << 4,
    NCORE_DOWN   = 1u << 5,
    NCORE_LEFT   = 1u << 6,
    NCORE_RIGHT  = 1u << 7,
};

/* The picture nofrendo draws: 8-bit palette indices, 256 x 240, rows
 * NCORE_PITCH bytes apart. */
#define NCORE_W         256
#define NCORE_H         240
#define NCORE_PITCH     272

/* Loads the game and leaves the console on, the battery save (if the game
 * has one and 'save' exists) read in. 'rate' is the sound's sample rate,
 * mono. false with a message for _() in 'err' when it cannot. */
bool ncore_load(const char *rom, const char *save, int rate, char *err, size_t errlen);
/* After a load that failed with "Mapper %d no soportado": the mapper. */
int ncore_error_mapper(void);
/* Frees everything load() took. Call ncore_sram_flush() first. */
void ncore_unload(void);
/* The power switch; the battery RAM survives it, as on the cartridge. */
void ncore_reset(void);

/* One frame. 'pad' is NCORE_* bits for player 1. With draw false the PPU
 * keeps its timing but paints nothing (frame skip). */
void ncore_run(uint8_t pad, bool draw);

/* The last frame drawn: the top-left pixel of the 256 x 240 picture. */
const uint8_t *ncore_frame(void);
/* 256 RGB565 entries for those indices, in the byte order asked for at
 * ncore_palette_swap(). */
const uint16_t *ncore_palette(void);
void ncore_palette_swap(bool big_endian);

/* The sound of the last frame: 'n' mono samples at the load's rate. */
const int16_t *ncore_audio(int *n);
/* Microseconds a frame, from the sound's own count (16000 Hz / 266
 * samples a frame = 60.15 fps for NTSC; 50 for PAL). */
uint32_t ncore_frame_us(void);
bool ncore_is_pal(void);

/* nofrendo's crop: 8 lines top and bottom for NTSC (a TV hid them), none
 * for PAL. */
int ncore_overscan(void);

/* The quick save: nofrendo's SNSS, checked before it is trusted. */
bool ncore_state_save(const char *path);
bool ncore_state_load(const char *path);

/* Writes the battery save if the game changed it. true when nothing
 * failed (or there is nothing to write). */
bool ncore_sram_flush(void);
bool ncore_has_battery(void);

/* One line for the log: mapper, system, battery. */
const char *ncore_info(void);

#endif
