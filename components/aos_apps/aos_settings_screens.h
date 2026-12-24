/*
 * The full-screen dialogs of Settings (aos_app_settings.c) that the setup
 * assistant opens too (aos_setup.c). They hang off lv_layer_top and do not
 * need Settings to be open.
 */
#pragma once

#include <stdbool.h>

void aos_settings_open_calibration(void);   /* the five crosses             */
void aos_settings_open_clock(void);         /* date and time by hand        */
void aos_settings_open_pairing(void);       /* pair the phone               */

bool aos_settings_screen_open(void);        /* one of those is up           */
bool aos_settings_screen_back(void);        /* closes it; false = none was  */
