/*
 * MILA KART - building meshes by code: boxes with their edges cut, balls, tubes,
 * skins between rings, each with its normals. Used once, as the game loads;
 * what comes out is a kt_mesh_t in PSRAM.
 *
 * Every shape is made in the builder's present frame, which can be moved,
 * turned and scaled (kb_push .. kb_pop).
 */
#pragma once

#include "kt_render.h"

#define KB_V 2048
#define KB_T 3000
#define KB_DEEP 6

typedef struct {
    float o[3], x[3], y[3], z[3];
} kb_frame_t;

typedef struct {
    kt_mvtx_t v[KB_V];
    kt_mtri_t t[KB_T];
    int nv, nt;
    bool bad;
    bool coarse;                /* the same shapes with fewer sides and no cut edges: for a few metres away */
    kb_frame_t f[KB_DEEP];
    int deep;
} kb_t;

void kb_begin(kb_t *b);
bool kb_end(kb_t *b, kt_mesh_t *out);
void kb_mesh_free(kt_mesh_t *m);

void kb_push(kb_t *b, float x, float y, float z);           /* moved */
void kb_turn(kb_t *b, char axis, float deg);                /* the present frame turned */
void kb_scale(kb_t *b, float sx, float sy, float sz);
void kb_pop(kb_t *b);

/* a box with its middle at x, y, z; cut: how much its edges are cut (they
 * catch the light), 0 none */
void kb_box(kb_t *b, float x, float y, float z, float hx, float hy, float hz, float cut, int mat);
/* the same, with the top smaller: tx, ty its scale, dx how much it goes ahead */
void kb_wedge(kb_t *b, float x, float y, float z, float hx, float hy, float hz, float tx, float ty, float dx, int mat);
/* a ball of n sides and n / 2 rings, stretched */
void kb_ball(kb_t *b, float x, float y, float z, float rx, float ry, float rz, int n, int mat);
/* half of one: the part with z over 0 of the ball's own frame */
void kb_dome(kb_t *b, float x, float y, float z, float rx, float ry, float rz, int n, int mat);
/* a tube from p to q, of radius a to c; caps closes its ends */
void kb_tube(kb_t *b, const float p[3], const float q[3], float a, float c, int n, bool caps, int mat);
/* a skin through k sections along x: each at x, z, with its half width and
 * half height, a round of n points squared by `sq` (0 round .. 1 a box) */
typedef struct { float x, z, w, h, sq; } kb_sec_t;
void kb_hull(kb_t *b, const kb_sec_t *s, int k, int n, bool caps, int mat);
/* a flat triangle or a four sided one; ds: seen from both sides */
void kb_tri(kb_t *b, const float p[3], const float q[3], const float r[3], bool ds, int mat);
void kb_quad(kb_t *b, const float p[3], const float q[3], const float r[3], const float s[3], bool ds, int mat);
/* a wheel standing on y: its tyre, its rim and its nut, looking to +y */
void kb_wheel(kb_t *b, float r, float w, int n, int rim);
