/*
 * AmoledOS - A small key/value file kept in memory. See aos_kvfile.h.
 *
 * Grown out of aos_prefs_kv.c (2026-11-29) on 2026-12-04, when the card
 * apps' preferences left the NVS for a file each on the card: the same
 * format, now for any number of files and built for the simulator too.
 */
#include "aos_kvfile.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
/* PSRAM first: a few hundred keys are a few KB that internal RAM lacks */
static void *kv_alloc(size_t n)
{
    void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : malloc(n);
}
#else
static void *kv_alloc(size_t n)
{
    return malloc(n);
}
#endif

#define LINE_MAX_LEN  (AOS_KV_STR_MAX * 2 + AOS_KV_KEY_MAX + 8)   /* escapes double */

static char *kv_strdup(const char *s)
{
    size_t n = strlen(s) + 1;
    char *d = kv_alloc(n);
    if (d) {
        memcpy(d, s, n);
    }
    return d;
}

aos_kv_entry_t *aos_kvfile_find(aos_kvfile_t *kv, const char *key)
{
    for (int i = 0; i < kv->n; i++) {
        if (strcmp(kv->e[i].key, key) == 0) {
            return &kv->e[i];
        }
    }
    return NULL;
}

static aos_kv_entry_t *add(aos_kvfile_t *kv, const char *key)
{
    if (strlen(key) >= AOS_KV_KEY_MAX || !key[0]) {
        return NULL;
    }
    if (kv->n == kv->cap) {
        int cap = kv->cap ? kv->cap * 2 : 32;
        aos_kv_entry_t *grown = kv_alloc((size_t)cap * sizeof(aos_kv_entry_t));
        if (!grown) {
            return NULL;
        }
        if (kv->e) {
            memcpy(grown, kv->e, (size_t)kv->n * sizeof(aos_kv_entry_t));
            free(kv->e);
        }
        kv->e = grown;
        kv->cap = cap;
    }
    aos_kv_entry_t *e = &kv->e[kv->n++];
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

int aos_kvfile_load(aos_kvfile_t *kv, const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) {
        /* a power cut between removing the old file and the rename */
        char tmp[160];
        snprintf(tmp, sizeof(tmp), "%s.p", path);
        f = fopen(tmp, "r");
        if (!f) {
            return 0;
        }
    }
    char *line = kv_alloc(LINE_MAX_LEN);
    if (!line) {
        fclose(f);
        return 0;
    }
    int read = 0;
    while (fgets(line, LINE_MAX_LEN, f)) {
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
        if (aos_kvfile_find(kv, key)) {
            continue;
        }
        aos_kv_entry_t *e = add(kv, key);
        if (!e) {
            continue;               /* a key too long; or no memory */
        }
        if (line[0] == 'i') {
            e->v = (int32_t)strtol(val, NULL, 10);
        } else {
            unescape(val);
            e->is_str = true;
            e->s = kv_strdup(val);
            if (!e->s) {
                kv->n--;
                continue;
            }
        }
        read++;
    }
    free(line);
    fclose(f);
    return read;
}

bool aos_kvfile_save(const aos_kvfile_t *kv, const char *path)
{
    char tmp[160];
    if ((size_t)snprintf(tmp, sizeof(tmp), "%s.p", path) >= sizeof(tmp)) {
        return false;
    }
    FILE *f = fopen(tmp, "w");
    if (!f) {
        return false;
    }
    bool ok = true;
    for (int i = 0; i < kv->n && ok; i++) {
        const aos_kv_entry_t *e = &kv->e[i];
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
        remove(tmp);
        return false;
    }
    remove(path);
    return rename(tmp, path) == 0;
}

void aos_kvfile_clear(aos_kvfile_t *kv)
{
    for (int i = 0; i < kv->n; i++) {
        free(kv->e[i].s);
    }
    free(kv->e);
    kv->e = NULL;
    kv->n = kv->cap = 0;
}

int aos_kvfile_put_i32(aos_kvfile_t *kv, const char *key, int32_t value)
{
    aos_kv_entry_t *e = aos_kvfile_find(kv, key);
    if (e && !e->is_str && e->v == value) {
        return 0;
    }
    if (!e) {
        e = add(kv, key);
        if (!e) {
            return -1;
        }
    }
    if (e->is_str) {
        free(e->s);
        e->s = NULL;
        e->is_str = false;
    }
    e->v = value;
    return 1;
}

int aos_kvfile_put_str(aos_kvfile_t *kv, const char *key, const char *value)
{
    if (strlen(value) >= AOS_KV_STR_MAX) {
        return -1;
    }
    aos_kv_entry_t *e = aos_kvfile_find(kv, key);
    if (e && e->is_str && strcmp(e->s, value) == 0) {
        return 0;
    }
    char *copy = kv_strdup(value);
    if (!copy) {
        return -1;
    }
    if (!e) {
        e = add(kv, key);
        if (!e) {
            free(copy);
            return -1;
        }
    }
    free(e->s);
    e->s = copy;
    e->is_str = true;
    return 1;
}

bool aos_kvfile_del(aos_kvfile_t *kv, const char *key)
{
    aos_kv_entry_t *e = aos_kvfile_find(kv, key);
    if (!e) {
        return false;
    }
    free(e->s);
    *e = kv->e[--kv->n];
    return true;
}
