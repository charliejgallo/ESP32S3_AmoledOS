/*
 * Habitos - the data: the habits file, the two record files, the merge and
 * the streaks. No LVGL here: tools/hb_harness.c builds it with plain cc.
 *
 * Three text files in <card>/data, each written by ONE side only:
 *
 *   habitos.txt         the habits. The portal page writes it; the watch only
 *                       creates it, with four examples, when it is missing.
 *   habitos-reloj.txt   what was marked on the watch. Only the watch writes it
 *                       (appends, and now and then compacts it).
 *   habitos-web.txt     what was entered on the page. Only the page writes it.
 *
 * A record is "day habit value stamp", e.g. "2026-12-20 agua 5 20261220143012";
 * the value "-" erases the day. Reading both record files, the record with the
 * later stamp wins for each (habit, day), whichever side wrote it. So neither
 * side ever overwrites the other's file, and nothing is lost when both change
 * things at the same time. The format is mirrored in web/habitos.html.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define HB_MAX_HABITS   16
#define HB_ID_LEN       16
#define HB_NAME_LEN     48
#define HB_UNIT_LEN     16
#define HB_NONE         INT32_MIN   /* no value that day / erased */
#define HB_COLORS       8

enum {
    HB_CHECK = 0,   /* "si":     done or not                      */
    HB_COUNT,       /* "cuenta": +1 per tap, a day counts at goal */
    HB_VALUE,       /* "valor":  a number, like the weight        */
    HB_MOOD,        /* "animo":  1 to 5                            */
    HB_TYPES
};

typedef struct {
    char    id[HB_ID_LEN];
    char    name[HB_NAME_LEN];
    char    unit[HB_UNIT_LEN];
    uint8_t type;
    uint8_t color;      /* 0..7, the palette in hb_color() */
    uint8_t dec;        /* decimals shown, from the step: 0..2 */
    int32_t goal;       /* x100; 0 = none */
    int32_t step;       /* x100; > 0 */
} hb_def_t;

/* A stamp is the local time YYYYMMDD and hhmmss, two integers so that nothing
 * needs 64-bit arithmetic. Later = larger (d, t). */
typedef struct {
    int32_t d;
    int32_t t;
} hb_stamp_t;

typedef struct {
    int32_t    day;     /* days since 1970-01-01 */
    int16_t    habit;   /* index into the definitions; -1 unknown */
    uint8_t    src;     /* HB_SRC_* */
    int32_t    val;     /* x100, or HB_NONE */
    hb_stamp_t stamp;
} hb_rec_t;

enum { HB_SRC_WATCH = 0, HB_SRC_WEB = 1 };

typedef struct {
    hb_rec_t *v;
    int       n;
    int       cap;
} hb_vec_t;

/* The merged state: definitions, and for each habit its records sorted by
 * day, erased days dropped. */
typedef struct {
    hb_def_t defs[HB_MAX_HABITS];
    int      ndefs;
    hb_vec_t recs;
    int      first[HB_MAX_HABITS + 1];   /* habit h is recs.v[first[h] .. first[h+1]) */
} hb_data_t;

/* memory: PSRAM on the board */
void *hb_alloc(size_t n);
void *hb_realloc(void *p, size_t n);
void  hb_free(void *p);

/* dates */
int32_t hb_day(int year, int month, int mday);
void    hb_civil(int32_t day, int *year, int *month, int *mday);
int     hb_wday(int32_t day);                          /* 0 = Sunday */

/* values: x100, written with up to two decimals */
int32_t hb_val_parse(const char *s, const char **end);  /* HB_NONE if not a number */
void    hb_val_fmt(int32_t v, int dec, char *out, size_t n);

/* the habits file */
int    hb_defs_parse(const char *txt, size_t len, hb_def_t *defs, int max);
size_t hb_defs_write(const hb_def_t *defs, int n, char *out, size_t cap);
const char *hb_type_word(int type);                    /* "si", "cuenta"... */
bool   hb_id_ok(const char *id);

/* records */
bool hb_vec_push(hb_vec_t *v, const hb_rec_t *r);
void hb_vec_free(hb_vec_t *v);
/* Appends the records of one file to 'out'. Unknown habits get habit -1.
 * Returns the number of valid lines. */
int  hb_recs_parse(const char *txt, size_t len, const hb_def_t *defs, int ndefs,
                   uint8_t src, hb_vec_t *out);
/* Sorts by (habit, day, stamp) and keeps the last record of each key. Drops
 * unknown habits; with drop_erased also the erased days. */
void hb_recs_reduce(hb_vec_t *v, bool drop_erased);
/* One line per record, "YYYY-MM-DD id value stamp\n". */
size_t hb_rec_line(const hb_rec_t *r, const hb_def_t *defs, char *out, size_t cap);

/* The merged state, from the two reduced record sets. */
void hb_data_build(hb_data_t *d, hb_vec_t *watch, hb_vec_t *web);
void hb_data_free(hb_data_t *d);

int32_t hb_get(const hb_data_t *d, int h, int32_t day);
bool    hb_get_stamp(const hb_data_t *d, int h, int32_t day, hb_stamp_t *out);
void    hb_set(hb_data_t *d, int h, int32_t day, int32_t val, hb_stamp_t stamp);
/* The last value on or before 'day' (for a weight, where to start). */
int32_t hb_last_before(const hb_data_t *d, int h, int32_t day, int32_t *at_day);

/* A stamp that sorts after both 'now' and 'other' (clocks may disagree). */
hb_stamp_t hb_stamp_after(hb_stamp_t now, const hb_stamp_t *other);
int        hb_stamp_cmp(hb_stamp_t a, hb_stamp_t b);

/* Whether the day counts for the streak. */
bool hb_counts(const hb_def_t *def, int32_t val);
/* Days in a row that count, ending today; a day not yet done does not break
 * it until the day is over (so it ends yesterday then). */
int  hb_streak(const hb_data_t *d, int h, int32_t today);
int  hb_best(const hb_data_t *d, int h);

/* The eight colours a habit can take, 0xRRGGBB; the page has the same. */
uint32_t hb_color(int i);
