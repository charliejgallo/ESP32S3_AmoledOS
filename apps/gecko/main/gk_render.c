/*
 * GECKO - the frame (see gk_render.h)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
#include "gk_render.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define PI_F        3.14159265f
#define NEAR_Z      0.35f
#define FAR_Z       150.0f
#define TPM         (64.0f / GK_CELL)                       /* texels a metre, causeway */
#define TPM_G       ((float)GK_GROUND / GK_GROUND_M)        /* the ground's             */
#define TPM_W       (TPM * 0.5f)                            /* the walls': bigger stones */
#define MAX_WALL    48
#define MAX_SPR     320
#define MAX_BOX     72
#define BOX_POLY    5
#define POLY_PTS    8

typedef struct {
    float   sxa, sxb;           /* screen x, a < b                        */
    float   iza, diz;           /* 1/z at a and its step per pixel        */
    float   uza, duz;           /* u/z (texels) likewise                  */
    float   zmin;
    uint8_t shade, theme;
} wall_t;

enum { SP_COIN = 0, SP_BOX, SP_SCEN, SP_GECKO, SP_SHADOW, SP_OBST };

typedef struct {
    float   zc;
    float   sx, sy, scale;      /* the anchor on screen, px a metre       */
    uint8_t kind, theme, var;
    int16_t box;                /* SP_BOX: its first in the box list      */
    uint8_t nbox;
    uint8_t fog;                /* 0..255                                 */
} spr_t;

typedef struct {
    uint8_t  n;                 /* polygons                               */
    uint8_t  np[BOX_POLY];
    uint16_t col[BOX_POLY];
    float    xy[BOX_POLY][POLY_PTS * 2];
} box_t;

struct gk_render {
    const gk_theme_t *th;       /* TH_N worlds                            */
    gk_gecko_fn gecko_fn;
    void      *gecko_ctx;
    const gk_game_t *g;
    const uint8_t *map;

    /* the camera this frame */
    float      cx, cz, sn, cs, h;
    int        theme;           /* the ground's and the sky's             */

    /* sky */
    int16_t    aoff[GK_W];      /* the backdrop's column per screen column, at heading 0 */
    float      ang[GK_W];       /* each column's angle off the heading      */
    uint8_t    col_hf[GK_W], col_hn[GK_W];
    int16_t    pcol[GK_W];      /* the horizon's column for each screen column */
    int16_t    prow[GK_HOR + 1];/* its row for each screen row, -1 the sky only */
    const gk_coins_t *coins;
    uint16_t   sky_row[GK_HOR + 1];
    uint16_t   hill_far, hill_near, fog_c;

    wall_t     wall[MAX_WALL];
    int        nwall;
    int16_t    near_top[GK_W];

    spr_t      spr[MAX_SPR];
    int        nspr;
    box_t      box[MAX_BOX];
    int        nbox;

    const uint8_t *tptr[GK_MIPS][32];   /* a cell's value -> its texture  */

    uint32_t   cyc[GK_PROF_N];
    uint32_t   kind_cyc[8];     /* the bench: sprites' time by kind, and their count */
    uint32_t   kind_n[8];
};

gk_render_t *gk_render_new(void)
{
    gk_render_t *r = (gk_render_t *)gk_calloc(1, sizeof(gk_render_t));
    if (!r) return NULL;
    for (int x = 0; x < GK_W; x++) {
        float a = atan2f((float)x + 0.5f - GK_CX, GK_F);
        r->ang[x] = a;
        r->aoff[x] = (int16_t)(a * (float)GK_SKY_W / (2.0f * PI_F));
    }
    return r;
}

void gk_render_free(gk_render_t *r) { free(r); }
void gk_render_themes(gk_render_t *r, const gk_theme_t *themes) { r->th = themes; }
void gk_render_coins(gk_render_t *r, const gk_coins_t *coins) { r->coins = coins && coins->ok ? coins : NULL; }
void gk_render_gecko(gk_render_t *r, gk_gecko_fn fn, void *ctx)
{
    r->gecko_fn = fn;
    r->gecko_ctx = ctx;
}
uint32_t *gk_render_cycles(gk_render_t *r) { return r->cyc; }
uint32_t *gk_render_kind_stats(gk_render_t *r, uint32_t **counts)
{
    *counts = r->kind_n;
    return r->kind_cyc;
}

/* world to camera: x right, z ahead */
static inline void to_cam(const gk_render_t *r, float x, float z, float *xc, float *zc)
{
    float dx = x - r->cx, dz = z - r->cz;
    *xc = dx * r->cs - dz * r->sn;
    *zc = dx * r->sn + dz * r->cs;
}

static inline int fog_of(float z, float f0, float f1)
{
    int f = (int)((z - f0) * (float)(GK_FOG - 1) / (f1 - f0));
    return f < 0 ? 0 : f > GK_FOG - 1 ? GK_FOG - 1 : f;
}

static inline uint8_t fog255(float z, float f0, float f1)
{
    float f = (z - f0) / (f1 - f0);
    return (uint8_t)(f <= 0 ? 0 : f >= 1 ? 255 : (int)(f * 255.0f));
}

/* ---------------------------------------------------------------------------
 * Prepare
 * ------------------------------------------------------------------------- */

static void add_wall(gk_render_t *r, float xa, float za, float xb, float zb, float ua, float ub,
                     int shade, int theme)
{
    if (r->nwall >= MAX_WALL) return;
    float axc, azc, bxc, bzc;
    to_cam(r, xa, za, &axc, &azc);
    to_cam(r, xb, zb, &bxc, &bzc);
    if (azc < NEAR_Z && bzc < NEAR_Z) return;
    if (azc > FAR_Z && bzc > FAR_Z) return;
    /* clip to the near plane */
    if (azc < NEAR_Z) {
        float t = (NEAR_Z - azc) / (bzc - azc);
        axc += (bxc - axc) * t;
        ua += (ub - ua) * t;
        azc = NEAR_Z;
    } else if (bzc < NEAR_Z) {
        float t = (NEAR_Z - bzc) / (azc - bzc);
        bxc += (axc - bxc) * t;
        ub += (ua - ub) * t;
        bzc = NEAR_Z;
    }
    float sa = GK_CX + GK_F * axc / azc, sb = GK_CX + GK_F * bxc / bzc;
    float ia = 1.0f / azc, ib = 1.0f / bzc;
    if (sa > sb) {
        float t;
        t = sa; sa = sb; sb = t;
        t = ia; ia = ib; ib = t;
        t = ua; ua = ub; ub = t;
    }
    if (sb < 0 || sa > GK_W || sb - sa < 0.25f) return;
    wall_t *w = &r->wall[r->nwall++];
    w->sxa = sa;
    w->sxb = sb;
    w->iza = ia;
    w->diz = (ib - ia) / (sb - sa);
    w->uza = ua * ia;
    w->duz = (ub * ib - ua * ia) / (sb - sa);
    w->zmin = azc < bzc ? azc : bzc;
    w->shade = (uint8_t)shade;
    w->theme = (uint8_t)theme;
}

static void walls_of(gk_render_t *r, const gk_run_t *run)
{
    for (int k = 0; k < run->npiece; k++) {
        const gk_rect_t *p = &run->piece[k];
        /* the sun comes from the south-west: those faces are lit */
        if (r->cx < p->x0) add_wall(r, p->x0, p->z0, p->x0, p->z1, p->z0 * TPM_W, p->z1 * TPM_W, 0, run->theme);
        if (r->cx > p->x1) add_wall(r, p->x1, p->z0, p->x1, p->z1, p->z0 * TPM_W, p->z1 * TPM_W, 1, run->theme);
        if (r->cz < p->z0) add_wall(r, p->x0, p->z0, p->x1, p->z0, p->x0 * TPM_W, p->x1 * TPM_W, 0, run->theme);
        if (r->cz > p->z1) add_wall(r, p->x0, p->z1, p->x1, p->z1, p->x0 * TPM_W, p->x1 * TPM_W, 1, run->theme);
    }
}

static spr_t *spr_add(gk_render_t *r, int kind, float zc)
{
    if (r->nspr >= MAX_SPR) return NULL;
    spr_t *s = &r->spr[r->nspr++];
    memset(s, 0, sizeof *s);
    s->kind = (uint8_t)kind;
    s->zc = zc;
    return s;
}

/* a polygon of a box: camera-space points (xc, y, zc), clipped to the near
 * plane, onto the screen */
static int poly_project(const gk_render_t *r, const float (*in)[3], int n, float *out)
{
    float tmp[POLY_PTS][3];
    int m = 0;
    for (int i = 0; i < n && m < POLY_PTS; i++) {
        const float *a = in[i], *b = in[(i + 1) % n];
        bool ain = a[2] >= NEAR_Z, bin = b[2] >= NEAR_Z;
        if (ain) {
            tmp[m][0] = a[0]; tmp[m][1] = a[1]; tmp[m][2] = a[2];
            m++;
        }
        if (ain != bin && m < POLY_PTS) {
            float t = (NEAR_Z - a[2]) / (b[2] - a[2]);
            tmp[m][0] = a[0] + (b[0] - a[0]) * t;
            tmp[m][1] = a[1] + (b[1] - a[1]) * t;
            tmp[m][2] = NEAR_Z;
            m++;
        }
    }
    for (int i = 0; i < m; i++) {
        out[i * 2] = GK_CX + GK_F * tmp[i][0] / tmp[i][2];
        out[i * 2 + 1] = (float)GK_HOR + GK_F * (r->h - tmp[i][1]) / tmp[i][2];
    }
    return m;
}

/* an axis-aligned box in the world, its visible faces */
static int add_box(gk_render_t *r, float x0, float x1, float y0, float y1, float z0, float z1,
                   uint32_t rgb, uint8_t fog)
{
    if (r->nbox >= MAX_BOX) return -1;
    box_t *b = &r->box[r->nbox];
    b->n = 0;
    float cxw[2] = { x0, x1 }, czw[2] = { z0, z1 };
    float P[8][3];
    for (int i = 0; i < 8; i++) {
        float xc, zc;
        to_cam(r, cxw[i & 1], czw[(i >> 2) & 1], &xc, &zc);
        P[i][0] = xc;
        P[i][1] = (i & 2) ? y1 : y0;
        P[i][2] = zc;
    }
    /* corner i: bit 0 x1, bit 1 y1, bit 2 z1 */
    static const uint8_t faces[6][4] = {
        { 2, 3, 7, 6 },     /* top    */
        { 0, 2, 6, 4 },     /* west   */
        { 1, 5, 7, 3 },     /* east   */
        { 0, 1, 3, 2 },     /* south  */
        { 4, 6, 7, 5 },     /* north  */
        { 0, 4, 5, 1 },     /* bottom */
    };
    bool vis[6] = { r->h > y1, r->cx < x0, r->cx > x1, r->cz < z0, r->cz > z1, r->h < y0 };
    static const int light[6] = { 256, 170, 120, 215, 130, 90 };
    uint16_t fogc = r->fog_c;
    for (int f = 0; f < 6 && b->n < BOX_POLY; f++) {
        if (!vis[f]) continue;
        float in[4][3];
        for (int k = 0; k < 4; k++) memcpy(in[k], P[faces[f][k]], sizeof in[k]);
        int m = poly_project(r, (const float (*)[3])in, 4, b->xy[b->n]);
        if (m < 3) continue;
        uint16_t c = gk_scale(gk_hex(rgb), light[f]);
        if (fog) c = gk_blend(c, fogc, fog);
        b->np[b->n] = (uint8_t)m;
        b->col[b->n] = c;
        b->n++;
    }
    if (!b->n) return -1;
    return r->nbox++;
}

typedef struct { float d0, d1, y0, y1, s0, s1; uint32_t rgb; } part_t;

static void add_item(gk_render_t *r, const gk_run_t *run, const gk_item_t *it, float t_anim)
{
    float xc, zc;
    to_cam(r, it->x, it->z, &xc, &zc);
    if (zc < NEAR_Z || zc > FAR_Z) return;
    const gk_theme_t *th = &r->th[run->theme];
    if (it->type == IT_SCENERY) {
        /* in the fog's last 30 % they are hardly there: not drawn */
        if (zc < 1.0f || fabsf(xc) > zc * 1.4f + 12.0f || zc > th->gfog0 + (th->gfog1 - th->gfog0) * 0.7f) return;
        spr_t *s = spr_add(r, SP_SCEN, zc);
        if (!s) return;
        s->sx = GK_CX + GK_F * xc / zc;
        s->sy = (float)GK_HOR + GK_F * (r->h - it->y) / zc;
        s->scale = GK_F / zc;
        s->theme = run->theme;
        s->var = it->var;
        s->fog = fog255(zc, th->gfog0, th->gfog1);
        return;
    }
    if (fabsf(xc) > zc * 0.8f + 4.0f) return;
    uint8_t fog = fog255(zc, th->fog0, th->fog1);
    if (it->type == IT_COIN) {
        if (it->taken) return;
        spr_t *s = spr_add(r, SP_COIN, zc);
        if (!s) return;
        s->sx = GK_CX + GK_F * xc / zc;
        s->sy = (float)GK_HOR + GK_F * (r->h - it->y) / zc;
        s->scale = GK_F / zc;
        s->fog = fog;
        s->var = (uint8_t)((int)(t_anim * 8.0f + it->s * 0.7f) & 15);
        return;
    }
    if (it->type == IT_GAP) return;
    int h = run->h, rh = (h + 1) & 3;
    float hx = gk_hx(h), hz = gk_hz(h), rx = gk_hx(rh), rz = gk_hz(rh);
    /* the rendered obstacles: a sprite standing at the middle of its length */
    int ob = it->type == IT_LOW ? (it->var ? OB_ROCK : OB_LOG) : it->type == IT_HIGH ? OB_BEAM : OB_BLOCK;
    if (th->ob[ob].n) {
        float mx, mz;
        to_cam(r, it->x + hx * it->len * 0.5f, it->z + hz * it->len * 0.5f, &mx, &mz);
        if (mz < NEAR_Z) return;
        spr_t *s = spr_add(r, SP_OBST, mz);
        if (!s) return;
        s->sx = GK_CX + GK_F * mx / mz;
        s->sy = (float)GK_HOR + GK_F * r->h / mz;
        s->scale = GK_F / mz;
        s->theme = run->theme;
        s->var = (uint8_t)ob;
        s->fog = fog;
        return;
    }
    /* the prototype's: boxes in the run's frame, from the item's centre (its
     * own lane for a block or a stone, the causeway's middle otherwise) */
    part_t part[3];
    int np = 0;
    switch (it->type) {
    case IT_LOW:
        if (it->var == 0) part[np++] = (part_t){ -GK_HALF + 0.15f, GK_HALF - 0.15f, 0.0f, 0.55f, 0.0f, it->len, 0x7A4A22 };
        else part[np++] = (part_t){ -0.5f, 0.5f, 0.0f, 0.5f, 0.0f, it->len, 0x8A8070 };
        break;
    case IT_HIGH:
        part[np++] = (part_t){ -GK_HALF - 0.2f, GK_HALF + 0.2f, 1.05f, 1.45f, 0.0f, it->len, 0x6A4424 };
        part[np++] = (part_t){ -GK_HALF - 0.4f, -GK_HALF + 0.05f, 0.0f, 1.45f, 0.0f, it->len, 0x5A3A1E };
        part[np++] = (part_t){ GK_HALF - 0.05f, GK_HALF + 0.4f, 0.0f, 1.45f, 0.0f, it->len, 0x5A3A1E };
        break;
    case IT_BLOCK:
        part[np++] = (part_t){ -0.5f, 0.5f, 0.0f, 1.9f, 0.0f, it->len, 0x908878 };
        break;
    default:
        return;
    }
    spr_t *s = spr_add(r, SP_BOX, zc);
    if (!s) return;
    s->box = (int16_t)r->nbox;
    s->nbox = 0;
    for (int k = 0; k < np; k++) {
        float ax = it->x + hx * part[k].s0 + rx * part[k].d0, az = it->z + hz * part[k].s0 + rz * part[k].d0;
        float bx = it->x + hx * part[k].s1 + rx * part[k].d1, bz = it->z + hz * part[k].s1 + rz * part[k].d1;
        int bi = add_box(r, ax < bx ? ax : bx, ax < bx ? bx : ax, part[k].y0, part[k].y1,
                         az < bz ? az : bz, az < bz ? bz : az, part[k].rgb, fog);
        if (bi >= 0) s->nbox++;
    }
    if (!s->nbox) r->nspr--;
}

static void sort_spr(gk_render_t *r)
{
    /* far to near; shell sort (no qsort in the apps' symbol table) */
    int n = r->nspr;
    for (int gap = n / 2; gap > 0; gap /= 2) {
        for (int i = gap; i < n; i++) {
            spr_t t = r->spr[i];
            int j = i;
            while (j >= gap && r->spr[j - gap].zc < t.zc) {
                r->spr[j] = r->spr[j - gap];
                j -= gap;
            }
            r->spr[j] = t;
        }
    }
}

void gk_render_prepare(gk_render_t *r, const gk_game_t *g)
{
    uint32_t k0 = gk_cycles();
    r->g = g;
    r->map = g->w->map;
    r->cx = g->cam_x;
    r->cz = g->cam_z;
    r->sn = sinf(g->cam_yaw);
    r->cs = cosf(g->cam_yaw);
    r->h = GK_CAM_H;
    r->theme = g->theme;
    const gk_theme_t *th = &r->th[r->theme];
    r->fog_c = gk_hex(th->sky_hor);
    r->hill_far = gk_hex(th->hill_far);
    r->hill_near = gk_hex(th->hill_near);
    for (int y = 0; y <= GK_HOR; y++) {
        float t = (float)y / (float)GK_HOR;
        t = t * t;
        r->sky_row[y] = gk_hex(gk_mix(th->sky_top, th->sky_hor, (int)(t * 256.0f)));
    }
    /* the horizon, by heading: the rendered one, or the prototype's hills */
    float yaw = g->cam_yaw;
    if (th->pano) {
        const int pw = th->pano_w, ph = th->pano_h;
        const float k = (float)pw / (2.0f * PI_F);
        for (int x = 0; x < GK_W; x++) {
            int i = (int)((yaw + r->ang[x]) * k + (float)pw * 64.5f) % pw;
            r->pcol[x] = (int16_t)i;
        }
        for (int y = 0; y <= GK_HOR; y++) {
            float up = (float)(GK_HOR - y) - 0.5f;
            int row = ph - 1 - (int)(atan2f(up, GK_F) * k);     /* atanf is not exported */
            r->prow[y] = (int16_t)(row < 0 ? -1 : row >= ph ? ph - 1 : row);
        }
    } else if (th->hills) {
        int base = (int)(yaw * (float)GK_SKY_W / (2.0f * PI_F));
        for (int x = 0; x < GK_W; x++) {
            int i = (base + r->aoff[x]) & (GK_SKY_W - 1);
            r->col_hf[x] = th->hills[i];
            r->col_hn[x] = th->hills[GK_SKY_W + i];
        }
    } else {
        memset(r->col_hf, 0, sizeof r->col_hf);
        memset(r->col_hn, 0, sizeof r->col_hn);
    }
    /* textures by cell value and mip */
    for (int m = 0; m < GK_MIPS; m++) {
        for (int v = 0; v < 32; v++) {
            int t = v >> 3, c = v & 7;
            r->tptr[m][v] = (t < TH_N && c > 0 && c < CL_N) ? r->th[t].tex[c][m] : r->th[0].tex[CL_PAVE][m];
        }
    }
    /* walls and things, of every run in the map */
    r->nwall = 0;
    r->nspr = 0;
    r->nbox = 0;
    const gk_world_t *w = g->w;
    for (int i = 0; i < GK_RUNS; i++) {
        const gk_run_t *run = &w->run[i];
        if (!run->used || !run->stamped) continue;
        walls_of(r, run);
        for (int k = 0; k < run->nitem; k++) add_item(r, run, &run->item[k], g->t_state);
    }
    /* the gecko and its shadow */
    {
        float gx = g->wx + g->vis_x, gz = g->wz + g->vis_z;
        float xc, zc;
        to_cam(r, gx, gz, &xc, &zc);
        if (zc > NEAR_Z) {
            bool over = gk_world_cell(w, gx, gz) != 0 && g->y > -0.3f;
            if (over && g->state != GS_FALL && r->gecko_fn) {
                spr_t *s = spr_add(r, SP_SHADOW, zc + 0.01f);
                if (s) {
                    s->sx = GK_CX + GK_F * xc / zc;
                    s->sy = (float)GK_HOR + GK_F * r->h / zc;
                    s->scale = GK_F / zc;
                    s->var = (uint8_t)(g->y > 2.0f ? 0 : 255 - (int)(g->y * 110.0f));
                }
            }
            spr_t *s = spr_add(r, SP_GECKO, zc);
            if (s) {
                s->sx = GK_CX + GK_F * xc / zc;
                s->sy = (float)GK_HOR + GK_F * (r->h - g->y) / zc;
                s->scale = GK_F / zc;
            }
        }
    }
    sort_spr(r);
    for (int i = 0; i < r->nspr; i++) r->kind_n[r->spr[i].kind & 7]++;
    r->cyc[GK_PROF_PREP] += gk_cycles() - k0;
}

/* ---------------------------------------------------------------------------
 * The band
 * ------------------------------------------------------------------------- */

static void draw_sky(gk_render_t *r, gk_img_t *im, int y0, int y1)
{
    int ye = y1 < GK_HOR ? y1 : GK_HOR;
    const gk_theme_t *th = &r->th[r->theme];
    if (th->pano) {
        for (int y = y0; y < ye; y++) {
            uint16_t *d = im->px + (size_t)y * GK_W;
            uint16_t sky = r->sky_row[y];
            int pr = r->prow[y];
            if (pr < 0) {
                for (int x = 0; x < GK_W; x++) d[x] = sky;
                continue;
            }
            const uint8_t *row = th->pano + (size_t)pr * th->pano_w;
            const uint16_t *pal = th->pano_pal;
            for (int x = 0; x < GK_W; x++) {
                uint8_t i = row[r->pcol[x]];
                d[x] = i ? pal[i] : sky;
            }
        }
        return;
    }
    for (int y = y0; y < ye; y++) {
        uint16_t *d = im->px + (size_t)y * GK_W;
        uint16_t sky = r->sky_row[y];
        int up = GK_HOR - y;
        for (int x = 0; x < GK_W; x++) {
            uint16_t c = sky;
            if (up <= r->col_hn[x]) c = r->hill_near;
            else if (up <= r->col_hf[x]) c = r->hill_far;
            d[x] = c;
        }
    }
}

static void draw_walls(gk_render_t *r, gk_img_t *im, uint8_t *mask, int y0, int y1)
{
    if (y1 <= GK_HOR) return;
    for (int x = 0; x < GK_W; x++) r->near_top[x] = -1;
    const float fh = GK_F * r->h, fb = GK_F * (r->h + GK_DEPTH);
    for (int i = 0; i < r->nwall; i++) {
        const wall_t *w = &r->wall[i];
        const gk_theme_t *th = &r->th[w->theme];
        int xa = (int)ceilf(w->sxa - 0.5f), xb = (int)floorf(w->sxb - 0.5f) + 1;
        if (xa < 0) xa = 0;
        if (xb > GK_W) xb = GK_W;
        /* two columns at a time, sampled at the pair's centre */
        xa &= ~1;
        for (int x = xa; x < xb; x += 2) {
            float t = (float)x + 1.0f - w->sxa;
            float iz = w->iza + w->diz * t;
            if (iz <= 0) continue;
            float z = 1.0f / iz;
            float topf = (float)GK_HOR + fh * iz, botf = (float)GK_HOR + fb * iz;
            int top = (int)ceilf(topf - 0.5f), bot = (int)ceilf(botf - 0.5f);
            int nt = r->near_top[x];
            int ra = top, rb = bot;
            if (nt >= 0 && top <= nt) {
                if (rb > nt) rb = nt;       /* a nearer wall is there */
            } else {
                r->near_top[x] = (int16_t)top;
                if (x + 1 < GK_W) r->near_top[x + 1] = (int16_t)top;
            }
            int two = x + 1 < GK_W && x + 1 < xb + 1 ? 2 : 1;
            if (ra < y0) ra = y0;
            if (rb > y1) rb = y1;
            if (ra >= rb) continue;
            float u = (w->uza + w->duz * t) * z;
            float dv = z * (1.0f / GK_F) * TPM_W;   /* texels a row */
            int mip = 0;
            float st = dv;
            while (st > 1.6f && mip < GK_MIPS - 1) {
                st *= 0.5f;
                mip++;
            }
            const uint8_t *tex = th->face[mip];
            int sz = GK_TEX >> mip, msk = sz - 1, lg = GK_TEX_LG - mip;
            int tu = ((int)u >> mip) & msk;
            int f = fog_of(z, th->fog0, th->fog1);
            int32_t v = (int32_t)(((float)ra + 0.5f - topf) * dv * 65536.0f) >> mip;
            int32_t dvf = (int32_t)(dv * 65536.0f) >> mip;
            uint16_t *d = im->px + (size_t)ra * GK_W + x;
            uint8_t *m = mask + (size_t)(ra - y0) * GK_W + x;
            /* darker every few metres down: the shade changes at these rows */
            float rows_m = GK_F * iz;                    /* rows a metre */
            int y = ra;
            for (int sh = w->shade; sh < GK_SHADES && y < rb; sh++) {
                int ye = sh == GK_SHADES - 1 ? rb : (int)(topf + rows_m * (float)(sh - w->shade + 1) * 3.5f);
                if (ye > rb) ye = rb;
                const uint16_t *pal = th->pal + ((size_t)(sh * GK_FOG + f) << 8);
                if (two == 2) {
                    for (; y < ye; y++, d += GK_W, m += GK_W, v += dvf) {
                        uint32_t p = pal[tex[(((v >> 16) & msk) << lg) | tu]];
                        *(uint32_t *)d = p | (p << 16);
                        *(uint16_t *)m = 0x0202;
                    }
                } else {
                    for (; y < ye; y++, d += GK_W, m += GK_W, v += dvf) {
                        *d = pal[tex[(((v >> 16) & msk) << lg) | tu]];
                        *m = 2;
                    }
                }
            }
        }
    }
}

static void draw_floor(gk_render_t *r, gk_img_t *im, uint8_t *mask, int y0, int y1)
{
    const gk_theme_t *tg = &r->th[r->theme];
    const float K = TPM * 65536.0f, KG = TPM_G * 65536.0f;
    const float rx = r->cs, rz = -r->sn, fx = r->sn, fz = r->cs;
    /* the camera in texels, wrapped to one turn of the torus (153.6 m, which
     * is also 16 of the ground's tiles) so it fits in 32 bits: no 64-bit
     * conversion, which the firmware does not export (__fixsfdi) */
    const float per = (float)GK_MAP * GK_CELL;
    float wx = r->cx - floorf(r->cx / per) * per, wz = r->cz - floorf(r->cz / per) * per;
    uint32_t cam_u = (uint32_t)(int32_t)(wx * K), cam_v = (uint32_t)(int32_t)(wz * K);
    uint32_t cam_gu = (uint32_t)(int32_t)(wx * KG), cam_gv = (uint32_t)(int32_t)(wz * KG);
    const uint8_t *map = r->map;
    int ys = y0 > GK_HOR ? y0 : GK_HOR;
    for (int y = ys; y < y1; y++) {
        uint16_t *d = im->px + (size_t)y * GK_W;
        uint8_t *m = mask + (size_t)(y - y0) * GK_W;
        float dy = (float)y + 0.5f - (float)GK_HOR;
        float zp = GK_F * r->h / dy, zg = GK_F * (r->h + GK_DEPTH) / dy;
        if (zp > FAR_Z) {
            for (int x = 0; x < GK_W; x++) if (m[x] != 2) d[x] = r->fog_c;
            continue;
        }
        /* the causeway's plane. Sampled once every two pixels (the pair's
         * centre), one mip level up: it halved the floor's time, and near
         * the camera a texel is wider than two pixels anyway */
        float xc0 = (1.0f - GK_CX) * zp / GK_F, step = 2.0f * zp / GK_F;
        uint32_t u = cam_u + (uint32_t)(int32_t)((rx * xc0 + fx * zp) * K);
        uint32_t v = cam_v + (uint32_t)(int32_t)((rz * xc0 + fz * zp) * K);
        int32_t du = (int32_t)(rx * step * K), dvv = (int32_t)(rz * step * K);
        float tst = step * TPM * 0.8f;
        int mip = 0;
        while (tst > 1.0f && mip < GK_MIPS - 1) {
            tst *= 0.5f;
            mip++;
        }
        const uint8_t *const *tp = r->tptr[mip];
        int sh = 16 + mip, msk = (GK_TEX >> mip) - 1, lg = GK_TEX_LG - mip;
        const uint16_t *prow[TH_N];
        for (int t = 0; t < TH_N; t++)
            prow[t] = r->th[t].pal + ((size_t)fog_of(zp, r->th[t].fog0, r->th[t].fog1) << 8);
        /* the ground's */
        int gf = fog_of(zg, tg->gfog0, tg->gfog1);
        bool gfogged = gf >= GK_FOG - 1 || zg > tg->gfog1;
        uint32_t gu = 0, gv = 0;
        int32_t gdu = 0, gdv = 0;
        float gstep = 2.0f * zg / GK_F;
        if (!gfogged) {
            /* (fogged it is one colour, and its coordinates would not fit) */
            float gxc0 = (1.0f - GK_CX) * zg / GK_F;
            gu = cam_gu + (uint32_t)(int32_t)((rx * gxc0 + fx * zg) * KG);
            gv = cam_gv + (uint32_t)(int32_t)((rz * gxc0 + fz * zg) * KG);
            gdu = (int32_t)(rx * gstep * KG);
            gdv = (int32_t)(rz * gstep * KG);
        }
        float gts = gstep * TPM_G * 0.8f;
        int gmip = 0;
        while (gts > 1.0f && gmip < GK_MIPS - 1) {
            gts *= 0.5f;
            gmip++;
        }
        const uint8_t *gt = tg->ground[gmip];
        int gsh = 16 + gmip, gmsk = (GK_GROUND >> gmip) - 1, glg = GK_GROUND_LG - gmip;
        const uint16_t *gpal = tg->pal + ((size_t)gf << 8);
        uint16_t fogc = r->fog_c;
        for (int x = 0; x < GK_W; x += 2, u += (uint32_t)du, v += (uint32_t)dvv, gu += (uint32_t)gdu, gv += (uint32_t)gdv) {
            uint8_t c = map[(((v >> 22) & (GK_MAP - 1)) << GK_MAP_SH) | ((u >> 22) & (GK_MAP - 1))];
            if (c) {
                const uint8_t *t = tp[c & 31];
                uint32_t p = prow[c >> 3][t[(((v >> sh) & msk) << lg) | ((u >> sh) & msk)]];
                *(uint32_t *)&d[x] = p | (p << 16);
                *(uint16_t *)&m[x] = 0x0101;
            } else {
                uint16_t p = gfogged ? fogc : gpal[gt[(((gv >> gsh) & gmsk) << glg) | ((gu >> gsh) & gmsk)]];
                if (m[x] != 2) d[x] = p;
                if (m[x + 1] != 2) d[x + 1] = p;
            }
        }
    }
}

/* the prototype's coin: a spinning gold disc */
static void draw_coin(gk_img_t *im, const spr_t *s, uint16_t fogc)
{
    float rad = 0.26f * s->scale;
    if (rad < 0.8f) return;
    float spin = cosf((float)s->var * (3.14159f / 8.0f));
    float rx = rad * (0.25f + 0.75f * fabsf(spin)), ry = rad;
    float xy[24];
    uint16_t c0 = gk_hex(0xB07810), c1 = gk_hex(0xFFD040), c2 = gk_hex(0xFFF4B0);
    if (s->fog) {
        c0 = gk_blend(c0, fogc, s->fog);
        c1 = gk_blend(c1, fogc, s->fog);
        c2 = gk_blend(c2, fogc, s->fog);
    }
    for (int k = 0; k < 12; k++) {
        float a = (float)k * (3.14159f / 6.0f);
        xy[k * 2] = s->sx + cosf(a) * rx;
        xy[k * 2 + 1] = s->sy - ry + sinf(a) * ry;
    }
    gk_poly(im, xy, 12, c0);
    for (int k = 0; k < 12; k++) {
        float a = (float)k * (3.14159f / 6.0f);
        xy[k * 2] = s->sx + cosf(a) * rx * 0.72f;
        xy[k * 2 + 1] = s->sy - ry + sinf(a) * ry * 0.72f;
    }
    gk_poly(im, xy, 12, c1);
    if (rad > 4) {
        gk_disc(im, (int)((s->sx - rx * 0.25f) * 16), (int)((s->sy - ry * 1.35f) * 16), (int)(rad * 0.18f * 16), c2, 220);
    }
}

int gk_dbg_parts = 0xF;
int gk_dbg_kinds = 0xFF;   /* the bench: which sprite kinds draw (bit = SP_*) */    /* the bench: which parts draw (1 sky, 2 walls, 4 floor, 8 sprites) */

void gk_render_band(gk_render_t *r, gk_img_t *im, uint8_t *mask, int y0, int y1)
{
    uint32_t k0 = gk_cycles();
    memset(mask, 0, (size_t)(y1 - y0) * GK_W);
    if (gk_dbg_parts & 1) draw_sky(r, im, y0, y1);
    uint32_t k1 = gk_cycles();
    if (gk_dbg_parts & 2) draw_walls(r, im, mask, y0, y1);
    uint32_t k2 = gk_cycles();
    if (gk_dbg_parts & 4) draw_floor(r, im, mask, y0, y1);
    uint32_t k3 = gk_cycles();
    r->cyc[GK_PROF_SKY] += k1 - k0;
    r->cyc[GK_PROF_WALL] += k2 - k1;
    r->cyc[GK_PROF_FLOOR] += k3 - k2;

    const uint8_t *mk_base = mask - (size_t)y0 * GK_W;
    for (int i = 0; i < ((gk_dbg_parts & 8) ? r->nspr : 0); i++) {
        const spr_t *s = &r->spr[i];
        if (!(gk_dbg_kinds & (1 << s->kind))) continue;
        uint32_t ks = gk_cycles();
        switch (s->kind) {
        case SP_SCEN: {
            const gk_theme_t *th = &r->th[s->theme];
            const gk_mip_t *mp = &th->scenery[s->var % GK_SCENERY];
            if (!mp->n) break;
            float top = s->sy - th->scen_h[s->var % GK_SCENERY] * s->scale;
            if (top >= y1 || s->sy < y0) break;
            im->mk = mk_base;
            im->mk_y = (int16_t)((float)GK_HOR + GK_F * r->h / s->zc);
            im->pairs = 1;
            gk_mip_draw(im, mp, s->sx, s->sy, s->scale / mp->ppm, GK_H, false, gk_hex(th->sky_hor), s->fog, 256);
            im->mk = NULL;
            im->pairs = 0;
            break;
        }
        case SP_COIN:
            if (r->coins) {
                const gk_mip_t *m = &r->coins->f[s->var & 7];
                /* the sprite's foot is 0.28 m under the coin's middle */
                gk_mip_draw(im, m, s->sx, s->sy + 0.28f * s->scale, s->scale / m->ppm, GK_H, false, r->fog_c, s->fog, 256);
            } else {
                draw_coin(im, s, r->fog_c);
            }
            break;
        case SP_OBST: {
            const gk_mip_t *m = &r->th[s->theme].ob[s->var];
            gk_mip_draw(im, m, s->sx, s->sy, s->scale / m->ppm, GK_H, false, r->fog_c, s->fog, 256);
            break;
        }
        case SP_BOX:
            for (int b = 0; b < s->nbox; b++) {
                const box_t *bx = &r->box[s->box + b];
                for (int p = 0; p < bx->n; p++) gk_poly(im, bx->xy[p], bx->np[p], bx->col[p]);
            }
            break;
        case SP_SHADOW: {
            int rxs = (int)(0.42f * s->scale), rys = (int)(0.16f * s->scale) + 1;
            gk_shadow(im, (int)s->sx, (int)s->sy, rxs, rys, s->var * 150 / 255);
            break;
        }
        case SP_GECKO:
            if (r->gecko_fn) r->gecko_fn(im, r->g, s->sx, s->sy, s->scale, r->gecko_ctx);
            break;
        default:
            break;
        }
        r->kind_cyc[s->kind & 7] += gk_cycles() - ks;
    }
    r->cyc[GK_PROF_SPRITE] += gk_cycles() - k3;
}

/* ---------------------------------------------------------------------------
 * The prototype's gecko: shapes, seen from behind (stage 3 replaces it with
 * the renders)
 * ------------------------------------------------------------------------- */

static void ell(gk_img_t *im, float cx, float cy, float rx, float ry, uint16_t c)
{
    float xy[24];
    for (int k = 0; k < 12; k++) {
        float a = (float)k * (3.14159f / 6.0f);
        xy[k * 2] = cx + cosf(a) * rx;
        xy[k * 2 + 1] = cy + sinf(a) * ry;
    }
    gk_poly(im, xy, 12, c);
}

void gk_render_gecko_shapes(gk_img_t *im, const gk_game_t *g, float sx, float sy, float k, void *ctx)
{
    (void)ctx;
    uint16_t skin = gk_hex(0x58C83A), dark = gk_hex(0x2C7A22), spot = gk_hex(0x1E4A18), eye = gk_hex(0xF0C020);
    float t = g->anim_t, ph = t * 11.0f;          /* the stride */
    float lean = g->lean * 0.10f * k;
    switch (g->anim) {
    case AN_SLIDE: {
        /* flat on its belly, legs out */
        ell(im, sx - 0.42f * k, sy - 0.10f * k, 0.16f * k, 0.07f * k, dark);
        ell(im, sx + 0.42f * k, sy - 0.10f * k, 0.16f * k, 0.07f * k, dark);
        ell(im, sx, sy - 0.18f * k, 0.36f * k, 0.18f * k, skin);
        ell(im, sx, sy - 0.40f * k, 0.22f * k, 0.17f * k, skin);
        ell(im, sx - 0.15f * k, sy - 0.52f * k, 0.08f * k, 0.07f * k, eye);
        ell(im, sx + 0.15f * k, sy - 0.52f * k, 0.08f * k, 0.07f * k, eye);
        break;
    }
    case AN_JUMP:
    case AN_FALL:
    case AN_CRASH: {
        /* spread like on a window */
        float wob = g->anim == AN_CRASH ? sinf(t * 30.0f) * 0.05f * k : 0.0f;
        float up = g->anim == AN_FALL ? 0.0f : 0.0f;
        ell(im, sx - 0.40f * k + wob, sy - 0.95f * k - up, 0.09f * k, 0.20f * k, dark);
        ell(im, sx + 0.40f * k + wob, sy - 0.95f * k - up, 0.09f * k, 0.20f * k, dark);
        ell(im, sx - 0.32f * k + wob, sy - 0.25f * k - up, 0.10f * k, 0.18f * k, dark);
        ell(im, sx + 0.32f * k + wob, sy - 0.25f * k - up, 0.10f * k, 0.18f * k, dark);
        ell(im, sx + wob, sy - 0.18f * k, 0.07f * k, 0.30f * k, skin);
        ell(im, sx + wob, sy - 0.62f * k, 0.28f * k, 0.40f * k, skin);
        ell(im, sx + wob, sy - 1.15f * k, 0.24f * k, 0.20f * k, skin);
        ell(im, sx - 0.16f * k + wob, sy - 1.28f * k, 0.09f * k, 0.09f * k, eye);
        ell(im, sx + 0.16f * k + wob, sy - 1.28f * k, 0.09f * k, 0.09f * k, eye);
        break;
    }
    default: {
        /* upright, sprinting on its hind legs; the tail swings */
        float bob = fabsf(sinf(ph)) * 0.06f * k;
        float la = sinf(ph), lb = -la;
        float tail = sinf(ph * 0.5f) * 0.10f * k;
        if (g->anim == AN_IDLE) {
            bob = sinf(t * 3.0f) * 0.02f * k;
            la = lb = 0;
            tail = sinf(t * 2.0f) * 0.05f * k;
        }
        ell(im, sx + tail, sy - 0.12f * k, 0.07f * k, 0.22f * k, dark);          /* the tail, near us */
        ell(im, sx - 0.17f * k, sy - 0.14f * k - (la > 0 ? la * 0.18f * k : 0), 0.09f * k, 0.15f * k, dark);
        ell(im, sx + 0.17f * k, sy - 0.14f * k - (lb > 0 ? lb * 0.18f * k : 0), 0.09f * k, 0.15f * k, dark);
        float by = sy - 0.62f * k - bob;
        ell(im, sx + lean, by, 0.25f * k, 0.36f * k, skin);
        ell(im, sx + lean - 0.08f * k, by - 0.10f * k, 0.05f * k, 0.05f * k, spot);
        ell(im, sx + lean + 0.10f * k, by + 0.08f * k, 0.05f * k, 0.05f * k, spot);
        ell(im, sx + lean + 0.02f * k, by - 0.24f * k, 0.04f * k, 0.04f * k, spot);
        ell(im, sx + lean - 0.27f * k, by - 0.12f * k + la * 0.06f * k, 0.07f * k, 0.12f * k, dark);  /* arms */
        ell(im, sx + lean + 0.27f * k, by - 0.12f * k + lb * 0.06f * k, 0.07f * k, 0.12f * k, dark);
        float hy = by - 0.46f * k;
        ell(im, sx + lean * 1.3f, hy, 0.24f * k, 0.19f * k, skin);
        ell(im, sx + lean * 1.3f - 0.18f * k, hy - 0.10f * k, 0.09f * k, 0.09f * k, eye);
        ell(im, sx + lean * 1.3f + 0.18f * k, hy - 0.10f * k, 0.09f * k, 0.09f * k, eye);
        break;
    }
    }
}
