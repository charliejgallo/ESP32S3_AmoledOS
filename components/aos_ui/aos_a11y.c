/*
 * AmoledOS - accessibility. See aos_a11y.h.
 *
 * The three values are read from NVS once, on first use, and kept: they are
 * asked on every animation and every frame that draws a secondary text, and
 * from the UI task, whose stack is internal (an NVS read from a PSRAM stack
 * trips the cache assert; aos_tts.c learnt it).
 */
#include "aos_a11y.h"
#include "aos_hal.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_time_phrase.h"

#include <string.h>
#include <time.h>

#define KEY_CONTRAST "a11y_hc"
#define KEY_LARGE    "a11y_big"
#define KEY_MOTION   "a11y_rm"
#define KEY_CHIME    "a11y_chime"
#define KEY_SAYTIME  "a11y_say"
#define KEY_NOTIF    "a11y_notif"

static bool        s_loaded;
static bool        s_contrast, s_large, s_motion, s_say_time, s_read_notif;
static aos_chime_t s_chime;
static int         s_last_slot = -1;    /* the minute last chimed, so it rings once */

static void load(void)
{
    if (s_loaded) {
        return;
    }
    int32_t v = 0;
    s_contrast = aos_hal_pref_get_i32(KEY_CONTRAST, &v) && v;
    v = 0;
    s_large = aos_hal_pref_get_i32(KEY_LARGE, &v) && v;
    v = 0;
    s_motion = aos_hal_pref_get_i32(KEY_MOTION, &v) && v;
    v = 0;
    s_say_time = aos_hal_pref_get_i32(KEY_SAYTIME, &v) && v;
    v = 0;
    s_read_notif = aos_hal_pref_get_i32(KEY_NOTIF, &v) && v;
    v = 0;
    aos_hal_pref_get_i32(KEY_CHIME, &v);
    s_chime = v == AOS_CHIME_QUARTERS ? AOS_CHIME_QUARTERS : v == AOS_CHIME_HOURS ? AOS_CHIME_HOURS
                                                                                   : AOS_CHIME_OFF;
    s_loaded = true;
}

bool aos_a11y_contrast(void)      { load(); return s_contrast; }
bool aos_a11y_large_text(void)    { load(); return s_large; }
bool aos_a11y_reduce_motion(void) { load(); return s_motion; }
aos_chime_t aos_a11y_chime(void)  { load(); return s_chime; }

void aos_a11y_set_contrast(bool on)
{
    load();
    s_contrast = on;
    aos_hal_pref_set_i32(KEY_CONTRAST, on ? 1 : 0);
}

void aos_a11y_set_large_text(bool on)
{
    load();
    s_large = on;
    aos_hal_pref_set_i32(KEY_LARGE, on ? 1 : 0);
    aos_theme_text_size();
}

void aos_a11y_set_reduce_motion(bool on)
{
    load();
    s_motion = on;
    aos_hal_pref_set_i32(KEY_MOTION, on ? 1 : 0);
}

void aos_a11y_set_chime(aos_chime_t mode)
{
    load();
    s_chime = mode;
    aos_hal_pref_set_i32(KEY_CHIME, (int32_t)mode);
}

bool aos_a11y_say_time_on(void) { load(); return s_say_time; }
bool aos_a11y_read_notif(void)  { load(); return s_read_notif; }

void aos_a11y_set_say_time(bool on)
{
    load();
    s_say_time = on;
    aos_hal_pref_set_i32(KEY_SAYTIME, on ? 1 : 0);
}

void aos_a11y_set_read_notif(bool on)
{
    load();
    s_read_notif = on;
    aos_hal_pref_set_i32(KEY_NOTIF, on ? 1 : 0);
}

/* The repeater's notes go out one at a time from an LVGL timer: the tone
 * queue holds 16 and "twelve forty-four" is 26 tones, and the silences
 * between them are the timer's waits. */
#define REP_MAX 32
static struct { uint16_t hz, ms, gap; } s_rep[REP_MAX];
static int       s_rep_n, s_rep_i;
static lv_timer_t *s_rep_timer;

static void rep_add(uint16_t hz, uint16_t ms, uint16_t gap)
{
    if (s_rep_n < REP_MAX) {
        s_rep[s_rep_n].hz = hz;
        s_rep[s_rep_n].ms = ms;
        s_rep[s_rep_n].gap = gap;
        s_rep_n++;
    }
}

static void rep_cb(lv_timer_t *t)
{
    if (s_rep_i >= s_rep_n) {
        lv_timer_delete(t);
        s_rep_timer = NULL;
        return;
    }
    aos_hal_beep(s_rep[s_rep_i].hz, s_rep[s_rep_i].ms);
    lv_timer_set_period(t, s_rep[s_rep_i].ms + s_rep[s_rep_i].gap);
    s_rep_i++;
}

static void repeater_start(int hour, int min)
{
    if (s_rep_timer) {
        return;                         /* one at a time */
    }
    s_rep_n = s_rep_i = 0;
    int h = hour % 12 == 0 ? 12 : hour % 12;
    for (int i = 0; i < h; i++) {
        rep_add(523, 160, i + 1 < h ? 110 : 500);
    }
    for (int i = 0; i < min / 15; i++) {
        rep_add(1047, 120, i + 1 < min / 15 ? 100 : 400);
    }
    for (int i = 0; i < min % 15; i++) {
        rep_add(1568, 60, 90);
    }
    s_rep_timer = lv_timer_create(rep_cb, 1, NULL);
}

static volatile bool s_say_asked;

void aos_a11y_say_time_soon(void)
{
    s_say_asked = true;
    aos_hal_log("a11y", "say the time");
}

/* A voice not used for a while takes 3 s to come from the card (it is let go
 * after 30 s): a short tone says the clicks were heard. */
#define VOICE_KEPT_MS 25000

void aos_a11y_say_time(void)
{
    static uint32_t s_said_ms;
    if (!aos_hal_time_is_valid()) {
        aos_hal_beep(440, 300);         /* one low tone: no time to say */
        return;
    }
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    const char *code = aos_i18n_current();
    int lang = hp_lang(code ? code : "es");
    char phrase[160];
    if (lang >= 0 && lang < HP_NVOICE && aos_hal_say_has(hp_code(lang)) &&
        hp_time(lang, tm.tm_hour, tm.tm_min, aos_hal_clock_12h(), phrase, sizeof phrase) &&
        aos_hal_say_lang(phrase, hp_code(lang))) {
        uint32_t ms = (uint32_t)aos_hal_uptime_ms();
        if (!s_said_ms || ms - s_said_ms > VOICE_KEPT_MS) {
            aos_hal_beep(1568, 60);
        }
        s_said_ms = ms;
        return;
    }
    /* No voice for it: a minute repeater, low tones for the hours (1-12),
     * then higher ones for the quarters past, then short ones for the
     * minutes past the quarter. */
    repeater_start(tm.tm_hour, tm.tm_min);
}

void aos_a11y_notif_arrived(const char *app, const char *title, const char *message)
{
    if (!aos_a11y_read_notif() || aos_hal_notif_dnd_active()) {
        return;
    }
    char text[360];
    snprintf(text, sizeof text, "%s. %s. %.240s", app ? app : "", title ? title : "",
             message ? message : "");
    /* the cut may have left half a character at the end: out with it */
    size_t n = strlen(text), k = n;
    while (k > 0 && n - k < 4 && ((unsigned char)text[k - 1] & 0xC0) == 0x80) {
        k--;
    }
    if (k > 0 && (unsigned char)text[k - 1] >= 0xC0) {
        unsigned char c = (unsigned char)text[k - 1];
        size_t want = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
        if (n - (k - 1) < want) {
            text[k - 1] = 0;
        }
    }
    aos_hal_say(text);                  /* false with no voice: then it stays silent */
}

uint32_t aos_motion_ms(uint32_t ms)
{
    /* 1 and not 0: an LVGL animation of 0 ms still runs its ready callback,
     * but some of ours compute a step from the length */
    return aos_a11y_reduce_motion() ? 1 : ms;
}

/* The firmware's secondary grey (aos_theme.h). iOS's own pair: the system
 * grey, and its "increase contrast" variant. */
lv_color_t aos_theme_dim(void)
{
    return aos_a11y_contrast() ? lv_color_hex(0xD1D1D6) : lv_color_hex(0x8E8E93);
}

void aos_a11y_tick(void)
{
    load();
    if (s_say_asked) {
        s_say_asked = false;
        aos_a11y_say_time();
    }
    if (s_chime == AOS_CHIME_OFF || !aos_hal_time_is_valid()) {
        return;
    }
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    if (tm.tm_sec > 4) {
        return;                 /* only in the first seconds of the minute */
    }
    int slot = tm.tm_yday * 1440 + tm.tm_hour * 60 + tm.tm_min;
    if (slot == s_last_slot) {
        return;
    }
    bool hour = tm.tm_min == 0;
    bool quarter = tm.tm_min % 15 == 0 && s_chime == AOS_CHIME_QUARTERS;
    if (!hour && !quarter) {
        return;
    }
    s_last_slot = slot;
    if (aos_hal_notif_dnd_active()) {
        return;
    }
    if (hour) {
        aos_hal_beep(1319, 260);    /* E6 */
        aos_hal_beep(1047, 420);    /* C6: ding-dong */
    } else {
        aos_hal_beep(1319, 120);
    }
}
