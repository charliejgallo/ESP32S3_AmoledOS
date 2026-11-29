/*
 * PAREJAS - the themes, their backs and the table (see pj_art.h)
 */
#include "pj_art.h"
#include "aos_i18n.h"

#include <math.h>
#include <string.h>

static const char *const THEME_NAME[PJ_THEMES] = {
    N_("Formas"), N_("Frutas"), N_("Animales"),
};

const char *pj_theme_name(int theme)
{
    return THEME_NAME[theme < 0 || theme >= PJ_THEMES ? 0 : theme];
}

/* the felt each theme lies on */
static const uint32_t TABLE_COL[PJ_THEMES] = { 0x1B1742, 0x3B2416, 0x103322 };

/* -------------------------------------------------------------------------- */
/* Helpers                                                                     */

typedef struct {
    pj_cv_t *c;
    float cx, cy, s;
} fig_t;

#define X(u) (f->cx + (u) * f->s)
#define Y(v) (f->cy + (v) * f->s)
#define L(r) ((r) * f->s)

static uint32_t mix(uint32_t a, uint32_t b, float t)
{
    int ra = (a >> 16) & 255, ga = (a >> 8) & 255, ba = a & 255;
    int rb = (b >> 16) & 255, gb = (b >> 8) & 255, bb = b & 255;
    int r = ra + (int)((rb - ra) * t), g = ga + (int)((gb - ga) * t), bl = ba + (int)((bb - ba) * t);
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)bl;
}

static uint32_t light(uint32_t c, float t) { return mix(c, 0xFFFFFF, t); }
static uint32_t dark(uint32_t c, float t)  { return mix(c, 0x000000, t); }

/* a vertical gradient over the figure's box, lighter on top */
static void shaded(fig_t *f, uint32_t col, float v0, float v1)
{
    pj_grad(f->c, light(col, 0.22f), dark(col, 0.12f), Y(v0), Y(v1));
}

static void solid(fig_t *f, uint32_t col)
{
    (void)f;
    pj_col(f->c, col);
}

static void eye(fig_t *f, float u, float v, float r)
{
    solid(f, 0x1A1A1A);
    pj_circle(f->c, X(u), Y(v), L(r));
    solid(f, 0xFFFFFF);
    pj_circle(f->c, X(u - r * 0.3f), Y(v - r * 0.32f), L(r * 0.38f));
}

static void poly_u(fig_t *f, const float *uv, int n)
{
    float v[2 * 24];
    if (n > 24) n = 24;
    for (int i = 0; i < n; i++) {
        v[i * 2] = X(uv[i * 2]);
        v[i * 2 + 1] = Y(uv[i * 2 + 1]);
    }
    pj_poly(f->c, v, n);
}

static void tri_u(fig_t *f, float a, float b, float c, float d, float e, float g)
{
    pj_tri(f->c, X(a), Y(b), X(c), Y(d), X(e), Y(g));
}

/* half a disc, flat side down (a = 180..360) or up (a = 0..180) */
static void half_disc(fig_t *f, float u, float v, float r, bool up_dome)
{
    float pts[2 * 18];
    int n = 0;
    for (int i = 0; i <= 16; i++) {
        float a = (up_dome ? 180.0f : 0.0f) + 180.0f * (float)i / 16.0f;
        float rad = a * 0.017453293f;
        pts[n * 2] = u + r * cosf(rad);
        pts[n * 2 + 1] = v + r * sinf(rad);
        n++;
    }
    poly_u(f, pts, n);
}

/* -------------------------------------------------------------------------- */
/* Shapes and colours: the hard theme. The same shape comes in two colours
 * and the same colour in up to three shapes.                                  */

enum { SH_CIRCLE, SH_SQUARE, SH_TRI, SH_STAR, SH_HEART, SH_DIAMOND, SH_HEX, SH_CROSS };

#define C_RED    0xE63946
#define C_BLUE   0x2F7DE1
#define C_YELLOW 0xF5B700
#define C_PURPLE 0x8E44D8
#define C_GREEN  0x2BAE4E
#define C_ORANGE 0xF77F00

static const struct { uint8_t shape; uint32_t col; } SHAPES[16] = {
    { SH_CIRCLE, C_RED },    { SH_CIRCLE, C_BLUE },
    { SH_SQUARE, C_YELLOW }, { SH_SQUARE, C_PURPLE },
    { SH_TRI, C_GREEN },     { SH_TRI, C_RED },
    { SH_STAR, C_YELLOW },   { SH_STAR, C_BLUE },
    { SH_HEART, C_PURPLE },  { SH_HEART, C_ORANGE },
    { SH_DIAMOND, C_BLUE },  { SH_DIAMOND, C_GREEN },
    { SH_HEX, C_ORANGE },    { SH_HEX, C_PURPLE },
    { SH_CROSS, C_GREEN },   { SH_CROSS, C_RED },
};

static void shape_at(fig_t *f, int shape, float du, float dv)
{
    float cx = f->cx + du * f->s, cy = f->cy + dv * f->s, s = f->s;
    switch (shape) {
    case SH_CIRCLE:
        pj_circle(f->c, cx, cy, 0.40f * s);
        break;
    case SH_SQUARE:
        pj_rrect(f->c, cx, cy, 0.72f * s, 0.72f * s, 0.12f * s, 0);
        break;
    case SH_TRI:
        pj_tri(f->c, cx, cy - 0.44f * s, cx + 0.47f * s, cy + 0.36f * s, cx - 0.47f * s, cy + 0.36f * s);
        break;
    case SH_STAR:
        pj_star(f->c, cx, cy + 0.03f * s, 0.50f * s, 0.21f * s, 5, 0);
        break;
    case SH_HEART:
        pj_heart(f->c, cx, cy + 0.02f * s, 0.80f * s);
        break;
    case SH_DIAMOND: {
        float v[8] = { cx, cy - 0.48f * s, cx + 0.36f * s, cy, cx, cy + 0.48f * s, cx - 0.36f * s, cy };
        pj_poly(f->c, v, 4);
        break;
    }
    case SH_HEX:
        pj_star(f->c, cx, cy, 0.46f * s, 0.46f * s, 3, 30);
        break;
    case SH_CROSS:
        pj_rrect(f->c, cx, cy, 0.80f * s, 0.28f * s, 0.07f * s, 0);
        pj_rrect(f->c, cx, cy, 0.28f * s, 0.80f * s, 0.07f * s, 0);
        break;
    }
}

static void fig_shape(fig_t *f, int pic)
{
    int sh = SHAPES[pic].shape;
    uint32_t col = SHAPES[pic].col;
    pj_opa(f->c, 0.20f);
    solid(f, 0x000000);
    shape_at(f, sh, 0.0f, 0.035f);
    pj_opa(f->c, 1.0f);
    shaded(f, col, -0.45f, 0.45f);
    shape_at(f, sh, 0.0f, 0.0f);
}

/* -------------------------------------------------------------------------- */
/* Fruit and food                                                              */

static void stem(fig_t *f, float u0, float v0, float u1, float v1)
{
    solid(f, 0x6B4423);
    pj_line(f->c, X(u0), Y(v0), X(u1), Y(v1), L(0.06f));
}

static void leaf(fig_t *f, float u, float v, float rx, float ry, float rot)
{
    shaded(f, 0x3DAA3D, v - ry, v + ry);
    pj_ellipse(f->c, X(u), Y(v), L(rx), L(ry), rot);
}

static void fig_food(fig_t *f, int pic)
{
    pj_cv_t *c = f->c;
    switch (pic) {
    case 0:     /* apple */
        stem(f, 0.0f, -0.18f, 0.04f, -0.44f);
        leaf(f, 0.16f, -0.36f, 0.15f, 0.07f, -25);
        shaded(f, 0xD7263D, -0.3f, 0.45f);
        pj_circle(c, X(-0.13f), Y(0.06f), L(0.30f));
        pj_circle(c, X(0.13f), Y(0.06f), L(0.30f));
        pj_circle(c, X(0.0f), Y(0.16f), L(0.27f));
        pj_opa(c, 0.45f);
        solid(f, 0xFFFFFF);
        pj_ellipse(c, X(-0.18f), Y(-0.04f), L(0.06f), L(0.11f), 20);
        pj_opa(c, 1.0f);
        break;
    case 1:     /* pear */
        stem(f, 0.0f, -0.30f, 0.05f, -0.47f);
        shaded(f, 0x9BC53D, -0.4f, 0.45f);
        pj_circle(c, X(0.0f), Y(0.18f), L(0.28f));
        pj_circle(c, X(0.0f), Y(-0.14f), L(0.17f));
        tri_u(f, -0.17f, -0.14f, 0.17f, -0.14f, 0.0f, 0.1f);
        poly_u(f, (const float[]){ -0.17f, -0.14f, 0.17f, -0.14f, 0.27f, 0.12f, -0.27f, 0.12f }, 4);
        leaf(f, 0.15f, -0.38f, 0.12f, 0.055f, -30);
        break;
    case 2:     /* cherries */
        solid(f, 0x4E8A2E);
        pj_line(c, X(-0.18f), Y(0.12f), X(0.06f), Y(-0.38f), L(0.05f));
        pj_line(c, X(0.2f), Y(0.08f), X(0.06f), Y(-0.38f), L(0.05f));
        leaf(f, 0.2f, -0.38f, 0.15f, 0.07f, -20);
        shaded(f, 0xC1121F, 0.0f, 0.42f);
        pj_circle(c, X(-0.18f), Y(0.24f), L(0.18f));
        pj_circle(c, X(0.2f), Y(0.2f), L(0.18f));
        pj_opa(c, 0.5f);
        solid(f, 0xFFFFFF);
        pj_circle(c, X(-0.24f), Y(0.18f), L(0.045f));
        pj_circle(c, X(0.14f), Y(0.14f), L(0.045f));
        pj_opa(c, 1.0f);
        break;
    case 3:     /* banana */
        shaded(f, 0xF7D21C, -0.2f, 0.45f);
        pj_crescent(c, X(0.0f), Y(-0.02f), L(0.45f), L(0.02f), L(-0.2f), L(0.46f));
        solid(f, 0x5C4022);
        pj_circle(c, X(-0.41f), Y(-0.08f), L(0.045f));
        pj_circle(c, X(0.43f), Y(-0.1f), L(0.04f));
        break;
    case 4:     /* a slice of orange */
        solid(f, 0xF08A00);
        pj_circle(c, X(0), Y(0), L(0.44f));
        solid(f, 0xFFF1D6);
        pj_circle(c, X(0), Y(0), L(0.38f));
        solid(f, 0xFFA42B);
        for (int i = 0; i < 8; i++) {
            float a0 = (float)i * 0.785398f + 0.07f, a1 = a0 + 0.785398f - 0.14f;
            float v[6] = { X(0.03f * cosf((a0 + a1) / 2)), Y(0.03f * sinf((a0 + a1) / 2)),
                           X(0.34f * cosf(a0)), Y(0.34f * sinf(a0)),
                           X(0.34f * cosf(a1)), Y(0.34f * sinf(a1)) };
            pj_poly(c, v, 3);
            pj_circle(c, X(0.30f * cosf((a0 + a1) / 2)), Y(0.30f * sinf((a0 + a1) / 2)), L(0.075f));
        }
        break;
    case 5:     /* lemon */
        shaded(f, 0xFFE135, -0.3f, 0.35f);
        pj_ellipse(c, X(0), Y(0.02f), L(0.40f), L(0.28f), -20);
        pj_circle(c, X(0.39f), Y(-0.13f), L(0.07f));
        pj_circle(c, X(-0.39f), Y(0.17f), L(0.07f));
        leaf(f, 0.12f, -0.3f, 0.14f, 0.06f, -10);
        break;
    case 6:     /* strawberry */
        shaded(f, 0xE5243B, -0.2f, 0.45f);
        pj_ellipse(c, X(0), Y(-0.06f), L(0.36f), L(0.26f), 0);
        tri_u(f, -0.355f, -0.02f, 0.355f, -0.02f, 0.0f, 0.44f);
        pj_circle(c, X(0), Y(0.34f), L(0.08f));
        solid(f, 0xFFE27A);
        for (int i = 0; i < 9; i++) {
            static const float P[9][2] = { {-0.2f,-0.08f},{0,-0.1f},{0.2f,-0.08f},{-0.12f,0.06f},
                                           {0.12f,0.06f},{0,0.18f},{-0.24f,0.06f},{0.24f,0.06f},{0,0.32f} };
            pj_ellipse(c, X(P[i][0]), Y(P[i][1]), L(0.025f), L(0.04f), 0);
        }
        solid(f, 0x2E9E44);
        pj_star(c, X(0), Y(-0.3f), L(0.22f), L(0.08f), 5, 36);
        break;
    case 7:     /* grapes */
        stem(f, 0.0f, -0.28f, 0.04f, -0.46f);
        leaf(f, 0.17f, -0.38f, 0.15f, 0.07f, -15);
        shaded(f, 0x7B2CBF, -0.3f, 0.45f);
        {
            static const float G[10][2] = { {-0.24f,-0.18f},{0,-0.2f},{0.24f,-0.18f},
                                            {-0.12f,0.0f},{0.12f,0.0f},{-0.33f,0.0f},{0.33f,0.0f},
                                            {-0.12f,0.2f},{0.12f,0.2f},{0.0f,0.38f} };
            for (int i = 0; i < 10; i++) pj_circle(c, X(G[i][0]), Y(G[i][1]), L(0.12f));
        }
        break;
    case 8:     /* watermelon */
        solid(f, 0x2D8A3E);
        half_disc(f, 0, -0.12f, 0.48f, false);
        solid(f, 0xE8F5C8);
        half_disc(f, 0, -0.12f, 0.42f, false);
        solid(f, 0xF0384C);
        half_disc(f, 0, -0.12f, 0.38f, false);
        solid(f, 0x1A1A1A);
        for (int i = 0; i < 5; i++) {
            float a = 0.5f + (float)i * 0.52f;
            pj_ellipse(c, X(0.22f * cosf(a)), Y(-0.12f + 0.2f * sinf(a)), L(0.03f), L(0.05f), 0);
        }
        break;
    case 9:     /* pineapple */
        solid(f, 0x2E8B3A);
        tri_u(f, -0.06f, -0.12f, 0.06f, -0.12f, 0.0f, -0.5f);
        tri_u(f, -0.16f, -0.1f, 0.0f, -0.12f, -0.2f, -0.42f);
        tri_u(f, 0.16f, -0.1f, 0.0f, -0.12f, 0.2f, -0.42f);
        shaded(f, 0xF2A900, -0.15f, 0.48f);
        pj_ellipse(c, X(0), Y(0.17f), L(0.25f), L(0.31f), 0);
        solid(f, 0xB87400);
        for (int r = 0; r < 5; r++) {
            float v = -0.04f + r * 0.11f;
            for (int k = -2; k <= 2; k++) {
                float u = k * 0.1f + ((r & 1) ? 0.05f : 0.0f);
                float e = (u / 0.22f) * (u / 0.22f) + ((v - 0.17f) / 0.28f) * ((v - 0.17f) / 0.28f);
                if (e < 0.8f) pj_star(c, X(u), Y(v), L(0.035f), L(0.035f), 2, 45);
            }
        }
        break;
    case 10:    /* carrot */
        solid(f, 0x3DAA3D);
        pj_ellipse(c, X(0.24f), Y(-0.33f), L(0.15f), L(0.05f), -70);
        pj_ellipse(c, X(0.31f), Y(-0.24f), L(0.15f), L(0.05f), -20);
        pj_ellipse(c, X(0.16f), Y(-0.28f), L(0.14f), L(0.05f), -45);
        shaded(f, 0xF77F00, -0.3f, 0.45f);
        poly_u(f, (const float[]){ 0.06f, -0.34f, 0.28f, -0.12f, -0.36f, 0.42f }, 3);
        pj_circle(c, X(0.17f), Y(-0.23f), L(0.155f));
        solid(f, 0xC45E00);
        pj_line(c, X(0.0f), Y(-0.1f), X(0.1f), Y(-0.03f), L(0.03f));
        pj_line(c, X(-0.12f), Y(0.08f), X(-0.04f), Y(0.15f), L(0.03f));
        break;
    case 11:    /* mushroom */
        shaded(f, 0xF2E3C6, 0.0f, 0.45f);
        pj_rrect(c, X(0), Y(0.22f), L(0.26f), L(0.42f), L(0.1f), 0);
        shaded(f, 0xD62828, -0.45f, 0.1f);
        half_disc(f, 0, 0.06f, 0.46f, true);
        pj_rrect(c, X(0), Y(0.04f), L(0.92f), L(0.08f), L(0.04f), 0);
        solid(f, 0xFFFFFF);
        pj_circle(c, X(-0.2f), Y(-0.16f), L(0.08f));
        pj_circle(c, X(0.12f), Y(-0.26f), L(0.07f));
        pj_circle(c, X(0.26f), Y(-0.06f), L(0.06f));
        pj_circle(c, X(-0.02f), Y(-0.05f), L(0.05f));
        break;
    case 12:    /* ice cream */
        shaded(f, 0xE0A458, 0.0f, 0.48f);
        tri_u(f, -0.24f, 0.02f, 0.24f, 0.02f, 0.0f, 0.5f);
        pj_opa(c, 0.5f);
        solid(f, 0x9C6A2A);
        pj_line(c, X(-0.14f), Y(0.04f), X(0.08f), Y(0.36f), L(0.025f));
        pj_line(c, X(0.14f), Y(0.04f), X(-0.08f), Y(0.36f), L(0.025f));
        pj_opa(c, 1.0f);
        shaded(f, 0xFF8FAB, -0.42f, 0.08f);
        pj_circle(c, X(0), Y(-0.14f), L(0.27f));
        pj_rrect(c, X(0), Y(0.03f), L(0.56f), L(0.1f), L(0.05f), 0);
        pj_circle(c, X(-0.14f), Y(0.08f), L(0.06f));
        solid(f, 0xC1121F);
        pj_circle(c, X(0.03f), Y(-0.42f), L(0.07f));
        break;
    case 13:    /* fried egg */
        solid(f, 0xFFFFFF);
        pj_circle(c, X(-0.12f), Y(-0.06f), L(0.3f));
        pj_circle(c, X(0.15f), Y(0.02f), L(0.28f));
        pj_circle(c, X(-0.05f), Y(0.18f), L(0.26f));
        pj_opa(c, 0.25f);
        solid(f, 0xBBBBBB);
        pj_ring(c, X(0.0f), Y(0.03f), L(0.39f), L(0.02f));
        pj_opa(c, 1.0f);
        shaded(f, 0xFFB703, -0.15f, 0.2f);
        pj_circle(c, X(0.0f), Y(0.03f), L(0.15f));
        solid(f, 0xFFFFFF);
        pj_circle(c, X(-0.05f), Y(-0.02f), L(0.04f));
        break;
    case 14:    /* cheese */
        shaded(f, 0xFFD23F, -0.3f, 0.35f);
        poly_u(f, (const float[]){ -0.44f, 0.3f, 0.44f, 0.3f, 0.44f, -0.06f, -0.3f, -0.3f }, 4);
        solid(f, 0xE0A800);
        poly_u(f, (const float[]){ -0.44f, 0.3f, 0.44f, 0.3f, 0.44f, 0.22f, -0.44f, 0.22f }, 4);
        solid(f, 0xD99A00);
        pj_circle(c, X(-0.12f), Y(0.03f), L(0.07f));
        pj_circle(c, X(0.2f), Y(0.06f), L(0.09f));
        pj_circle(c, X(0.08f), Y(-0.1f), L(0.045f));
        pj_circle(c, X(-0.3f), Y(0.14f), L(0.04f));
        break;
    case 15:    /* cupcake */
        shaded(f, 0x4CC9F0, 0.05f, 0.45f);
        poly_u(f, (const float[]){ -0.3f, 0.02f, 0.3f, 0.02f, 0.22f, 0.44f, -0.22f, 0.44f }, 4);
        solid(f, 0x2A9DC4);
        for (int i = -2; i <= 2; i++) pj_line(c, X(i * 0.11f), Y(0.06f), X(i * 0.085f), Y(0.4f), L(0.03f));
        shaded(f, 0xFFF0F5, -0.4f, 0.06f);
        pj_ellipse(c, X(0), Y(-0.02f), L(0.36f), L(0.12f), 0);
        pj_ellipse(c, X(0), Y(-0.15f), L(0.27f), L(0.11f), 0);
        pj_ellipse(c, X(0), Y(-0.26f), L(0.16f), L(0.09f), 0);
        solid(f, 0xC1121F);
        pj_circle(c, X(0.02f), Y(-0.38f), L(0.07f));
        break;
    }
}

/* -------------------------------------------------------------------------- */
/* Animals: faces, each with its own silhouette and colour                    */

static void whiskers(fig_t *f, float v, uint32_t col)
{
    solid(f, col);
    pj_line(f->c, X(0.12f), Y(v), X(0.42f), Y(v - 0.05f), L(0.022f));
    pj_line(f->c, X(0.12f), Y(v + 0.05f), X(0.42f), Y(v + 0.08f), L(0.022f));
    pj_line(f->c, X(-0.12f), Y(v), X(-0.42f), Y(v - 0.05f), L(0.022f));
    pj_line(f->c, X(-0.12f), Y(v + 0.05f), X(-0.42f), Y(v + 0.08f), L(0.022f));
}

static void fig_animal(fig_t *f, int pic)
{
    pj_cv_t *c = f->c;
    switch (pic) {
    case 0:     /* cat */
        solid(f, 0xF4A261);
        tri_u(f, -0.38f, -0.02f, -0.3f, -0.46f, -0.04f, -0.24f);
        tri_u(f, 0.38f, -0.02f, 0.3f, -0.46f, 0.04f, -0.24f);
        solid(f, 0xF7C6C7);
        tri_u(f, -0.3f, -0.1f, -0.27f, -0.36f, -0.12f, -0.24f);
        tri_u(f, 0.3f, -0.1f, 0.27f, -0.36f, 0.12f, -0.24f);
        shaded(f, 0xF4A261, -0.3f, 0.45f);
        pj_ellipse(c, X(0), Y(0.08f), L(0.38f), L(0.32f), 0);
        solid(f, 0xE07A2E);
        pj_rrect(c, X(0), Y(-0.18f), L(0.05f), L(0.1f), L(0.02f), 0);
        pj_rrect(c, X(-0.1f), Y(-0.16f), L(0.04f), L(0.08f), L(0.02f), -15);
        pj_rrect(c, X(0.1f), Y(-0.16f), L(0.04f), L(0.08f), L(0.02f), 15);
        eye(f, -0.15f, 0.03f, 0.065f);
        eye(f, 0.15f, 0.03f, 0.065f);
        solid(f, 0xE5677B);
        tri_u(f, -0.06f, 0.13f, 0.06f, 0.13f, 0.0f, 0.2f);
        whiskers(f, 0.18f, 0x6B4423);
        break;
    case 1:     /* dog */
        shaded(f, 0xC68B59, -0.3f, 0.45f);
        pj_ellipse(c, X(0), Y(0.04f), L(0.32f), L(0.36f), 0);
        solid(f, 0x6F4518);
        pj_ellipse(c, X(-0.33f), Y(0.0f), L(0.11f), L(0.27f), 15);
        pj_ellipse(c, X(0.33f), Y(0.0f), L(0.11f), L(0.27f), -15);
        solid(f, 0xF1DCC0);
        pj_ellipse(c, X(0), Y(0.2f), L(0.19f), L(0.15f), 0);
        eye(f, -0.13f, -0.06f, 0.06f);
        eye(f, 0.13f, -0.06f, 0.06f);
        solid(f, 0x1A1A1A);
        pj_ellipse(c, X(0), Y(0.12f), L(0.08f), L(0.055f), 0);
        solid(f, 0xF26D85);
        pj_rrect(c, X(0), Y(0.32f), L(0.1f), L(0.12f), L(0.05f), 0);
        break;
    case 2:     /* bear */
        solid(f, 0x8B5A2B);
        pj_circle(c, X(-0.28f), Y(-0.28f), L(0.13f));
        pj_circle(c, X(0.28f), Y(-0.28f), L(0.13f));
        solid(f, 0xD9A066);
        pj_circle(c, X(-0.28f), Y(-0.28f), L(0.065f));
        pj_circle(c, X(0.28f), Y(-0.28f), L(0.065f));
        shaded(f, 0x8B5A2B, -0.35f, 0.45f);
        pj_circle(c, X(0), Y(0.05f), L(0.37f));
        solid(f, 0xD9A066);
        pj_ellipse(c, X(0), Y(0.17f), L(0.17f), L(0.13f), 0);
        eye(f, -0.14f, -0.05f, 0.055f);
        eye(f, 0.14f, -0.05f, 0.055f);
        solid(f, 0x2B1B0E);
        pj_ellipse(c, X(0), Y(0.12f), L(0.07f), L(0.05f), 0);
        pj_line(c, X(0), Y(0.14f), X(0), Y(0.22f), L(0.025f));
        break;
    case 3:     /* rabbit */
        solid(f, 0xE9E4EE);
        pj_ellipse(c, X(-0.13f), Y(-0.28f), L(0.08f), L(0.22f), -8);
        pj_ellipse(c, X(0.13f), Y(-0.28f), L(0.08f), L(0.22f), 8);
        solid(f, 0xF7B2C4);
        pj_ellipse(c, X(-0.13f), Y(-0.28f), L(0.04f), L(0.16f), -8);
        pj_ellipse(c, X(0.13f), Y(-0.28f), L(0.04f), L(0.16f), 8);
        shaded(f, 0xF2EEF6, -0.1f, 0.45f);
        pj_circle(c, X(0), Y(0.17f), L(0.29f));
        eye(f, -0.12f, 0.1f, 0.05f);
        eye(f, 0.12f, 0.1f, 0.05f);
        solid(f, 0xF48FB1);
        pj_ellipse(c, X(0), Y(0.2f), L(0.05f), L(0.035f), 0);
        solid(f, 0xFFFFFF);
        pj_rrect(c, X(-0.025f), Y(0.3f), L(0.045f), L(0.08f), L(0.01f), 0);
        pj_rrect(c, X(0.025f), Y(0.3f), L(0.045f), L(0.08f), L(0.01f), 0);
        solid(f, 0xC8C0D0);
        pj_line(c, X(0), Y(0.24f), X(0), Y(0.27f), L(0.02f));
        break;
    case 4:     /* pig */
        solid(f, 0xF4978E);
        tri_u(f, -0.36f, -0.12f, -0.3f, -0.42f, -0.08f, -0.28f);
        tri_u(f, 0.36f, -0.12f, 0.3f, -0.42f, 0.08f, -0.28f);
        shaded(f, 0xF8AD9D, -0.32f, 0.45f);
        pj_circle(c, X(0), Y(0.06f), L(0.37f));
        eye(f, -0.15f, -0.06f, 0.055f);
        eye(f, 0.15f, -0.06f, 0.055f);
        solid(f, 0xE56B6F);
        pj_ellipse(c, X(0), Y(0.17f), L(0.16f), L(0.11f), 0);
        solid(f, 0x9E2A2B);
        pj_ellipse(c, X(-0.06f), Y(0.17f), L(0.03f), L(0.045f), 0);
        pj_ellipse(c, X(0.06f), Y(0.17f), L(0.03f), L(0.045f), 0);
        break;
    case 5:     /* frog */
        shaded(f, 0x52B788, -0.4f, 0.4f);
        pj_circle(c, X(-0.2f), Y(-0.2f), L(0.15f));
        pj_circle(c, X(0.2f), Y(-0.2f), L(0.15f));
        pj_ellipse(c, X(0), Y(0.08f), L(0.43f), L(0.3f), 0);
        solid(f, 0xFFFFFF);
        pj_circle(c, X(-0.2f), Y(-0.21f), L(0.1f));
        pj_circle(c, X(0.2f), Y(-0.21f), L(0.1f));
        eye(f, -0.2f, -0.2f, 0.055f);
        eye(f, 0.2f, -0.2f, 0.055f);
        solid(f, 0x1B4332);
        pj_arc(c, X(0), Y(0.0f), L(0.24f), L(0.035f), 30, 150);
        solid(f, 0xF4978E);
        pj_opa(c, 0.7f);
        pj_circle(c, X(-0.3f), Y(0.12f), L(0.06f));
        pj_circle(c, X(0.3f), Y(0.12f), L(0.06f));
        pj_opa(c, 1.0f);
        break;
    case 6:     /* mouse */
        solid(f, 0x9AA0A6);
        pj_circle(c, X(-0.27f), Y(-0.22f), L(0.19f));
        pj_circle(c, X(0.27f), Y(-0.22f), L(0.19f));
        solid(f, 0xF7B2C4);
        pj_circle(c, X(-0.27f), Y(-0.22f), L(0.12f));
        pj_circle(c, X(0.27f), Y(-0.22f), L(0.12f));
        shaded(f, 0xA8AEB4, -0.2f, 0.45f);
        pj_ellipse(c, X(0), Y(0.12f), L(0.27f), L(0.28f), 0);
        tri_u(f, -0.16f, 0.2f, 0.16f, 0.2f, 0.0f, 0.42f);
        eye(f, -0.1f, 0.06f, 0.05f);
        eye(f, 0.1f, 0.06f, 0.05f);
        solid(f, 0xE5677B);
        pj_circle(c, X(0), Y(0.38f), L(0.05f));
        whiskers(f, 0.3f, 0x555555);
        break;
    case 7:     /* panda */
        solid(f, 0x1A1A1A);
        pj_circle(c, X(-0.28f), Y(-0.27f), L(0.12f));
        pj_circle(c, X(0.28f), Y(-0.27f), L(0.12f));
        shaded(f, 0xFFFFFF, -0.3f, 0.45f);
        pj_circle(c, X(0), Y(0.05f), L(0.37f));
        solid(f, 0x1A1A1A);
        pj_ellipse(c, X(-0.14f), Y(-0.01f), L(0.08f), L(0.11f), 30);
        pj_ellipse(c, X(0.14f), Y(-0.01f), L(0.08f), L(0.11f), -30);
        solid(f, 0xFFFFFF);
        pj_circle(c, X(-0.13f), Y(-0.02f), L(0.035f));
        pj_circle(c, X(0.13f), Y(-0.02f), L(0.035f));
        solid(f, 0x1A1A1A);
        pj_ellipse(c, X(0), Y(0.14f), L(0.06f), L(0.04f), 0);
        pj_arc(c, X(0), Y(0.16f), L(0.08f), L(0.025f), 30, 150);
        break;
    case 8:     /* fox */
        solid(f, 0xE76F2B);
        tri_u(f, -0.4f, -0.08f, -0.32f, -0.46f, -0.08f, -0.2f);
        tri_u(f, 0.4f, -0.08f, 0.32f, -0.46f, 0.08f, -0.2f);
        solid(f, 0x3A2A1E);
        tri_u(f, -0.355f, -0.3f, -0.32f, -0.46f, -0.25f, -0.36f);
        tri_u(f, 0.355f, -0.3f, 0.32f, -0.46f, 0.25f, -0.36f);
        shaded(f, 0xEE7F3B, -0.3f, 0.4f);
        poly_u(f, (const float[]){ -0.44f, -0.12f, -0.2f, -0.26f, 0.2f, -0.26f, 0.44f, -0.12f, 0.0f, 0.42f }, 5);
        solid(f, 0xFFF4E6);
        poly_u(f, (const float[]){ -0.42f, -0.06f, -0.08f, 0.14f, 0.0f, 0.42f }, 3);
        poly_u(f, (const float[]){ 0.42f, -0.06f, 0.0f, 0.42f, 0.08f, 0.14f }, 3);
        eye(f, -0.14f, -0.08f, 0.055f);
        eye(f, 0.14f, -0.08f, 0.055f);
        solid(f, 0x1A1A1A);
        pj_circle(c, X(0), Y(0.37f), L(0.06f));
        break;
    case 9:     /* owl */
        solid(f, 0x7F5539);
        tri_u(f, -0.34f, -0.18f, -0.3f, -0.46f, -0.12f, -0.3f);
        tri_u(f, 0.34f, -0.18f, 0.3f, -0.46f, 0.12f, -0.3f);
        shaded(f, 0x9C6644, -0.35f, 0.45f);
        pj_ellipse(c, X(0), Y(0.06f), L(0.37f), L(0.38f), 0);
        solid(f, 0xE6CCB2);
        pj_ellipse(c, X(0), Y(0.28f), L(0.2f), L(0.14f), 0);
        solid(f, 0xF4D35E);
        pj_circle(c, X(-0.15f), Y(-0.06f), L(0.15f));
        pj_circle(c, X(0.15f), Y(-0.06f), L(0.15f));
        solid(f, 0xFFFFFF);
        pj_circle(c, X(-0.15f), Y(-0.06f), L(0.1f));
        pj_circle(c, X(0.15f), Y(-0.06f), L(0.1f));
        eye(f, -0.15f, -0.06f, 0.06f);
        eye(f, 0.15f, -0.06f, 0.06f);
        solid(f, 0xF77F00);
        tri_u(f, -0.06f, 0.06f, 0.06f, 0.06f, 0.0f, 0.18f);
        break;
    case 10:    /* chick */
        solid(f, 0xF9C74F);
        pj_ellipse(c, X(-0.03f), Y(-0.38f), L(0.04f), L(0.09f), -20);
        pj_ellipse(c, X(0.05f), Y(-0.37f), L(0.04f), L(0.08f), 25);
        shaded(f, 0xFFD93D, -0.35f, 0.45f);
        pj_circle(c, X(0), Y(0.04f), L(0.36f));
        solid(f, 0xF4B400);
        pj_ellipse(c, X(-0.34f), Y(0.12f), L(0.08f), L(0.15f), 30);
        pj_ellipse(c, X(0.34f), Y(0.12f), L(0.08f), L(0.15f), -30);
        eye(f, -0.13f, -0.04f, 0.055f);
        eye(f, 0.13f, -0.04f, 0.055f);
        solid(f, 0xF77F00);
        tri_u(f, -0.09f, 0.06f, 0.09f, 0.06f, 0.0f, 0.17f);
        solid(f, 0xF6A5A5);
        pj_opa(c, 0.7f);
        pj_circle(c, X(-0.24f), Y(0.08f), L(0.05f));
        pj_circle(c, X(0.24f), Y(0.08f), L(0.05f));
        pj_opa(c, 1.0f);
        break;
    case 11:    /* penguin */
        shaded(f, 0x2B2D42, -0.4f, 0.45f);
        pj_circle(c, X(0), Y(0.03f), L(0.39f));
        solid(f, 0xFFFFFF);
        pj_circle(c, X(-0.12f), Y(0.02f), L(0.17f));
        pj_circle(c, X(0.12f), Y(0.02f), L(0.17f));
        pj_ellipse(c, X(0), Y(0.2f), L(0.24f), L(0.17f), 0);
        eye(f, -0.12f, 0.0f, 0.055f);
        eye(f, 0.12f, 0.0f, 0.055f);
        solid(f, 0xF9A03F);
        pj_ellipse(c, X(0), Y(0.13f), L(0.09f), L(0.05f), 0);
        break;
    case 12:    /* lion */
        solid(f, 0xB5651D);
        pj_star(c, X(0), Y(0.03f), L(0.49f), L(0.37f), 12, 0);
        solid(f, 0xCA7A2C);
        pj_circle(c, X(0), Y(0.03f), L(0.38f));
        solid(f, 0xF4C27A);
        pj_circle(c, X(-0.22f), Y(-0.2f), L(0.08f));
        pj_circle(c, X(0.22f), Y(-0.2f), L(0.08f));
        shaded(f, 0xF6C978, -0.25f, 0.35f);
        pj_circle(c, X(0), Y(0.05f), L(0.28f));
        eye(f, -0.11f, -0.02f, 0.05f);
        eye(f, 0.11f, -0.02f, 0.05f);
        solid(f, 0xFFF1D6);
        pj_ellipse(c, X(0), Y(0.17f), L(0.13f), L(0.09f), 0);
        solid(f, 0x6B3E1F);
        tri_u(f, -0.06f, 0.09f, 0.06f, 0.09f, 0.0f, 0.15f);
        pj_line(c, X(0), Y(0.15f), X(0), Y(0.21f), L(0.022f));
        break;
    case 13:    /* koala */
        solid(f, 0x8D99AE);
        pj_circle(c, X(-0.31f), Y(-0.16f), L(0.18f));
        pj_circle(c, X(0.31f), Y(-0.16f), L(0.18f));
        solid(f, 0xEDF2F4);
        pj_circle(c, X(-0.31f), Y(-0.16f), L(0.11f));
        pj_circle(c, X(0.31f), Y(-0.16f), L(0.11f));
        shaded(f, 0x9AA5B8, -0.3f, 0.45f);
        pj_ellipse(c, X(0), Y(0.08f), L(0.31f), L(0.32f), 0);
        eye(f, -0.12f, 0.0f, 0.05f);
        eye(f, 0.12f, 0.0f, 0.05f);
        solid(f, 0x2B2D42);
        pj_ellipse(c, X(0), Y(0.15f), L(0.08f), L(0.11f), 0);
        break;
    case 14:    /* cow */
        solid(f, 0x3A3A3A);
        pj_ellipse(c, X(-0.38f), Y(-0.14f), L(0.12f), L(0.06f), 20);
        pj_ellipse(c, X(0.38f), Y(-0.14f), L(0.12f), L(0.06f), -20);
        solid(f, 0xE9D8A6);
        tri_u(f, -0.24f, -0.26f, -0.12f, -0.28f, -0.22f, -0.46f);
        tri_u(f, 0.24f, -0.26f, 0.12f, -0.28f, 0.22f, -0.46f);
        shaded(f, 0xFFFFFF, -0.3f, 0.45f);
        pj_ellipse(c, X(0), Y(0.0f), L(0.28f), L(0.3f), 0);
        solid(f, 0x2B2B2B);
        pj_ellipse(c, X(-0.15f), Y(-0.16f), L(0.11f), L(0.09f), 20);
        pj_ellipse(c, X(0.18f), Y(-0.02f), L(0.07f), L(0.06f), 0);
        eye(f, -0.12f, -0.06f, 0.05f);
        eye(f, 0.11f, -0.06f, 0.05f);
        shaded(f, 0xF4ACB7, 0.1f, 0.42f);
        pj_ellipse(c, X(0), Y(0.25f), L(0.24f), L(0.15f), 0);
        solid(f, 0xA8455B);
        pj_ellipse(c, X(-0.09f), Y(0.25f), L(0.035f), L(0.05f), 0);
        pj_ellipse(c, X(0.09f), Y(0.25f), L(0.035f), L(0.05f), 0);
        break;
    case 15:    /* monkey */
        solid(f, 0x7A4E2D);
        pj_circle(c, X(-0.36f), Y(0.0f), L(0.12f));
        pj_circle(c, X(0.36f), Y(0.0f), L(0.12f));
        solid(f, 0xE8B98A);
        pj_circle(c, X(-0.36f), Y(0.0f), L(0.065f));
        pj_circle(c, X(0.36f), Y(0.0f), L(0.065f));
        shaded(f, 0x8B5E3C, -0.35f, 0.45f);
        pj_circle(c, X(0), Y(0.02f), L(0.34f));
        solid(f, 0xF0C9A0);
        pj_circle(c, X(-0.1f), Y(-0.04f), L(0.13f));
        pj_circle(c, X(0.1f), Y(-0.04f), L(0.13f));
        pj_ellipse(c, X(0), Y(0.17f), L(0.22f), L(0.15f), 0);
        eye(f, -0.1f, -0.04f, 0.05f);
        eye(f, 0.1f, -0.04f, 0.05f);
        solid(f, 0x5C3A1E);
        pj_circle(c, X(-0.035f), Y(0.1f), L(0.02f));
        pj_circle(c, X(0.035f), Y(0.1f), L(0.02f));
        pj_arc(c, X(0), Y(0.13f), L(0.1f), L(0.025f), 25, 155);
        break;
    }
}

/* -------------------------------------------------------------------------- */
/* Cards                                                                       */

static void back_shapes(pj_cv_t *c, float w, float h)
{
    pj_grad(c, 0x7444C8, 0x3D1F78, 0, h);
    pj_rrect(c, w / 2, h / 2, w, h, w * 0.12f, 0);
    c->inside = true;
    pj_col(c, 0xFFFFFF);
    pj_opa(c, 0.16f);
    float d = w / 4.0f;
    for (int iy = -1; iy <= (int)(h / d) + 1; iy++) {
        for (int ix = -1; ix <= 5; ix++) {
            float cx = ix * d + ((iy & 1) ? d / 2 : 0), cy = iy * d * 0.8f;
            float v[8] = { cx, cy - d * 0.32f, cx + d * 0.26f, cy, cx, cy + d * 0.32f, cx - d * 0.26f, cy };
            pj_poly(c, v, 4);
        }
    }
    pj_opa(c, 1.0f);
    c->inside = false;
}

static void back_food(pj_cv_t *c, float w, float h)
{
    pj_col(c, 0xFFF8F0);
    pj_rrect(c, w / 2, h / 2, w, h, w * 0.12f, 0);
    c->inside = true;
    pj_col(c, 0xD62839);
    pj_opa(c, 0.42f);
    float d = w / 5.0f;
    for (float y = d * 0.25f; y < h; y += d) pj_rrect(c, w / 2, y + d * 0.25f, w * 1.2f, d * 0.5f, 0, 0);
    for (float x = d * 0.25f; x < w; x += d) pj_rrect(c, x + d * 0.25f, h / 2, d * 0.5f, h * 1.2f, 0, 0);
    pj_opa(c, 1.0f);
    c->inside = false;
}

static void paw(pj_cv_t *c, float x, float y, float s)
{
    pj_ellipse(c, x, y + s * 0.18f, s * 0.3f, s * 0.24f, 0);
    pj_circle(c, x - s * 0.33f, y - s * 0.12f, s * 0.11f);
    pj_circle(c, x - s * 0.12f, y - s * 0.3f, s * 0.11f);
    pj_circle(c, x + s * 0.12f, y - s * 0.3f, s * 0.11f);
    pj_circle(c, x + s * 0.33f, y - s * 0.12f, s * 0.11f);
}

static void back_animals(pj_cv_t *c, float w, float h)
{
    pj_grad(c, 0x45B06A, 0x1F6B3A, 0, h);
    pj_rrect(c, w / 2, h / 2, w, h, w * 0.12f, 0);
    c->inside = true;
    pj_col(c, 0xFFFFFF);
    pj_opa(c, 0.2f);
    float d = w / 2.4f;
    int row = 0;
    for (float y = d * 0.45f; y < h + d; y += d * 0.9f, row++) {
        for (float x = (row & 1) ? d * 0.9f : d * 0.3f; x < w + d; x += d * 1.2f) paw(c, x, y, d * 0.55f);
    }
    pj_opa(c, 1.0f);
    c->inside = false;
}

void pj_art_card(pj_cv_t *c, int theme, int pic)
{
    pj_cv_clear(c);
    float w = (float)c->w, h = (float)c->h;
    float r = w * 0.12f;
    if (pic < 0) {
        switch (theme) {
        case PJ_TH_FOOD:    back_food(c, w, h);    break;
        case PJ_TH_ANIMALS: back_animals(c, w, h); break;
        default:            back_shapes(c, w, h);  break;
        }
        c->inside = true;
        pj_col(c, 0xFFFFFF);
        pj_opa(c, 0.75f);
        float in = w * 0.07f;
        pj_rrect_line(c, w / 2, h / 2, w - 2 * in, h - 2 * in, r * 0.6f, w < 60 ? 1.2f : 1.8f);
        pj_opa(c, 0.35f);
        pj_col(c, 0x000000);
        pj_rrect_line(c, w / 2, h / 2, w, h, r, 1.0f);
        pj_opa(c, 1.0f);
        c->inside = false;
        return;
    }
    /* the face: a cream card with a thin rim */
    pj_grad(c, 0xFFFCF4, 0xEFE6D4, 0, h);
    pj_rrect(c, w / 2, h / 2, w, h, r, 0);
    c->inside = true;
    pj_opa(c, 0.30f);
    pj_col(c, 0x8A7A60);
    pj_rrect_line(c, w / 2, h / 2, w, h, r, 1.0f);
    pj_opa(c, 1.0f);
    c->inside = false;

    fig_t f = { .c = c, .cx = w / 2, .cy = h / 2 };
    f.s = (w < h ? w : h) * 0.80f;
    if (h > w * 1.15f) f.s = w * 0.84f;
    switch (theme) {
    case PJ_TH_FOOD:    fig_food(&f, pic & 15);   break;
    case PJ_TH_ANIMALS: fig_animal(&f, pic & 15); break;
    default:            fig_shape(&f, pic & 15);  break;
    }
    pj_opa(c, 1.0f);
}

void pj_art_star(pj_cv_t *c, bool lit)
{
    pj_cv_clear(c);
    float w = (float)c->w, h = (float)c->h;
    float s = (w < h ? w : h);
    if (lit) {
        pj_opa(c, 0.35f);
        pj_col(c, 0xA86F00);
        pj_star(c, w / 2, h / 2 + s * 0.04f, s * 0.48f, s * 0.2f, 5, 0);
        pj_opa(c, 1.0f);
        pj_grad(c, 0xFFE48A, 0xF5A300, h * 0.1f, h * 0.9f);
    } else {
        pj_col(c, 0x48484A);
    }
    pj_star(c, w / 2, h / 2, s * 0.48f, s * 0.2f, 5, 0);
}

/* -------------------------------------------------------------------------- */
/* The table                                                                   */

static inline uint16_t to565(int r, int g, int b)
{
    if (r < 0) r = 0;
    if (g < 0) g = 0;
    if (b < 0) b = 0;
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

void pj_art_table(pj_img_t *im, int theme, const int16_t *xy, int n, int cw, int ch)
{
    if (!im->data) return;
    int W = im->w, H = im->h;
    uint16_t *px = (uint16_t *)im->data;
    uint32_t base = TABLE_COL[theme < 0 || theme >= PJ_THEMES ? 0 : theme];
    int br = (base >> 16) & 255, bg = (base >> 8) & 255, bb = base & 255;
    float cx = W * 0.5f, cy = H * 0.42f;
    float inv = 1.0f / (W * W * 0.36f + H * H * 0.36f);
    for (int y = 0; y < H; y++) {
        uint16_t *row = px + (size_t)y * W;
        float dy = (float)y - cy;
        for (int x = 0; x < W; x++) {
            float dx = (float)x - cx;
            float d = (dx * dx + dy * dy) * inv;       /* 0 in the middle, ~1 at the rim */
            int k = 300 - (int)(d * 170.0f);           /* light in the middle */
            if (k < 110) k = 110;
            /* a faint weave, so the felt is not a flat colour */
            int weave = ((x + y) & 3) == 0 ? 6 : (((x - y) & 3) == 0 ? -4 : 0);
            row[x] = to565((br * k >> 8) + weave, (bg * k >> 8) + weave, (bb * k >> 8) + weave);
        }
    }
    /* a soft shadow under each card, a little below it */
    float blur = cw < 60 ? 4.0f : 6.0f;
    for (int i = 0; i < n; i++) {
        float x0 = xy[i * 2], y0 = xy[i * 2 + 1];
        float mx = x0 + cw * 0.5f, my = y0 + ch * 0.5f + blur * 0.6f;
        float hw = cw * 0.5f - 2, hh = ch * 0.5f - 2, r = cw * 0.12f;
        int ix0 = (int)(x0 - blur * 2), ix1 = (int)(x0 + cw + blur * 2);
        int iy0 = (int)(y0 - blur), iy1 = (int)(y0 + ch + blur * 3);
        if (ix0 < 0) ix0 = 0;
        if (iy0 < 0) iy0 = 0;
        if (ix1 > W) ix1 = W;
        if (iy1 > H) iy1 = H;
        for (int y = iy0; y < iy1; y++) {
            for (int x = ix0; x < ix1; x++) {
                float px_ = fabsf((float)x + 0.5f - mx) - (hw - r);
                float py_ = fabsf((float)y + 0.5f - my) - (hh - r);
                float ox = px_ > 0 ? px_ : 0, oy = py_ > 0 ? py_ : 0;
                float in = px_ > py_ ? px_ : py_;
                float d = sqrtf(ox * ox + oy * oy) + (in < 0 ? in : 0) - r;
                float cov = 0.5f - d / (blur * 1.6f);
                if (cov <= 0) continue;
                if (cov > 1) cov = 1;
                int k = 256 - (int)(cov * cov * 95.0f);
                uint16_t p = px[(size_t)y * W + x];
                int r5 = (p >> 11) & 31, g6 = (p >> 5) & 63, b5 = p & 31;
                px[(size_t)y * W + x] = (uint16_t)(((r5 * k >> 8) << 11) | ((g6 * k >> 8) << 5) | (b5 * k >> 8));
            }
        }
    }
    pj_img_touch(im);
}
