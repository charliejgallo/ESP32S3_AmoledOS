/*
 * BASTION - a world, as its pack defines it (tools/bsworlds.py writes the
 * text): the roads as dense points, the pads, the fort, and the waves of
 * its three sectors. The game knows no world by name: a new one is a new
 * pack.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define BS_PATHS    4
#define BS_PADS     24
#define BS_SECTORS  3
#define BS_WAVES    24

/* metres to the screen (tools/bsworlds.py): 28 px a metre across, 22.4
 * rows a metre of ground, 16.8 rows a metre of height; X = 0 is the
 * screen's middle, Y = 0 its last row */
#define BS_PX       28.0f
#define BS_ROW_Y    22.4f
#define BS_ROW_Z    16.8f
#define BS_X0       184.0f
#define BS_Y0       448.0f
#define BS_SX(x)    ((int)(BS_X0 + (x) * BS_PX))
#define BS_SY(y)    ((int)(BS_Y0 - (y) * BS_ROW_Y))
/* where an alien can be shot at: under the bar on top, inside the sides */
#define BS_TOP_Y    18.7f
#define BS_SIDE_X   6.7f

typedef struct {
    int    n;
    float *x, *y, *s;       /* the points and the road's length up to each */
    float  len;
} bs_path_t;

typedef struct {
    uint8_t  alien, path;
    uint16_t count;
    float    gap, delay;
    uint16_t hp_pct;
} bs_group_t;

typedef struct {
    uint16_t first, n;
} bs_wave_t;

typedef struct {
    char      id[12];
    int       order;
    char      name[40];         /* Spanish, the key of the catalogue        */
    char      desc[120];
    uint32_t  accent, sky;
    int       hue, music, boss;
    float     fort_x, fort_y;
    bs_path_t path[BS_PATHS], air[BS_PATHS];
    int       npath;
    float     pad_x[BS_PADS], pad_y[BS_PADS];
    int       npad;
    int       nwaves[BS_SECTORS];
    int       credits[BS_SECTORS];
    bs_wave_t wave[BS_SECTORS][BS_WAVES];
    bs_group_t *group;
    int       ngroup, cap;
} bs_world_t;

/* head_only: the names, colours and counts, for the map (no roads) */
bool bs_world_parse(bs_world_t *w, char *text, bool head_only);
void bs_world_free(bs_world_t *w);
/* the point s metres along a road, and which way it runs there */
void bs_path_at(const bs_path_t *p, float s, float *x, float *y, float *dx, float *dy);
/* which aliens a sector brings (a mask of AL_*) */
uint32_t bs_world_aliens(const bs_world_t *w, int sector);
