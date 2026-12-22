/*
 * MAREJADA - marejada.pak: a table of named entries, each one LZ4 block
 * (tools/gen/pak.py writes it). The file may come in parts (.pak, .pak.1...:
 * 8 MB a file is what the portal and the Store take), read as one.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    char     name[24];
    uint8_t  type, flags;
    uint16_t w, h;
    int16_t  a, b;
    uint16_t extra;
    uint32_t off, clen, rawlen;
} mj_pak_entry_t;

bool mj_pak_open(const char *path);
void mj_pak_close(void);
bool mj_pak_ok(void);
int  mj_pak_count(void);
const mj_pak_entry_t *mj_pak_at(int i);
const mj_pak_entry_t *mj_pak_find(const char *name);
/* the entry decompressed into PSRAM (rawlen bytes; free() it), or NULL */
void *mj_pak_load(const mj_pak_entry_t *e);
void *mj_pak_load_raw(const mj_pak_entry_t *e);
bool  mj_lz4_decode(const uint8_t *src, size_t slen, uint8_t *dst, size_t dlen);
/* bytes read from the card since it opened, for the loading bar */
size_t mj_pak_read_bytes(void);
