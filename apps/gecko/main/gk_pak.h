/*
 * GECKO - gecko.pak (tools/pack_assets.py has the format): a table of named
 * entries, each one LZ4 block. The file may come in parts (gecko.pak,
 * gecko.pak.1, ...: 8 MB a file is what the portal and the Store take),
 * read as one. The FILE stays open; entries are read when asked for.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { PK_GECKO = 1, PK_SKINS = 2, PK_TEX = 3, PK_PAL = 4, PK_SPRITE = 5, PK_DATA = 6 };

typedef struct {
    char     name[24];
    uint8_t  type, flags;
    uint16_t w, h;
    int16_t  ax, ay;
    uint16_t extra;
    uint32_t off, clen, rawlen;
} gk_pak_entry_t;

bool gk_pak_open(const char *path);
void gk_pak_close(void);
bool gk_pak_ok(void);
const gk_pak_entry_t *gk_pak_find(const char *name);
int  gk_pak_count(void);
const gk_pak_entry_t *gk_pak_at(int i);
/* the entry decompressed into PSRAM (rawlen bytes; free() it), or NULL */
void *gk_pak_load(const gk_pak_entry_t *e);
/* the entry as it is in the file, compressed (clen bytes; free() it) */
void *gk_pak_load_raw(const gk_pak_entry_t *e);
bool gk_lz4_decode(const uint8_t *src, size_t slen, uint8_t *dst, size_t dlen);
