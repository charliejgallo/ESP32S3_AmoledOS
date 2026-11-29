/*
 * AmoledOS - Fusión: the compositor
 *
 * The screen is one 368x448 RGB565 buffer shown 1:1 by an lv_canvas, and a
 * second one, 'bg', with everything that stands still: the board and its
 * empty slots, the HUD's buttons, the menu's title. The tiles are not in
 * bg: each is a sprite (fu_art.c) the UI places every frame as a fu_vis_t.
 *
 * A frame compares what each visual is now with what was drawn the last time
 * and marks, for each one that changed, the box it had and the box it has.
 * Those boxes are gathered into a few rectangles; each is restored from bg
 * and every visual that touches it is blitted in again, clipped, in layer
 * order (still tiles, moving ones, popping ones). Only those rectangles go
 * to LVGL. A board at rest costs nothing; a move costs the rows or columns
 * that moved.
 *
 * The rule that keeps it exact (tools/fu_harness.c checks it every frame
 * against a full repaint): what a pixel shows depends only on bg and on the
 * visuals over it, never on what the buffer had.
 *
 * No LVGL in here.
 */
#include "fu_app.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

uint16_t fu_565(uint32_t rgb)
{
    return (uint16_t)(((rgb >> 8) & 0xF800) | ((rgb >> 5) & 0x07E0) | ((rgb >> 3) & 0x001F));
}

/* d + (s - d) * a, the three channels at once (5 bits of alpha is plenty) */
static inline uint16_t mix565(uint16_t d, uint16_t s, uint32_t a)
{
    uint32_t a5 = (a + 4) >> 3;
    uint32_t dd = ((uint32_t)d | ((uint32_t)d << 16)) & 0x07E0F81Fu;
    uint32_t ss = ((uint32_t)s | ((uint32_t)s << 16)) & 0x07E0F81Fu;
    uint32_t r = ((((ss - dd) * a5) >> 5) + dd) & 0x07E0F81Fu;
    return (uint16_t)(r | (r >> 16));
}

/* ------------------------------------------------------------- rectangles */

static bool r_empty(fu_rect_t r) { return r.x1 <= r.x0 || r.y1 <= r.y0; }

static fu_rect_t r_clip(fu_rect_t r, fu_rect_t c)
{
    if (r.x0 < c.x0) r.x0 = c.x0;
    if (r.y0 < c.y0) r.y0 = c.y0;
    if (r.x1 > c.x1) r.x1 = c.x1;
    if (r.y1 > c.y1) r.y1 = c.y1;
    return r;
}

static bool r_touch(fu_rect_t a, fu_rect_t b)
{
    return a.x0 <= b.x1 && b.x0 <= a.x1 && a.y0 <= b.y1 && b.y0 <= a.y1;
}

static fu_rect_t r_union(fu_rect_t a, fu_rect_t b)
{
    fu_rect_t r = a;
    if (b.x0 < r.x0) r.x0 = b.x0;
    if (b.y0 < r.y0) r.y0 = b.y0;
    if (b.x1 > r.x1) r.x1 = b.x1;
    if (b.y1 > r.y1) r.y1 = b.y1;
    return r;
}

static int r_area(fu_rect_t r) { return (r.x1 - r.x0) * (r.y1 - r.y0); }

static const fu_rect_t SCREEN = { 0, 0, FU_SCR_W, FU_SCR_H };

void fu_comp_mark(fu_comp_t *c, fu_rect_t r)
{
    r = r_clip(r, SCREEN);
    if (r_empty(r)) return;
    /* fold into whatever it touches, until it touches nothing */
    for (bool again = true; again;) {
        again = false;
        for (int i = 0; i < c->ndirty; i++) {
            if (!r_touch(r, c->dirty[i])) continue;
            r = r_union(r, c->dirty[i]);
            c->dirty[i] = c->dirty[--c->ndirty];
            again = true;
            break;
        }
    }
    if (c->ndirty < FU_MAX_RECTS) {
        c->dirty[c->ndirty++] = r;
        return;
    }
    /* full: into the one it grows least */
    int best = 0, cost = 1 << 30;
    for (int i = 0; i < c->ndirty; i++) {
        int k = r_area(r_union(r, c->dirty[i])) - r_area(c->dirty[i]);
        if (k < cost) { cost = k; best = i; }
    }
    fu_rect_t u = r_union(r, c->dirty[best]);
    c->dirty[best] = c->dirty[--c->ndirty];
    fu_comp_mark(c, u);
}

/* ---------------------------------------------------------------- sprites */

/* The box a sprite covers, centred where it would be at scale 1. */
static fu_rect_t spr_box(const fu_sprite_t *s, int x, int y, int scale, int margin)
{
    int w = s->w * scale / 256, h = s->h * scale / 256;
    int x0 = x - margin + (s->w - w) / 2;
    int y0 = y - margin + (s->h - h) / 2;
    fu_rect_t r = { (int16_t)x0, (int16_t)y0, (int16_t)(x0 + w), (int16_t)(y0 + h) };
    return r;
}

static void blit_box(uint16_t *buf, const fu_sprite_t *s, fu_rect_t box, fu_rect_t clip)
{
    int dw = box.x1 - box.x0, dh = box.y1 - box.y0;
    if (dw <= 0 || dh <= 0) return;
    fu_rect_t r = r_clip(r_clip(box, clip), SCREEN);
    if (r_empty(r)) return;
    if (dw == s->w && dh == s->h) {
        for (int y = r.y0; y < r.y1; y++) {
            const uint16_t *sp = s->px + (size_t)(y - box.y0) * s->w + (r.x0 - box.x0);
            const uint8_t *ap = s->a + (size_t)(y - box.y0) * s->w + (r.x0 - box.x0);
            uint16_t *dp = buf + (size_t)y * FU_SCR_W + r.x0;
            for (int x = r.x0; x < r.x1; x++, sp++, ap++, dp++) {
                uint32_t a = *ap;
                if (a == 255) *dp = *sp;
                else if (a) *dp = mix565(*dp, *sp, a);
            }
        }
        return;
    }
    /* scaled: nearest sample, 16.16 steps */
    uint32_t stx = ((uint32_t)s->w << 16) / (uint32_t)dw;
    uint32_t sty = ((uint32_t)s->h << 16) / (uint32_t)dh;
    for (int y = r.y0; y < r.y1; y++) {
        int sy = (int)(((uint32_t)(y - box.y0) * sty) >> 16);
        if (sy >= s->h) sy = s->h - 1;
        const uint16_t *srow = s->px + (size_t)sy * s->w;
        const uint8_t *arow = s->a + (size_t)sy * s->w;
        uint16_t *dp = buf + (size_t)y * FU_SCR_W + r.x0;
        uint32_t fx = (uint32_t)(r.x0 - box.x0) * stx;
        for (int x = r.x0; x < r.x1; x++, dp++, fx += stx) {
            int sx = (int)(fx >> 16);
            if (sx >= s->w) sx = s->w - 1;
            uint32_t a = arow[sx];
            if (a == 255) *dp = srow[sx];
            else if (a) *dp = mix565(*dp, srow[sx], a);
        }
    }
}

void fu_blit(uint16_t *buf, const fu_sprite_t *s, int x, int y, int scale256, fu_rect_t clip)
{
    if (!s || !s->px) return;
    /* x, y: the sprite's own top-left at scale 1 */
    blit_box(buf, s, spr_box(s, x, y, scale256, 0), clip);
}

/* ------------------------------------------------------------- compositor */

void fu_comp_init(fu_comp_t *c, uint16_t *fb, uint16_t *bg)
{
    memset(c, 0, sizeof *c);
    c->fb = fb;
    c->bg = bg;
    c->all = true;
}

static bool vis_same(const fu_vis_t *a, const fu_vis_t *b)
{
    if (a->on != b->on) return false;
    if (!a->on) return true;
    return a->spr == b->spr && a->x == b->x && a->y == b->y && a->scale == b->scale &&
           a->layer == b->layer;
}

static fu_rect_t vis_box(const fu_comp_t *c, const fu_vis_t *v)
{
    return spr_box(v->spr, v->x, v->y, v->scale, c->margin);
}

static void paint(fu_comp_t *c, fu_rect_t r)
{
    for (int y = r.y0; y < r.y1; y++)
        memcpy(c->fb + (size_t)y * FU_SCR_W + r.x0, c->bg + (size_t)y * FU_SCR_W + r.x0,
               (size_t)(r.x1 - r.x0) * 2);
    for (int layer = 0; layer < 3; layer++)
        for (int i = 0; i < FU_NVIEWS; i++) {
            const fu_vis_t *v = &c->now[i];
            if (!v->on || !v->spr || v->layer != layer) continue;
            fu_rect_t b = vis_box(c, v);
            if (!r_touch(b, r)) continue;
            blit_box(c->fb, v->spr, b, r);
        }
}

void fu_comp_full(fu_comp_t *c)
{
    paint(c, SCREEN);
    memcpy(c->drawn, c->now, sizeof c->drawn);
    c->ndirty = 0;
    c->all = false;
}

int fu_comp_frame(fu_comp_t *c, fu_rect_t *out, int max)
{
    if (c->all) {
        fu_comp_full(c);
        if (max > 0) out[0] = SCREEN;
        return max > 0 ? 1 : 0;
    }
    for (int i = 0; i < FU_NVIEWS; i++) {
        const fu_vis_t *a = &c->drawn[i], *b = &c->now[i];
        if (vis_same(a, b)) continue;
        if (a->on && a->spr) fu_comp_mark(c, vis_box(c, a));
        if (b->on && b->spr) fu_comp_mark(c, vis_box(c, b));
    }
    int n = 0;
    for (int i = 0; i < c->ndirty; i++) {
        paint(c, c->dirty[i]);
        if (n < max) out[n++] = c->dirty[i];
    }
    c->ndirty = 0;
    memcpy(c->drawn, c->now, sizeof c->drawn);
    return n;
}

/* --------------------------------------------------------- painting on bg */

void fu_fill(uint16_t *buf, int x0, int y0, int w, int h, uint32_t rgb)
{
    uint16_t c = fu_565(rgb);
    fu_rect_t r = r_clip((fu_rect_t){ (int16_t)x0, (int16_t)y0, (int16_t)(x0 + w), (int16_t)(y0 + h) }, SCREEN);
    for (int y = r.y0; y < r.y1; y++)
        for (int x = r.x0; x < r.x1; x++) buf[(size_t)y * FU_SCR_W + x] = c;
}

/* Signed distance to a rounded box of half sides hx, hy: negative inside. */
static float sd_rbox(float px, float py, float hx, float hy, float rad)
{
    float qx = fabsf(px) - (hx - rad), qy = fabsf(py) - (hy - rad);
    float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
    float in = qx > qy ? qx : qy;
    return sqrtf(ox * ox + oy * oy) + (in < 0 ? in : 0) - rad;
}

static void rshape(uint16_t *buf, int x0, int y0, int w, int h, int rad, int th, uint32_t rgb, int opa)
{
    uint16_t c = fu_565(rgb);
    float hx = (float)w * 0.5f, hy = (float)h * 0.5f;
    fu_rect_t r = r_clip((fu_rect_t){ (int16_t)x0, (int16_t)y0, (int16_t)(x0 + w), (int16_t)(y0 + h) }, SCREEN);
    for (int y = r.y0; y < r.y1; y++)
        for (int x = r.x0; x < r.x1; x++) {
            float px = (float)(x - x0) + 0.5f - hx, py = (float)(y - y0) + 0.5f - hy;
            float d = sd_rbox(px, py, hx, hy, (float)rad);
            float cov = 0.5f - d;
            if (th > 0) {
                float in = 0.5f + d + (float)th;     /* 1 outside the inner edge */
                if (in < cov) cov = in;
            }
            if (cov <= 0) continue;
            if (cov > 1) cov = 1;
            uint32_t a = (uint32_t)(cov * (float)opa + 0.5f);
            uint16_t *p = &buf[(size_t)y * FU_SCR_W + x];
            *p = a >= 255 ? c : mix565(*p, c, a);
        }
}

void fu_rrect(uint16_t *buf, int x0, int y0, int w, int h, int rad, uint32_t rgb, int opa)
{
    rshape(buf, x0, y0, w, h, rad, 0, rgb, opa);
}

void fu_rring(uint16_t *buf, int x0, int y0, int w, int h, int rad, int th, uint32_t rgb, int opa)
{
    rshape(buf, x0, y0, w, h, rad, th, rgb, opa);
}

/* ------------------------------------------------------------------ icons */

/* Distance from p to the segment ab. */
static float sd_seg(float px, float py, float ax, float ay, float bx, float by)
{
    float vx = bx - ax, vy = by - ay, wx = px - ax, wy = py - ay;
    float t = (wx * vx + wy * vy) / (vx * vx + vy * vy);
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    float dx = wx - vx * t, dy = wy - vy * t;
    return sqrtf(dx * dx + dy * dy);
}

typedef bool (*inside_fn)(float x, float y);   /* x, y in -1..1 */

/* An icon by coverage: 4x4 samples per pixel of the box. */
static void icon(uint16_t *buf, int cx, int cy, int size, uint32_t rgb, inside_fn in)
{
    uint16_t c = fu_565(rgb);
    int x0 = cx - size / 2, y0 = cy - size / 2;
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++) {
            int hits = 0;
            for (int sy = 0; sy < 4; sy++)
                for (int sx = 0; sx < 4; sx++) {
                    float u = ((float)x + ((float)sx + 0.5f) / 4.0f) / (float)size * 2.0f - 1.0f;
                    float v = ((float)y + ((float)sy + 0.5f) / 4.0f) / (float)size * 2.0f - 1.0f;
                    if (in(u, v)) hits++;
                }
            if (!hits) continue;
            int px = x0 + x, py = y0 + y;
            if (px < 0 || py < 0 || px >= FU_SCR_W || py >= FU_SCR_H) continue;
            uint16_t *p = &buf[(size_t)py * FU_SCR_W + px];
            *p = hits == 16 ? c : mix565(*p, c, (uint32_t)hits * 255 / 16);
        }
}

static bool in_pause(float x, float y)
{
    float d1 = sd_rbox(x + 0.32f, y, 0.16f, 0.62f, 0.08f);
    float d2 = sd_rbox(x - 0.32f, y, 0.16f, 0.62f, 0.08f);
    return d1 < 0 || d2 < 0;
}

/* A hook arrow pointing left: the head at the top left, the shaft going
 * right, round a half circle and back along the bottom. */
static bool in_undo(float x, float y)
{
    const float t = 0.115f;             /* half the stroke */
    /* head: tip at (-0.80, -0.32), base at x = -0.30 */
    float hy = y + 0.32f;
    if (x >= -0.80f && x <= -0.28f) {
        float half = (x + 0.80f) * 0.62f;
        if (hy >= -half && hy <= half) return true;
    }
    if (sd_seg(x, y, -0.32f, -0.32f, 0.18f, -0.32f) < t) return true;
    if (sd_seg(x, y, 0.18f, 0.66f, -0.36f, 0.66f) < t) return true;
    if (x >= 0.18f) {
        float dx = x - 0.18f, dy = y - 0.17f;
        float d = fabsf(sqrtf(dx * dx + dy * dy) - 0.49f);
        if (d < t) return true;
    }
    return false;
}

void fu_icon_pause(uint16_t *buf, int cx, int cy, int size, uint32_t rgb)
{
    icon(buf, cx, cy, size, rgb, in_pause);
}

void fu_icon_undo(uint16_t *buf, int cx, int cy, int size, uint32_t rgb)
{
    icon(buf, cx, cy, size, rgb, in_undo);
}
