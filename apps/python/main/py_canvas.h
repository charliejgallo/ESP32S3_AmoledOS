/*
 * PYTHON - what a Python app's view (py_script.c, in the LVGL task) and the
 * aos module (mod_aos.c, on the interpreter's worker) share.
 *
 * One word hands everything over, as in P4OS's Python: while 'phase' says
 * PYC_SCRIPT the canvas, its lists and the snapshot belong to the script's
 * worker; while it says PYC_SHOW they are the LVGL task's. The script draws
 * and calls aos.frame(), which sets PYC_SHOW and waits; the view's frame
 * timer pushes what changed to the panel (as Lua's app does), writes the
 * finger into the snapshot, queues the events and sets PYC_SCRIPT again.
 * Nobody else waits for anybody.
 *
 * The canvas is Lua's: 184x224, scaled x2 to the 368x448 screen, so a
 * script moves between the two with little more than its syntax.
 *
 * Only the standard headers and py_pixel.h here: tools/gen_upy.sh scans
 * mod_aos.c with the Mac's compiler and none of the firmware's headers.
 */
#pragma once

#include "py_pixel.h"

#include <stdbool.h>
#include <stdint.h>

enum { PYC_SCRIPT = 0, PYC_SHOW };

/* A finger event on its way to the script. */
enum { PYC_EV_DOWN = 0, PYC_EV_MOVE, PYC_EV_UP, PYC_EV_GESTURE };

typedef struct {
    uint8_t     kind;           /* PYC_EV_*                                  */
    uint8_t     nargs;          /* gesture: how many of a, b, c go           */
    const char *name;           /* gesture: "tap", "pinch"... (static)       */
    int16_t     x, y;
    float       a, b, c;
} pyc_ev_t;

#define PYC_MAX_EVENTS  32
#define PYC_MAX_BEEPS   4

typedef struct {
    /* --- the canvas --- */
    uint16_t   *work;           /* PYX_W x PYX_H, where the script draws     */
    uint16_t   *back;           /* aos.background()'s copy                   */
    bool        back_on;        /* there is one: frames start from it        */
    pyx_buf_t   buf;
    /* 'drawn' is what the script touched since the last frame (the
     * primitives mark it), 'dirty' what goes to the screen (that and what
     * was undone from the background), 'prev' what to undo next. */
    pyx_dirty_t drawn, dirty, prev;
    bool        fb_used;        /* aos.fb was taken: its drawing is not
                                 * marked, so every frame goes out whole     */

    int         phase;          /* PYC_*, atomically                         */

    /* --- written by the view before it hands a frame back --- */
    int16_t     touch_x, touch_y;
    bool        touch_down;
    uint8_t     fingers;
    uint8_t     finger_id[2];
    int16_t     finger_x[2], finger_y[2];
    pyc_ev_t    ev[PYC_MAX_EVENTS];
    int         n_ev;
    uint32_t    t0;             /* ms when the script started                */
    uint16_t    ms_screen, ms_frame;
    uint16_t    rows;

    /* --- written by the script, read by the view --- */
    struct { uint16_t hz, ms; } beeps[PYC_MAX_BEEPS];
    uint8_t     n_beeps;
    bool        framed;         /* aos.frame() was called at least once      */
    bool        used;           /* the script reached for aos: the view shows
                                 * the canvas instead of the output          */
    bool        wants_gestures; /* __main__ defines gesture(): no back swipe */
    uint16_t    ms_script;
    uint32_t    t_script;
} pyc_t;

/* The canvas of the script that runs: set by py_script.c while one does
 * (the aos module says it only works in an app when it is NULL). */
extern pyc_t *pyc_current;

/* Forgets what the aos module kept of the last script (its events, its
 * framebuf): before a script is handed to a fresh interpreter. */
void py_aos_reset(void);
