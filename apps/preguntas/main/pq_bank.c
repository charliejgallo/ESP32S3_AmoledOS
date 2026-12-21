/*
 * AmoledOS - Preguntas: the question bank, and which question comes next.
 *
 * The pack (tools/mk_pack.py writes it):
 *
 *     0   "PRG1"
 *     4   u8 the number of languages, then 3 bytes of zero
 *     8   per language 12 bytes: code[2], u16 questions, u32 offset, u32 size
 *         (little-endian; offset from the start of the file)
 *
 * and each language's section is its questions file as written, one per line:
 *
 *     cat|question|right answer|wrong|wrong|wrong
 *
 * Only the watch's language is read, into one PSRAM block that is split in
 * place: every '|' and '\n' becomes a '\0' and the items point into it.
 */
#include "pq_bank.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *const PQ_CAT_CODE[PQ_CATS] = { "geo", "sci", "his", "dep", "art", "nat", "tec" };

static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

static int cat_of(const char *s)
{
    for (int i = 0; i < PQ_CATS; i++) {
        if (!strcmp(s, PQ_CAT_CODE[i])) {
            return i;
        }
    }
    return -1;
}

/* splits the section into items; lines that are not six fields are skipped */
static void split(pq_bank_t *b, char *s, char *end, int cap)
{
    while (s < end && b->count < cap) {
        char *nl = memchr(s, '\n', (size_t)(end - s));
        char *line_end = nl ? nl : end;
        *line_end = '\0';
        char *f[6];
        int n = 0;
        char *p = s;
        f[n++] = p;
        while (n < 6 && (p = strchr(p, '|')) != NULL) {
            *p++ = '\0';
            f[n++] = p;
        }
        if (line_end > s && line_end[-1] == '\r') {
            line_end[-1] = '\0';
        }
        int c = n == 6 ? cat_of(f[0]) : -1;
        if (c >= 0 && f[1][0] && f[2][0] && f[3][0] && f[4][0] && f[5][0]) {
            pq_item_t *it = &b->item[b->count++];
            it->cat = (uint8_t)c;
            it->q = f[1];
            for (int k = 0; k < 4; k++) {
                it->a[k] = f[2 + k];
            }
            b->per_cat[c]++;
        }
        s = line_end + 1;
    }
}

bool pq_bank_load(pq_bank_t *b, const char *path, const char *want)
{
    memset(b, 0, sizeof *b);
    FILE *f = fopen(path, "rb");
    if (!f) {
        return false;
    }
    uint8_t h[8 + 12 * PQ_LANGS];
    if (fread(h, 1, 8, f) != 8 || memcmp(h, "PRG1", 4) || h[4] < 1) {
        fclose(f);
        return false;
    }
    int n = h[4] > PQ_LANGS ? PQ_LANGS : h[4];
    if (fread(h + 8, 1, (size_t)12 * n, f) != (size_t)12 * n) {
        fclose(f);
        return false;
    }
    int pick = -1, es = -1;
    for (int i = 0; i < n; i++) {
        const uint8_t *e = h + 8 + 12 * i;
        b->langs[i][0] = (char)e[0];
        b->langs[i][1] = (char)e[1];
        b->langs[i][2] = '\0';
        if (want && want[0] == e[0] && want[1] == e[1]) {
            pick = i;
        }
        if (e[0] == 'e' && e[1] == 's') {
            es = i;
        }
    }
    b->nlangs = n;
    if (pick < 0) {
        pick = es >= 0 ? es : 0;
    }
    const uint8_t *e = h + 8 + 12 * pick;
    uint32_t off = rd32(e + 4), size = rd32(e + 8);
    int cap = rd16(e + 2);
    if (size == 0 || size > 512 * 1024 || cap == 0) {
        fclose(f);
        return false;
    }
    if (cap > PQ_MAX_Q) {
        cap = PQ_MAX_Q;
    }
    b->text = malloc(size + 1);
    b->item = malloc(sizeof(pq_item_t) * (size_t)cap);
    if (!b->text || !b->item || fseek(f, (long)off, SEEK_SET) || fread(b->text, 1, size, f) != size) {
        fclose(f);
        pq_bank_free(b);
        return false;
    }
    fclose(f);
    b->text[size] = '\0';
    uint32_t hash = 2166136261u;            /* FNV-1a, before the split */
    for (uint32_t i = 0; i < size; i++) {
        hash = (hash ^ (uint8_t)b->text[i]) * 16777619u;
    }
    b->hash = hash;
    memcpy(b->code, b->langs[pick], 3);
    split(b, b->text, b->text + size, cap);
    if (b->count == 0) {
        pq_bank_free(b);
        return false;
    }
    return true;
}

void pq_bank_free(pq_bank_t *b)
{
    free(b->text);
    free(b->item);
    b->text = NULL;
    b->item = NULL;
    b->count = 0;
}

/* ------------------------------------------------------------------------ */

uint32_t pq_rand(pq_pick_t *p)
{
    uint32_t x = p->rng;               /* xorshift32 */
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    p->rng = x;
    return x;
}

void pq_pick_init(pq_pick_t *p, uint32_t seed)
{
    memset(p, 0, sizeof *p);
    p->rng = seed ? seed : 0x9E3779B9u;
}

void pq_pick_new_game(pq_pick_t *p)
{
    memset(p->used, 0, sizeof p->used);
}

#define BIT(a, i)   ((a)[(i) >> 5] & (1u << ((i) & 31)))
#define SET(a, i)   ((a)[(i) >> 5] |= (1u << ((i) & 31)))
#define CLR(a, i)   ((a)[(i) >> 5] &= ~(1u << ((i) & 31)))

static bool in_cat(const pq_bank_t *b, int i, int cat)
{
    return cat == PQ_MIX || b->item[i].cat == cat;
}

int pq_pick_next(pq_pick_t *p, const pq_bank_t *b, int cat)
{
    int fresh = 0, left = 0;
    for (int i = 0; i < b->count; i++) {
        if (in_cat(b, i, cat) && !BIT(p->used, i)) {
            left++;
            if (!BIT(p->seen, i)) {
                fresh++;
            }
        }
    }
    if (left == 0) {
        return -1;
    }
    if (fresh == 0) {
        /* all of the category seen: its history starts over (what this game
         * showed stays marked, so it does not come back right away) */
        for (int i = 0; i < b->count; i++) {
            if (in_cat(b, i, cat) && !BIT(p->used, i)) {
                CLR(p->seen, i);
            }
        }
        fresh = left;
    }
    int k = (int)(pq_rand(p) % (uint32_t)fresh);
    for (int i = 0; i < b->count; i++) {
        if (in_cat(b, i, cat) && !BIT(p->used, i) && !BIT(p->seen, i)) {
            if (k-- == 0) {
                SET(p->seen, i);
                SET(p->used, i);
                return i;
            }
        }
    }
    return -1;
}

static const char HEX[] = "0123456789abcdef";

void pq_seen_save(const pq_pick_t *p, const pq_bank_t *b, char *out, int out_len)
{
    int n = snprintf(out, (size_t)out_len, "%08lx:", (unsigned long)b->hash);
    int digits = (b->count + 3) / 4;
    for (int d = 0; d < digits && n < out_len - 1; d++) {
        int v = 0;
        for (int k = 0; k < 4; k++) {
            int i = d * 4 + k;
            if (i < b->count && BIT(p->seen, i)) {
                v |= 1 << k;
            }
        }
        out[n++] = HEX[v];
    }
    out[n < out_len ? n : out_len - 1] = '\0';
}

void pq_seen_load(pq_pick_t *p, const pq_bank_t *b, const char *in)
{
    memset(p->seen, 0, sizeof p->seen);
    if (!in || strlen(in) < 9 || in[8] != ':' || strtoul(in, NULL, 16) != b->hash) {
        return;
    }
    const char *s = in + 9;
    for (int d = 0; s[d]; d++) {
        const char *x = strchr(HEX, s[d]);
        if (!x) {
            return;
        }
        int v = (int)(x - HEX);
        for (int k = 0; k < 4; k++) {
            int i = d * 4 + k;
            if (i < b->count && (v & (1 << k))) {
                SET(p->seen, i);
            }
        }
    }
}
