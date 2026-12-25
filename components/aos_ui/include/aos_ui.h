/*
 * AmoledOS - UI runtime: app registry, launcher and navigation.
 */
#pragma once

#include "lvgl.h"
#include "aos_app.h"
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Slots in the launcher's table, built-in and dynamic together.
 *
 * It was 48, which was also MAX_DYNAPPS, and that is how it bit: a module can
 * declare several apps since v0.3.15, the twenty built-in ones plus the
 * dynamic apps of a full card came to exactly 48, and the forty-ninth -a Lua
 * script- was refused with no message at all. The same shape of bug as
 * MAX_DYNAPPS at 16 with 17 apps, and MAX_SIM_APPS at 12 with 14. So: above
 * what a full card can produce (20 built-in + MAX_DYNAPPS), and
 * aos_ui_register_app now SAYS SO when it fills up.
 *
 * The table is in PSRAM (aos_ui.c), so a slot is about 100 bytes of the
 * plentiful kind.
 *
 * 80 -> 256 in v0.5.0, when folders made a long menu something you can keep
 * in order. The rule above is now written down instead of remembered:
 * AOS_BUILTIN_RESERVE slots are kept for the apps compiled into the firmware
 * (aos_apps.c checks it at build time) and the loader gets the rest, so the
 * two ceilings cannot drift apart again. What 256 costs is not these tables
 * but opening every .so at boot and building the launcher; both are
 * measured in docs/MENU.md. */
#define AOS_MAX_APPS        256
#define AOS_BUILTIN_RESERVE 32

/* Starts the runtime on LVGL's active screen. Registers the built-in apps and
 * shows the watchface. Call with the LVGL lock held. */
void aos_ui_init(void);

/* Registry. The app is copied by value; the pointer may be temporary. */
bool aos_ui_register_app(const aos_app_t *app);
bool aos_ui_unregister_app(const char *id);

int               aos_ui_app_count(void);
const aos_app_t  *aos_ui_app_at(int index);
aos_app_t        *aos_ui_app_find(const char *id);

/* Navigation */
bool aos_ui_open(const char *id);       /* opens an app by id, with an animation */
void aos_ui_back(void);                 /* back to the launcher / watchface */
void aos_ui_home(void);                 /* straight to the watchface */
void aos_ui_show_launcher(void);

const char *aos_ui_current_app(void);   /* NULL if in the launcher */

/* The time as the 12/24-hour setting wants it (aos_hal_clock_12h, v0.25.0):
 * aos_ui_hour() is the hour to show (1-12 or 0-23); aos_ui_time_hm() writes
 * "21:05" or "9:05"; aos_ui_ampm() is "a. m."/"p. m." in the watch's
 * language, or "" on the 24-hour clock. */
int         aos_ui_hour(int hour24);
void        aos_ui_time_hm(char *out, size_t len, int hour24, int minute);
const char *aos_ui_ampm(int hour24);

/* --------------------------------------------------------------------------
 * Touch controller gesture, for apps that keep the gestures.
 *
 * The v2's CST820 detects swipes on its own and during a fast one it stops
 * sending intermediate coordinates, so LVGL never gathers the 50 px it needs
 * and LV_EVENT_GESTURE never arrives. An app with horizontal pages has to ask
 * here.
 *
 * It is only kept for the front app when it asked for AOS_APP_FLAG_NO_SWIPE
 * (otherwise the gesture is dispatched as usual and going back is a swipe
 * right). Returns an aos_touch_gesture_t as an int, so as not to drag
 * aos_hal.h in here, and consumes it: a second call in a row returns NONE.
 * -------------------------------------------------------------------------- */
int aos_ui_take_gesture(void);

/* Routes the physical button to the front app. 'action' is an
 * aos_button_action_t. Returns true if the app consumed it; the caller handles
 * the default behaviour when it returns false. */
bool aos_ui_button(int action);

/* Status bar */
void aos_ui_statusbar_set_visible(bool visible);
void aos_ui_statusbar_refresh(void);

/* Ephemeral toast-style notice, in the centre of the screen. */
void aos_ui_toast(const char *text, uint32_t ms);

/* Asks to go back to the clock and open the watchface picker. Done on the next
 * tick: calling it from a button's callback would destroy the app while that
 * same callback is running. */
void aos_ui_request_watchface_picker(void);

/* Changes the language on the next tick. Deferred on purpose: applying it
 * there and then frees the strings the screen is built from, the very screen
 * whose callback asked for it. Same reason as the watchface picker. */
void aos_ui_request_language(const char *code);

/* The portal uploaded or deleted an icon file: rescan aos_hal_path_icons()
 * and rebuild the launcher, on the next tick (the HTTP task must not touch
 * LVGL objects). See docs/ICONS.md. */
void aos_ui_request_icons(void);

/* menu.txt was written (docs/MENU.md): read it again and rebuild the launcher
 * on the next tick. Any task. */
void aos_ui_request_menu(void);

/* The rest of what the web portal asks for, deferred for the same reason: the
 * server runs in its own task and none of this may touch LVGL from there.
 * Each one is a note that aos_ui_tick() reads and applies with the lock held.
 *
 *   open            opens an app by id (as if tapped in the launcher)
 *   nav             back / home / launcher
 *   watchface       selects a face by id, without the picker
 *   launcher_style  list / grid / honeycomb
 *   toast           a short message on the screen, for testing from outside
 */
typedef enum { AOS_UI_NAV_NONE = 0, AOS_UI_NAV_BACK, AOS_UI_NAV_HOME, AOS_UI_NAV_LAUNCHER } aos_ui_nav_t;

void aos_ui_request_open(const char *id);
void aos_ui_request_nav(aos_ui_nav_t nav);
void aos_ui_request_watchface(const char *id);
void aos_ui_request_launcher_style(int style);
void aos_ui_request_toast(const char *text);

/* Screen capture, for looking at the board from outside.
 *
 * The point is the things a log cannot show: whether a glyph is missing, text
 * that runs off the panel, two widgets on top of each other. The audit in the
 * simulator catches a lot of that, but the simulator is not the board.
 *
 * Deferred like everything else here, and for a harder reason than usual:
 * lv_snapshot_take() walks the object tree and draws it, so it has to run on
 * the task that owns LVGL. The caller is the HTTP server, on its own task.
 *
 * Three calls, in this order:
 *
 *     aos_ui_request_snapshot()   ask for one; false if one is already going
 *     aos_ui_snapshot_peek()      poll until READY or FAILED
 *     aos_ui_snapshot_release()   ALWAYS, even after FAILED
 *
 * 'wake' is almost always what you want. The watch dims after a few seconds,
 * and a dimmed screen shows the always-on face - just the time on black - so
 * a capture taken without waking will nearly always be of that and not of what
 * you meant to look at. It costs about a second: the request lands on one
 * tick, the display state is applied on the next, and the face animates back.
 * Pass false to photograph the screen exactly as it is, always-on face
 * included, which is the right choice when the always-on face IS the thing
 * being looked at.
 *
 * Between READY and release the buffer belongs to the caller and nothing
 * frees it. Skipping the release leaks 322 KB of PSRAM and blocks every later
 * capture, because the slot stays busy. */
typedef enum {
    AOS_SNAPSHOT_PENDING = 0,   /* the UI task has not gotten to it yet */
    AOS_SNAPSHOT_READY,         /* 'out' is filled in and valid until release */
    AOS_SNAPSHOT_FAILED,        /* no memory, or LVGL refused */
} aos_snapshot_state_t;

typedef struct {
    const uint8_t *data;    /* native RGB565, one uint16_t per pixel   */
    uint32_t       stride;  /* BYTES per row; may exceed w * 2         */
    uint16_t       w;
    uint16_t       h;
} aos_ui_snapshot_t;

bool aos_ui_request_snapshot(bool wake);
aos_snapshot_state_t aos_ui_snapshot_peek(aos_ui_snapshot_t *out);
void aos_ui_snapshot_release(void);

/* Launcher style */
typedef enum {
    AOS_LAUNCHER_LIST = 0,      /* vertical watchOS-style list (default) */
    AOS_LAUNCHER_GRID,          /* 3-column grid */
    AOS_LAUNCHER_HONEYCOMB,     /* honeycomb */
} aos_launcher_style_t;

void                 aos_ui_launcher_set_style(aos_launcher_style_t style);
aos_launcher_style_t aos_ui_launcher_get_style(void);

/* The last apps opened, the newest first, in a row at the top of the menu.
 * Settings > Menu has the switch. */
#define AOS_RECENTS 4
const char          *aos_ui_recent(int i);          /* an app's id, NULL past the last */
bool                 aos_ui_recents_on(void);
void                 aos_ui_recents_set(bool on);

/* Called by the main loop every ~200 ms: hands ticks out to the apps. */
void aos_ui_tick(void);

/* Diagnostics: accumulated touch reads and presses. */
void aos_ui_touch_stats(uint32_t *reads, uint32_t *presses);
/* RAM audit: inject one tap at screen (x, y), held hold_ms; or a drag from
 * (x, y) to (x2, y2) over hold_ms, which scrolls a page when it is slow. */
void aos_ui_inject_tap(int x, int y, int hold_ms);
void aos_ui_inject_drag(int x, int y, int x2, int y2, int hold_ms);

/* Touch calibration: screen = a * raw + b, per axis. */
void aos_ui_touch_calibration_save(float ax, float bx, float ay, float by);
void aos_ui_touch_calibration_reset(void);
/* Current fit; true when it is not the identity (i.e. the panel IS calibrated). */
bool aos_ui_touch_calibration_get(float *ax, float *bx, float *ay, float *by);
/* Switches the swipe navigation off while a measuring screen needs whole
 * strokes (raw view, calibration). Always pair with a false. */
void aos_ui_block_gestures(bool block);

/* A box over everything that is not an app (the setup assistant): it gets
 * "back" -the swipe and the button-, the other gestures do nothing, and it
 * hides by itself while the screen is dimmed. NULL when it closes. */
void aos_ui_set_modal(lv_obj_t *box, void (*back)(void));
bool aos_ui_modal_active(void);
/* The fit applied to a raw point, dead bands included (see aos_ui.c). */
void aos_ui_touch_map(int32_t rx, int32_t ry, int32_t *sx, int32_t *sy);
void aos_ui_touch_raw(bool raw);    /* true = uncorrected, for calibrating */


#ifdef __cplusplus
}

#endif
