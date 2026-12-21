/*
 * AmoledOS - Adiviná quién soy: the word bank, and which word comes next.
 *
 * The pack (tools/mk_pack.py writes it):
 *
 *     0   "ADV1"
 *     4   u8 the number of languages, then 3 bytes of zero
 *     8   per language 12 bytes: code[2], u16 words, u32 offset, u32 size
 *         (little-endian; offset from the start of the file)
 *
 * and each language's section is its words file without the comments, one
 * word per line:
 *
 *     cat|word
 *
 * Only the watch's language is read, into one PSRAM block that is split in
 * place: every '|' and '\n' becomes a '\0' and the items point into it.
 */
#include "ad_words.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *const AD_CAT_CODE[AD_CATS] = { "ani", "pro", "obj", "com", "dep", "per", "acc", "mix" };

static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

static int cat_of(const char *s)
{
    for (int i = 0; i < AD_CATS; i++) {
        if (!strcmp(s, AD_CAT_CODE[i])) {
            return i;
        }
    }
    return -1;
}

static void split(ad_bank_t *b, char *s, char *end, int cap)
{
    while (s < end && b->count < cap) {
        char *nl = memchr(s, '\n', (size_t)(end - s));
        char *line_end = nl ? nl : end;
        *line_end = '\0';
        if (line_end > s && line_end[-1] == '\r') {
            line_end[-1] = '\0';
        }
        char *bar = strchr(s, '|');
        if (bar) {
            *bar = '\0';
            int c = cat_of(s);
            if (c >= 0 && bar[1]) {
                ad_item_t *it = &b->item[b->count++];
                it->cat = (uint8_t)c;
                it->w = bar + 1;
                b->per_cat[c]++;
            }
        }
        s = line_end + 1;
    }
}

bool ad_bank_load(ad_bank_t *b, const char *path, const char *want)
{
    memset(b, 0, sizeof *b);
    FILE *f = fopen(path, "rb");
    if (!f) {
        return false;
    }
    uint8_t h[8 + 12 * AD_LANGS];
    if (fread(h, 1, 8, f) != 8 || memcmp(h, "ADV1", 4) || h[4] < 1) {
        fclose(f);
        return false;
    }
    int n = h[4] > AD_LANGS ? AD_LANGS : h[4];
    if (fread(h + 8, 1, (size_t)12 * n, f) != (size_t)12 * n) {
        fclose(f);
        return false;
    }
    int pick = -1, es = -1;
    for (int i = 0; i < n; i++) {
        const uint8_t *e = h + 8 + 12 * i;
        if (want && want[0] == e[0] && want[1] == e[1]) {
            pick = i;
        }
        if (e[0] == 'e' && e[1] == 's') {
            es = i;
        }
    }
    if (pick < 0) {
        pick = es >= 0 ? es : 0;
    }
    const uint8_t *e = h + 8 + 12 * pick;
    uint32_t off = rd32(e + 4), size = rd32(e + 8);
    int cap = rd16(e + 2);
    if (size == 0 || size > 256 * 1024 || cap == 0) {
        fclose(f);
        return false;
    }
    if (cap > AD_MAX_W) {
        cap = AD_MAX_W;
    }
    b->text = malloc(size + 1);
    b->item = malloc(sizeof(ad_item_t) * (size_t)cap);
    if (!b->text || !b->item || fseek(f, (long)off, SEEK_SET) || fread(b->text, 1, size, f) != size) {
        fclose(f);
        ad_bank_free(b);
        return false;
    }
    fclose(f);
    b->text[size] = '\0';
    uint32_t hash = 2166136261u;            /* FNV-1a, before the split */
    for (uint32_t i = 0; i < size; i++) {
        hash = (hash ^ (uint8_t)b->text[i]) * 16777619u;
    }
    b->hash = hash;
    b->code[0] = (char)e[0];
    b->code[1] = (char)e[1];
    b->code[2] = '\0';
    split(b, b->text, b->text + size, cap);
    if (b->count == 0) {
        ad_bank_free(b);
        return false;
    }
    return true;
}

void ad_bank_free(ad_bank_t *b)
{
    free(b->text);
    free(b->item);
    b->text = NULL;
    b->item = NULL;
    b->count = 0;
}

/* ------------------------------------------------------------------------ */

uint32_t ad_rand(ad_pick_t *p)
{
    uint32_t x = p->rng;               /* xorshift32 */
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    p->rng = x;
    return x;
}

void ad_pick_init(ad_pick_t *p, uint32_t seed)
{
    memset(p, 0, sizeof *p);
    p->rng = seed ? seed : 0x9E3779B9u;
}

void ad_pick_new_game(ad_pick_t *p)
{
    memset(p->used, 0, sizeof p->used);
}

static bool bit(const uint32_t *m, int i) { return m[i >> 5] >> (i & 31) & 1; }
static void set_bit(uint32_t *m, int i) { m[i >> 5] |= 1u << (i & 31); }
static void clr_bit(uint32_t *m, int i) { m[i >> 5] &= ~(1u << (i & 31)); }

static bool in_cat(const ad_bank_t *b, int i, int cat)
{
    return cat == AD_MIX || b->item[i].cat == cat;
}

/* counts the candidates: not used in this game and, if 'fresh', not seen */
static int count(const ad_pick_t *p, const ad_bank_t *b, int cat, bool fresh)
{
    int n = 0;
    for (int i = 0; i < b->count; i++) {
        if (in_cat(b, i, cat) && !bit(p->used, i) && (!fresh || !bit(p->seen, i))) {
            n++;
        }
    }
    return n;
}

int ad_pick_next(ad_pick_t *p, const ad_bank_t *b, int cat)
{
    if (b->count == 0) {
        return -1;
    }
    if (count(p, b, cat, false) == 0) {
        /* the game has gone through the whole category: it starts over */
        for (int i = 0; i < b->count; i++) {
            if (in_cat(b, i, cat)) {
                clr_bit(p->used, i);
            }
        }
    }
    bool fresh = true;
    int n = count(p, b, cat, true);
    if (n == 0) {
        /* every word left in it was seen in earlier games: its history starts over */
        for (int i = 0; i < b->count; i++) {
            if (in_cat(b, i, cat)) {
                clr_bit(p->seen, i);
            }
        }
        n = count(p, b, cat, true);
        if (n == 0) {
            fresh = false;
            n = count(p, b, cat, false);
        }
    }
    if (n == 0) {
        return -1;
    }
    int k = (int)(ad_rand(p) % (uint32_t)n);
    for (int i = 0; i < b->count; i++) {
        if (in_cat(b, i, cat) && !bit(p->used, i) && (!fresh || !bit(p->seen, i))) {
            if (k-- == 0) {
                set_bit(p->used, i);
                set_bit(p->seen, i);
                return i;
            }
        }
    }
    return -1;
}

void ad_seen_save(const ad_pick_t *p, const ad_bank_t *b, char *out, int out_len)
{
    int words = (b->count + 31) / 32;
    int n = snprintf(out, (size_t)out_len, "%08lx:", (unsigned long)b->hash);
    for (int i = 0; i < words && n + 9 < out_len; i++) {
        n += snprintf(out + n, (size_t)(out_len - n), "%08lx", (unsigned long)p->seen[i]);
    }
}

static int hexv(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

void ad_seen_load(ad_pick_t *p, const ad_bank_t *b, const char *in)
{
    memset(p->seen, 0, sizeof p->seen);
    if (!in || strlen(in) < 9 || in[8] != ':') {
        return;
    }
    uint32_t h = 0;
    for (int i = 0; i < 8; i++) {
        int v = hexv(in[i]);
        if (v < 0) return;
        h = h << 4 | (uint32_t)v;
    }
    if (h != b->hash) {
        return;
    }
    const char *s = in + 9;
    int words = (b->count + 31) / 32;
    for (int i = 0; i < words && strlen(s) >= 8; i++, s += 8) {
        uint32_t v = 0;
        for (int k = 0; k < 8; k++) {
            int d = hexv(s[k]);
            if (d < 0) return;
            v = v << 4 | (uint32_t)d;
        }
        p->seen[i] = v;
    }
}

/* ------------------------------------------------------------------------ */

void ad_word_plain(const char *w, char *out, int out_len)
{
    int n = 0;
    for (; *w && n < out_len - 1; w++) {
        if (*w != '~') {
            out[n++] = *w;
        }
    }
    out[n] = '\0';
}

void ad_word_upper(const char *in, char *out, int out_len)
{
    const uint8_t *s = (const uint8_t *)in;
    int n = 0;
    while (*s && n < out_len - 2) {
        uint8_t c = *s;
        if (c >= 'a' && c <= 'z') {
            out[n++] = (char)(c - 32);
            s++;
        } else if (c == 0xC3 && s[1]) {
            uint8_t d = s[1];
            if (d == 0x9F) {                              /* ß -> SS */
                out[n++] = 'S';
                out[n++] = 'S';
            } else {
                if (d >= 0xA0 && d <= 0xBE && d != 0xB7) {   /* à..þ but ÷ */
                    d -= 0x20;
                }
                out[n++] = (char)0xC3;
                out[n++] = (char)d;
            }
            s += 2;
        } else if (c == 0xC5 && s[1] == 0x93) {           /* œ -> Œ */
            out[n++] = (char)0xC5;
            out[n++] = (char)0x92;
            s += 2;
        } else {
            out[n++] = (char)c;
            s++;
        }
    }
    out[n] = '\0';
}
