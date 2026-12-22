/*
 * MAREJADA - what is written over the race (see mj_hud.h)
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
#include "mj_hud.h"

#include <stdio.h>

#define MAPN 72

bool hud_bake(hmask_t *o, const uint8_t *src, int w, int h, int edge)
{
    int W = w + edge * 2, H = h + edge * 2;
    o->a = (uint8_t *)mj_calloc((size_t)W * (size_t)H);
    if (!o->a) return false;
    o->w = (int16_t)W;
    o->h = (int16_t)H;
    int e2 = edge * edge + edge;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int v = src[y * w + x];
            if (v < 24) continue;
            for (int j = -edge; j <= edge; j++) {
                for (int i = -edge; i <= edge; i++) {
                    if (i * i + j * j > e2) continue;
                    uint8_t *p = &o->a[(y + edge + j) * W + x + edge + i];
                    int k = (v * 100) >> 8;
                    if (*p < k) *p = (uint8_t)k;
                }
            }
        }
    }
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int v = src[y * w + x];
            if (v >= 24) o->a[(y + edge) * W + x + edge] = (uint8_t)(128 + (v >> 1));
        }
    }
    return true;
}

void hud_free(hud_t *h)
{
    for (int f = 0; f < HF_FONTS; f++) {
        for (int i = 0; i < HG_N; i++) free(h->g[f][i].a);
    }
    for (int i = 0; i < HW_N; i++) free(h->w[i].a);
    free(h->map);
    memset(h, 0, sizeof *h);
}

void hud_course(hud_t *h, const game_t *g)
{
    h->banner = -1;
    h->banner_t = h->split_t = 0;
    if (!h->map) h->map = (uint8_t *)mj_malloc(MAPN * MAPN);
    if (!h->map) return;
    float x0 = 1e9f, x1 = -1e9f, z0 = 1e9f, z1 = -1e9f;
    int n = g->w->npath;
    for (int i = 0; i < n; i++) {
        float x, z;
        game_path(g, i, &x, &z);
        x0 = mj_min(x0, x), x1 = mj_max(x1, x), z0 = mj_min(z0, z), z1 = mj_max(z1, z);
    }
    float side = mj_max(x1 - x0, z1 - z0);
    h->map_k = (float)(MAPN - 8) / side;
    h->map_x = (x0 + x1) * 0.5f;
    h->map_z = (z0 + z1) * 0.5f;
    memset(h->map, 0, MAPN * MAPN);
    for (int i = 0; i < n * 2; i++) {
        float x, z, a, b;
        game_path(g, i / 2, &x, &z);
        game_path(g, i / 2 + 1, &a, &b);
        if (i & 1) x = (x + a) * 0.5f, z = (z + b) * 0.5f;
        int px = (int)(MAPN / 2 + (x - h->map_x) * h->map_k), py = (int)(MAPN / 2 - (z - h->map_z) * h->map_k);
        for (int j = -1; j <= 1; j++) {
            for (int k = -1; k <= 1; k++) {
                uint8_t *p = &h->map[(py + j) * MAPN + px + k];
                if (j == 0 || k == 0) *p = j == 0 && k == 0 ? 2 : (*p ? *p : 1);
            }
        }
    }
}

static hitem_t *add(hud_frame_t *f, int kind, int x, int y, int w, int h, uint16_t col, int alpha)
{
    static hitem_t none;
    if (f->n >= HUD_MAX) return &none;
    hitem_t *o = &f->it[f->n++];
    o->kind = (uint8_t)kind;
    o->alpha = (uint8_t)alpha;
    o->x = (int16_t)x;
    o->y = (int16_t)y;
    o->w = (int16_t)w;
    o->h = (int16_t)h;
    o->col = col;
    o->a = NULL;
    return o;
}

static int put(hud_frame_t *f, const hmask_t *m, int x, int y, uint16_t col)
{
    if (!m->a) return 0;
    add(f, HI_MASK, x, y, m->w, m->h, col, 32)->a = m->a;
    return m->w;
}

/* align: 0 left, 1 centre, 2 right; the glyphs overlap by their edges */
static void text(const hud_t *h, hud_frame_t *f, int font, const char *s, int x, int y, int align, uint16_t col)
{
    static const char C[] = HG_CHARS;
    const int lap = font == HF_BIG ? 7 : (font == HF_MID ? 4 : 3);
    int w = 0;
    for (const char *p = s; *p; p++) {
        const char *q = strchr(C, *p);
        if (q) w += h->g[font][q - C].w - lap;
    }
    if (align == 1) x -= w / 2;
    if (align == 2) x -= w;
    for (const char *p = s; *p; p++) {
        const char *q = strchr(C, *p);
        if (!q) continue;
        const hmask_t *m = &h->g[font][q - C];
        if (*p != ' ') put(f, m, x, y, col);
        x += m->w - lap;
    }
}

static void clock_text(char *b, size_t n, float t)
{
    int c = t > 0 ? (int)(t * 10.0f) : 0;
    snprintf(b, n, "%d:%02d.%d", c / 600, (c / 10) % 60, c % 10);
}

static void banner(hud_t *h, int w, float t, uint32_t col)
{
    h->banner = w;
    h->banner_t = t;
    h->banner_col = rgb_pack(rgb_hex(col));
}

void hud_events(hud_t *h, const game_t *g, uint32_t ev)
{
    if (ev & EV_JUMP) banner(h, HW_JUMP, 0.9f, 0x8CE0FF);
    if (ev & EV_BEST) banner(h, HW_BEST, 1.8f, 0x8CFF8C);
    if (ev & EV_LAST) banner(h, HW_LASTLAP, 2.0f, 0xFFE040);
    if (ev & EV_RELAY) banner(h, HW_RELAY, 1.8f, 0xFFE040);
    if (ev & EV_MISS) banner(h, HW_MISS, 1.6f, 0xFF7A5A);
    if (ev & EV_WRONG) banner(h, HW_WRONG, 2.0f, 0xFF7A5A);
    if (ev & EV_RESCUE) banner(h, HW_RESCUE, 1.4f, 0xFFFFFF);
    if (ev & EV_LOW) banner(h, HW_LOW, 1.6f, 0xFF7A5A);
    if (ev & EV_GO) banner(h, HW_GO, 1.0f, 0x7CFF6A);
    if (ev & EV_TIMEUP) banner(h, HW_TIMEUP, 4.0f, 0xFF7A5A);
    if (ev & EV_FINISH) banner(h, HW_FINISH, 4.0f, 0xFFE040);
    if (ev & (EV_LAP | EV_LAST | EV_BEST | EV_RELAY)) {
        h->split_t = 3.0f;
        const racer_t *r = &g->r[g->me];
        h->split = r->best_lap;
    }
}

void hud_build(hud_t *h, hud_frame_t *f, const game_t *g, const scene_t *s, const hud_in_t *in, float dt)
{
    const uint16_t white = mj_rgb(255, 255, 255), yel = mj_rgb(255, 224, 64), red = mj_rgb(255, 80, 56), cyan = mj_rgb(120, 220, 255);
    const racer_t *r = &g->r[g->me];
    char b[24];
    f->n = 0;
    /* the drops on the lens go under everything else */
    if (s->fx.lens > 0.05f) {
        static const int16_t D[7][3] = { { 60, 150, 20 }, { 140, 90, 13 }, { 250, 130, 24 }, { 310, 210, 15 }, { 90, 250, 12 }, { 215, 200, 10 }, { 180, 60, 17 } };
        for (int i = 0; i < 7; i++) {
            int rr = (int)((float)D[i][2] * mj_min(s->fx.lens * 1.6f, 1.0f));
            /* the drops run down as they dry */
            int y = D[i][1] + 40 + (int)((1.0f - s->fx.lens) * (float)(20 + i * 9));
            if (rr > 3) add(f, HI_DROP, D[i][0], y, rr, rr, 0, 32);
        }
    }
    /* the next buoy: an arrow over it, to the side it is passed by */
    if (g->mode != GM_FREE && !r->done && !g->over && s->orbit <= 0) {
        buoy_t by = game_buoy(g, r->lap < 0 || r->fresh ? 0 : r->nextb);
        rv_t p;
        cam_project(&s->cam, v3_make(by.x, 3.6f, by.z), &p);
        float dx = by.x - s->cam.pos.x, dz = by.z - s->cam.pos.z;
        bool behind = dx * s->cam.m.f.x + dz * s->cam.m.f.z < 1.0f;
        float la = dx * s->cam.m.r.x + dz * s->cam.m.r.z;
        int x = behind ? (la > 0 ? 332 : 36) : mj_iclamp(p.x >> 4, 36, 332);
        int y = behind ? 190 : mj_iclamp((p.y >> 4) - 8, 116, 250);
        uint16_t c = by.side < 0 ? mj_rgb(255, 70, 50) : mj_rgb(255, 220, 40);
        bool out = behind || (p.x >> 4) < 24 || (p.x >> 4) > 344;
        int bob = (int)(4.0f * sinf(s->world.t * 6.0f - (float)(int)(s->world.t * 0.95493f) * 6.2832f));
        /* off the screen it points to where the buoy is */
        int dir = out ? (x > 184 ? 1 : -1) : (by.side < 0 ? 1 : -1);
        add(f, HI_TRI, x + bob * dir, y, out ? 15 : 11, dir, c, 30);
    }
    if (g->mode != GM_FREE) {
        int of, pl = game_place(g, &of);
        if (g->mode == GM_RACE || g->mode == GM_RELAY || g->mode == GM_LINK) {
            snprintf(b, sizeof b, "%d", pl);
            text(h, f, HF_BIG, b, 30, 22, 0, pl == 1 ? yel : white);
            snprintf(b, sizeof b, "/%d", of);
            text(h, f, HF_SML, b, 62, 48, 0, white);
        }
        if (g->mode == GM_GATES) {
            /* the clock that runs out, in the middle; how many, on the left */
            snprintf(b, sizeof b, "%d", (int)(g->tleft + 0.99f));
            bool low = g->tleft < 6.0f && ((int)(g->tleft * 5.0f) & 1);
            text(h, f, HF_BIG, b, 184, 20, 1, low ? red : yel);
            snprintf(b, sizeof b, "%d", g->gates);
            text(h, f, HF_MID, b, 34, 40, 0, white);
            put(f, &h->w[HW_GATES], 32, 26, cyan);
        } else {
            clock_text(b, sizeof b, g->over ? r->time : g->t);
            text(h, f, HF_MID, b, 184, 20, 1, white);
            if (h->split_t > 0) {
                clock_text(b, sizeof b, h->split);
                text(h, f, HF_SML, b, 184, 50, 1, cyan);
            }
            int w = g->mode == GM_RELAY ? HW_LEG : HW_LAP;
            int cur = mj_iclamp((g->mode == GM_RELAY ? g->leg[r->team] : r->lap) + 1, 1, g->laps);
            snprintf(b, sizeof b, "%d/%d", cur, g->laps);
            text(h, f, HF_MID, b, 338, 38, 2, white);
            put(f, &h->w[w], 338 - h->w[w].w, 24, cyan);
        }
        if (h->map) {
            const int mx = 264, my = 70;
            add(f, HI_MAP, mx, my, MAPN, MAPN, 0, 24)->a = h->map;
            for (int pass = 0; pass < 2; pass++) {
                for (int i = 0; i < g->n; i++) {
                    const racer_t *q = &g->r[i];
                    if (!q->on || q->waiting || q->coast > 0 || (i == g->me) != (pass == 1)) continue;
                    int x = mx + (int)(MAPN / 2 + (q->pos.x - h->map_x) * h->map_k), y = my + (int)(MAPN / 2 - (q->pos.z - h->map_z) * h->map_k);
                    add(f, HI_DOT, x, y, pass ? 4 : 3, 0, pass ? yel : mj_rgb(255, 110, 80), 32);
                }
            }
        }
    }
    /* the speed, and the turbo under it */
    snprintf(b, sizeof b, "%d", (int)(mj_abs(r->speed) * 3.6f + 0.5f));
    text(h, f, HF_BIG, b, 202, 360, 2, r->boosting ? cyan : (r->weak > 0 ? red : white));
    put(f, &h->w[HW_KMH], 206, 391, white);
    int tw = (int)(r->turbo * 96.0f);
    add(f, HI_RECT, 134, 416, 100, 8, mj_rgb(10, 16, 24), 20);
    if (tw > 0) add(f, HI_RECT, 136, 418, tw, 4, r->boosting ? white : cyan, 32);

    if (in) {
        if (in->show_gas) {
            add(f, HI_RING, HUD_GAS_X, HUD_GAS_Y, HUD_GAS_R, in->gas, mj_rgb(120, 255, 120), in->gas ? 26 : 13);
            add(f, HI_TRI, HUD_GAS_X, HUD_GAS_Y, 14, 2, white, in->gas ? 30 : 16);
        }
        if (!in->show_stick) {
            add(f, HI_RING, HUD_BRK_X, HUD_BRK_Y, HUD_BRK_R, in->brake, mj_rgb(255, 110, 90), in->brake ? 26 : 13);
            add(f, HI_TRI, HUD_BRK_X, HUD_BRK_Y, 11, -2, white, in->brake ? 30 : 16);
        } else {
            add(f, HI_RECT, HUD_STK_X - HUD_STK_R, HUD_STK_Y - 3, HUD_STK_R * 2, 6, white, 9);
            add(f, HI_RING, HUD_STK_X + (int)(in->stick * (float)(HUD_STK_R - 22)), HUD_STK_Y, 24, 1, white, 18);
        }
        bool can = r->turbo > 0.05f;
        add(f, HI_RING, HUD_TRB_X, HUD_TRB_Y, HUD_TRB_R, r->boosting, cyan, r->boosting ? 28 : (can ? 16 : 7));
        put(f, &h->w[HW_TURBO], HUD_TRB_X - h->w[HW_TURBO].w / 2, HUD_TRB_Y - h->w[HW_TURBO].h / 2, can ? cyan : mj_rgb(120, 130, 140));
        if (in->fps > 0) {
            snprintf(b, sizeof b, "%d", in->fps);
            text(h, f, HF_SML, b, 60, 92, 0, white);
        }
    }
    if (h->split_t > 0) h->split_t -= dt;
    if (g->count > 0 && g->count <= 3 && g->t < 0) {
        snprintf(b, sizeof b, "%d", g->count);
        text(h, f, HF_BIG, b, 184, 128, 1, yel);
    } else if (h->banner_t > 0 && h->banner >= 0) {
        h->banner_t -= dt;
        const hmask_t *m = &h->w[h->banner];
        put(f, m, 184 - m->w / 2, 140 - m->h / 2, h->banner_col);
    }
}

/* ---- drawing ---- */

static inline int isq(int v)
{
    if (v <= 0) return 0;
    float x = (float)v;
    return (int)(x * mj_rsqrt(x));
}

static void span(uint16_t *c, int x0, int x1, uint16_t col, int alpha)
{
    if (x0 < 0) x0 = 0;
    if (x1 > MJ_W) x1 = MJ_W;
    if (alpha >= 32) {
        for (int x = x0; x < x1; x++) c[x] = col;
    } else {
        for (int x = x0; x < x1; x++) c[x] = ras_mix(c[x], col, alpha);
    }
}

void hud_band(const hud_frame_t *f, uint16_t *strip, int by0, int by1)
{
    for (int k = 0; k < f->n; k++) {
        const hitem_t *o = &f->it[k];
        bool round = o->kind == HI_RING || o->kind == HI_DOT || o->kind == HI_TRI || o->kind == HI_DROP;
        int y0 = round ? o->y - o->w : o->y, y1 = round ? o->y + o->w + 1 : o->y + o->h;
        if (y1 <= by0 || y0 >= by1) continue;
        if (y0 < by0) y0 = by0;
        if (y1 > by1) y1 = by1;
        for (int y = y0; y < y1; y++) {
            uint16_t *c = strip + (y - by0) * MJ_W;
            int dy = y - o->y;
            switch (o->kind) {
            case HI_MASK: {
                const uint8_t *a = o->a + dy * o->w;
                int x = o->x, i = 0;
                if (x < 0) i = -x;
                for (; i < o->w && x + i < MJ_W; i++) {
                    int v = a[i];
                    if (!v) {
                        /* most of it is empty: four at a time */
                        while (!((uintptr_t)(a + i + 1) & 3) && i + 4 < o->w && !*(const uint32_t *)(const void *)(a + i + 1)) i += 4;
                        continue;
                    }
                    if (v < 128) c[x + i] = ras_mix(c[x + i], 0, v >> 2);
                    else if (v >= 252) c[x + i] = o->col;
                    else c[x + i] = ras_mix(ras_mix(c[x + i], 0, 26), o->col, (v - 128) >> 2);
                }
                break;
            }
            case HI_RECT:
                span(c, o->x, o->x + o->w, o->col, o->alpha);
                break;
            case HI_DOT: {
                int e = isq(o->w * o->w - dy * dy);
                span(c, o->x - e, o->x + e + 1, mj_abs((float)dy) >= (float)o->w ? 0 : o->col, 32);
                break;
            }
            case HI_RING: {
                /* a ring of three pixels; h: filled, faintly */
                int e = isq(o->w * o->w - dy * dy), q = isq((o->w - 3) * (o->w - 3) - dy * dy);
                if (dy >= o->w - 3 || dy <= 3 - o->w) q = 0;
                span(c, o->x - e, o->x - q, o->col, o->alpha);
                span(c, o->x + q, o->x + e, o->col, o->alpha);
                if (q) span(c, o->x - q, o->x + q, o->h ? o->col : 0, o->h ? o->alpha / 3 : 5);
                break;
            }
            case HI_TRI: {
                /* h: 1 right, -1 left, 2 up, -2 down */
                int s = o->w, ay = dy < 0 ? -dy : dy;
                if (o->h == 1 || o->h == -1) {
                    int w = (s - ay) * 3 / 2;
                    int a = o->h > 0 ? o->x - s / 2 : o->x + s / 2 - w;
                    span(c, a - 2, a + w + 2, 0, 16);
                    span(c, a, a + w, o->col, o->alpha);
                } else {
                    int w = o->h > 0 ? (dy + s) / 2 : (s - dy) / 2;
                    if (dy > s * 2 / 3 || dy < -s * 2 / 3) break;
                    span(c, o->x - w, o->x + w + 1, o->col, o->alpha);
                }
                break;
            }
            case HI_MAP: {
                const uint8_t *a = o->a + dy * o->w;
                for (int i = 0; i < o->w; i++) {
                    if (a[i]) c[o->x + i] = a[i] == 2 ? ras_mix(c[o->x + i], 0xFFFF, o->alpha) : ras_mix(c[o->x + i], 0, 10);
                }
                break;
            }
            case HI_DROP: {
                /* a lens: the picture behind, turned over and squeezed */
                int e = isq(o->w * o->w - dy * dy);
                uint16_t tmp[64];
                if (e > 31) e = 31;
                for (int i = -e; i <= e; i++) {
                    int sx = o->x - i * 2;
                    tmp[i + e] = c[sx < 0 ? 0 : (sx >= MJ_W ? MJ_W - 1 : sx)];
                }
                for (int i = -e; i <= e; i++) {
                    int xx = o->x + i;
                    if (xx < 0 || xx >= MJ_W) continue;
                    bool rim = i <= -e + 1 || i >= e - 1;
                    c[xx] = rim ? ras_mix(tmp[i + e], 0, 9) : (dy < -o->w / 3 && i < 0 ? ras_mix(tmp[i + e], 0xFFFF, 9) : tmp[i + e]);
                }
                break;
            }
            default: break;
            }
        }
    }
}
