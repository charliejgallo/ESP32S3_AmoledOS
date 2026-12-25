/*
 * AmoledOS - HAL implementation for the desktop simulator.
 *
 * Everything that is hardware on the board is simulated here: the battery
 * discharges on its own, the IMU does a gentle random walk and the preferences
 * go into a text file. Good enough to design the UI without the board.
 */
#include "aos_hal.h"
#include "aos_audio.h"
#include "aos_alarm_snd.h"
#include "aos_radio.h"
#include "aos_http_stream.h"
#include <pthread.h>
#include <unistd.h>
#include "aos_link_internal.h"
#include "aos_notif_internal.h"

/* Forward-declared: aos_hal_init() reads them from the preferences. */
static bool s_bt_enabled = true;
/* The imaginary phone starts already paired, just as the media one starts
 * already connected: what you want to rehearse every day is a notification
 * arriving, not pairing again. The pairing flow is walked from Settings
 * -forget and pair again-, which is how it will really be used. */
static bool s_bt_bonded = true;

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <sys/stat.h>
#include <math.h>

#include <SDL2/SDL.h>

#define PREFS_FILE  "sim_fs/prefs.txt"

static uint64_t s_boot_us;
static int      s_brightness = 80;
static int      s_volume     = 60;
static aos_display_state_t s_display_state = AOS_DISPLAY_ACTIVE;
static bool     s_aod_enabled = true;
static int      s_aod_brightness = 10;
static void   (*s_display_cb)(aos_display_state_t state);
static uint64_t s_last_activity_ms;
static float    s_battery    = 78.0f;
static uint32_t s_steps      = 4231;

/* -------------------------------------------------------------------------- */

static void tone_init(void);

static uint64_t now_us(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (uint64_t)tv.tv_sec * 1000000ULL + (uint64_t)tv.tv_usec;
}

bool aos_hal_init(void)
{
    s_boot_us = now_us();
    s_last_activity_ms = 0;

    int32_t saved = 0;
    mkdir("sim_fs", 0755);
    mkdir("sim_fs/photos", 0755);
    mkdir("sim_fs/apps", 0755);
    mkdir("sim_fs/music", 0755);
    mkdir("sim_fs/data", 0755);
    mkdir("sim_fs/recordings", 0755);
    mkdir("sim_fs/redes", 0755);
    mkdir("sim_fs/lang", 0755);
    mkdir("sim_fs/icons", 0755);

    tone_init();

    if (aos_hal_pref_get_i32("aod", &saved)) {
        s_aod_enabled = (saved != 0);
    }
    if (aos_hal_pref_get_i32("aod_bright", &saved)) {
        s_aod_brightness = (int)saved;
    }
    if (aos_hal_pref_get_i32("bt_on", &saved)) {
        s_bt_enabled = (saved != 0);
    }
    if (aos_hal_pref_get_i32("bt_bond", &saved)) {
        s_bt_bonded = (saved != 0);
    }
    return true;
}

bool aos_hal_lock(uint32_t timeout_ms)
{
    (void)timeout_ms;
    return true;    /* the simulator is single-threaded */
}

void aos_hal_unlock(void) {}

uint64_t aos_hal_uptime_ms(void)
{
    return (now_us() - s_boot_us) / 1000ULL;
}

/* -------------------------------------------------------------------------- */

bool aos_hal_battery_read(aos_battery_t *out)
{
    if (!out) {
        return false;
    }
    /* drops 1% every 30 s so the indicator can be seen moving */
    float drained = (float)aos_hal_uptime_ms() / 30000.0f;
    float level = s_battery - drained;
    if (level < 3.0f) {
        level = 3.0f;
    }

    out->percent     = (int)level;
    out->voltage     = 3.30f + 0.9f * (level / 100.0f);
    out->current     = -142.0f;
    out->temperature = 28.5f;
    out->charging    = false;
    out->usb_present = true;
    return true;
}

/* -------------------------------------------------------------------------- */

/* Simulated posture of the board. Without this the simulator always reports
 * "face up" and there would be no way to test the level's side mode. */
static int s_pose;      /* 0 flat, 1 on edge, 2 face down */

/* Simulated tilt.
 *
 * On the board the accelerometer gives it; here the mouse position within the
 * window gives it, which is the only thing we have with two continuous axes.
 * It only overrides the "resting" posture (pose 0): the other two stay as they
 * always were so the Level app can be looked at in a fixed state. */
static float s_tilt_x, s_tilt_y;
static bool  s_tilt_valid;

void aos_hal_sim_set_tilt(float x, float y)
{
    s_tilt_x = x;
    s_tilt_y = y;
    s_tilt_valid = true;
}

void aos_hal_sim_set_pose(int pose)
{
    static const char *const names[] = { "flat", "on edge", "face down",
                                         "in the hand" };
    s_pose = ((pose % 4) + 4) % 4;
    printf("[hal] board %s\n", names[s_pose]);
}

int aos_hal_sim_get_pose(void)
{
    return s_pose;
}

bool aos_hal_imu_read(aos_imu_t *out)
{
    if (!out) {
        return false;
    }
    float t = (float)aos_hal_uptime_ms() / 1000.0f;

    switch (s_pose) {
    case 1:     /* standing on edge, swaying a few degrees off vertical */
        out->ax = 0.18f * sinf(t * 0.6f);
        out->ay = -0.98f;
        out->az = 0.05f * sinf(t * 0.9f);
        break;
    case 2:     /* face down: +az, measured on the board on 2026-08-28 */
        out->ax = 0.10f * sinf(t * 0.7f);
        out->ay = 0.10f * cosf(t * 0.5f);
        out->az = 1.0f;
        break;
    case 3: {
        /* In the hand, the way a remote is held: the mouse is the wrist.
         *
         * The other three postures date from before the axes were measured on
         * the board and are not touched, because the spirit level and the
         * games are calibrated against them. This one does come from the
         * 2026-08-28 measurement (docs/DECISIONES.md): ax vertical with +ax
         * downwards, ay horizontal with the right at -ay, face up at -az.
         *
         *   roll  = atan2(-ay, ax)     mouse across,  +-90 degrees
         *   pitch = atan2(-az, ax)     mouse up/down, +-90 degrees
         *
         * From those two angles comes a gravity vector of magnitude 1, which
         * is what the sensor would measure with the board still in that
         * posture. */
        float roll  = (s_tilt_valid ? s_tilt_x : 0.0f) * 3.14159265f;
        float pitch = (s_tilt_valid ? s_tilt_y : 0.0f) * 3.14159265f;
        out->ax =  cosf(pitch) * cosf(roll);
        out->ay = -cosf(pitch) * sinf(roll);
        out->az = -sinf(pitch);
        break;
    }

    default:    /* resting, nearly level */
        if (s_tilt_valid) {
            /* The mouse simulates TILTING the resting board, with the axes
             * measured on the board on 2026-08-28 (DECISIONES.md): +ax is
             * downwards on the screen and the right is -ay. So moving the
             * mouse right = lowering the right edge = negative ay, and moving
             * it down = lowering the bottom edge = positive ax.
             *
             * This used to be ax = tilt_x, ay = tilt_y, that is, the mouse
             * crossed with the screen: on the spirit level moving the mouse
             * across moved the bubble up and down, and any game driven by
             * tilting came out rotated 90 degrees in the simulator and
             * straight on the board, which is the worst possible combination
             * for testing. It is not the same as posture 1, which is still
             * wrong on purpose because things are calibrated against it; this
             * one was never calibrated against anything. */
            out->ax =  s_tilt_y;
            out->ay = -s_tilt_x;
        } else {
            out->ax = 0.12f * sinf(t * 0.7f);
            out->ay = 0.12f * cosf(t * 0.5f);
        }
        /* Face UP is -az.
         *
         * It was the other way round, and that was not harmless: the Remoto
         * app recognises "face down" by looking at the sign of az, so with the
         * simulator starting in this posture it fired that gesture by itself
         * the moment it opened. The "on edge" posture (pose 1) also dates from
         * before the measurement -it leaves gravity at -ay, which is lying on
         * its right side, not standing- but that one is NOT touched: the
         * spirit level and the games are calibrated against it. For the board
         * really standing up there is posture 3, "in the hand". */
        out->az = -1.0f;
        break;
    }

    out->gx = 3.0f * sinf(t * 1.3f);
    out->gy = 3.0f * cosf(t * 1.1f);
    out->gz = 0.5f * sinf(t * 0.3f);
    out->temperature = 30.1f;
    return true;
}

aos_orientation_t aos_hal_imu_orientation(void)
{
    switch (s_pose) {
    case 1:  return AOS_ORIENT_UP;
    case 2:  return AOS_ORIENT_FACE_DOWN;
    case 3:  return AOS_ORIENT_UP;
    default: return AOS_ORIENT_FACE_UP;
    }
}

uint32_t aos_hal_imu_steps(void)
{
    return s_steps + (uint32_t)(aos_hal_uptime_ms() / 4000);
}

void aos_hal_imu_steps_reset(void)
{
    s_steps = 0;
    s_boot_us = now_us();
}

/* -------------------------------------------------------------------------- */

void aos_hal_time_now(struct tm *out)
{
    time_t now = time(NULL);
    localtime_r(&now, out);
}

bool aos_hal_time_set(const struct tm *t)
{
    (void)t;
    return false;       /* in the simulator the system clock rules */
}

/* The 12-hour clock: a preference, read once and kept (it is asked on
 * every minute of every face). */
static int s_clock12 = -1;
bool aos_hal_clock_12h(void)
{
    if (s_clock12 < 0) {
        int32_t v = 0;
        s_clock12 = aos_hal_pref_get_i32("clock12", &v) && v ? 1 : 0;
    }
    return s_clock12 == 1;
}
void aos_hal_clock_set_12h(bool on)
{
    s_clock12 = on ? 1 : 0;
    aos_hal_pref_set_i32("clock12", on ? 1 : 0);
}

bool aos_hal_time_is_valid(void)
{
    return true;
}

void aos_hal_timezone_set(const char *tz)
{
    (void)tz;
}

const char *aos_hal_timezone_get(void)
{
    return "ART+3";
}

bool aos_hal_rtc_alarm_set(const struct tm *when)
{
    (void)when;
    return false;
}

void aos_hal_rtc_alarm_clear(void) {}

/* -------------------------------------------------------------------------- */

int aos_hal_brightness_get(void)
{
    return s_brightness;
}

void aos_hal_brightness_set(int percent)
{
    s_brightness = percent < 0 ? 0 : (percent > 100 ? 100 : percent);
    printf("[hal] brightness %d%%\n", s_brightness);
}

aos_touch_gesture_t aos_hal_touch_gesture(void)
{
    return AOS_TOUCH_GESTURE_NONE;  /* on the desktop LVGL detects them */
}

/* Two fingers (docs/GESTURES.md). sim/main.c builds each sample from the
 * mouse, Option and the script and hands it over here; this side only keeps
 * the latest one and counts the new ones, like the board's HAL does. */
static aos_touch_frame_t s_frame;
#define SIM_TOUCH_RING 16
static aos_touch_frame_t s_ring[SIM_TOUCH_RING];
static uint32_t          s_touch_samples;

void aos_hal_sim_set_touch(int count, int x1, int y1, int x2, int y2)
{
    int16_t x[2] = { (int16_t)x1, (int16_t)x2 };
    int16_t y[2] = { (int16_t)y1, (int16_t)y2 };
    if (count < 0) count = 0;
    if (count > 2) count = 2;
    bool changed = count != s_frame.count;
    for (int i = 0; i < count; i++) {
        changed |= x[i] != s_frame.x[i] || y[i] != s_frame.y[i];
    }
    if (!changed) {
        return;
    }
    s_frame.count = (uint8_t)count;
    for (int i = 0; i < 2; i++) {
        s_frame.x[i] = i < count ? x[i] : 0;
        s_frame.y[i] = i < count ? y[i] : 0;
    }
    s_frame.seq++;
    s_frame.t_ms = (uint32_t)aos_hal_uptime_ms();
    s_ring[s_frame.seq % SIM_TOUCH_RING] = s_frame;
    s_touch_samples++;
}

uint32_t aos_hal_touch_frames(uint32_t after_seq, aos_touch_frame_t *out,
                              uint32_t max)
{
    uint32_t last = s_frame.seq, first = after_seq + 1, n = 0;
    if (last >= SIM_TOUCH_RING && first <= last - SIM_TOUCH_RING) {
        first = last - SIM_TOUCH_RING + 1;
    }
    if (last >= first && last - first + 1 > max) {
        first = last - max + 1;
    }
    for (uint32_t s = first; s <= last && s != 0 && n < max; s++) {
        out[n++] = s_ring[s % SIM_TOUCH_RING];
    }
    return n;
}

void aos_hal_touch_stats(uint32_t *reads, uint32_t *samples)
{
    if (reads)   *reads   = s_touch_samples;
    if (samples) *samples = s_touch_samples;
}

bool aos_hal_touch_frame(aos_touch_frame_t *out)
{
    *out = s_frame;
    return true;
}

bool aos_hal_touch_multi(void)
{
    return true;                    /* emulated: Option + drag */
}

bool aos_hal_touch_reg_read(uint8_t reg, uint8_t *val)
{
    (void)reg; (void)val;
    return false;
}

bool aos_hal_touch_reg_write(uint8_t reg, uint8_t val)
{
    (void)reg; (void)val;
    return false;
}

uint32_t aos_hal_touch_regs(uint8_t regs[AOS_TOUCH_REGS])
{
    (void)regs;
    return 0;                       /* no CST820 on the desktop */
}

aos_display_state_t aos_hal_display_state(void)
{
    return s_display_state;
}

void aos_hal_display_set_state(aos_display_state_t state)
{
    if (state == s_display_state) {
        return;
    }
    s_display_state = state;
    printf("[hal] display -> %s\n",
           state == AOS_DISPLAY_ACTIVE ? "active" :
           state == AOS_DISPLAY_AOD    ? "dimmed" : "off");
    if (s_display_cb) {
        s_display_cb(state);
    }
}

void aos_hal_set_display_state_cb(void (*cb)(aos_display_state_t state))
{
    s_display_cb = cb;
}

void aos_hal_aod_enable(bool enable)
{
    s_aod_enabled = enable;
    aos_hal_pref_set_i32("aod", enable ? 1 : 0);
    if (!enable && s_display_state == AOS_DISPLAY_AOD) {
        aos_hal_display_set_state(AOS_DISPLAY_OFF);
    }
}

bool aos_hal_aod_enabled(void)
{
    return s_aod_enabled;
}

void aos_hal_aod_brightness_set(int percent)
{
    s_aod_brightness = percent < 1 ? 1 : (percent > 50 ? 50 : percent);
    aos_hal_pref_set_i32("aod_bright", s_aod_brightness);
}

int aos_hal_aod_brightness_get(void)
{
    return s_aod_brightness;
}

/* Effective brightness according to the state. The simulator uses it to darken
 * the window so the always-on look can be seen. */
static int s_night_warm, s_night_dim = 100;
int aos_hal_effective_brightness(void)
{
    switch (s_display_state) {
    case AOS_DISPLAY_AOD: return (s_aod_brightness) * s_night_dim / 100;
    case AOS_DISPLAY_OFF: return (0) * s_night_dim / 100;
    default:              return (s_brightness) * s_night_dim / 100;
    }
}

void aos_hal_display_on(bool on)
{
    aos_hal_display_set_state(on ? AOS_DISPLAY_ACTIVE : AOS_DISPLAY_OFF);
}

bool aos_hal_display_is_on(void)
{
    return s_display_state != AOS_DISPLAY_OFF;
}

void aos_hal_activity(void)
{
    s_last_activity_ms = aos_hal_uptime_ms();
    aos_hal_display_set_state(AOS_DISPLAY_ACTIVE);
}

/* Same timing policy as the board; called by the simulator's loop. */
static uint32_t s_active_s = 0, s_aod_s = 300;
static bool s_raise_wake = true;

void aos_hal_raise_wake_enable(bool on)
{
    s_raise_wake = on;
    aos_hal_pref_set_i32("raise_wake", on ? 1 : 0);
}

bool aos_hal_raise_wake_enabled(void)
{
    static bool loaded;
    if (!loaded) {
        int32_t v;
        loaded = true;
        if (aos_hal_pref_get_i32("raise_wake", &v)) s_raise_wake = (v != 0);
    }
    return s_raise_wake;
}

void aos_hal_screen_timeouts_set(uint32_t active_s, uint32_t aod_s)
{
    s_active_s = active_s;
    s_aod_s = aod_s;
    aos_hal_pref_set_i32("scr_on_s", (int32_t)active_s);
    aos_hal_pref_set_i32("aod_off_s", (int32_t)aod_s);
}

void aos_hal_screen_timeouts_get(uint32_t *active_s, uint32_t *aod_s)
{
    static bool loaded;
    if (!loaded) {
        int32_t v;
        loaded = true;
        if (aos_hal_pref_get_i32("scr_on_s", &v) && v >= 0) s_active_s = (uint32_t)v;
        if (aos_hal_pref_get_i32("aod_off_s", &v) && v >= 0) s_aod_s = (uint32_t)v;
    }
    if (active_s) *active_s = s_active_s;
    if (aod_s)    *aod_s = s_aod_s;
}

void aos_hal_sim_idle_tick(void)
{
    uint64_t idle = aos_hal_uptime_ms() - s_last_activity_ms;
    uint32_t act_s, aod_s;
    aos_hal_screen_timeouts_get(&act_s, &aod_s);
    /* 15 s with always-on is the simulator's own default, shorter than the
     * board's 60 so the dimmed face shows up while you look at it. */
    uint64_t active = act_s ? (uint64_t)act_s * 1000 : (s_aod_enabled ? 15000 : 30000);

    switch (s_display_state) {
    case AOS_DISPLAY_ACTIVE:
        if (idle > active) {
            aos_hal_display_set_state(s_aod_enabled ? AOS_DISPLAY_AOD : AOS_DISPLAY_OFF);
        }
        break;
    case AOS_DISPLAY_AOD:
        if (aod_s && idle > active + (uint64_t)aod_s * 1000) {
            aos_hal_display_set_state(AOS_DISPLAY_OFF);
        }
        break;
    default:
        break;
    }
}
void aos_hal_sleep(void) { printf("[hal] sleep\n"); }
void aos_hal_shutdown(void) { printf("[hal] shutdown\n"); exit(0); }
void aos_hal_reboot(void) { printf("[hal] reboot\n"); }

/* -------------------------------------------------------------------------- */

/* On the desktop the side button is the space bar: sim/main.c watches SDL's
 * events and calls aos_hal_sim_button() with the same sequence the board
 * generates (press / release). */
static void (*s_button_cb)(aos_button_t button, aos_button_action_t action);

void aos_hal_set_button_cb(void (*cb)(aos_button_t button, aos_button_action_t action))
{
    s_button_cb = cb;
}

void aos_hal_sim_button(int action)
{
    if (s_button_cb) {
        s_button_cb(AOS_BUTTON_BOOT, (aos_button_action_t)action);
    }
}

const char *aos_hal_path_apps(void)   { return "sim_fs/apps";   }
const char *aos_hal_path_photos(void) { return "sim_fs/photos"; }
const char *aos_hal_path_music(void)  { return "sim_fs/music";  }
const char *aos_hal_path_data(void)   { return "sim_fs/data";   }
const char *aos_hal_path_lang(void)   { return "sim_fs/lang";   }
const char *aos_hal_path_icons(void)  { return "sim_fs/icons";  }
const char *aos_hal_path_menu(void)   { return "sim_fs/menu.txt"; }
const char *aos_hal_path_recordings(void) { return "sim_fs/recordings"; }
const char *aos_hal_path_scans(void)  { return "sim_fs/redes";  }
const char *aos_hal_path_sd_root(void) { return "sim_fs"; }

bool aos_hal_sd_present(void) { return true; }
/* USB (docs/USB.md): the simulator switches at once and its keyboard is
 * always ready in KEYS mode, so the screens can be drawn and clicked. */
static aos_hal_usb_mode_t s_usb_mode = AOS_HAL_USB_CONSOLE;
aos_hal_usb_mode_t aos_hal_usb_mode(void) { return s_usb_mode; }
bool aos_hal_usb_mode_set(aos_hal_usb_mode_t mode) { s_usb_mode = mode; printf("[hal] usb mode %d\n", (int)mode); return true; }
bool aos_hal_usb_busy(void) { return false; }
bool aos_hal_usb_keys_ready(void) { return s_usb_mode == AOS_HAL_USB_KEYS; }
bool aos_hal_usb_key(const char *name) { if (!aos_hal_usb_keys_ready()) return false; printf("[hal] usb key %s\n", name); return true; }
int  aos_hal_usb_type(const char *ascii) { return aos_hal_usb_keys_ready() ? (int)strlen(ascii) : 0; }
bool aos_hal_usb_mouse(int dx, int dy, int wheel) { (void)wheel; return aos_hal_usb_keys_ready() && (dx || dy || true); }
bool aos_hal_usb_click(int button) { if (!aos_hal_usb_keys_ready()) return false; printf("[hal] usb click %d\n", button); return true; }
bool aos_hal_usb_gamepad(int x, int y, int hat, unsigned buttons) { (void)x; (void)y; (void)hat; (void)buttons; return aos_hal_usb_keys_ready(); }
bool aos_hal_usb_midi_ready(void) { return aos_hal_usb_keys_ready(); }
bool aos_hal_usb_midi_note(int note, int velocity, bool on) { if (!aos_hal_usb_keys_ready()) return false; printf("[hal] midi note %d %s\n", note, on ? "on" : "off"); return true; }
bool aos_hal_usb_midi_cc(int control, int value) { (void)control; (void)value; return aos_hal_usb_keys_ready(); }
bool aos_hal_usb_midi_bend(int value) { (void)value; return aos_hal_usb_keys_ready(); }
bool aos_hal_usb_card_away(void) { return s_usb_mode == AOS_HAL_USB_DISK; }
bool aos_hal_mdns_add_netif(void *esp_netif) { (void)esp_netif; return false; }
void aos_hal_mdns_remove_netif(void *esp_netif) { (void)esp_netif; }

/* Speech (aos_tts.c on the board): the simulator has no PicoTTS, so it
 * prints what the watch would say, and pretends to the three voices a
 * card usually brings. */
bool aos_hal_say_has(const char *lang)
{
    if (!lang || !lang[0]) {
        return true;                    /* the system's language: es/en/de here */
    }
    return !strncmp(lang, "es", 2) || !strncmp(lang, "en", 2) || !strncmp(lang, "de", 2);
}
bool aos_hal_say_lang(const char *text, const char *lang)
{
    if (!text || !text[0]) return false;
    printf("[say %s] %s\n", lang && lang[0] ? lang : "sys", text);
    fflush(stdout);
    return true;
}
bool aos_hal_say(const char *text) { return aos_hal_say_lang(text, NULL); }
void aos_hal_say_stop(void) { }
bool aos_hal_say_busy(void) { return false; }
bool aos_hal_say_prepare(const char *lang) { return aos_hal_say_has(lang ? lang : "es"); }

bool aos_hal_sd_release(void) { return false; }   /* nothing to lend in the simulator */
bool aos_hal_sd_reclaim(void) { return true; }
void aos_hal_sd_mark_mounted(bool mounted) { (void)mounted; }

/* The board's 5 MB SPIFFS partition holds about 4.8 MB; a made-up use. */
bool aos_hal_flash_fs_usage(uint32_t *total_bytes, uint32_t *used_bytes)
{
    if (total_bytes) *total_bytes = 4816896u;
    if (used_bytes)  *used_bytes  = 1650000u;
    return true;
}

bool aos_hal_flash_fs_make_room(uint32_t bytes) { (void)bytes; return true; }

bool aos_hal_sd_usage(uint64_t *total_bytes, uint64_t *free_bytes)
{
    if (total_bytes) *total_bytes = 32ULL * 1024 * 1024 * 1024;
    if (free_bytes)  *free_bytes  = 21ULL * 1024 * 1024 * 1024;
    return true;
}

/* --------------------------------------------------------------------------
 * Preferences: a "key=value" text file, one per line.
 * -------------------------------------------------------------------------- */

static bool pref_lookup(const char *key, char *out, size_t out_len)
{
    FILE *file = fopen(PREFS_FILE, "r");
    if (!file) {
        return false;
    }
    char line[256];
    bool found = false;
    size_t key_len = strlen(key);
    while (fgets(line, sizeof(line), file)) {
        if (strncmp(line, key, key_len) == 0 && line[key_len] == '=') {
            char *value = line + key_len + 1;
            value[strcspn(value, "\r\n")] = '\0';
            strncpy(out, value, out_len - 1);
            out[out_len - 1] = '\0';
            found = true;
            break;
        }
    }
    fclose(file);
    return found;
}

/* Enough lines for every app at once: Monster Hop alone keeps ~60 keys, and
 * with 64 lines the file was cut short on every save, silently dropping the
 * other apps' keys (the language among them). */
#define PREFS_MAX_LINES 512

static bool pref_store(const char *key, const char *value)
{
    static char lines[PREFS_MAX_LINES][256];
    int count = 0;
    size_t key_len = strlen(key);

    FILE *file = fopen(PREFS_FILE, "r");
    if (file) {
        while (count < PREFS_MAX_LINES && fgets(lines[count], sizeof(lines[count]), file)) {
            if (strncmp(lines[count], key, key_len) == 0 && lines[count][key_len] == '=') {
                continue;   /* we replace it */
            }
            count++;
        }
        fclose(file);
    }

    file = fopen(PREFS_FILE, "w");
    if (!file) {
        return false;
    }
    for (int i = 0; i < count; i++) {
        fputs(lines[i], file);
    }
    if (value) {
        fprintf(file, "%s=%s\n", key, value);
    }
    fclose(file);
    return true;
}

/* The simulator's file keeps no types: a value that reads whole as a number
 * is an i32, anything else a string. */
int aos_hal_pref_foreach(aos_hal_pref_visit_t visit, void *ctx)
{
    FILE *file = fopen(PREFS_FILE, "r");
    if (!file) {
        return 0;
    }
    char line[256];
    int n = 0;
    while (fgets(line, sizeof(line), file)) {
        line[strcspn(line, "\r\n")] = '\0';
        char *eq = strchr(line, '=');
        if (!eq || eq == line) {
            continue;
        }
        *eq = '\0';
        char *end = NULL;
        long v = strtol(eq + 1, &end, 10);
        bool is_num = eq[1] && end && *end == '\0';
        visit(line, !is_num, (int32_t)v, eq + 1, ctx);
        n++;
    }
    fclose(file);
    return n;
}

bool aos_hal_pref_get_i32(const char *key, int32_t *out)
{
    char buf[64];
    if (!pref_lookup(key, buf, sizeof(buf))) {
        return false;
    }
    *out = (int32_t)strtol(buf, NULL, 10);
    return true;
}

bool aos_hal_pref_set_i32(const char *key, int32_t value)
{
    char buf[32];
    snprintf(buf, sizeof(buf), "%d", (int)value);
    return pref_store(key, buf);
}

bool aos_hal_pref_get_str(const char *key, char *out, size_t out_len)
{
    return pref_lookup(key, out, out_len);
}

bool aos_hal_pref_set_str(const char *key, const char *value)
{
    return pref_store(key, value);
}

bool aos_hal_pref_erase(const char *key)
{
    return pref_store(key, NULL);
}

/* --------------------------------------------------------------------------
 * Tones
 *
 * On the board aos_hal_beep() queues the tone and a separate task plays it;
 * here SDL synthesises it in its audio callback. Both implementations share
 * the only thing that matters from outside: the call returns straight away and
 * the requested notes are played one after another.
 *
 * That it really makes a sound on the Mac is not a luxury: a game's sound is
 * designed by listening to it, and the board only arrives tomorrow.
 *
 * The wave is a sine with a little third harmonic and an exponential decay. It
 * sounds like a bell; a bare square wave sounds like a buzzer.
 * -------------------------------------------------------------------------- */

#define TONE_RATE       22050
#define TONE_QUEUE      24

typedef struct {
    uint16_t freq;
    uint16_t ms;
} tone_note_t;

static SDL_AudioDeviceID s_audio;
static tone_note_t s_tone_q[TONE_QUEUE];
static int   s_tone_head, s_tone_count;
static int   s_tone_left, s_tone_total, s_tone_freq;
static float s_tone_phase;
static bool  s_beep_log;
static FILE *s_tone_tap;        /* AOS_SIM_TONE_TAP: what the tone device plays, raw 22050 Hz */

/* Called from the audio callback, which already holds the device's lock. */
static void tone_next(void)
{
    if (s_tone_count == 0) {
        s_tone_freq = 0;
        s_tone_left = 0;
        return;
    }
    s_tone_freq  = s_tone_q[s_tone_head].freq;
    s_tone_total = s_tone_q[s_tone_head].ms * TONE_RATE / 1000;
    s_tone_left  = s_tone_total;
    s_tone_head  = (s_tone_head + 1) % TONE_QUEUE;
    s_tone_count--;
    s_tone_phase = 0.0f;
}

static volatile int s_alarm_vol;
void aos_hal_alarm_volume(int volume) { s_alarm_vol = volume; }
void aos_hal_alarm_start(int tone, const char *file, int volume)
{
    printf("[hal] alarm sound: tone %d, file %s, volume %d\n", tone, file ? file : "", volume);
    s_alarm_vol = volume;
    aos_alarm_snd_start(tone, file);
}
void aos_hal_alarm_stop(void)
{
    printf("[hal] alarm sound off (volume was %d)\n", s_alarm_vol);
    aos_alarm_snd_stop();
}

static void tone_callback(void *user_data, Uint8 *stream, int len)
{
    (void)user_data;
    int16_t *out = (int16_t *)stream;
    int count = len / (int)sizeof(int16_t);
    float vol = (float)s_volume / 100.0f;

    if (aos_alarm_snd_on()) {
        aos_alarm_snd_render(out, count, TONE_RATE);
        for (int i = 0; i < count; i++) out[i] = (int16_t)(out[i] * s_alarm_vol / 100);
        if (s_tone_tap) fwrite(out, sizeof(int16_t), (size_t)count, s_tone_tap);
        return;
    }
    for (int i = 0; i < count; i++) {
        if (s_tone_left <= 0) {
            tone_next();
        }
        if (s_tone_left <= 0 || s_tone_total <= 0) {
            out[i] = 0;
            continue;
        }

        float t = 1.0f - (float)s_tone_left / (float)s_tone_total;
        float env = (t < 0.04f) ? (t / 0.04f) : expf(-3.5f * (t - 0.04f));

        s_tone_phase += 6.2831853f * (float)s_tone_freq / (float)TONE_RATE;
        if (s_tone_phase > 6.2831853f) {
            s_tone_phase -= 6.2831853f;
        }
        float v = sinf(s_tone_phase) + 0.22f * sinf(3.0f * s_tone_phase);

        out[i] = (int16_t)(v * env * vol * 9000.0f);
        s_tone_left--;
    }
    if (s_tone_tap) {
        fwrite(out, sizeof(int16_t), (size_t)count, s_tone_tap);  /* AOS_SIM_TONE_TAP */
    }
}

static void tone_init(void)
{
    s_beep_log = (getenv("AOS_SIM_BEEP_LOG") != NULL);
    const char *tone_tap = getenv("AOS_SIM_TONE_TAP");
    if (tone_tap && *tone_tap) {
        s_tone_tap = fopen(tone_tap, "wb");
    }

    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
        printf("[hal] no audio: %s\n", SDL_GetError());
        return;
    }

    SDL_AudioSpec want;
    memset(&want, 0, sizeof(want));
    want.freq     = TONE_RATE;
    want.format   = AUDIO_S16SYS;
    want.channels = 1;
    want.samples  = 512;
    want.callback = tone_callback;

    s_audio = SDL_OpenAudioDevice(NULL, 0, &want, NULL, 0);
    if (s_audio == 0) {
        printf("[hal] could not open the audio device: %s\n", SDL_GetError());
        return;
    }
    SDL_PauseAudioDevice(s_audio, 0);
}

void aos_hal_beep(int freq_hz, int ms)
{
    if (freq_hz <= 0 || ms <= 0) {
        return;
    }
    if (s_beep_log || s_audio == 0) {
        printf("[hal] beep %d Hz %d ms\n", freq_hz, ms);
    }
    if (s_audio == 0) {
        return;
    }

    SDL_LockAudioDevice(s_audio);
    if (s_tone_count < TONE_QUEUE) {
        int idx = (s_tone_head + s_tone_count) % TONE_QUEUE;
        s_tone_q[idx].freq = (uint16_t)freq_hz;
        s_tone_q[idx].ms   = (uint16_t)ms;
        s_tone_count++;
    }
    SDL_UnlockAudioDevice(s_audio);
}

/* --------------------------------------------------------------------------
 * Simulated player: nothing is heard, but the files are opened with the same
 * aos_audio.c as the board (so titles, tags and lengths are the real ones)
 * and time advances as if they played, folder queue included. Enough to
 * design the interface.
 * -------------------------------------------------------------------------- */
static aos_player_state_t s_player_state;
static char     s_player_path[256];
static char     s_player_title[96];
static char     s_player_artist[96];
static aos_audio_info_t s_player_info;
static uint32_t s_player_pos_ms;
static uint64_t s_player_last_ms;
static aos_audio_list_t s_player_list;
static int      s_player_index = -1;
static bool     s_player_shuffle;

static void player_remember(void);

/* --------------------------------------------------------------------------
 * Simulated radio: unlike the files, this one is REAL. The same aos_radio.c
 * connects, follows the redirects and takes the ICY titles out, the same
 * aos_audio.c decodes, and SDL plays it at the station's rate, mono like the
 * watch (AOS_SIM_RADIO_MUTE=1 decodes without sound). What is not the board's
 * is the ring: SDL's queue, kept half a second deep, so a title is shown
 * when it is decoded rather than when it is heard.
 * -------------------------------------------------------------------------- */
static bool                 s_rmode;
static aos_radio_station_t  s_rlist[AOS_RADIO_MAX_STATIONS];
static int                  s_rcount;
static volatile int         s_rindex;
static pthread_t            s_rthread;
static bool                 s_rthread_on;
static volatile bool        s_rstop;
static volatile int         s_rskip;
static volatile aos_player_state_t s_rstate;
static pthread_mutex_t      s_rmux = PTHREAD_MUTEX_INITIALIZER;
static char                 s_rtitle[96], s_rartist[96], s_rheard[128];
static uint32_t             s_rheard_gen;
static aos_audio_info_t     s_rinfo;
static uint64_t             s_rstarted_ms;
static uint32_t             s_rpcm_ms;          /* queued in SDL */

static void radio_set_heard(const char *full)
{
    pthread_mutex_lock(&s_rmux);
    const char *sep = strstr(full, " - ");
    if (sep) {
        snprintf(s_rartist, sizeof(s_rartist), "%.*s", (int)(sep - full), full);
        snprintf(s_rtitle, sizeof(s_rtitle), "%s", sep + 3);
    } else {
        s_rartist[0] = '\0';
        snprintf(s_rtitle, sizeof(s_rtitle), "%s", full);
    }
    snprintf(s_rheard, sizeof(s_rheard), "%s", full);
    s_rheard_gen++;
    pthread_mutex_unlock(&s_rmux);
}

static int radio_next_index(int from, int step)
{
    for (int k = 1; k <= s_rcount; k++) {
        int i = ((from + step * k) % s_rcount + s_rcount) % s_rcount;
        if (s_rlist[i].url[0]) {
            return i;
        }
    }
    return from;
}

static void *radio_thread(void *arg)
{
    (void)arg;
    bool mute = getenv("AOS_SIM_RADIO_MUTE") && getenv("AOS_SIM_RADIO_MUTE")[0] == '1';
    int16_t *pcm = malloc(1152 * 2 * sizeof(int16_t));
    int16_t *mono = malloc(1152 * sizeof(int16_t));
    bool restart = true;
    aos_audio_t *dec = NULL;
    SDL_AudioDeviceID dev = 0;
    uint32_t dev_rate = 0, seen_gen = 0;
    uint64_t paused_at = 0;

    while (!s_rstop) {
        if (s_rskip) {
            s_rindex = radio_next_index(s_rindex, s_rskip);
            s_rskip = 0;
            restart = true;
        }
        if (s_rstate == AOS_PLAYER_PAUSED) {
            if (!paused_at) {
                paused_at = aos_hal_uptime_ms();
                if (dev) SDL_PauseAudioDevice(dev, 1);
            }
            usleep(20000);
            continue;
        }
        if (paused_at) {
            if (aos_hal_uptime_ms() - paused_at > 20000) {
                restart = true;                 /* back to live, as the board */
            }
            paused_at = 0;
            if (dev) SDL_PauseAudioDevice(dev, 0);
        }
        if (restart) {
            restart = false;
            aos_audio_close(dec);
            dec = NULL;
            if (dev) SDL_ClearQueuedAudio(dev);
            pthread_mutex_lock(&s_rmux);
            memset(&s_rinfo, 0, sizeof(s_rinfo));
            pthread_mutex_unlock(&s_rmux);
            radio_set_heard("");
            seen_gen = 0;
            s_rstarted_ms = aos_hal_uptime_ms();
            printf("[hal] radio: %s <%s>\n", s_rlist[s_rindex].name, s_rlist[s_rindex].url);
            if (!aos_radio_start(s_rlist[s_rindex].url)) {
                break;
            }
        }
        if (!dec) {
            int ready = aos_radio_ready();
            if (ready == 0) {
                usleep(50000);
                continue;
            }
            if (ready < 0) {
                aos_radio_status_t st;
                memset(&st, 0, sizeof(st));
                aos_radio_fill_status(&st);
                printf("[hal] radio: gave up: %s\n", st.error);
                break;
            }
            aos_audio_info_t info;
            dec = aos_audio_open_src(aos_radio_read, NULL, &info);
            if (!dec) {
                printf("[hal] radio: no MP3 or AAC frames\n");
                aos_radio_fail("no MP3 or AAC audio in the stream");
                break;
            }
            pthread_mutex_lock(&s_rmux);
            s_rinfo = info;
            pthread_mutex_unlock(&s_rmux);
            printf("[hal] radio: %s %u kbps %u Hz %u ch\n", info.codec, (unsigned)info.kbps,
                   (unsigned)info.sample_rate, (unsigned)info.channels);
            if (!mute && (dev == 0 || dev_rate != info.sample_rate)) {
                if (dev) SDL_CloseAudioDevice(dev);
                SDL_AudioSpec want = {0};
                want.freq = (int)info.sample_rate;
                want.format = AUDIO_S16SYS;
                want.channels = 1;
                want.samples = 2048;
                dev = SDL_OpenAudioDevice(NULL, 0, &want, NULL, 0);
                dev_rate = info.sample_rate;
                if (dev) SDL_PauseAudioDevice(dev, 0);
            }
        }
        uint32_t rate = s_rinfo.sample_rate ? s_rinfo.sample_rate : 44100;
        uint32_t queued = dev ? SDL_GetQueuedAudioSize(dev) / 2 : 0;
        s_rpcm_ms = queued * 1000 / rate;
        if (queued > rate / 2) {
            usleep(20000);
            continue;
        }
        int n = aos_audio_read(dec, pcm, 1152);
        if (n <= 0) {
            if (aos_audio_ended(dec)) {
                printf("[hal] radio: the stream ended\n");
                break;
            }
            usleep(20000);
            continue;
        }
        int ch = s_rinfo.channels ? s_rinfo.channels : 2;
        for (int i = 0; i < n; i++) {
            mono[i] = ch == 2 ? (int16_t)(((int32_t)pcm[2 * i] + pcm[2 * i + 1]) / 2) : pcm[i];
        }
        if (dev) {
            SDL_QueueAudio(dev, mono, (Uint32)n * 2);
        } else if (mute) {
            usleep((useconds_t)((uint64_t)n * 1000000 / rate));   /* keep real time */
        }
        char title[128];
        uint32_t gen = aos_radio_title_at_read(title, sizeof(title));
        if (gen != seen_gen) {
            seen_gen = gen;
            printf("[hal] radio: title \"%s\"\n", title);
            radio_set_heard(title);
        }
    }
    aos_audio_close(dec);
    if (dev) SDL_CloseAudioDevice(dev);
    aos_radio_stop();
    free(pcm);
    free(mono);
    s_rstate = AOS_PLAYER_STOPPED;
    return NULL;
}

static void radio_stop_thread(void)
{
    if (s_rthread_on) {
        s_rstop = true;
        pthread_join(s_rthread, NULL);
        s_rthread_on = false;
    }
    s_rstate = AOS_PLAYER_STOPPED;
}

bool aos_hal_radio_play(const aos_radio_station_t *list, int count, int index)
{
    if (!list || count <= 0 || index < 0 || index >= count || !list[index].url[0]) {
        return false;
    }
    if (count > AOS_RADIO_MAX_STATIONS) {
        count = AOS_RADIO_MAX_STATIONS;
        if (index >= count) {
            return false;
        }
    }
    aos_http_stream_init();
    radio_stop_thread();
    s_player_state = AOS_PLAYER_STOPPED;
    if (list != s_rlist) {
        memcpy(s_rlist, list, (size_t)count * sizeof(aos_radio_station_t));
    }
    for (int i = 0; i < count; i++) {
        s_rlist[i].name[sizeof(s_rlist[i].name) - 1] = '\0';
        s_rlist[i].url[sizeof(s_rlist[i].url) - 1] = '\0';
    }
    s_rcount = count;
    s_rindex = index;
    s_rmode = true;
    s_rstop = false;
    s_rskip = 0;
    s_rstate = AOS_PLAYER_PLAYING;
    if (pthread_create(&s_rthread, NULL, radio_thread, NULL) != 0) {
        s_rstate = AOS_PLAYER_STOPPED;
        return false;
    }
    s_rthread_on = true;
    return true;
}

bool aos_hal_radio_active(void)
{
    return s_rmode && s_rstate != AOS_PLAYER_STOPPED;
}

bool aos_hal_radio_status(aos_radio_status_t *out)
{
    if (!out) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->index = -1;
    if (!s_rmode) {
        return true;
    }
    aos_radio_fill_status(out);
    if (s_rstate == AOS_PLAYER_STOPPED && out->state != AOS_RADIO_FAILED) {
        out->state = AOS_RADIO_OFF;
    }
    out->index = s_rindex;
    out->count = s_rcount;
    memcpy(out->station, s_rlist[s_rindex].name, sizeof(out->station));
    memcpy(out->url, s_rlist[s_rindex].url, sizeof(out->url));
    pthread_mutex_lock(&s_rmux);
    memcpy(out->title, s_rheard, sizeof(out->title));
    out->title_gen   = s_rheard_gen;
    snprintf(out->codec, sizeof(out->codec), "%s", s_rinfo.codec);
    out->sample_rate = s_rinfo.sample_rate;
    out->channels    = s_rinfo.channels;
    if (!out->kbps) {
        out->kbps = s_rinfo.kbps;
    }
    pthread_mutex_unlock(&s_rmux);
    if (s_rstate != AOS_PLAYER_STOPPED) {
        out->buffer_ms += s_rpcm_ms;
        out->listening_s = (uint32_t)((aos_hal_uptime_ms() - s_rstarted_ms) / 1000);
    }
    return true;
}

static bool radio_info(aos_player_info_t *out)
{
    memset(out, 0, sizeof(*out));
    out->state = s_rstate;
    pthread_mutex_lock(&s_rmux);
    snprintf(out->path, sizeof(out->path), "%s", s_rlist[s_rindex].url);
    snprintf(out->title, sizeof(out->title), "%s", s_rtitle);
    snprintf(out->artist, sizeof(out->artist), "%s", s_rartist);
    snprintf(out->album, sizeof(out->album), "%s", s_rlist[s_rindex].name);
    out->format      = s_rinfo.format == AOS_AUDIO_AAC
                       ? (!strcmp(s_rinfo.codec, "HE-AACv2") ? "HE-AACv2"
                          : !strcmp(s_rinfo.codec, "HE-AAC") ? "HE-AAC" : "AAC")
                       : s_rinfo.format == AOS_AUDIO_MP3 ? "MP3" : "";
    out->kbps        = s_rinfo.kbps;
    out->sample_rate = s_rinfo.sample_rate;
    out->channels    = s_rinfo.channels;
    pthread_mutex_unlock(&s_rmux);
    out->position_ms = s_rstate != AOS_PLAYER_STOPPED
                     ? (uint32_t)(aos_hal_uptime_ms() - s_rstarted_ms) : 0;
    out->index = s_rindex;
    out->count = s_rcount;
    out->live  = true;
    return true;
}

static bool player_open(const char *path)
{
    aos_audio_t *a = aos_audio_open(path, &s_player_info);
    if (!a) {
        printf("[hal] cannot play %s\n", path);
        return false;
    }
    aos_audio_close(a);
    snprintf(s_player_path, sizeof(s_player_path), "%s", path);

    /* same rule as the board: the tags, or "Artist - Title" in the name */
    const char *slash = strrchr(path, '/');
    char name[96];
    snprintf(name, sizeof(name), "%s", slash ? slash + 1 : path);
    char *dot = strrchr(name, '.');
    if (dot) {
        *dot = '\0';
    }
    const char *sep = strstr(name, " - ");
    const char *after = sep ? sep + 3 : name;
    while (*after == ' ') {
        after++;
    }
    snprintf(s_player_title, sizeof(s_player_title), "%s",
             s_player_info.title[0] ? s_player_info.title : after);
    if (s_player_info.artist[0]) {
        snprintf(s_player_artist, sizeof(s_player_artist), "%s", s_player_info.artist);
    } else if (sep) {
        snprintf(s_player_artist, sizeof(s_player_artist), "%.*s", (int)(sep - name), name);
    } else {
        s_player_artist[0] = '\0';
    }
    if (!s_player_info.duration_ms) {
        s_player_info.duration_ms = 180000;
    }
    s_player_pos_ms = 0;
    s_player_last_ms = aos_hal_uptime_ms();
    s_player_state = AOS_PLAYER_PLAYING;
    printf("[hal] playing %s (%u s)\n", path, (unsigned)(s_player_info.duration_ms / 1000));
    return true;
}

static void player_step_to(int step)
{
    int count = s_player_list.count;
    if (s_player_index < 0 || count == 0) {
        s_player_state = AOS_PLAYER_STOPPED;
        s_player_pos_ms = 0;
        return;
    }
    if (s_player_shuffle && count > 1) {
        int r = rand() % (count - 1);
        s_player_index = r >= s_player_index ? r + 1 : r;
    } else {
        s_player_index = ((s_player_index + step) % count + count) % count;
    }
    char path[480];
    snprintf(path, sizeof(path), "%s/%s", s_player_list.dir,
             aos_audio_list_name(&s_player_list, s_player_index));
    player_open(path);
}

static void player_advance(void)
{
    uint64_t now = aos_hal_uptime_ms();
    if (s_player_state == AOS_PLAYER_PLAYING) {
        s_player_pos_ms += (uint32_t)(now - s_player_last_ms);
        if (s_player_pos_ms >= s_player_info.duration_ms) {
            s_player_last_ms = now;
            player_step_to(1);
            return;
        }
    }
    s_player_last_ms = now;
}

bool aos_hal_player_play(const char *path)
{
    if (!path) {
        return false;
    }
    radio_stop_thread();
    s_rmode = false;
    s_player_index = -1;
    aos_audio_list_free(&s_player_list);
    return player_open(path);
}

bool aos_hal_player_play_folder(const char *path)
{
    const char *slash = path ? strrchr(path, '/') : NULL;
    if (!slash) {
        return false;
    }
    char dir[160];
    snprintf(dir, sizeof(dir), "%.*s", (int)(slash - path), path);
    radio_stop_thread();
    s_rmode = false;
    aos_audio_list_scan(&s_player_list, dir, 512);
    s_player_index = aos_audio_list_find(&s_player_list, slash + 1);
    return player_open(path);
}

void aos_hal_player_pause(void)
{
    if (s_rmode) {
        if (s_rstate == AOS_PLAYER_PLAYING) s_rstate = AOS_PLAYER_PAUSED;
        return;
    }
    player_advance();
    player_remember();
    if (s_player_state == AOS_PLAYER_PLAYING) {
        s_player_state = AOS_PLAYER_PAUSED;
    }
}

void aos_hal_player_resume(void)
{
    if (s_rmode) {
        if (s_rstate == AOS_PLAYER_PAUSED) s_rstate = AOS_PLAYER_PLAYING;
        return;
    }
    s_player_last_ms = aos_hal_uptime_ms();
    if (s_player_state == AOS_PLAYER_PAUSED) {
        s_player_state = AOS_PLAYER_PLAYING;
    }
}

void aos_hal_player_stop(void)
{
    if (s_rmode) {
        radio_stop_thread();
        return;
    }
    player_advance();
    player_remember();
    s_player_state = AOS_PLAYER_STOPPED;
    s_player_pos_ms = 0;
}

void aos_hal_player_next(void)
{
    if (s_rmode) {
        if (s_rstate == AOS_PLAYER_STOPPED) {
            aos_hal_radio_play(s_rlist, s_rcount, radio_next_index(s_rindex, 1));
        } else {
            s_rskip = 1;
            s_rstate = AOS_PLAYER_PLAYING;
        }
        return;
    }
    if (s_player_state != AOS_PLAYER_STOPPED) {
        player_step_to(1);
    }
}

void aos_hal_player_prev(void)
{
    if (s_rmode) {
        if (s_rstate == AOS_PLAYER_STOPPED) {
            aos_hal_radio_play(s_rlist, s_rcount, radio_next_index(s_rindex, -1));
        } else {
            s_rskip = -1;
            s_rstate = AOS_PLAYER_PLAYING;
        }
        return;
    }
    player_advance();
    if (s_player_state == AOS_PLAYER_STOPPED) {
        return;
    }
    if (s_player_pos_ms > 3000 || s_player_index < 0) {
        s_player_pos_ms = 0;
    } else {
        player_step_to(-1);
    }
}

void aos_hal_player_seek(uint32_t ms)
{
    player_advance();
    s_player_pos_ms = ms < s_player_info.duration_ms ? ms : s_player_info.duration_ms;
}

void aos_hal_player_set_shuffle(bool on)
{
    s_player_shuffle = on;
}

bool aos_hal_player_status(aos_player_status_t *out)
{
    if (!out) {
        return false;
    }
    if (s_rmode) {
        aos_player_info_t in;
        radio_info(&in);
        memset(out, 0, sizeof(*out));
        out->state = in.state;
        out->position_s = in.position_ms / 1000;
        out->sample_rate = in.sample_rate;
        out->channels = in.channels;
        snprintf(out->path, sizeof(out->path), "%s", in.path);
        snprintf(out->title, sizeof(out->title), "%s", in.title[0] ? in.title : in.album);
        return true;
    }
    player_advance();

    out->state       = s_player_state;
    out->duration_s  = s_player_info.duration_ms / 1000;
    out->position_s  = s_player_pos_ms / 1000;
    out->sample_rate = s_player_info.sample_rate;
    out->channels    = s_player_info.channels;
    snprintf(out->path, sizeof(out->path), "%s", s_player_path);
    snprintf(out->title, sizeof(out->title), "%s", s_player_title);
    return true;
}

bool aos_hal_player_info(aos_player_info_t *out)
{
    if (!out) {
        return false;
    }
    if (s_rmode) {
        return radio_info(out);
    }
    player_advance();
    memset(out, 0, sizeof(*out));
    out->state       = s_player_state;
    snprintf(out->path, sizeof(out->path), "%s", s_player_path);
    snprintf(out->title, sizeof(out->title), "%s", s_player_title);
    snprintf(out->artist, sizeof(out->artist), "%s", s_player_artist);
    snprintf(out->album, sizeof(out->album), "%s", s_player_info.album);
    out->format      = s_player_info.format == AOS_AUDIO_MP3 ? "MP3"
                     : (s_player_info.format == AOS_AUDIO_WAV ? "WAV" : "");
    out->kbps        = s_player_info.kbps;
    out->vbr         = s_player_info.vbr;
    out->sample_rate = s_player_info.sample_rate;
    out->channels    = s_player_info.channels;
    out->duration_ms = s_player_info.duration_ms;
    out->position_ms = s_player_state != AOS_PLAYER_STOPPED ? s_player_pos_ms : 0;
    out->index       = s_player_index;
    out->count       = s_player_index >= 0 ? s_player_list.count : 0;
    out->shuffle     = s_player_shuffle;
    out->has_cover   = s_player_info.cover_offset != 0;
    out->cover_offset = s_player_info.cover_offset;
    out->cover_size  = s_player_info.cover_size;
    return true;
}

/* Remembered in the simulator's prefs file on each track and on pause, which
 * is enough to design the "go on" row. */
static void player_remember(void)
{
    if (s_player_index >= 0 && s_player_state != AOS_PLAYER_STOPPED) {
        aos_hal_pref_set_str("mus_path", s_player_path);
        aos_hal_pref_set_i32("mus_pos", (int32_t)s_player_pos_ms);
    }
}

bool aos_hal_player_last(char *path, size_t len, uint32_t *position_ms)
{
    int32_t pos = 0;
    if (!path || len == 0 || !aos_hal_pref_get_str("mus_path", path, len) || !path[0]) {
        return false;
    }
    FILE *f = fopen(path, "rb");
    if (!f) {
        return false;
    }
    fclose(f);
    aos_hal_pref_get_i32("mus_pos", &pos);
    if (position_ms) {
        *position_ms = pos > 0 ? (uint32_t)pos : 0;
    }
    return true;
}

bool aos_hal_player_resume_last(void)
{
    char path[256];
    uint32_t pos = 0;
    if (!aos_hal_player_last(path, sizeof(path), &pos) || !aos_hal_player_play_folder(path)) {
        return false;
    }
    aos_hal_player_seek(pos);
    return true;
}

static bool s_player_mix;

bool aos_hal_player_mix(void)
{
    return s_player_mix;
}

void aos_hal_player_set_mix(bool on)
{
    s_player_mix = on;
    aos_hal_pref_set_i32("mus_mix", on ? 1 : 0);
}

void aos_hal_audio_foreground(const char *app_id)
{
    (void)app_id;
}

bool aos_hal_player_stats(aos_player_stats_t *out)
{
    if (!out) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    return true;
}

bool aos_hal_play_file(const char *path)
{
    return aos_hal_player_play(path);
}

void aos_hal_audio_stop(void) { aos_hal_player_stop(); }
bool aos_hal_audio_is_playing(void) { return s_player_state == AOS_PLAYER_PLAYING; }

/* --------------------------------------------------------------------------
 * Simulated remote control: an imaginary phone with a list of tracks.
 * -------------------------------------------------------------------------- */
static bool s_media_enabled = true;
static bool s_media_playing = true;
static int  s_media_track;
static uint64_t s_media_started_ms;

static const struct { const char *title, *artist, *album; uint32_t len; } MEDIA[] = {
    { "Lullaby",          "The Simulated", "Test Runs", 214 },
    { "Second Track",     "The Simulated", "Test Runs", 187 },
    { "Instrumental",     "Another Band",  "Live",      301 },
};
#define MEDIA_COUNT ((int)(sizeof(MEDIA) / sizeof(MEDIA[0])))

void aos_hal_media_enable(bool enable)
{
    s_media_enabled = enable;
    printf("[hal] media control %s\n", enable ? "on" : "off");
}

bool aos_hal_media_enabled(void)
{
    return s_media_enabled;
}

aos_media_link_t aos_hal_media_link(void)
{
    if (!s_media_enabled) {
        return AOS_MEDIA_OFF;
    }
    /* for the first 4 seconds it pretends to be advertising */
    return aos_hal_uptime_ms() < 4000 ? AOS_MEDIA_ADVERTISING : AOS_MEDIA_CONNECTED;
}

const char *aos_hal_media_peer(void)
{
    return aos_hal_media_link() == AOS_MEDIA_CONNECTED ? "simulated iPhone" : "";
}

const char *aos_hal_media_player(void)
{
    return aos_hal_media_link() == AOS_MEDIA_CONNECTED ? "Music" : "";
}

bool aos_hal_media_info(aos_media_info_t *out)
{
    if (!out || aos_hal_media_link() != AOS_MEDIA_CONNECTED) {
        return false;
    }
    snprintf(out->title, sizeof(out->title), "%s", MEDIA[s_media_track].title);
    snprintf(out->artist, sizeof(out->artist), "%s", MEDIA[s_media_track].artist);
    snprintf(out->album, sizeof(out->album), "%s", MEDIA[s_media_track].album);
    out->playing      = s_media_playing;
    out->has_metadata = true;
    out->duration_s   = MEDIA[s_media_track].len;
    out->position_s   = s_media_playing
                      ? (uint32_t)((aos_hal_uptime_ms() - s_media_started_ms) / 1000) %
                        MEDIA[s_media_track].len
                      : 0;
    return true;
}

bool aos_hal_media_command(aos_media_cmd_t cmd)
{
    if (aos_hal_media_link() != AOS_MEDIA_CONNECTED) {
        return false;
    }
    switch (cmd) {
    case AOS_MEDIA_PLAY_PAUSE:
        s_media_playing = !s_media_playing;
        s_media_started_ms = aos_hal_uptime_ms();
        break;
    case AOS_MEDIA_NEXT:
        s_media_track = (s_media_track + 1) % MEDIA_COUNT;
        s_media_started_ms = aos_hal_uptime_ms();
        break;
    case AOS_MEDIA_PREV:
        s_media_track = (s_media_track + MEDIA_COUNT - 1) % MEDIA_COUNT;
        s_media_started_ms = aos_hal_uptime_ms();
        break;
    case AOS_MEDIA_VOL_UP:
        aos_hal_volume_set(aos_hal_volume_get() + 5);
        break;
    case AOS_MEDIA_VOL_DOWN:
        aos_hal_volume_set(aos_hal_volume_get() - 5);
        break;
    }
    printf("[hal] media command %d\n", (int)cmd);
    return true;
}

/* --------------------------------------------------------------------------
 * Imaginary phone: bluetooth link and notifications
 *
 * Just like the media control above, but with two more things that have to be
 * rehearsable without the iPhone: pairing with a code, and the flood of
 * notifications iOS dumps on connecting.
 *
 * The test texts deliberately carry emoji, typographic quotes and em dashes.
 * The watch's fonts are Latin-1 plus 61 symbols, and when a glyph is missing
 * LVGL draws NOTHING -not even a little box-, so without these texts phase
 * F2's UTF-8 sanitiser would be written blind and the defect would only turn
 * up with the real phone.
 * -------------------------------------------------------------------------- */

static bool     s_bt_pairing;
static uint32_t s_bt_pair_code;
static uint64_t s_bt_pair_ms;
static uint64_t s_bt_on_ms;
static uint32_t s_bt_next_uid = 1;

static const struct {
    aos_notif_category_t cat;
    const char *app, *title, *msg;
    bool silent, can_act;
} FALSAS[] = {
    { AOS_NOTIF_SOCIAL, "WhatsApp", "Mariana",
      "Shall we go and eat something? \xF0\x9F\x8D\x95 See you at nine",
      false, false },
    { AOS_NOTIF_CALL_INCOMING, "Phone", "Dad",
      "Incoming call", false, true },
    { AOS_NOTIF_EMAIL, "Mail", "Billing \xE2\x80\x94 Payment due",
      "Your monthly invoice is due on the 15th. \xE2\x80\x9C" "Do not reply "
      "to this email\xE2\x80\x9D, it says at the bottom, as always.", false, true },
    { AOS_NOTIF_SCHEDULE, "Calendar", "Meeting in 15 minutes",
      "Firmware review \xE2\x80\x93 small room", false, false },
    { AOS_NOTIF_NEWS, "News", "Breaking",
      "A piece of news you probably did not want, to test the filter by "
      "category.", false, false },
    { AOS_NOTIF_SOCIAL, "Instagram", "you were tagged",
      "\xF0\x9F\x93\xB8 someone tagged you in a photo", true, false },
    { AOS_NOTIF_CALL_MISSED, "Phone", "Missed call",
      "Mariana \xC2\xB7 2 minutes ago", false, false },
    { AOS_NOTIF_OTHER, "System", "A fairly long title, to see how the "
      "full screen behaves",
      "And a message longer still, with several sentences, to verify that the "
      "text is cut where it has to be cut and does not spill outside the 368 "
      "pixels of width this screen has. It has to fit, or be clipped "
      "gracefully, not overflow.", false, false },
};
#define FALSAS_COUNT ((int)(sizeof(FALSAS) / sizeof(FALSAS[0])))

static void empujar_falsa(int i, bool pre_existing)
{
    i %= FALSAS_COUNT;

    aos_notif_t n;
    memset(&n, 0, sizeof(n));
    n.uid          = s_bt_next_uid++;
    n.category     = FALSAS[i].cat;
    n.when         = time(NULL);
    n.silent       = FALSAS[i].silent;
    /* Like the real iPhone: the incoming call offers both actions -answering
     * starts the call on the phone, rejecting hangs it up- and a messaging
     * notification offers only the negative one. */
    n.can_negative = FALSAS[i].can_act;
    n.can_positive = FALSAS[i].can_act &&
                     FALSAS[i].cat == AOS_NOTIF_CALL_INCOMING;
    n.pre_existing = pre_existing;
    snprintf(n.app,     sizeof(n.app),     "%s", FALSAS[i].app);
    snprintf(n.title,   sizeof(n.title),   "%s", FALSAS[i].title);
    snprintf(n.message, sizeof(n.message), "%s", FALSAS[i].msg);

    bool acepto = aos_notif_push(&n);
    printf("[hal] notification #%u %s: %s / %s%s\n",
           (unsigned)n.uid,
           acepto ? (n.pre_existing ? "stored (was already there)" : "accepted")
                  : "DROPPED by the filter",
           n.app, n.title, n.silent ? "  (silent)" : "");
}

/* Called by the simulator's 'n' key. */
void aos_hal_sim_notificacion(void)
{
    static int i;
    if (aos_hal_bt_state() != AOS_BT_CONNECTED) {
        printf("[hal] no phone connected: the notification does not arrive\n");
        return;
    }
    empujar_falsa(i++, false);
}

/* Key 'r': five messages in a row from the same person, which is what WhatsApp
 * really does. Without this, the grouping is written blind. */
void aos_hal_sim_rafaga(void)
{
    if (aos_hal_bt_state() != AOS_BT_CONNECTED) {
        printf("[hal] no phone connected\n");
        return;
    }
    for (int k = 0; k < 5; k++) {
        empujar_falsa(0, false);
    }
}

/* And this one, key 'N': the flood of those already on the phone. */
void aos_hal_sim_notificaciones_previas(void)
{
    if (aos_hal_bt_state() != AOS_BT_CONNECTED) {
        printf("[hal] no phone connected\n");
        return;
    }
    printf("[hal] the phone dumps what it already had pending\n");
    for (int i = 0; i < 4; i++) {
        empujar_falsa(i, true);
    }
}

void aos_hal_bt_enable(bool on)
{
    if (s_bt_enabled == on) {
        return;
    }
    s_bt_enabled = on;
    s_bt_on_ms   = aos_hal_uptime_ms();
    s_bt_pairing = false;
    s_bt_pair_code = 0;
    if (!on) {
        aos_notif_reset_pending();
    }
    aos_hal_pref_set_i32("bt_on", on ? 1 : 0);
    printf("[hal] bluetooth %s\n", on ? "on" : "off");
}

bool aos_hal_bt_enabled(void)
{
    return s_bt_enabled;
}

aos_bt_state_t aos_hal_bt_state(void)
{
    if (!s_bt_enabled) {
        return AOS_BT_OFF;
    }
    if (s_bt_pairing) {
        return AOS_BT_PAIRING;
    }
    if (!s_bt_bonded) {
        return AOS_BT_ADVERTISING;
    }
    /* With the keys stored, the phone takes a couple of seconds to appear.
     * That stretch of ADVERTISING exists so the half-lit icon can be seen in
     * the status bar. */
    return (aos_hal_uptime_ms() - s_bt_on_ms) < 2500 ? AOS_BT_ADVERTISING
                                                     : AOS_BT_CONNECTED;
}

const char *aos_hal_bt_peer(void)
{
    return aos_hal_bt_state() == AOS_BT_CONNECTED ? "simulated iPhone" : "";
}

bool aos_hal_bt_phone_battery(int *percent)
{
    if (aos_hal_bt_state() != AOS_BT_CONNECTED) {
        return false;
    }
    /* Drops one per cent a minute and starts over, so the number can be seen
     * changing without waiting an afternoon. */
    if (percent) {
        *percent = 100 - (int)((aos_hal_uptime_ms() / 60000) % 70);
    }
    return true;
}

bool aos_hal_bt_bonded(void)
{
    return s_bt_bonded;
}

void aos_hal_bt_forget(void)
{
    s_bt_bonded  = false;
    s_bt_pairing = false;
    s_bt_pair_code = 0;
    s_bt_on_ms = aos_hal_uptime_ms();
    aos_hal_pref_set_i32("bt_bond", 0);
    aos_notif_reset_pending();
    printf("[hal] phone forgotten\n");
}

void aos_hal_bt_pair_begin(void)
{
    if (!s_bt_enabled) {
        aos_hal_bt_enable(true);
    }
    s_bt_pairing   = true;
    s_bt_pair_code = 0;
    s_bt_pair_ms   = aos_hal_uptime_ms();
    printf("[hal] waiting for the phone to ask to pair...\n");
}

uint32_t aos_hal_bt_pair_code(void)
{
    if (!s_bt_pairing) {
        return 0;
    }
    /* A second and a half so the "look for AmoledOS on the phone" can be
     * seen. */
    if (!s_bt_pair_code && aos_hal_uptime_ms() - s_bt_pair_ms > 1500) {
        s_bt_pair_code = 100000 + (uint32_t)(aos_hal_uptime_ms() % 900000);
        printf("[hal] the phone shows the code %06u\n",
               (unsigned)s_bt_pair_code);
    }
    return s_bt_pair_code;
}

void aos_hal_bt_pair_confirm(bool accept)
{
    s_bt_pairing   = false;
    s_bt_pair_code = 0;
    if (!accept) {
        printf("[hal] pairing rejected\n");
        return;
    }
    s_bt_bonded = true;
    s_bt_on_ms  = aos_hal_uptime_ms();
    aos_hal_pref_set_i32("bt_bond", 1);
    printf("[hal] paired with the phone\n");
}

void aos_hal_bt_pair_cancel(void)
{
    aos_hal_bt_pair_confirm(false);
}

bool aos_hal_notif_action(uint32_t uid, bool positive)
{
    printf("[hal] %s action on notification #%u\n",
           positive ? "positive (answer / accept)" : "negative (hang up / dismiss)",
           (unsigned)uid);
    aos_notif_push_removed(uid);
    return true;
}

/* --------------------------------------------------------------------------
 * Simulated recorder
 *
 * There is no microphone, but there is a file: the simulator synthesises fake
 * speech (low-pitched syllables with noise on top, separated by silences) and
 * writes it as a 16-bit PCM WAV identical to the one that will come off the
 * board. That way the list, the duration, the waveform and the deletion are
 * really tested, with files that exist and can be opened in any player.
 *
 * The audio is generated when somebody asks: every call to status/peaks
 * advances the recording up to wall-clock time, synthesising whatever blocks
 * are missing. It is the same trick the simulated player uses.
 * -------------------------------------------------------------------------- */

typedef struct __attribute__((packed)) {
    char     riff[4];
    uint32_t riff_size;
    char     wave[4];
    char     fmt_id[4];
    uint32_t fmt_size;
    uint16_t format;
    uint16_t channels;
    uint32_t sample_rate;
    uint32_t byte_rate;
    uint16_t block_align;
    uint16_t bits;
    char     data_id[4];
    uint32_t data_size;
} sim_wav_header_t;

#define SIM_REC_RING    256

/* Just as on the board: ONE capture with two consumers, the recorder and the
 * raw microphone. Here the capture is not a task but a lazy generator —
 * mic_advance() manufactures the blocks corresponding to the elapsed time each
 * time somebody asks something — but the shape the app sees is the same. */

static aos_rec_state_t s_rec_state;
static char      s_rec_path[160];
static FILE     *s_rec_file;
static uint32_t  s_rec_rate = AOS_REC_RATE_HZ;
static uint32_t  s_rec_bytes;
static uint32_t  s_rec_flushed;
static uint64_t  s_rec_last_ms;

static uint8_t   s_rec_ring[SIM_REC_RING];
static uint32_t  s_rec_ring_w;
static uint32_t  s_rec_ring_r;

static bool      s_mic_open;
static uint32_t  s_mic_rate = AOS_MIC_RATE_HZ;
static int       s_mic_level;
static int       s_mic_peak;
static int       s_mic_gain_db = 30;

static int16_t  *s_pcm_ring;
static uint32_t  s_pcm_len;
static uint32_t  s_pcm_w;
static uint32_t  s_pcm_r;
static uint32_t  s_pcm_dropped;

/* state of the synthesiser */
static float     s_syn_env;
static float     s_syn_target;
static int       s_syn_left;
static float     s_syn_phase;

static int rec_level(void) { return s_mic_level; }

static void rec_header_write(FILE *file, uint32_t rate, uint32_t data_bytes)
{
    sim_wav_header_t header = {
        .riff = {'R','I','F','F'}, .riff_size = 36 + data_bytes,
        .wave = {'W','A','V','E'},
        .fmt_id = {'f','m','t',' '}, .fmt_size = 16,
        .format = 1, .channels = 1, .sample_rate = rate,
        .byte_rate = rate * 2, .block_align = 2, .bits = 16,
        .data_id = {'d','a','t','a'}, .data_size = data_bytes,
    };
    fseek(file, 0, SEEK_SET);
    fwrite(&header, sizeof(header), 1, file);
}

/* Same scale as on the board: the VU goes in dB, not in linear. A normal voice
 * peaks at ~4000 of 32768, which in linear would be 12 out of 100 and the
 * waveform would never leave the baseline. -48 dBFS..0 dBFS mapped to
 * 0..100. */
static int rec_level_from_peak(int32_t peak)
{
    if (peak < 16) {
        return 0;
    }
    float db = 20.0f * log10f((float)peak / 32768.0f);
    if (db < -48.0f) {
        return 0;
    }
    int level = (int)((db + 48.0f) * (100.0f / 48.0f) + 0.5f);
    return level > 100 ? 100 : level;
}

/* Synthesises a block of 1/AOS_REC_PEAK_HZ seconds into 'buffer' and returns
 * its raw peak. It writes neither to the file nor to any ring: that is
 * mic_advance()'s job, which is the one that knows who is listening.
 *
 * By default it imitates speech (syllables with pauses). With MIC_TONE=440 it
 * generates a tone with two harmonics, which is what is needed to test a tuner
 * against a known value without whistling at the Mac. */
static int mic_synth_block(int16_t *buffer, int samples)
{
    static float tone_hz = -1.0f;
    if (tone_hz < 0.0f) {
        const char *env = getenv("MIC_TONE");
        tone_hz = env ? (float)atof(env) : 0.0f;
        if (tone_hz > 0.0f) {
            printf("[hal] synthetic microphone: %.1f Hz tone\n", tone_hz);
        }
    }

    int peak = 0;

    if (tone_hz > 0.0f) {
        for (int i = 0; i < samples; i++) {
            s_syn_phase += 2.0f * (float)M_PI * tone_hz / (float)s_mic_rate;
            float value = 0.70f * sinf(s_syn_phase)
                        + 0.20f * sinf(2.0f * s_syn_phase)
                        + 0.10f * sinf(3.0f * s_syn_phase);
            /* a little noise, so the detection does not have it too easy */
            value += ((float)(rand() % 200) - 100.0f) / 4000.0f;
            int32_t sample = (int32_t)(value * 9000.0f);
            if (sample > 32767)  sample = 32767;
            if (sample < -32768) sample = -32768;
            buffer[i] = (int16_t)sample;
            int32_t magnitude = sample < 0 ? -sample : sample;
            if (magnitude > peak) {
                peak = (int)magnitude;
            }
        }
        return peak;
    }

    if (s_syn_left <= 0) {
        if (s_syn_target > 0.2f) {              /* was talking: fall silent */
            s_syn_left   = 2 + rand() % 5;
            s_syn_target = 0.02f + (float)(rand() % 60) / 1000.0f;
        } else {                                /* start another syllable */
            s_syn_left   = 3 + rand() % 6;
            s_syn_target = 0.35f + (float)(rand() % 60) / 100.0f;
        }
    }
    s_syn_left--;
    s_syn_env += (s_syn_target - s_syn_env) * 0.45f;

    const float freq = 130.0f + (float)(rand() % 40);
    for (int i = 0; i < samples; i++) {
        s_syn_phase += 2.0f * (float)M_PI * freq / (float)s_mic_rate;
        float noise = ((float)(rand() % 2000) - 1000.0f) / 1000.0f;
        float value = s_syn_env * (0.65f * sinf(s_syn_phase) + 0.35f * noise);
        int32_t sample = (int32_t)(value * 26000.0f);
        if (sample > 32767)  sample = 32767;
        if (sample < -32768) sample = -32768;
        buffer[i] = (int16_t)sample;
        int32_t magnitude = sample < 0 ? -sample : sample;
        if (magnitude > peak) {
            peak = (int)magnitude;
        }
    }
    return peak;
}

static void pcm_push(const int16_t *samples, int count)
{
    if (!s_pcm_ring || !s_pcm_len) {
        return;
    }
    for (int i = 0; i < count; i++) {
        s_pcm_ring[(s_pcm_w + (uint32_t)i) % s_pcm_len] = samples[i];
    }
    s_pcm_w += (uint32_t)count;
}

/* Brings the capture up to date: manufactures the blocks corresponding to the
 * elapsed time and hands them out to whoever is listening. Called from every
 * entry point of the API, which is what saves the simulator from needing a
 * thread. */
static void mic_advance(void)
{
    bool recording = (s_rec_state == AOS_REC_RECORDING);
    if (!recording && !s_mic_open) {
        s_rec_last_ms = aos_hal_uptime_ms();
        s_mic_level   = 0;
        s_mic_peak    = 0;
        return;
    }

    const int      samples  = (int)(s_mic_rate / AOS_REC_PEAK_HZ);
    const uint32_t block_ms = 1000 / AOS_REC_PEAK_HZ;
    int16_t buffer[4096];
    if (samples > (int)(sizeof(buffer) / sizeof(buffer[0]))) {
        return;
    }

    uint64_t now = aos_hal_uptime_ms();
    bool wrote = false;

    while (now - s_rec_last_ms >= block_ms) {
        s_rec_last_ms += block_ms;

        int peak = mic_synth_block(buffer, samples);
        s_mic_peak  = peak;
        s_mic_level = rec_level_from_peak(peak);

        s_rec_ring[s_rec_ring_w % SIM_REC_RING] = (uint8_t)s_mic_level;
        s_rec_ring_w++;

        if (s_mic_open) {
            pcm_push(buffer, samples);
        }
        if (recording && s_rec_file) {
            fwrite(buffer, sizeof(int16_t), (size_t)samples, s_rec_file);
            s_rec_bytes += (uint32_t)samples * (uint32_t)sizeof(int16_t);
            wrote = true;
        }
    }

    /* Just as on the board: the header is rewritten now and then so an abrupt
     * cut does not leave a WAV claiming to have zero audio. */
    if (wrote && s_rec_file && s_rec_bytes - s_rec_flushed >= s_rec_rate * 4) {
        s_rec_flushed = s_rec_bytes;
        rec_header_write(s_rec_file, s_rec_rate, s_rec_bytes);
        fseek(s_rec_file, 0, SEEK_END);
        fflush(s_rec_file);
    }
}

bool aos_hal_rec_start(const char *path, uint32_t sample_rate)
{
    if (!path || s_rec_state != AOS_REC_IDLE) {
        return false;
    }

    s_rec_file = fopen(path, "wb");
    if (!s_rec_file) {
        printf("[hal] could not create %s\n", path);
        return false;
    }

    snprintf(s_rec_path, sizeof(s_rec_path), "%s", path);
    /* If a capture is already running, the rate is its own: the same rule as
     * on the board, where the codec is already open and cannot be changed. */
    if (!s_mic_open) {
        s_mic_rate = sample_rate ? sample_rate : AOS_REC_RATE_HZ;
        s_rec_last_ms = aos_hal_uptime_ms();
    }
    s_rec_rate    = s_mic_rate;
    s_rec_bytes   = 0;
    s_rec_flushed = 0;
    s_rec_ring_w  = 0;
    s_rec_ring_r  = 0;
    s_syn_env     = 0.0f;
    s_syn_target  = 0.0f;
    s_syn_left    = 0;
    s_rec_state   = AOS_REC_RECORDING;

    rec_header_write(s_rec_file, s_rec_rate, 0);
    printf("[hal] recording into %s (%u Hz)\n", path, (unsigned)s_rec_rate);
    return true;
}

void aos_hal_rec_pause(void)
{
    mic_advance();
    if (s_rec_state == AOS_REC_RECORDING) {
        s_rec_state = AOS_REC_PAUSED;
    }
}

void aos_hal_rec_resume(void)
{
    if (s_rec_state == AOS_REC_PAUSED) {
        s_rec_last_ms = aos_hal_uptime_ms();
        s_rec_state   = AOS_REC_RECORDING;
    }
}

bool aos_hal_rec_stop(void)
{
    mic_advance();
    if (s_rec_file) {
        rec_header_write(s_rec_file, s_rec_rate, s_rec_bytes);
        fclose(s_rec_file);
        s_rec_file = NULL;
        printf("[hal] recording closed: %s (%u bytes)\n",
               s_rec_path, (unsigned)s_rec_bytes);
    }
    s_rec_state = AOS_REC_IDLE;
    return s_rec_bytes > 0;
}

bool aos_hal_rec_status(aos_rec_status_t *out)
{
    if (!out) {
        return false;
    }
    mic_advance();

    out->state       = s_rec_state;
    out->bytes       = s_rec_bytes;
    out->sample_rate = s_rec_rate;
    out->channels    = 1;
    out->level       = s_mic_level;
    out->elapsed_ms  = s_rec_rate
                     ? (uint32_t)((uint64_t)s_rec_bytes * 500 / s_rec_rate)
                     : 0;
    snprintf(out->path, sizeof(out->path), "%s", s_rec_path);
    return true;
}

int aos_hal_rec_peaks(uint8_t *out, int max)
{
    if (!out || max <= 0) {
        return 0;
    }
    mic_advance();

    uint32_t pending = s_rec_ring_w - s_rec_ring_r;
    if (pending > SIM_REC_RING) {
        s_rec_ring_r = s_rec_ring_w - SIM_REC_RING;
        pending = SIM_REC_RING;
    }
    if (pending > (uint32_t)max) {
        s_rec_ring_r = s_rec_ring_w - (uint32_t)max;
        pending = (uint32_t)max;
    }
    for (uint32_t i = 0; i < pending; i++) {
        out[i] = s_rec_ring[(s_rec_ring_r + i) % SIM_REC_RING];
    }
    s_rec_ring_r += pending;
    return (int)pending;
}

int  aos_hal_volume_get(void) { return s_volume; }
void aos_hal_volume_set(int percent) { s_volume = percent; }
int  aos_hal_mic_level(void) { mic_advance(); return rec_level(); }

/* -------------------------------------------------------------------------- */
/* Raw microphone                                                              */
/* -------------------------------------------------------------------------- */

bool aos_hal_mic_open(uint32_t sample_rate)
{
    if (s_mic_open) {
        return true;
    }
    uint32_t rate = (s_rec_state != AOS_REC_IDLE)
                  ? s_mic_rate
                  : (sample_rate ? sample_rate : AOS_MIC_RATE_HZ);

    if (!s_pcm_ring || s_pcm_len < rate) {
        int16_t *ring = malloc((size_t)rate * sizeof(int16_t));
        if (!ring) {
            return false;
        }
        free(s_pcm_ring);
        s_pcm_ring = ring;
        s_pcm_len  = rate;
    }

    s_pcm_w       = 0;
    s_pcm_r       = 0;
    s_pcm_dropped = 0;
    if (s_rec_state == AOS_REC_IDLE) {
        s_mic_rate    = rate;
        s_rec_last_ms = aos_hal_uptime_ms();
    }
    s_mic_open = true;
    printf("[hal] microphone open (%u Hz)\n", (unsigned)s_mic_rate);
    return true;
}

void aos_hal_mic_close(void)
{
    mic_advance();
    s_mic_open = false;
}

int aos_hal_mic_read(int16_t *out, int max)
{
    if (!out || max <= 0 || !s_pcm_ring || !s_pcm_len) {
        return 0;
    }
    mic_advance();

    uint32_t pending = s_pcm_w - s_pcm_r;
    if (pending > s_pcm_len) {
        s_pcm_dropped += pending - s_pcm_len;
        s_pcm_r = s_pcm_w - s_pcm_len;
        pending = s_pcm_len;
    }
    if (pending > (uint32_t)max) {
        pending = (uint32_t)max;
    }
    for (uint32_t i = 0; i < pending; i++) {
        out[i] = s_pcm_ring[(s_pcm_r + i) % s_pcm_len];
    }
    s_pcm_r += pending;
    return (int)pending;
}

int aos_hal_mic_available(void)
{
    if (!s_pcm_ring || !s_pcm_len) {
        return 0;
    }
    mic_advance();
    uint32_t pending = s_pcm_w - s_pcm_r;
    return (int)(pending > s_pcm_len ? s_pcm_len : pending);
}

bool aos_hal_mic_status(aos_mic_status_t *out)
{
    if (!out) {
        return false;
    }
    mic_advance();
    memset(out, 0, sizeof(*out));
    out->open        = s_mic_open || s_rec_state != AOS_REC_IDLE;
    out->sample_rate = s_mic_rate;
    out->gain_db     = s_mic_gain_db;
    out->level       = s_mic_level;
    out->peak        = s_mic_peak;
    out->dropped     = s_pcm_dropped;
    return true;
}

void aos_hal_mic_gain_set(int db)
{
    if (db < 0)  db = 0;
    if (db > 42) db = 42;
    s_mic_gain_db = (db + 3) / 6 * 6;
}

int aos_hal_mic_gain_get(void)
{
    return s_mic_gain_db;
}

/* -------------------------------------------------------------------------- */


/* -------------------------------------------------------------------------- */
/* Network survey (synthetic)                                                  */
/*                                                                             */
/* The simulator sweeps nothing for real: it invents a plausible survey and    */
/* writes the SAME NDJSON the board does, into sim_fs/redes. It is the same    */
/* pattern as rec_synth_block() for audio, and it serves the same purpose: to  */
/* design the app and the portal's /red page without depending on the hardware */
/* or on there being an interesting network around.                            */
/*                                                                             */
/* It advances by elapsed time each time somebody asks for the status, with no */
/* threads, just like the microphone capture.                                  */
/* -------------------------------------------------------------------------- */

#define SIM_WIFI_MS     1500
#define SIM_HOSTS_MS    4000
#define SIM_PORTS_MS    3000
#define SIM_MDNS_MS     2000

static const struct { const char *ssid; int rssi, canal; const char *cif; } SIM_REDES[] = {
    { "casa-fibra",      -42, 6,  "WPA2" },
    { "casa-fibra-5G",   -55, 44, "WPA2/WPA3" },
    { "Fibertel WiFi",   -71, 1,  "WPA2" },
    { "vecino_2.4",      -78, 11, "WPA2" },
    { "",                -80, 3,  "WPA2" },
    { "Invitados",       -66, 6,  "abierta" },
};
#define SIM_N_REDES ((int)(sizeof(SIM_REDES) / sizeof(SIM_REDES[0])))

/* Synthetic mDNS names, so the part of the page that shows them can be
 * designed without depending on there being an Apple TV switched on next to
 * you. */
static const struct { int ultimo; const char *nombre; const char *serv; int puerto; } SIM_NOMBRES[] = {
    {   1, "router",          "_http._tcp",     80 },
    {  17, "homeassistant",   "_http._tcp",     8123 },
    {  23, "nas",             "_smb._tcp",      445 },
    {  45, "HP LaserJet",     "_ipp._tcp",      631 },
    { 102, "camara-living",   "_rtsp._tcp",     554 },
};
#define SIM_N_NOMBRES ((int)(sizeof(SIM_NOMBRES) / sizeof(SIM_NOMBRES[0])))

static const struct { int ultimo; const char *mac; int ping; const char *puertos; } SIM_HOSTS[] = {
    {   1, "a4:2b:8c:11:02:5f", 1, "53,80,443"      },   /* the router   */
    {  17, "b8:27:eb:9a:44:01", 1, "22,80,1883,8123"},   /* Home Assistant*/
    {  23, "00:11:32:aa:bc:10", 1, "22,80,445,5000" },   /* NAS          */
    {  45, "3c:2e:ff:07:19:88", 0, "631,9100"       },   /* printer      */
    {  60, "f0:18:98:3d:20:71", 1, ""               },   /* phone        */
    { 102, "dc:a6:32:0e:55:c3", 0, "554,80"         },   /* camera       */
    { 133, "8c:85:90:12:76:aa", 1, ""               },   /* laptop       */
};
#define SIM_N_HOSTS ((int)(sizeof(SIM_HOSTS) / sizeof(SIM_HOSTS[0])))

static aos_scan_phase_t s_scan_phase;
static uint32_t s_scan_flags;
static uint64_t s_scan_inicio;
static char     s_scan_path[160];
static FILE    *s_scan_file;
static int      s_scan_wifi, s_scan_hosts, s_scan_ports;
static int      s_scan_done, s_scan_total;
static int      s_scan_escritos_wifi, s_scan_escritos_host, s_scan_escritos_port;
static int      s_scan_escritos_nombre;
static bool     s_scan_fin_escrito;

static void scan_advance(void)
{
    if (s_scan_phase == AOS_SCAN_IDLE || s_scan_phase == AOS_SCAN_DONE ||
        s_scan_phase == AOS_SCAN_FAILED) {
        return;
    }

    uint64_t t = aos_hal_uptime_ms() - s_scan_inicio;
    uint64_t fin_wifi  = (s_scan_flags & AOS_SCAN_WIFI)  ? SIM_WIFI_MS : 0;
    uint64_t fin_hosts = fin_wifi + ((s_scan_flags & AOS_SCAN_HOSTS) ? SIM_HOSTS_MS : 0);
    uint64_t fin_ports = fin_hosts + ((s_scan_flags & AOS_SCAN_PORTS) ? SIM_PORTS_MS : 0);
    uint64_t fin_mdns  = fin_ports + ((s_scan_flags & AOS_SCAN_MDNS) ? SIM_MDNS_MS : 0);

    if (t < fin_wifi) {
        s_scan_phase = AOS_SCAN_PH_WIFI;
        s_scan_total = SIM_N_REDES;
        s_scan_done  = (int)(t * SIM_N_REDES / (fin_wifi ? fin_wifi : 1));
    } else if (t < fin_hosts) {
        s_scan_phase = AOS_SCAN_PH_HOSTS;
        s_scan_total = 254;
        s_scan_done  = (int)((t - fin_wifi) * 254 / SIM_HOSTS_MS);
    } else if (t < fin_ports) {
        s_scan_phase = AOS_SCAN_PH_PORTS;
        s_scan_total = SIM_N_HOSTS * 18;
        s_scan_done  = (int)((t - fin_hosts) * s_scan_total / SIM_PORTS_MS);
    } else if (t < fin_mdns) {
        s_scan_phase = AOS_SCAN_PH_MDNS;
        s_scan_total = SIM_N_NOMBRES;
        s_scan_done  = (int)((t - fin_ports) * SIM_N_NOMBRES / SIM_MDNS_MS);
    } else {
        s_scan_phase = AOS_SCAN_DONE;
        s_scan_done  = s_scan_total;
    }

    /* Writing down what "is being found" as it goes, just like the board. */
    while ((s_scan_flags & AOS_SCAN_WIFI) && s_scan_escritos_wifi < SIM_N_REDES &&
           (t * SIM_N_REDES / (fin_wifi ? fin_wifi : 1)) > (uint64_t)s_scan_escritos_wifi) {
        int i = s_scan_escritos_wifi++;
        if (s_scan_file) {
            fprintf(s_scan_file,
                    "{\"t\":\"wifi\",\"ssid\":\"%s\",\"bssid\":\"02:00:%02x:%02x:%02x:%02x\","
                    "\"rssi\":%d,\"canal\":%d,\"cifrado\":\"%s\",\"oculta\":%s}\n",
                    SIM_REDES[i].ssid, i, i * 7 + 3, i * 13 + 9, i * 31 + 5,
                    SIM_REDES[i].rssi, SIM_REDES[i].canal, SIM_REDES[i].cif,
                    SIM_REDES[i].ssid[0] ? "false" : "true");
            fflush(s_scan_file);
        }
        s_scan_wifi = s_scan_escritos_wifi;
    }

    if (t >= fin_wifi && (s_scan_flags & AOS_SCAN_HOSTS)) {
        uint64_t avance = (t > fin_hosts) ? SIM_HOSTS_MS : (t - fin_wifi);
        while (s_scan_escritos_host < SIM_N_HOSTS &&
               avance * SIM_N_HOSTS / SIM_HOSTS_MS > (uint64_t)s_scan_escritos_host) {
            int i = s_scan_escritos_host++;
            if (s_scan_file) {
                fprintf(s_scan_file,
                        "{\"t\":\"host\",\"ip\":\"192.168.1.%d\",\"mac\":\"%s\","
                        "\"ping\":%s}\n",
                        SIM_HOSTS[i].ultimo, SIM_HOSTS[i].mac,
                        SIM_HOSTS[i].ping ? "true" : "false");
                fflush(s_scan_file);
            }
            s_scan_hosts = s_scan_escritos_host;
        }
    }

    if (t >= fin_hosts && (s_scan_flags & AOS_SCAN_PORTS)) {
        uint64_t avance = (t > fin_ports) ? SIM_PORTS_MS : (t - fin_hosts);
        while (s_scan_escritos_port < SIM_N_HOSTS &&
               avance * SIM_N_HOSTS / SIM_PORTS_MS > (uint64_t)s_scan_escritos_port) {
            int i = s_scan_escritos_port++;
            if (!SIM_HOSTS[i].puertos[0]) {
                continue;
            }
            if (s_scan_file) {
                fprintf(s_scan_file,
                        "{\"t\":\"puertos\",\"ip\":\"192.168.1.%d\",\"abiertos\":[%s]}\n",
                        SIM_HOSTS[i].ultimo, SIM_HOSTS[i].puertos);
                fflush(s_scan_file);
            }
            for (const char *c = SIM_HOSTS[i].puertos; *c; c++) {
                if (*c == ',') s_scan_ports++;
            }
            s_scan_ports++;
        }
    }

    if (t >= fin_ports && (s_scan_flags & AOS_SCAN_MDNS)) {
        uint64_t avance = (t > fin_mdns) ? SIM_MDNS_MS : (t - fin_ports);
        while (s_scan_escritos_nombre < SIM_N_NOMBRES &&
               avance * SIM_N_NOMBRES / SIM_MDNS_MS > (uint64_t)s_scan_escritos_nombre) {
            int i = s_scan_escritos_nombre++;
            if (s_scan_file) {
                fprintf(s_scan_file,
                        "{\"t\":\"nombre\",\"ip\":\"192.168.1.%d\",\"nombre\":\"%s\","
                        "\"host\":\"%s.local\",\"servicio\":\"%s\",\"puerto\":%d}\n",
                        SIM_NOMBRES[i].ultimo, SIM_NOMBRES[i].nombre,
                        SIM_NOMBRES[i].nombre, SIM_NOMBRES[i].serv,
                        SIM_NOMBRES[i].puerto);
                fflush(s_scan_file);
            }
        }
    }

    if (s_scan_phase == AOS_SCAN_DONE && !s_scan_fin_escrito) {
        s_scan_fin_escrito = true;
        if (s_scan_file) {
            fprintf(s_scan_file,
                    "{\"t\":\"fin\",\"redes\":%d,\"equipos\":%d,\"puertos\":%d,"
                    "\"ms\":%u,\"cortado\":false}\n",
                    s_scan_wifi, s_scan_hosts, s_scan_ports, (unsigned)t);
            fclose(s_scan_file);
            s_scan_file = NULL;
        }
        printf("[hal] synthetic scan finished: %s\n", s_scan_path);
    }
}

bool aos_hal_scan_start(uint32_t flags)
{
    if (s_scan_phase == AOS_SCAN_PH_WIFI || s_scan_phase == AOS_SCAN_PH_HOSTS ||
        s_scan_phase == AOS_SCAN_PH_PORTS) {
        return false;
    }
    if (!flags) {
        flags = AOS_SCAN_TODO;
    }

    mkdir("sim_fs/redes", 0755);
    time_t ahora = time(NULL);
    struct tm t;
    localtime_r(&ahora, &t);
    snprintf(s_scan_path, sizeof(s_scan_path), "%s/%04d%02d%02d-%02d%02d.ndjson",
             aos_hal_path_scans(), t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
             t.tm_hour, t.tm_min);

    s_scan_file = fopen(s_scan_path, "w");
    if (s_scan_file) {
        fprintf(s_scan_file,
                "{\"t\":\"inicio\",\"fecha\":\"%04d-%02d-%02d %02d:%02d\","
                "\"ssid\":\"simulator\",\"ip\":\"192.168.1.50\","
                "\"mascara\":\"255.255.255.0\",\"rssi\":-54}\n",
                t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min);
        fflush(s_scan_file);
    }

    s_scan_flags  = flags;
    s_scan_inicio = aos_hal_uptime_ms();
    s_scan_phase  = AOS_SCAN_PH_WIFI;
    s_scan_wifi = s_scan_hosts = s_scan_ports = 0;
    s_scan_done = s_scan_total = 0;
    s_scan_escritos_wifi = s_scan_escritos_host = s_scan_escritos_port = 0;
    s_scan_escritos_nombre = 0;
    s_scan_fin_escrito = false;
    printf("[hal] synthetic scan into %s\n", s_scan_path);
    return true;
}

void aos_hal_scan_stop(void)
{
    scan_advance();
    if (s_scan_file) {
        fprintf(s_scan_file,
                "{\"t\":\"fin\",\"redes\":%d,\"equipos\":%d,\"puertos\":%d,"
                "\"ms\":%u,\"cortado\":true}\n",
                s_scan_wifi, s_scan_hosts, s_scan_ports,
                (unsigned)(aos_hal_uptime_ms() - s_scan_inicio));
        fclose(s_scan_file);
        s_scan_file = NULL;
    }
    s_scan_phase = AOS_SCAN_FAILED;
}

bool aos_hal_scan_status(aos_scan_status_t *out)
{
    if (!out) {
        return false;
    }
    scan_advance();
    memset(out, 0, sizeof(*out));
    out->phase       = s_scan_phase;
    out->wifi_found  = s_scan_wifi;
    out->hosts_found = s_scan_hosts;
    out->ports_found = s_scan_ports;
    out->done        = s_scan_done;
    out->total       = s_scan_total;
    out->elapsed_ms  = s_scan_inicio
                     ? (uint32_t)(aos_hal_uptime_ms() - s_scan_inicio) : 0;
    snprintf(out->path, sizeof(out->path), "%s", s_scan_path);
    return true;
}

/* "At home" unless AOS_SIM_NET says otherwise: none (a watch with no network
 * saved), connecting or failed. */
static const char *sim_net(void)
{
    const char *env = getenv("AOS_SIM_NET");
    return env ? env : "";
}

aos_net_state_t aos_hal_net_state(void)
{
    const char *n = sim_net();
    return !strcmp(n, "none") ? AOS_NET_OFF : !strcmp(n, "connecting") ? AOS_NET_CONNECTING
         : !strcmp(n, "failed") ? AOS_NET_FAILED : AOS_NET_CONNECTED;
}
void aos_hal_net_low_latency(bool on) { (void)on; }   /* the desktop has no power save */
static char s_known[6][33];
const char *aos_hal_net_ssid(void)      { return s_known[0]; }
int         aos_hal_net_rssi(void)      { return -54; }
const char *aos_hal_net_ip(void)        { return "127.0.0.1"; }
bool        aos_hal_net_sync_time(void) { return true; }

/* Network onboarding of 27/08: the firmware gained stored credentials and a
 * setup AP. Here faking it is enough — the simulator is always "at home" and
 * connected — but it has to exist, or aos_app_settings does not link. */
static bool s_net_on = true;
static bool s_net_ap;

void        aos_hal_net_enable(bool on) { s_net_on = on; }
bool        aos_hal_net_enabled(void)   { return s_net_on; }

/* The board's network scans, with made-up networks: the simulator has no
 * radio. aos_hal_net_scan() answers at once; the background one "takes" the
 * board's 1.5 s, and the signals wander a little from one scan to the next. */
static const struct { const char *ssid; int rssi; bool secure; } SIM_NETS[] = {
    { "Casa", -42, true }, { "Casa_5G", -55, true }, { "Vecino 2B", -67, true },
    { "Fibertel WiFi 371", -72, true }, { "Cafe Libre", -78, false },
    { "Impresora HP-3F2A", -81, true }, { "iPhone de Ana", -63, true },
    { "Movistar_9C40", -86, true }, { "Invitados", -74, false },
};
int aos_hal_net_scan(aos_wifi_ap_t *out, int max)
{
    if (!out || max <= 0) {
        return -1;
    }
    int n = 0;
    unsigned seed = (unsigned)(aos_hal_uptime_ms() / 1000);
    for (size_t i = 0; i < sizeof(SIM_NETS) / sizeof(SIM_NETS[0]) && n < max; i++) {
        snprintf(out[n].ssid, sizeof(out[n].ssid), "%s", SIM_NETS[i].ssid);
        out[n].rssi = SIM_NETS[i].rssi + (int)((seed * 7u + (unsigned)i * 13u) % 7u) - 3;
        out[n].secure = SIM_NETS[i].secure;
        n++;
    }
    return n;
}

static uint64_t s_scan_bg_at;       /* 0: no scan; otherwise when it started */
bool aos_hal_net_scan_start(void)
{
    if (!s_net_on || s_scan_bg_at) {
        return false;
    }
    s_scan_bg_at = aos_hal_uptime_ms() | 1;
    return true;
}
int aos_hal_net_scan_result(aos_wifi_ap_t *out, int max)
{
    if (!out || max <= 0 || !s_scan_bg_at || aos_hal_uptime_ms() - s_scan_bg_at < 1500) {
        return -1;
    }
    s_scan_bg_at = 0;
    return aos_hal_net_scan(out, max);
}
/* Three known networks, the first one in use; AOS_SIM_NET=none knows none. */
static char s_known[6][33] = { "simulator", "Taller", "iPhone de Ana" };
static int  s_known_n = 3;
int         aos_hal_net_saved_count(void)     { return strcmp(sim_net(), "none") ? s_known_n : 0; }
bool        aos_hal_net_has_credentials(void) { return aos_hal_net_saved_count() > 0; }
bool aos_hal_net_saved(int index, char *ssid, size_t len)
{
    if (index < 0 || index >= aos_hal_net_saved_count()) return false;
    snprintf(ssid, len, "%s", s_known[index]);
    return true;
}
static int known_find(const char *ssid)
{
    for (int i = 0; i < s_known_n; i++) if (!strcmp(s_known[i], ssid)) return i;
    return -1;
}
bool aos_hal_net_use(const char *ssid)
{
    int at = known_find(ssid);
    if (at < 0) return false;
    char name[33];
    memcpy(name, s_known[at], sizeof name);
    memmove(s_known[1], s_known[0], sizeof name * (size_t)at);
    memcpy(s_known[0], name, sizeof name);
    printf("[hal] using network %s\n", name);
    return true;
}
bool aos_hal_net_forget_saved(const char *ssid)
{
    int at = known_find(ssid);
    if (at < 0) return false;
    s_known_n--;
    memmove(s_known[at], s_known[at + 1], sizeof s_known[0] * (size_t)(s_known_n - at));
    printf("[hal] network forgotten, %d left\n", s_known_n);
    return true;
}
void        aos_hal_net_forget(void)    { if (s_known_n) aos_hal_net_forget_saved(s_known[0]); }

/* The AP's name and password ARE really simulated, with the real preferences:
 * it is the only way to test the two password modes and the QR that shows them
 * on the Mac. What is not simulated is the radio. */
#define SIM_AP_KEY_SSID  "ap_ssid"
#define SIM_AP_KEY_PASS  "ap_pass"
#define SIM_AP_KEY_MODE  "ap_pmode"
#define SIM_AP_PASS      "amoledos"

static char s_ap_ssid[33];
static char s_ap_pass[65];

const char *aos_hal_net_ap_default_ssid(void) { return "AmoledOS-5IM"; }

aos_ap_pass_mode_t aos_hal_net_ap_pass_mode(void)
{
    int32_t modo = AOS_AP_PASS_FIXED;
    aos_hal_pref_get_i32(SIM_AP_KEY_MODE, &modo);
    return modo == AOS_AP_PASS_ROTATING ? AOS_AP_PASS_ROTATING
                                        : AOS_AP_PASS_FIXED;
}

/* The same alphabet as the board: no 0/O and no 1/l/I, and none of the
 * characters that have to be escaped inside the QR's text. */
static const char SIM_AP_ALFABETO[] =
    "abcdefghijkmnpqrstuvwxyzABCDEFGHJKLMNPQRSTUVWXYZ23456789";

static void ap_config_resolver(bool rotar)
{
    char guardado[33] = {0};
    if (aos_hal_pref_get_str(SIM_AP_KEY_SSID, guardado, sizeof(guardado)) &&
        guardado[0]) {
        snprintf(s_ap_ssid, sizeof(s_ap_ssid), "%s", guardado);
    } else {
        snprintf(s_ap_ssid, sizeof(s_ap_ssid), "%s", aos_hal_net_ap_default_ssid());
    }

    char clave[65] = {0};
    bool hay = aos_hal_pref_get_str(SIM_AP_KEY_PASS, clave, sizeof(clave)) &&
               clave[0];

    if (aos_hal_net_ap_pass_mode() == AOS_AP_PASS_ROTATING) {
        if (rotar || !hay) {
            char nueva[11] = {0};
            for (int i = 0; i < 10; i++) {
                nueva[i] = SIM_AP_ALFABETO[rand() % (int)(sizeof(SIM_AP_ALFABETO) - 1)];
            }
            snprintf(s_ap_pass, sizeof(s_ap_pass), "%s", nueva);
            aos_hal_pref_set_str(SIM_AP_KEY_PASS, s_ap_pass);
        } else {
            snprintf(s_ap_pass, sizeof(s_ap_pass), "%s", clave);
        }
        return;
    }

    snprintf(s_ap_pass, sizeof(s_ap_pass), "%s", hay ? clave : SIM_AP_PASS);
}

bool aos_hal_net_ap_start(void)
{
    ap_config_resolver(true);
    s_net_ap = true;
    return true;
}

void        aos_hal_net_ap_stop(void)   { s_net_ap = false; }

/* AOS_SIM_AP=1 starts with the access point up. On the board you have to tap
 * "Configurar red" first, and that leaves the AP screen -the one with the
 * password and the QR- two taps and a scroll away: too fragile for a script.
 * With this the touchable row is there from startup. */
bool aos_hal_net_ap_active(void)
{
    static int forzado = -1;
    if (forzado < 0) {
        const char *env = getenv("AOS_SIM_AP");
        forzado = (env && *env && *env != '0') ? 1 : 0;
        if (forzado) {
            aos_hal_net_ap_start();
        }
    }
    return s_net_ap;
}
const char *aos_hal_net_ap_ip(void)     { return "192.168.4.1"; }

/* AOS_SIM_STA=1: a phone has joined the setup network. */
int aos_hal_net_ap_stations(void)
{
    const char *env = getenv("AOS_SIM_STA");
    return s_net_ap && env ? atoi(env) : 0;
}

const char *aos_hal_net_ap_ssid(void)
{
    if (!s_net_ap) {
        ap_config_resolver(false);
    }
    return s_ap_ssid;
}

const char *aos_hal_net_ap_pass(void)
{
    if (!s_net_ap) {
        ap_config_resolver(false);
    }
    return s_ap_pass;
}

bool aos_hal_net_ap_set_config(const char *ssid, const char *pass,
                               aos_ap_pass_mode_t mode)
{
    if (ssid && ssid[0] && strlen(ssid) > 32) {
        return false;
    }
    if (mode == AOS_AP_PASS_FIXED && pass && pass[0] &&
        (strlen(pass) < 8 || strlen(pass) > 63)) {
        return false;
    }
    aos_hal_pref_set_str(SIM_AP_KEY_SSID, ssid ? ssid : "");
    aos_hal_pref_set_i32(SIM_AP_KEY_MODE, (int32_t)mode);
    aos_hal_pref_set_str(SIM_AP_KEY_PASS,
                         (mode == AOS_AP_PASS_FIXED && pass) ? pass : "");
    s_ap_pass[0] = 0;
    ap_config_resolver(mode == AOS_AP_PASS_ROTATING);
    return true;
}

/* -------------------------------------------------------------------------- */

void aos_hal_heap_info(uint32_t *free_internal, uint32_t *free_psram)
{
    if (free_internal) *free_internal = 240 * 1024;
    if (free_psram)    *free_psram    = 6 * 1024 * 1024;
}

const char *aos_hal_board_name(void)       { return "SDL simulator"; }

/* -------------------------------------------------------------------------- */
/* OTA                                                                         */
/*                                                                             */
/* There is no flash to write to here, and pretending otherwise would be worse
 * than saying no: the portal would show a progress bar for an update that is
 * not happening. begin() refuses and leaves the reason in the same place the
 * board leaves it, so the error path IS testable on the desktop -which is the
 * half of the flow worth rehearsing anyway-. */

bool aos_hal_ota_begin(size_t total_bytes)
{
    (void)total_bytes;
    printf("[hal] ota: there is no flash in the simulator\n");
    return false;
}

bool aos_hal_ota_write(const void *data, size_t len) { (void)data; (void)len; return false; }
bool aos_hal_ota_end(void)   { return false; }
void aos_hal_ota_abort(void) { }

const char *aos_hal_ota_error(void)
{
    return "el simulador no tiene flash que actualizar";
}

bool aos_hal_ota_pending_verify(void) { return false; }
void aos_hal_ota_mark_valid(void)     { }
const char *aos_hal_ota_running_slot(void) { return "sim"; }
/* On the board this comes from the app descriptor, which CMakeLists fills with
 * 'git describe --tags'. Here there is no descriptor and no point inventing a
 * number: what matters on the desktop is knowing you are NOT on the board. */
/* AOS_SIM_VERSION=v0.17.0 makes it a version, for Settings -> Update against
 * tools/update_test_server.py; "sim" is newer than nothing. */
const char *aos_hal_firmware_version(void)
{
    const char *v = getenv("AOS_SIM_VERSION");
    return v && *v ? v : "sim";
}

void aos_hal_log(const char *tag, const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    printf("[%s] ", tag);
    vprintf(fmt, args);
    printf("\n");
    va_end(args);
}

/* -------------------------------------------------------------------------- */
/* Power: the simulator has no PMU, so this is a plausible watch on battery.   */
/* -------------------------------------------------------------------------- */

static bool s_sim_power_saving = true;
static bool s_sim_battery_care = true;
static bool s_sim_panel_sleep  = false;
static bool s_sim_light_sleep  = true;
static int  s_sim_gyro_users;
static void (*s_sim_power_cb)(aos_power_event_t event, int percent);

bool aos_hal_power_info(aos_power_info_t *out)
{
    if (!out) {
        return false;
    }
    aos_battery_t batt;
    aos_hal_battery_read(&batt);
    memset(out, 0, sizeof(*out));
    out->charge_state          = batt.charging ? AOS_CHG_CC : AOS_CHG_IDLE;
    out->vbus                  = batt.usb_present ? 5.02f : 0.0f;
    out->vsys                  = batt.voltage;
    out->board_temperature     = 27.4f;
    out->battery_present       = true;
    out->charge_ma             = s_sim_battery_care ? 150 : 300;
    out->charge_target_mv      = s_sim_battery_care ? 4100 : 4200;
    out->warn_pct              = 10;
    out->shutdown_pct          = 3;
    out->poweroff_mv           = 2900;
    uint32_t up_s              = (uint32_t)(aos_hal_uptime_ms() / 1000);
    out->drain_pct_per_hour    = up_s > 20 ? 120.0f : NAN;    /* 1% per 30 s */
    out->hours_left            = up_s > 20 ? batt.percent / 120.0f : NAN;
    out->on_battery_s          = batt.usb_present ? 0 : up_s;
    out->battery_minutes_total = 3400 + up_s / 60;
    out->charge_cycles         = 12;
    out->power_on_reason       = "power key";
    out->power_off_reason      = "power key held";
    out->cpu_mhz               = (s_sim_power_saving && s_display_state != AOS_DISPLAY_ACTIVE) ? 80 : 240;
    out->panel_asleep          = s_sim_panel_sleep && s_display_state == AOS_DISPLAY_OFF;
    out->power_saving_active   = s_sim_power_saving || batt.percent <= 20;
    out->light_sleep           = s_sim_light_sleep && s_display_state == AOS_DISPLAY_OFF;
    return true;
}

void aos_hal_set_power_event_cb(void (*cb)(aos_power_event_t event, int percent))
{
    s_sim_power_cb = cb;
}

void aos_hal_power_saving_enable(bool on) { s_sim_power_saving = on; aos_hal_pref_set_i32("pwr_save", on); }
bool aos_hal_power_saving_enabled(void)  { return s_sim_power_saving; }
void aos_hal_battery_care_enable(bool on) { s_sim_battery_care = on; aos_hal_pref_set_i32("batt_care", on); }
bool aos_hal_battery_care_enabled(void)  { return s_sim_battery_care; }
void aos_hal_panel_sleep_enable(bool on)  { s_sim_panel_sleep = on; aos_hal_pref_set_i32("panel_slp", on); }
void aos_hal_light_sleep_enable(bool on)  { s_sim_light_sleep = on; aos_hal_pref_set_i32("light_slp", on); }
bool aos_hal_light_sleep_enabled(void)   { return s_sim_light_sleep; }
bool aos_hal_panel_sleep_enabled(void)   { return s_sim_panel_sleep; }

void aos_hal_imu_gyro_request(bool on)
{
    s_sim_gyro_users += on ? 1 : -1;
    if (s_sim_gyro_users < 0) {
        s_sim_gyro_users = 0;
    }
    printf("[hal] gyro %s\n", s_sim_gyro_users ? "on" : "off");
}

int   aos_hal_pmu_rail_count(void) { return 0; }
bool  aos_hal_pmu_rail_get(int idx, const char **name, bool *on, int *mv)
{ (void)idx; (void)name; (void)on; (void)mv; return false; }
int   aos_hal_pmu_rail_find(const char *name) { (void)name; return -1; }
bool  aos_hal_pmu_rail_set(int idx, bool on) { (void)idx; (void)on; return false; }
int   aos_hal_pmu_register_read(int reg) { (void)reg; return -1; }
bool  aos_hal_pmu_register_write(int reg, int value) { (void)reg; (void)value; return false; }
float aos_hal_pmu_ts_voltage(void) { return 0.5f; }

void aos_hal_pm_dump_locks(void) {}

int aos_hal_probe_devices(char *out, size_t len) { return snprintf(out, len, "{}"); }

int aos_hal_pm_dump_text(char *out, size_t len) { return snprintf(out, len, "sim\n"); }

void aos_hal_panel_hw_reset(void) {}

const char *aos_hal_boot_reason(void) { return "sim"; }

/* -------------------------------------------------------------------------- */
/* Worker: a pthread on the desktop (see aos_hal.h)                            */
/* -------------------------------------------------------------------------- */

#include <pthread.h>
#include <unistd.h>

static pthread_t        s_worker_thread;
static bool             s_worker_alive;
static volatile bool    s_worker_stop;
static aos_worker_fn_t  s_worker_fn;
static void            *s_worker_arg;

static void *worker_main(void *arg)
{
    (void)arg;
    s_worker_fn(s_worker_arg);
    return NULL;
}

bool aos_hal_worker_start(const char *name, aos_worker_fn_t fn, void *arg,
                          uint32_t stack_bytes)
{
    (void)name;
    (void)stack_bytes;
    if (!fn || s_worker_alive) {
        return false;
    }
    s_worker_stop = false;
    s_worker_fn   = fn;
    s_worker_arg  = arg;
    if (pthread_create(&s_worker_thread, NULL, worker_main, NULL) != 0) {
        return false;
    }
    s_worker_alive = true;
    printf("[hal] worker %s started\n", name ? name : "?");
    return true;
}

bool aos_hal_worker_start_on(const char *name, aos_worker_fn_t fn, void *arg,
                             uint32_t stack_bytes, int core, int prio)
{
    (void)core;
    (void)prio;
    return aos_hal_worker_start(name, fn, arg, stack_bytes);
}

void aos_hal_worker_stop(void)
{
    if (!s_worker_alive) {
        return;
    }
    s_worker_stop = true;
    pthread_join(s_worker_thread, NULL);
    s_worker_alive = false;
    printf("[hal] worker stopped\n");
}

bool aos_hal_worker_running(void)
{
    return s_worker_alive;
}

bool aos_hal_worker_should_stop(void)
{
    return s_worker_stop;
}

void aos_hal_worker_sleep(uint32_t ms)
{
    usleep((ms ? ms : 1) * 1000);
}

bool aos_hal_display_blit(int x, int y, int w, int h, const void *rgb565_be)
{
    (void)x; (void)y; (void)w; (void)h; (void)rgb565_be;
    return false;               /* no panel here: the app draws through LVGL */
}
void aos_hal_display_blit_hold(bool held) { (void)held; }
void aos_hal_display_night(int warm, int dim)
{
    if (s_night_warm != warm || s_night_dim != dim) printf("[hal] night: warm %d, brightness at %d %%\n", warm, dim);
    s_night_warm = warm;
    s_night_dim = dim;
}
int aos_hal_sim_warm(void) { return s_night_warm; }

/* The window is not turned: only the setting is kept. */
bool aos_hal_display_flipped(void)
{
    int32_t v = 0;
    return aos_hal_pref_get_i32("disp_flip", &v) && v;
}

void aos_hal_display_flip(bool on)
{
    aos_hal_pref_set_i32("disp_flip", on ? 1 : 0);
    printf("[hal] picture %s\n", on ? "upside down" : "the right way up");
}

aos_filter_mode_t aos_hal_display_filter(void)
{
    int32_t v = 0;
    return aos_hal_pref_get_i32("disp_filter", &v) && v > 0 && v < AOS_FILTER_COUNT
        ? (aos_filter_mode_t)v : AOS_FILTER_NONE;
}

void aos_hal_display_set_filter(aos_filter_mode_t mode)
{
    aos_hal_pref_set_i32("disp_filter", (int32_t)mode);
    printf("[hal] colour filter %d\n", (int)mode);
}

void aos_hal_device_name_applied(const char *name)
{
    printf("[hal] the watch is now %s.local\n", name);
}

/* --------------------------------------------------------------------------
 * Link, the raw layer on the desktop: UDP on 127.0.0.1, one port per
 * simulator (AOS_SIM_LINK_PORT, default 47000; the second instance uses
 * 47001, and so on up to four). A "MAC" is 02:00:00:00:00:<port-47000>, a
 * broadcast goes to all four ports, RSSI is a constant near value, and the
 * bump is the X key (main.c). The common layer is the same file as on the
 * board, so a two-player app is designed on the laptop.
 * -------------------------------------------------------------------------- */
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <errno.h>

#define SIM_LINK_BASE_PORT 47000
#define SIM_LINK_PORTS     4

static int      s_link_sock = -1;
static uint16_t s_link_port;
static uint8_t  s_link_mac[6];
static bool     s_link_up;
static bool     s_link_sent_pending;
static bool     s_link_env_done;
static uint64_t s_link_last_line_ms;

static void link_mac_of_port(uint16_t port, uint8_t mac[6])
{
    memset(mac, 0, 6);
    mac[0] = 0x02;
    mac[5] = (uint8_t)(port - SIM_LINK_BASE_PORT);
}

bool aos_link_raw_start(uint8_t own_mac[6], uint32_t *version)
{
    if (s_link_up) {
        memcpy(own_mac, s_link_mac, 6);
        *version = 2;
        return true;
    }
    const char *env = getenv("AOS_SIM_LINK_PORT");
    s_link_port = env ? (uint16_t)atoi(env) : SIM_LINK_BASE_PORT;
    s_link_sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (s_link_sock < 0) {
        return false;
    }
    int one = 1;
    setsockopt(s_link_sock, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in me = { .sin_family = AF_INET, .sin_port = htons(s_link_port),
                              .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    if (bind(s_link_sock, (struct sockaddr *)&me, sizeof me) != 0) {
        printf("[hal] link: port %u is taken (%s): set AOS_SIM_LINK_PORT\n", s_link_port, strerror(errno));
        close(s_link_sock);
        s_link_sock = -1;
        return false;
    }
    fcntl(s_link_sock, F_SETFL, O_NONBLOCK);
    link_mac_of_port(s_link_port, s_link_mac);
    memcpy(own_mac, s_link_mac, 6);
    *version = 2;
    aos_hal_link_set_channel_info(6);
    s_link_up = true;
    printf("[hal] link up on udp port %u (mac 02:00:00:00:00:%02x)\n", s_link_port, s_link_mac[5]);
    return true;
}

void aos_link_raw_stop(void)
{
    if (s_link_sock >= 0) {
        close(s_link_sock);
        s_link_sock = -1;
    }
    s_link_up = false;
    printf("[hal] link down\n");
}

/* The frame carries the sender's port in front, since UDP over loopback
 * gives every sender the same address. */
bool aos_link_raw_send(const uint8_t mac[6], const void *data, size_t len)
{
    if (!s_link_up || len > AOS_LINK_MAX_FRAME) {
        return false;
    }
    uint8_t buf[2 + AOS_LINK_MAX_FRAME];
    buf[0] = (uint8_t)(s_link_port >> 8);
    buf[1] = (uint8_t)s_link_port;
    memcpy(buf + 2, data, len);
    bool broadcast = mac[0] == 0xFF;
    for (int i = 0; i < SIM_LINK_PORTS; i++) {
        uint16_t port = SIM_LINK_BASE_PORT + i;
        if (port == s_link_port) {
            continue;
        }
        if (!broadcast && (uint8_t)(port - SIM_LINK_BASE_PORT) != mac[5]) {
            continue;
        }
        struct sockaddr_in to = { .sin_family = AF_INET, .sin_port = htons(port),
                                  .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
        sendto(s_link_sock, buf, 2 + len, 0, (struct sockaddr *)&to, sizeof to);
    }
    s_link_sent_pending = true;         /* the callback comes from the tick, as on the board */
    return true;
}

bool aos_link_raw_set_partner(const uint8_t mac[6], const uint8_t lmk[16])
{
    (void)mac; (void)lmk;               /* no encryption on the loopback */
    return true;
}

uint32_t aos_link_now_ms(void)
{
    return (uint32_t)aos_hal_uptime_ms();
}

void aos_link_lock(void) {}
void aos_link_unlock(void) {}

/* Called from the main loop: deliver what came in, then the clockwork. */
void aos_hal_sim_link_tick(void)
{
    if (!s_link_up) {
        return;
    }
    if (s_link_sent_pending) {
        s_link_sent_pending = false;
        aos_link_on_sent(true);
    }
    /* Tests from the environment, once the link is up:
     *   AOS_SIM_LINK_PARTNER=47001   partner by port, no bump
     *   AOS_SIM_LINK_DROP=10         drop that percent of reliable frames
     *   AOS_SIM_LINK_BULK=100000     send that many bytes over the reliable channel
     * A stats line goes to stdout every second while a test runs. */
    if (!s_link_env_done) {
        s_link_env_done = true;
        const char *partner = getenv("AOS_SIM_LINK_PARTNER");
        if (partner) {
            uint8_t mac[6];
            link_mac_of_port((uint16_t)atoi(partner), mac);
            aos_hal_link_set_partner_test(mac);
        }
        const char *drop = getenv("AOS_SIM_LINK_DROP");
        if (drop) {
            aos_hal_link_drop_percent((uint32_t)atoi(drop));
            aos_hal_link_bulk_receiver(true);
        }
        const char *bulk = getenv("AOS_SIM_LINK_BULK");
        if (bulk) {
            aos_hal_link_bulk_test((uint32_t)atoi(bulk));
        }
    }
    uint64_t now = aos_hal_uptime_ms();
    if (now - s_link_last_line_ms >= 1000 && (getenv("AOS_SIM_LINK_BULK") || getenv("AOS_SIM_LINK_DROP"))) {
        s_link_last_line_ms = now;
        aos_link_stats_t st;
        aos_hal_link_stats(&st);
        printf("[link] sent %lu rel_tx %lu acked %lu retx %lu pending %lu lost %lu | rel_rx %lu bulk_rx %lu bad %lu dropped %lu | bulk_ms %lu\n",
               (unsigned long)st.sent, (unsigned long)st.rel_tx, (unsigned long)st.rel_acked,
               (unsigned long)st.rel_retx, (unsigned long)st.rel_pending, (unsigned long)st.rel_lost,
               (unsigned long)st.rel_rx, (unsigned long)st.bulk_rx_bytes, (unsigned long)st.bulk_rx_bad,
               (unsigned long)st.drop_count, (unsigned long)st.bulk_ms);
    }
    uint8_t buf[2 + AOS_LINK_MAX_FRAME];
    for (int i = 0; i < 32; i++) {
        ssize_t n = recv(s_link_sock, buf, sizeof buf, 0);
        if (n < 2) {
            break;
        }
        uint16_t from = (uint16_t)((buf[0] << 8) | buf[1]);
        uint8_t mac[6];
        link_mac_of_port(from, mac);
        aos_link_on_frame(mac, -30, buf + 2, (size_t)n - 2);
    }
    aos_link_poll();
}

bool     aos_hal_link_park(uint8_t channel) { (void)channel; return false; }
void     aos_hal_link_unpark(void) {}
bool     aos_hal_link_parked(void) { return false; }
uint32_t aos_hal_link_rejoin_ms(void) { return 0; }

int aos_hal_lvgl_core(void) { return -1; }

/* --------------------------------------------------------------------------
 * The streaming speaker, played for real (Metronomo, 2026-11-29)
 *
 * Shaped like the board's (aos_hal_esp32.c, spk_task): a ring of one second
 * that write() fills without blocking, emptied by SDL's callback 20 ms at a
 * time, with silence when it runs dry. queued() is what is still in the
 * ring, so an app that paces itself on it (Metronomo keeps ~140 ms ahead)
 * behaves here as there. It used to swallow the samples and say 0 queued,
 * which hid both the sound and the pacing.
 *
 * AOS_SIM_SPK_TAP=<file> writes everything the device plays, silence and
 * underruns included, as raw 16-bit mono at the opened rate: what was heard,
 * sample by sample, to measure timing against. Close prints how many samples
 * went out in how long, and the underruns. AOS_SIM_SPK_MUTE=1 keeps the
 * pacing and plays silence. Every app on the streaming speaker is heard here
 * now: Walkie, Golf, Mila, Monster Hop, Turbo, Chatarra, Doom.
 * -------------------------------------------------------------------------- */
static SDL_AudioDeviceID s_spk_dev;
static int16_t  *s_spk_ring_sim;
static uint32_t  s_spk_n_sim, s_spk_head_sim, s_spk_tail_sim, s_spk_rate_sim;
static uint64_t  s_spk_played_sim, s_spk_t0_us, s_spk_t1_us;
static uint32_t  s_spk_underruns_sim;
static FILE     *s_spk_tap;
static bool      s_spk_mute;            /* AOS_SIM_SPK_MUTE=1: paced, but silent */

static uint64_t spk_now_us(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (uint64_t)tv.tv_sec * 1000000u + (uint64_t)tv.tv_usec;
}

static void spk_callback(void *user, Uint8 *stream, int len)
{
    (void)user;
    int16_t *out = (int16_t *)stream;
    int count = len / (int)sizeof(int16_t);
    float vol = s_spk_mute ? 0.0f : (float)s_volume / 100.0f;
    uint32_t avail = s_spk_head_sim - s_spk_tail_sim;
    if (s_spk_played_sim == 0) {
        s_spk_t0_us = spk_now_us();
    }
    for (int i = 0; i < count; i++) {
        if (avail) {
            out[i] = (int16_t)((float)s_spk_ring_sim[s_spk_tail_sim % s_spk_n_sim] * vol);
            s_spk_tail_sim++;
            avail--;
        } else {
            out[i] = 0;
        }
    }
    s_spk_played_sim += (uint64_t)count;
    s_spk_t1_us = spk_now_us();
    if (s_spk_tap) {
        fwrite(out, sizeof(int16_t), (size_t)count, s_spk_tap);
    }
}

/* SDL's callback cannot tell an underrun from a quiet app; this can: a
 * block that ran out before it was full, while the app had written. */
static void spk_callback_counted(void *user, Uint8 *stream, int len)
{
    uint32_t before = s_spk_head_sim - s_spk_tail_sim;
    spk_callback(user, stream, len);
    if (s_spk_played_sim > (uint64_t)len && before < (uint32_t)(len / 2) && s_spk_head_sim) {
        s_spk_underruns_sim++;
    }
}

bool aos_hal_spk_open(uint32_t sample_rate)
{
    if (s_spk_dev) {
        return true;
    }
    if (!sample_rate) {
        sample_rate = 16000;
    }
    if (!(SDL_WasInit(SDL_INIT_AUDIO) & SDL_INIT_AUDIO)) {
        return false;
    }
    free(s_spk_ring_sim);
    s_spk_ring_sim = calloc(sample_rate, sizeof(int16_t));
    if (!s_spk_ring_sim) {
        return false;
    }
    s_spk_n_sim = s_spk_rate_sim = sample_rate;
    s_spk_head_sim = s_spk_tail_sim = 0;
    s_spk_played_sim = 0;
    s_spk_underruns_sim = 0;

    SDL_AudioSpec want, got;
    memset(&want, 0, sizeof want);
    want.freq     = (int)sample_rate;
    want.format   = AUDIO_S16SYS;
    want.channels = 1;
    want.samples  = (Uint16)(sample_rate / 50);     /* 20 ms, as the board */
    want.callback = spk_callback_counted;
    s_spk_dev = SDL_OpenAudioDevice(NULL, 0, &want, &got, 0);
    if (!s_spk_dev) {
        printf("[hal] spk: could not open the audio device: %s\n", SDL_GetError());
        return false;
    }
    s_spk_mute = getenv("AOS_SIM_SPK_MUTE") != NULL;
    const char *tap = getenv("AOS_SIM_SPK_TAP");
    s_spk_tap = (tap && *tap) ? fopen(tap, "wb") : NULL;
    printf("[hal] spk open %u Hz, block %u samples%s\n", (unsigned)sample_rate,
           (unsigned)got.samples, s_spk_tap ? ", tapped" : "");
    SDL_PauseAudioDevice(s_spk_dev, 0);
    return true;
}

int aos_hal_spk_write(const int16_t *pcm, int n)
{
    if (!s_spk_dev || !pcm || n <= 0) {
        return 0;
    }
    SDL_LockAudioDevice(s_spk_dev);
    uint32_t room = s_spk_n_sim - (s_spk_head_sim - s_spk_tail_sim);
    if ((uint32_t)n > room) {
        n = (int)room;
    }
    for (int i = 0; i < n; i++) {
        s_spk_ring_sim[s_spk_head_sim % s_spk_n_sim] = pcm[i];
        s_spk_head_sim++;
    }
    SDL_UnlockAudioDevice(s_spk_dev);
    return n;
}

int aos_hal_spk_queued(void)
{
    if (!s_spk_dev) {
        return 0;
    }
    SDL_LockAudioDevice(s_spk_dev);
    int q = (int)(s_spk_head_sim - s_spk_tail_sim);
    SDL_UnlockAudioDevice(s_spk_dev);
    return q;
}

bool aos_hal_spk_is_open(void) { return s_spk_dev != 0; }

void aos_hal_spk_close(void)
{
    if (!s_spk_dev) {
        return;
    }
    SDL_CloseAudioDevice(s_spk_dev);
    s_spk_dev = 0;
    double secs = (double)(s_spk_t1_us - s_spk_t0_us) / 1e6;
    printf("[hal] spk close: %llu samples in %.3f s of wall clock (%.2f Hz), %u underruns\n",
           (unsigned long long)s_spk_played_sim, secs,
           secs > 0 ? (double)s_spk_played_sim / secs : 0.0, (unsigned)s_spk_underruns_sim);
    if (s_spk_tap) {
        fclose(s_spk_tap);
        s_spk_tap = NULL;
    }
}

/* FTM needs a radio: the simulator has none. */
bool aos_hal_ftm_supported(void) { return false; }
bool aos_hal_ftm_responder(bool on) { (void)on; return false; }
bool aos_hal_ftm_responder_info(uint8_t mac[6], uint8_t *channel) { (void)mac; (void)channel; return false; }
bool aos_hal_ftm_measure(const uint8_t mac[6], uint8_t channel, uint8_t frames) { (void)mac; (void)channel; (void)frames; return false; }
bool aos_hal_ftm_result(aos_ftm_result_t *out) { if (out) memset(out, 0, sizeof *out); return false; }

/* --------------------------------------------------------------------------
 * System statistics (aos_stats.c on the board): made-up but plausible, so
 * Settings' Battery and Diagnostics pages can be designed here.
 * -------------------------------------------------------------------------- */

bool aos_hal_sys_stats(aos_sys_stats_t *out)
{
    if (!out) return false;
    uint64_t t = aos_hal_uptime_ms();
    out->chip_c  = 41.5f + (float)(t % 7000) / 7000.0f;
    out->pmu_c   = 31.0f;
    out->board_c = 27.2f;
    out->int_total = 330 * 1024;  out->int_free = 147 * 1024;  out->int_largest = 92 * 1024;
    out->psram_total = 8 * 1024 * 1024;  out->psram_free = 7420 * 1024;
    out->exec_free = 104 * 1024;  out->exec_total = 168 * 1024;  out->exec_largest = 92 * 1024;
    out->cpu_load[0] = 8 + (int)(t / 1000 % 5);
    out->cpu_load[1] = 30 + (int)(t / 700 % 12);
    return true;
}

int aos_hal_batt_history(uint8_t *pct, uint8_t *flags, int max)
{
    int n = max < AOS_BATT_HIST_LEN ? max : AOS_BATT_HIST_LEN;
    for (int i = 0; i < n; i++) {
        /* discharge for 10 h, charge for 2, discharge again; a gap in the middle */
        int p, chg = 0;
        if (i < 120)       p = 95 - i / 3;
        else if (i < 144)  { p = 55 + (i - 120) * 2; chg = 1; }
        else               p = 100 - (i - 144) / 4;
        if (i >= 60 && i < 66) p = AOS_BATT_HIST_NONE;
        if (pct)   pct[i] = (uint8_t)p;
        if (flags) flags[i] = chg ? AOS_BATT_HIST_CHARGING : 0;
    }
    return n;
}

int aos_hal_minute_history(aos_hist_t which, int16_t *out, int max)
{
    int n = max < AOS_MIN_HIST_LEN ? max : AOS_MIN_HIST_LEN;
    for (int i = 0; i < n; i++) {
        switch (which) {
        case AOS_HIST_CHIP_T:  out[i] = (int16_t)(395 + i / 3 + (i % 7)); break;
        case AOS_HIST_PMU_T:   out[i] = (int16_t)(300 + i / 6); break;
        case AOS_HIST_BOARD_T: out[i] = (int16_t)(268 + i / 12); break;
        case AOS_HIST_INT_FREE_KB:   out[i] = (int16_t)(150 - (i % 9)); break;
        case AOS_HIST_PSRAM_FREE_KB: out[i] = 7420; break;
        case AOS_HIST_CPU0: out[i] = (int16_t)(6 + i % 8); break;
        case AOS_HIST_CPU1: out[i] = (int16_t)(25 + (i * 7) % 30); break;
        default: out[i] = AOS_HIST_NONE; break;
        }
    }
    return n;
}

void aos_hal_net_retry_info(uint32_t *failures, bool *parked, uint32_t *next_s, uint8_t *reason)
{
    if (failures) *failures = 0;
    if (parked)   *parked   = false;
    if (next_s)   *next_s   = 0;
    if (reason)   *reason   = 0;
}

int aos_hal_batt_history_mv(uint16_t *mv, int max)
{
    int n = max < AOS_BATT_HIST_LEN ? max : AOS_BATT_HIST_LEN;
    for (int i = 0; i < n && mv; i++) {
        mv[i] = 0;
    }
    return n;
}

void aos_hal_main_wait(void)
{
    SDL_Delay(s_display_state != AOS_DISPLAY_ACTIVE ? 1000 : 200);
}

static bool s_sim_touch_sleep;
void aos_hal_touch_sleep_enable(bool on) { s_sim_touch_sleep = on; aos_hal_pref_set_i32("touch_slp", on); }
bool aos_hal_touch_sleep_enabled(void) { return s_sim_touch_sleep; }
void aos_hal_touch_counters(uint32_t *isr, uint32_t *wakes, bool *chip_sleeping)
{
    if (isr) *isr = 0;
    if (wakes) *wakes = 0;
    if (chip_sleeping) *chip_sleeping = false;
}

static bool s_sim_night;
void aos_hal_night_sleep_enable(bool on) { s_sim_night = on; aos_hal_pref_set_i32("night_ds", on); }
bool aos_hal_night_sleep_enabled(void) { return s_sim_night; }
void aos_hal_set_night_guard_cb(bool (*cb)(int64_t *wake_by)) { (void)cb; }
void aos_hal_sleep_hold(const char *who, bool hold) { (void)who; (void)hold; }
void aos_hal_night_info(uint32_t *nights, uint32_t *chunks, uint32_t *slept_s,
                        int64_t *last_start, int64_t *last_end, uint8_t *last_wake)
{
    if (nights) *nights = 0;
    if (chunks) *chunks = 0;
    if (slept_s) *slept_s = 0;
    if (last_start) *last_start = 0;
    if (last_end) *last_end = 0;
    if (last_wake) *last_wake = 0;
}
void aos_hal_night_test(uint32_t seconds) { (void)seconds; }
void aos_stats_flush(void) {}

int aos_hal_power_json(char *out, size_t len) { return snprintf(out, len, ",\"soc\":-1"); }

void aos_hal_net_test_absent(uint32_t seconds, bool idle) { (void)seconds; (void)idle; }
