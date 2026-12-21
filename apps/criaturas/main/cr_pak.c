/*
 * Criaturas - reading criaturas.pak.
 *
 * Layout (little endian), written by tools/pack_assets.py:
 *     "CRPK" u16 version u16 count
 *     count x entry (48 bytes, sorted by name):
 *         char name[26]  u8 type  u8 0  u16 w  u16 h  i16 ax  i16 ay
 *         u32 off  u32 clen  u32 rawlen
 *     data: one LZ4 block per entry
 * The pack may come in parts (the portal takes 8 MB per upload): .pak, then
 * .pak.1, .pak.2..., read as one file end to end. The LZ4 decoder and the
 * parts are Monster Hop's (apps/monsterhop/main/mh_art.c).
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
#include "cr_pak.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aos_hal.h"

#define NAME_LEN    26
#define ENTRY_SIZE  48
#define PAK_VERSION 1
#define MAX_PARTS   4

typedef struct {
    char     name[NAME_LEN + 1];
    uint8_t  type;
    int16_t  w, h, ax, ay;
    uint32_t off, clen, rawlen;
} entry_t;

static FILE    *s_part[MAX_PARTS];
static size_t   s_part_len[MAX_PARTS];
static int      s_nparts;
static entry_t *s_ent;
static int      s_nent;

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool lz4_decode(const uint8_t *src, size_t slen, uint8_t *dst, size_t dlen)
{
    size_t i = 0, o = 0;
    while (i < slen) {
        uint8_t tok = src[i++];
        size_t lit = tok >> 4;
        if (lit == 15) {
            uint8_t b;
            do {
                if (i >= slen) return false;
                b = src[i++];
                lit += b;
            } while (b == 255);
        }
        if (i + lit > slen || o + lit > dlen) return false;
        memcpy(dst + o, src + i, lit);
        i += lit;
        o += lit;
        if (i >= slen) break;
        if (i + 2 > slen) return false;
        size_t off = (size_t)src[i] | ((size_t)src[i + 1] << 8);
        i += 2;
        size_t m = (size_t)(tok & 15) + 4;
        if ((tok & 15) == 15) {
            uint8_t b;
            do {
                if (i >= slen) return false;
                b = src[i++];
                m += b;
            } while (b == 255);
        }
        if (off == 0 || off > o || o + m > dlen) return false;
        for (size_t k = 0; k < m; k++, o++) dst[o] = dst[o - off];
    }
    return o == dlen;
}

static bool read_at(size_t off, void *dst, size_t n)
{
    uint8_t *d = (uint8_t *)dst;
    for (int i = 0; i < s_nparts && n > 0; i++) {
        if (off >= s_part_len[i]) {
            off -= s_part_len[i];
            continue;
        }
        size_t k = s_part_len[i] - off;
        if (k > n) k = n;
        if (fseek(s_part[i], (long)off, SEEK_SET) != 0 || fread(d, 1, k, s_part[i]) != k) return false;
        d += k;
        n -= k;
        off = 0;
    }
    return n == 0;
}

void cr_pak_close(void)
{
    for (int i = 0; i < s_nparts; i++) {
        if (s_part[i]) fclose(s_part[i]);
        s_part[i] = NULL;
    }
    s_nparts = 0;
    free(s_ent);
    s_ent = NULL;
    s_nent = 0;
}

bool cr_pak_ok(void)
{
    return s_nent > 0;
}

bool cr_pak_open(void)
{
    cr_pak_close();
    char path[160];
    for (int i = 0; i < MAX_PARTS; i++) {
        if (i) {
            snprintf(path, sizeof path, "%s/criaturas.pak.%d", aos_hal_path_apps(), i);
        } else {
            snprintf(path, sizeof path, "%s/criaturas.pak", aos_hal_path_apps());
        }
        FILE *f = fopen(path, "rb");
        if (!f) break;
        fseek(f, 0, SEEK_END);
        s_part[i] = f;
        s_part_len[i] = (size_t)ftell(f);
        s_nparts = i + 1;
    }
    uint8_t hdr[8];
    if (!s_nparts || !read_at(0, hdr, 8) || memcmp(hdr, "CRPK", 4) != 0 || rd16(hdr + 4) != PAK_VERSION) {
        cr_pak_close();
        return false;
    }
    int n = rd16(hdr + 6);
    uint8_t *tab = malloc((size_t)n * ENTRY_SIZE);           /* PSRAM */
    s_ent = calloc((size_t)n, sizeof(entry_t));
    if (!tab || !s_ent || !read_at(8, tab, (size_t)n * ENTRY_SIZE)) {
        free(tab);
        cr_pak_close();
        return false;
    }
    for (int i = 0; i < n; i++) {
        const uint8_t *p = tab + (size_t)i * ENTRY_SIZE;
        entry_t *e = &s_ent[i];
        memcpy(e->name, p, NAME_LEN);
        e->name[NAME_LEN] = '\0';
        e->type = p[26];
        e->w = (int16_t)rd16(p + 28);
        e->h = (int16_t)rd16(p + 30);
        e->ax = (int16_t)rd16(p + 32);
        e->ay = (int16_t)rd16(p + 34);
        e->off = rd32(p + 36);
        e->clen = rd32(p + 40);
        e->rawlen = rd32(p + 44);
    }
    free(tab);
    s_nent = n;
    return true;
}

static const entry_t *find(const char *name)
{
    int lo = 0, hi = s_nent - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        int c = strcmp(name, s_ent[mid].name);
        if (!c) return &s_ent[mid];
        if (c < 0) hi = mid - 1;
        else lo = mid + 1;
    }
    return NULL;
}

bool cr_pak_load(const char *name, cr_spr_t *out)
{
    memset(out, 0, sizeof *out);
    const entry_t *e = find(name);
    if (!e) {
        return false;
    }
    uint8_t *src = malloc(e->clen ? e->clen : 1);
    uint8_t *raw = malloc(e->rawlen ? e->rawlen : 1);
    bool ok = src && raw && read_at(e->off, src, e->clen) && lz4_decode(src, e->clen, raw, e->rawlen);
    free(src);
    if (!ok) {
        free(raw);
        return false;
    }
    out->type = e->type;
    out->w = e->w;
    out->h = e->h;
    out->ax = e->ax;
    out->ay = e->ay;
    out->len = e->rawlen;
    out->px = raw;
    return true;
}

void cr_spr_free(cr_spr_t *s)
{
    if (s) {
        free(s->px);
        memset(s, 0, sizeof *s);
    }
}
