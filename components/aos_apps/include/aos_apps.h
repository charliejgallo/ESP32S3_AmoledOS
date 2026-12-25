#pragma once
#include "aos_app.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Registers every built-in app with the UI runtime. */
void aos_apps_register_builtin(void);

/* Each app exposes its descriptor+callbacks through this function. */
void aos_app_stopwatch_get(aos_app_t *app);
void aos_app_timer_get(aos_app_t *app);
void aos_app_alarm_get(aos_app_t *app);
void aos_app_photos_get(aos_app_t *app);
void aos_app_activity_get(aos_app_t *app);
void aos_app_flashlight_get(aos_app_t *app);
void aos_app_music_get(aos_app_t *app);
void aos_app_remote_get(aos_app_t *app);
void aos_app_pcremote_get(aos_app_t *app);
void aos_app_pato_get(aos_app_t *app);
void aos_app_link_get(aos_app_t *app);
void aos_app_level_get(aos_app_t *app);
void aos_app_calc_get(aos_app_t *app);
void aos_app_calendar_get(aos_app_t *app);
void aos_app_pomodoro_get(aos_app_t *app);
void aos_app_worldclock_get(aos_app_t *app);
void aos_app_convert_get(aos_app_t *app);
void aos_app_life_get(aos_app_t *app);
void aos_app_notifs_get(aos_app_t *app);
void aos_app_settings_get(aos_app_t *app);

/* The setup assistant (aos_setup.c). check() goes once at boot, with the
 * apps registered: it opens by itself only on a watch nobody has used. */
void aos_setup_check(void);
void aos_setup_open(void);
void aos_setup_close(void);

/* Opens Settings on one of its pages: "wifi", "sound", "display", "update",
 * "menu". Anything else, on the first one. */
void aos_settings_open(const char *page);

/* Looks for a new version once a day and tells, once per version
 * (aos_update_note.c). From the main loop, with the LVGL lock. */
void aos_update_note_tick(void);
bool aos_update_auto(void);
void aos_update_set_auto(bool on);

/* Alarm service: it has to be called periodically from the main loop so the
 * alarms sound even with the app closed. */
void aos_alarm_service_tick(void);

/* The alarms, for the web portal. Six slots; a slot is a minute of the day
 * (0..1439, or -1 for empty) and whether it is enabled. get() reads the stored
 * value; set() stores it and asks the service to reload on its next tick,
 * which is what refreshes the app's list if it is open. Both are safe from
 * any task: they touch NVS, not the table the service checks. */
#define AOS_ALARM_MAX 6
/* 'days' is a seven-bit mask indexed by tm_wday (bit 0 = Sunday); 0x7F is
 * every day. set() refuses a live alarm with no day at all. */
bool aos_alarm_get(int index, int *minute_of_day, bool *enabled, int *days);
bool aos_alarm_set(int index, int minute_of_day, bool enabled, int days);

#ifdef __cplusplus
}
#endif
