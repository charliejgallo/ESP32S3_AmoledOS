/*
 * AmoledOS - A small key/value file kept in memory (private to the HAL).
 *
 * The engine behind two stores that share one format:
 *  - aos_prefs_kv.c: the preferences the NVS had no room for (SPIFFS);
 *  - aos_app_prefs.c: each card app's preferences, a file per app on the card.
 *
 * The file is small text, one key a line: "i\t<key>\t<value>" or
 * "s\t<key>\t<value>" with \\, \t and \n escaped in strings. It is read once,
 * kept in memory (PSRAM on the board) and rewritten whole on every change:
 * to <file>.p first and then renamed over it, so a power cut leaves the old
 * file or the new one, never half of either. FAT and SPIFFS cannot rename
 * over a file, so the old one is removed first; a cut in between leaves only
 * <file>.p, and load() takes that one.
 *
 * No locking here: each caller holds its own lock. Portable C: the simulator
 * and the Mac bench (tools/test_app_prefs) build it too.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AOS_KV_KEY_MAX  32      /* with the 0; NVS keys are 15 characters at most */
#define AOS_KV_STR_MAX  512     /* with the 0 */

typedef struct {
    char     key[AOS_KV_KEY_MAX];
    bool     is_str;
    int32_t  v;
    char    *s;                 /* when is_str */
} aos_kv_entry_t;

typedef struct {
    aos_kv_entry_t *e;
    int             n, cap;
} aos_kvfile_t;

/* Reads path (or path.p when only that one is there) into kv, which must be
 * empty. Returns how many keys it read; a missing file is 0. */
int  aos_kvfile_load(aos_kvfile_t *kv, const char *path);
/* Writes kv to path through path.p. */
bool aos_kvfile_save(const aos_kvfile_t *kv, const char *path);
/* Frees everything; kv is empty afterwards. */
void aos_kvfile_clear(aos_kvfile_t *kv);

aos_kv_entry_t *aos_kvfile_find(aos_kvfile_t *kv, const char *key);

/* Set a value in memory. 1: changed (save it), 0: it already was that,
 * -1: no room or the key or the string is too long. */
int  aos_kvfile_put_i32(aos_kvfile_t *kv, const char *key, int32_t value);
int  aos_kvfile_put_str(aos_kvfile_t *kv, const char *key, const char *value);
/* Removes the key from memory; true when it was there. */
bool aos_kvfile_del(aos_kvfile_t *kv, const char *key);
