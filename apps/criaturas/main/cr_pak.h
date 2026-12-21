/*
 * Criaturas - the pack on the card: criaturas.pak (and .pak.1, .2... when it
 * comes in parts), next to the .so. tools/pack_assets.py writes it; the
 * layout is in cr_pak.c.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

enum { CR_PAK_LID = 1, CR_PAK_RGBA = 2, CR_PAK_BLOB = 3 };

/* One entry, unpacked into PSRAM. */
typedef struct {
    uint8_t  type;
    int16_t  w, h, ax, ay;     /* the image's top-left goes at anchor - (ax, ay) */
    uint32_t len;
    uint8_t *px;               /* LID: 2 bytes a pixel; RGBA: 3; BLOB: len bytes */
} cr_spr_t;

bool cr_pak_open(void);         /* the card's criaturas.pak; false if missing */
void cr_pak_close(void);
bool cr_pak_ok(void);
/* Unpack an entry by name; false if there is none. Free with cr_spr_free. */
bool cr_pak_load(const char *name, cr_spr_t *out);
void cr_spr_free(cr_spr_t *s);
