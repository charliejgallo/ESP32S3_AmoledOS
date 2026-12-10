/*
 * AmoledOS - Game Boy: the emulator, as the app sees it.
 *
 * gnuboy (core/gnuboy, GPL-2.0) behind a handful of calls. This side knows
 * nothing of the watch: plain C and the C library, so the simulator can
 * build it as a library of its own whose only global names are these gbx_*
 * (gnuboy's are generic: GB, cart, cpu...).
 *
 * One game at a time, all calls from one thread (the app's worker).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GBX_W 160
#define GBX_H 144

/* The sound gnuboy makes, mono, signed 16 bit: the streaming speaker's own
 * rate. gnuboy steps a sample every round(2^21 / rate) double-speed cycles,
 * 131 here, so it really plays at 16009 Hz: the ring paces the emulator
 * and swallows the 0.06 %. */
#define GBX_SAMPLE_RATE 16000

/* A frame is 35112 double-speed cycles and a second 2^21: 59.7275 a
 * second, 16743 microseconds each. */
#define GBX_FRAME_US 16743

/* The pad, one bit a button (gnuboy's own bits). */
enum {
    GBX_RIGHT  = 0x01,
    GBX_LEFT   = 0x02,
    GBX_UP     = 0x04,
    GBX_DOWN   = 0x08,
    GBX_A      = 0x10,
    GBX_B      = 0x20,
    GBX_SELECT = 0x40,
    GBX_START  = 0x80,
};

/* What a Game Boy game looks like. AUTO is what a Game Boy Color does:
 * a game made for both runs in colour, a Game Boy game gets the colours
 * the GBC's boot ROM gives it. The other three are the Game Boy's own
 * screens, and with them a game made for both runs as a Game Boy. A
 * colour-only game ignores the choice. */
enum {
    GBX_PAL_AUTO = 0,
    GBX_PAL_DMG,                /* the green of the first Game Boy       */
    GBX_PAL_GREY,               /* white to black                        */
    GBX_PAL_POCKET,             /* the Pocket's grey-green               */
    GBX_PAL_N,
};

typedef struct {
    void (*log)(const char *line);                  /* no newline        */
    void (*audio)(const int16_t *mono, int n);      /* from inside run() */
} gbx_host_t;

/* Loads the game (the whole file into memory), powers the console on and
 * reads the battery save at 'sav' if there is one. big_endian: the
 * pictures in the panel's byte order (the watch) or LVGL's (the
 * simulator). false with a Spanish key for _() in 'err'. */
bool gbx_load(const gbx_host_t *host, const char *rom, const char *sav, int palette,
              bool big_endian, char *err, size_t errlen);
void gbx_unload(void);              /* call gbx_sram_flush() first       */
bool gbx_loaded(void);

/* One frame with these buttons held. draw false: the picture is not drawn
 * (frame skip). true when a picture was drawn: not with the screen off,
 * when the last one stays. */
bool gbx_run(int pad, bool draw);
/* Where the next pictures are drawn, 160x144 RGB565 rows of 320 bytes:
 * the app's own buffer, or NULL for the core's. */
void gbx_set_target(uint16_t *px);

void gbx_reset(void);               /* the power switch: the save stays  */

/* Writes the .sav if the game changed it. true when nothing failed. */
bool gbx_sram_flush(void);
bool gbx_has_battery(void);

bool gbx_state_save(const char *path);
bool gbx_state_load(const char *path);  /* refuses a foreign file        */

/* The palette now. A Game Boy game changes at once; whether a game made
 * for both runs in colour is decided when it loads. */
void gbx_set_palette(int palette);
bool gbx_color(void);               /* running as a Game Boy Color       */

/* What the cartridge was made for, from its header (byte 0x143). */
enum { GBX_KIND_GB = 0, GBX_KIND_BOTH, GBX_KIND_COLOR };
int  gbx_kind(void);
const char *gbx_describe(void);     /* "GBC, MBC5, battery" for the log  */

#ifdef __cplusplus
}
#endif
