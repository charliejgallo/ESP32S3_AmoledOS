/* AmoledOS - the PIN. See aos_lock.h.
 *
 * Preferences: pin_hash and pin_salt (never the PIN), pin_after, pin_fails.
 * The prefix keeps them out of the portal's backup (aos_web.c). */
#include "aos_lock.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_settings_glyphs.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_random.h"
#define random32() esp_random()
#else
#define random32() (uint32_t)arc4random()
#endif

#define DIGITS      4
#define FREE_TRIES  5
#define WAIT_MS     30000
#define WAIT_TOP_MS (30 * 60 * 1000)

static bool     s_loaded;
static volatile bool s_have, s_locked;
static char     s_hash[33], s_salt[17];
static int      s_after;
static int32_t  s_fails;
static uint64_t s_wait_until;
static uint64_t s_dim_at;               /* 0 with the screen active */

/* the pad */
typedef enum { PAD_UNLOCK, PAD_ASK, PAD_NEW, PAD_REPEAT } pad_t;
static lv_obj_t *s_pad, *s_title, *s_dot[DIGITS], *s_keys;
static pad_t     s_kind;
static char      s_typed[DIGITS + 1], s_first[DIGITS + 1];
static int       s_n;
static int       s_shown_wait = -1;
static uint64_t  s_note_until;
static void    (*s_then)(void *);
static void     *s_then_arg;
static void    (*s_done)(bool);

static uint64_t wait_ms(void)
{
    if (s_fails < FREE_TRIES) {
        return 0;
    }
    int k = (int)s_fails - FREE_TRIES;
    uint64_t w = (uint64_t)WAIT_MS << (k > 6 ? 6 : k);
    return w > WAIT_TOP_MS ? WAIT_TOP_MS : w;
}

static void load(void)
{
    if (s_loaded) {
        return;
    }
    s_loaded = true;
    s_have = aos_hal_pref_get_str("pin_hash", s_hash, sizeof s_hash) && strlen(s_hash) == 32 &&
             aos_hal_pref_get_str("pin_salt", s_salt, sizeof s_salt);
    int32_t v = 0;
    s_after = aos_hal_pref_get_i32("pin_after", &v) && v >= 0 && v <= 60 ? (int)v : 0;
    s_fails = aos_hal_pref_get_i32("pin_fails", &v) && v > 0 ? v : 0;
    s_locked = s_have;                  /* it starts locked */
    if (s_have) {
        s_wait_until = aos_hal_uptime_ms() + wait_ms();     /* a restart is no way out */
    }
}

/* Four digits fall to anyone who reads the flash, hashed or not; the rounds
 * and the salt only keep them from being read at a glance. */
static void hash(const char *pin, const char *salt, char out[33])
{
    char buf[64];
    int n = snprintf(buf, sizeof buf, "%s:%s", salt, pin);
    aos_hal_md5_hex(buf, (size_t)n, out);
    for (int i = 0; i < 500; i++) {
        n = snprintf(buf, sizeof buf, "%s%s", out, salt);
        aos_hal_md5_hex(buf, (size_t)n, out);
    }
}

bool aos_lock_enabled(void)
{
    load();
    return s_have;
}

/* Asked before the tick has seen the screen come back, too: a swipe on the
 * dimmed face wakes it and opens the menu in the same movement. */
bool aos_lock_locked(void)
{
    load();
    if (s_have && !s_locked && s_dim_at &&
        aos_hal_uptime_ms() - s_dim_at >= (uint64_t)s_after * 60000u) {
        s_locked = true;
        aos_hal_log("lock", "locked");
    }
    return s_have && s_locked;
}

int aos_lock_after_min(void)
{
    load();
    return s_after;
}

void aos_lock_set_after(int minutes)
{
    load();
    s_after = minutes;
    aos_hal_pref_set_i32("pin_after", minutes);
}

void aos_lock_remove(void)
{
    load();
    s_have = s_locked = false;
    s_fails = 0;
    aos_hal_pref_erase("pin_hash");
    aos_hal_pref_erase("pin_salt");
    aos_hal_pref_erase("pin_fails");
    aos_hal_log("lock", "PIN removed");
}

static void store(const char *pin)
{
    snprintf(s_salt, sizeof s_salt, "%08x%08x", (unsigned)random32(), (unsigned)random32());
    hash(pin, s_salt, s_hash);
    aos_hal_pref_set_str("pin_salt", s_salt);
    aos_hal_pref_set_str("pin_hash", s_hash);
    aos_hal_pref_erase("pin_fails");
    s_fails = 0;
    s_wait_until = 0;
    s_have = true;
    s_locked = false;
    aos_hal_log("lock", "PIN set");
}

/* ---- the pad ------------------------------------------------------------- */

static void pad_close(void)
{
    if (s_pad) {
        lv_obj_delete(s_pad);
        s_pad = s_title = s_keys = NULL;
    }
    memset(s_typed, 0, sizeof s_typed);
    memset(s_first, 0, sizeof s_first);
    s_n = 0;
    s_shown_wait = -1;
    s_note_until = 0;
}

static void title_paint(const char *note, lv_color_t color)
{
    const char *t = note ? note
                  : s_kind == PAD_NEW    ? _("Elegí un PIN")
                  : s_kind == PAD_REPEAT ? _("Repetilo")
                  : _("Poné el PIN");
    lv_label_set_text(s_title, t);
    lv_obj_set_style_text_color(s_title, color, 0);
    s_note_until = note ? aos_hal_uptime_ms() + 1500 : 0;
}

static void dots_paint(void)
{
    for (int i = 0; i < DIGITS; i++) {
        lv_obj_set_style_bg_opa(s_dot[i], i < s_n ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
}

/* Out of the key's own event: what follows may delete the pad. */
static void finish(void *ok)
{
    void (*then)(void *) = s_then;
    void  *arg = s_then_arg;
    void (*done)(bool) = s_done;
    s_then = NULL;
    s_done = NULL;
    pad_close();
    if (then && ok) {
        then(arg);
    }
    if (done) {
        done(ok != NULL);
    }
}

static void entered(void *unused)
{
    (void)unused;
    if (!s_pad || s_n < DIGITS) {
        return;
    }
    if (s_kind == PAD_NEW) {
        memcpy(s_first, s_typed, sizeof s_first);
        s_kind = PAD_REPEAT;
        s_n = 0;
        title_paint(NULL, AOS_C_TEXT);
        dots_paint();
        return;
    }
    if (s_kind == PAD_REPEAT) {
        if (strcmp(s_first, s_typed) != 0) {
            s_kind = PAD_NEW;
            s_n = 0;
            title_paint(_("No coinciden"), AOS_C_RED);
            dots_paint();
            return;
        }
        store(s_typed);
        finish((void *)1);
        return;
    }
    char h[33];
    hash(s_typed, s_salt, h);
    s_n = 0;
    if (strcmp(h, s_hash) == 0) {
        if (s_fails) {
            s_fails = 0;
            aos_hal_pref_erase("pin_fails");
        }
        s_locked = false;
        finish((void *)1);
        return;
    }
    s_fails++;
    aos_hal_pref_set_i32("pin_fails", s_fails);
    s_wait_until = aos_hal_uptime_ms() + wait_ms();
    aos_hal_log("lock", "wrong PIN, %d in a row", (int)s_fails);
    aos_hal_beep(330, 160);
    title_paint(_("No es ese"), AOS_C_RED);
    dots_paint();
}

static void key_cb(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    aos_hal_activity();
    if (k == 10) {
        aos_lock_pad_cancel();
        return;
    }
    if (aos_hal_uptime_ms() < s_wait_until && s_kind <= PAD_ASK) {
        return;
    }
    if (k == 11) {
        if (s_n) s_n--;
        dots_paint();
        return;
    }
    if (s_n >= DIGITS) {
        return;
    }
    s_typed[s_n++] = (char)('0' + k);
    s_typed[s_n] = 0;
    dots_paint();
    if (s_n == DIGITS) {
        lv_async_call(entered, NULL);
    }
}

static void pad_open(pad_t kind)
{
    pad_close();
    s_kind = kind;
    s_pad = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_pad);
    lv_obj_set_size(s_pad, AOS_SCREEN_W, AOS_SCREEN_H);
    lv_obj_set_style_bg_color(s_pad, AOS_C_BG, 0);
    lv_obj_set_style_bg_opa(s_pad, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_pad, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_pad, LV_OBJ_FLAG_CLICKABLE);

    s_title = aos_label(s_pad, "", aos_font_read, AOS_C_TEXT);
    lv_obj_align(s_title, LV_ALIGN_TOP_MID, 0, 26);
    title_paint(NULL, AOS_C_TEXT);
    for (int i = 0; i < DIGITS; i++) {
        lv_obj_t *d = lv_obj_create(s_pad);
        lv_obj_remove_style_all(d);
        lv_obj_set_size(d, 14, 14);
        lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_border_width(d, 2, 0);
        lv_obj_set_style_border_color(d, AOS_C_TEXT, 0);
        lv_obj_set_style_bg_color(d, AOS_C_TEXT, 0);
        lv_obj_align(d, LV_ALIGN_TOP_MID, i * 28 - 42, 66);
        s_dot[i] = d;
    }
    dots_paint();

    s_keys = lv_obj_create(s_pad);
    lv_obj_remove_style_all(s_keys);
    lv_obj_set_size(s_keys, 3 * 100, 4 * 82);
    lv_obj_align(s_keys, LV_ALIGN_BOTTOM_MID, 0, -14);
    lv_obj_remove_flag(s_keys, LV_OBJ_FLAG_SCROLLABLE);
    static const int8_t KEY[12] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 0, 11 };
    for (int i = 0; i < 12; i++) {
        int k = KEY[i];
        lv_obj_t *b = lv_obj_create(s_keys);
        lv_obj_remove_style_all(b);
        lv_obj_set_size(b, 92, 74);
        lv_obj_set_pos(b, (i % 3) * 100 + 4, (i / 3) * 82 + 4);
        lv_obj_set_style_radius(b, 26, 0);
        lv_obj_set_style_bg_color(b, AOS_C_CARD, 0);
        lv_obj_set_style_bg_opa(b, k < 10 ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_color(b, AOS_C_CARD2, LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
        char t[2] = { (char)('0' + k), 0 };
        lv_obj_center(k < 10 ? aos_label(b, t, aos_font_title, AOS_C_TEXT)
                             : aos_label(b, k == 10 ? AOS_SG_CLOSE : AOS_SG_BACKSPACE_OUTLINE,
                                         &aos_settings_font, AOS_C_DIM));
        aos_make_decorative(b);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        /* PRESSED: four quick taps, none lost to a finger that slides */
        lv_obj_add_event_cb(b, key_cb, k < 10 ? LV_EVENT_PRESSED : LV_EVENT_CLICKED, (void *)(intptr_t)k);
    }
    aos_hal_activity();
}

bool aos_lock_gate(void (*then)(void *arg), void *arg)
{
    if (!aos_lock_locked()) {
        return true;
    }
    s_then = then;
    s_then_arg = arg;
    s_done = NULL;
    pad_open(PAD_UNLOCK);
    return false;
}

void aos_lock_set_new(void (*done)(bool ok))
{
    load();
    s_then = NULL;
    s_done = done;
    pad_open(PAD_NEW);
}

void aos_lock_ask(void (*done)(bool ok))
{
    load();
    s_then = NULL;
    s_done = done;
    pad_open(PAD_ASK);
}

bool aos_lock_pad_visible(void)
{
    return s_pad != NULL;
}

void aos_lock_pad_cancel(void)
{
    if (s_pad) {
        lv_async_call(finish, NULL);
    }
}

void aos_lock_display(bool active)
{
    load();
    if (active) {
        aos_lock_locked();
        s_dim_at = 0;
        return;
    }
    if (!s_dim_at) {
        s_dim_at = aos_hal_uptime_ms() | 1;
    }
    if (s_pad) {
        finish(NULL);
    }
    aos_lock_tick();
}

void aos_lock_tick(void)
{
    aos_lock_locked();
    if (!s_pad) {
        return;
    }
    if (!s_have && s_kind <= PAD_ASK) {     /* the portal took it off */
        finish((void *)1);
        return;
    }
    uint64_t now = aos_hal_uptime_ms();
    int wait = s_kind <= PAD_ASK && now < s_wait_until ? (int)((s_wait_until - now + 999) / 1000) : 0;
    if (wait != s_shown_wait) {
        lv_obj_set_style_opa(s_keys, wait ? LV_OPA_40 : LV_OPA_COVER, 0);
        if (wait) {
            char buf[48];
            snprintf(buf, sizeof buf, _("Esperá %d s"), wait);
            title_paint(buf, AOS_C_ORANGE);
        } else if (s_shown_wait > 0) {
            title_paint(NULL, AOS_C_TEXT);
        }
        s_shown_wait = wait;
    } else if (!wait && s_note_until && now >= s_note_until) {
        title_paint(NULL, AOS_C_TEXT);
    }
}
