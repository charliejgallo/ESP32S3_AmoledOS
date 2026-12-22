/*
 * MAREJADA - marejada.pak (see mj_pak.h; Gecko's reader, renamed)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
#include "mj_pak.h"
#include "mj.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PAK_VERSION 1
#define ENTRY_SIZE  48
#define MAX_PARTS   8

static FILE           *s_part[MAX_PARTS];
static size_t          s_part_len[MAX_PARTS];
static int             s_nparts;
static mj_pak_entry_t *s_ent;
static int             s_nent;
static volatile size_t s_read;

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

bool mj_lz4_decode(const uint8_t *src, size_t slen, uint8_t *dst, size_t dlen)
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
        memmove(dst + o, src + i, lit);        /* the two may be the same room */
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
        s_read += k;
        off = 0;
    }
    return n == 0;
}

void mj_pak_close(void)
{
    for (int i = 0; i < s_nparts; i++) fclose(s_part[i]);
    s_nparts = 0;
    free(s_ent);
    s_ent = NULL;
    s_nent = 0;
}

bool mj_pak_ok(void) { return s_nent > 0; }
int mj_pak_count(void) { return s_nent; }
const mj_pak_entry_t *mj_pak_at(int i) { return i >= 0 && i < s_nent ? &s_ent[i] : NULL; }

bool mj_pak_open(const char *path)
{
    mj_pak_close();
    for (int i = 0; i < MAX_PARTS; i++) {
        char pp[176];
        if (i == 0) snprintf(pp, sizeof pp, "%s", path);
        else snprintf(pp, sizeof pp, "%s.%d", path, i);
        FILE *f = fopen(pp, "rb");
        if (!f) break;
        fseek(f, 0, SEEK_END);
        s_part[i] = f;
        s_part_len[i] = (size_t)ftell(f);
        s_nparts = i + 1;
    }
    if (!s_nparts) return false;
    uint8_t hdr[8];
    if (!read_at(0, hdr, 8) || memcmp(hdr, "MJPK", 4) != 0 || rd16(hdr + 4) != PAK_VERSION) {
        mj_pak_close();
        return false;
    }
    int n = rd16(hdr + 6);
    uint8_t *tab = (uint8_t *)mj_malloc((size_t)n * ENTRY_SIZE);
    s_ent = (mj_pak_entry_t *)mj_calloc((size_t)n * sizeof(mj_pak_entry_t));
    if (!tab || !s_ent || !read_at(8, tab, (size_t)n * ENTRY_SIZE)) {
        free(tab);
        mj_pak_close();
        return false;
    }
    for (int i = 0; i < n; i++) {
        const uint8_t *p = tab + (size_t)i * ENTRY_SIZE;
        mj_pak_entry_t *e = &s_ent[i];
        memcpy(e->name, p, 23);
        e->name[23] = 0;
        e->type = p[24];
        e->flags = p[25];
        e->w = rd16(p + 26);
        e->h = rd16(p + 28);
        e->a = (int16_t)rd16(p + 30);
        e->b = (int16_t)rd16(p + 32);
        e->extra = rd16(p + 34);
        e->off = rd32(p + 36);
        e->clen = rd32(p + 40);
        e->rawlen = rd32(p + 44);
    }
    free(tab);
    s_nent = n;
    return true;
}

const mj_pak_entry_t *mj_pak_find(const char *name)
{
    for (int i = 0; i < s_nent; i++)
        if (strcmp(s_ent[i].name, name) == 0) return &s_ent[i];
    return NULL;
}

void *mj_pak_load_raw(const mj_pak_entry_t *e)
{
    if (!e) return NULL;
    uint8_t *src = (uint8_t *)mj_malloc(e->clen);
    if (!src) return NULL;
    if (!read_at(e->off, src, e->clen)) {
        free(src);
        return NULL;
    }
    return src;
}

/* The compressed block is read into the END of the room for the plain one and
 * opened forwards over itself: LZ4 never writes past what it has not read yet
 * if the two ends are this far apart. Nothing extra is needed to open a map. */
void *mj_pak_load(const mj_pak_entry_t *e)
{
    if (!e) return NULL;
    size_t room = e->rawlen + (e->clen >> 8) + 64;
    if (room < e->clen) room = e->clen;
    uint8_t *raw = (uint8_t *)mj_malloc(room);
    if (!raw) return NULL;
    uint8_t *src = raw + room - e->clen;
    if (!read_at(e->off, src, e->clen) || !mj_lz4_decode(src, e->clen, raw, e->rawlen)) {
        free(raw);
        return NULL;
    }
    return raw;
}

size_t mj_pak_read_bytes(void) { return s_read; }
