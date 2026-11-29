#include "rd_levels.h"
#include "rd_model.h"

/* Generated with tools/rd_harness.c (gen: random scrambles, kept when the
 * solver's least is the one wanted) and verified with it (verify). Four to a
 * page of the menu; the layouts get harder down the list and each one starts
 * a little easier than the previous one ended. */
static const rd_level_t LEVELS[] = {
    { RD_LAY_PAR, "b5a6b3a2", 2 },
    { RD_LAY_PAR, "b7a2b1a4b7", 3 },
    { RD_LAY_PAR, "b6a1b5a5b5a2", 4 },
    { RD_LAY_PAR, "b4a2b4a7b3a6b1a5", 5 },
    { RD_LAY_CRUCE, "b7a4b6a4b8", 3 },
    { RD_LAY_CRUCE, "a3b5a1b10a11b4", 4 },
    { RD_LAY_CRUCE, "b2a7b8a9b6a3b7a8", 5 },
    { RD_LAY_OCHO, "b5a10b10a2b10", 3 },
    { RD_LAY_OCHO, "a5b5a6b4a6b11", 4 },
    { RD_LAY_OCHO, "b3a5b9a7b11a1b4a6", 5 },
    { RD_LAY_OCHO, "a9b11a2b3a10b10a4b1a7", 6 },
    { RD_LAY_CADENA, "c7b3a1c5a2c2", 4 },
    { RD_LAY_CADENA, "a5b7a4c3b4c5b3", 5 },
    { RD_LAY_CADENA, "b5c1a6b5a1c5b4c3b5", 6 },
    { RD_LAY_FLOR, "b4c2d3b5c3a8c2", 5 },
    { RD_LAY_FLOR, "d2c4d5c2a1d4a1b5c3", 6 },
    { RD_LAY_FLOR, "d1a7c5d3c2b5c2a6c3a8", 7 },
    { RD_LAY_TREBOL, "a9b11a4c7a11b1c5", 5 },
    { RD_LAY_TREBOL, "c5a8c11b5c3a8c9a10c8", 6 },
    { RD_LAY_TREBOL, "a2c3a7c1a1c1a4c1b4a8", 7 },
    { RD_LAY_CRUZ, "a1c7e1d7c3b3c2", 5 },
    { RD_LAY_CRUZ, "a4d1e5d4b6a5e1c4", 6 },
    { RD_LAY_CRUZ, "c5e1d3b5a1d5c4b6d3c1", 7 },
    { RD_LAY_CRUZ, "a3b2a7c7e7d7e3a1e2c7d7", 8 },
};

int rd_level_count(void)
{
    return (int)(sizeof(LEVELS) / sizeof(LEVELS[0]));
}

const rd_level_t *rd_level_get(int index)
{
    if (index < 0 || index >= rd_level_count()) {
        return &LEVELS[0];
    }
    return &LEVELS[index];
}
