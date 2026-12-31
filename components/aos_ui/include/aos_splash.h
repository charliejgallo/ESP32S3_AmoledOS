#pragma once

/* The loading screen of a boot that has work to do before the watchface: the
 * name and a bar (docs/FACES.md, "A slow boot"). It exists only when somebody
 * reports progress, so an ordinary boot never shows it. */

#ifdef __cplusplus
extern "C" {
#endif

/* `done` of `total`: the first call puts the screen up. The bar never goes
 * back. Takes the LVGL lock itself. */
void aos_splash_progress(int done, int total);

/* Takes it away, if it is there. With the LVGL lock held. */
void aos_splash_close(void);

#ifdef __cplusplus
}
#endif
