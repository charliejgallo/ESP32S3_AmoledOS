/*
 * AmoledOS - Sorteos: the lists of names.
 *
 * The lists live in one plain text file on the card, <data>/sorteos.txt,
 * written by the app's portal page (apps/sorteos/web/sorteos.html) or by hand:
 *
 *     # Family
 *     Ana
 *     Beto
 *
 *     # Five-a-side
 *     ...
 *
 * A line that starts with '#' opens a list and names it; every other non-empty
 * line is a name. Names before the first '#' go to a list with no title (the
 * app shows "Lista"). A list with no names is dropped. Blank lines, a UTF-8
 * BOM, CR before LF and spaces at both ends are ignored. Repeating a name is
 * allowed: it simply has more chances.
 *
 * Plain C, no LVGL and no HAL: it is tested on its own with tools/sl_test.c.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SL_MAX_LISTS    12
#define SL_MAX_NAMES    64          /* per list: the pool is a 64-bit mask */
#define SL_MAX_TOTAL    256         /* names across all lists */
#define SL_NAME_MAX     48          /* bytes with the NUL, cut on a UTF-8 boundary */
#define SL_FILE_MAX     (24 * 1024) /* larger files are read up to here */

typedef struct {
    char     title[SL_NAME_MAX];    /* "" = untitled */
    uint16_t first;                 /* index of its first name in names[] */
    uint8_t  count;                 /* 1..SL_MAX_NAMES */
} sl_list_t;

typedef struct {
    int       n_lists;
    sl_list_t list[SL_MAX_LISTS];
    int       n_names;
    char      names[SL_MAX_TOTAL][SL_NAME_MAX];
    bool      truncated;            /* something did not fit: too many lists or names */
} sl_lists_t;

/* Parses 'len' bytes of text into 'out' (which it clears first). Returns the
 * number of lists. */
int sl_parse(sl_lists_t *out, const char *text, size_t len);

/* Reads and parses a file. Returns the number of lists, 0 if the file does not
 * exist or holds none. 'scratch' is a buffer of at least SL_FILE_MAX + 1
 * bytes, so the caller decides where it lives (PSRAM on the board). */
int sl_load(sl_lists_t *out, const char *path, char *scratch);

/* The i-th name of list l. */
static inline const char *sl_name(const sl_lists_t *s, int l, int i)
{
    return s->names[s->list[l].first + i];
}
