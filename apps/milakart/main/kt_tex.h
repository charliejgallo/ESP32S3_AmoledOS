/*
 * MILA KART - the textures and the colours, all made by code.
 *
 * A texel is a byte: one of the texture's 64 colours. A table turns it into
 * the frame's, one row of 64 for each of 16 lights and 16 hazes: the span
 * picks the row and its pixels just look up, so shading and fog cost no
 * arithmetic. A row is four cache lines of the board's.
 *
 * The ground has a third axis: 8 steps from sand to grass to rock, and there
 * the texel is a grain that decides which of the two shows first.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "kt_render.h"

/* the world's textures */
enum {
    KX_GROUND = 0,          /* sand, grass and rock, by the vertices' blend */
    KX_ROAD,
    KX_KERB,
    KX_WOOD,
    KX_ROCK,
    KX_WALL,
    KX_CHECK,               /* the start */
    KX_ARROW,               /* the boards of the bends */
    KX_CLOTH,
    KX_PAD,                 /* the strip that pushes */
    KX_COUNT
};

#define KX_LIGHTS 16
#define KX_FOGS   16
#define KX_BLENDS 8             /* the ground's, sand to grass to rock */
#define KX_MIPS   6

typedef struct {
    const uint8_t *mip[KX_MIPS];
    uint8_t  wl;            /* log2 of its side (they are square) */
    uint8_t  nmip;
    const uint16_t *tab;    /* [light][fog][64], or [blend 8][light][fog][64] for the ground */
} kt_tex_t;

extern kt_tex_t kx_tex[KX_COUNT];

/* the meshes' colours: 32 lights each, for 16 hazes */
enum {
    KM_BLACK = 0, KM_DARK, KM_GREY, KM_STEEL, KM_WHITE, KM_CREAM,
    KM_RED, KM_CORAL, KM_ORANGE, KM_YELLOW, KM_GOLD, KM_LIME, KM_GREEN, KM_TEAL,
    KM_CYAN, KM_SKY, KM_BLUE, KM_NAVY, KM_PURPLE, KM_PINK, KM_BROWN, KM_TAN,
    KM_SKIN,
    KM_FUR, KM_FUR2,        /* Mila: black, and its lighter part */
    KM_AMBER, KM_PUPIL, KM_ROSE,
    KM_GECKO, KM_GECKO2, KM_SPOT,
    KM_MARTIAN, KM_SUIT, KM_GLASS,
    KM_GLOW, KM_GLOWRED, KM_GLOWLIME,   /* their own light */
    KM_TRUNK, KM_FROND, KM_FROND2, KM_COCO,
    KM_WOOD, KM_WOOD2, KM_STONE, KM_LEAF, KM_SAIL, KM_FLAGBLK,
    KM_YARN, KM_YARN2, KM_CAPA, KM_CAPB, KM_TYRE, KM_SEAT, KM_CHROME, KM_VISOR,
    KM_COUNT
};
#define KM_LIGHTS 32
extern uint16_t *km_ramp;               /* [KX_FOGS][KM_COUNT][KM_LIGHTS] */

/* the sky: a turn around by the height over the horizon */
#define KX_SKYW 1024
#define KX_SKYH 128
#define KX_SKYTAN 1.05f                 /* the tangent of its top row */
extern uint16_t *kx_sky;

/* the sea: waves by the texel, [fog][depth of the water][wave] */
#define KX_SEAW 128
#define KX_SEAD 16
#define KX_SEAM 5
extern uint8_t  *kx_sea[KX_SEAM];       /* its sizes: (KX_SEAW >> m) squared, 0..31 */
extern uint16_t *kx_sea_tab;            /* [KX_FOGS][KX_SEAD][64] */
extern uint8_t kx_sea_alpha[KX_SEAD];

#define KT_FOG0  60.0f                  /* metres where it begins */
#define KT_FOG1  430.0f                 /* and where it is all there is */
#define KT_FOGMAX 0.86f

/* all of them with the colours of the present world (kt_theme.h) */
bool kx_init(kt_split_fn split);
void kx_free(void);

/* noise for whoever makes shapes: 0..1, repeating every `rep` cells (0: never) */
float kx_noise(float x, float y, int rep, uint32_t seed);
float kx_fbm(float x, float y, int rep, uint32_t seed, int oct);
