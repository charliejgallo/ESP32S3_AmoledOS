/*
 * AmoledOS - night mode: warm colours and less light, by the clock.
 *
 * The colours go through the same pass as the accessibility filters
 * (aos_filter.h) and add to whichever is chosen, so they reach every app and
 * face. The light is a share of the person's own brightness, which stays as
 * they left it. While it is on, that pass costs some frames in the games.
 */
#pragma once

#include <stdbool.h>

typedef enum { AOS_NIGHT_OFF = 0, AOS_NIGHT_SCHEDULE, AOS_NIGHT_ALWAYS } aos_night_mode_t;

typedef struct {
    aos_night_mode_t mode;
    int  from, to;              /* minutes of the day; across midnight is fine */
    int  level;                 /* 0 soft, 1 medium, 2 strong */
    bool dim;                   /* and 60 % of the brightness */
} aos_night_cfg_t;

void aos_night_get(aos_night_cfg_t *cfg);
void aos_night_set(const aos_night_cfg_t *cfg);     /* applied at the next tick */
bool aos_night_active(void);
void aos_night_tick(void);
