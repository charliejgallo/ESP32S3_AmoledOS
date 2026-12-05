/*
 * AmoledOS - The card apps' preference files (private to the HAL).
 * See aos_app_prefs.c.
 */
#pragma once

#include <stdbool.h>

/* Writes what is waiting to be written. The board writes FLUSH_MS after the
 * last change; the HAL calls this before a power-off, a deep sleep, a
 * restart and lending the card to a computer. True when everything is on
 * the card. */
bool aos_app_prefs_flush(void);

/* The card went away or came back: write what is pending if it still can,
 * and drop the copies kept in memory; the next read loads the file again.
 * The board's card code calls it. */
void aos_app_prefs_forget(void);

#ifndef ESP_PLATFORM
/* The simulator and the bench write at once; the bench sets this to keep
 * the writes in memory, as the board does, until aos_app_prefs_flush(). */
extern bool aos_app_prefs_defer;
/* The bench's power cut: what is in memory goes, written or not. */
void aos_app_prefs_crash(void);
#endif
