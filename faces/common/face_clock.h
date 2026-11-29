/*
 * AmoledOS - the time over a moving background (v0.18.x).
 *
 * What Rain, Fire and Plasma share, on top of face_common.h: the time and the
 * date as masks, large and centred; the digits again at the scene's
 * resolution (fk.tmask), for a background that wants to light them or burn
 * them; a buffer for the next frame and fk_show(), which sends only the rows
 * that changed (face_draw.h's fd_show). Header-only, like the rest of
 * faces/common.
 *
 * FK_BENCH=1 in the simulator prints, every two seconds, how many of the
 * scene's 224 rows a frame changed and how long the frame took: the rows are
 * what the push to the panel costs on the board.
 */
#pragma once

#include "face_common.h"
#include "face_draw.h"
#include "aos_theme.h"

#include <stdio.h>
#include <string.h>

#ifdef AOS_SIM_BUILTIN
#include <time.h>
#endif

#define FK_TIME_Y   (FC_H / 2 - 16)
#define FK_DATE_Y   (FC_H / 2 + 40)

typedef struct {
    fc_t       fc;
    lv_obj_t  *root;
    bool       aod;
    uint16_t  *work;            /* the next frame */
    uint8_t   *tmask;           /* the digits at half resolution, 0..255 */
    int16_t    tx0, ty0, tx1, ty1;  /* where tmask has something */
    char       last_hhmm[8];
    char       last_date[24];
#ifdef AOS_SIM_BUILTIN
    const char *tag;
    bool       bench;
    uint32_t   b_frames, b_rows, b_us, b_t0, b_start;
#endif
} fk_t;

/* Everything in PSRAM: calloc of more than 1 KB comes from there. */
static inline bool fk_init(fk_t *k, lv_obj_t *root, const char *tag)
{
    (void)tag;
    memset(k, 0, sizeof(*k));
    k->root = root;
    k->work = calloc(FC_SW * FC_SH, sizeof(uint16_t));
    k->tmask = calloc(FC_SW * FC_SH, 1);
    if (!k->work || !k->tmask || !fc_init(&k->fc, root)) {
        free(k->work);
        free(k->tmask);
        k->work = NULL;
        k->tmask = NULL;
        return false;
    }
#ifdef AOS_SIM_BUILTIN
    k->tag = tag;
    k->bench = getenv("FK_BENCH") != NULL;
    k->b_t0 = (uint32_t)aos_hal_uptime_ms();
#endif
    return true;
}

static inline void fk_deinit(fk_t *k)
{
    fc_deinit(&k->fc);
    free(k->work);
    free(k->tmask);
    k->work = NULL;
    k->tmask = NULL;
}

/* The glyph half of the time's mask (face_common.h keeps the glyph in
 * 128..255 and the halo under it), averaged down to the scene. */
static inline void fk_build_tmask(fk_t *k)
{
    memset(k->tmask, 0, FC_SW * FC_SH);
    const fc_mask_t *m = &k->fc.mask[0];
    k->tx0 = k->ty0 = k->tx1 = k->ty1 = 0;
    if (!m->a) {
        return;
    }
    int x0 = LV_MAX(0, m->x / 2), y0 = LV_MAX(0, m->y / 2);
    int x1 = LV_MIN(FC_SW, (m->x + m->w) / 2), y1 = LV_MIN(FC_SH, (m->y + m->h) / 2);
    for (int sy = y0; sy < y1; sy++) {
        for (int sx = x0; sx < x1; sx++) {
            uint32_t acc = 0;
            for (int j = 0; j < 2; j++) {
                int my = 2 * sy + j - m->y;
                if (my < 0 || my >= m->h) continue;
                for (int i = 0; i < 2; i++) {
                    int mx = 2 * sx + i - m->x;
                    if (mx < 0 || mx >= m->w) continue;
                    uint8_t v = m->a[my * m->w + mx];
                    if (v >= 128) acc += (uint32_t)(v - 128) * 2;
                }
            }
            k->tmask[sy * FC_SW + sx] = (uint8_t)LV_MIN(255, acc / 4);
        }
    }
    k->tx0 = (int16_t)x0; k->ty0 = (int16_t)y0;
    k->tx1 = (int16_t)x1; k->ty1 = (int16_t)y1;
}

/* The time and the date, made again when they change (or with 'force': the
 * colours changed). 'see' (0..255) is how opaque the digits are: under 255
 * the background shows through them, the halo stays whole. */
static inline void fk_text(fk_t *k, const struct tm *now, bool force,
                           uint16_t time_col, uint16_t date_col, uint32_t see)
{
    char hhmm[8], date[24];
    snprintf(hhmm, sizeof(hhmm), "%02d:%02d", now->tm_hour, now->tm_min);
    snprintf(date, sizeof(date), "%s %d", aos_day_name(now->tm_wday), now->tm_mday);
    if (force || strcmp(hhmm, k->last_hhmm) != 0) {
        fc_mask_t old = k->fc.mask[0];
        k->fc.mask[0].a = NULL;
        snprintf(k->last_hhmm, sizeof(k->last_hhmm), "%s", hhmm);
        fc_mask_text(&k->fc.mask[0], k->root, hhmm, aos_font_huge, 1.9f,
                     FC_W / 2, FK_TIME_Y, time_col, true);
        fk_build_tmask(k);
        fc_mask_t *m = &k->fc.mask[0];
        if (see < 255 && m->a) {
            for (int i = 0; i < m->w * m->h; i++) {
                uint8_t v = m->a[i];
                if (v >= 128) m->a[i] = (uint8_t)(128 + ((v - 128) * see >> 8));
            }
        }
        fc_present_mask(&k->fc, &old);
        free(old.a);
        fc_present_mask(&k->fc, m);
    }
    if (force || strcmp(date, k->last_date) != 0) {
        fc_mask_t old = k->fc.mask[1];
        k->fc.mask[1].a = NULL;
        snprintf(k->last_date, sizeof(k->last_date), "%s", date);
        fc_mask_text(&k->fc.mask[1], k->root, date, aos_font_body, 1.0f,
                     FC_W / 2, FK_DATE_Y, date_col, true);
        fc_present_mask(&k->fc, &old);
        free(old.a);
        fc_present_mask(&k->fc, &k->fc.mask[1]);
    }
}

#ifdef AOS_SIM_BUILTIN
static inline uint32_t fk_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000000u + ts.tv_nsec / 1000);
}

static inline void fk_bench_begin(fk_t *k)
{
    if (k->bench) k->b_start = fk_us();
}

static inline void fk_bench_end(fk_t *k, int rows)
{
    if (!k->bench || k->aod) {
        return;
    }
    k->b_us += fk_us() - k->b_start;
    k->b_rows += (uint32_t)rows;
    k->b_frames++;
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (now - k->b_t0 >= 2000) {
        printf("[%s] %.1f frames/s, %u rows of %d a frame (%.0f %%), %u us a frame\n",
               k->tag, k->b_frames * 1000.0 / (now - k->b_t0),
               k->b_rows / k->b_frames, FC_SH,
               100.0 * k->b_rows / k->b_frames / FC_SH, k->b_us / k->b_frames);
        k->b_frames = k->b_rows = k->b_us = 0;
        k->b_t0 = now;
    }
}
#else
static inline void fk_bench_begin(fk_t *k)
{
    (void)k;
}
#endif

/* Shows k->work: only the rows that differ from the screen. The caller calls
 * fk_bench_begin() before drawing it, so the bench counts both. */
static inline void fk_show(fk_t *k)
{
#ifdef AOS_SIM_BUILTIN
    int rows = 0;
    if (k->bench) {
        for (int y = 0; y < FC_SH; y++) {
            rows += memcmp(k->fc.small + y * FC_SW, k->work + y * FC_SW, FC_SW * 2) != 0;
        }
    }
#endif
    fd_show(&k->fc, k->work);
#ifdef AOS_SIM_BUILTIN
    fk_bench_end(k, rows);
#endif
}

/* For a background that changes every pixel: drawn straight into the scene
 * (fc.small) by the caller, between fk_bench_begin() and this. */
static inline void fk_show_all(fk_t *k)
{
    fc_present_all(&k->fc);
#ifdef AOS_SIM_BUILTIN
    fk_bench_end(k, FC_SH);
#endif
}

/* The colour of the dimmed time and date: grey, with a hint of 'tint'. */
static inline uint16_t fk_dim_time(uint16_t tint)
{
    return fc_mix(fc_hex(0x9A9A9A), tint, 50);
}

static inline uint16_t fk_dim_date(void)
{
    return fc_hex(0x6A6A6A);
}
