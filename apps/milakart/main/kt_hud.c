/*
 * MILA KART - the instruments (see kt_hud.h); the shapes are Explorador's
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif
#include "kt_hud.h"
#include "kt_render.h"
#include "kt_theme.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* --------------------------------------------------------------------------
 * Shapes
 * -------------------------------------------------------------------------- */

static void rect(uint16_t *out, int W, int Y0, int Y1, int x, int y, int w, int h, uint16_t c, int a)
{
    int x0 = x < 0 ? 0 : x, y0 = y < Y0 ? Y0 : y, x1 = x + w > W ? W : x + w, y1 = y + h > Y1 ? Y1 : y + h;
    for (int j = y0; j < y1; j++) {
        uint16_t *o = out + j * W;
        if (a >= 32)
            for (int i = x0; i < x1; i++) o[i] = c;
        else
            for (int i = x0; i < x1; i++) o[i] = ktr_blend(o[i], c, a);
    }
}

/* a disc (r1 = 0) or a ring between r1 and r2, soft at the edges */
static void ring(uint16_t *out, int W, int Y0, int Y1, float cx, float cy, float r1, float r2, uint16_t c, int a)
{
    int x0 = (int)(cx - r2 - 1), x1 = (int)(cx + r2 + 2), y0 = (int)(cy - r2 - 1), y1 = (int)(cy + r2 + 2);
    if (x0 < 0) x0 = 0;
    if (y0 < Y0) y0 = Y0;
    if (x1 > W) x1 = W;
    if (y1 > Y1) y1 = Y1;
    float out2 = (r2 + 1) * (r2 + 1), full_out = r2 * r2;
    float in2 = r1 > 1 ? (r1 - 1) * (r1 - 1) : 0, full_in = r1 * r1;
    for (int y = y0; y < y1; y++) {
        uint16_t *o = out + y * W;
        float dy = (float)y + 0.5f - cy, dy2 = dy * dy;
        if (dy2 >= out2) continue;
        /* only the pixels this row of it can have: a thin ring is mostly
         * its hole (a pixel to spare on each side; the test below decides) */
        float half = sqrtf(out2 - dy2) + 1.0f, hole = r1 > 0 && dy2 < in2 ? sqrtf(in2 - dy2) - 1.0f : 0;
        int xa = (int)(cx - half) - 1, xb = (int)(cx + half) + 2;
        int ha = x1, hb = x1;
        if (hole > 1.0f) {
            ha = (int)(cx - hole) + 1;
            hb = (int)(cx + hole) - 1;
        }
        if (xa < x0) xa = x0;
        if (xb > x1) xb = x1;
        /* and the pixels that are surely whole: no distance to work out */
        int wa = x1, wb = x1;
        if (dy2 < full_out && (r1 <= 0 || dy2 >= full_in)) {
            float in = sqrtf(full_out - dy2) - 1.0f;
            if (in > 1.0f) {
                wa = (int)(cx - in) + 1;
                wb = (int)(cx + in) - 1;
                if (wa < xa) wa = xa;
                if (wb > xb) wb = xb;
            }
        }
        for (int x = xa; x < xb; x++) {
            if (x >= ha && x < hb) {
                x = hb - 1;
                continue;
            }
            if (x >= wa && x < wb) {
                if (a >= 32)
                    for (; x < wb; x++) o[x] = c;
                else
                    for (; x < wb; x++) o[x] = ktr_blend(o[x], c, a);
                x--;
                continue;
            }
            float dx = (float)x + 0.5f - cx;
            float d2 = dx * dx + dy2;
            if (d2 >= out2 || (r1 > 0 && d2 <= in2)) continue;
            if (d2 <= full_out && (r1 <= 0 || d2 >= full_in)) {
                o[x] = ktr_blend(o[x], c, a);
                continue;
            }
            float d = sqrtf(d2);
            float cov = 1.0f;
            if (d > r2) cov = 1.0f - (d - r2);
            else if (r1 > 0 && d < r1) cov = 1.0f - (r1 - d);
            if (cov <= 0) continue;
            if (cov > 1) cov = 1;
            o[x] = ktr_blend(o[x], c, (int)((float)a * cov));
        }
    }
}

static void tri2(uint16_t *out, int W, int Y0, int Y1, float ax, float ay, float bx, float by, float cx, float cy, uint16_t c,
                 int a)
{
    float xs[3] = { ax, bx, cx }, ys[3] = { ay, by, cy };
    ktr_fill(out, W, Y0, Y1, xs, ys, c, a);
}

/* --------------------------------------------------------------------------
 * Layout
 * -------------------------------------------------------------------------- */
/* The glass gives touches from y 24 to 410, its corners are round, and two
 * fingers are told apart when they are at the same height (aos_gesture.h):
 * the controls are a row along the bottom, those pressed together apart */
void kth_layout(kth_layout_t *L, bool stick)
{
    static const kth_layout_t TILT = { .bx = { 304, 64, 184, 326 }, .by = { 360, 360, 384, 50 }, .br = { 42, 38, 26, 18 } };
    static const kth_layout_t TOUCH = { .stick = true, .bx = { 310, 216, -99, 326 }, .by = { 360, 366, -99, 50 }, .br = { 42, 34, 0, 18 }, .sx = 76, .sy = 356, .sr = 46 };
    *L = stick ? TOUCH : TILT;
}

/* --------------------------------------------------------------------------
 * The map
 * -------------------------------------------------------------------------- */
static float s_mx[KH_MAP], s_my[KH_MAP];
static float s_ox, s_oy, s_k;

void kth_map_make(void)
{
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
    for (int i = 0; i < kt_trk.n; i++) {
        const kt_tp_t *p = &kt_trk.p[i];
        if (p->x < x0) x0 = p->x;
        if (p->x > x1) x1 = p->x;
        if (p->y < y0) y0 = p->y;
        if (p->y > y1) y1 = p->y;
    }
    float w = x1 - x0 > y1 - y0 ? x1 - x0 : y1 - y0;
    s_k = 1 / w;
    s_ox = (x0 + x1 - w) * 0.5f;
    s_oy = (y0 + y1 - w) * 0.5f;
    for (int i = 0; i < KH_MAP; i++) {
        const kt_tp_t *p = &kt_trk.p[i * kt_trk.n / KH_MAP];
        s_mx[i] = (p->x - s_ox) * s_k;
        s_my[i] = 1 - (p->y - s_oy) * s_k;
    }
}

static void map(const kth_state_t *s, uint16_t *out, int Y0, int Y1, int x, int y, int size)
{
    enum { W = KH_W };
    if (y + size + 6 < Y0 || y - 6 > Y1) return;
    float k = (float)size, fx = (float)x, fy = (float)y;
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < KH_MAP; i++) {
            int px = (int)(fx + s_mx[i] * k), py = (int)(fy + s_my[i] * k), q = pass ? 2 : 4;
            rect(out, W, Y0, Y1, px - q / 2, py - q / 2, q, q, pass ? 0xFFFF : 0x18E5, pass ? 30 : 22);
        }
    if (s->ghost) ring(out, W, Y0, Y1, fx + s->mx[KG_KARTS] * k, fy + s->my[KG_KARTS] * k, 2.6f, 5.0f, ktr_565(0x9CF4FF), 32);
    for (int i = s->karts - 1; i >= 0; i--) {
        float px = fx + s->mx[i] * k, py = fy + s->my[i] * k;
        ring(out, W, Y0, Y1, px, py, 0, 6.2f, 0x0842, 30);
        ring(out, W, Y0, Y1, px, py, 0, 4.6f, s->col[i], 32);
    }
}

/* --------------------------------------------------------------------------
 * The state
 * -------------------------------------------------------------------------- */
void kth_state(kth_state_t *s, const kg_t *g)
{
    s->karts = g->karts;
    s->ghost = false;
    if (g->play && g->state != KG_COUNT) {
        int i = (int)(g->clock * 10);
        if (i < g->play->n) {
            s->ghost = true;
            s->mx[KG_KARTS] = ((float)g->play->p[i][0] * 0.01f - s_ox) * s_k;
            s->my[KG_KARTS] = 1 - ((float)g->play->p[i][1] * 0.01f - s_oy) * s_k;
        }
    }
    for (int i = 0; i < g->karts; i++) {
        s->mx[i] = (g->k[i].x - s_ox) * s_k;
        s->my[i] = 1 - (g->k[i].y - s_oy) * s_k;
        s->col[i] = ktr_565(kc_color[g->k[i].who]);
    }
    kth_view_t *v = &s->v;
    const kg_kart_t *k = &g->k[0];
    v->place = k->place;
    v->lap = k->lap < 1 ? 1 : k->lap;
    v->laps = g->laps;
    v->karts = g->karts;
    v->trial = g->trial;
    v->best = g->best;
    v->item = k->item;
    v->drawing = k->item && k->item_t < KG_DRAW;
    if (v->drawing) v->item = 1 + ((int)(k->item_t * 14) + k->item) % (KI_COUNT - 1);
    v->box = k->box;
    v->time = k->done ? k->t_end : g->state == KG_COUNT ? 0 : g->clock;
    v->heat = k->heat;
    v->sliding = k->slide != 0;
    v->board = !k->human;
    v->count = g->state == KG_COUNT ? 3 - (int)g->t : 0;
    if (v->count < 0) v->count = 0;
    v->word = -1;
    v->word_t = 0;
    float lap_t = g->clock - k->t_lap;
    if (k->done) v->word = g->trial && (g->best <= 0 || k->t_end < g->best) ? KTT_W_RECORD : KTT_W_END, v->word_t = g->clock - k->t_end;
    else if (g->state == KG_RACE && g->t < 1.1f) v->word = KTT_W_GO, v->word_t = g->t;
    else if (k->sunk > 0.05f) v->word = kt_th->dry ? KTT_W_PIT : KTT_W_WATER, v->word_t = k->sunk;
    else if (k->tangle > 0) v->word = k->why == KI_HAIR ? KTT_W_YUCK : KTT_W_TIED, v->word_t = (k->why == KI_HAIR ? 1.0f : 1.5f) - k->tangle;
    else if (k->saved < 1.1f) v->word = KTT_W_SAVED, v->word_t = k->saved;
    else if (k->lap == g->laps && lap_t < 2.0f && g->laps > 1) v->word = KTT_W_LAST, v->word_t = lap_t;
}

/* --------------------------------------------------------------------------
 * The pieces
 * -------------------------------------------------------------------------- */
static void clock_txt(char *b, size_t n, float t)
{
    unsigned c = (unsigned)(t * 100);
    snprintf(b, n, "%u:%02u.%02u", (c / 6000) % 100, (c / 100) % 60, c % 100);
}

static void yarn(uint16_t *out, int W, int Y0, int Y1, float x, float y, float r)
{
    if (y + r + 2 < (float)Y0 || y - r - 2 > (float)Y1) return;
    ring(out, W, Y0, Y1, x, y, 0, r, ktr_565(0xFF5E9C), 32);
    ring(out, W, Y0, Y1, x - r * 0.25f, y - r * 0.3f, 0, r * 0.45f, ktr_565(0xFF92BC), 26);
    for (int i = -1; i <= 1; i++) {
        float o = (float)i * r * 0.42f, h = r * 0.80f;
        tri2(out, W, Y0, Y1, x + o - h * 0.6f, y + h * 0.55f, x + o + h * 0.6f, y - h * 0.55f, x + o + h * 0.6f, y - h * 0.55f + r * 0.16f, ktr_565(0xC22F6C), i ? 20 : 28);
        tri2(out, W, Y0, Y1, x + o - h * 0.6f, y + h * 0.55f, x + o + h * 0.6f, y - h * 0.55f + r * 0.16f, x + o - h * 0.6f, y + h * 0.55f + r * 0.16f, ktr_565(0xC22F6C), i ? 20 : 28);
    }
}

static void quad2(uint16_t *out, int W, int Y0, int Y1, const float q[8], uint32_t rgb, int a)
{
    uint16_t c = ktr_565(rgb);
    tri2(out, W, Y0, Y1, q[0], q[1], q[2], q[3], q[4], q[5], c, a);
    tri2(out, W, Y0, Y1, q[0], q[1], q[4], q[5], q[6], q[7], c, a);
}

/* what is in hand, in a circle of radius r */
static void item(uint16_t *out, int W, int Y0, int Y1, int kind, float x, float y, float r)
{
    if (y + r + 2 < (float)Y0 || y - r - 2 > (float)Y1) return;
    switch (kind) {
    case KI_YARN: yarn(out, W, Y0, Y1, x, y, r); break;
    case KI_TUNA:
        /* the tin, a little from above, with its fish */
        ring(out, W, Y0, Y1, x, y + r * 0.42f, 0, r * 0.52f, ktr_565(0xC23A28), 32);
        rect(out, W, Y0, Y1, (int)(x - r * 0.92f), (int)(y - r * 0.38f), (int)(r * 1.84f), (int)(r * 1.0f), ktr_565(0xF0503A), 32);
        rect(out, W, Y0, Y1, (int)(x - r * 0.98f), (int)(y - r * 0.52f), (int)(r * 1.96f), (int)(r * 0.22f) + 1, ktr_565(0xDDE6EE), 32);
        rect(out, W, Y0, Y1, (int)(x - r * 0.98f), (int)(y + r * 0.58f), (int)(r * 1.96f), (int)(r * 0.22f) + 1, ktr_565(0xA8B6C4), 32);
        ring(out, W, Y0, Y1, x + r * 0.12f, y + r * 0.13f, 0, r * 0.28f, 0xFFFF, 32);
        tri2(out, W, Y0, Y1, x - r * 0.10f, y + r * 0.13f, x - r * 0.56f, y - r * 0.18f, x - r * 0.56f, y + r * 0.44f, 0xFFFF, 32);
        ring(out, W, Y0, Y1, x + r * 0.22f, y + r * 0.06f, 0, r * 0.07f, 0x1086, 32);
        break;
    case KI_HAIR:
        for (int i = 0; i < 9; i++) {
            float a = (float)i * 0.6981317f, c = ktr_cos(a), n = ktr_sin(a);
            tri2(out, W, Y0, Y1, x + (c * 0.5f - n * 0.2f) * r, y + (n * 0.5f + c * 0.2f) * r, x + (c * 0.5f + n * 0.2f) * r, y + (n * 0.5f - c * 0.2f) * r, x + (c * 1.05f - n * 0.3f) * r, y + (n * 1.05f + c * 0.3f) * r, ktr_565(0x6E6876), 32);
        }
        ring(out, W, Y0, Y1, x, y, 0, r * 0.72f, ktr_565(0x4E4856), 32);
        ring(out, W, Y0, Y1, x - r * 0.2f, y - r * 0.22f, r * 0.20f, r * 0.30f, ktr_565(0x8E8898), 26);
        break;
    case KI_BOX: {
        /* open above, with a cat's ears coming out */
        for (int m = -1; m <= 1; m += 2) tri2(out, W, Y0, Y1, x + (float)m * r * 0.10f, y - r * 0.2f, x + (float)m * r * 0.60f, y - r * 0.2f, x + (float)m * r * 0.50f, y - r * 0.98f, ktr_565(0x3A3640), 32);
        const float f0[8] = { x - r * 0.72f, y - r * 0.30f, x - r * 1.05f, y - r * 0.02f, x - r * 0.75f, y + r * 0.10f, x - r * 0.6f, y - r * 0.2f }, f1[8] = { x + r * 0.72f, y - r * 0.30f, x + r * 1.05f, y - r * 0.02f, x + r * 0.75f, y + r * 0.10f, x + r * 0.6f, y - r * 0.2f };
        rect(out, W, Y0, Y1, (int)(x - r * 0.74f), (int)(y - r * 0.32f), (int)(r * 1.48f), (int)(r * 1.12f), ktr_565(0xC89A62), 32);
        rect(out, W, Y0, Y1, (int)(x - r * 0.12f), (int)(y - r * 0.32f), (int)(r * 0.24f), (int)(r * 1.12f), ktr_565(0xE6C48E), 32);
        quad2(out, W, Y0, Y1, f0, 0xE0B87E, 32);
        quad2(out, W, Y0, Y1, f1, 0xE0B87E, 32);
        break;
    }
    default: break;
    }
}

/* whether the strip has rows from a to b: writing a number out costs more
 * than drawing it */
#define ROWS(A, B) ((A) - 2 < Y1 && (B) + 2 > Y0)

static void instruments(const kth_state_t *s, const ktt_set_t *t, uint16_t *out, int Y0, int Y1)
{
    enum { W = KH_W, CX = KH_W / 2, X = 28 };
    static const uint32_t PC[4] = { 0xFFD23A, 0xE8EEF6, 0xF0A060, 0xB8C0D4 };
    const kth_view_t *v = &s->v;
    char b[24];
    int dh = t->dig[KTT_L][0].h, sh = t->dig[KTT_S][0].h, y = 16;
    /* the place, large, over the lap; against the clock there is none */
    if (!v->trial) {
        if (ROWS(y, y + dh)) {
            snprintf(b, sizeof b, "%d", v->place);
            int pw = ktt_num(out, W, Y0, Y1, t, KTT_L, b, X, y, ktr_565(PC[(v->place - 1) & 3]), KTT_LEFT);
            snprintf(b, sizeof b, "/%d", v->karts);
            ktt_num(out, W, Y0, Y1, t, KTT_S, b, X + 3 + pw, y + dh - sh - 9, 0xDEFB, KTT_LEFT);
        }
        y += dh - 4;
    } else {
        y += 30;
        if (ROWS(y, y + sh)) {
            int bw = ktt_draw(out, W, Y0, Y1, &t->word[KTT_S][KTT_W_BEST], X, y, 0xDEFB, KTT_LEFT);
            if (v->best > 0) clock_txt(b, sizeof b, v->best);
            else snprintf(b, sizeof b, "-:--.--");
            ktt_num(out, W, Y0, Y1, t, KTT_S, b, X + 5 + bw, y, v->best > 0 && v->time > v->best ? ktr_565(0xFF9A80) : ktr_565(0x9CF4FF), KTT_LEFT);
        }
        y += sh + 1;
    }
    if (ROWS(y, y + sh)) {
        int lw = ktt_draw(out, W, Y0, Y1, &t->word[KTT_S][KTT_W_LAP], X, y, 0xFFFF, KTT_LEFT);
        snprintf(b, sizeof b, "%d/%d", v->lap, v->laps);
        ktt_num(out, W, Y0, Y1, t, KTT_S, b, X + 5 + lw, y, 0xFFFF, KTT_LEFT);
    }
    int mh = t->dig[KTT_M][0].h;
    if (ROWS(8, 8 + mh)) {
        clock_txt(b, sizeof b, v->time);
        ktt_num(out, W, Y0, Y1, t, KTT_M, b, CX + 8, 8, 0xFFFF, KTT_CENTER);
    }
    if (s->fps > 0 && ROWS(82, 82 + sh)) {
        snprintf(b, sizeof b, "%d", s->fps);
        ktt_num(out, W, Y0, Y1, t, KTT_S, b, W - 30, 82, 0xFFE0, KTT_RIGHT);
    }
    /* the box one is in, and how long it lasts */
    if (v->box > 0 && ROWS(116, 164)) {
        item(out, W, Y0, Y1, KI_BOX, W - 48, 134, 17);
        rect(out, W, Y0, Y1, W - 68, 156, 40, 5, 0x1086, 24);
        rect(out, W, Y0, Y1, W - 68, 156, (int)(40 * v->box * 0.125f), 5, ktr_565(0xFFD23A), 32);
    }
    map(s, out, Y0, Y1, X, 104, 78);
    /* the tyres: three stretches, each worth a longer push */
    if (v->sliding && ROWS(420, 434)) {
        static const float E[3] = { 0, 0.55f, 1.35f }, R[3] = { 1 / 0.55f, 1 / 0.80f, 1 / 0.95f };
        static const uint32_t C[3] = { 0xFFB347, 0xFF5A24, 0xC4F8FF };
        for (int i = 0; i < 3; i++) {
            float k = kt_clamp((v->heat - E[i]) * R[i], 0, 1);
            int x = CX - 82 + i * 56;
            rect(out, W, Y0, Y1, x - 2, 420, 56, 14, 0x0842, 22);
            rect(out, W, Y0, Y1, x, 422, (int)(52 * k), 10, ktr_565(C[i]), k >= 1 ? 32 : 22);
        }
    }
    /* the count: a lamp */
    enum { MY = 152 };
    if (v->count) {
        if (!ROWS(MY - 42, MY + 42)) return;
        snprintf(b, sizeof b, "%d", v->count);
        ring(out, W, Y0, Y1, CX, MY, 0, 40, ktr_565(0xFF7A3C), 26);
        ring(out, W, Y0, Y1, CX, MY, 36, 41, 0xFFFF, 32);
        ktt_num(out, W, Y0, Y1, t, KTT_L, b, CX + 1, MY - dh / 2, 0xFFFF, KTT_CENTER);
    } else if (v->word >= 0) {
        const ktt_mask_t *m = &t->word[v->word == KTT_W_GO ? KTT_L : KTT_M][v->word];
        int pop = v->word_t < 0.18f ? (int)((0.18f - v->word_t) * 110) : 0;
        ktt_draw(out, W, Y0, Y1, m, CX, MY + 46 - pop - m->h / 2,
                 v->word == KTT_W_TIED ? ktr_565(0xFF9CC4) : v->word == KTT_W_WATER || v->word == KTT_W_RECORD ? ktr_565(0x8CF0FF) : v->word == KTT_W_YUCK ? ktr_565(0xC8E07A) : ktr_565(0xFFE27A), KTT_CENTER);
    } else if (v->board) {
        ktt_draw(out, W, Y0, Y1, &t->word[KTT_S][KTT_W_BOARD], CX, 404, 0xDEFB, KTT_CENTER);
    }
}

static void controls(const kth_layout_t *L, const kth_state_t *s, const ktt_set_t *t, uint16_t *out, int Y0, int Y1)
{
    enum { W = KH_W };
    if (L->stick && ROWS((int)(L->sy - L->sr) - 24, (int)(L->sy + L->sr) + 2)) {
        /* the stick: to the sides it steers, and pulled down it brakes */
        float x = s->st_on ? s->st_bx : L->sx, y = L->sy, r = L->sr;
        int a = s->st_on ? 18 : 12;
        ring(out, W, Y0, Y1, x, y, 0, r, 0x1086, a);
        ring(out, W, Y0, Y1, x, y, r - 2, r, 0xFFFF, a + 4);
        for (int k = -1; k <= 1; k += 2) {
            float q = x + (float)k * r * 0.78f;
            tri2(out, W, Y0, Y1, q + (float)k * 7, y, q, y - 7, q, y + 7, 0xFFFF, a + 6);
        }
        bool brk = (s->held >> KH_BTN_BRAKE) & 1;
        tri2(out, W, Y0, Y1, x - 7, y + r * 0.72f, x + 7, y + r * 0.72f, x, y + r * 0.72f + 7, brk ? ktr_565(0xFF7A3C) : 0xFFFF, brk ? 32 : a + 6);
        ring(out, W, Y0, Y1, x + s->st_x * r * 0.72f, y + (brk ? r * 0.4f : 0), 0, 18, 0xFFFF, s->st_on ? 26 : 16);
    }
    static const uint32_t C[KH_BTNS] = { 0xFF7A3C, 0xFF5E9C, 0x5C6A88, 0x1C2236 };
    for (int i = 0; i < KH_BTNS; i++) {
        float x = L->bx[i], y = L->by[i], q = L->br[i];
        bool on = (s->held >> i) & 1, full = i == KH_BTN_THROW && s->v.item && !s->v.drawing;
        if (q <= 0 || y + q + 2 < (float)Y0 || y - q - 2 > (float)Y1 || (i == KH_BTN_THROW && s->v.trial)) continue;
        ring(out, W, Y0, Y1, x, y, 0, q, ktr_565(C[i]), on ? 28 : 13);
        ring(out, W, Y0, Y1, x, y, q - (full ? 4 : 2), q, full ? ktr_565(0xFFD23A) : 0xFFFF, on || full ? 32 : 20);
        if (i == KH_BTN_THROW) {
            /* what it would use; a dot if there is nothing */
            if (s->v.item) item(out, W, Y0, Y1, s->v.item, x, y, q * 0.62f);
            else ring(out, W, Y0, Y1, x, y, 0, q * 0.16f, 0xFFFF, 14);
        } else if (i == KH_BTN_SLIDE) {
            /* two marks of tyres, turning */
            for (int m = -1; m <= 1; m += 2)
                for (int k = 0; k < 3; k++) {
                    float k0 = (float)k * 0.3333f, k1 = k0 + 0.26f, x0 = x + (float)m * q * 0.24f;
                    float xa = x0 + (k0 * k0 - 0.4f) * q * 0.5f, xb = x0 + (k1 * k1 - 0.4f) * q * 0.5f;
                    float ya = y + (0.5f - k0) * q, yb = y + (0.5f - k1) * q, h = q * 0.09f;
                    tri2(out, W, Y0, Y1, xa - h, ya, xa + h, ya, xb + h, yb, 0xFFFF, 30);
                    tri2(out, W, Y0, Y1, xa - h, ya, xb + h, yb, xb - h, yb, 0xFFFF, 30);
                }
        } else if (i == KH_BTN_BRAKE) {
            float h = q * 0.40f;
            tri2(out, W, Y0, Y1, x - h, y - h * 0.6f, x + h, y - h * 0.6f, x, y + h * 0.8f, 0xFFFF, 30);
        } else {
            rect(out, W, Y0, Y1, (int)x - 6, (int)y - 7, 4, 14, 0xFFFF, 32);
            rect(out, W, Y0, Y1, (int)x + 2, (int)y - 7, 4, 14, 0xFFFF, 32);
        }
    }
    if (!s->hint) return;
    static const int WD[3] = { KTT_W_SLIDE, KTT_W_THROW, KTT_W_BRAKE };
    for (int i = 0; i < 3; i++) {
        if (L->br[i] <= 0 || (i == KH_BTN_THROW && s->v.trial)) continue;
        const ktt_mask_t *m = &t->word[KTT_S][WD[i]];
        int x = (int)L->bx[i], y = (int)(L->by[i] - L->br[i]) - 3 - m->h;
        if (x + m->w / 2 > W - 8) x = W - 8 - m->w / 2;
        if (x - m->w / 2 < 8) x = 8 + m->w / 2;
        ktt_draw(out, W, Y0, Y1, m, x, y, 0xFFFF, KTT_CENTER);
    }
    if (L->stick) ktt_draw(out, W, Y0, Y1, &t->word[KTT_S][KTT_W_STEER], (int)L->sx, (int)(L->sy - L->sr) - 3 - t->word[KTT_S][KTT_W_STEER].h, 0xFFFF, KTT_CENTER);
}

void kth_draw(const kth_layout_t *L, const kth_state_t *s, const ktt_set_t *t, uint16_t *strip, int y0, int y1)
{
    if (!t->ok) return;
    /* the shapes count from the top of the screen */
    uint16_t *out = strip - y0 * KH_W;
    instruments(s, t, out, y0, y1);
    if (!s->v.board) controls(L, s, t, out, y0, y1);
}
