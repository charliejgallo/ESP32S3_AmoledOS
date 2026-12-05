/*
 * AmoledOS - Preferences that did not fit in the NVS. See aos_prefs_kv.h.
 *
 * Why it exists (2026-11-29): the NVS partition is 24 KB and the preferences
 * share it with the WiFi and the Bluetooth bonds. By the time the tanda of
 * new apps landed it held 365 keys of ours (Monster Hop alone 95: its
 * stickers and records) and was full: nvs_set_* answered
 * ESP_ERR_NVS_NOT_ENOUGH_SPACE to everything new, and every caller of
 * aos_hal_pref_set_* ignored the false. What showed was a watchface that
 * would not stay chosen - the picker's tick wrote "face", the write failed in
 * silence, and closing the picker went back to the face stored - and, in the
 * log, the WiFi failing to save its own settings. The simulator never saw
 * it: there the preferences are a text file with no limit.
 *
 * Growing the NVS means a new partition table, which only a cable flash
 * writes; a watch that updates itself would never get it. So the HAL keeps a
 * second store, a file in the internal flash's SPIFFS (5 MB, the watchfaces'
 * partition), and aos_hal_esp32.c uses it only when the NVS refuses:
 *
 *  - a write tries the NVS; if that fails, the value goes here and the key
 *    is erased from the NVS, so an older value there does not shadow it -
 *    and erasing frees the NVS a little, for the WiFi;
 *  - a write the NVS takes erases the key from here, so a key lives in one
 *    place only;
 *  - a read tries the NVS and then here.
 *
 * Nothing changes for the apps: same calls, same ABI, no .so rebuilt.
 *
 * The file and its format are aos_kvfile.c's (since 2026-12-04, when the
 * card apps' preferences moved to files of their own with the same engine):
 * read once, kept in PSRAM, rewritten whole on every change through a
 * temporary file. A few hundred keys are a few KB: one SPIFFS write.
 */
#include "aos_prefs_kv.h"

#include <string.h>

#include "aos_kvfile.h"
#include "esp_log.h"
#include "esp_spiffs.h"
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#define TAG         "prefs"
/* The BSP mounts the SPIFFS by its label: esp_spiffs_mounted(NULL) only
 * finds a partition mounted without one, and answered false every time
 * (the first try on the board, 2026-11-29). */
#define KV_LABEL    CONFIG_BSP_SPIFFS_PARTITION_LABEL
#define KV_FILE     "/spiffs/prefs.kv"
/* What the NVS takes: a longer key never reached it, so it stays out of
 * here too, as before the engine allowed 31 characters. */
#define NVS_KEY_MAX 16

static aos_kvfile_t      s_kv;
static bool              s_loaded;
static SemaphoreHandle_t s_lock;
static portMUX_TYPE      s_mux = portMUX_INITIALIZER_UNLOCKED;

static void lock(void)
{
    if (!s_lock) {
        SemaphoreHandle_t m = xSemaphoreCreateMutex();
        taskENTER_CRITICAL(&s_mux);
        if (!s_lock) {
            s_lock = m;
            m = NULL;
        }
        taskEXIT_CRITICAL(&s_mux);
        if (m) {
            vSemaphoreDelete(m);
        }
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
}

static void unlock(void)
{
    xSemaphoreGive(s_lock);
}

/* Reads the file once the SPIFFS is mounted; before that, nothing is here
 * yet and the next call tries again. */
static void load(void)
{
    if (s_loaded || !esp_spiffs_mounted(KV_LABEL)) {
        return;
    }
    s_loaded = true;
    int n = aos_kvfile_load(&s_kv, KV_FILE);
    if (n) {
        ESP_LOGI(TAG, "%d preferences in %s (the NVS had no room for them)", n, KV_FILE);
    }
}

static bool save(void)
{
    if (!esp_spiffs_mounted(KV_LABEL)) {
        return false;
    }
    if (!aos_kvfile_save(&s_kv, KV_FILE)) {
        ESP_LOGE(TAG, "could not write %s", KV_FILE);
        return false;
    }
    return true;
}

bool aos_prefs_kv_get_i32(const char *key, int32_t *out)
{
    lock();
    load();
    aos_kv_entry_t *e = aos_kvfile_find(&s_kv, key);
    bool ok = e && !e->is_str;
    if (ok) {
        *out = e->v;
    }
    unlock();
    return ok;
}

bool aos_prefs_kv_get_str(const char *key, char *out, size_t out_len)
{
    lock();
    load();
    aos_kv_entry_t *e = aos_kvfile_find(&s_kv, key);
    /* the NVS refuses a buffer too short; so does this */
    bool ok = e && e->is_str && strlen(e->s) < out_len;
    if (ok) {
        memcpy(out, e->s, strlen(e->s) + 1);
    }
    unlock();
    return ok;
}

bool aos_prefs_kv_set_i32(const char *key, int32_t value)
{
    if (strlen(key) >= NVS_KEY_MAX) {
        return false;
    }
    lock();
    load();
    int r = aos_kvfile_put_i32(&s_kv, key, value);
    bool ok = r == 0 || (r > 0 && save());
    unlock();
    return ok;
}

bool aos_prefs_kv_set_str(const char *key, const char *value)
{
    if (strlen(key) >= NVS_KEY_MAX) {
        return false;
    }
    lock();
    load();
    int r = aos_kvfile_put_str(&s_kv, key, value);
    bool ok = r == 0 || (r > 0 && save());
    unlock();
    return ok;
}

bool aos_prefs_kv_erase(const char *key)
{
    lock();
    load();
    bool had = aos_kvfile_del(&s_kv, key);
    if (had) {
        save();
    }
    unlock();
    return had;
}

int aos_prefs_kv_foreach(aos_hal_pref_visit_t visit, void *ctx)
{
    lock();
    load();
    int n = 0;
    for (int i = 0; i < s_kv.n; i++) {
        visit(s_kv.e[i].key, s_kv.e[i].is_str, s_kv.e[i].v, s_kv.e[i].s, ctx);
        n++;
    }
    unlock();
    return n;
}

int aos_prefs_kv_count(void)
{
    lock();
    load();
    int n = s_kv.n;
    unlock();
    return n;
}
