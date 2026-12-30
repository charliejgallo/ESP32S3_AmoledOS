/*
 * AmoledOS - the screen of a ringing alarm: the time, Snooze and Stop.
 *
 * An overlay on lv_layer_top over whatever is open. The app underneath goes
 * on; the ones that draw straight to the panel are held off it meanwhile
 * (aos_hal_display_blit_hold). It rings for two minutes; with no answer it
 * snoozes by itself, three times, and then gives up. The buttons and "back"
 * snooze: only the Stop button stops it. It needs no PIN.
 *
 * Which alarm rings and when is aos_app_alarm.c's; what it sounds like,
 * aos_alarm_snd.c's. Everything here runs with the LVGL lock held, but for
 * the settings and aos_alarm_snoozed_until().
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

#define AOS_ALARM_TONES 4       /* tone 0..3; this value itself: the file */

typedef struct {
    int  tone;                  /* 0..AOS_ALARM_TONES */
    char file[160];             /* a WAV or MP3 of the card, for the last one */
    int  volume;                /* 5..100, apart from the watch's own */
    int  snooze_min;            /* 1..60 */
    bool gradual;               /* from very low up to 'volume' in 45 s */
} aos_alarm_cfg_t;

void        aos_alarm_cfg_get(aos_alarm_cfg_t *cfg);
void        aos_alarm_cfg_set(const aos_alarm_cfg_t *cfg);
const char *aos_alarm_tone_name(int tone);      /* in the interface's language */

/* The card's files an alarm can ring with: /alarms, and /music two folders
 * deep. Up to 80, each as its whole path. */
void aos_alarm_files(void (*each)(const char *path, void *user), void *user);

/* Three seconds of what 'cfg' sounds like, at its volume; NULL cuts it. */
void aos_alarm_preview(const aos_alarm_cfg_t *cfg);

void   aos_alarm_ui_ring(int minute_of_day);
bool   aos_alarm_ui_ringing(void);
void   aos_alarm_ui_snooze(void);
void   aos_alarm_ui_tick(void);

/* A snoozed alarm, 0 when there is none. It survives a restart: the night's
 * deep sleep is one. */
time_t aos_alarm_snoozed_until(void);
void   aos_alarm_snooze_cancel(void);
