/*
 * AmoledOS - Notas: the file of notes and lists.
 *
 * Everything lives in one plain text file on the card, <data>/notas.txt,
 * written by the app's portal page (apps/notas/web/notas.html), by the watch
 * when an item is ticked, or by hand. It reads as Markdown:
 *
 *     # list: Súper
 *     - [ ] Leche
 *     - [x] Pan
 *
 *     # note: Ideas
 *     Free text, as many lines as it takes.
 *     \# a line of a note that starts with '#' is written with a backslash
 *
 * A line that starts with '#' opens an entry and names it. The tag after the
 * '#', "list:" or "note:" (any case), says what it is; without a tag an entry
 * is a list if any of its lines is a checkbox and a note otherwise. Text
 * before the first '#' is an entry with no title.
 *
 *   - In a list every non-blank line is an item: "- [ ] x", "- [x] x",
 *     "* [ ] x" or "[ ] x" (the x of a ticked one in either case), and any
 *     other line, with or without a "- " bullet, is an item not ticked.
 *   - A note is its lines as they are, blank ones included, minus the blank
 *     lines at both ends; a leading "\#" shows as "#".
 *
 * A UTF-8 BOM and CR before LF are ignored. The parser keeps, for every item,
 * where its line is in the text, so that the watch changes the file by
 * touching only those bytes: ticking an item is one byte, clearing the ticked
 * ones deletes their lines, and the rest of the file - spacing, notes,
 * anything written by hand - stays exactly as it was.
 *
 * Plain C, no LVGL and no HAL: it is tested on its own with tools/nt_test.c.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ND_MAX_ENTRIES  48
#define ND_MAX_ITEMS    600         /* across all lists */
#define ND_TITLE_MAX    64          /* bytes with the NUL, cut on a UTF-8 boundary */
#define ND_ITEM_MAX     160
#define ND_FILE_MAX     (64 * 1024) /* larger files are read up to here */

typedef struct {
    uint32_t line_start;            /* offset of the line in the text */
    uint32_t line_end;              /* its end, before the CR/LF */
    int32_t  box;                   /* offset of the ' ' or 'x' between the brackets, -1 if none */
    bool     done;
    char     text[ND_ITEM_MAX];
} nd_item_t;

typedef struct {
    bool     is_list;
    char     title[ND_TITLE_MAX];   /* "" = untitled */
    uint32_t body_start;            /* notes: the first and past-the-last byte of the text */
    uint32_t body_end;
    uint16_t first_item;            /* lists: index of the first item in items[] */
    uint16_t n_items;
    uint16_t n_done;
} nd_entry_t;

typedef struct {
    int        n_entries;
    nd_entry_t entry[ND_MAX_ENTRIES];
    int        n_items;
    nd_item_t  item[ND_MAX_ITEMS];
    bool       truncated;           /* something did not fit */
} nd_doc_t;

/* Parses 'len' bytes of 'text' into 'out' (cleared first). The offsets it
 * keeps point into 'text', which the caller keeps. Returns the entry count. */
int nd_parse(nd_doc_t *out, const char *text, size_t len);

/* The items of entry e. */
static inline nd_item_t *nd_items(nd_doc_t *d, int e)
{
    return &d->item[d->entry[e].first_item];
}

/* Edits of the text, in a buffer of 'cap' bytes holding '*len'. After any of
 * them the offsets of 'd' are stale: parse again. They return false when the
 * result would not fit or the item is not what it should be. */

/* Ticks or unticks item i of entry e. A line with no checkbox gets one. */
bool nd_toggle(const nd_doc_t *d, int e, int i, char *buf, size_t *len, size_t cap);

/* Deletes the lines of the ticked items of entry e. Returns how many. */
int nd_clear_done(const nd_doc_t *d, int e, char *buf, size_t *len);

/* The text of note e as it is shown: '\#' at a line start becomes '#', CR
 * goes. Writes at most cap bytes with the NUL; returns the length. */
size_t nd_note_text(const nd_doc_t *d, int e, const char *text, char *out, size_t cap);

/* Characters the watch's fonts lack, replaced by ones they have: dashes,
 * curly quotes, the ellipsis, a few bullets and spaces. In place; the result
 * is never longer. */
void nd_fold(char *s);

/* FNV-1a, to tell whether the file changed when its date cannot. */
uint32_t nd_hash(const char *p, size_t n);
