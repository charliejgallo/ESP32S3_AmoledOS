/*
 * MILA KART - the 3D: polygons with textures, drawn in bands.
 *
 * The engine is the one of P4OS's Mila Kart, made for this board: the frame
 * is KT_W x KT_H, a quarter of the screen, and widened as it goes out
 * (milakart.c). There is no frame buffer. A frame is a list in PSRAM
 * (ktr_slot_t), and it is made in two steps that may be on different cores:
 *
 *   1. ktr_build(): each piece's vertices onto the view, its triangles culled
 *      and cut at the near plane, and left ready to draw;
 *   2. ktr_band(): one strip of KT_BAND rows, finished: the pieces in their
 *      order (nearest first), the sky and the sea where nothing was drawn,
 *      the shadows and the glows. The strip and its depth are in internal
 *      RAM. Of every 16 pixels it is known which are covered and how near
 *      the farthest is, so what is behind is left before it is worked out.
 *
 * With two slots one core lists the next frame while the other still draws
 * this one.
 *
 * The camera never rolls, and looking up or down only moves the horizon:
 * the depth is the distance along the ground, and 1 / depth is a plane on
 * the frame.
 *
 * RGB565 in the CPU's byte order; the panel's is made at the very end.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define KT_BAND   16                /* rows a band */
#define KT_ZNEAR  0.35f             /* metres: nothing nearer is drawn */
#define KT_ZSCALE 22600.0f          /* 1 / depth to the 16 bits of the depth */
#define KT_W      184               /* the frame, and twice each way the screen */
#define KT_H      224
#define KT_BANDS  (KT_H / KT_BAND)

typedef struct {
    float x, y, z;              /* the eye, metres (x east, y north, z up) */
    float yaw, pitch;           /* radians; yaw 0 along +x, counter-clockwise */
    float tanfov;               /* tan of half the horizontal field of view */
} kt_cam_t;

/* How a point of the world lands on the frame (ktr_view) */
typedef struct {
    float cx, cy, cz;           /* the eye */
    float fx, fy, rx, ry;       /* ahead and right, on the ground */
    float f;                    /* focal length, pixels */
    float hor, cxo;             /* the horizon's row, the centre column (of the frame) */
    int   x0, y0, x1, y1;       /* the view's rectangle of the frame */
    float yaw;
    float kx;                   /* tan of the half view, with a margin: for what is outside */
} kt_view_t;

/* --------------------------------------------------------------------------
 * What is drawn
 * -------------------------------------------------------------------------- */

/* a piece of the world: its vertices in the world's space, lit beforehand */
typedef struct {
    float   x, y, z;
    int16_t u, v;               /* 1/256 of a repeat of the texture */
    uint8_t l;                  /* the light, 0..255 */
    uint8_t b;                  /* the ground's blend, 0 sand .. 128 grass .. 255 rock */
} kt_wvtx_t;

typedef struct {
    uint8_t a, b, c;
    uint8_t tex;                /* KX_* (kt_tex.h) */
} kt_wtri_t;

typedef struct {
    const kt_wvtx_t *v;
    const kt_wtri_t *t;
    int16_t nv, nt;
} kt_wmesh_t;

/* a mesh of parts that move (the karts), or that stand about (the palms):
 * smooth or flat, by its normals; a colour a triangle */
typedef struct {
    float  x, y, z;
    int8_t nx, ny, nz;          /* unit * 127 */
    int8_t pad;
} kt_mvtx_t;

#define KT_M_DS    0x80             /* on a triangle's colour: both sides are seen */

typedef struct {
    uint16_t a, b, c;
    uint8_t  mat;               /* KM_* (kt_tex.h) */
    uint8_t  flags;             /* KT_M_DS */
} kt_mtri_t;

typedef struct {
    kt_mvtx_t *v;
    kt_mtri_t *t;
    int   nv, nt;
    float r;                    /* its reach from the origin */
} kt_mesh_t;

/* one thing of a view's list */
typedef struct {
    const kt_wmesh_t *w;        /* a piece of the world, or */
    const kt_mesh_t  *m;        /* a mesh, with its place: */
    float o[3];                 /* its origin in the world */
    float ax[3], ay[3], az[3];  /* its x (ahead), y (left) and z (up) in the world, with its scale */
    float dim;                  /* the light it gets, 1 all (in a tunnel's shade less) */
} kt_item_t;

/* over the solid things: flat triangles that let through (the shadows, the
 * glows, the thread) and discs; both behind what is nearer */
typedef struct {
    float    x[3], y[3], z[3];  /* z: 1 / depth of each corner, times KT_ZSCALE */
    int16_t  ya, yb;
    uint16_t col;
    uint8_t  alpha;             /* 0..32 */
    uint8_t  pad;
} kt_flat_t;

typedef struct {
    float    x, y, r;
    uint16_t z;                 /* the depth as the band keeps it */
    uint16_t col;
    uint8_t  alpha, soft;
} kt_disc_t;

#define KT_ITEMS 400
#define KT_FLATS 500
#define KT_DISCS 200

typedef struct {
    kt_view_t   v;
    kt_item_t  *item;           /* KT_ITEMS */
    int         nitem;
    kt_flat_t  *flat;           /* KT_FLATS, in the order they are drawn */
    int         nflat;
    kt_disc_t  *disc;           /* KT_DISCS, far first */
    int         ndisc;
} kt_scene_t;

/* splits a job between the cores: fn(arg, 0) until it is all done, and the
 * other core fn(arg, 1), which does one piece and returns, when it can */
typedef bool (*kt_split_fn)(void (*fn)(void *arg, int part), void *arg);

/* --------------------------------------------------------------------------
 * How a frame is drawn. For the bench: all of them give the same picture,
 * but for KTR_PVS and KTR_LOD (kt_world.h), which choose what goes in it.
 * -------------------------------------------------------------------------- */
enum {
    KTR_SKIP  = 1,              /* what is behind is left before it is worked out; without it, pixel by pixel */
    KTR_NEAR  = 2,              /* the nearest first; without it the list as it was made */
    KTR_PVS   = 8,              /* only what the stretch's list says; without it everything in the view */
    KTR_LOD   = 16,             /* less detail far away; without it all of it */
};
extern int ktr_mode;

/* what one core needs to draw a band: in internal RAM if there is any */
typedef struct ktr_work ktr_work_t;

typedef struct ktr_slot ktr_slot_t;

typedef struct {
    int items, tris, mtris, corners, verts;     /* listed: the world's, the meshes' */
    int dropped;                                /* triangles that did not fit */
} ktr_info_t;

bool ktr_init(void);                /* the sine, the scratch of the geometry */
void ktr_free(void);
ktr_work_t *ktr_work_new(bool *fast);
void ktr_work_free(ktr_work_t *w);
ktr_slot_t *ktr_slot_new(void);
void ktr_slot_free(ktr_slot_t *s);
kt_scene_t *ktr_slot_scene(ktr_slot_t *s);
/* the scene's view and lists are made: its geometry */
void ktr_build(ktr_slot_t *s, ktr_info_t *info);
/* band b (0 .. KT_BANDS - 1), KT_W x KT_BAND pixels */
void ktr_band(const ktr_slot_t *s, int b, ktr_work_t *w, uint16_t *out);
/* the textures changed (kx_init) */
void ktr_textures(void);

void ktr_view(const kt_cam_t *cam, int x0, int y0, int w, int h, kt_view_t *v);
/* A point on the frame: false if behind or too near */
bool ktr_project(const kt_view_t *v, float x, float y, float z, float *sx, float *sy, float *depth);
/* whether a ball may be in the view */
static inline bool ktr_sees(const kt_view_t *v, float x, float y, float r)
{
    float dx = x - v->cx, dy = y - v->cy;
    float d = dx * v->fx + dy * v->fy;
    if (d < -r) return false;
    float lat = dx * v->rx + dy * v->ry;
    if (lat < 0) lat = -lat;
    return lat <= (d > 0 ? d : 0) * v->kx + r * 1.6f + 0.5f;
}

/* The sun, for the meshes: towards it, unit */
void ktr_sun(const float dir[3]);

/* A flat triangle in the world, over the solid things: lift is how much
 * nearer than itself it counts (1.01: a shadow on its ground) */
void ktr_flat(kt_scene_t *s, const float a[3], const float b[3], const float c[3], uint16_t col, int alpha, float lift);
void ktr_disc(kt_scene_t *s, const float p[3], float radius, uint16_t col, int alpha, bool soft, float min_px);
/* a line as thick as half metres each side, facing the eye */
void ktr_line(kt_scene_t *s, const float a[3], const float b[3], float half, uint16_t col, int alpha);
/* the discs far first; after the last one */
void ktr_scene_finish(kt_scene_t *s);

/* a flat triangle of the frame, for the instruments (no depth) */
void ktr_fill(uint16_t *out, int W, int y0, int y1, const float *xs, const float *ys, uint16_t col, int alpha);

/* --------------------------------------------------------------------------
 * The world's pieces as numbers, small: what is seen from a point
 * (kt_world.c makes the stretches' lists with it)
 * -------------------------------------------------------------------------- */
#define KT_IDW 160
#define KT_IDH 96
typedef struct {
    uint16_t z[KT_IDW * KT_IDH];
    uint16_t id[KT_IDW * KT_IDH];
} kt_idbuf_t;
void ktr_id_view(const kt_cam_t *cam, kt_view_t *v);    /* a view of a kt_idbuf_t */
void ktr_id_clear(kt_idbuf_t *b);
void ktr_id_draw(kt_idbuf_t *b, const kt_view_t *v, const kt_wmesh_t *m, uint16_t id);
/* whether a box standing in the world shows any of itself */
bool ktr_id_box(const kt_idbuf_t *b, const kt_view_t *v, float x, float y, float z0, float z1, float r);

/* --------------------------------------------------------------------------
 * Helpers
 * -------------------------------------------------------------------------- */
static inline uint16_t ktr_565(uint32_t rgb)
{
    return (uint16_t)(((rgb >> 8) & 0xF800) | ((rgb >> 5) & 0x07E0) | ((rgb >> 3) & 0x001F));
}

/* d towards s by a32/32 */
static inline uint16_t ktr_blend(uint16_t d, uint16_t s, int a32)
{
    uint32_t dd = (d | ((uint32_t)d << 16)) & 0x07E0F81Fu;
    uint32_t ss = (s | ((uint32_t)s << 16)) & 0x07E0F81Fu;
    uint32_t r = (dd + (((ss - dd) * (uint32_t)a32) >> 5)) & 0x07E0F81Fu;
    return (uint16_t)(r | (r >> 16));
}

extern float ktr_time;              /* seconds, for the sea: the app sets it */
extern float ktr_sea_speed;         /* 0: it is a plain of dust and stays */

static inline uint32_t kt_cycles(void)
{
#if defined(__XTENSA__)
    uint32_t c;
    __asm__ volatile("rsr %0, ccount" : "=a"(c));
    return c;
#else
    extern uint32_t kt_host_cycles(void);
    return kt_host_cycles();
#endif
}

/* 1 / v without the library's call: the chip has the first guess, and two
 * steps leave it a bit or so off */
static inline float kt_rcp(float v)
{
#if defined(__XTENSA__)
    float r, e;
    __asm__("recip0.s %0, %2\n\t"
            "const.s %1, 1\n\t"
            "msub.s %1, %2, %0\n\t"
            "madd.s %0, %0, %1\n\t"
            "const.s %1, 1\n\t"
            "msub.s %1, %2, %0\n\t"
            "maddn.s %0, %0, %1"
            : "=&f"(r), "=&f"(e) : "f"(v));
    return r;
#else
    return 1.0f / v;
#endif
}
static inline float kt_rsqrt(float x)
{
    union { float f; uint32_t i; } u = { x };
    u.i = 0x5f3759dfu - (u.i >> 1);
    u.f *= 1.5f - 0.5f * x * u.f * u.f;
    return u.f * (1.5f - 0.5f * x * u.f * u.f);
}

/* A sine from a table of 1024: no frame takes one from libm */
extern float ktr_sin_tab[1024];
static inline float ktr_sin(float a)
{
    int i = (int)(a * (1024.0f / 6.2831853f) + 1048576.5f);
    return ktr_sin_tab[i & 1023];
}
static inline float ktr_cos(float a)
{
    return ktr_sin(a + 1.5707963f);
}

static inline int kt_iclamp(int v, int a, int b)
{
    return v < a ? a : v > b ? b : v;
}
static inline float kt_clamp(float v, float a, float b)
{
    return v < a ? a : v > b ? b : v;
}
static inline float kt_smooth(float e0, float e1, float v)
{
    float t = kt_clamp((v - e0) / (e1 - e0), 0, 1);
    return t * t * (3 - 2 * t);
}
/* an angle, -pi..pi */
static inline float kt_ang(float a)
{
    while (a > 3.1415927f) a -= 6.2831853f;
    while (a < -3.1415927f) a += 6.2831853f;
    return a;
}
