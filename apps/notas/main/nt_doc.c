/*
 * AmoledOS - Notas: the file of notes and lists. The format is in nt_doc.h.
 */
#include "nt_doc.h"

#include <string.h>

/* One line of text: [*ls, *le) without CR/LF, and where the next one starts. */
static bool next_line(const char *t, size_t len, size_t pos,
                      size_t *ls, size_t *le, size_t *next)
{
    if (pos >= len) {
        return false;
    }
    size_t e = pos;
    while (e < len && t[e] != '\n') {
        e++;
    }
    *ls   = pos;
    *next = e < len ? e + 1 : e;
    if (e > pos && t[e - 1] == '\r') {
        e--;
    }
    *le = e;
    return true;
}

static bool is_space(char c)
{
    return c == ' ' || c == '\t';
}

static bool is_blank(const char *t, size_t ls, size_t le)
{
    for (size_t i = ls; i < le; i++) {
        if (!is_space(t[i])) {
            return false;
        }
    }
    return true;
}

static char lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

/* Copies [s, e) trimmed into out, cut on a UTF-8 boundary. */
static void copy_trim(char *out, size_t cap, const char *t, size_t s, size_t e)
{
    while (s < e && is_space(t[s])) {
        s++;
    }
    while (e > s && is_space(t[e - 1])) {
        e--;
    }
    size_t n = e - s;
    if (n > cap - 1) {
        n = cap - 1;
        while (n > 0 && ((unsigned char)t[s + n] & 0xC0) == 0x80) {
            n--;            /* do not leave half a character */
        }
    }
    memcpy(out, t + s, n);
    out[n] = '\0';
}

/* A line opening an entry: '#' first. */
static bool is_header(const char *t, size_t ls, size_t le)
{
    return le > ls && t[ls] == '#';
}

enum { TAG_NONE, TAG_LIST, TAG_NOTE };

/* After the '#'s: an optional tag, then the title. */
static int parse_header(const char *t, size_t ls, size_t le, size_t *title_at)
{
    static const struct { const char *word; int tag; } TAGS[] = {
        { "list:", TAG_LIST }, { "lista:", TAG_LIST }, { "liste:", TAG_LIST },
        { "note:", TAG_NOTE }, { "nota:",  TAG_NOTE }, { "notiz:", TAG_NOTE },
    };
    size_t p = ls;
    while (p < le && t[p] == '#') {
        p++;
    }
    while (p < le && is_space(t[p])) {
        p++;
    }
    for (size_t k = 0; k < sizeof TAGS / sizeof TAGS[0]; k++) {
        size_t n = strlen(TAGS[k].word);
        if (p + n > le) {
            continue;
        }
        size_t j = 0;
        while (j < n && lower(t[p + j]) == TAGS[k].word[j]) {
            j++;
        }
        if (j == n) {
            *title_at = p + n;
            return TAGS[k].tag;
        }
    }
    *title_at = p;
    return TAG_NONE;
}

/* A checkbox line: spaces, an optional "- ", "* " or "+ ", then "[ ]" or
 * "[x]" and a space or the end. *box is the offset of what is between the
 * brackets, *content where the item's text starts. */
static bool parse_box(const char *t, size_t ls, size_t le, size_t *box, size_t *content)
{
    size_t p = ls;
    while (p < le && is_space(t[p])) {
        p++;
    }
    if (p + 1 < le && (t[p] == '-' || t[p] == '*' || t[p] == '+') && is_space(t[p + 1])) {
        p += 2;
        while (p < le && is_space(t[p])) {
            p++;
        }
    }
    if (p + 3 > le || t[p] != '[' || t[p + 2] != ']') {
        return false;
    }
    char c = t[p + 1];
    if (c != ' ' && c != 'x' && c != 'X') {
        return false;
    }
    if (p + 3 < le && !is_space(t[p + 3])) {
        return false;
    }
    *box     = p + 1;
    *content = p + 3;
    return true;
}

/* Where the text of a line with no checkbox starts: past a "- " bullet. */
static size_t plain_content(const char *t, size_t ls, size_t le)
{
    size_t p = ls;
    while (p < le && is_space(t[p])) {
        p++;
    }
    if (p + 1 < le && (t[p] == '-' || t[p] == '*' || t[p] == '+') && is_space(t[p + 1])) {
        p += 2;
    }
    return p;
}

static void parse_body(nd_doc_t *d, nd_entry_t *en, int tag,
                       const char *t, size_t bs, size_t be)
{
    size_t ls, le, nx, box, content;

    bool list = (tag == TAG_LIST);
    if (tag == TAG_NONE) {
        for (size_t p = bs; next_line(t, be, p, &ls, &le, &nx); p = nx) {
            if (parse_box(t, ls, le, &box, &content)) {
                list = true;
                break;
            }
        }
    }
    en->is_list = list;

    if (!list) {
        /* the note's text, minus blank lines at both ends */
        size_t first = be, last = bs;
        for (size_t p = bs; next_line(t, be, p, &ls, &le, &nx); p = nx) {
            if (!is_blank(t, ls, le)) {
                if (first == be) {
                    first = ls;
                }
                last = le;
            }
        }
        if (first == be) {
            first = last = bs;
        }
        en->body_start = (uint32_t)first;
        en->body_end   = (uint32_t)last;
        return;
    }

    en->first_item = (uint16_t)d->n_items;
    for (size_t p = bs; next_line(t, be, p, &ls, &le, &nx); p = nx) {
        if (is_blank(t, ls, le)) {
            continue;
        }
        if (d->n_items >= ND_MAX_ITEMS) {
            d->truncated = true;
            break;
        }
        nd_item_t *it = &d->item[d->n_items];
        it->line_start = (uint32_t)ls;
        it->line_end   = (uint32_t)le;
        if (parse_box(t, ls, le, &box, &content)) {
            it->box  = (int32_t)box;
            it->done = t[box] != ' ';
        } else {
            it->box  = -1;
            it->done = false;
            content  = plain_content(t, ls, le);
        }
        copy_trim(it->text, sizeof it->text, t, content, le);
        d->n_items++;
        en->n_items++;
        if (it->done) {
            en->n_done++;
        }
    }
}

int nd_parse(nd_doc_t *d, const char *t, size_t len)
{
    memset(d, 0, sizeof *d);
    size_t pos = 0;
    if (len >= 3 && (unsigned char)t[0] == 0xEF && (unsigned char)t[1] == 0xBB &&
        (unsigned char)t[2] == 0xBF) {
        pos = 3;
    }

    size_t ls, le, nx;
    /* the text before the first header, if there is any */
    size_t bs = pos, p = pos;
    bool   any = false;
    while (next_line(t, len, p, &ls, &le, &nx) && !is_header(t, ls, le)) {
        any = any || !is_blank(t, ls, le);
        p = nx;
    }
    if (any) {
        nd_entry_t *en = &d->entry[d->n_entries++];
        parse_body(d, en, TAG_NONE, t, bs, p);
    }

    /* p is at a header or at the end */
    while (next_line(t, len, p, &ls, &le, &nx)) {
        size_t title_at;
        int tag = parse_header(t, ls, le, &title_at);
        size_t body = nx, q = nx;
        size_t l2, e2, n2;
        while (next_line(t, len, q, &l2, &e2, &n2) && !is_header(t, l2, e2)) {
            q = n2;
        }
        if (d->n_entries >= ND_MAX_ENTRIES) {
            d->truncated = true;
            break;
        }
        nd_entry_t *en = &d->entry[d->n_entries++];
        copy_trim(en->title, sizeof en->title, t, title_at, le);
        parse_body(d, en, tag, t, body, q);
        p = q;
    }
    return d->n_entries;
}

static bool splice(char *buf, size_t *len, size_t cap, size_t at, size_t del,
                   const char *ins, size_t n)
{
    if (at + del > *len || *len - del + n > cap) {
        return false;
    }
    memmove(buf + at + n, buf + at + del, *len - at - del);
    memcpy(buf + at, ins, n);
    *len = *len - del + n;
    return true;
}

bool nd_toggle(const nd_doc_t *d, int e, int i, char *buf, size_t *len, size_t cap)
{
    if (e < 0 || e >= d->n_entries || !d->entry[e].is_list ||
        i < 0 || i >= d->entry[e].n_items) {
        return false;
    }
    const nd_item_t *it = &d->item[d->entry[e].first_item + i];
    if (it->line_end > *len) {
        return false;
    }
    if (it->box >= 0) {
        buf[it->box] = it->done ? ' ' : 'x';
        return true;
    }
    /* a line with no checkbox: "Leche" or "- Leche" becomes "- [x] Leche" */
    size_t content = plain_content(buf, it->line_start, it->line_end);
    return splice(buf, len, cap, it->line_start, content - it->line_start, "- [x] ", 6);
}

int nd_clear_done(const nd_doc_t *d, int e, char *buf, size_t *len)
{
    if (e < 0 || e >= d->n_entries || !d->entry[e].is_list) {
        return 0;
    }
    const nd_entry_t *en = &d->entry[e];
    int n = 0;
    /* from the last up, so that the offsets still to use stay right */
    for (int i = en->n_items - 1; i >= 0; i--) {
        const nd_item_t *it = &d->item[en->first_item + i];
        if (!it->done || it->line_end > *len) {
            continue;
        }
        size_t s = it->line_start, x = it->line_end;
        if (x < *len && buf[x] == '\r') {
            x++;
        }
        if (x < *len && buf[x] == '\n') {
            x++;
        }
        memmove(buf + s, buf + x, *len - x);
        *len -= x - s;
        n++;
    }
    return n;
}

size_t nd_note_text(const nd_doc_t *d, int e, const char *t, char *out, size_t cap)
{
    size_t o = 0;
    if (cap == 0) {
        return 0;
    }
    if (e >= 0 && e < d->n_entries && !d->entry[e].is_list) {
        const nd_entry_t *en = &d->entry[e];
        bool sol = true;            /* at the start of a line */
        for (size_t p = en->body_start; p < en->body_end && o + 1 < cap; p++) {
            char c = t[p];
            if (c == '\r') {
                continue;
            }
            if (sol && c == '\\' && p + 1 < en->body_end && t[p + 1] == '#') {
                sol = false;
                continue;
            }
            sol = (c == '\n');
            out[o++] = c;
        }
        /* cut short: do not end on half a character */
        if (o + 1 >= cap && o > 0 && ((unsigned char)out[o - 1] & 0x80)) {
            size_t k = o - 1;
            while (k > 0 && ((unsigned char)out[k] & 0xC0) == 0x80) {
                k--;
            }
            /* k is the lead byte of the last character: keep it only if whole */
            unsigned char lead = (unsigned char)out[k];
            size_t need = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
            if (o - k < need) {
                o = k;
            }
        }
    }
    out[o] = '\0';
    return o;
}

void nd_fold(char *s)
{
    char *w = s;
    for (const char *r = s; *r;) {
        const unsigned char *u = (const unsigned char *)r;
        if (u[0] == 0xE2 && u[1] == 0x80 && u[2]) {
            const char *rep = NULL;
            switch (u[2]) {
            case 0x90: case 0x91: case 0x92: case 0x93: case 0x94: case 0x95:
                rep = "-"; break;
            case 0x98: case 0x99: case 0x9A: case 0x9B:
                rep = "'"; break;
            case 0x9C: case 0x9D: case 0x9E: case 0x9F:
                rep = "\""; break;
            case 0xA6:
                rep = "..."; break;
            case 0x80: case 0x81: case 0x82: case 0x83: case 0x84: case 0x85:
            case 0x86: case 0x87: case 0x88: case 0x89: case 0x8A: case 0xAF:
                rep = " "; break;
            }
            if (rep) {
                size_t n = strlen(rep);
                memcpy(w, rep, n);
                w += n;
                r += 3;
                continue;
            }
        }
        if (u[0] == 0xE2 && u[1] == 0x88 && u[2] == 0x92) {    /* minus sign */
            *w++ = '-';
            r += 3;
            continue;
        }
        *w++ = *r++;
    }
    *w = '\0';
}

uint32_t nd_hash(const char *p, size_t n)
{
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) {
        h = (h ^ (uint8_t)p[i]) * 16777619u;
    }
    return h;
}
