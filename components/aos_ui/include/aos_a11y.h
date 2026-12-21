/*
 * AmoledOS - accessibility (v0.25.0): Settings > Accessibility.
 *
 * Three settings of the system's own screens, kept in NVS:
 *
 *   - high contrast: the secondary text grey (AOS_C_DIM) much lighter, on
 *     the firmware's screens. The card apps and watchfaces keep the grey they
 *     were built with: AOS_C_DIM is a constant for them (AOS_MODULE_BUILD),
 *     so nothing they were built against changes;
 *   - reduce motion: the system's four animations (the launcher, its folders,
 *     the control centre, the face flip) jump to their end;
 *   - the hourly chime: a ding-dong on the hour, and a short tone on the
 *     quarters if asked, by the tone generator, never in do-not-disturb.
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    AOS_CHIME_OFF = 0,
    AOS_CHIME_HOURS,
    AOS_CHIME_QUARTERS,     /* the hours, and a short tone at :15, :30, :45 */
} aos_chime_t;

bool        aos_a11y_contrast(void);
void        aos_a11y_set_contrast(bool on);
bool        aos_a11y_reduce_motion(void);
void        aos_a11y_set_reduce_motion(bool on);
aos_chime_t aos_a11y_chime(void);
void        aos_a11y_set_chime(aos_chime_t mode);

/* An animation's length as the setting wants it: 'ms', or next to nothing
 * with reduced motion. */
uint32_t aos_motion_ms(uint32_t ms);

/* From the main loop, about once a second: rings the chime when it is due. */
void aos_a11y_tick(void);

#ifdef __cplusplus
}
#endif
