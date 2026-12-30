/* AmoledOS - the screen of a ringing alarm. See aos_alarm_ui.h.
 *
 * Preferences: alarm_tone, alarm_file, alarm_vol, alarm_snz (minutes),
 * alarm_grad; and snz_until + snz_min, the snoozed one. */
#include "aos_alarm_ui.h"
#include "aos_theme.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_ui.h"

#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define RING_MS         (120 * 1000)
#define RISE_MS         (45 * 1000)
#define AUTO_SNOOZES    3
#define STALE_S         (15 * 60)   /* a snooze this late is not rung */

static lv_obj_t *s_root;
static int       s_minute;          /* the alarm's own time */
static uint64_t  s_since;
static int       s_volume, s_vol_now;
static bool      s_gradual;
static int       s_autos;
static bool      s_snz_loaded;
static volatile int32_t s_snz_until;
static int32_t   s_snz_minute;

static int32_t pref(const char *key, int32_t dflt)
{
    int32_t v;
    return aos_hal_pref_get_i32(key, &v) ? v : dflt;
}

void aos_alarm_cfg_get(aos_alarm_cfg_t *c)
{
    memset(c, 0, sizeof *c);
    c->tone = (int)pref("alarm_tone", 0);
    if (c->tone < 0 || c->tone > AOS_ALARM_TONES) c->tone = 0;
    aos_hal_pref_get_str("alarm_file", c->file, sizeof c->file);
    c->volume = (int)pref("alarm_vol", 80);
    if (c->volume < 5 || c->volume > 100) c->volume = 80;
    c->snooze_min = (int)pref("alarm_snz", 10);
    if (c->snooze_min < 1 || c->snooze_min > 60) c->snooze_min = 10;
    c->gradual = pref("alarm_grad", 1) != 0;
}

void aos_alarm_cfg_set(const aos_alarm_cfg_t *c)
{
    aos_hal_pref_set_i32("alarm_tone", c->tone);
    aos_hal_pref_set_str("alarm_file", c->file);
    aos_hal_pref_set_i32("alarm_vol", c->volume);
    aos_hal_pref_set_i32("alarm_snz", c->snooze_min);
    aos_hal_pref_set_i32("alarm_grad", c->gradual ? 1 : 0);
}

const char *aos_alarm_tone_name(int tone)
{
    switch (tone) {
    case 0:  return _("Clásica");
    case 1:  return _("Campanas");
    case 2:  return _("Amanecer");
    case 3:  return _("Urgente");
    default: return _("Un archivo de la tarjeta");
    }
}

/* ---- the files and the preview -------------------------------------------- */

#define FILES_MAX 80

static int walk(const char *dir, int deep, int left, void (*each)(const char *, void *), void *user)
{
    DIR *d = opendir(dir);
    if (!d) {
        return left;
    }
    struct dirent *e;
    while (left > 0 && (e = readdir(d)) != NULL) {
        char path[160];
        if (e->d_name[0] == '.' ||
            snprintf(path, sizeof path, "%s/%s", dir, e->d_name) >= (int)sizeof path) {
            continue;
        }
        const char *dot = strrchr(e->d_name, '.');
        if (dot && (strcasecmp(dot, ".mp3") == 0 || strcasecmp(dot, ".wav") == 0)) {
            each(path, user);
            left--;
            continue;
        }
        struct stat st;
        if (deep > 0 && stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
            left = walk(path, deep - 1, left, each, user);
        }
    }
    closedir(d);
    return left;
}

void aos_alarm_files(void (*each)(const char *path, void *user), void *user)
{
    const char *root = aos_hal_path_sd_root();
    if (!root) {
        return;
    }
    char dir[96];
    snprintf(dir, sizeof dir, "%s/alarms", root);
    int left = walk(dir, 0, FILES_MAX, each, user);
    snprintf(dir, sizeof dir, "%s/music", root);
    walk(dir, 2, left, each, user);
}

static lv_timer_t *s_preview;

static void preview_end(lv_timer_t *t)
{
    (void)t;
    aos_alarm_preview(NULL);
}

void aos_alarm_preview(const aos_alarm_cfg_t *c)
{
    if (s_preview) {
        lv_timer_delete(s_preview);
        s_preview = NULL;
        if (!s_root) {
            aos_hal_alarm_stop();
        }
    }
    if (!c || s_root) {
        return;
    }
    bool file = c->tone == AOS_ALARM_TONES;
    aos_hal_alarm_start(file ? 0 : c->tone, file ? c->file : NULL, c->volume);
    s_preview = lv_timer_create(preview_end, 3000, NULL);
}

/* ---- the snooze ---------------------------------------------------------- */

static void snooze_load(void)
{
    if (!s_snz_loaded) {
        s_snz_until  = pref("snz_until", 0);
        s_snz_minute = pref("snz_min", 0);
        s_snz_loaded = true;
    }
}

static void snooze_store(int32_t until, int minute)
{
    s_snz_loaded = true;
    s_snz_until  = until;
    s_snz_minute = minute;
    aos_hal_pref_set_i32("snz_until", until);
    aos_hal_pref_set_i32("snz_min", minute);
}

time_t aos_alarm_snoozed_until(void)
{
    snooze_load();
    return (time_t)s_snz_until;
}

void aos_alarm_snooze_cancel(void)
{
    snooze_load();
    if (s_snz_until) {
        snooze_store(0, 0);
        s_autos = 0;
    }
}

/* ---- the screen ---------------------------------------------------------- */

static void time_text(char *out, size_t len, int minute)
{
    char hm[8];
    aos_ui_time_hm(hm, sizeof hm, minute / 60, minute % 60);
    const char *ap = aos_ui_ampm(minute / 60);
    snprintf(out, len, "%s%s%s", hm, ap[0] ? " " : "", ap);
}

static void close_ring(void)
{
    aos_hal_alarm_stop();
    if (s_root) {
        lv_obj_delete(s_root);
        s_root = NULL;
        aos_hal_display_blit_hold(false);
    }
}

static void snooze(bool by_itself)
{
    if (!s_root) {
        return;
    }
    aos_alarm_cfg_t c;
    aos_alarm_cfg_get(&c);
    s_autos = by_itself ? s_autos + 1 : 0;
    time_t until = time(NULL) + c.snooze_min * 60;
    snooze_store((int32_t)until, s_minute);
    close_ring();

    struct tm t;
    localtime_r(&until, &t);
    char at[16], buf[64];
    time_text(at, sizeof at, t.tm_hour * 60 + t.tm_min);
    snprintf(buf, sizeof buf, _("Suena de nuevo a las %s"), at);
    aos_ui_toast(buf, 2500);
    aos_hal_log("alarm", "snoozed %d min%s", c.snooze_min, by_itself ? ", nobody answered" : "");
}

void aos_alarm_ui_snooze(void)
{
    snooze(false);
}

static void snooze_now(void *unused)
{
    (void)unused;
    snooze(false);
}

static void snooze_cb(lv_event_t *e)
{
    (void)e;
    aos_hal_activity();
    lv_async_call(snooze_now, NULL);     /* it deletes this very button */
}

static void stop_now(void *unused)
{
    (void)unused;
    s_autos = 0;
    aos_hal_log("alarm", "stopped");
    close_ring();
}

static void stop_cb(lv_event_t *e)
{
    (void)e;
    aos_hal_activity();
    lv_async_call(stop_now, NULL);
}

bool aos_alarm_ui_ringing(void)
{
    return s_root != NULL;
}

static lv_obj_t *big_button(lv_obj_t *parent, const char *text, const char *sub, lv_color_t color,
                            int32_t h, lv_event_cb_t cb)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, AOS_SCREEN_W - 48, h);
    lv_obj_set_style_radius(b, h / 2 < 34 ? h / 2 : 34, 0);
    lv_obj_set_style_bg_color(b, color, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_70, LV_STATE_PRESSED);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    aos_label(b, text, aos_font_body, AOS_C_TEXT);
    if (sub) {
        aos_label(b, sub, aos_font_small, AOS_C_TEXT);
    }
    aos_make_decorative(b);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    return b;
}

void aos_alarm_ui_ring(int minute)
{
    if (s_root) {
        return;
    }
    aos_alarm_preview(NULL);
    aos_alarm_cfg_t c;
    aos_alarm_cfg_get(&c);
    s_minute = minute;
    if (s_snz_until) {
        snooze_store(0, 0);             /* it rings now, or a newer one does */
    }

    s_root = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_root);
    lv_obj_set_size(s_root, AOS_SCREEN_W, AOS_SCREEN_H);
    lv_obj_set_style_bg_color(s_root, AOS_C_BG, 0);
    lv_obj_set_style_bg_opa(s_root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_CLICKABLE);     /* nothing below gets a touch */

    lv_obj_t *col = lv_obj_create(s_root);
    lv_obj_remove_style_all(col);
    lv_obj_set_size(col, AOS_SCREEN_W, AOS_SCREEN_H - 40);
    lv_obj_center(col);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(col, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(col, LV_OBJ_FLAG_SCROLLABLE);

    char buf[48];
    snprintf(buf, sizeof buf, LV_SYMBOL_BELL "  %s", _("Alarma"));
    aos_label(col, buf, aos_font_body, AOS_C_ORANGE);
    time_text(buf, sizeof buf, minute);
    aos_label(col, buf, aos_font_huge, AOS_C_TEXT);

    snprintf(buf, sizeof buf, _("%d minutos"), c.snooze_min);
    big_button(col, _("Posponer"), buf, AOS_C_ORANGE, 116, snooze_cb);
    big_button(col, _("Apagar"), NULL, AOS_C_CARD2, 72, stop_cb);

    aos_hal_display_blit_hold(true);
    aos_hal_display_on(true);
    aos_hal_activity();

    s_since   = aos_hal_uptime_ms();
    s_volume  = c.volume;
    s_gradual = c.gradual;
    s_vol_now = c.gradual ? 10 : c.volume;
    if (s_vol_now > c.volume) s_vol_now = c.volume;
    bool file = c.tone == AOS_ALARM_TONES;
    aos_hal_alarm_start(file ? 0 : c.tone, file ? c.file : NULL, s_vol_now);
    aos_hal_log("alarm", "ringing: %02d:%02d, tone %d, volume %d%s", minute / 60, minute % 60,
                c.tone, c.volume, c.gradual ? ", rising" : "");
}

void aos_alarm_ui_tick(void)
{
    snooze_load();
    if (!s_root) {
        time_t now = time(NULL);
        if (s_snz_until && aos_hal_time_is_valid() && now >= (time_t)s_snz_until) {
            int minute = (int)s_snz_minute;
            bool stale = now - (time_t)s_snz_until > STALE_S;   /* it was off */
            snooze_store(0, 0);
            if (!stale) {
                aos_alarm_ui_ring(minute);
            }
        }
        return;
    }
    aos_hal_activity();                 /* lit while it rings */
    lv_obj_move_foreground(s_root);
    uint32_t t = (uint32_t)(aos_hal_uptime_ms() - s_since);
    if (s_gradual) {
        int from = s_volume < 10 ? s_volume : 10;
        int v = t >= RISE_MS ? s_volume : from + (int)((uint32_t)(s_volume - from) * t / RISE_MS);
        if (v != s_vol_now) {
            s_vol_now = v;
            aos_hal_alarm_volume(v);
        }
    }
    if (t >= RING_MS) {
        if (s_autos < AUTO_SNOOZES) {
            snooze(true);
        } else {
            aos_hal_log("alarm", "nobody answered: given up");
            stop_now(NULL);
        }
    }
}
