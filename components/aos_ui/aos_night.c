/* AmoledOS - night mode. See aos_night.h.
 * Preferences: night_mode, night_from, night_to, night_level, night_dim. */
#include "aos_night.h"
#include "aos_hal.h"

#include <time.h>

#define DIM_PERCENT 60

static aos_night_cfg_t s_cfg;
static bool s_loaded, s_active;

static int32_t pref(const char *key, int32_t dflt, int32_t max)
{
    int32_t v;
    return aos_hal_pref_get_i32(key, &v) && v >= 0 && v <= max ? v : dflt;
}

void aos_night_get(aos_night_cfg_t *cfg)
{
    if (!s_loaded) {
        s_cfg.mode  = (aos_night_mode_t)pref("night_mode", AOS_NIGHT_OFF, AOS_NIGHT_ALWAYS);
        s_cfg.from  = (int)pref("night_from", 21 * 60, 1439);
        s_cfg.to    = (int)pref("night_to", 7 * 60, 1439);
        s_cfg.level = (int)pref("night_level", 1, 2);
        s_cfg.dim   = pref("night_dim", 1, 1) != 0;
        s_loaded = true;
    }
    *cfg = s_cfg;
}

void aos_night_set(const aos_night_cfg_t *cfg)
{
    aos_night_cfg_t was;
    aos_night_get(&was);
    s_cfg = *cfg;
    if (was.mode != cfg->mode)   aos_hal_pref_set_i32("night_mode", cfg->mode);
    if (was.from != cfg->from)   aos_hal_pref_set_i32("night_from", cfg->from);
    if (was.to != cfg->to)       aos_hal_pref_set_i32("night_to", cfg->to);
    if (was.level != cfg->level) aos_hal_pref_set_i32("night_level", cfg->level);
    if (was.dim != cfg->dim)     aos_hal_pref_set_i32("night_dim", cfg->dim ? 1 : 0);
}

bool aos_night_active(void)
{
    return s_active;
}

void aos_night_tick(void)
{
    static const int WARM[3] = { 35, 65, 100 };
    aos_night_cfg_t c;
    aos_night_get(&c);
    bool on = c.mode == AOS_NIGHT_ALWAYS;
    if (c.mode == AOS_NIGHT_SCHEDULE && c.from != c.to && aos_hal_time_is_valid()) {
        struct tm t;
        aos_hal_time_now(&t);
        int m = t.tm_hour * 60 + t.tm_min;
        on = c.from < c.to ? m >= c.from && m < c.to : m >= c.from || m < c.to;
    }
    if (on != s_active) {
        s_active = on;
        aos_hal_log("night", on ? "on" : "off");
    }
    aos_hal_display_night(on ? WARM[c.level] : 0, on && c.dim ? DIM_PERCENT : 100);
}
