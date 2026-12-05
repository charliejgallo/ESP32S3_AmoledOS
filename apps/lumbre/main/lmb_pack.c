/*
 * LUMBRE - the art, read once from lumbre.pak into PSRAM
 *
 * The pack is made by tools/pack.py (its header says the format): sets of
 * frames by name. The whole file (about 1 MB) goes into one PSRAM block and
 * the sets are used in place; a name is looked up once and cached by the
 * caller.
 *
 * Reading a megabyte off the card takes the better part of a second, so it
 * is not done in create(): the app's worker reads it in pieces while the
 * title says so, and returns. The worker lives only for that, with a small
 * stack (it calls fread and nothing else), and is stopped as soon as the
 * file is in.
 */
#include "lmb.h"

#include "aos_hal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
#include "esp_heap_caps.h"
#endif

void *lmb_alloc(size_t n)
{
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
    void *p = heap_caps_malloc(n ? n : 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    void *p = malloc(n ? n : 1);
#endif
    if (p) memset(p, 0, n);
    return p;
}

void lmb_free(void *p)
{
#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
    heap_caps_free(p);
#else
    free(p);
#endif
}

typedef struct {
    char name[24];
    uint32_t off, size;
} dir_t;

static struct {
    uint8_t *data;
    uint32_t size;
    int n;
    const dir_t *dir;
    /* the worker's side: written by it, read by LVGL's task once done */
    FILE *f;
    uint8_t *buf;
    uint32_t len;
    volatile int state;          /* 0 reading, 1 read, -1 failed */
} P;

bool lmb_pack_ok(void)
{
    return P.data != NULL;
}

static void reader(void *arg)
{
    (void)arg;
    uint32_t got = 0;
    while (got < P.len && !aos_hal_worker_should_stop()) {
        uint32_t want = P.len - got > 32768 ? 32768 : P.len - got;
        size_t k = fread(P.buf + got, 1, want, P.f);
        if (!k) break;
        got += (uint32_t)k;
    }
    fclose(P.f);
    P.f = NULL;
    P.state = got == P.len ? 1 : -1;
}

bool lmb_pack_start(void)
{
    if (P.data) {
        P.state = 1;
        return true;
    }
    char path[160];
    snprintf(path, sizeof path, "%s/lumbre.pak", aos_hal_path_apps());
    FILE *f = fopen(path, "rb");
    if (!f) {
        aos_hal_log(LMB_TAG, "no pack at %s", path);
        return false;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 16 || sz > 8 * 1024 * 1024) {
        fclose(f);
        return false;
    }
    P.buf = (uint8_t *)lmb_alloc((size_t)sz);
    if (!P.buf) {
        fclose(f);
        aos_hal_log(LMB_TAG, "no memory for the pack (%ld)", sz);
        return false;
    }
    P.f = f;
    P.len = (uint32_t)sz;
    P.state = 0;
    /* 4 KB of internal stack for about a second: a loop round fread, which
     * goes down through FATFS to the SD driver */
    if (!aos_hal_worker_start("lumbre_pak", reader, NULL, 4096)) {
        reader(NULL);                /* no task to be had: read it here, once */
    }
    return true;
}

int lmb_pack_poll(void)
{
    if (P.data) return 1;
    if (P.state == 0) return 0;
    aos_hal_worker_stop();
    uint8_t *d = P.buf;
    P.buf = NULL;
    uint16_t ver = 0, cnt = 0;
    if (P.state < 0 || !d || memcmp(d, "LUMB", 4) != 0) {
        aos_hal_log(LMB_TAG, "bad pack");
        lmb_free(d);
        return -1;
    }
    memcpy(&ver, d + 4, 2);
    memcpy(&cnt, d + 6, 2);
    if (ver != 2 || 8u + cnt * 32u > P.len) {
        aos_hal_log(LMB_TAG, "pack version %u not known", ver);
        lmb_free(d);
        return -1;
    }
    P.data = d;
    P.size = P.len;
    P.n = cnt;
    P.dir = (const dir_t *)(d + 8);
    aos_hal_log(LMB_TAG, "pack: %d sets, %u KB", cnt, (unsigned)(P.len / 1024));
    return 1;
}

void lmb_pack_free(void)
{
    aos_hal_worker_stop();
    if (P.f) fclose(P.f);
    lmb_free(P.buf);
    lmb_free(P.data);
    memset(&P, 0, sizeof P);
}

const lmb_set_t *lmb_set(const char *name)
{
    if (!P.data) return NULL;
    for (int i = 0; i < P.n; i++) {
        if (strncmp(P.dir[i].name, name, 24) == 0) {
            if (P.dir[i].off + P.dir[i].size > P.size) return NULL;
            return (const lmb_set_t *)(P.data + P.dir[i].off);
        }
    }
    return NULL;
}
