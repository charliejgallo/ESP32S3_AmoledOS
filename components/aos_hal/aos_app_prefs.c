/*
 * AmoledOS - Each card app's preferences, in a file of its own on the card.
 *
 * Why (2026-12-04): the NVS is 24 KB shared by the firmware, the WiFi, the
 * Bluetooth bonds and every app. On 2026-11-29 it was full (365 keys of
 * ours, Monster Hop alone 95) and aos_prefs_kv.c started taking what it
 * refused. A card app does not run without the card, so its preferences can
 * live there without losing anything: <card>/data/<app>.prefs, one per app,
 * in aos_kvfile.c's format. The firmware, its own apps and the watchfaces
 * (which must work without a card) stay in the NVS.
 *
 * aos_hal_app_pref_* takes the app's name and otherwise behaves like
 * aos_hal_pref_*. The apps do not call it by hand: built with
 * -DAOS_APP_STORE_ID=<name> (apps/common.cmake), aos_hal.h turns their
 * aos_hal_pref_* into these (docs/internal/PLAN-PREFS-SD.md).
 *
 * - System keys stay in the NVS: keys an app shares with the firmware, the
 *   portal or a watchface. With a copy in the app's file, a change made
 *   elsewhere would never reach it.
 * - Without a card, or with a name that cannot be a file, everything goes to
 *   aos_hal_pref_* as before.
 * - The move is on read: a key the file lacks is looked for with
 *   aos_hal_pref_* (the NVS, then prefs.kv); when it is there it goes to the
 *   file and, once the file is written, it is erased from the NVS. Each
 *   record moves the first time its app reads it, and the NVS empties by
 *   itself. An erase removes the key from both at once, or the old NVS copy
 *   would come back through that same move.
 *
 * Writes are deferred. On the watch a file written on the card costs 75-170
 * ms (measured 2026-12-04: create the temporary, write, close, remove,
 * rename, each a FAT update) against a few ms for an NVS key, and the first
 * version wrote the whole file on every change: Monster Hop moving its 82
 * records on opening was 82 writes, 10.6 s of a frozen screen, and a hand of
 * Blackjack a 120 ms hitch per key. Now a change stays in memory and the
 * file is written once, FLUSH_MS after the last change, from an LVGL timer;
 * 82 records are one write. What is lost in a crash is at most that last
 * half second: the moved keys are erased from the NVS only after their file
 * is written, so a move is never lost, only done again. Power-off, deep
 * sleep, restarts and lending the card to a computer write first
 * (aos_app_prefs_flush()). The simulator and the bench write at once.
 *
 * Kept in memory: the last few apps' files (PSRAM on the board), so reading
 * costs no card access after the first. When the card goes and comes back
 * (aos_app_prefs_forget(), called by the HAL's card code) the copies go.
 */
#include "aos_hal.h"
#include "aos_app_prefs_internal.h"
#include "aos_kvfile.h"

#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#ifdef ESP_PLATFORM
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "lvgl.h"
#define TAG "app_prefs"
#define LOGI(...) ESP_LOGI(TAG, __VA_ARGS__)
#define LOGW(...) ESP_LOGW(TAG, __VA_ARGS__)
#else
#include <pthread.h>
#define LOGI(...) do { fprintf(stderr, "[app_prefs] " __VA_ARGS__); fputc('\n', stderr); } while (0)
#define LOGW(...) LOGI(__VA_ARGS__)
#endif

/* Keys an app shares with the firmware, the portal or a watchface: they stay
 * in the NVS, the one place every side looks. A trailing '#' stands for a
 * number ("rad#": rad0, rad1...). From the key audit of 2026-12-04, every
 * aos_hal_pref_* of the 46 card apps against the firmware and the faces;
 * an app that comes to share a key adds it here, or it moves to the app's
 * file and the other side stops seeing it. */
static const char *const SYSTEM_KEYS[] = {
    "rad#", "rad_art", "rad_gen", "rad_last",   /* Radio: the portal's stations, the player */
    "cam#", "cam_gen",                          /* Cámaras: written by the portal */
    "clima_city", "clima_lat", "clima_lon",     /* Clima, Mapas and the weather face; the portal */
    "cz_list", "cz_gen",                        /* Cotizaciones: the portal */
    "sn_list", "sn_gen",                        /* Sensores: the portal */
    "rc_url", "rc_token", "rc_gen",             /* Remoto and Sensores (Home Assistant): the portal */
};

#define MAX_STORES   4
#define NAME_MAX_LEN 32
#define PATH_MAX_LEN 112
#define FLUSH_MS     500

typedef struct {
    char          name[NAME_MAX_LEN];
    char          path[PATH_MAX_LEN];
    aos_kvfile_t  kv;
    aos_kvfile_t  moved;            /* keys read from the NVS: erase there once written */
    uint32_t      used;             /* for the least recently used to go */
    bool          live;
    bool          dirty;            /* memory has what the file does not */
} store_t;

static store_t  s_store[MAX_STORES];
static uint32_t s_tick;

/* ---- lock ---------------------------------------------------------------- */

#ifdef ESP_PLATFORM
static SemaphoreHandle_t s_lock;
static portMUX_TYPE      s_mux = portMUX_INITIALIZER_UNLOCKED;

static bool lock_wait(TickType_t ticks)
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
    return xSemaphoreTake(s_lock, ticks) == pdTRUE;
}

static void lock(void)   { lock_wait(portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_lock); }
#else
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static void lock(void)   { pthread_mutex_lock(&s_lock); }
static void unlock(void) { pthread_mutex_unlock(&s_lock); }
#endif

/* ---- routing ------------------------------------------------------------- */

static bool is_system_key(const char *key)
{
    for (size_t i = 0; i < sizeof(SYSTEM_KEYS) / sizeof(SYSTEM_KEYS[0]); i++) {
        const char *s = SYSTEM_KEYS[i];
        size_t n = strlen(s);
        if (s[n - 1] != '#') {
            if (strcmp(s, key) == 0) {
                return true;
            }
            continue;
        }
        if (strncmp(s, key, n - 1) != 0 || !key[n - 1]) {
            continue;
        }
        const char *d = key + n - 1;
        while (*d >= '0' && *d <= '9') {
            d++;
        }
        if (!*d) {
            return true;
        }
    }
    return false;
}

/* A module's name, as project_so() gives it: letters, digits, _ and -. No
 * dots and no slashes, so it never leaves data/. */
static bool valid_name(const char *app)
{
    if (!app || !app[0] || strlen(app) >= NAME_MAX_LEN) {
        return false;
    }
    for (const char *c = app; *c; c++) {
        bool ok = (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') ||
                  (*c >= '0' && *c <= '9') || *c == '_' || *c == '-';
        if (!ok) {
            return false;
        }
    }
    return true;
}

/* ---- writing ------------------------------------------------------------- */

#ifdef ESP_PLATFORM
/* What a write costs on the card, in the log: one line every 25 writes and
 * one for a slow write. */
static void save_timed(store_t *st, int64_t us)
{
    static uint32_t n;
    static int64_t total, worst;
    n++;
    total += us;
    if (us > worst) {
        worst = us;
    }
    if (us > 300000) {
        LOGW("%s: %d keys written in %lld ms", st->name, st->kv.n, (long long)(us / 1000));
    }
    if (n % 25 == 1) {
        LOGI("%lu writes, %lld ms on average, %lld at most (%s: %d keys)", (unsigned long)n,
             (long long)(total / n / 1000), (long long)(worst / 1000), st->name, st->kv.n);
    }
}
#endif

/* Writes the store if it changed, then lets the NVS forget what moved.
 * Called with the lock held. */
static bool flush_store(store_t *st)
{
    if (!st->live || !st->dirty) {
        return true;
    }
#ifdef ESP_PLATFORM
    int64_t t0 = esp_timer_get_time();
#endif
    bool ok = aos_kvfile_save(&st->kv, st->path);
#ifdef ESP_PLATFORM
    save_timed(st, esp_timer_get_time() - t0);
#endif
    if (!ok) {
        LOGW("could not write %s", st->path);
        return false;
    }
    st->dirty = false;
    if (st->moved.n) {
        for (int i = 0; i < st->moved.n; i++) {
            aos_hal_pref_erase(st->moved.e[i].key);
        }
        LOGI("%s: %d preferences moved from the NVS to %s", st->name, st->moved.n, st->path);
        aos_kvfile_clear(&st->moved);
    }
    return true;
}

static bool flush_all(void)
{
    bool ok = true;
    for (int i = 0; i < MAX_STORES; i++) {
        ok = flush_store(&s_store[i]) && ok;
    }
    return ok;
}

static void drop(store_t *st)
{
    aos_kvfile_clear(&st->kv);
    aos_kvfile_clear(&st->moved);
    st->live = false;
    st->dirty = false;
}

#ifdef ESP_PLATFORM
static lv_timer_t *s_timer;          /* LVGL's; touched with the display lock */

static void timer_cb(lv_timer_t *t)
{
    lv_timer_pause(t);
    aos_app_prefs_flush();
}

static void on_restart(void)
{
    /* esp_restart() from anywhere (an OTA, the portal): write what is
     * pending, unless someone holds the lock; a restart must not hang */
    if (lock_wait(pdMS_TO_TICKS(500))) {
        flush_all();
        unlock();
    }
}

/* Writes in FLUSH_MS, counting again from now. Called WITHOUT our lock: the
 * timer's callback takes it from the LVGL task, so a caller holding ours
 * while it waits for the display lock could deadlock with it. */
static bool arm(void)
{
    if (!aos_hal_lock(1000)) {
        return aos_app_prefs_flush();       /* the display is stuck: write now */
    }
    if (!s_timer) {
        s_timer = lv_timer_create(timer_cb, FLUSH_MS, NULL);
        esp_register_shutdown_handler(on_restart);
    }
    bool ok = s_timer != NULL;
    if (ok) {
        lv_timer_reset(s_timer);
        lv_timer_resume(s_timer);
    }
    aos_hal_unlock();
    return ok || aos_app_prefs_flush();
}
#else
bool aos_app_prefs_defer;            /* the bench's switch: see the header */

static bool arm(void)
{
    return aos_app_prefs_defer ? true : aos_app_prefs_flush();
}

void aos_app_prefs_crash(void)
{
    lock();
    for (int i = 0; i < MAX_STORES; i++) {
        drop(&s_store[i]);
    }
    unlock();
}
#endif

bool aos_app_prefs_flush(void)
{
    lock();
    bool ok = flush_all();
    unlock();
    return ok;
}

void aos_app_prefs_forget(void)
{
    lock();
    for (int i = 0; i < MAX_STORES; i++) {
        if (s_store[i].live) {
            flush_store(&s_store[i]);       /* if the card is still there */
            drop(&s_store[i]);
        }
    }
    unlock();
}

/* ---- the stores ---------------------------------------------------------- */

/* The app's file, loaded; NULL when it goes to the NVS instead (no card, a
 * name that cannot be a file). Called with the lock held. */
static store_t *open_store(const char *app)
{
    const char *root = aos_hal_path_sd_root();
    if (!root || !valid_name(app)) {
        return NULL;
    }
    char path[PATH_MAX_LEN];
    if ((size_t)snprintf(path, sizeof(path), "%s/data/%s.prefs", root, app) >= sizeof(path)) {
        return NULL;
    }
    store_t *lru = &s_store[0];
    for (int i = 0; i < MAX_STORES; i++) {
        store_t *st = &s_store[i];
        if (st->live && strcmp(st->name, app) == 0) {
            if (strcmp(st->path, path) == 0) {
                st->used = ++s_tick;
                return st;
            }
            drop(st);               /* the card moved: read it again */
        }
        if (!st->live) {
            lru = st;
        } else if (lru->live && st->used < lru->used) {
            lru = st;
        }
    }
    if (lru->live) {
        flush_store(lru);
        drop(lru);
    }
    char dir[PATH_MAX_LEN];
    snprintf(dir, sizeof(dir), "%s/data", root);
    mkdir(dir, 0777);               /* there already, most of the time */
    snprintf(lru->name, sizeof(lru->name), "%s", app);
    snprintf(lru->path, sizeof(lru->path), "%s", path);
    int n = aos_kvfile_load(&lru->kv, path);
    if (n) {
        LOGI("%s: %d preferences in %s", app, n, path);
    }
    lru->live = true;
    lru->used = ++s_tick;
    return lru;
}

/* ---- the API ------------------------------------------------------------- */

bool aos_hal_app_pref_get_i32(const char *app, const char *key, int32_t *out)
{
    if (is_system_key(key)) {
        return aos_hal_pref_get_i32(key, out);
    }
    lock();
    store_t *st = open_store(app);
    if (!st) {
        unlock();
        return aos_hal_pref_get_i32(key, out);
    }
    aos_kv_entry_t *e = aos_kvfile_find(&st->kv, key);
    if (e) {
        bool ok = !e->is_str;
        if (ok) {
            *out = e->v;
        }
        unlock();
        return ok;
    }
    /* not in the file yet: maybe in the NVS, from before the move */
    int32_t v;
    bool ok = aos_hal_pref_get_i32(key, &v);
    bool moved = false;
    if (ok) {
        *out = v;
        if (aos_kvfile_put_i32(&st->kv, key, v) > 0) {
            aos_kvfile_put_i32(&st->moved, key, 0);
            st->dirty = moved = true;
        }
    }
    unlock();
    if (moved) {
        arm();
    }
    return ok;
}

bool aos_hal_app_pref_get_str(const char *app, const char *key, char *out, size_t out_len)
{
    if (is_system_key(key)) {
        return aos_hal_pref_get_str(key, out, out_len);
    }
    lock();
    store_t *st = open_store(app);
    if (!st) {
        unlock();
        return aos_hal_pref_get_str(key, out, out_len);
    }
    aos_kv_entry_t *e = aos_kvfile_find(&st->kv, key);
    if (e) {
        /* like the NVS: a buffer too short is a failure, not a cut string */
        bool ok = e->is_str && strlen(e->s) < out_len;
        if (ok) {
            memcpy(out, e->s, strlen(e->s) + 1);
        }
        unlock();
        return ok;
    }
    bool ok = aos_hal_pref_get_str(key, out, out_len);
    bool moved = false;
    if (ok && aos_kvfile_put_str(&st->kv, key, out) > 0) {
        aos_kvfile_put_i32(&st->moved, key, 0);
        st->dirty = moved = true;
    }
    unlock();
    if (moved) {
        arm();
    }
    return ok;
}

/* r is aos_kvfile_put_*'s: 1 changed, 0 the same, -1 refused. */
static bool after_set(store_t *st, int r)
{
    if (r > 0) {
        st->dirty = true;
    }
    unlock();
    return r == 0 || (r > 0 && arm());
}

bool aos_hal_app_pref_set_i32(const char *app, const char *key, int32_t value)
{
    if (is_system_key(key)) {
        return aos_hal_pref_set_i32(key, value);
    }
    lock();
    store_t *st = open_store(app);
    if (!st) {
        unlock();
        return aos_hal_pref_set_i32(key, value);
    }
    return after_set(st, aos_kvfile_put_i32(&st->kv, key, value));
}

bool aos_hal_app_pref_set_str(const char *app, const char *key, const char *value)
{
    if (is_system_key(key)) {
        return aos_hal_pref_set_str(key, value);
    }
    lock();
    store_t *st = open_store(app);
    if (!st) {
        unlock();
        return aos_hal_pref_set_str(key, value);
    }
    return after_set(st, aos_kvfile_put_str(&st->kv, key, value));
}

bool aos_hal_app_pref_erase(const char *app, const char *key)
{
    if (is_system_key(key)) {
        return aos_hal_pref_erase(key);
    }
    lock();
    store_t *st = open_store(app);
    bool had = false;
    if (st) {
        aos_kvfile_del(&st->moved, key);
        had = aos_kvfile_del(&st->kv, key);
        if (had) {
            st->dirty = true;
        }
    }
    unlock();
    /* and any copy from before the move, at once: the next read would bring
     * it back */
    bool nvs = aos_hal_pref_erase(key);
    if (had) {
        had = arm();
    }
    return had || nvs;
}

int aos_hal_app_pref_foreach(aos_hal_app_pref_visit_t visit, void *ctx)
{
    const char *root = aos_hal_path_sd_root();
    if (!root) {
        return 0;
    }
    aos_app_prefs_flush();          /* the files say what memory says */
    char path[PATH_MAX_LEN];
    snprintf(path, sizeof(path), "%s/data", root);
    DIR *dir = opendir(path);
    if (!dir) {
        return 0;
    }
    int n = 0;
    struct dirent *de;
    while ((de = readdir(dir)) != NULL) {
        char app[NAME_MAX_LEN];
        size_t len = strlen(de->d_name);
        if (len <= 6 || len - 6 >= sizeof(app) || strcmp(de->d_name + len - 6, ".prefs") != 0) {
            continue;
        }
        memcpy(app, de->d_name, len - 6);
        app[len - 6] = 0;
        if (!valid_name(app)) {
            continue;
        }
        /* read apart from the stores: visit() may be slow (the portal sends
         * as it goes) and the apps must not wait for it */
        aos_kvfile_t kv = { 0 };
        snprintf(path, sizeof(path), "%s/data/%s.prefs", root, app);
        aos_kvfile_load(&kv, path);
        for (int i = 0; i < kv.n; i++) {
            visit(app, kv.e[i].key, kv.e[i].is_str, kv.e[i].v, kv.e[i].s, ctx);
            n++;
        }
        aos_kvfile_clear(&kv);
    }
    closedir(dir);
    return n;
}
