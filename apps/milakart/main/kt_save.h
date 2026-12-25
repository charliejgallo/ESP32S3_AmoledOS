/*
 * MILA KART - what is kept: the best times and the cups, the last choices, and
 * for each circuit the run to race against. Files in the app's data folder;
 * LVGL's thread only.
 */
#pragma once

#include "kt_game.h"
#include "kt_theme.h"

enum { KS_NONE = 0, KS_BRONZE, KS_SILVER, KS_GOLD };

typedef struct {
    float   lap[KW_WORLDS];             /* the best lap of any race, 0 none */
    float   total[KW_WORLDS];           /* the best run of the time trial */
    uint8_t lap_who[KW_WORLDS], total_who[KW_WORLDS];
    uint8_t cup[KD_COUNT];              /* KS_* */
    uint8_t who, diff, world;           /* the last choices */
    uint8_t spare[6];
} kt_save_t;

void kts_load(kt_save_t *s);
bool kts_store(const kt_save_t *s);
bool kts_ghost_load(int world, kg_ghost_t *g);      /* n = 0 if there is none */
bool kts_ghost_store(int world, const kg_ghost_t *g);
