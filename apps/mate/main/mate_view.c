/*
 * MATE EN DOS - the board on the screen. See mate_view.h.
 */
#include "mate_view.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef AOS_SIM
#include "esp_heap_caps.h"
#endif

void *mate_alloc(size_t n)
{
#ifndef AOS_SIM
    void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (p) return p;
#endif
    return malloc(n);
}

void mate_free(void *p)
{
    free(p);
}

static inline float fmin_(float a, float b) { return a < b ? a : b; }
static inline float fmax_(float a, float b) { return a > b ? a : b; }
static inline float clamp01(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }

/* -------------------------------------------------------------------------- */
/* Colours                                                                     */

#define C_LIGHT     0xF0D9B5
#define C_DARK      0xB58863
#define C_LAST      0x9BC700
#define C_SEL       0x14551E
#define C_HINT      0x3D8EEB
#define C_BAD       0xE0302A

static inline uint16_t rgb565(uint32_t c)
{
    return (uint16_t)(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F));
}

static inline uint32_t mix(uint32_t a, uint32_t b, int t)      /* t 0..256 toward b */
{
    int r = (int)((a >> 16) & 255), g = (int)((a >> 8) & 255), bl = (int)(a & 255);
    r += (((int)((b >> 16) & 255) - r) * t) >> 8;
    g += (((int)((b >> 8) & 255) - g) * t) >> 8;
    bl += (((int)(b & 255) - bl) * t) >> 8;
    return (uint32_t)(r << 16 | g << 8 | bl);
}

static inline uint16_t blend565(uint16_t d, uint16_t s, int a)  /* a 0..255 */
{
    if (a >= 255) return s;
    if (a <= 0) return d;
    int dr = d >> 11, dg = (d >> 5) & 63, db = d & 31;
    int sr = s >> 11, sg = (s >> 5) & 63, sb = s & 31;
    dr += ((sr - dr) * a + 128) >> 8;
    dg += ((sg - dg) * a + 128) >> 8;
    db += ((sb - db) * a + 128) >> 8;
    return (uint16_t)(dr << 11 | dg << 5 | db);
}

/* -------------------------------------------------------------------------- */
/* The pieces, as distance fields in a unit square (y down)                    */

enum { PR_END = 0, PR_CIRCLE, PR_BOX, PR_POLY, PR_SUBBOX };

typedef struct {
    uint8_t      kind;
    float        a, b, c, d, e;     /* circle: cx cy r; box: cx cy hx hy radius */
    const float *pts;               /* poly: x, y pairs */
    int          n;
} prim_t;

typedef struct {
    float x0, y0, x1, y1, w;        /* an inner line, half width w (x0 == x1, y0 == y1: a dot) */
} line_t;

typedef struct {
    const prim_t *body;
    const line_t *lines;
    int           nlines;
} piece_t;

static const float PAWN_BODY[] = { 0.40f, 0.43f, 0.60f, 0.43f, 0.69f, 0.80f, 0.31f, 0.80f };
static const prim_t PAWN[] = {
    { PR_CIRCLE, 0.50f, 0.285f, 0.125f, 0, 0, 0, 0 },
    { PR_BOX, 0.50f, 0.445f, 0.145f, 0.035f, 0.03f, 0, 0 },
    { PR_POLY, 0, 0, 0, 0, 0, PAWN_BODY, 4 },
    { PR_BOX, 0.50f, 0.845f, 0.26f, 0.06f, 0.03f, 0, 0 },
    { PR_END, 0, 0, 0, 0, 0, 0, 0 },
};
static const line_t PAWN_L[] = {
    { 0.30f, 0.785f, 0.70f, 0.785f, 0.018f },
};

static const float ROOK_BODY[] = { 0.34f, 0.30f, 0.66f, 0.30f, 0.69f, 0.79f, 0.31f, 0.79f };
static const prim_t ROOK[] = {
    { PR_BOX, 0.50f, 0.235f, 0.235f, 0.095f, 0.015f, 0, 0 },
    { PR_SUBBOX, 0.385f, 0.165f, 0.04f, 0.055f, 0.0f, 0, 0 },
    { PR_SUBBOX, 0.615f, 0.165f, 0.04f, 0.055f, 0.0f, 0, 0 },
    { PR_POLY, 0, 0, 0, 0, 0, ROOK_BODY, 4 },
    { PR_BOX, 0.50f, 0.85f, 0.29f, 0.06f, 0.025f, 0, 0 },
    { PR_END, 0, 0, 0, 0, 0, 0, 0 },
};
static const line_t ROOK_L[] = {
    { 0.31f, 0.345f, 0.69f, 0.345f, 0.018f },
    { 0.27f, 0.79f, 0.73f, 0.79f, 0.018f },
};

static const float KNIGHT_BODY[] = {
    0.27f, 0.82f, 0.29f, 0.66f, 0.37f, 0.55f, 0.45f, 0.47f, 0.35f, 0.50f, 0.24f, 0.555f,
    0.155f, 0.50f, 0.15f, 0.42f, 0.27f, 0.30f, 0.35f, 0.20f, 0.39f, 0.085f, 0.46f, 0.175f,
    0.57f, 0.165f, 0.71f, 0.265f, 0.79f, 0.45f, 0.80f, 0.63f, 0.77f, 0.82f,
};
static const prim_t KNIGHT[] = {
    { PR_POLY, 0, 0, 0, 0, 0, KNIGHT_BODY, 17 },
    { PR_BOX, 0.50f, 0.85f, 0.29f, 0.06f, 0.025f, 0, 0 },
    { PR_END, 0, 0, 0, 0, 0, 0, 0 },
};
static const line_t KNIGHT_L[] = {
    { 0.355f, 0.305f, 0.355f, 0.305f, 0.032f },     /* the eye */
    { 0.205f, 0.465f, 0.205f, 0.465f, 0.02f },      /* the nostril */
    { 0.25f, 0.79f, 0.75f, 0.79f, 0.018f },
};

static const float BISHOP_TIP[] = { 0.352f, 0.37f, 0.50f, 0.17f, 0.648f, 0.37f };
static const float BISHOP_STEM[] = { 0.42f, 0.58f, 0.58f, 0.58f, 0.665f, 0.80f, 0.335f, 0.80f };
static const prim_t BISHOP[] = {
    { PR_CIRCLE, 0.50f, 0.125f, 0.058f, 0, 0, 0, 0 },
    { PR_CIRCLE, 0.50f, 0.425f, 0.162f, 0, 0, 0, 0 },
    { PR_POLY, 0, 0, 0, 0, 0, BISHOP_TIP, 3 },
    { PR_BOX, 0.50f, 0.615f, 0.175f, 0.037f, 0.03f, 0, 0 },
    { PR_POLY, 0, 0, 0, 0, 0, BISHOP_STEM, 4 },
    { PR_BOX, 0.50f, 0.85f, 0.29f, 0.06f, 0.025f, 0, 0 },
    { PR_END, 0, 0, 0, 0, 0, 0, 0 },
};
static const line_t BISHOP_L[] = {
    { 0.455f, 0.44f, 0.56f, 0.315f, 0.022f },       /* the slit */
    { 0.33f, 0.578f, 0.67f, 0.578f, 0.016f },
    { 0.27f, 0.79f, 0.73f, 0.79f, 0.018f },
};

static const float QUEEN_CROWN[] = {
    0.29f, 0.70f, 0.16f, 0.30f, 0.31f, 0.48f, 0.33f, 0.22f, 0.42f, 0.45f, 0.50f, 0.17f,
    0.58f, 0.45f, 0.67f, 0.22f, 0.69f, 0.48f, 0.84f, 0.30f, 0.71f, 0.70f,
};
static const prim_t QUEEN[] = {
    { PR_POLY, 0, 0, 0, 0, 0, QUEEN_CROWN, 11 },
    { PR_CIRCLE, 0.155f, 0.28f, 0.052f, 0, 0, 0, 0 },
    { PR_CIRCLE, 0.33f, 0.195f, 0.052f, 0, 0, 0, 0 },
    { PR_CIRCLE, 0.50f, 0.145f, 0.055f, 0, 0, 0, 0 },
    { PR_CIRCLE, 0.67f, 0.195f, 0.052f, 0, 0, 0, 0 },
    { PR_CIRCLE, 0.845f, 0.28f, 0.052f, 0, 0, 0, 0 },
    { PR_BOX, 0.50f, 0.735f, 0.235f, 0.05f, 0.02f, 0, 0 },
    { PR_BOX, 0.50f, 0.85f, 0.29f, 0.06f, 0.025f, 0, 0 },
    { PR_END, 0, 0, 0, 0, 0, 0, 0 },
};
static const line_t QUEEN_L[] = {
    { 0.29f, 0.685f, 0.71f, 0.685f, 0.016f },
    { 0.27f, 0.79f, 0.73f, 0.79f, 0.018f },
};

static const float KING_BODY[] = { 0.25f, 0.46f, 0.75f, 0.46f, 0.70f, 0.72f, 0.30f, 0.72f };
static const prim_t KING[] = {
    { PR_BOX, 0.50f, 0.17f, 0.037f, 0.115f, 0.01f, 0, 0 },
    { PR_BOX, 0.50f, 0.145f, 0.105f, 0.037f, 0.01f, 0, 0 },
    { PR_BOX, 0.50f, 0.33f, 0.06f, 0.07f, 0.02f, 0, 0 },
    { PR_CIRCLE, 0.365f, 0.45f, 0.14f, 0, 0, 0, 0 },
    { PR_CIRCLE, 0.635f, 0.45f, 0.14f, 0, 0, 0, 0 },
    { PR_POLY, 0, 0, 0, 0, 0, KING_BODY, 4 },
    { PR_BOX, 0.50f, 0.755f, 0.235f, 0.045f, 0.02f, 0, 0 },
    { PR_BOX, 0.50f, 0.855f, 0.29f, 0.055f, 0.025f, 0, 0 },
    { PR_END, 0, 0, 0, 0, 0, 0, 0 },
};
static const line_t KING_L[] = {
    { 0.50f, 0.36f, 0.50f, 0.62f, 0.017f },
    { 0.29f, 0.708f, 0.71f, 0.708f, 0.016f },
    { 0.27f, 0.80f, 0.73f, 0.80f, 0.018f },
};

#define NL(a) ((int)(sizeof a / sizeof a[0]))
static const piece_t PIECES[7] = {
    { 0, 0, 0 },
    { PAWN, PAWN_L, NL(PAWN_L) },
    { KNIGHT, KNIGHT_L, NL(KNIGHT_L) },
    { BISHOP, BISHOP_L, NL(BISHOP_L) },
    { ROOK, ROOK_L, NL(ROOK_L) },
    { QUEEN, QUEEN_L, NL(QUEEN_L) },
    { KING, KING_L, NL(KING_L) },
};

static float sd_box(float x, float y, const prim_t *p)
{
    float qx = fabsf(x - p->a) - p->c + p->e, qy = fabsf(y - p->b) - p->d + p->e;
    float ox = fmax_(qx, 0), oy = fmax_(qy, 0);
    return sqrtf(ox * ox + oy * oy) + fmin_(fmax_(qx, qy), 0) - p->e;
}

static float sd_poly(float x, float y, const float *v, int n)
{
    float d = (x - v[0]) * (x - v[0]) + (y - v[1]) * (y - v[1]);
    float s = 1;
    for (int i = 0, j = n - 1; i < n; j = i, i++) {
        float ex = v[2 * j] - v[2 * i], ey = v[2 * j + 1] - v[2 * i + 1];
        float wx = x - v[2 * i], wy = y - v[2 * i + 1];
        float t = clamp01((wx * ex + wy * ey) / (ex * ex + ey * ey));
        float bx = wx - ex * t, by = wy - ey * t;
        d = fmin_(d, bx * bx + by * by);
        bool c1 = y >= v[2 * i + 1], c2 = y < v[2 * j + 1], c3 = ex * wy > ey * wx;
        if ((c1 && c2 && c3) || (!c1 && !c2 && !c3)) s = -s;
    }
    return s * sqrtf(d);
}

static float sd_piece(const prim_t *pr, float x, float y)
{
    float d = 1e9f;
    for (; pr->kind != PR_END; pr++) {
        switch (pr->kind) {
        case PR_CIRCLE: {
            float dx = x - pr->a, dy = y - pr->b;
            d = fmin_(d, sqrtf(dx * dx + dy * dy) - pr->c);
            break;
        }
        case PR_BOX:    d = fmin_(d, sd_box(x, y, pr)); break;
        case PR_SUBBOX: d = fmax_(d, -sd_box(x, y, pr)); break;
        case PR_POLY:   d = fmin_(d, sd_poly(x, y, pr->pts, pr->n)); break;
        }
    }
    return d;
}

static float sd_lines(const line_t *l, int n, float x, float y)
{
    float d = 1e9f;
    for (int i = 0; i < n; i++, l++) {
        float ex = l->x1 - l->x0, ey = l->y1 - l->y0, wx = x - l->x0, wy = y - l->y0;
        float ee = ex * ex + ey * ey;
        float t = ee > 0 ? clamp01((wx * ex + wy * ey) / ee) : 0;
        float bx = wx - ex * t, by = wy - ey * t;
        d = fmin_(d, sqrtf(bx * bx + by * by) - l->w);
    }
    return d;
}

static bool spr_alloc(mate_spr_t *s, int w, int h)
{
    size_t bytes = (size_t)w * h * 3;
    s->data = mate_alloc(bytes);
    if (!s->data) return false;
    memset(s->data, 0, bytes);
    s->w = w;
    s->h = h;
    memset(&s->dsc, 0, sizeof s->dsc);
    s->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    s->dsc.header.cf = LV_COLOR_FORMAT_RGB565A8;
    s->dsc.header.w = (uint32_t)w;
    s->dsc.header.h = (uint32_t)h;
    s->dsc.header.stride = (uint32_t)w * 2;
    s->dsc.data = s->data;
    s->dsc.data_size = (uint32_t)bytes;
    return true;
}

/* one piece into its sprite: the fill shaded top to bottom, an outline of
 * ~1.7 px, the inner lines; anti-aliased by the distance itself */
static void paint_piece(mate_spr_t *s, int type, int black)
{
    const piece_t *pc = &PIECES[type];
    int S = s->w;
    const float k = 0.93f;                  /* the shapes a little larger than their unit square */
    float px = k / (float)S;
    float ow = 0.043f;
    uint32_t top = black ? 0x5A5A62 : 0xFFFFFF, bot = black ? 0x1E1E22 : 0xDCD3C2;
    uint32_t edge = black ? 0x0A0A0A : 0x1A1A1A, inner = black ? 0xC8C8C8 : 0x2A2A2A;
    uint16_t *rgb = (uint16_t *)s->data;
    uint8_t *alpha = s->data + (size_t)S * S * 2;
    for (int y = 0; y < S; y++) {
        float v = 0.5f + (((float)y + 0.5f) / (float)S - 0.5f) * k;
        uint32_t fill = mix(top, bot, (int)(clamp01((v - 0.1f) / 0.8f) * 256));
        for (int x = 0; x < S; x++) {
            float u = 0.5f + (((float)x + 0.5f) / (float)S - 0.5f) * k;
            float d = sd_piece(pc->body, u, v);
            float a = clamp01(0.5f - d / px);
            if (a <= 0) continue;
            float fw = clamp01(0.5f - (d + ow) / px);
            uint32_t c = mix(edge, fill, (int)(fw * 256));
            if (pc->nlines) {
                float dl = sd_lines(pc->lines, pc->nlines, u, v);
                float lw = clamp01(0.5f - dl / px) * fw;
                c = mix(c, inner, (int)(lw * 256));
            }
            rgb[y * S + x] = rgb565(c);
            alpha[y * S + x] = (uint8_t)(a * 255.0f + 0.5f);
        }
    }
}

/* -------------------------------------------------------------------------- */
/* The coordinates: a 5x7 font of a-h and 1-8                                  */

static const uint8_t GLYPH[16][7] = {
    { 0x00, 0x00, 0x0E, 0x01, 0x0F, 0x11, 0x0F },   /* a */
    { 0x10, 0x10, 0x1E, 0x11, 0x11, 0x11, 0x1E },   /* b */
    { 0x00, 0x00, 0x0E, 0x10, 0x10, 0x10, 0x0E },   /* c */
    { 0x01, 0x01, 0x0F, 0x11, 0x11, 0x11, 0x0F },   /* d */
    { 0x00, 0x00, 0x0E, 0x11, 0x1F, 0x10, 0x0E },   /* e */
    { 0x06, 0x08, 0x08, 0x1C, 0x08, 0x08, 0x08 },   /* f */
    { 0x00, 0x0F, 0x11, 0x11, 0x0F, 0x01, 0x0E },   /* g */
    { 0x10, 0x10, 0x1E, 0x11, 0x11, 0x11, 0x11 },   /* h */
    { 0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E },   /* 1 */
    { 0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F },   /* 2 */
    { 0x1E, 0x01, 0x01, 0x0E, 0x01, 0x01, 0x1E },   /* 3 */
    { 0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02 },   /* 4 */
    { 0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E },   /* 5 */
    { 0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E },   /* 6 */
    { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08 },   /* 7 */
    { 0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E },   /* 8 */
};

static void glyph(uint16_t *fb, int x0, int y0, int g, uint16_t col)
{
    for (int r = 0; r < 7; r++) {
        for (int c = 0; c < 5; c++) {
            if (GLYPH[g][r] & (0x10 >> c)) {
                fb[(y0 + r) * MATE_BW + x0 + c] = col;
            }
        }
    }
}

/* -------------------------------------------------------------------------- */
/* The view                                                                    */

bool mate_view_init(mate_view_t *v)
{
    memset(v, 0, sizeof *v);
    v->fb = mate_alloc((size_t)MATE_BW * MATE_BW * 2);
    if (!v->fb) return false;
    for (int b = 0; b < 2; b++) {
        for (int t = MATE_P; t <= MATE_K; t++) {
            if (!spr_alloc(&v->spr[b][t], MATE_SPR, MATE_SPR)) return false;
            paint_piece(&v->spr[b][t], t, b);
        }
    }
    v->last_from = v->last_to = v->sel = v->hint_from = v->hint_to = v->bad_from = v->bad_to = v->check = -1;
    v->anim[0].lx = v->anim[1].lx = -1;
    v->ready = true;
    mate_view_dirty_all(v);
    return true;
}

void mate_view_free(mate_view_t *v)
{
    for (int b = 0; b < 2; b++) {
        for (int t = 0; t < 7; t++) {
            if (v->spr[b][t].data) mate_free(v->spr[b][t].data);
            v->spr[b][t].data = NULL;
        }
    }
    if (v->fb) mate_free(v->fb);
    v->fb = NULL;
    v->ready = false;
}

const lv_image_dsc_t *mate_view_piece(const mate_view_t *v, uint8_t piece)
{
    int t = MATE_TYPE(piece);
    if (!v->ready || t < MATE_P || t > MATE_K) return NULL;
    return &v->spr[MATE_SIDE(piece)][t].dsc;
}

static void cell_xy(const mate_view_t *v, int sq, int *x, int *y)
{
    int f = sq & 7, r = sq >> 3;
    if (v->flip) {
        f = 7 - f;
        r = 7 - r;
    }
    *x = f * MATE_CELL;
    *y = (7 - r) * MATE_CELL;
}

int mate_view_hit(const mate_view_t *v, int x, int y)
{
    if (x < 0 || y < 0 || x >= MATE_BW || y >= MATE_BW) return -1;
    int f = x / MATE_CELL, r = 7 - y / MATE_CELL;
    if (v->flip) {
        f = 7 - f;
        r = 7 - r;
    }
    return r * 8 + f;
}

void mate_view_mark(mate_view_t *v, int sq)
{
    if (sq >= 0 && sq < 64) v->dirty[sq] = 1;
}

void mate_view_dirty_all(mate_view_t *v)
{
    memset(v->dirty, 1, sizeof v->dirty);
}

void mate_view_clear_marks(mate_view_t *v)
{
    int8_t *m[] = { &v->sel, &v->hint_from, &v->hint_to, &v->bad_from, &v->bad_to };
    for (size_t i = 0; i < sizeof m / sizeof m[0]; i++) {
        mate_view_mark(v, *m[i]);
        *m[i] = -1;
    }
    for (int s = 0; s < 64; s++) {
        if (v->target[s]) {
            v->target[s] = 0;
            v->dirty[s] = 1;
        }
    }
}

static void set_check(mate_view_t *v)
{
    mate_view_mark(v, v->check);
    v->check = mate_in_check(&v->pos) ? (int8_t)v->pos.king[v->pos.side] : -1;
    mate_view_mark(v, v->check);
}

void mate_view_set(mate_view_t *v, const mate_pos_t *p)
{
    v->pos = *p;
    v->last_from = v->last_to = -1;
    mate_view_clear_marks(v);
    memset(v->hidden, 0, sizeof v->hidden);
    v->anim[0].active = v->anim[1].active = false;
    set_check(v);
    mate_view_dirty_all(v);
}

void mate_view_select(mate_view_t *v, int sq, const mate_move_t *legal, int n)
{
    mate_view_mark(v, v->sel);
    for (int s = 0; s < 64; s++) {
        if (v->target[s]) {
            v->target[s] = 0;
            v->dirty[s] = 1;
        }
    }
    v->sel = (int8_t)sq;
    mate_view_mark(v, sq);
    if (sq < 0) return;
    for (int i = 0; i < n; i++) {
        if (MATE_FROM(legal[i]) != sq) continue;
        int to = MATE_TO(legal[i]);
        bool take = v->pos.sq[to] || (MATE_TYPE(v->pos.sq[sq]) == MATE_P && to == v->pos.ep);
        v->target[to] = take ? MATE_MARK_RING : MATE_MARK_DOT;
        v->dirty[to] = 1;
    }
}

static void anim_start(mate_view_t *v, int k, uint8_t piece, int from, int to, uint32_t now, int dur)
{
    mate_anim_t *a = &v->anim[k];
    a->active = true;
    a->piece = piece;
    a->from = (uint8_t)from;
    a->to = (uint8_t)to;
    a->t0 = now;
    a->dur = (uint16_t)(dur > 0 ? dur : 1);
    a->lx = a->ly = -1;
    v->hidden[to] = 1;
}

void mate_view_move(mate_view_t *v, mate_move_t m, const mate_pos_t *after, uint32_t now, int dur)
{
    int from = MATE_FROM(m), to = MATE_TO(m);
    uint8_t pc = v->pos.sq[from];
    /* what changed: every square that differs (en passant, the rook) */
    for (int s = 0; s < 64; s++) {
        if (v->pos.sq[s] != after->sq[s]) v->dirty[s] = 1;
    }
    mate_view_mark(v, v->last_from);
    mate_view_mark(v, v->last_to);
    v->pos = *after;
    v->last_from = (int8_t)from;
    v->last_to = (int8_t)to;
    mate_view_mark(v, from);
    mate_view_mark(v, to);
    v->anim[0].active = v->anim[1].active = false;
    memset(v->hidden, 0, sizeof v->hidden);
    if (dur > 0) {
        anim_start(v, 0, pc, from, to, now, dur);
        if (MATE_TYPE(pc) == MATE_K && (to - from == 2 || from - to == 2)) {
            int rf = to > from ? from + 3 : from - 4, rt = to > from ? from + 1 : from - 1;
            anim_start(v, 1, after->sq[rt], rf, rt, now, dur);
        }
    }
    set_check(v);
}

bool mate_view_busy(const mate_view_t *v)
{
    return v->anim[0].active || v->anim[1].active;
}

/* paints one square, whole */
static void paint_cell(mate_view_t *v, int sq)
{
    int x0, y0;
    cell_xy(v, sq, &x0, &y0);
    bool light = ((sq & 7) + (sq >> 3)) & 1;
    uint32_t base = light ? C_LIGHT : C_DARK;
    if (sq == v->last_from || sq == v->last_to) base = mix(base, C_LAST, 105);
    if (sq == v->hint_from || sq == v->hint_to) base = mix(base, C_HINT, 150);
    if (sq == v->sel) base = mix(base, C_SEL, 128);
    if (sq == v->bad_from || sq == v->bad_to) base = mix(base, C_BAD, 150);
    uint16_t b565 = rgb565(base);
    uint16_t *fb = v->fb;
    for (int y = 0; y < MATE_CELL; y++) {
        uint16_t *row = fb + (y0 + y) * MATE_BW + x0;
        for (int x = 0; x < MATE_CELL; x++) row[x] = b565;
    }
    /* the king in check: a red glow */
    if (sq == v->check) {
        uint16_t red = rgb565(0xFF1A1A);
        for (int y = 0; y < MATE_CELL; y++) {
            for (int x = 0; x < MATE_CELL; x++) {
                float dx = (float)x - 21.5f, dy = (float)y - 21.5f;
                float r = sqrtf(dx * dx + dy * dy) / 31.0f;
                int a = (int)(clamp01(1.0f - r) * 235);
                uint16_t *p = fb + (y0 + y) * MATE_BW + x0 + x;
                *p = blend565(*p, red, a);
            }
        }
    }
    /* the coordinates: the rank on the left edge, the file on the bottom */
    uint16_t ink = rgb565(light ? C_DARK : C_LIGHT);
    int f = sq & 7, r = sq >> 3;
    if (x0 == 0) glyph(fb, x0 + 2, y0 + 2, 8 + r, ink);
    if (y0 == 7 * MATE_CELL) glyph(fb, x0 + MATE_CELL - 7, y0 + MATE_CELL - 9, f, ink);
    /* where the lifted piece may go */
    if (v->target[sq]) {
        uint16_t dot = rgb565(C_SEL);
        bool ring = v->target[sq] == MATE_MARK_RING;
        for (int y = 0; y < MATE_CELL; y++) {
            for (int x = 0; x < MATE_CELL; x++) {
                float dx = (float)x - 21.5f, dy = (float)y - 21.5f;
                float d = sqrtf(dx * dx + dy * dy);
                float a = ring ? clamp01(1.0f - fabsf(d - 19.0f) / 3.0f) : clamp01(7.5f - d);
                if (a > 0) {
                    uint16_t *p = fb + (y0 + y) * MATE_BW + x0 + x;
                    *p = blend565(*p, dot, (int)(a * 130));
                }
            }
        }
    }
}

/* a sprite at (sx, sy) of the board, clipped to the box (cx, cy, 44 x 44) */
static void blit(mate_view_t *v, const mate_spr_t *s, int sx, int sy, int cx, int cy)
{
    int x0 = sx > cx ? sx : cx, y0 = sy > cy ? sy : cy;
    int x1 = sx + s->w < cx + MATE_CELL ? sx + s->w : cx + MATE_CELL;
    int y1 = sy + s->h < cy + MATE_CELL ? sy + s->h : cy + MATE_CELL;
    const uint16_t *rgb = (const uint16_t *)s->data;
    const uint8_t *al = s->data + (size_t)s->w * s->h * 2;
    for (int y = y0; y < y1; y++) {
        const uint16_t *sr = rgb + (y - sy) * s->w;
        const uint8_t *sa = al + (y - sy) * s->w;
        uint16_t *d = v->fb + y * MATE_BW;
        for (int x = x0; x < x1; x++) {
            int a = sa[x - sx];
            if (a) d[x] = blend565(d[x], sr[x - sx], a);
        }
    }
}

static const mate_spr_t *spr_of(const mate_view_t *v, uint8_t pc)
{
    return &v->spr[MATE_SIDE(pc)][MATE_TYPE(pc)];
}

/* where a sliding piece's sprite is now; false once it has arrived */
static bool anim_at(const mate_view_t *v, const mate_anim_t *a, uint32_t now, int *x, int *y)
{
    int fx, fy, tx, ty;
    cell_xy(v, a->from, &fx, &fy);
    cell_xy(v, a->to, &tx, &ty);
    uint32_t t = now - a->t0;
    if (t >= a->dur) return false;
    float k = (float)t / (float)a->dur;
    k = 1.0f - (1.0f - k) * (1.0f - k) * (1.0f - k);       /* ease out */
    int off = (MATE_CELL - MATE_SPR) / 2;
    *x = fx + (int)((float)(tx - fx) * k) + off;
    *y = fy + (int)((float)(ty - fy) * k) + off;
    return true;
}

static void mark_box(mate_view_t *v, int x, int y)
{
    /* the squares a sprite at (x, y) touches */
    for (int yy = y; yy < y + MATE_SPR + MATE_CELL; yy += MATE_CELL) {
        for (int xx = x; xx < x + MATE_SPR + MATE_CELL; xx += MATE_CELL) {
            int cx = xx < x + MATE_SPR ? xx : x + MATE_SPR - 1;
            int cy = yy < y + MATE_SPR ? yy : y + MATE_SPR - 1;
            mate_view_mark(v, mate_view_hit(v, cx, cy));
        }
    }
}

void mate_view_frame(mate_view_t *v, uint32_t now)
{
    if (!v->ready) return;
    int ax[2], ay[2];
    bool live[2] = { false, false };
    for (int k = 0; k < 2; k++) {
        mate_anim_t *a = &v->anim[k];
        if (!a->active) continue;
        if (a->lx >= 0) mark_box(v, a->lx, a->ly);
        if (anim_at(v, a, now, &ax[k], &ay[k])) {
            live[k] = true;
            mark_box(v, ax[k], ay[k]);
            a->lx = ax[k];
            a->ly = ay[k];
        } else {
            a->active = false;
            v->hidden[a->to] = 0;
            mate_view_mark(v, a->to);
        }
    }
    int minx = MATE_BW, miny = MATE_BW, maxx = -1, maxy = -1;
    for (int sq = 0; sq < 64; sq++) {
        if (!v->dirty[sq]) continue;
        v->dirty[sq] = 0;
        paint_cell(v, sq);
        int x0, y0;
        cell_xy(v, sq, &x0, &y0);
        uint8_t pc = v->pos.sq[sq];
        int off = (MATE_CELL - MATE_SPR) / 2;
        if (pc && !v->hidden[sq]) blit(v, spr_of(v, pc), x0 + off, y0 + off, x0, y0);
        for (int k = 0; k < 2; k++) {
            if (live[k]) blit(v, spr_of(v, v->anim[k].piece), ax[k], ay[k], x0, y0);
        }
        if (x0 < minx) minx = x0;
        if (y0 < miny) miny = y0;
        if (x0 + MATE_CELL > maxx) maxx = x0 + MATE_CELL;
        if (y0 + MATE_CELL > maxy) maxy = y0 + MATE_CELL;
    }
    if (maxx > 0 && v->canvas) {
        lv_area_t co;
        lv_obj_get_coords(v->canvas, &co);
        lv_area_t ar = { co.x1 + minx, co.y1 + miny, co.x1 + maxx - 1, co.y1 + maxy - 1 };
        lv_obj_invalidate_area(v->canvas, &ar);
    }
}
