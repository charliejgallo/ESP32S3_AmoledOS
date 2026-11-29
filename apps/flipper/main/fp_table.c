/*
 * FLIPPER - the table (see fp_table.h)
 *
 * Every number here is a screen pixel of the table (368 x 720). The layout
 * was checked with the harness (tools/fp_harness.c): no gap under a ball's
 * width between two things, no flat top facing up the table, and the
 * inlane guides end on the flippers' pivots.
 */
#include "fp_table.h"

#include <math.h>
#include <string.h>

#define PI_F 3.14159265f

/* the palette: neon on near-black */
#define C_CAB    0x18D8FF       /* cabinet walls, the arch           */
#define C_GUIDE  0x9D5CFF       /* lane guides, orbit walls          */
#define C_SLING  0xFF3D9A       /* slingshots' rubber                */
#define C_POST   0xFFFFFF
#define C_DROP   0x3DFF8E
#define C_BUMP0  0xFFC21A
#define C_BUMP1  0xFF4FD8
#define C_BUMP2  0x22E5FF
#define C_RAMP   0xFF8A1E

static void seg(fp_table_t *t, float x0, float y0, float x1, float y1, int mat, int obj, int vis, uint32_t col)
{
    if (t->nseg >= FP_MAX_SEG) return;
    fp_seg_t *s = &t->seg[t->nseg++];
    s->x0 = x0;
    s->y0 = y0;
    s->x1 = x1;
    s->y1 = y1;
    float dx = x1 - x0, dy = y1 - y0;
    float l = sqrtf(dx * dx + dy * dy);
    if (l < 1e-3f) l = 1e-3f;
    s->dx = dx / l;
    s->dy = dy / l;
    s->len = l;
    s->mat = (uint8_t)mat;
    s->obj = (int8_t)obj;
    s->vis = (uint8_t)vis;
    s->oneway = 0;
    s->col = col;
}

static void poly(fp_table_t *t, const float *p, int n, int mat, int vis, uint32_t col)
{
    for (int i = 0; i + 1 < n; i++) seg(t, p[2 * i], p[2 * i + 1], p[2 * i + 2], p[2 * i + 3], mat, -1, vis, col);
}

static void circ(fp_table_t *t, float x, float y, float r, int mat, int obj, int vis, uint32_t col)
{
    if (t->ncirc >= FP_MAX_CIRC) return;
    fp_circ_t *c = &t->circ[t->ncirc++];
    c->x = x;
    c->y = y;
    c->r = r;
    c->mat = (uint8_t)mat;
    c->obj = (int8_t)obj;
    c->vis = (uint8_t)vis;
    c->col = col;
}

/* a short guide: a segment with a post on each end */
static void guide(fp_table_t *t, float x0, float y0, float x1, float y1, uint32_t col)
{
    seg(t, x0, y0, x1, y1, MAT_POST, -1, VS_RAIL, col);
    circ(t, x0, y0, 3.0f, MAT_POST, -1, 0, col);
    circ(t, x1, y1, 3.0f, MAT_POST, -1, 0, col);
}

static void lamp(fp_table_t *t, int i, float x, float y, int shape, int size, float ang, uint32_t col)
{
    fp_lamp_t *l = &t->lamp[i];
    l->x = x;
    l->y = y;
    l->shape = (uint8_t)shape;
    l->size = (uint8_t)size;
    l->ang = ang;
    l->col = col;
}

static void trig(fp_table_t *t, int i, float x0, float x1, float y)
{
    t->trig[i].x0 = x0;
    t->trig[i].x1 = x1;
    t->trig[i].y = y;
}

static void sling(fp_table_t *t, float ax, float ay, float bx, float by, float cx, float cy, int obj)
{
    /* a -> b the inner side (plain rubber), b -> c the bottom, a -> c the
     * kicking face */
    seg(t, ax, ay, bx, by, MAT_RUBBER, -1, VS_RAIL, C_GUIDE);
    seg(t, bx, by, cx, cy, MAT_RUBBER, -1, VS_RAIL, C_GUIDE);
    seg(t, ax, ay, cx, cy, MAT_RUBBER, obj, VS_RUBBER, C_SLING);
    circ(t, ax, ay, 4.0f, MAT_RUBBER, -1, 1, C_POST);
    circ(t, bx, by, 4.0f, MAT_RUBBER, -1, 1, C_POST);
    circ(t, cx, cy, 4.0f, MAT_RUBBER, -1, 1, C_POST);
}

static void ramp_add(fp_ramp_t *r, float x, float y, float h)
{
    if (r->n >= FP_RAMP_PTS) return;
    int i = r->n++;
    r->x[i] = x;
    r->y[i] = y;
    r->h[i] = h;
    if (i == 0) {
        r->s[0] = 0;
    } else {
        float dx = x - r->x[i - 1], dy = y - r->y[i - 1];
        r->s[i] = r->s[i - 1] + sqrtf(dx * dx + dy * dy);
    }
    r->total = r->s[i];
}

void fp_table_build(fp_table_t *t)
{
    memset(t, 0, sizeof(*t));
    t->grav = 900.0f;
    t->plunger_x = 350.0f;
    t->plunger_y = 689.0f;
    t->saucer_x = 177.0f;
    t->saucer_y = 292.0f;
    t->bump_r = 17.0f;

    /* ---- the cabinet: the arch over the top and the side walls ---- */
    {
        const float cx = 185.0f, cy = 185.0f, r = 177.0f;
        const int n = 30;
        float px = cx + r, py = cy;
        for (int i = 1; i <= n; i++) {
            float a = PI_F * (float)i / (float)n;
            float x = cx + r * cosf(a), y = cy - r * sinf(a);
            seg(t, px, py, x, y, MAT_METAL, -1, VS_RAIL, C_CAB);
            px = x;
            py = y;
        }
    }
    seg(t, 8, 185, 8, 730, MAT_METAL, -1, VS_RAIL, C_CAB);        /* left wall          */
    seg(t, 362, 185, 362, 730, MAT_METAL, -1, VS_RAIL, C_CAB);    /* right wall         */
    seg(t, 338, 214, 338, 730, MAT_METAL, -1, VS_RAIL, C_CAB);    /* lane separator     */
    circ(t, 338, 214, 2.5f, MAT_METAL, -1, 0, C_CAB);
    /* the plunger's head: the ball rests on it */
    seg(t, 339, 697, 361, 697, MAT_METAL, -1, VS_NONE, C_CAB);
    /* the flap at the top of the lane: lets the ball out, not back in.
     * Sloped, so a ball coming round the arch rolls off it into the right
     * orbit instead of resting on it. */
    seg(t, 362, 190, 338, 214, MAT_METAL, OB_GATE, VS_RAIL, C_GUIDE);
    t->seg[t->nseg - 1].oneway = 1;

    /* ---- the orbits ---- */
    guide(t, 46, 228, 46, 300, C_GUIDE);                           /* left orbit's wall  */
    seg(t, 8, 300, 42, 342, MAT_WALL, -1, VS_RAIL, C_GUIDE);       /* ... its deflector  */
    circ(t, 42, 342, 3.0f, MAT_WALL, -1, 0, C_GUIDE);
    guide(t, 300, 228, 300, 330, C_GUIDE);                         /* right orbit's wall */
    seg(t, 338, 330, 304, 372, MAT_WALL, -1, VS_RAIL, C_GUIDE);    /* ... its deflector  */
    circ(t, 304, 372, 3.0f, MAT_WALL, -1, 0, C_GUIDE);

    /* ---- the ramp's mouth: a pocket only the mouth opens onto, with a
     * roof that sheds whatever lands on it to the left ---- */
    seg(t, 258, 340, 258, 300, MAT_WALL, -1, VS_RAIL, C_RAMP);
    seg(t, 258, 300, 300, 262, MAT_WALL, -1, VS_RAIL, C_RAMP);
    circ(t, 258, 340, 3.0f, MAT_POST, -1, 1, C_RAMP);

    /* ---- the top lanes ---- */
    for (int i = 0; i < 4; i++) guide(t, 112.0f + 40.0f * (float)i, 88, 112.0f + 40.0f * (float)i, 124, C_GUIDE);

    /* ---- the pop bumpers ---- */
    circ(t, 140, 180, t->bump_r, MAT_RUBBER, OB_BUMP0, 2, C_BUMP0);
    circ(t, 214, 180, t->bump_r, MAT_RUBBER, OB_BUMP1, 2, C_BUMP1);
    circ(t, 177, 232, t->bump_r, MAT_RUBBER, OB_BUMP2, 2, C_BUMP2);

    /* ---- the drop targets: a bank of three facing the right flipper ---- */
    {
        const float ax = 74, ay = 314, bx = 128, by = 294;
        float dx = bx - ax, dy = by - ay;
        float l = sqrtf(dx * dx + dy * dy);
        float ux = dx / l, uy = dy / l;
        float nx = -uy, ny = ux;            /* facing down the table */
        if (ny < 0) { nx = -nx; ny = -ny; }
        const float tl = (l - 5.0f) / 3.0f;
        for (int i = 0; i < 3; i++) {
            float s0 = (tl + 2.5f) * (float)i, s1 = s0 + tl;
            t->drop_seg[i] = t->nseg;
            seg(t, ax + ux * s0, ay + uy * s0, ax + ux * s1, ay + uy * s1, MAT_PLASTIC, OB_DROP0 + i, VS_DROP, C_DROP);
            float mx = ax + ux * (s0 + s1) * 0.5f, my = ay + uy * (s0 + s1) * 0.5f;
            lamp(t, LA_DROP0 + i, mx + nx * 15.0f, my + ny * 15.0f, LS_DOT, 4, 0, C_DROP);
        }
        /* the backing wall right behind the bank, and its ends */
        const float back = 9.0f;
        float bax = ax - nx * back, bay = ay - ny * back, bbx = bx - nx * back, bby = by - ny * back;
        seg(t, bax, bay, bbx, bby, MAT_WALL, -1, VS_RAIL, C_GUIDE);
        seg(t, ax, ay, bax, bay, MAT_WALL, -1, VS_RAIL, C_GUIDE);
        seg(t, bx, by, bbx, bby, MAT_WALL, -1, VS_RAIL, C_GUIDE);
        circ(t, ax, ay, 3.5f, MAT_POST, -1, 1, C_POST);
        circ(t, bx, by, 3.5f, MAT_POST, -1, 1, C_POST);
    }

    /* ---- the lower table: slingshots, inlane guides, outlanes ---- */
    sling(t, 66, 505, 66, 575, 102, 598, OB_SLING_L);
    sling(t, 280, 505, 280, 575, 244, 598, OB_SLING_R);
    {
        /* each guide ends tangent to the top of its flipper's pivot, or a
         * ball rolling down it stops in the notch */
        const float gl[] = { 34, 505, 34, 590, 117.2f, 629.2f };
        const float gr[] = { 312, 505, 312, 590, 228.8f, 629.2f };
        poly(t, gl, 3, MAT_WALL, VS_RAIL, C_GUIDE);
        poly(t, gr, 3, MAT_WALL, VS_RAIL, C_GUIDE);
        circ(t, 34, 505, 3.5f, MAT_POST, -1, 1, C_POST);
        circ(t, 312, 505, 3.5f, MAT_POST, -1, 1, C_POST);
    }

    /* ---- the flippers ---- */
    t->flip[0] = (fp_flipdef_t){ 114, 636, 52, 7.5f, 4.5f, 0.52f, -0.50f };
    t->flip[1] = (fp_flipdef_t){ 232, 636, 52, 7.5f, 4.5f, PI_F - 0.52f, PI_F + 0.50f };

    /* ---- the ramp: up from the mouth, over the top lanes, down the left
     * and into the left inlane. h is how high above the playfield. ---- */
    {
        fp_ramp_t *r = &t->ramp;
        ramp_add(r, 279, 330, 0);
        ramp_add(r, 279, 300, 8);
        ramp_add(r, 279, 260, 20);
        ramp_add(r, 279, 220, 32);
        ramp_add(r, 279, 180, 40);
        ramp_add(r, 277, 140, 44);
        ramp_add(r, 270, 108, 46);
        ramp_add(r, 255, 82, 46);
        ramp_add(r, 232, 64, 46);
        ramp_add(r, 205, 54, 46);
        ramp_add(r, 175, 51, 46);
        ramp_add(r, 145, 53, 46);
        ramp_add(r, 115, 60, 46);
        ramp_add(r, 88, 74, 45);
        ramp_add(r, 66, 96, 44);
        ramp_add(r, 50, 126, 42);
        ramp_add(r, 42, 162, 40);
        ramp_add(r, 39, 210, 36);
        ramp_add(r, 39, 270, 30);
        ramp_add(r, 40, 330, 24);
        ramp_add(r, 43, 390, 16);
        ramp_add(r, 47, 440, 8);
        ramp_add(r, 49, 472, 0);
        r->exit_speed = 330.0f;
    }

    /* ---- triggers ---- */
    trig(t, TR_TOP0, 112, 152, 108);
    trig(t, TR_TOP1, 152, 192, 108);
    trig(t, TR_TOP2, 192, 232, 108);
    trig(t, TR_OUTL, 8, 34, 548);
    trig(t, TR_INL, 34, 66, 548);
    trig(t, TR_INR, 280, 312, 548);
    trig(t, TR_OUTR, 312, 338, 548);
    trig(t, TR_ORBIT_L, 8, 46, 262);
    trig(t, TR_ORBIT_R, 300, 338, 272);
    trig(t, TR_KICKBACK, 8, 34, 662);
    trig(t, TR_RAMP, 260, 298, 330);
    trig(t, TR_LANE, 338, 362, 230);

    /* ---- lamps ---- */
    lamp(t, LA_TOP0, 132, 106, LS_RING, 6, 0, 0xFFE14A);
    lamp(t, LA_TOP1, 172, 106, LS_RING, 6, 0, 0xFFE14A);
    lamp(t, LA_TOP2, 212, 106, LS_RING, 6, 0, 0xFFE14A);
    lamp(t, LA_OUTL, 21, 562, LS_DOT, 5, 0, 0xFF5050);
    lamp(t, LA_INL, 50, 562, LS_DOT, 5, 0, 0x50FFB0);
    lamp(t, LA_INR, 296, 562, LS_DOT, 5, 0, 0x50FFB0);
    lamp(t, LA_OUTR, 325, 562, LS_DOT, 5, 0, 0xFF5050);
    lamp(t, LA_KICK, 21, 620, LS_ARROW, 7, -PI_F / 2, 0xFFB020);
    lamp(t, LA_LOCK, 177, 322, LS_ARROW, 8, -PI_F / 2, 0x3DA0FF);
    lamp(t, LA_EXTRA, 177, 345, LS_RING, 6, 0, 0xFF7A2E);
    lamp(t, LA_RAMP, 279, 362, LS_ARROW, 9, -PI_F / 2, C_RAMP);
    lamp(t, LA_JACKPOT, 279, 388, LS_DOT, 6, 0, 0xFF2BD6);
    lamp(t, LA_ORBIT_L, 27, 274, LS_ARROW, 7, -PI_F / 2, 0x9D5CFF);
    lamp(t, LA_ORBIT_R, 319, 296, LS_ARROW, 7, -PI_F / 2, 0x9D5CFF);
    lamp(t, LA_X2, 128, 470, LS_DIGIT, 9, 0, 0x22E5FF);
    lamp(t, LA_X3, 158, 470, LS_DIGIT, 9, 0, 0x22E5FF);
    lamp(t, LA_X4, 188, 470, LS_DIGIT, 9, 0, 0x22E5FF);
    lamp(t, LA_X5, 218, 470, LS_DIGIT, 9, 0, 0x22E5FF);
    t->lamp[LA_X2].digit = 2;
    t->lamp[LA_X3].digit = 3;
    t->lamp[LA_X4].digit = 4;
    t->lamp[LA_X5].digit = 5;
    lamp(t, LA_SAVE, 173, 700, LS_RING, 7, 0, 0xFFFFFF);
}
