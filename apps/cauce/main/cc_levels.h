/*
 * CAUCE - the levels: a map (the legend is in cc_game.c), the least number
 * of moves, and one solution of that length as the ways the pieces slide.
 * tools/cc_harness.c checks all three.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *map;
    uint8_t     min;
    const char *sol;
} cc_level_t;

int               cc_level_count(void);
const cc_level_t *cc_level_get(int i);

#ifdef __cplusplus
}
#endif
