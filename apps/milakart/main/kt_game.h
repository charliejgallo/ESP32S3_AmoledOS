/*
 * MILA KART - the race: how a kart moves, who drives it, what is picked up and
 * thrown, and how all of it goes into a view's list.
 *
 * Steps of KG_DT whatever the frames do, and nothing random but from its own
 * seed: the same hands give the same race, which is what the bench needs.
 */
#pragma once

#include "kt_models.h"
#include "kt_render.h"
#include "kt_track.h"
#include "kt_world.h"

#include <stdbool.h>
#include <stdint.h>

#define KG_DT     (1.0f / 60.0f)
#define KG_KARTS  4
#define KG_START  KW_GATE
#define KG_TRAIL  44            /* marks a tyre leaves behind */

typedef struct {
    float steer;                /* -1 right .. 1 left */
    float gas, brake;           /* 0..1 */
    bool  slide;                /* held: the drift */
    bool  item;                 /* pressed since the last step */
    bool  back;                 /* thrown behind */
} kg_input_t;

/* what a tyre is worth when the slide ends: by how hot it got */
enum { KG_COLD = 0, KG_WARM, KG_HOT, KG_WHITE };

typedef struct {
    float x, y, z, heat;        /* heat < 0: no mark there */
} kg_mark_t;

/* what one watch tells the other of a kart that it moves (kt_net.c) */
typedef struct {
    float x, y, z, yaw, vx, vy, steer;
    float heat, boost, tangle, box, sunk, ghost;    /* seconds, as in kg_kart_t */
    float dist, t_end, t_best;
    int8_t slide;
    uint8_t why, item;
    bool  air, done;
} kg_net_t;

typedef struct {
    int   who;                  /* KC_* */
    bool  human;
    float x, y, z, vx, vy, vz;
    float yaw, spin;            /* spin: what it turns by itself, hit */
    float v;                    /* along its nose, m/s */
    float steer;                /* the wheels, smoothed */
    float slip;                 /* the body's angle to its way, drawn */
    int   slide;                /* -1, 1: sliding to that side; 0 not */
    float heat;                 /* the rear tyres', seconds of slide */
    float boost;                /* seconds left of the push */
    bool  air;
    float air_t;
    float squash, roll, pitch, wheel;
    float nx, ny, nz;           /* the ground's normal, smoothed */
    float tangle;               /* seconds left of what it was hit with */
    int   why;                  /* KI_YARN: tied up; KI_HAIR: skidding */
    float box;                  /* seconds left inside the cardboard box */
    float sunk;                 /* seconds in the water */
    float ghost;                /* seconds blinking after it is put back */
    bool  sand, wet;
    kt_on_t on;
    float dist;                 /* metres raced from the gate; negative before it */
    float best_s;               /* where to put it back */
    int   lap;                  /* from 1; 0 before the gate */
    int   place;                /* from 1 */
    bool  done;
    float t_lap, t_best, t_end;
    int   item;                 /* KI_*: what is in hand */
    float item_t;               /* since it was got: it can be used after KG_DRAW */
    /* for the board's drivers */
    float lat, skill, think;
    kg_mark_t mark[2][KG_TRAIL];
    int   nmark;                /* how many were left: the next place, round */
    float mark_d;
    float saved;                /* seconds since the box took a blow; large if it did not */
    uint16_t ev;                /* what just happened, KG_EV_*, for the sound */
    bool  net;                  /* the other watch moves it: */
    kg_net_t to;                /* its last word, carried on since */
    float net_t;                /* seconds since it */
} kg_kart_t;

enum {
    KG_EV_HIT = 1, KG_EV_PICK = 2, KG_EV_LAP = 4, KG_EV_BOOST = 8, KG_EV_SPLASH = 16, KG_EV_LAND = 32, KG_EV_THROW = 64,
    KG_EV_SAVED = 128, KG_EV_BUMP = 256, KG_EV_HOTTER = 512, KG_EV_END = 1024, KG_EV_HOP = 2048, KG_EV_BOX = 4096, KG_EV_DRAWN = 8192,
};
#define KG_DRAW 0.75f           /* seconds the capsule takes to say what it had */

/* a ball of yarn on its way */
#define KG_YARNS  6
#define KG_THREAD 26
typedef struct {
    bool  on;
    int   from, to;             /* the kart that threw it; whom it goes for, -1 nobody */
    float s, lat, v, t;
    float x, y, z, roll;
    float th[KG_THREAD][3];     /* the thread it leaves */
    int   nth;
    float th_d;
} kg_yarn_t;

/* a ball of hair left on the road */
#define KG_HAIRS 10
typedef struct {
    bool  on;
    int   from;
    float s, lat, t;
    float x, y, z, vz;
} kg_hair_t;

/* A run against the clock, to race it later: ten places a second. Whole
 * numbers so that it is saved as it is */
#define KG_GHOST 2400
typedef struct {
    int32_t n, who;
    float   total, lap;
    int16_t p[KG_GHOST][4];     /* centimetres; the way it looks in 65536ths of a turn */
} kg_ghost_t;

#define KG_BITS 180
typedef struct {
    float p[3], v[3];
    float t, life, r, grow;
    uint16_t col;
    uint8_t alpha, soft, fall;
} kg_bit_t;

enum { KG_COUNT = 0, KG_RACE, KG_OVER };
enum { KD_EASY = 0, KD_NORMAL, KD_HARD, KD_COUNT };

/* a race between two watches: each moves its own player's kart, and the host
 * also the rivals. On both the player is the first of the karts and the
 * other's is the second */
enum { KG_ALONE = 0, KG_HOST, KG_GUEST };
/* something thrown, for the other watch to throw it too */
typedef struct {
    uint8_t kind, from;         /* KI_YARN or KI_HAIR */
    int8_t  to;
    float   s, lat, v;
} kg_cast_t;
#define KG_CASTS 4

/* a race to be: kg_setup gives the common one */
typedef struct {
    int     link;               /* KG_ALONE, KG_HOST, KG_GUEST */
    bool    auto_all;           /* the board drives everyone */
    uint32_t seed;
    int     karts;              /* 1 to KG_KARTS */
    uint8_t who[KG_KARTS];
    int     diff, laps;
    bool    trial;              /* alone, against the clock */
    float   best;               /* the time to beat, 0 none */
    kg_ghost_t       *rec;      /* where the run is written */
    const kg_ghost_t *play;     /* the one that runs beside it */
} kg_setup_t;

typedef struct {
    int   state;
    float t;                    /* the state's clock */
    float clock;                /* since the start */
    int   link;
    kg_cast_t cast[KG_CASTS];   /* thrown here since the link looked */
    int   ncast;
    int   karts;
    int   laps, diff;
    bool  trial;
    float best;
    kg_ghost_t       *rec;
    const kg_ghost_t *play;
    uint32_t ticks;             /* steps of the race itself */
    kg_kart_t k[KG_KARTS];
    kg_yarn_t yarn[KG_YARNS];
    kg_hair_t hair[KG_HAIRS];
    float cap_t[KT_CAPSULES];           /* seconds until each capsule is back */
    kg_bit_t bit[KG_BITS];
    int   nbit;
    uint32_t seed;
    struct {
        kt_cam_t c;
        float yaw, wide;
        int   seg;
        bool  fresh;
        bool  posed;            /* a still one: with its own lens and height */
    } cam;
} kg_t;

/* the rivals are the others, less one: `out` says which, any number. who: the
 * player's and, between two watches, the other's */
void kg_setup(kg_setup_t *u, int link, bool auto_all, const uint8_t who[2], unsigned out);
void kg_start(kg_t *g, const kg_setup_t *u);
void kg_step(kg_t *g, const kg_input_t *in);        /* in: the player's */
/* what the player sees: the view and its lists */
void kg_scene(kg_t *g, kt_scene_t *s);
/* how hot the tyres are, KG_* */
int  kg_heat(const kg_kart_t *k);
/* the other watch: a kart's state out and in, something it threw, and what
 * it moved goes on by the board when it leaves */
void kg_net_out(const kg_t *g, int i, kg_net_t *n);
void kg_net_in(kg_t *g, int i, const kg_net_t *n);
void kg_net_cast(kg_t *g, const kg_cast_t *c);
void kg_net_gone(kg_t *g);
