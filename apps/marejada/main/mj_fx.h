/*
 * MAREJADA - spray: what the hulls throw into the air
 */
#pragma once

#include "mj.h"
#include "mj_game.h"
#include "mj_ras.h"

#define FX_MAX  260
#define FX_TEX  32

typedef struct {
    float x, y, z, vx, vy, vz;
    float life, span;               /* seconds left, and in all               */
    float r0, r1;                   /* metres, at first and at last           */
    uint8_t alpha, tex, kind, pad;
} fxp_t;

typedef struct {
    fxp_t   *p;
    int      n;
    uint8_t *tex;                   /* four puffs of FX_TEX x FX_TEX          */
    uint16_t col[2];                /* the spray's colour, lit and in shade   */
    uint32_t rng;
    float    acc[GM_MAXR];
    float    lens;                  /* a big splash wets the camera, 0..1     */
} fx_t;

bool fx_init(fx_t *f);
void fx_free(fx_t *f);
void fx_light(fx_t *f, const mj_light_t *l);
void fx_clear(fx_t *f);
void fx_step(fx_t *f, const game_t *g, float dt, float amount);
void fx_draw(const fx_t *f, ras_frame_t *fr, const mj_cam_t *cam);
