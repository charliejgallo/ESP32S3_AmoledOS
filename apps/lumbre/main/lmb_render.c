/*
 * LUMBRE - the picture
 *
 * The canvas is the screen in halves, 184 x 224, blown up x2 into the
 * lv_canvas (lmb_present); in a run only the band of the map is drawn and
 * pushed. A cell is 20 px (P4OS's 32 times 5/8: the art was drawn again at
 * that size by the same scripts). Every frame:
 *
 *  1. the floor's albedo (built once per floor into PSRAM: tiles, the
 *     walls' faces and tops, decals, contact shadows) is copied in for the
 *     window the camera shows, and the water's frame over it;
 *  2. the light: a grid of nodes every 10 px (half a cell), each the sum
 *     of the lights that reach it (falloff, colour, flicker, and the
 *     light's own shadowcast mask so walls throw shadows), interpolated
 *     across every 10x10 block and multiplied into it; the theme's mist rides on it.
 *     A block of a cell the hero remembers but does not see becomes its
 *     dim blue memory (a 64K table); one never seen stays black;
 *  3. lava, flames and glowing things go on unlit, with a halo;
 *  4. figures and tall things in depth order, each lit by the light at
 *     its feet (never darker than a third, so a monster in the dark still
 *     reads), see-through for the wraith, white for a blink when hit,
 *     dissolving into embers when they die;
 *  5. particles, bolts, bursts, floating numbers, the aim and the path.
 */
#include "lmb.h"

#include "aos_hal.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#if !defined(AOS_SIM) && !defined(AOS_SIM_BUILTIN)
#pragma GCC optimize("O2")
#endif

#define T   LMB_T
#define HT  (LMB_T / 2)
#define NS  LMB_NODE
#define SC(v) ((int)((v) * LMB_T / 32))       /* a P4OS pixel length, here (integers) */

/* world pixel -> cell, and -> node, rounding down also below zero */
static inline int cell_of(int v) { return v >= 0 ? v / T : -((-v + T - 1) / T); }
static inline int node_of(int v) { return v >= 0 ? v / NS : -((-v + NS - 1) / NS); }

static const lmb_set_t *S_tiles, *S_water, *S_lava, *S_items, *S_icons, *S_logo, *S_altar, *S_stairs, *S_door,
    *S_fire;
static const lmb_set_t *S_prop[P_N];
static const lmb_set_t *S_hero[CL_N][AN_N];
static const lmb_set_t *S_mon[M_N][AN_N];
static int s_theme_loaded = -1;

static const char *const ANIM_NAMES[AN_N] = { "idle", "move", "attack", "cast", "hurt", "death" };

static const lmb_set_t *set_anim(const char *base, int an)
{
    char nm[32];
    snprintf(nm, sizeof nm, "%s.%s", base, ANIM_NAMES[an]);
    const lmb_set_t *s = lmb_set(nm);
    return s;
}

static void load_sets(void)
{
    if (S_items) return;
    S_items = lmb_set("items");
    S_icons = lmb_set("icons");
    S_logo = lmb_set("logo");
    S_water = lmb_set("t.water");
    S_lava = lmb_set("t.lava");
    S_altar = lmb_set("p.altar");
    S_stairs = lmb_set("p.stairs");
    S_door = lmb_set("p.door");
    S_fire = lmb_set("p.brazier");
    for (int p = 1; p < P_N; p++) S_prop[p] = lmb_props[p].set ? lmb_set(lmb_props[p].set) : NULL;
    for (int c = 0; c < CL_N; c++)
        for (int an = 0; an < AN_N; an++) S_hero[c][an] = set_anim(lmb_classes[c].set, an);
    for (int m = 0; m < M_N; m++)
        for (int an = 0; an < AN_N; an++) {
            S_mon[m][an] = set_anim(lmb_mons[m].set, an);
        }
}

/* ---- set up ------------------------------------------------------------------- */

bool lmb_render_init(lmb_app_t *a)
{
    load_sets();
    if (!a->lights) a->lights = (lmb_light_t *)lmb_alloc(sizeof(lmb_light_t) * LMB_MAXLIGHT);
    if (!a->mist) {
        a->mist = (uint8_t *)lmb_alloc(128 * 128);
        if (a->mist) {
            /* two octaves of value noise, wrapped */
            uint32_t s = 77;
            uint8_t g1[8][8], g2[16][16];
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < 8; x++) g1[y][x] = (uint8_t)lmb_rnd(&s, 256);
            for (int y = 0; y < 16; y++)
                for (int x = 0; x < 16; x++) g2[y][x] = (uint8_t)lmb_rnd(&s, 256);
            for (int y = 0; y < 128; y++)
                for (int x = 0; x < 128; x++) {
                    float fx = x / 16.0f, fy = y / 16.0f;
                    int x0 = (int)fx, y0 = (int)fy;
                    float tx = fx - x0, ty = fy - y0;
                    tx = tx * tx * (3 - 2 * tx);
                    ty = ty * ty * (3 - 2 * ty);
                    float v1 = (g1[y0 & 7][x0 & 7] * (1 - tx) + g1[y0 & 7][(x0 + 1) & 7] * tx) * (1 - ty) +
                               (g1[(y0 + 1) & 7][x0 & 7] * (1 - tx) + g1[(y0 + 1) & 7][(x0 + 1) & 7] * tx) * ty;
                    fx = x / 8.0f;
                    fy = y / 8.0f;
                    x0 = (int)fx;
                    y0 = (int)fy;
                    tx = fx - x0;
                    ty = fy - y0;
                    float v2 = (g2[y0 & 15][x0 & 15] * (1 - tx) + g2[y0 & 15][(x0 + 1) & 15] * tx) * (1 - ty) +
                               (g2[(y0 + 1) & 15][x0 & 15] * (1 - tx) + g2[(y0 + 1) & 15][(x0 + 1) & 15] * tx) * ty;
                    float v = (v1 * 0.7f + v2 * 0.3f) / 255.0f;
                    v = (v - 0.48f) * 2.6f;
                    if (v < 0) v = 0;
                    if (v > 1) v = 1;
                    a->mist[y * 128 + x] = (uint8_t)(v * 255);
                }
        }
    }
    if (!a->memlut) {
        a->memlut = (uint16_t *)lmb_alloc(65536 * 2);
        if (a->memlut) {
            for (int p = 0; p < 65536; p++) {
                int r = (p >> 11) << 3, gg = ((p >> 5) & 63) << 2, b = (p & 31) << 3;
                int lum = (r * 3 + gg * 6 + b) / 10;
                int mr = lum * 17 / 100 + r / 22, mg = lum * 21 / 100 + gg / 22, mb = lum * 38 / 100 + b / 20;
                a->memlut[p] = (uint16_t)(((mr >> 3) << 11) | ((mg >> 2) << 5) | (mb >> 3));
            }
        }
    }
    int nn = (LMB_CW / NS + 4) * (LMB_CH / NS + 4) * 3;
    if (nn > a->nodes_cap) {
        lmb_free(a->nodes);
        a->nodes = (uint16_t *)lmb_alloc((size_t)nn * 2);
        a->nodes_cap = a->nodes ? nn : 0;
    }
    if (!a->alb) {
        a->alb = (uint16_t *)lmb_alloc((size_t)LMB_MW * LMB_T * LMB_MH * LMB_T * 2);
        a->lava_nodes = (uint16_t *)lmb_alloc((size_t)(LMB_MW * 2 + 1) * (LMB_MH * 2 + 1) * 3 * 2);
    }
    return a->lights && a->mist && a->memlut && a->nodes && a->alb && a->lava_nodes;
}

void lmb_render_free(lmb_app_t *a)
{
    lmb_free(a->alb);
    lmb_free(a->lights);
    lmb_free(a->mist);
    lmb_free(a->memlut);
    lmb_free(a->nodes);
    lmb_free(a->lava_nodes);
    a->alb = NULL;
    a->lights = NULL;
    a->mist = NULL;
    a->memlut = NULL;
    a->nodes = NULL;
    a->lava_nodes = NULL;
    a->nodes_cap = 0;
    S_items = NULL;
    s_theme_loaded = -1;
}

/* ---- pixels -------------------------------------------------------------------- */

static inline uint16_t mul565(uint16_t p, int lr, int lg, int lb)
{
    int r = ((p >> 11) * lr) >> 8, g = (((p >> 5) & 63) * lg) >> 8, b = ((p & 31) * lb) >> 8;
    if (r > 31) r = 31;
    if (g > 63) g = 63;
    if (b > 31) b = 31;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static inline uint16_t add565(uint16_t p, int ar, int ag, int ab)
{
    int r = (p >> 11) + ar, g = ((p >> 5) & 63) + ag, b = (p & 31) + ab;
    if (r > 31) r = 31;
    if (g > 63) g = 63;
    if (b > 31) b = 31;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static inline uint16_t mix565(uint16_t a, uint16_t b, int t)   /* t 0..256 toward b */
{
    int r = (a >> 11) + ((((b >> 11) - (a >> 11)) * t) >> 8);
    int g = ((a >> 5) & 63) + (((((b >> 5) & 63) - ((a >> 5) & 63)) * t) >> 8);
    int bb = (a & 31) + ((((b & 31) - (a & 31)) * t) >> 8);
    return (uint16_t)((r << 11) | (g << 5) | bb);
}

/* A frame of a set into a 16-bit buffer (dst, dw x dh): its anchor at
 * (fx, fy). light: per channel x256 for lit pixels; alpha 0..256; flash
 * 0..256 toward white; dissolve 0..256 eats pixels by a hash. */
typedef struct {
    int lr, lg, lb;
    int alpha;
    int flash;
    int dissolve;
    bool flip;
    bool memory;
    uint16_t *memlut;
} blit_t;

static void blit(uint16_t *dst, int dw, int dh, const lmb_set_t *s, int fi, int fx, int fy, const blit_t *o)
{
    if (!s || fi < 0 || fi >= s->n) return;
    const lmb_frame_t *f = &s->f[fi];
    const uint16_t *px = lmb_px(s, fi);
    const uint8_t *fl = lmb_fl(s, fi);
    int x0 = o->flip ? fx - (s->fw - s->ax) : fx - s->ax;
    int y0 = fy - s->ay + f->y;
    for (int r = 0; r < f->h; r++) {
        int y = y0 + r;
        if (y < 0) continue;
        if (y >= dh) break;
        uint16_t *row = dst + y * dw;
        const uint16_t *sp = px + r * f->w;
        const uint8_t *sf = fl + r * f->w;
        for (int c = 0; c < f->w; c++) {
            uint8_t k = sf[c];
            if (!k) continue;
            int x = o->flip ? x0 + s->fw - 1 - f->x - c : x0 + f->x + c;
            if (x < 0 || x >= dw) continue;
            if (o->dissolve) {
                uint32_t h = (uint32_t)(c * 73856093u ^ r * 19349663u);
                h ^= h >> 13;
                if ((int)(h & 255) < o->dissolve) continue;
            }
            uint16_t p = sp[c];
            if (o->memory) p = o->memlut ? o->memlut[p] : p;
            else if (k == 1) p = mul565(p, o->lr, o->lg, o->lb);
            if (o->flash) p = mix565(p, 0xFFFF, o->flash);
            if (o->alpha < 256) p = mix565(row[x], p, o->alpha);
            row[x] = p;
        }
    }
}

/* into the albedo: anchor at (fx, fy) in world pixels, no light */
static void blit_alb(lmb_app_t *a, const lmb_set_t *s, int fi, int fx, int fy)
{
    blit_t o = { 256, 256, 256, 256, 0, 0, false, false, NULL };
    blit(a->alb, a->aw, a->ah, s, fi, fx, fy, &o);
}

/* ---- the albedo of a floor ---------------------------------------------------------- */

static inline uint32_t chash(int x, int y, uint32_t s)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + s * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    h *= 0x7FEB352Du;
    return h ^ (h >> 15);
}

static bool is_wall(const lmb_game_t *g, int x, int y)
{
    if (x < 0 || y < 0 || x >= g->w || y >= g->h) return true;
    return g->map[y][x].t == C_WALL;
}

static void tile_copy(lmb_app_t *a, const lmb_set_t *s, int fi, int x, int y)
{
    if (!s || fi >= s->n) return;
    const uint16_t *px = lmb_px(s, fi);
    for (int r = 0; r < T; r++) memcpy(a->alb + (y * T + r) * a->aw + x * T, px + r * T, T * 2);
}

static void darken_rect(lmb_app_t *a, int x0, int y0, int w, int h, int k0, int k1, bool vert)
{
    /* a gradient of darkness from k0 to k1 (x256 kept) across w or h */
    for (int r = 0; r < h; r++)
        for (int c = 0; c < w; c++) {
            int t = vert ? r * 256 / (h > 1 ? h - 1 : 1) : c * 256 / (w > 1 ? w - 1 : 1);
            int k = k0 + ((k1 - k0) * t >> 8);
            uint16_t *p = &a->alb[(y0 + r) * a->aw + x0 + c];
            *p = mul565(*p, k, k, k);
        }
}

void lmb_build_albedo(lmb_app_t *a)
{
    lmb_game_t *g = a->g;
    load_sets();
    a->aw = g->w * LMB_T;
    a->ah = g->h * LMB_T;
    if (s_theme_loaded != g->theme || !S_tiles) {
        S_tiles = lmb_set(lmb_theme_sets[g->theme]);
        s_theme_loaded = g->theme;
    }
    memset(a->alb, 0, (size_t)a->aw * a->ah * 2);
    if (!S_tiles) return;
    uint32_t sd = g->seed + g->depth;
    for (int y = 0; y < g->h; y++)
        for (int x = 0; x < g->w; x++) {
            const lmb_cell_t *c = &g->map[y][x];
            uint32_t h = chash(x, y, sd);
            if (c->t == C_WALL) {
                if (!is_wall(g, x, y + 1)) {
                    tile_copy(a, S_tiles, 6 + (int)(h % 4), x, y);
                } else {
                    int m = 0;
                    if (!is_wall(g, x, y - 1)) m |= 1;
                    if (!is_wall(g, x + 1, y)) m |= 2;
                    if (!is_wall(g, x - 1, y)) m |= 8;
                    tile_copy(a, S_tiles, 10 + m, x, y);
                }
                continue;
            }
            if (c->t == C_WATER || c->t == C_DEEP) {
                tile_copy(a, S_water, (int)(h % 4), x, y);
                if (c->t == C_DEEP) darken_rect(a, x * T, y * T, T, T, 150, 150, false);
            } else if (c->t == C_LAVA) {
                tile_copy(a, S_lava, (int)(h % 4), x, y);
            } else {
                tile_copy(a, S_tiles, (int)(h % 6), x, y);
            }
        }
    /* contact shadows: under the faces, beside the walls, round water */
    for (int y = 0; y < g->h; y++)
        for (int x = 0; x < g->w; x++) {
            const lmb_cell_t *c = &g->map[y][x];
            if (c->t == C_WALL) continue;
            int px = x * T, py = y * T;
            if (is_wall(g, x, y - 1)) darken_rect(a, px, py, T, SC(9), 110, 256, true);
            if (is_wall(g, x - 1, y)) darken_rect(a, px, py, SC(6), T, 150, 256, false);
            if (is_wall(g, x + 1, y)) darken_rect(a, px + T - SC(6), py, SC(6), T, 256, 150, false);
            bool wet = c->t != C_WATER && c->t != C_DEEP && c->t != C_LAVA;
            if (wet && y > 0 && (g->map[y - 1][x].t == C_WATER || g->map[y - 1][x].t == C_DEEP)) darken_rect(a, px, py, T, SC(4), 140, 256, true);
            if (wet && y < g->h - 1 && (g->map[y + 1][x].t == C_WATER || g->map[y + 1][x].t == C_DEEP)) darken_rect(a, px, py + T - SC(4), T, SC(4), 256, 140, true);
            /* water and lava cells get a lip on their top edge from the floor above */
            if ((c->t == C_WATER || c->t == C_DEEP || c->t == C_LAVA) && y > 0 &&
                g->map[y - 1][x].t != c->t && g->map[y - 1][x].t != C_WALL && !(c->t == C_DEEP && g->map[y - 1][x].t == C_WATER)) {
                darken_rect(a, px, py, T, 2, 90, 200, true);
            }
        }
    /* decals and the things on walls; doors and stairs */
    for (int y = 0; y < g->h; y++)
        for (int x = 0; x < g->w; x++) {
            const lmb_cell_t *c = &g->map[y][x];
            int cx = x * T + HT, by = y * T + T;
            if (c->t == C_DOOR || c->t == C_DOOROPEN) blit_alb(a, S_door, c->t == C_DOOROPEN, cx, by);
            if (c->t == C_STAIRS) blit_alb(a, S_stairs, 0, cx, by);
            if (!c->prop) continue;
            const lmb_propdef_t *pd = &lmb_props[c->prop];
            if (pd->kind == PK_WALL || pd->kind == PK_DECAL || (pd->kind == PK_FLOOR && c->prop != P_LANTERN)) {
                const lmb_set_t *s = S_prop[c->prop];
                int fi = pd->var ? c->var % pd->var : 0;
                if (s && fi >= s->n) fi = 0;
                blit_alb(a, s, fi, cx, by);
            }
        }
    /* blood where things died */
    for (int y = 0; y < g->h; y++)
        for (int x = 0; x < g->w; x++) {
            if (!(g->map[y][x].fl & F_BLOOD)) continue;
            uint32_t h = chash(x, y, 99);
            for (int k = 0; k < 12; k++) {
                h = h * 1103515245u + 12345u;
                int px = x * T + SC(8) + (int)((h >> 8) % SC(16)), py = y * T + SC(14) + (int)((h >> 16) % SC(14));
                a->alb[py * a->aw + px] = mul565(a->alb[py * a->aw + px], 150, 60, 60);
            }
        }
    /* the glow of lava, baked: a node every half cell */
    int nw = g->w * 2 + 1, nh = g->h * 2 + 1;
    memset(a->lava_nodes, 0, (size_t)nw * nh * 3 * 2);
    for (int ny = 0; ny < nh; ny++)
        for (int nx = 0; nx < nw; nx++) {
            int wx = nx * NS, wy = ny * NS;
            int acc = 0;
            for (int dy = -2; dy <= 2; dy++)
                for (int dx = -2; dx <= 2; dx++) {
                    int cx = wx / T + dx, cy = wy / T + dy;
                    if (cx < 0 || cy < 0 || cx >= g->w || cy >= g->h || g->map[cy][cx].t != C_LAVA) continue;
                    float ddx = (float)(cx * T + HT - wx), ddy = (float)(cy * T + HT - wy);
                    float d = sqrtf(ddx * ddx + ddy * ddy);
                    float f = 1.0f - d / LMB_S(72.0f);
                    if (f > 0) acc += (int)(f * f * 160);
                }
            if (acc > 600) acc = 600;
            uint16_t *n = &a->lava_nodes[(ny * nw + nx) * 3];
            n[0] = (uint16_t)(acc);
            n[1] = (uint16_t)(acc * 45 / 100);
            n[2] = (uint16_t)(acc * 15 / 100);
        }
    a->alb_dirty = false;
}

/* ---- lights ---------------------------------------------------------------------------- */

static void add_light(lmb_app_t *a, int wx, int wy, int cx, int cy, int rad, uint32_t rgb, int pow, int flick, int dyn)
{
    if (a->nlights >= LMB_MAXLIGHT || rad <= 0) return;
    lmb_light_t *L = &a->lights[a->nlights++];
    L->x = (int16_t)wx;
    L->y = (int16_t)wy;
    L->cx = (uint8_t)lmb_clampi(cx, 0, LMB_MW - 1);
    L->cy = (uint8_t)lmb_clampi(cy, 0, LMB_MH - 1);
    L->rad = (uint8_t)(rad > LMB_LRAD ? LMB_LRAD : rad);
    L->r = (uint8_t)(rgb >> 16);
    L->g = (uint8_t)(rgb >> 8);
    L->b = (uint8_t)rgb;
    L->pow = (uint8_t)lmb_clampi(pow, 0, 255);
    L->flick = (uint8_t)flick;
    L->dyn = (uint8_t)dyn;
    lmb_light_compute(a->g, L);
}

static void cell_light_accumulate(lmb_app_t *a)
{
    lmb_game_t *g = a->g;
    memset(a->cellvis_light, 0, sizeof a->cellvis_light);
    for (int i = 0; i < a->nlights; i++) {
        lmb_light_t *L = &a->lights[i];
        int R = L->rad;
        for (int dy = -R; dy <= R; dy++)
            for (int dx = -R; dx <= R; dx++) {
                int x = L->cx + dx, y = L->cy + dy;
                if (x < 0 || y < 0 || x >= g->w || y >= g->h || !L->vis[dy + LMB_LRAD][dx + LMB_LRAD]) continue;
                float ddx = (float)(x * T + HT - L->x), ddy = (float)(y * T + HT - L->y);
                float d = sqrtf(ddx * ddx + ddy * ddy) / (R * (float)T + HT);
                if (d >= 1) continue;
                int v = (int)((1 - d) * (1 - d) * L->pow * 2.2f);
                v += a->cellvis_light[y][x];
                a->cellvis_light[y][x] = (uint8_t)(v > 255 ? 255 : v);
            }
    }
    for (int y = 0; y < g->h; y++)
        for (int x = 0; x < g->w; x++)
            if (g->map[y][x].t == C_LAVA) {
                for (int dy = -1; dy <= 1; dy++)
                    for (int dx = -1; dx <= 1; dx++) {
                        int xx = x + dx, yy = y + dy;
                        if (xx >= 0 && yy >= 0 && xx < g->w && yy < g->h && a->cellvis_light[yy][xx] < 120)
                            a->cellvis_light[yy][xx] = 120;
                    }
            }
}

/* the floor's own lights: torches, candles, braziers, mushrooms, lanterns */
void lmb_lights_rebuild(lmb_app_t *a)
{
    lmb_game_t *g = a->g;
    a->nlights = 0;
    for (int y = 0; y < g->h; y++)
        for (int x = 0; x < g->w; x++) {
            const lmb_cell_t *c = &g->map[y][x];
            if (!c->prop) continue;
            const lmb_propdef_t *pd = &lmb_props[c->prop];
            if (!pd->lrad) continue;
            if (pd->kind == PK_WALL) add_light(a, x * T + HT, y * T + SC(30), x, lmb_mini(y + 1, g->h - 1), pd->lrad, pd->lrgb, pd->lpow, 1, 0);
            else add_light(a, x * T + HT, y * T + HT, x, y, pd->lrad, pd->lrgb, pd->lpow, pd->anim ? 1 : 0, 0);
        }
    for (int y = 0; y < g->h; y++)
        for (int x = 0; x < g->w; x++)
            if (g->map[y][x].t == C_ALTAR) add_light(a, x * T + HT, y * T + SC(4), x, y, 7, 0xFF9040, 200, 1, 0);
    a->nstatic = a->nlights;
    lmb_lights_dynamic(a);
}

/* the hero's light and the monsters' glows: every turn */
void lmb_lights_dynamic(lmb_app_t *a)
{
    lmb_game_t *g = a->g;
    if (!g) return;
    a->nlights = a->nstatic;
    lmb_ent_t *h = &g->e[0];
    const lmb_classdef_t *cd = &lmb_classes[g->cls];
    int rad = lmb_hero_light(g);
    uint32_t col = cd->glow ? cd->glow : 0xFFD8B0;
    int pow = cd->glow ? 105 : 90;
    if (g->light_t) { pow += 40; col = 0xFFF0D0; }
    if (h->alive || g->state == 2) add_light(a, h->x * T + HT, h->y * T + SC(12), h->x, h->y, rad, col, pow, cd->glow ? 1 : 0, 1);
    for (int i = 1; i < g->ne; i++) {
        lmb_ent_t *e = &g->e[i];
        const lmb_mondef_t *d = &lmb_mons[e->type];
        if (!e->alive || !d->glow || e->submerged) continue;
        add_light(a, e->x * T + HT, e->y * T + SC(12), e->x, e->y, d->big ? 4 : 2, d->glow, d->big ? 120 : 70, 1, 1);
    }
    cell_light_accumulate(a);
}

int lmb_cell_light(lmb_app_t *a, int x, int y)
{
    if (x < 0 || y < 0 || x >= LMB_MW || y >= LMB_MH) return 0;
    return a->cellvis_light[y][x];
}

/* ---- the frame ---------------------------------------------------------------------------- */

static int light_flick(const lmb_light_t *L, uint32_t now, int i)
{
    if (!L->flick) return 256;
    float t = (float)now;
    float f = 1.0f + 0.07f * sinf(t * 0.0131f + i * 1.7f) + 0.045f * sinf(t * 0.0337f + i * 2.9f) +
              0.025f * sinf(t * 0.071f + i);
    return (int)(f * 256);
}

typedef struct {
    int nx0, ny0, nnx, nny;
} nodes_t;

static void compute_nodes(lmb_app_t *a, int camx, int camy, nodes_t *N)
{
    lmb_game_t *g = a->g;
    N->nx0 = node_of(camx);
    N->ny0 = node_of(camy);
    N->nnx = a->cw / NS + 3;
    N->nny = a->ch / NS + 3;
    uint32_t amb = lmb_theme_ambient[g->theme];
    int ar = (int)((amb >> 16) & 255), ag = (int)((amb >> 8) & 255), ab = (int)(amb & 255);
    /* which lights touch the view */
    int act[LMB_MAXLIGHT], nact = 0, flk[LMB_MAXLIGHT];
    for (int i = 0; i < a->nlights; i++) {
        lmb_light_t *L = &a->lights[i];
        int R = L->rad * T + HT;
        if (L->x + R < camx || L->x - R > camx + a->cw || L->y + R < camy || L->y - R > camy + a->ch) continue;
        flk[nact] = light_flick(L, a->now, i);
        act[nact++] = i;
    }
    int lnw = g->w * 2 + 1;
    float lava_pulse = 1.0f + 0.12f * sinf(a->now * 0.0021f);
    for (int j = 0; j < N->nny; j++)
        for (int i = 0; i < N->nnx; i++) {
            int wx = (N->nx0 + i) * NS, wy = (N->ny0 + j) * NS;
            int r = ar, gg = ag, b = ab;
            /* cells this node touches: one, two or four */
            int cxb = cell_of(wx), cyb = cell_of(wy);
            int cxa = (wx % T) ? cxb : cell_of(wx - 1), cya = (wy % T) ? cyb : cell_of(wy - 1);
            for (int k = 0; k < nact; k++) {
                lmb_light_t *L = &a->lights[act[k]];
                float dx = (float)(wx - L->x), dy = (float)(wy - L->y);
                float R = L->rad * (float)T + HT;
                float d2 = dx * dx + dy * dy;
                if (d2 >= R * R) continue;
                int v = 0, n = 0;
                for (int cy = cya; cy <= cyb; cy++)
                    for (int cx = cxa; cx <= cxb; cx++) {
                        int mx = cx - L->cx + LMB_LRAD, my = cy - L->cy + LMB_LRAD;
                        n++;
                        if (mx >= 0 && my >= 0 && mx <= 2 * LMB_LRAD && my <= 2 * LMB_LRAD) v += L->vis[my][mx];
                    }
                if (!v) continue;
                float f = 1.0f - sqrtf(d2) / R;
                f = f * f * (float)L->pow / 100.0f * (float)flk[k] / 256.0f * (float)v / (float)n;
                r += (int)(f * L->r);
                gg += (int)(f * L->g);
                b += (int)(f * L->b);
            }
            int lx = N->nx0 + i, ly = N->ny0 + j;
            if (lx >= 0 && ly >= 0 && lx < lnw && ly < g->h * 2 + 1) {
                const uint16_t *ln = &a->lava_nodes[(ly * lnw + lx) * 3];
                r += (int)(ln[0] * lava_pulse);
                gg += (int)(ln[1] * lava_pulse);
                b += (int)(ln[2] * lava_pulse);
            }
            uint16_t *o = &a->nodes[(j * N->nnx + i) * 3];
            o[0] = (uint16_t)lmb_mini(r, 1000);
            o[1] = (uint16_t)lmb_mini(gg, 1000);
            o[2] = (uint16_t)lmb_mini(b, 1000);
        }
}

static const uint8_t MIST_COL[TH_N][3] = { { 10, 11, 16 }, { 12, 8, 16 }, { 9, 13, 14 }, { 6, 3, 2 } };
static const uint8_t MIST_AMT[TH_N] = { 110, 100, 170, 60 };

/* the light pass over the canvas, block by block (a block is NS x NS and
 * lies inside one cell: T is two of them) */
static void light_pass(lmb_app_t *a, int camx, int camy, const nodes_t *N)
{
    lmb_game_t *g = a->g;
    uint16_t *cv = a->px;
    int cw = a->cw, ch = a->ch;
    int th = g->theme;
    int mox = (int)(a->now / 110) & 127, moy = (int)(a->now / 260) & 127;
    int mr = MIST_COL[th][0], mg = MIST_COL[th][1], mb = MIST_COL[th][2], mamt = MIST_AMT[th];
    for (int j = 0; j < N->nny - 1; j++) {
        int wy0 = (N->ny0 + j) * NS;
        int sy0 = wy0 - camy;
        if (sy0 >= ch || sy0 + NS <= 0) continue;
        for (int i = 0; i < N->nnx - 1; i++) {
            int wx0 = (N->nx0 + i) * NS;
            int sx0 = wx0 - camx;
            if (sx0 >= cw || sx0 + NS <= 0) continue;
            int cx = cell_of(wx0), cy = cell_of(wy0);
            int ys = lmb_maxi(0, -sy0), ye = lmb_mini(NS, ch - sy0);
            int xs = lmb_maxi(0, -sx0), xe = lmb_mini(NS, cw - sx0);
            uint8_t fl = (wx0 < 0 || wy0 < 0 || cx >= g->w || cy >= g->h) ? 0 : g->map[cy][cx].fl;
            if (!(fl & F_SEEN)) {
                for (int y = ys; y < ye; y++) memset(cv + (sy0 + y) * cw + sx0 + xs, 0, (size_t)(xe - xs) * 2);
                continue;
            }
            if (!(fl & F_VIS)) {
                for (int y = ys; y < ye; y++) {
                    uint16_t *row = cv + (sy0 + y) * cw + sx0;
                    for (int x = xs; x < xe; x++) row[x] = a->memlut[row[x]];
                }
                continue;
            }
            const uint16_t *n00 = &a->nodes[(j * N->nnx + i) * 3], *n10 = n00 + 3;
            const uint16_t *n01 = &a->nodes[((j + 1) * N->nnx + i) * 3], *n11 = n01 + 3;
            for (int y = ys; y < ye; y++) {
                /* left and right edges at this row (x NS), then across (x NS):
                 * the weights add up to NS*NS = 100, and 655/65536 is 1/100 */
                int l0 = n00[0] * (NS - y) + n01[0] * y, l1 = n00[1] * (NS - y) + n01[1] * y, l2 = n00[2] * (NS - y) + n01[2] * y;
                int r0 = n10[0] * (NS - y) + n11[0] * y, r1 = n10[1] * (NS - y) + n11[1] * y, r2 = n10[2] * (NS - y) + n11[2] * y;
                uint16_t *row = cv + (sy0 + y) * cw + sx0;
                const uint8_t *mrow = a->mist + (((wy0 + y + moy) & 127) << 7);
                for (int x = xs; x < xe; x++) {
                    /* lights are x256 per 255 of colour: 1.0 = 255 */
                    int lr = ((l0 * (NS - x) + r0 * x) * 655) >> 16, lg = ((l1 * (NS - x) + r1 * x) * 655) >> 16,
                        lb = ((l2 * (NS - x) + r2 * x) * 655) >> 16;
                    uint16_t p = mul565(row[x], lr + 1, lg + 1, lb + 1);
                    int m = mrow[(wx0 + x + mox) & 127];
                    if (m) {
                        int k = (m * mamt) >> 8;
                        int lit = (lr + lg + lb) / 3 + 40;
                        p = add565(p, (k * mr * lit) >> 16, (k * mg * 2 * lit) >> 16, (k * mb * lit) >> 16);
                    }
                    row[x] = p;
                }
            }
        }
    }
}

/* the light at a world point, x256 per channel, from the nodes */
static void light_at(lmb_app_t *a, const nodes_t *N, int wx, int wy, int *lr, int *lg, int *lb)
{
    int i = node_of(wx) - N->nx0, j = node_of(wy) - N->ny0;
    if (i < 0 || j < 0 || i >= N->nnx || j >= N->nny) {
        *lr = *lg = *lb = 60;
        return;
    }
    const uint16_t *n = &a->nodes[(j * N->nnx + i) * 3];
    *lr = n[0];
    *lg = n[1];
    *lb = n[2];
}

/* additive glow round a light */
static void halo(lmb_app_t *a, int sx, int sy, int rad, uint32_t rgb, int pow)
{
    uint16_t *cv = a->px;
    int r = (int)((rgb >> 16) & 255), g = (int)((rgb >> 8) & 255), b = (int)(rgb & 255);
    int r2 = rad * rad;
    for (int y = -rad; y <= rad; y++) {
        int yy = sy + y;
        if (yy < 0 || yy >= a->ch) continue;
        for (int x = -rad; x <= rad; x++) {
            int xx = sx + x;
            if (xx < 0 || xx >= a->cw) continue;
            int d2 = x * x + y * y;
            if (d2 >= r2) continue;
            int f = 256 - d2 * 256 / r2;
            f = (f * f >> 8) * pow >> 8;
            uint16_t *p = &cv[yy * a->cw + xx];
            *p = add565(*p, (r * f) >> 13, (g * f) >> 12, (b * f) >> 13);
        }
    }
}

/* ---- figures ------------------------------------------------------------------------------------ */

typedef struct {
    int16_t y;                  /* sort key: feet */
    uint8_t kind;               /* 0 entity, 1 prop, 2 item, 3 bones */
    uint8_t idx;
    int16_t x0, y0;
} draw_t;

static int anim_frame(const lmb_set_t *s, uint32_t t, int period, bool loop)
{
    if (!s || !s->n) return 0;
    int f = (int)(t / (uint32_t)period);
    if (loop) return f % s->n;
    return f >= s->n ? s->n - 1 : f;
}

static const lmb_set_t *ent_set(lmb_app_t *a, int i, int an)
{
    lmb_game_t *g = a->g;
    lmb_ent_t *e = &g->e[i];
    const lmb_set_t *s = i == 0 ? S_hero[g->cls][an] : S_mon[e->type][an];
    if (!s) s = i == 0 ? S_hero[g->cls][AN_IDLE] : S_mon[e->type][AN_IDLE];
    return s;
}

static void draw_entity(lmb_app_t *a, const nodes_t *N, int i, int camx, int camy)
{
    /* the board's GCC cannot tell i is in range and refuses to build */
    if (i < 0 || i >= LMB_MAXENT) return;
    lmb_game_t *g = a->g;
    lmb_ent_t *e = &g->e[i];
    lmb_vis_t *v = &a->vis[i];
    uint32_t now = a->now;
    /* position: the move's tween, the lunge */
    float px = v->vx, py = v->vy;
    if (v->lunge_t0 && now >= v->lunge_t0 && now < v->lunge_t0 + 180) {
        float t = (float)(now - v->lunge_t0) / 180.0f;
        float k = t < 0.4f ? t / 0.4f : (1 - t) / 0.6f;
        px += v->lx * k * LMB_S(9.0f);
        py += v->ly * k * LMB_S(9.0f);
    }
    int an = AN_IDLE;
    uint32_t at = now;
    bool moving = now < v->move_t0 + 130 && now >= v->move_t0;
    if (v->dying) {
        an = i == 0 ? AN_DEATH : AN_HURT;
        at = now - v->dead_t0;
    } else if (v->anim != AN_IDLE && now >= v->anim_t0 && now < v->anim_t0 + 420) {
        an = v->anim;
        at = now - v->anim_t0;
    } else if (moving) {
        an = AN_MOVE;
        at = now - v->move_t0;
    }
    if (v->lunge_t0 && now >= v->lunge_t0 && now < v->lunge_t0 + 220 && !v->dying) {
        an = AN_ATTACK;
        at = now - v->lunge_t0;
    }
    if (v->flash_t0 && now >= v->flash_t0 && now < v->flash_t0 + 200 && !v->dying) {
        an = AN_HURT;
        at = 0;
    }
    const lmb_set_t *s = ent_set(a, i, an);
    int fi;
    switch (an) {
    case AN_MOVE: fi = anim_frame(s, at, 40, true); break;
    case AN_ATTACK: fi = anim_frame(s, at, 42, false); break;
    case AN_CAST: fi = anim_frame(s, at, 80, false); break;
    case AN_DEATH: fi = anim_frame(s, at, 120, false); break;
    case AN_HURT: fi = 0; break;
    default: fi = anim_frame(s, now + (uint32_t)i * 137, i == 0 ? 170 : 210, true); break;
    }
    blit_t o;
    memset(&o, 0, sizeof o);
    int footx = (int)px + HT - camx, footy = (int)py + SC(28) - camy;
    if (i > 0 && lmb_mons[e->type].big) footy += 1;
    int lr, lg, lb;
    light_at(a, N, (int)px + HT, (int)py + HT, &lr, &lg, &lb);
    /* never darker than a third: a figure in the dark still reads */
    int floor_ = i == 0 ? 110 : 80;
    lr = lmb_maxi(lr * 9 / 10 + 20, floor_);
    lg = lmb_maxi(lg * 9 / 10 + 20, floor_);
    lb = lmb_maxi(lb * 9 / 10 + 20, floor_ + 10);
    o.lr = lmb_mini(lr, 330);
    o.lg = lmb_mini(lg, 330);
    o.lb = lmb_mini(lb, 330);
    o.alpha = 256;
    if (i > 0 && lmb_mons[e->type].ghost) o.alpha = 170;
    if (i == 0 && g->invis_t) o.alpha = 110;
    o.flip = v->facing;
    if (v->flash_t0 && now >= v->flash_t0 && now < v->flash_t0 + 120) o.flash = 200;
    if (i > 0 && e->frozen) {
        o.lr = o.lr * 7 / 10;
        o.lg = o.lg * 9 / 10;
        o.lb = lmb_mini(o.lb * 14 / 10, 400);
    }
    if (v->dying && i > 0) {
        int t = (int)(now - v->dead_t0);
        o.dissolve = lmb_clampi(t * 256 / 600, 0, 256);
        if (o.dissolve >= 256) return;
    }
    /* a soft shadow under the feet */
    if (!v->dying && !(i > 0 && (lmb_mons[e->type].flags & MF_FLY))) {
        uint16_t *cv = a->px;
        int rw = (i > 0 && lmb_mons[e->type].big) ? 10 : 6;
        for (int y = -1; y <= 1; y++)
            for (int x = -rw; x <= rw; x++) {
                int xx = footx + x, yy = footy + y;
                if (xx < 0 || yy < 0 || xx >= a->cw || yy >= a->ch) continue;
                int d = x * x * 64 / (rw * rw) + y * y * 28;
                if (d > 64) continue;
                int k = 256 - (64 - d) * 2;
                cv[yy * a->cw + xx] = mul565(cv[yy * a->cw + xx], k, k, k);
            }
    }
    if (i > 0 && (lmb_mons[e->type].flags & MF_FLY)) footy -= SC(6) + (int)(1.5f * sinf((float)now * 0.006f + i));
    blit(a->px, a->cw, a->ch, s, fi, footx, footy, &o);
}

static void draw_prop_sprite(lmb_app_t *a, const nodes_t *N, int x, int y, int camx, int camy, bool memory)
{
    lmb_game_t *g = a->g;
    const lmb_cell_t *c = &g->map[y][x];
    const lmb_set_t *s;
    int fi = 0;
    if (c->t == C_ALTAR) {
        s = S_altar;
        fi = anim_frame(s, a->now, 120, true);
    } else {
        s = S_prop[c->prop];
        const lmb_propdef_t *pd = &lmb_props[c->prop];
        if (c->prop == P_CHEST_OPEN) fi = 1;
        else if (c->prop == P_LANTERN) fi = 7;
        else if (pd->var) fi = c->var % pd->var;
        else if (pd->anim) fi = anim_frame(s, a->now + (uint32_t)(x * 97 + y * 31), 110, true);
    }
    if (!s) return;
    blit_t o;
    memset(&o, 0, sizeof o);
    o.alpha = 256;
    if (memory) {
        o.memory = true;
        o.memlut = a->memlut;
    } else {
        int lr, lg, lb;
        light_at(a, N, x * T + HT, y * T + SC(24), &lr, &lg, &lb);
        o.lr = lmb_mini(lr + 10, 330);
        o.lg = lmb_mini(lg + 10, 330);
        o.lb = lmb_mini(lb + 14, 330);
    }
    int fx = x * T + HT - camx, fy = y * T + T - camy;
    if (s == S_icons) fy -= SC(4);
    blit(a->px, a->cw, a->ch, s, fi, fx, fy, &o);
}

static int cmp_draw(const void *p, const void *q)
{
    const draw_t *a = (const draw_t *)p, *b = (const draw_t *)q;
    if (a->y != b->y) return a->y - b->y;
    return a->kind - b->kind;
}

/* ---- particles, effects ------------------------------------------------------------------------- */

static void part_add(lmb_app_t *a, float x, float y, float vx, float vy, int life, uint32_t rgb, int kind)
{
    if (a->npart >= LMB_MAXPART) return;
    lmb_part_t *p = &a->part[a->npart++];
    p->x = x;
    p->y = y;
    p->vx = vx;
    p->vy = vy;
    p->life = (uint16_t)life;
    p->age = 0;
    p->rgb = rgb;
    p->kind = (uint8_t)kind;
}

void lmb_parts_burst(lmb_app_t *a, float x, float y, int n, uint32_t rgb, uint8_t kind)
{
    for (int k = 0; k < n; k++) {
        float ang = (float)lmb_rnd(&a->seed_fx, 628) / 100.0f;
        float sp = 0.4f + (float)lmb_rnd(&a->seed_fx, 100) / 60.0f;
        float vy = sinf(ang) * sp - (kind == 1 ? 0.8f : kind == 4 ? 0.4f : 0.6f);
        part_add(a, x, y, cosf(ang) * sp, vy, 18 + lmb_rnd(&a->seed_fx, 22), rgb, kind);
    }
}

static void parts_ambient(lmb_app_t *a, int camx, int camy)
{
    lmb_game_t *g = a->g;
    uint32_t *s = &a->seed_fx;
    /* embers off flames */
    for (int i = 0; i < a->nstatic; i++) {
        lmb_light_t *L = &a->lights[i];
        if (!L->flick || lmb_rnd(s, 100) > 9) continue;
        if (L->x < camx - HT || L->x > camx + a->cw + HT || L->y < camy - HT || L->y > camy + a->ch + HT) continue;
        if (!(g->map[L->cy][L->cx].fl & F_VIS)) continue;
        part_add(a, L->x + (float)lmb_range(s, -3, 3), L->y - LMB_S(18.0f) + (float)lmb_range(s, -1, 1),
                 (float)lmb_range(s, -10, 10) / 40.0f, -0.4f - (float)lmb_rnd(s, 30) / 60.0f, 30 + lmb_rnd(s, 30),
                 0xFFA040, 1);
    }
    /* the theme's air */
    int tries = g->theme == TH_FORGE ? 2 : 1;
    for (int k = 0; k < tries; k++) {
        if (lmb_rnd(s, 100) > 55) continue;
        int wx = camx + lmb_rnd(s, a->cw), wy = camy + lmb_rnd(s, a->ch);
        int cx = cell_of(wx), cy = cell_of(wy);
        if (cx < 0 || cy < 0 || cx >= g->w || cy >= g->h || !(g->map[cy][cx].fl & F_VIS) || g->map[cy][cx].t == C_WALL) continue;
        switch (g->theme) {
        case TH_CRYPT:
            if (a->cellvis_light[cy][cx] > 60)
                part_add(a, (float)wx, (float)wy, (float)lmb_range(s, -10, 10) / 60.0f, (float)lmb_range(s, -8, 4) / 80.0f,
                         90 + lmb_rnd(s, 60), 0xD8D0C0, 2);
            break;
        case TH_CAVES:
            part_add(a, (float)wx, (float)wy, (float)lmb_range(s, -10, 10) / 50.0f, -0.15f, 100 + lmb_rnd(s, 60),
                     lmb_rnd(s, 2) ? 0x70E8F0 : 0xC090FF, 2);
            break;
        case TH_FLOODED:
            if (g->map[cy][cx].t == C_FLOOR) part_add(a, (float)wx, (float)(cy * 32), 0, 1.6f, 20, 0x90C0D0, 3);
            break;
        case TH_FORGE:
            if (g->map[cy][cx].t == C_LAVA || a->cellvis_light[cy][cx] > 110)
                part_add(a, (float)wx, (float)wy, (float)lmb_range(s, -10, 10) / 50.0f, -0.6f, 40 + lmb_rnd(s, 30), 0xFF8030, 1);
            break;
        }
    }
    /* fire on the floor */
    for (int y = lmb_maxi(0, camy / T); y < lmb_mini(g->h, (camy + a->ch) / T + 1); y++)
        for (int x = lmb_maxi(0, camx / T); x < lmb_mini(g->w, (camx + a->cw) / T + 1); x++)
            if (g->hazard[y][x] && lmb_rnd(s, 100) < 45)
                part_add(a, x * T + (float)lmb_range(s, SC(4), SC(28)), y * T + (float)lmb_range(s, SC(16), SC(30)), 0,
                         -0.8f, 20 + lmb_rnd(s, 15), lmb_rnd(s, 2) ? 0xFF8030 : 0xFFC050, 1);
    /* a sleeping monster breathes out a little z... a dot rising */
    for (int i = 1; i < g->ne; i++) {
        lmb_ent_t *e = &g->e[i];
        if (e->alive && e->sleep && (g->map[e->y][e->x].fl & F_VIS) && lmb_rnd(s, 100) < 3)
            part_add(a, e->x * T + LMB_S(22.0f), e->y * T + LMB_S(2.0f), 0.2f, -0.35f, 60, 0xA0B0FF, 6);
        if (e->alive && e->stun && (g->map[e->y][e->x].fl & F_VIS) && lmb_rnd(s, 100) < 20)
            part_add(a, e->x * T + LMB_S(16.0f) + (float)lmb_range(s, -8, 8), e->y * T + LMB_S(2.0f), 0, -0.1f, 20, 0xFFF080, 2);
    }
}

static void parts_draw(lmb_app_t *a, int camx, int camy, int steps)
{
    uint16_t *cv = a->px;
    int w = 0;
    for (int i = 0; i < a->npart; i++) {
        lmb_part_t *p = &a->part[i];
        for (int k = 0; k < steps; k++) {
            p->x += p->vx;
            p->y += p->vy;
            if (p->kind == 0 || p->kind == 5) p->vy += 0.12f;
            if (p->kind == 1) p->vx += ((float)lmb_rnd(&a->seed_fx, 21) - 10) / 400.0f;
            if (p->kind == 2) p->vx += ((float)lmb_rnd(&a->seed_fx, 21) - 10) / 900.0f;
            p->age++;
        }
        if (p->age >= p->life) continue;
        a->part[w++] = *p;
        int x = (int)p->x - camx, y = (int)p->y - camy;
        if (x < 0 || y < 0 || x >= a->cw || y >= a->ch) continue;
        int fade = 256 - p->age * 256 / p->life;
        int r = (int)((p->rgb >> 16) & 255), g = (int)((p->rgb >> 8) & 255), b = (int)(p->rgb & 255);
        uint16_t *px = &cv[y * a->cw + x];
        if (p->kind == 0 || p->kind == 5) {
            *px = mix565(*px, lmb_rgb565(p->rgb), fade);
        } else if (p->kind == 4) {
            *px = mix565(*px, lmb_rgb565(p->rgb), fade / 2);
            if (x + 1 < a->cw) px[1] = mix565(px[1], lmb_rgb565(p->rgb), fade / 3);
        } else if (p->kind == 6) {
            /* a tiny z */
            static const uint8_t Z[3] = { 7, 2, 7 };
            for (int yy = 0; yy < 3; yy++)
                for (int xx = 0; xx < 3; xx++)
                    if ((Z[yy] >> (2 - xx)) & 1 && x + xx < a->cw && y + yy < a->ch)
                        cv[(y + yy) * a->cw + x + xx] = mix565(cv[(y + yy) * a->cw + x + xx], lmb_rgb565(p->rgb), fade);
        } else {
            *px = add565(*px, (r * fade) >> 11, (g * fade) >> 10, (b * fade) >> 11);
            if (p->kind == 1 && p->age < p->life / 2 && y > 0) px[-a->cw] = add565(px[-a->cw], r >> 4, g >> 3, b >> 4);
        }
    }
    a->npart = w;
}

/* 3x5 digits */
static const uint16_t DIG[11] = {
    0x7B6F, 0x2C97, 0x73E7, 0x73CF, 0x5BC9, 0x79CF, 0x79EF, 0x7249, 0x7BEF, 0x7BCF, 0x01C0,
};

static void draw_digits(lmb_app_t *a, int cx, int y, int val, uint32_t rgb, int alpha)
{
    char buf[8];
    int n = 0;
    if (val < 0) {
        buf[n++] = 10;   /* a dash: a miss */
    } else {
        char t[8];
        int k = 0;
        do { t[k++] = (char)(val % 10); val /= 10; } while (val && k < 6);
        while (k) buf[n++] = t[--k];
    }
    int w = n * 4 - 1;
    int x0 = cx - w / 2;
    uint16_t col = lmb_rgb565(rgb), dark = 0x0841;
    uint16_t *cv = a->px;
    for (int pass = 0; pass < 2; pass++)
        for (int d = 0; d < n; d++) {
            uint16_t m = DIG[(int)buf[d]];
            for (int yy = 0; yy < 5; yy++)
                for (int xx = 0; xx < 3; xx++) {
                    if (!((m >> (14 - (yy * 3 + xx))) & 1)) continue;
                    if (pass == 0) {
                        for (int oy = -1; oy <= 1; oy++)
                            for (int ox = -1; ox <= 1; ox++) {
                                int X = x0 + d * 4 + xx + ox, Y = y + yy + oy;
                                if (X >= 0 && Y >= 0 && X < a->cw && Y < a->ch) cv[Y * a->cw + X] = mix565(cv[Y * a->cw + X], dark, alpha);
                            }
                    } else {
                        int X = x0 + d * 4 + xx, Y = y + yy;
                        if (X >= 0 && Y >= 0 && X < a->cw && Y < a->ch) cv[Y * a->cw + X] = mix565(cv[Y * a->cw + X], col, alpha);
                    }
                }
        }
}

void lmb_fx_num(lmb_app_t *a, int cx, int cy, int val, uint32_t rgb, uint32_t delay)
{
    for (int i = 0; i < LMB_MAXFX; i++) {
        lmb_fx_t *f = &a->fx[i];
        if (f->dur && a->now < f->t0 + f->dur) continue;
        f->kind = FX_NUM;
        f->x0 = cx * T + LMB_S(16.0f) + (float)lmb_range(&a->seed_fx, -4, 4);
        f->y0 = cy * T - LMB_S(2.0f);
        f->t0 = a->now + delay;
        f->dur = 750;
        f->rgb = rgb;
        f->val = (int16_t)val;
        return;
    }
}

void lmb_fx_bolt(lmb_app_t *a, int x0, int y0, int x1, int y1, uint32_t rgb, uint32_t delay)
{
    for (int i = 0; i < LMB_MAXFX; i++) {
        lmb_fx_t *f = &a->fx[i];
        if (f->dur && a->now < f->t0 + f->dur) continue;
        f->kind = FX_BOLT;
        f->x0 = x0 * T + LMB_S(16.0f);
        f->y0 = y0 * T + LMB_S(12.0f);
        f->x1 = x1 * T + LMB_S(16.0f);
        f->y1 = y1 * T + LMB_S(14.0f);
        f->t0 = a->now + delay;
        f->dur = 60 + (uint32_t)lmb_dist(x0, y0, x1, y1) * 50;
        f->rgb = rgb;
        return;
    }
}

void lmb_fx_burst(lmb_app_t *a, int cx, int cy, int rad, uint32_t rgb, uint32_t delay)
{
    for (int i = 0; i < LMB_MAXFX; i++) {
        lmb_fx_t *f = &a->fx[i];
        if (f->dur && a->now < f->t0 + f->dur) continue;
        f->kind = FX_BURST;
        f->x0 = cx * T + LMB_S(16.0f);
        f->y0 = cy * T + LMB_S(16.0f);
        f->val = (int16_t)(rad * T + SC(18));
        f->t0 = a->now + delay;
        f->dur = 380;
        f->rgb = rgb;
        return;
    }
}

static void fx_draw(lmb_app_t *a, int camx, int camy)
{
    uint16_t *cv = a->px;
    for (int i = 0; i < LMB_MAXFX; i++) {
        lmb_fx_t *f = &a->fx[i];
        if (!f->dur || a->now < f->t0 || a->now >= f->t0 + f->dur) continue;
        float t = (float)(a->now - f->t0) / (float)f->dur;
        switch (f->kind) {
        case FX_NUM: {
            int y = (int)(f->y0 - t * LMB_S(16.0f)) - camy;
            int al = t < 0.7f ? 256 : (int)((1 - t) / 0.3f * 256);
            draw_digits(a, (int)f->x0 - camx, y, f->val, f->rgb, al);
            break;
        }
        case FX_BOLT: {
            float x = f->x0 + (f->x1 - f->x0) * t, y = f->y0 + (f->y1 - f->y0) * t;
            halo(a, (int)x - camx, (int)y - camy, 12, f->rgb, 230);
            halo(a, (int)x - camx, (int)y - camy, 4, 0xFFFFFF, 200);
            if (lmb_rnd(&a->seed_fx, 2)) part_add(a, x, y, 0, -0.2f, 14, f->rgb, 1);
            break;
        }
        case FX_BURST: {
            int R = (int)(f->val * (0.3f + t * 0.7f));
            int pow = (int)((1 - t) * 200);
            int sx = (int)f->x0 - camx, sy = (int)f->y0 - camy;
            /* a ring */
            int r = (int)((f->rgb >> 16) & 255), g = (int)((f->rgb >> 8) & 255), b = (int)(f->rgb & 255);
            for (int k = 0; k < 96; k++) {
                float an = k * 6.2831853f / 96;
                for (int w = -1; w <= 1; w++) {
                    int x = sx + (int)((R + w) * cosf(an)), y = sy + (int)((R + w) * sinf(an) * 0.8f);
                    if (x < 0 || y < 0 || x >= a->cw || y >= a->ch) continue;
                    cv[y * a->cw + x] = add565(cv[y * a->cw + x], (r * pow) >> 11, (g * pow) >> 10, (b * pow) >> 11);
                }
            }
            if (t < 0.4f) halo(a, sx, sy, (int)(R * 0.8f) + 4, f->rgb, (int)((0.4f - t) * 500));
            break;
        }
        }
    }
}

/* ---- the frame ---------------------------------------------------------------------------------- */

void lmb_cam_snap(lmb_app_t *a)
{
    lmb_game_t *g = a->g;
    a->camx = a->vis[0].vx + HT - (a->viewx + a->vieww / 2.0f);
    a->camy = a->vis[0].vy + HT - (a->viewy + a->viewh / 2.0f);
    (void)g;
}

bool lmb_screen_to_cell(lmb_app_t *a, int sx, int sy, int *cx, int *cy)
{
    /* the screen to the band being drawn: x2, and the band starts at band_y0 */
    int x = sx / LMB_ZOOM, y = sy / LMB_ZOOM - a->band_y0;
    if (x < 0 || y < 0 || x >= a->cw || y >= a->ch) return false;
    int wx = x + (int)a->camx, wy = y + (int)a->camy;
    if (wx < 0 || wy < 0) return false;
    *cx = wx / LMB_T;
    *cy = wy / LMB_T;
    return *cx < a->g->w && *cy < a->g->h;
}

void lmb_vis_reset(lmb_app_t *a)
{
    lmb_game_t *g = a->g;
    for (int i = 0; i < g->ne; i++) {
        lmb_vis_t *v = &a->vis[i];
        if (g->e[i].alive && v->dying) memset(v, 0, sizeof *v);
        v->vx = g->e[i].x * (float)T;
        v->vy = g->e[i].y * (float)T;
        v->sx = v->vx;
        v->sy = v->vy;
        v->move_t0 = 0;
    }
}

void lmb_vis_move(lmb_app_t *a, int i, int fromx, int fromy)
{
    lmb_vis_t *v = &a->vis[i];
    v->sx = fromx * (float)T;
    v->sy = fromy * (float)T;
    v->move_t0 = a->now;
}

void lmb_vis_lunge(lmb_app_t *a, int i, int tx, int ty)
{
    lmb_game_t *g = a->g;
    lmb_vis_t *v = &a->vis[i];
    int dx = tx - g->e[i].x, dy = ty - g->e[i].y;
    float l = sqrtf((float)(dx * dx + dy * dy));
    if (l < 0.01f) l = 1;
    v->lx = dx / l;
    v->ly = dy / l;
    uint32_t start = a->seq_t > a->now ? a->seq_t : a->now;
    v->lunge_t0 = start;
    if (dx) v->facing = dx < 0;
    a->seq_t = start + 170;
}

void lmb_vis_anim(lmb_app_t *a, int i, int anim)
{
    lmb_vis_t *v = &a->vis[i];
    v->anim = (uint8_t)anim;
    v->anim_t0 = a->seq_t > a->now ? a->seq_t : a->now;
}

void lmb_vis_hurt(lmb_app_t *a, int i)
{
    lmb_vis_t *v = &a->vis[i];
    uint32_t start = a->seq_t > a->now ? a->seq_t - 60 : a->now;
    v->flash_t0 = start < a->now ? a->now : start;
}

void lmb_vis_die(lmb_app_t *a, int i)
{
    lmb_game_t *g = a->g;
    lmb_vis_t *v = &a->vis[i];
    v->dying = 1;
    uint32_t start = a->seq_t > a->now ? a->seq_t - 40 : a->now;
    v->dead_t0 = start < a->now ? a->now : start;
    lmb_ent_t *e = &g->e[i];
    if (i > 0) {
        uint32_t col = lmb_mons[e->type].flags & MF_UNDEAD ? 0xC0E8FF : 0xFF7030;
        lmb_parts_burst(a, e->x * T + LMB_S(16.0f), e->y * T + LMB_S(12.0f), 18, col, 1);
        if (!(lmb_mons[e->type].flags & (MF_UNDEAD | MF_PHASE)) && g->map[e->y][e->x].t == C_FLOOR) {
            g->map[e->y][e->x].fl |= F_BLOOD;
            a->alb_dirty = true;
        }
    }
}

void lmb_shake(lmb_app_t *a, int amount)
{
    if (amount > a->shake || a->now > a->shake_t0 + 250) {
        a->shake = (uint8_t)amount;
        a->shake_t0 = a->now;
    }
}

static void aim_overlay(lmb_app_t *a, int camx, int camy)
{
    lmb_game_t *g = a->g;
    uint16_t *cv = a->px;
    int pulse = 196 + (int)(60 * sinf((float)a->now * 0.008f));
    uint16_t amber = 0xFD20;
    if (a->aiming) {
        int k = a->aiming - 1;
        int hx = g->e[0].x, hy = g->e[0].y;
        for (int y = hy - 7; y <= hy + 7; y++)
            for (int x = hx - 7; x <= hx + 7; x++) {
                if (!lmb_skill_target_ok(a, k, x, y)) continue;
                /* four corners, two pixels thick, pulsing: a 40 px cell on the
                 * watch needs more than P4OS's dashed outline to be seen */
                int sx = x * T - camx, sy = y * T - camy;
                for (int t = 0; t < 6; t++)
                    for (int w = 0; w < 2; w++) {
                        int pts[8][2] = {
                            { sx + t, sy + w }, { sx + w, sy + t },
                            { sx + T - 1 - t, sy + w }, { sx + T - 1 - w, sy + t },
                            { sx + t, sy + T - 1 - w }, { sx + w, sy + T - 1 - t },
                            { sx + T - 1 - t, sy + T - 1 - w }, { sx + T - 1 - w, sy + T - 1 - t },
                        };
                        for (int q = 0; q < 8; q++) {
                            int X = pts[q][0], Y = pts[q][1];
                            if (X >= 0 && Y >= 0 && X < a->cw && Y < a->ch)
                                cv[Y * a->cw + X] = mix565(cv[Y * a->cw + X], amber, pulse);
                        }
                    }
            }
    }
    if (a->aiming && a->hover_x >= 0) {
        /* the target the finger is on, framed in white */
        int sx = a->hover_x * T - camx, sy = a->hover_y * T - camy;
        for (int t = 0; t < T; t++) {
            int pts[4][2] = { { sx + t, sy }, { sx + t, sy + T - 1 }, { sx, sy + t }, { sx + T - 1, sy + t } };
            for (int q = 0; q < 4; q++) {
                int X = pts[q][0], Y = pts[q][1];
                if (X >= 0 && Y >= 0 && X < a->cw && Y < a->ch) cv[Y * a->cw + X] = 0xFFFF;
            }
        }
    }
    /* the path being walked: small dots */
    for (int k = a->ipath; k < a->npath; k++) {
        int sx = a->path[k][0] * T + SC(15) - camx, sy = a->path[k][1] * T + SC(15) - camy;
        for (int y = 0; y < 2; y++)
            for (int x = 0; x < 2; x++)
                if (sx + x >= 0 && sy + y >= 0 && sx + x < a->cw && sy + y < a->ch)
                    cv[(sy + y) * a->cw + sx + x] = mix565(cv[(sy + y) * a->cw + sx + x], 0xFEA0, 160);
    }
}

static void hp_bars(lmb_app_t *a, int camx, int camy)
{
    lmb_game_t *g = a->g;
    uint16_t *cv = a->px;
    for (int i = 1; i < g->ne; i++) {
        lmb_ent_t *e = &g->e[i];
        if (!e->alive || e->submerged || !(g->map[e->y][e->x].fl & F_VIS) || e->hp >= e->hpmax) continue;
        if (lmb_mons[e->type].flags & MF_BOSS) continue;
        int w = 12, x0 = (int)a->vis[i].vx + HT - w / 2 - camx, y0 = (int)a->vis[i].vy + T - 1 - camy;
        int fill = e->hp * w / e->hpmax;
        for (int x = -1; x <= w; x++)
            for (int y = -1; y <= 2; y++) {
                int X = x0 + x, Y = y0 + y;
                if (X < 0 || Y < 0 || X >= a->cw || Y >= a->ch) continue;
                bool in = x >= 0 && x < w && y >= 0 && y < 2;
                cv[Y * a->cw + X] = !in ? 0x0841 : x < fill ? (y ? 0xC0E4 : 0xE945) : 0x3083;
            }
    }
}

/* the guardian's life, across the top of the map */
static void boss_bar(lmb_app_t *a)
{
    lmb_game_t *g = a->g;
    uint16_t *cv = a->px;
    for (int i = 1; i < g->ne; i++) {
        lmb_ent_t *e = &g->e[i];
        if (!e->alive || !(lmb_mons[e->type].flags & MF_BOSS) || !e->awake) continue;
        int w = a->vieww * 7 / 10, x0 = a->viewx + (a->vieww - w) / 2, y0 = a->viewy + 4;
        int fill = e->hp * w / (e->hpmax ? e->hpmax : 1);
        for (int y = -2; y < 7; y++)
            for (int x = -2; x < w + 2; x++) {
                int X = x0 + x, Y = y0 + y;
                if (X < 0 || Y < 0 || X >= a->cw || Y >= a->ch) continue;
                bool in = x >= 0 && x < w && y >= 0 && y < 5;
                uint16_t c = !in ? (y == -2 || y == 6 || x == -2 || x == w + 1 ? 0x0000 : 0x8C41)
                             : x < fill ? (y < 2 ? 0xF9A6 : 0xC0E4) : 0x2882;
                cv[Y * a->cw + X] = c;
            }
        return;
    }
}

void lmb_frame(lmb_app_t *a)
{
    lmb_game_t *g = a->g;
    if (!g || !a->px || !a->alb) return;
    if (a->alb_dirty) lmb_build_albedo(a);

    /* the figures' tweens */
    for (int i = 0; i < g->ne; i++) {
        lmb_vis_t *v = &a->vis[i];
        float tx = g->e[i].x * (float)T, ty = g->e[i].y * (float)T;
        if (a->now >= v->move_t0 && a->now < v->move_t0 + 120) {
            float t = (float)(a->now - v->move_t0) / 120.0f;
            v->vx = v->sx + (tx - v->sx) * t;
            v->vy = v->sy + (ty - v->sy) * t;
        } else if (a->now >= v->move_t0) {
            v->vx = tx;
            v->vy = ty;
        }
    }
    /* the camera follows the hero inside the map's part of the canvas */
    float tx = a->vis[0].vx + HT - (a->viewx + a->vieww / 2.0f);
    float ty = a->vis[0].vy + HT - (a->viewy + a->viewh / 2.0f);
    float minx = (float)-a->viewx - T, maxx = (float)(a->aw - a->viewx - a->vieww + T);
    float miny = (float)-a->viewy - T, maxy = (float)(a->ah - a->viewy - a->viewh + T);
    if (maxx < minx) tx = (minx + maxx) / 2;
    else tx = tx < minx ? minx : tx > maxx ? maxx : tx;
    if (maxy < miny) ty = (miny + maxy) / 2;
    else ty = ty < miny ? miny : ty > maxy ? maxy : ty;
    a->camx += (tx - a->camx) * 0.3f;
    a->camy += (ty - a->camy) * 0.3f;
    if (fabsf(tx - a->camx) < 0.5f) a->camx = tx;
    if (fabsf(ty - a->camy) < 0.5f) a->camy = ty;
    int camx = (int)a->camx, camy = (int)a->camy;
    if (a->shake && a->now < a->shake_t0 + 260) {
        int k = a->shake * (int)(a->shake_t0 + 260 - a->now) / 260;
        camx += lmb_range(&a->seed_fx, -k, k);
        camy += lmb_range(&a->seed_fx, -k, k);
    }

    uint16_t *cv = a->px;
    int cw = a->cw, ch = a->ch;
    /* 1. the albedo */
    for (int y = 0; y < ch; y++) {
        int wy = y + camy;
        uint16_t *row = cv + y * cw;
        if (wy < 0 || wy >= a->ah) {
            memset(row, 0, (size_t)cw * 2);
            continue;
        }
        int x0 = 0, x1 = cw;
        if (camx < 0) {
            memset(row, 0, (size_t)lmb_mini(cw, -camx) * 2);
            x0 = -camx;
        }
        if (camx + cw > a->aw) {
            int s = lmb_maxi(0, a->aw - camx);
            memset(row + s, 0, (size_t)(cw - s) * 2);
            x1 = s;
        }
        if (x1 > x0) memcpy(row + x0, a->alb + wy * a->aw + camx + x0, (size_t)(x1 - x0) * 2);
    }
    int cx0 = lmb_maxi(0, camx / T), cy0 = lmb_maxi(0, camy / T);
    int cx1 = lmb_mini(g->w - 1, (camx + cw) / T), cy1 = lmb_mini(g->h - 1, (camy + ch) / T);
    /* the water moves */
    if (S_water) {
        int wf = (int)(a->now / 230) % 4;
        for (int y = cy0; y <= cy1; y++)
            for (int x = cx0; x <= cx1; x++) {
                uint8_t t = g->map[y][x].t;
                if ((t != C_WATER && t != C_DEEP) || !(g->map[y][x].fl & F_VIS)) continue;
                const uint16_t *px = lmb_px(S_water, (wf + (int)(chash(x, y, 3) & 3)) & 3);
                for (int r = (y > 0 && g->map[y - 1][x].t != t && g->map[y - 1][x].t != C_WALL) ? 2 : 0; r < T; r++) {
                    int sy = y * T + r - camy;
                    if (sy < 0 || sy >= ch) continue;
                    for (int c = 0; c < T; c++) {
                        int sx = x * T + c - camx;
                        if (sx < 0 || sx >= cw) continue;
                        uint16_t p = px[r * T + c];
                        cv[sy * cw + sx] = t == C_DEEP ? mul565(p, 150, 150, 150) : p;
                    }
                }
            }
    }
    /* 2. light, fog, mist */
    nodes_t N;
    compute_nodes(a, camx, camy, &N);
    light_pass(a, camx, camy, &N);
    /* 3. what glows: lava, flames, halos */
    if (S_lava) {
        int lf = (int)(a->now / 260) % 4;
        for (int y = cy0; y <= cy1; y++)
            for (int x = cx0; x <= cx1; x++) {
                if (g->map[y][x].t != C_LAVA || !(g->map[y][x].fl & F_VIS)) continue;
                const uint16_t *px = lmb_px(S_lava, (lf + (int)(chash(x, y, 5) & 3)) & 3);
                for (int r = 0; r < T; r++) {
                    int sy = y * T + r - camy;
                    if (sy < 0 || sy >= ch) continue;
                    for (int c = 0; c < T; c++) {
                        int sx = x * T + c - camx;
                        if (sx >= 0 && sx < cw) cv[sy * cw + sx] = px[r * T + c];
                    }
                }
            }
    }
    for (int y = cy0; y <= cy1; y++)
        for (int x = cx0; x <= cx1; x++) {
            const lmb_cell_t *c = &g->map[y][x];
            if (!c->prop || !(c->fl & F_VIS)) continue;
            const lmb_propdef_t *pd = &lmb_props[c->prop];
            if (pd->kind == PK_SOLID || c->prop == P_LANTERN) continue;
            if (pd->anim) {
                blit_t o;
                memset(&o, 0, sizeof o);
                o.alpha = 256;
                int lr, lg, lb;
                light_at(a, &N, x * T + SC(16), y * T + SC(16), &lr, &lg, &lb);
                o.lr = lmb_mini(lr + 30, 330);
                o.lg = lmb_mini(lg + 30, 330);
                o.lb = lmb_mini(lb + 30, 330);
                blit(cv, cw, ch, S_prop[c->prop], anim_frame(S_prop[c->prop], a->now + (uint32_t)(x * 97 + y * 31), 110, true),
                     x * T + SC(16) - camx, y * T + SC(32) - camy, &o);
            }
        }
    for (int i = 0; i < a->nlights; i++) {
        lmb_light_t *L = &a->lights[i];
        if (!(g->map[L->cy][L->cx].fl & F_VIS) && !(L->dyn)) continue;
        if (L->dyn) continue;
        int fl = light_flick(L, a->now, i);
        int rad = L->rad >= 6 ? SC(16) : SC(11);
        halo(a, L->x - camx, L->y - HT - camy, rad, (uint32_t)(L->r << 16 | L->g << 8 | L->b), fl * 80 / 256);
    }
    /* 4. figures and tall things by depth */
    static draw_t dl[LMB_MAXENT + 256];
    int nd = 0;
    for (int y = cy0; y <= lmb_mini(g->h - 1, cy1 + 2); y++)
        for (int x = cx0; x <= cx1; x++) {
            const lmb_cell_t *c = &g->map[y][x];
            if (!(c->fl & F_SEEN)) continue;
            if ((c->prop && (lmb_props[c->prop].kind == PK_SOLID || c->prop == P_LANTERN)) || c->t == C_ALTAR) {
                if (nd < (int)(sizeof dl / sizeof dl[0])) {
                    dl[nd].y = (int16_t)(y * T + SC(30));
                    dl[nd].kind = 1;
                    dl[nd].x0 = (int16_t)x;
                    dl[nd].y0 = (int16_t)y;
                    nd++;
                }
            }
        }
    for (int k = 0; k < g->nfi; k++) {
        lmb_fitem_t *f = &g->fi[k];
        if (!(g->map[f->y][f->x].fl & F_SEEN) || nd >= (int)(sizeof dl / sizeof dl[0])) continue;
        dl[nd].y = (int16_t)(f->y * T + SC(20));
        dl[nd].kind = 2;
        dl[nd].idx = (uint8_t)k;
        nd++;
    }
    for (int i = 0; i < g->ne; i++) {
        lmb_ent_t *e = &g->e[i];
        lmb_vis_t *v = &a->vis[i];
        bool show = e->alive && !e->submerged && (g->map[e->y][e->x].fl & F_VIS);
        if (i == 0) show = true;
        if (!e->alive && v->dying && a->now < v->dead_t0 + (i == 0 ? 100000u : 700u) && (g->map[e->y][e->x].fl & F_VIS)) show = true;
        if (!e->alive && e->revive && (g->map[e->y][e->x].fl & F_SEEN)) {
            dl[nd].y = (int16_t)(e->y * T + SC(18));
            dl[nd].kind = 3;
            dl[nd].idx = (uint8_t)i;
            nd++;
        }
        if (!show) continue;
        dl[nd].y = (int16_t)(v->vy + 29);
        dl[nd].kind = 0;
        dl[nd].idx = (uint8_t)i;
        nd++;
    }
    /* insertion sort: the list is short and mostly in order */
    for (int i = 1; i < nd; i++) {
        draw_t t = dl[i];
        int j = i - 1;
        while (j >= 0 && cmp_draw(&dl[j], &t) > 0) {
            dl[j + 1] = dl[j];
            j--;
        }
        dl[j + 1] = t;
    }
    for (int k = 0; k < nd; k++) {
        draw_t *d = &dl[k];
        if (d->kind == 0) {
            draw_entity(a, &N, d->idx, camx, camy);
        } else if (d->kind == 1) {
            draw_prop_sprite(a, &N, d->x0, d->y0, camx, camy, !(g->map[d->y0][d->x0].fl & F_VIS));
        } else if (d->kind == 2) {
            lmb_fitem_t *f = &g->fi[d->idx];
            bool mem = !(g->map[f->y][f->x].fl & F_VIS);
            blit_t o;
            memset(&o, 0, sizeof o);
            o.alpha = 256;
            if (mem) {
                o.memory = true;
                o.memlut = a->memlut;
            } else {
                int lr, lg, lb;
                light_at(a, &N, f->x * T + SC(16), f->y * T + SC(16), &lr, &lg, &lb);
                o.lr = lmb_clampi(lr + 40, 120, 330);
                o.lg = lmb_clampi(lg + 40, 120, 330);
                o.lb = lmb_clampi(lb + 40, 120, 330);
            }
            int bob = mem ? 0 : (int)(1.5f * sinf((float)a->now * 0.004f + d->idx));
            int ic = lmb_item_icon(g, &f->it);
            blit(cv, cw, ch, S_items, ic, f->x * T + SC(16) - camx, f->y * T + SC(28) + bob - camy, &o);
            if (!mem && (f->it.kind == IK_EMBER || f->it.kind == IK_GOLD))
                halo(a, f->x * T + SC(16) - camx, f->y * T + SC(18) - camy, 7, f->it.kind == IK_EMBER ? 0xFF9040 : 0xFFD060, 60);
        } else {
            const lmb_set_t *bs = S_prop[P_BONES];
            blit_t o;
            memset(&o, 0, sizeof o);
            o.alpha = 256;
            o.lr = o.lg = o.lb = 200;
            lmb_ent_t *e = &g->e[d->idx];
            blit(cv, cw, ch, bs, 0, e->x * T + SC(16) - camx, e->y * T + SC(32) - camy, &o);
        }
    }
    /* 5. the rest */
    parts_ambient(a, camx, camy);
    parts_draw(a, camx, camy, 1);
    fx_draw(a, camx, camy);
    hp_bars(a, camx, camy);
    aim_overlay(a, camx, camy);
    boss_bar(a);

}

/* ---- the title: the camp by the well ----------------------------------------------------------------- */

void lmb_title_frame(lmb_app_t *a)
{
    load_sets();
    if (!a->px) return;
    uint16_t *cv = a->px;
    int cw = a->cw, ch = a->ch;
    const lmb_set_t *floor = lmb_set("t.caves");
    const lmb_set_t *fire = lmb_set("p.campfire");
    /* the ground: cave cobbles, the fire under the name */
    int fx = cw / 2, fy = 112;
    for (int y = 0; y < ch; y++)
        for (int x = 0; x < cw; x++) {
            uint16_t p = 0;
            if (floor) {
                int tx = (x + 7) / T, ty = (y + 3) / T;
                int fi = (int)(chash(tx, ty, 1) % 6);
                p = lmb_px(floor, fi)[((y + 3) % T) * T + ((x + 7) % T)];
            }
            cv[y * cw + x] = p;
        }
    /* the well behind: a ring of stones round a black mouth */
    int wx = fx, wy = fy - 58;
    for (int y = -15; y <= 15; y++)
        for (int x = -33; x <= 33; x++) {
            int X = wx + x, Y = wy + y;
            if (X < 0 || Y < 0 || X >= cw || Y >= ch) continue;
            int d = x * x * 1000 / (33 * 33) + y * y * 1000 / (15 * 15);
            if (d > 1000) continue;
            if (d < 560) {
                /* the dark goes down: a hint of the shaft's far wall */
                int k = d < 300 ? 0 : (d - 300) / 16;
                cv[Y * cw + X] = (uint16_t)(((k >> 2) << 11) | ((k >> 1) << 5) | (k >> 1));
                continue;
            }
            /* stones: blocks round the lip, lit from above */
            float an = atan2f((float)y * 2.1f, (float)x);
            int stone = (int)((an + 3.1416f) / 6.2832f * 14);
            int edge = (int)(((an + 3.1416f) / 6.2832f * 14 - stone) * 100);
            uint16_t base = (stone & 1) ? 0x6B4D : 0x7BCF;
            int lit = y < 0 ? 130 : 90;
            if (edge < 8 || d > 940 || (d > 560 && d < 620)) lit = 45;
            cv[Y * cw + X] = mul565(base, lit * 2, lit * 2, lit * 2 + 20);
        }
    /* light: the fire, flickering (the falloff from a table of squares,
     * not a square root per pixel: the board pays for every one) */
    float fl = 1.0f + 0.07f * sinf(a->now * 0.013f) + 0.05f * sinf(a->now * 0.037f);
    static uint8_t FALL[257];             /* (1 - d)^2 by d^2, 0..256 */
    if (!FALL[0])
        for (int i = 0; i <= 256; i++) {
            float d = sqrtf((float)i / 256.0f);
            FALL[i] = (uint8_t)((1 - d) * (1 - d) * 255.0f + 0.5f);
        }
    const int R2 = 165 * 165;
    int fk = (int)(fl * 1.6f * 256);
    for (int y = 0; y < ch; y++) {
        uint16_t *row = cv + y * cw;
        int dy = (y - fy) * 6 / 5;
        for (int x = 0; x < cw; x++) {
            int dx = x - fx;
            int d2 = (dx * dx + dy * dy) * 256 / R2;
            int f = d2 < 256 ? (FALL[d2] * fk) >> 8 : 0;
            int lr = f + 10, lg = f * 150 / 255 + 10, lb = f * 70 / 255 + 22;
            row[x] = mul565(row[x], lr, lg, lb);
        }
    }
    /* the four heroes round the fire, the chosen one in front */
    static const int8_t SPOT[4][2] = { { 0, 32 }, { -42, 8 }, { 42, 8 }, { 0, -22 } };
    int order[4];
    for (int k = 0; k < 4; k++) order[k] = (a->title_sel + k) % 4;
    draw_t d[5];
    int nd = 0;
    for (int k = 0; k < 4; k++) {
        d[nd].y = (int16_t)(fy + SPOT[k][1]);
        d[nd].kind = 0;
        d[nd].idx = (uint8_t)order[k];
        d[nd].x0 = (int16_t)(fx + SPOT[k][0]);
        nd++;
    }
    d[nd].y = (int16_t)(fy + 5);
    d[nd].kind = 1;
    d[nd].x0 = (int16_t)fx;
    nd++;
    for (int i = 1; i < nd; i++)
        for (int j = i; j > 0 && d[j - 1].y > d[j].y; j--) {
            draw_t t = d[j];
            d[j] = d[j - 1];
            d[j - 1] = t;
        }
    for (int k = 0; k < nd; k++) {
        blit_t o;
        memset(&o, 0, sizeof o);
        o.alpha = 256;
        if (d[k].kind == 1) {
            o.lr = o.lg = o.lb = 256;
            blit(cv, cw, ch, fire, anim_frame(fire, a->now, 100, true), fx, fy + 6, &o);
            continue;
        }
        int c = d[k].idx;
        bool locked = !(a->unlocked & (1 << c));
        bool sel = c == a->title_sel;
        float dx = (float)(d[k].x0 - fx), dy = (float)(d[k].y - fy);
        float dd = sqrtf(dx * dx + dy * dy) / 100.0f;
        int l = (int)((1.25f - dd) * 256 * fl);
        if (!sel) l = l * 3 / 4;
        o.lr = l;
        o.lg = l * 85 / 100;
        o.lb = l * 70 / 100;
        if (locked) o.lr = o.lg = o.lb = 40;
        o.flip = d[k].x0 > fx;
        const lmb_set_t *s = S_hero[c][AN_IDLE];
        /* the chosen one breathes; the others too, slower */
        blit(cv, cw, ch, s, anim_frame(s, a->now + (uint32_t)c * 300, sel ? 160 : 230, true), d[k].x0, d[k].y, &o);
    }
    halo(a, fx, fy - 1, 22, 0xFF9040, (int)(110 * fl));
    halo(a, fx, fy + 1, 8, 0xFFE0A0, (int)(160 * fl));
    /* embers rising from the fire */
    if (lmb_rnd(&a->seed_fx, 100) < 60)
        part_add(a, (float)(fx + lmb_range(&a->seed_fx, -5, 5)), (float)(fy - 3), (float)lmb_range(&a->seed_fx, -10, 10) / 50.0f,
                 -0.5f - (float)lmb_rnd(&a->seed_fx, 40) / 80.0f, 40 + lmb_rnd(&a->seed_fx, 30), 0xFFA040, 1);
    parts_draw(a, 0, 0, 1);
    /* the name, in brass, its ember burning */
    if (S_logo) {
        blit_t o;
        memset(&o, 0, sizeof o);
        o.alpha = 256;
        o.lr = o.lg = o.lb = (int)(230 * (0.9f + 0.1f * fl));
        int lw = S_logo->fw;
        int lx = (cw - lw) / 2;
        int ly = 6;
        blit(cv, cw, ch, S_logo, anim_frame(S_logo, a->now, 110, true), lx + S_logo->ax, ly + S_logo->ay, &o);
    }
}

/* ---- onto the screen ------------------------------------------------------------------------------- */

/* The band of fb the frame drew, x2 into the lv_canvas's buffer, and only
 * that area invalidated: in a run the HUD's bars are outside it and cost
 * nothing per frame. Two equal pixels are one 32-bit store. */
void lmb_present(lmb_app_t *a)
{
    if (!a->big || !a->canvas || a->band_h <= 0) return;
    const int y0 = a->band_y0, h = a->band_h, W = LMB_CW * LMB_ZOOM;
    for (int y = 0; y < h; y++) {
        const uint16_t *s = a->fb + (size_t)(y0 + y) * LMB_CW;
        uint16_t *d = a->big + (size_t)(y0 + y) * LMB_ZOOM * W;
        uint32_t *d32 = (uint32_t *)d;
        for (int x = 0; x < LMB_CW; x++) {
            uint32_t c = s[x];
            d32[x] = c | (c << 16);
        }
        memcpy(d + W, d, (size_t)W * 2);
    }
    lv_area_t ar;
    lv_obj_get_coords(a->canvas, &ar);
    ar.y1 += y0 * LMB_ZOOM;
    ar.y2 = ar.y1 + h * LMB_ZOOM - 1;
    ar.x2 = ar.x1 + W - 1;
    lv_obj_invalidate_area(a->canvas, &ar);
    a->push_px += (uint32_t)(W * h * LMB_ZOOM);
}
