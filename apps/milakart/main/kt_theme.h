/*
 * MILA KART - the worlds the circuits are in, each from one of P4OS's own games:
 * the light, the sky, the ground, what is around the land and how heavy
 * things are. Only numbers and colours: kt_tex.c paints with them, kt_world.c
 * builds with them, kt_track.c has each one's road.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

enum { KW_BAY = 0, KW_RUST, KW_SCRAP, KW_GARDEN, KW_WORLDS };

/* a moon, a sun or a planet in the sky */
typedef struct {
    float u, e, r;              /* turns around, height (0 horizon .. 1 the top), radius in radians; r 0: none */
    uint32_t lit, dark;
    float shade;                /* how much of it is in the dark, 0..1 */
} kt_body_t;

typedef struct {
    const char *title;          /* for _() */
    uint32_t card;              /* its colour in the menus */
    int   laps;
    /* the light */
    float sun[3];               /* towards it */
    float amb, dif;
    float sh[3], su[3];         /* what the shade and the light do to a colour */
    /* the sky */
    uint32_t haze, mid, top;
    float cloud;                /* 0 none .. 1 */
    uint32_t cloud_lo, cloud_hi;
    uint32_t isle;              /* what is seen on the horizon */
    float isle_h, isle_min;     /* its height, and how much of the way round it is missing */
    float stars;
    kt_body_t body[2];
    /* the ground: each from its dark grain to its light one */
    uint32_t sand[2], grass[2], rock[2];
    float g0, g1;               /* metres of height where the sand ends and the grass is whole */
    uint32_t tar[3], edge, line, kerb[2];
    uint32_t stone[3];          /* the tunnel's */
    uint32_t wall[2], wood[4], cloth[2], board[2];
    bool     sheet;             /* the walls are corrugated iron, not blocks */
    /* round the land: the sea, or a plain of dust */
    uint32_t sea[3], foam;
    bool     dry;
    float    sea_speed;
    /* the meshes' */
    uint32_t m_stone, m_leaf, m_frond, m_frond2;
    /* riding */
    float gravity, slow;        /* m/s2; metres a second off the road */
    uint32_t dust, splash, lamp;
} kt_theme_t;

extern const kt_theme_t kt_themes[KW_WORLDS];
extern const kt_theme_t *kt_th;         /* the present one */
extern int kt_world_id;
void kt_theme_set(int world);
