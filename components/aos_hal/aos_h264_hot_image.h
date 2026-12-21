/* What tools/gen_h264_hot.py writes and aos_h264_hot.c reads. Private. */
#pragma once

#include <stdint.h>

typedef struct {
    uint16_t    word;       /* which word of the block */
    const void *addr;       /* what goes in it: something outside */
} aos_h264_hot_import_t;

extern const uint32_t aos_h264_hot_base;        /* where it was linked */
extern const uint32_t aos_h264_hot_size;        /* bytes: code, then tables */
extern const uint32_t aos_h264_hot_words[];
extern const int      aos_h264_hot_n_inside;    /* words that move with it */
extern const uint16_t aos_h264_hot_inside[];
extern const int      aos_h264_hot_n_imports;
extern const aos_h264_hot_import_t aos_h264_hot_imports[];
extern const int      aos_h264_hot_n_entries;
extern const uint16_t aos_h264_hot_entry[];     /* offsets in the block */
extern const void *const aos_h264_hot_flash[];  /* the same functions in flash */
extern const void       *aos_h264_hot_now[];    /* the ones in use */
