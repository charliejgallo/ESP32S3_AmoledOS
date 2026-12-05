/*
 * PALABRA - the words and the rules. See pal_game.h.
 */
#include "pal_game.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static const char *const CODE[PAL_LANGS] = { "es", "en", "de" };

static uint32_t *read_words(FILE *f, uint32_t off, uint32_t n)
{
    if (n == 0 || n > 200000) return NULL;
    uint32_t *w = malloc(n * sizeof *w);
    if (!w) return NULL;
    if (fseek(f, (long)off, SEEK_SET) != 0 || fread(w, 4, n, f) != n) {
        free(w);
        return NULL;
    }
    /* the pack is little-endian, and so are the S3 and the Mac: nothing to swap */
    return w;
}

bool pal_dict_load(pal_dict_t *d, const char *path, int lang)
{
    pal_dict_free(d);
    if (lang < 0 || lang >= PAL_LANGS) return false;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    uint8_t h[8 + 32 * 8];
    bool ok = false;
    size_t got = fread(h, 1, sizeof h, f);
    if (got >= 8 && memcmp(h, "PALB", 4) == 0 && h[4] == 1) {
        int n = h[5];
        for (int i = 0; i < n && 8 + 32 * (size_t)(i + 1) <= got; i++) {
            const uint8_t *e = h + 8 + 32 * i;
            if (strncmp((const char *)e, CODE[lang], 4) != 0) continue;
            d->sol = read_words(f, rd32(e + 4), rd32(e + 8));
            d->acc = read_words(f, rd32(e + 12), rd32(e + 16));
            if (d->sol && d->acc) {
                d->nsol = (int)rd32(e + 8);
                d->nacc = (int)rd32(e + 16);
                d->lang = lang;
                ok = true;
            }
            break;
        }
    }
    fclose(f);
    if (!ok) pal_dict_free(d);
    return ok;
}

void pal_dict_free(pal_dict_t *d)
{
    free(d->sol);
    free(d->acc);
    d->sol = d->acc = NULL;
    d->nsol = d->nacc = 0;
    d->lang = -1;
}

bool pal_dict_has(const pal_dict_t *d, const uint8_t w[PAL_LEN])
{
    uint32_t v = pal_encode(w);
    int lo = 0, hi = d->nacc - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        uint32_t m = d->acc[mid];
        if (m == v) return true;
        if (m < v) lo = mid + 1;
        else hi = mid - 1;
    }
    return false;
}

void pal_dict_solution(const pal_dict_t *d, int i, uint8_t w[PAL_LEN], int *accent)
{
    uint32_t v = (d->nsol > 0) ? d->sol[((i % d->nsol) + d->nsol) % d->nsol] : 0;
    pal_decode(v, w);
    if (accent) *accent = (int)((v >> 25) & 7);
}

uint32_t pal_encode(const uint8_t w[PAL_LEN])
{
    uint32_t v = 0;
    for (int i = 0; i < PAL_LEN; i++) v |= (uint32_t)(w[i] & 31) << (5 * i);
    return v;
}

void pal_decode(uint32_t v, uint8_t w[PAL_LEN])
{
    for (int i = 0; i < PAL_LEN; i++) w[i] = (uint8_t)((v >> (5 * i)) & 31);
}

void pal_score(const uint8_t sol[PAL_LEN], const uint8_t guess[PAL_LEN], uint8_t out[PAL_LEN])
{
    uint8_t left[32] = { 0 };
    for (int i = 0; i < PAL_LEN; i++) {
        if (guess[i] == sol[i]) {
            out[i] = PAL_CORRECT;
        } else {
            out[i] = PAL_ABSENT;
            left[sol[i] & 31]++;
        }
    }
    for (int i = 0; i < PAL_LEN; i++) {
        if (out[i] == PAL_CORRECT) continue;
        if (left[guess[i] & 31]) {
            left[guess[i] & 31]--;
            out[i] = PAL_PRESENT;
        }
    }
}

static const char *const EXTRA[4] = { "Ñ", "Ä", "Ö", "Ü" };
static const char ABC[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
static char s_one[26][2];

const char *pal_letter(int code)
{
    if (code >= 1 && code <= 26) {
        s_one[code - 1][0] = ABC[code - 1];
        s_one[code - 1][1] = 0;
        return s_one[code - 1];
    }
    if (code >= 27 && code <= 30) return EXTRA[code - 27];
    return "";
}

void pal_word_text(const uint8_t w[PAL_LEN], int accent, char *out, int n)
{
    static const char *const ACUTE[5] = { "Á", "É", "Í", "Ó", "Ú" };
    int k = 0;
    out[0] = 0;
    for (int i = 0; i < PAL_LEN; i++) {
        const char *s = pal_letter(w[i]);
        if (accent == i + 1) {
            const char *v = strchr("AEIOU", s[0]);
            if (v && s[0]) s = ACUTE[v - "AEIOU"];
        }
        int len = (int)strlen(s);
        if (k + len >= n) break;
        memcpy(out + k, s, (size_t)len);
        k += len;
        out[k] = 0;
    }
}

int pal_parse(const char *s, uint8_t *out, int max)
{
    int n = 0;
    while (*s && n < max) {
        unsigned char c = (unsigned char)*s;
        if (c >= 'a' && c <= 'z') c = (unsigned char)(c - 32);
        if (c >= 'A' && c <= 'Z') {
            out[n++] = (uint8_t)(c - 'A' + 1);
            s++;
            continue;
        }
        if (c == 0xC3 && s[1]) {
            unsigned char d = (unsigned char)s[1];
            int code = 0;
            if (d == 0x91 || d == 0xB1) code = 27;          /* Ñ ñ */
            else if (d == 0x84 || d == 0xA4) code = 28;     /* Ä ä */
            else if (d == 0x96 || d == 0xB6) code = 29;     /* Ö ö */
            else if (d == 0x9C || d == 0xBC) code = 30;     /* Ü ü */
            if (code) out[n++] = (uint8_t)code;
            s += 2;
            continue;
        }
        s++;
    }
    return n;
}

int32_t pal_days(int y, int m, int d)
{
    /* Howard Hinnant's days_from_civil */
    y -= m <= 2;
    int era = (y >= 0 ? y : y - 399) / 400;
    int yoe = y - era * 400;
    int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (int32_t)(era * 146097 + doe - 719468);
}

/* ---------------------------------------------------------------- save */

void pal_save_init(pal_save_t *s)
{
    memset(s, 0, sizeof *s);
    memcpy(s->magic, "PALS", 4);
    s->version = PAL_SAVE_VERSION;
}

bool pal_save_read(pal_save_t *s, const char *path)
{
    pal_save_init(s);
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    pal_save_t t;
    bool ok = fread(&t, 1, sizeof t, f) == sizeof t && memcmp(t.magic, "PALS", 4) == 0 &&
              t.version == PAL_SAVE_VERSION;
    fclose(f);
    if (!ok) return false;
    /* a game whose numbers do not hold together is dropped, not played */
    for (int l = 0; l < PAL_LANGS; l++) {
        for (int m = 0; m < PAL_MODES; m++) {
            pal_slot_t *g = &t.slot[l][m];
            if (g->nrows > PAL_ROWS || g->ncur > PAL_LEN || g->state > PAL_LOST) {
                memset(g, 0, sizeof *g);
            }
        }
    }
    if (t.lang_pref > PAL_LANGS) t.lang_pref = 0;
    if (t.layout > 1) t.layout = 0;
    *s = t;
    return true;
}

bool pal_save_write(const pal_save_t *s, const char *path)
{
    char tmp[160];
    snprintf(tmp, sizeof tmp, "%.150s.new", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return false;
    bool ok = fwrite(s, 1, sizeof *s, f) == sizeof *s;
    ok = (fclose(f) == 0) && ok;
    if (!ok) {
        remove(tmp);
        return false;
    }
    remove(path);
    return rename(tmp, path) == 0;
}

void pal_stats_daily(pal_stats_t *st, int32_t day, bool won, int rows)
{
    if (st->last_day == day) return;        /* counted already */
    st->last_day = day;
    st->played++;
    if (won) {
        st->won++;
        if (rows >= 1 && rows <= PAL_ROWS) st->dist[rows - 1]++;
        st->streak = (st->last_win == day - 1) ? (uint16_t)(st->streak + 1) : 1;
        if (st->streak > st->best) st->best = st->streak;
        st->last_win = day;
        st->last_rows = (uint8_t)rows;
    } else {
        st->streak = 0;
        st->last_rows = 0;
    }
}

int pal_stats_streak(const pal_stats_t *st, int32_t today)
{
    if (st->streak == 0) return 0;
    return (st->last_win >= today - 1) ? st->streak : 0;
}
