/*
 * AmoledOS - NES: the seam between the app (nes.c, na_pad.c: LVGL's task)
 * and the console (na_run.c + core/: the worker on core 0).
 *
 * The same shape as Doom's doom_port.h: what crosses is plain memory,
 * three frame slots, the pad's bits and a command word, each written by
 * one side and read by the other. The LVGL side never waits on the worker.
 */
#ifndef NA_PORT_H
#define NA_PORT_H

#include <stdbool.h>
#include <stdint.h>

/* The picture: the 256 x 224 lines a TV showed, at the NES's own pixel
 * shape (8:7, wider than tall) and 1.25 times as tall: 256 * 8/7 * 1.25 =
 * 366, so the screen's 368 x 280. Below it, y 280..447, is the pad. */
#define NA_W        368
#define NA_H        280
#define NA_SLOTS    3
/* The small one (aos_padview.h): a line each, the width at the same shape. */
#define NA_SMALL_W  292
#define NA_SMALL_H  224

/* The sound: mono, the rate every other app's speaker uses. */
#define NA_RATE     16000

/* The pad's bits, the console's own (core/nes_core.h NCORE_*). */
enum {
    NA_A      = 1u << 0,
    NA_B      = 1u << 1,
    NA_SELECT = 1u << 2,
    NA_START  = 1u << 3,
    NA_UP     = 1u << 4,
    NA_DOWN   = 1u << 5,
    NA_LEFT   = 1u << 6,
    NA_RIGHT  = 1u << 7,
};

typedef enum {
    NA_IDLE = 0,
    NA_LOADING,
    NA_RUNNING,
    NA_ERROR,       /* the game did not load: na_error() says why */
    NA_DONE,        /* stopped, the battery save written */
} na_state_t;

/* Commands for the worker, carried out between two frames. */
typedef enum {
    NA_CMD_NONE = 0,
    NA_CMD_SAVE,        /* the quick save, to 'state' */
    NA_CMD_LOAD,        /* and back */
    NA_CMD_RESET,       /* the power switch */
} na_cmd_t;

/* Starts the console in the worker with the game at 'rom'. 'save' is its
 * battery save, 'state' its quick save; both may not exist yet. Their
 * folders must. 'swap' is true for the panel's big-endian pixels. false
 * when the worker cannot start (no memory). */
bool        na_start(const char *rom, const char *save, const char *state, bool swap);
/* Stops it, writes the battery save, frees the console. Waits for it.
 * The frame slots stay (the panel may still be reading the last one). */
void        na_stop(void);
/* na_stop() and the frame slots too: from destroy(). */
void        na_release(void);

na_state_t  na_state(void);
const char *na_error(void);         /* a key for _(), "" when none */
int         na_error_mapper(void);  /* for "Mapper %d no soportado" */
const char *na_info(void);          /* mapper and system, for the log */

/* Input and pause, from LVGL's task. Paused, the worker emulates nothing
 * and the last frame stays where it is. */
void        na_pad(uint8_t bits);
void        na_pause(bool on);

/* Sound. The app opens and closes the speaker (the codec shares an I2C
 * bus with the touch, and opening it can wait for the microphone); the
 * worker only writes to it while this says so. After na_sound(false) the
 * speaker may be closed once na_sound_quiet() is true. */
void        na_sound(bool on);
bool        na_sound_quiet(void);

/* One command at a time: na_command() returns false while another is
 * pending. na_command_result(): -1 still pending, 0 failed, 1 done; it
 * resets to -1 once read as 0 or 1. */
bool        na_command(na_cmd_t cmd);
int         na_command_result(void);

/* The size the frames are drawn at from now on, NA_W x NA_H or the small one. */
void        na_view(bool small);
/* The newest finished frame, or NULL; 'small' says which size it is; then, after the blit of the NEXT
 * one is queued, na_frame_blitted() lets the older one go (the blit reads
 * the slot after the call returns). */
const uint16_t *na_frame_take(bool *small);
void        na_frame_blitted(void);

/* For the log: frames emulated and frames drawn since the start, and the
 * worker's busy time in milliseconds (everything but its sleeps). */
void        na_counters(uint32_t *emulated, uint32_t *drawn, uint32_t *busy_ms);

#endif
