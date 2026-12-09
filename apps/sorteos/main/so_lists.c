/*
 * AmoledOS - Sorteos: reading the lists file. The format is in so_lists.h.
 */
#include "so_lists.h"

#include <stdio.h>
#include <string.h>

static bool is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\v' || c == '\f';
}

/* Copies [s, s+n) into dst trimmed, cut so that it fits in SL_NAME_MAX
 * without splitting a UTF-8 sequence. Returns the length written. */
static size_t copy_trimmed(char *dst, const char *s, size_t n)
{
    while (n > 0 && is_space(*s)) {
        s++;
        n--;
    }
    while (n > 0 && is_space(s[n - 1])) {
        n--;
    }
    if (n > SL_NAME_MAX - 1) {
        n = SL_NAME_MAX - 1;
        /* step back over continuation bytes (10xxxxxx) and the lead byte of
         * the sequence they belong to, if it was cut */
        size_t k = n;
        while (k > 0 && ((unsigned char)s[k] & 0xC0) == 0x80) {
            k--;
        }
        n = k;
        while (n > 0 && is_space(s[n - 1])) {
            n--;
        }
    }
    memcpy(dst, s, n);
    dst[n] = '\0';
    return n;
}

/* Closes the list being filled: one with no names is taken back. */
static void close_list(sl_lists_t *out)
{
    if (out->n_lists > 0 && out->list[out->n_lists - 1].count == 0) {
        out->n_lists--;
    }
}

static bool open_list(sl_lists_t *out, const char *title, size_t n)
{
    close_list(out);
    if (out->n_lists >= SL_MAX_LISTS) {
        out->truncated = true;
        return false;
    }
    sl_list_t *l = &out->list[out->n_lists++];
    copy_trimmed(l->title, title, n);
    l->first = (uint16_t)out->n_names;
    l->count = 0;
    return true;
}

int sl_parse(sl_lists_t *out, const char *text, size_t len)
{
    memset(out, 0, sizeof(*out));
    if (!text) {
        return 0;
    }
    if (len >= 3 && (unsigned char)text[0] == 0xEF &&
        (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) {
        text += 3;
        len  -= 3;
    }

    bool accepting = true;      /* false after a list that did not fit */
    size_t i = 0;
    while (i < len) {
        size_t start = i;
        while (i < len && text[i] != '\n') {
            i++;
        }
        const char *line = text + start;
        size_t      n    = i - start;
        i++;                    /* the '\n' */

        while (n > 0 && is_space(*line)) {
            line++;
            n--;
        }
        while (n > 0 && is_space(line[n - 1])) {
            n--;
        }
        if (n == 0) {
            continue;
        }

        if (line[0] == '#') {
            accepting = open_list(out, line + 1, n - 1);
            continue;
        }
        if (!accepting) {
            continue;
        }
        if (out->n_lists == 0 && !open_list(out, "", 0)) {
            accepting = false;
            continue;
        }
        sl_list_t *l = &out->list[out->n_lists - 1];
        if (l->count >= SL_MAX_NAMES || out->n_names >= SL_MAX_TOTAL) {
            out->truncated = true;
            continue;
        }
        if (copy_trimmed(out->names[out->n_names], line, n) == 0) {
            continue;
        }
        out->n_names++;
        l->count++;
    }
    close_list(out);
    return out->n_lists;
}

int sl_load(sl_lists_t *out, const char *path, char *scratch)
{
    memset(out, 0, sizeof(*out));
    FILE *f = fopen(path, "rb");
    if (!f) {
        return 0;
    }
    size_t n = fread(scratch, 1, SL_FILE_MAX, f);
    fclose(f);
    scratch[n] = '\0';
    int lists = sl_parse(out, scratch, n);
    if (n == SL_FILE_MAX) {
        out->truncated = true;      /* the last line may be cut */
    }
    return lists;
}
