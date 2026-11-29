/*
 * GECKO - the causeway: runs, corners, gaps and what stands on them
 *
 * World units are metres; x runs east, z north, y up, the causeway's top is
 * y = 0 and the ground far below is y = -GK_DEPTH. The causeway is a chain
 * of RUNS, each a straight stretch along one of the four headings, six
 * cells of 0.6 m wide (three lanes of 1.2 m). A run goes from the centre of
 * its start square A to the centre of its end square B; the squares are
 * where it overlaps its neighbours, so an L corner is two rectangles that
 * share a 3.6 m square, and a T is three. A gap is a run cut in pieces.
 *
 * The renderer reads the causeway from a toroidal CELL MAP (256 x 256 cells,
 * 153.6 m a side): every cell is void, paving, curb or a junction's mosaic.
 * The generator stamps runs into it as it lays them ahead and clears them
 * behind, so what is live is never more than ~130 m across and the torus
 * never folds two places of it onto each other in view.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define GK_CELL         0.6f
#define GK_LANE         1.2f
#define GK_HALF         1.8f            /* half the causeway's width          */
#define GK_DEPTH        18.0f           /* the ground below the causeway       */
#define GK_MAP          256             /* cells a side of the torus           */
#define GK_MAP_SH       8

#define GK_RUNS         16              /* the ring of runs                    */
#define GK_ITEMS        96              /* things per run                      */
#define GK_PIECES       4               /* rectangles per run (gaps cut it)    */

/* the cell map's values: low 3 bits the class, then the theme */
enum {
    CL_VOID = 0,
    CL_PAVE,            /* the lanes                                        */
    CL_CURB_NS,         /* the edge, along a run that goes north or south    */
    CL_CURB_EW,
    CL_JUNC,            /* the lanes inside a corner's square                */
    CL_N
};
#define GK_CELL_VAL(theme, cl)  ((uint8_t)(((theme) << 3) | (cl)))
#define GK_IS_PAVE(v)           (((v) & 7) == CL_PAVE || ((v) & 7) == CL_JUNC)

enum { TH_JUNGLE = 0, TH_TEMPLE, TH_DESERT, TH_N };

/* how a run ends */
enum { END_L = 0, END_R, END_T };

/* what stands on (or beside) the causeway */
enum {
    IT_COIN = 0,
    IT_LOW,             /* jump it: a root, a log, fallen stones            */
    IT_HIGH,            /* slide under it: a branch, a beam                 */
    IT_BLOCK,           /* fills one or two lanes: go round it              */
    IT_GAP,             /* the causeway is cut: jump it (drawn by the cut)  */
    IT_SCENERY,         /* off the causeway, on the ground below            */
    IT_N
};

typedef struct {
    float   s;          /* along its run, from A (metres)                    */
    float   len;        /* along the run it takes (obstacles, gaps)          */
    float   x, z;       /* world, centre (scenery: its foot)                 */
    float   y;          /* coins: the height they float at                   */
    uint8_t type;       /* IT_*                                              */
    uint8_t lanes;      /* bit 0 the left lane, 1 the centre, 2 the right    */
    uint8_t var;        /* which of the kind                                 */
    uint8_t taken;      /* a coin picked up                                  */
} gk_item_t;

typedef struct {
    float   x0, z0, x1, z1;     /* an axis-aligned rectangle, x0 < x1, z0 < z1 */
} gk_rect_t;

typedef struct {
    float     ax, az;           /* the centre of its start square            */
    float     len;              /* A to B, centre to centre                  */
    float     s0;               /* the whole path's distance at A            */
    uint8_t   h;                /* heading: 0 N, 1 E, 2 S, 3 W               */
    uint8_t   end;              /* END_*                                     */
    uint8_t   theme;
    uint8_t   stamped;
    uint8_t   used;
    uint8_t   npiece;
    gk_rect_t piece[GK_PIECES]; /* what is causeway (gaps are not)           */
    uint8_t   nitem;
    gk_item_t item[GK_ITEMS];
} gk_run_t;

typedef struct {
    uint8_t  *map;              /* GK_MAP x GK_MAP, in PSRAM                  */
    gk_run_t  run[GK_RUNS];     /* slots; 'used' says which hold a run        */
    int       chain[GK_RUNS];   /* the path from the gecko's run on (slots)   */
    int       nchain;
    int       alt[2];           /* at a T ahead: its left and right branches  */
    int       dead[2];          /* branches not taken, cleared a little later */
    float     dead_t;
    int       back;             /* the run behind the gecko's, kept a while   */
    uint32_t  rng;
    int       corners;          /* corners laid so far (the first are easy)    */
    float     s_off;            /* the distance the path starts at (GK_DIST)   */
} gk_world_t;

/* the heading's unit vectors */
static inline float gk_hx(int h) { return h == 1 ? 1.0f : h == 3 ? -1.0f : 0.0f; }
static inline float gk_hz(int h) { return h == 0 ? 1.0f : h == 2 ? -1.0f : 0.0f; }

bool gk_world_init(gk_world_t *w, uint32_t seed, float s_off);
void gk_world_free(gk_world_t *w);
/* the chain's k-th run from the gecko's (0 = its own), NULL past the end */
gk_run_t *gk_world_chain(gk_world_t *w, int k);
static inline uint8_t gk_world_cell(const gk_world_t *w, float x, float z);
/* lay runs until the path reaches 'ahead' metres past distance 's' */
void gk_world_fill(gk_world_t *w, float s, float ahead);
/* the gecko turned onto the next run: side -1 left, +1 right. Returns its
 * slot, -1 if the run does not go that way */
int  gk_world_turn(gk_world_t *w, int side);
/* the side(s) the gecko's run turns to: bit 0 left, bit 1 right */
int  gk_world_turns(const gk_world_t *w);
/* clears runs the gecko is past and a T's branch not taken */
void gk_world_tidy(gk_world_t *w, float s_gecko, float dt);
/* the speed the path is laid for at a distance */
float gk_world_speed(float s);

static inline uint8_t gk_world_cell(const gk_world_t *w, float x, float z)
{
    int i = (int)(x * (1.0f / GK_CELL) + 65536.0f) - 65536;
    int j = (int)(z * (1.0f / GK_CELL) + 65536.0f) - 65536;
    return w->map[((j & (GK_MAP - 1)) << GK_MAP_SH) | (i & (GK_MAP - 1))];
}
