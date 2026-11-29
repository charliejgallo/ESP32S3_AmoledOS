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
 * The file is small text, one key a line: "i\t<key>\t<value>" or
 * "s\t<key>\t<value>" with \\, \t and \n escaped in strings. It is read once,
 * kept in PSRAM, and rewritten whole on every change (to <file>.p and then
 * renamed over it), so a power cut leaves the old file or the new one, never
 * half of either. A few hundred keys are a few KB: one SPIFFS write.
 */
#include "aos_prefs_kv.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_spiffs.h"
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#define TAG         "prefs"
/* The BSP mounts the SPIFFS by its label: esp_spiffs_mounted(KV_LABEL) only
 * finds a partition mounted without one, and answered false every time
 * (the first try on the board, 2026-11-29). */
#define KV_LABEL    CONFIG_BSP_SPIFFS_PARTITION_LABEL
#define KV_FILE     "/spiffs/prefs.kv"
#define KV_TMP      "/spiffs/prefs.kv.p"
#define KEY_MAX     16          /* NVS keys are 15 characters at most */
#define STR_MAX     512

typedef struct {
    char     key[KEY_MAX];
    bool     is_str;
    int32_t  v;
    char    *s;                 /* PSRAM, when is_str */
} kv_t;

static kv_t             *s_kv;      /* PSRAM */
static int               s_n, s_cap;
static bool              s_loaded;
static SemaphoreHandle_t s_lock;
static portMUX_TYPE      s_mux = portMUX_INITIALIZER_UNLOCKED;

static void *psram_alloc(size_t n)
{
    return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

static char *psram_strdup(const char *s)
{
    size_t n = strlen(s) + 1;
    char *d = psram_alloc(n);
    if (d) {
        memcpy(d, s, n);
    }
    return d;
}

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

static kv_t *find(const char *key)
{
    for (int i = 0; i < s_n; i++) {
        if (strcmp(s_kv[i].key, key) == 0) {
            return &s_kv[i];
        }
    }
    return NULL;
}

static kv_t *add(const char *key)
{
    if (strlen(key) >= KEY_MAX) {
        return NULL;
    }
    if (s_n == s_cap) {
        int cap = s_cap ? s_cap * 2 : 32;
        kv_t *grown = psram_alloc((size_t)cap * sizeof(kv_t));
        if (!grown) {
            return NULL;
        }
        if (s_kv) {
            memcpy(grown, s_kv, (size_t)s_n * sizeof(kv_t));
            free(s_kv);
        }
        s_kv = grown;
        s_cap = cap;
    }
    kv_t *e = &s_kv[s_n++];
    memset(e, 0, sizeof(*e));
    snprintf(e->key, sizeof(e->key), "%s", key);
    return e;
}

/* Unescapes \\ \t \n in place. */
static void unescape(char *s)
{
    char *w = s;
    for (char *r = s; *r; r++) {
        if (*r == '\\' && r[1]) {
            r++;
            *w++ = *r == 't' ? '\t' : *r == 'n' ? '\n' : *r;
        } else {
            *w++ = *r;
        }
    }
    *w = 0;
}

/* Reads the file once the SPIFFS is mounted; before that, nothing is here
 * yet and the next call tries again. */
static void load(void)
{
    if (s_loaded) {
        return;
    }
    if (!esp_spiffs_mounted(KV_LABEL)) {
        return;
    }
    s_loaded = true;
    FILE *f = fopen(KV_FILE, "r");
    if (!f) {
        return;
    }
    char *line = psram_alloc(STR_MAX + KEY_MAX + 8);
    if (!line) {
        fclose(f);
        return;
    }
    while (fgets(line, STR_MAX + KEY_MAX + 8, f)) {
        size_t l = strlen(line);
        if (l && line[l - 1] == '\n') {
            line[--l] = 0;
        }
        char *t1 = strchr(line, '\t');
        char *t2 = t1 ? strchr(t1 + 1, '\t') : NULL;
        if (!t1 || !t2 || (line[0] != 'i' && line[0] != 's') || t1 != line + 1) {
            continue;
        }
        *t2 = 0;
        const char *key = t1 + 1;
        char *val = t2 + 1;
        if (find(key)) {
            continue;
        }
        kv_t *e = add(key);
        if (!e) {
            break;
        }
        if (line[0] == 'i') {
            e->v = (int32_t)strtol(val, NULL, 10);
        } else {
            unescape(val);
            e->is_str = true;
            e->s = psram_strdup(val);
            if (!e->s) {
                s_n--;
            }
        }
    }
    free(line);
    fclose(f);
    ESP_LOGI(TAG, "%d preferences in %s (the NVS had no room for them)", s_n, KV_FILE);
}

static bool save(void)
{
    if (!esp_spiffs_mounted(KV_LABEL)) {
        return false;
    }
    FILE *f = fopen(KV_TMP, "w");
    if (!f) {
        ESP_LOGE(TAG, "could not write %s: %s", KV_TMP, strerror(errno));
        return false;
    }
    bool ok = true;
    for (int i = 0; i < s_n && ok; i++) {
        kv_t *e = &s_kv[i];
        if (!e->is_str) {
            ok = fprintf(f, "i\t%s\t%ld\n", e->key, (long)e->v) > 0;
            continue;
        }
        ok = fprintf(f, "s\t%s\t", e->key) > 0;
        for (const char *c = e->s; ok && *c; c++) {
            if (*c == '\\' || *c == '\t' || *c == '\n') {
                ok = fputc('\\', f) != EOF &&
                     fputc(*c == '\t' ? 't' : *c == '\n' ? 'n' : '\\', f) != EOF;
            } else {
                ok = fputc(*c, f) != EOF;
            }
        }
        ok = ok && fputc('\n', f) != EOF;
    }
    if (fclose(f) != 0) {
        ok = false;
    }
    if (!ok) {
        remove(KV_TMP);
        ESP_LOGE(TAG, "could not write %s", KV_TMP);
        return false;
    }
    remove(KV_FILE);
    if (rename(KV_TMP, KV_FILE) != 0) {
        ESP_LOGE(TAG, "could not rename %s: %s", KV_TMP, strerror(errno));
        return false;
    }
    return true;
}

bool aos_prefs_kv_get_i32(const char *key, int32_t *out)
{
    lock();
    load();
    kv_t *e = find(key);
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
    kv_t *e = find(key);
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
    lock();
    load();
    kv_t *e = find(key);
    if (e && !e->is_str && e->v == value) {
        unlock();
        return true;                /* nothing to write */
    }
    if (!e) {
        e = add(key);
    }
    bool ok = false;
    if (e) {
        if (e->is_str) {
            free(e->s);
            e->s = NULL;
            e->is_str = false;
        }
        e->v = value;
        ok = save();
    }
    unlock();
    return ok;
}

bool aos_prefs_kv_set_str(const char *key, const char *value)
{
    if (strlen(value) >= STR_MAX) {
        return false;
    }
    lock();
    load();
    kv_t *e = find(key);
    if (e && e->is_str && strcmp(e->s, value) == 0) {
        unlock();
        return true;
    }
    char *copy = psram_strdup(value);
    bool ok = false;
    if (copy) {
        if (!e) {
            e = add(key);
        }
        if (e) {
            free(e->s);
            e->s = copy;
            e->is_str = true;
            ok = save();
        } else {
            free(copy);
        }
    }
    unlock();
    return ok;
}

bool aos_prefs_kv_erase(const char *key)
{
    lock();
    load();
    kv_t *e = find(key);
    bool had = e != NULL;
    if (had) {
        free(e->s);
        *e = s_kv[--s_n];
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
    for (int i = 0; i < s_n; i++) {
        visit(s_kv[i].key, s_kv[i].is_str, s_kv[i].v, s_kv[i].s, ctx);
        n++;
    }
    unlock();
    return n;
}

int aos_prefs_kv_count(void)
{
    lock();
    load();
    int n = s_n;
    unlock();
    return n;
}
