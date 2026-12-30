/*
 * AmoledOS - Game Boy: what the app's two sides share.
 *
 *   gameboy.c   the app (LVGL's task): the list of games, the menu, life cycle
 *   gb_pad.c    the game's screen (LVGL's task): the pad, the blit
 *   gb_run.c    the console (the worker, core 0): pacing, sound, frames
 *   core/       gnuboy behind gbx.h, no watch in it
 *
 * The two tasks talk through plain memory: three frame slots, the pad's
 * bits, and a mask of pending commands. Nothing here may be called from the
 * worker but what gb_run.c itself uses.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

/* The picture: 160x144 doubled, at the top of the screen. y = 2 keeps its
 * top corners inside the glass's rounded ones. */
#define GA_PIC_X    24
#define GA_PIC_Y    2
#define GA_PIC_W    320
#define GA_PIC_H    288
#define GA_SLOTS    3
/* The small one (aos_padview.h): one and a half times. */
#define GA_SMALL_W  240
#define GA_SMALL_H  216

/* ---- the console in the worker (gb_run.c) ---- */

typedef enum {
    GR_IDLE = 0,
    GR_LOADING,
    GR_RUNNING,
    GR_ERROR,
    GR_DONE,                    /* stopped, everything saved and freed   */
} gr_state_t;

typedef struct {
    const char *rom;            /* full paths on the card                */
    const char *sav;
    const char *auto_state;     /* written on the way out, read if resume */
    int         palette;        /* GBX_PAL_*                             */
    bool        sound;
    bool        resume;
} gr_start_t;

/* Commands, a bit each: two asked in a row are both done, in this order. */
enum {
    GR_CMD_FLUSH      = 1 << 0,     /* the battery save, if it changed       */
    GR_CMD_SAVE_STATE = 1 << 1,     /* the quick slot                        */
    GR_CMD_LOAD_STATE = 1 << 2,
    GR_CMD_RESET      = 1 << 3,
    GR_CMD_PALETTE    = 1 << 4,     /* gr_set_palette() first                */
    GR_CMD_QUIT       = 1 << 5,     /* save everything, then GR_DONE         */
};

bool        gr_start(const gr_start_t *req, const char *quick_state);
void        gr_stop(void);              /* waits; saves what it can         */
gr_state_t  gr_state(void);
const char *gr_error(void);             /* a Spanish key for _()            */
const char *gr_describe(void);          /* "GBC, MBC5, battery", once running */
int         gr_kind(void);              /* GBX_KIND_*, once running         */

void        gr_pad(int bits);           /* GBX_* held now                   */
void        gr_pause(bool on);
void        gr_sound(bool on);          /* the speaker is the app's to open */
void        gr_set_palette(int palette);
void        gr_command(int cmd);
/* The last command that finished: its bit and whether it worked; 'seq'
 * moves on with each one, so the app sees every result once. */
void        gr_result(uint32_t *seq, int *cmd, bool *ok);

/* The frame slots: the newest finished picture (160x144, RGB565 in the
 * panel's order on the watch, LVGL's in the simulator), or NULL; then
 * done() once it has been doubled into the app's own buffer. */
const uint16_t *gr_frame_take(void);
void            gr_frame_done(void);

/* For the log: frames emulated and drawn since the start, and the worker's
 * busy time (microseconds in gbx_run and the doubling). */
void        gr_counters(uint32_t *emulated, uint32_t *drawn, uint32_t *busy_ms, uint32_t *underruns);

/* ---- the game's screen (gb_pad.c) ---- */

typedef struct gp gp_t;

/* Builds the screen inside 'parent' (the whole 368x448). on_menu is called
 * from the pad when the picture is tapped or SELECT+START are held. */
gp_t *gp_create(lv_obj_t *parent, int view, void (*on_menu)(void *), void *user);
/* The picture's size and the pad: AOS_PADVIEW_*. With the game paused. */
void  gp_set_view(gp_t *p, int view);
/* delete_objs false when the app's root was already cleaned */
void  gp_destroy(gp_t *p, bool delete_objs);
/* A finger landed since the last call (the error screen's "tap to go back"). */
bool  gp_tapped(gp_t *p);
void  gp_show(gp_t *p, bool on);
/* Every tick of the app's timer while a game runs: the fingers, then the
 * newest frame to the panel. */
void  gp_tick(gp_t *p);
void  gp_release_all(gp_t *p);
/* After something LVGL drew over the picture went away: the picture again. */
void  gp_redraw(gp_t *p);
void  gp_message(gp_t *p, const char *text);    /* NULL hides it */
/* Scripted buttons for the simulator: GAMEBOY_PAD="ms:buttons,...". */
void  gp_script(gp_t *p, const char *script);
