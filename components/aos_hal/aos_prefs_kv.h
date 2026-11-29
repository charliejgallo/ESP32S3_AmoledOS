/*
 * AmoledOS - Preferences that did not fit in the NVS (private to the HAL).
 *
 * aos_hal_pref_* writes the NVS first; when the NVS has no room left the
 * value comes here, a file in the internal flash, and is read from here when
 * the NVS does not have it. aos_hal_esp32.c is the only caller. See the top
 * of aos_prefs_kv.c for why.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aos_hal.h"

bool aos_prefs_kv_get_i32(const char *key, int32_t *out);
bool aos_prefs_kv_get_str(const char *key, char *out, size_t out_len);
bool aos_prefs_kv_set_i32(const char *key, int32_t value);
bool aos_prefs_kv_set_str(const char *key, const char *value);
/* Removes the key if the file has it; true when it was there. */
bool aos_prefs_kv_erase(const char *key);
/* Every key the file holds; returns how many. */
int  aos_prefs_kv_foreach(aos_hal_pref_visit_t visit, void *ctx);
/* How many keys live in the file, for the log and /api/status. */
int  aos_prefs_kv_count(void);
