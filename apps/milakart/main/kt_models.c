/*
 * MILA KART - the characters, the karts and the props (see kt_models.h)
 */
#include "kt_models.h"
#include "kt_mem.h"
#include "kt_mesh.h"
#include "kt_tex.h"
#include "kt_theme.h"
#ifndef N_
#define N_(s) s                 /* aos_i18n.h's mark, without the system behind it */
#endif
#include "kt_world.h"

#include <math.h>
#include <string.h>

const char *const kc_name[KC_COUNT] = { "Mila", N_("Geco"), "Zyx", "Chatarra", "Tommy" };
const uint32_t    kc_color[KC_COUNT] = { 0xFF6FA8, 0xF4B02E, 0x62D44A, 0xD8DEE8, 0x4FA8FF };
const kc_ride_t kc_ride[KC_COUNT] = {
    /*               top     to it   turn    grass   weight */
    [KC_MILA]    = { 1.000f, 1.02f,  1.06f,  1.00f,  0.90f },
    [KC_GECKO]   = { 0.992f, 1.00f,  1.00f,  1.18f,  1.00f },
    [KC_MARTIAN] = { 0.985f, 1.16f,  1.03f,  1.00f,  0.80f },
    [KC_ROBOT]   = { 1.018f, 0.88f,  0.95f,  1.04f,  1.45f },
    [KC_TOMMY]   = { 1.004f, 1.04f,  0.99f,  1.05f,  1.05f },
};
kc_model_t kc_model[KC_COUNT];
kt_mesh_t  kc_capsule[2], kc_item[KI_COUNT][2];

static kb_t *B;

#define P(...) ((const float[3]){ __VA_ARGS__ })
#define TUBE(p, q, a, c, n, m) kb_tube(B, p, q, a, c, n, true, m)
#define PIPE(p, q, a, c, n, m) kb_tube(B, p, q, a, c, n, false, m)

/* the same thing at both sides */
#define BOTH(...) do { for (int side_ = -1; side_ <= 1; side_ += 2) { const float S = (float)side_; (void)S; __VA_ARGS__ } } while (0)

/* --------------------------------------------------------------------------
 * The karts
 * -------------------------------------------------------------------------- */
typedef struct {
    int paint, trim, rim, seat;
    float wb, tr;               /* half the wheelbase, half the track */
    float rf, rr, wf, wr;       /* the wheels' radius and half width */
} kart_t;

static const kart_t KART[KC_COUNT] = {
    [KC_MILA]    = { KM_PINK, KM_WHITE, KM_GOLD, KM_CREAM, 0.72f, 0.62f, 0.27f, 0.33f, 0.13f, 0.18f },
    [KC_GECKO]   = { KM_ORANGE, KM_TEAL, KM_LIME, KM_BROWN, 0.78f, 0.64f, 0.27f, 0.36f, 0.13f, 0.20f },
    [KC_MARTIAN] = { KM_PURPLE, KM_LIME, KM_STEEL, KM_NAVY, 0.72f, 0.64f, 0.28f, 0.32f, 0.14f, 0.18f },
    [KC_ROBOT]   = { KM_STEEL, KM_CYAN, KM_ORANGE, KM_DARK, 0.76f, 0.66f, 0.29f, 0.38f, 0.15f, 0.21f },
    [KC_TOMMY]   = { KM_SKY, KM_WHITE, KM_RED, KM_NAVY, 0.74f, 0.63f, 0.28f, 0.33f, 0.13f, 0.18f },
};

/* what all have: the floor, the axles, the wheel to steer, the seat, the engine */
static void chassis(const kart_t *k)
{
    kb_box(B, -0.02f, 0, 0.20f, k->wb + 0.22f, 0.34f, 0.05f, 0.03f, KM_DARK);
    BOTH(
        TUBE(P(k->wb, 0, k->rf), P(k->wb, S * k->tr, k->rf), 0.045f, 0.045f, 6, KM_STEEL);
        TUBE(P(-k->wb, 0, k->rr), P(-k->wb, S * k->tr, k->rr), 0.055f, 0.055f, 6, KM_STEEL);
    );
    TUBE(P(0.42f, 0, 0.40f), P(0.22f, 0, 0.66f), 0.025f, 0.025f, 5, KM_DARK);
    /* its rim: eight short tubes */
    kb_push(B, 0.21f, 0, 0.67f);
    kb_turn(B, 'y', -38);
    for (int i = 0; i < 8; i++) {
        float a = 6.2831853f * (float)i / 8, b = 6.2831853f * (float)(i + 1) / 8;
        PIPE(P(0, cosf(a) * 0.15f, sinf(a) * 0.15f), P(0, cosf(b) * 0.15f, sinf(b) * 0.15f), 0.024f, 0.024f, 5, KM_BLACK);
    }
    kb_box(B, 0, 0, 0, 0.012f, 0.14f, 0.02f, 0, KM_STEEL);
    kb_pop(B);
    kb_box(B, -0.22f, 0, 0.28f, 0.22f, 0.24f, 0.05f, 0.03f, k->seat);
    kb_push(B, -0.44f, 0, 0.50f);
    kb_turn(B, 'y', -12);
    kb_box(B, 0, 0, 0, 0.05f, 0.24f, 0.24f, 0.04f, k->seat);
    kb_pop(B);
    kb_box(B, -0.72f, 0, 0.42f, 0.17f, 0.22f, 0.14f, 0.04f, KM_GREY);
    BOTH(
        TUBE(P(-0.74f, S * 0.15f, 0.50f), P(-1.06f, S * 0.24f, 0.60f), 0.045f, 0.062f, 8, KM_CHROME);
        TUBE(P(-1.05f, S * 0.237f, 0.597f), P(-1.075f, S * 0.245f, 0.604f), 0.045f, 0.045f, 8, KM_BLACK);
    );
}

static void body_mila(const kart_t *k)
{
    /* a slipper of a car: a round nose with a cat's whiskers and two ears */
    static const kb_sec_t nose[] = { { 0.20f, 0.33f, 0.36f, 0.12f, 0.5f }, { 0.62f, 0.36f, 0.37f, 0.17f, 0.35f }, { 0.92f, 0.33f, 0.30f, 0.15f, 0.2f }, { 1.10f, 0.29f, 0.12f, 0.07f, 0 } };
    kb_hull(B, nose, 4, 12, true, k->paint);
    BOTH(
        static const kb_sec_t pod[] = { { -0.50f, 0.30f, 0.10f, 0.10f, 0.3f }, { -0.20f, 0.31f, 0.17f, 0.14f, 0.3f }, { 0.28f, 0.29f, 0.15f, 0.11f, 0.3f }, { 0.42f, 0.27f, 0.05f, 0.05f, 0 } };
        kb_push(B, 0, S * 0.45f, 0);
        kb_hull(B, pod, 4, 8, true, k->paint);
        kb_pop(B);
        kb_box(B, -0.06f, S * 0.615f, 0.31f, 0.26f, 0.012f, 0.035f, 0, k->trim);
        /* the ears on the nose, and the eyes of the lamps */
        kb_tri(B, P(0.60f, S * 0.30f, 0.46f), P(0.60f, S * 0.10f, 0.50f), P(0.56f, S * 0.25f, 0.70f), true, k->paint);
        kb_tri(B, P(0.615f, S * 0.265f, 0.48f), P(0.615f, S * 0.14f, 0.50f), P(0.585f, S * 0.235f, 0.635f), true, k->trim);
        kb_ball(B, 0.97f, S * 0.17f, 0.37f, 0.06f, 0.065f, 0.065f, 8, KM_GLOW);
    );
    kb_ball(B, 1.10f, 0, 0.31f, 0.035f, 0.05f, 0.035f, 8, KM_ROSE);
    BOTH(
        TUBE(P(1.04f, S * 0.10f, 0.29f), P(1.02f, S * 0.38f, 0.33f), 0.010f, 0.005f, 4, k->trim);
        TUBE(P(1.04f, S * 0.10f, 0.26f), P(1.02f, S * 0.37f, 0.24f), 0.010f, 0.005f, 4, k->trim);
    );
    kb_box(B, -0.86f, 0, 0.70f, 0.09f, 0.46f, 0.025f, 0.02f, k->trim);
    BOTH( kb_box(B, -0.84f, S * 0.30f, 0.58f, 0.03f, 0.02f, 0.11f, 0, k->paint); );
}

static void body_gecko(const kart_t *k)
{
    /* a beach buggy: a flat nose, tubes over it, a surf board at a side */
    static const kb_sec_t nose[] = { { 0.16f, 0.32f, 0.35f, 0.11f, 0.6f }, { 0.60f, 0.35f, 0.33f, 0.13f, 0.5f }, { 1.02f, 0.27f, 0.24f, 0.07f, 0.4f } };
    kb_hull(B, nose, 3, 10, true, k->paint);
    kb_wedge(B, 0.70f, 0, 0.49f, 0.24f, 0.11f, 0.02f, 0.9f, 0.7f, 0, k->trim);
    BOTH(
        kb_wedge(B, -0.10f, S * 0.47f, 0.31f, 0.44f, 0.12f, 0.10f, 0.86f, 0.7f, -0.04f, k->paint);
        TUBE(P(-0.62f, S * 0.30f, 0.40f), P(-0.60f, S * 0.27f, 1.02f), 0.035f, 0.035f, 6, k->trim);
        TUBE(P(-0.60f, S * 0.27f, 1.00f), P(-0.98f, S * 0.24f, 0.55f), 0.03f, 0.03f, 6, k->trim);
        kb_ball(B, 1.00f, S * 0.18f, 0.37f, 0.05f, 0.07f, 0.07f, 8, KM_YELLOW);
        TUBE(P(1.08f, 0, 0.24f), P(1.04f, S * 0.40f, 0.26f), 0.035f, 0.035f, 6, KM_CHROME);
    );
    TUBE(P(-0.60f, -0.29f, 1.02f), P(-0.60f, 0.29f, 1.02f), 0.035f, 0.035f, 6, k->trim);
    /* the board */
    static const kb_sec_t surf[] = { { -0.98f, 0, 0.03f, 0.012f, 0 }, { -0.70f, 0, 0.11f, 0.022f, 0 }, { 0.0f, 0, 0.14f, 0.025f, 0 }, { 0.42f, 0, 0.10f, 0.022f, 0 }, { 0.66f, 0.03f, 0.01f, 0.01f, 0 } };
    kb_push(B, -0.04f, 0.44f, 0.82f);
    kb_turn(B, 'x', 74);
    kb_hull(B, surf, 5, 8, true, KM_CREAM);
    kb_box(B, -0.10f, 0, 0.027f, 0.42f, 0.025f, 0.004f, 0, KM_CORAL);
    kb_box(B, -0.10f, 0, -0.027f, 0.42f, 0.025f, 0.004f, 0, KM_CORAL);
    kb_pop(B);
}

static void body_martian(const kart_t *k)
{
    /* a saucer with wheels: a disc, a ring of lamps, fins */
    kb_push(B, 0.05f, 0, 0.32f);
    kb_scale(B, 1, 0.56f, 1);
    static const float R[5] = { 0.50f, 0.86f, 1.0f, 0.84f, 0.50f }, Z[5] = { -0.12f, -0.07f, 0.02f, 0.10f, 0.15f };
    for (int i = 0; i < 4; i++) PIPE(P(0, 0, Z[i]), P(0, 0, Z[i + 1]), R[i], R[i + 1], 18, i == 1 || i == 2 ? k->paint : KM_STEEL);
    kb_pop(B);
    for (int i = 0; i < 10; i++) {
        float a = 6.2831853f * ((float)i + 0.5f) / 10;
        kb_ball(B, 0.05f + cosf(a) * 0.95f, sinf(a) * 0.53f, 0.37f, 0.04f, 0.04f, 0.04f, 6, i & 1 ? KM_GLOWLIME : KM_GLOW);
    }
    BOTH(
        kb_push(B, -0.86f, S * 0.36f, 0.62f);
        kb_turn(B, 'x', -18 * S);
        kb_wedge(B, 0, 0, 0, 0.20f, 0.022f, 0.20f, 0.45f, 1, -0.16f, k->trim);
        kb_pop(B);
    );
    kb_dome(B, 0.72f, 0, 0.40f, 0.20f, 0.18f, 0.12f, 10, KM_LIME);
}

static void body_robot(const kart_t *k)
{
    /* scrap: plates of three colours, bolts, a big grille, a chimney at each side */
    kb_wedge(B, 0.62f, 0, 0.36f, 0.40f, 0.34f, 0.15f, 0.82f, 0.86f, -0.05f, k->paint);
    kb_box(B, 1.04f, 0, 0.36f, 0.045f, 0.29f, 0.12f, 0.02f, KM_DARK);
    for (int i = -2; i <= 2; i++) kb_box(B, 1.095f, (float)i * 0.105f, 0.36f, 0.015f, 0.022f, 0.10f, 0, KM_CHROME);
    kb_box(B, 0.62f, 0.02f, 0.515f, 0.22f, 0.17f, 0.018f, 0.01f, KM_ORANGE);
    BOTH(
        kb_ball(B, 1.05f, S * 0.36f, 0.42f, 0.06f, 0.075f, 0.075f, 8, KM_GLOW);
        kb_box(B, -0.06f, S * 0.48f, 0.32f, 0.36f, 0.10f, 0.12f, 0.03f, S > 0 ? KM_CORAL : k->paint);
        TUBE(P(-0.56f, S * 0.34f, 0.40f), P(-0.62f, S * 0.36f, 1.02f), 0.05f, 0.06f, 8, KM_CHROME);
        for (int i = 0; i < 3; i++) kb_ball(B, -0.30f + 0.24f * (float)i, S * 0.585f, 0.37f, 0.022f, 0.014f, 0.022f, 6, KM_GREY);
        for (int i = 0; i < 2; i++) kb_ball(B, 0.34f + 0.40f * (float)i, S * 0.30f, 0.50f - 0.02f * (float)i, 0.022f, 0.022f, 0.018f, 6, KM_GREY);
    );
    kb_box(B, -0.86f, 0, 0.62f, 0.06f, 0.38f, 0.07f, 0.02f, KM_YELLOW);
    for (int i = -1; i <= 1; i++) kb_box(B, -0.922f, (float)i * 0.24f, 0.62f, 0.006f, 0.055f, 0.065f, 0, KM_BLACK);
}

static void body_tommy(const kart_t *k)
{
    /* a soap box of his own: a long nose in light blue and white with a sun
     * painted on it, boards at the sides, the bumper a piece of pipe */
    static const kb_sec_t nose[] = { { 0.16f, 0.33f, 0.35f, 0.13f, 0.7f }, { 0.60f, 0.36f, 0.31f, 0.14f, 0.7f }, { 1.02f, 0.30f, 0.22f, 0.10f, 0.6f }, { 1.08f, 0.29f, 0.17f, 0.07f, 0.4f } };
    kb_hull(B, nose, 4, 12, true, k->paint);
    kb_wedge(B, 0.60f, 0, 0.500f, 0.40f, 0.105f, 0.014f, 0.96f, 0.80f, 0, k->trim);
    /* the sun and its rays, lying on the nose */
    kb_push(B, 0.56f, 0, 0.520f);
    kb_ball(B, 0, 0, 0, 0.075f, 0.075f, 0.016f, 10, KM_YELLOW);
    for (int i = 0; i < 8; i++) {
        float a = 0.7853982f * (float)i;
        kb_tri(B, P(cosf(a - 0.3f) * 0.085f, sinf(a - 0.3f) * 0.085f, 0.004f), P(cosf(a + 0.3f) * 0.085f, sinf(a + 0.3f) * 0.085f, 0.004f), P(cosf(a) * 0.135f, sinf(a) * 0.135f, 0.004f), true, KM_GOLD);
    }
    kb_pop(B);
    BOTH(
        kb_box(B, -0.08f, S * 0.47f, 0.35f, 0.40f, 0.035f, 0.10f, 0.012f, KM_WOOD);
        kb_box(B, -0.08f, S * 0.508f, 0.35f, 0.40f, 0.006f, 0.032f, 0, KM_RED);
        kb_ball(B, 0.98f, S * 0.21f, 0.40f, 0.055f, 0.06f, 0.06f, 8, KM_CREAM);
        TUBE(P(1.02f, S * 0.16f, 0.24f), P(1.16f, S * 0.18f, 0.24f), 0.022f, 0.022f, 5, KM_STEEL);
        TUBE(P(-0.62f, S * 0.24f, 0.42f), P(-0.66f, S * 0.24f, 0.86f), 0.028f, 0.028f, 6, KM_STEEL);
    );
    TUBE(P(1.16f, -0.32f, 0.24f), P(1.16f, 0.32f, 0.24f), 0.038f, 0.038f, 7, KM_CHROME);
    TUBE(P(-0.66f, -0.24f, 0.86f), P(-0.66f, 0.24f, 0.86f), 0.028f, 0.028f, 6, KM_STEEL);
    /* his number */
    kb_box(B, -0.93f, 0, 0.58f, 0.020f, 0.20f, 0.13f, 0.012f, KM_WHITE);
    kb_box(B, -0.955f, 0.055f, 0.58f, 0.006f, 0.022f, 0.09f, 0, KM_RED);
    kb_box(B, -0.955f, -0.055f, 0.58f, 0.006f, 0.022f, 0.09f, 0, KM_RED);
}

/* --------------------------------------------------------------------------
 * Who drives. The trunk's origin is the seat; the head's, the neck
 * -------------------------------------------------------------------------- */
/* two arms from the shoulders to the steering wheel, two legs ahead */
static void limbs(int arm, int hand, int leg, int foot, float sh, float shz, float r)
{
    BOTH(
        TUBE(P(0.02f, S * sh, shz), P(0.20f, S * (sh + 0.05f), shz - 0.13f), r, r * 0.9f, 7, arm);
        TUBE(P(0.20f, S * (sh + 0.05f), shz - 0.13f), P(0.40f, S * 0.14f, shz - 0.04f), r * 0.9f, r * 0.75f, 7, arm);
        kb_ball(B, 0.41f, S * 0.14f, shz - 0.03f, r * 1.25f, r * 1.2f, r * 1.2f, 7, hand);
        TUBE(P(0.05f, S * 0.10f, 0.05f), P(0.38f, S * 0.13f, 0.12f), r * 1.35f, r * 1.1f, 7, leg);
        kb_ball(B, 0.45f, S * 0.13f, 0.12f, r * 1.8f, r * 1.3f, r * 1.4f, 7, foot);
    );
}

static void driver_mila(void)
{
    static const kb_sec_t t[] = { { 0.0f, 0.02f, 0.13f, 0.12f, 0 } };
    (void)t;
    kb_ball(B, 0, 0, 0.17f, 0.15f, 0.165f, 0.21f, 10, KM_FUR);
    kb_ball(B, 0.06f, 0, 0.19f, 0.11f, 0.12f, 0.16f, 8, KM_FUR2);
    /* the red collar and its bell */
    kb_push(B, 0.01f, 0, 0.35f);
    kb_scale(B, 1, 1, 0.55f);
    kb_ball(B, 0, 0, 0, 0.125f, 0.13f, 0.07f, 10, KM_RED);
    kb_pop(B);
    kb_ball(B, 0.13f, 0, 0.31f, 0.042f, 0.042f, 0.042f, 8, KM_GOLD);
    limbs(KM_FUR, KM_FUR2, KM_FUR, KM_FUR2, 0.13f, 0.27f, 0.045f);
}

static void head_mila(void)
{
    kb_ball(B, 0, 0, 0.21f, 0.225f, 0.265f, 0.215f, 14, KM_FUR);
    kb_ball(B, 0.13f, 0, 0.14f, 0.11f, 0.13f, 0.08f, 8, KM_FUR2);
    kb_ball(B, 0.232f, 0, 0.165f, 0.018f, 0.026f, 0.018f, 6, KM_ROSE);
    BOTH(
        /* the ears, with their pink inside */
        kb_push(B, 0.0f, S * 0.165f, 0.34f);
        kb_turn(B, 'x', -16 * S);
        kb_wedge(B, 0, 0, 0.09f, 0.045f, 0.095f, 0.11f, 0.2f, 0.05f, 0, KM_FUR);
        kb_wedge(B, 0.03f, 0, 0.075f, 0.022f, 0.062f, 0.08f, 0.2f, 0.05f, -0.012f, KM_ROSE);
        kb_pop(B);
        /* the big amber eyes */
        kb_ball(B, 0.165f, S * 0.105f, 0.225f, 0.06f, 0.072f, 0.078f, 10, KM_AMBER);
        kb_ball(B, 0.205f, S * 0.103f, 0.225f, 0.030f, 0.036f, 0.056f, 8, KM_PUPIL);
        kb_ball(B, 0.232f, S * 0.085f, 0.255f, 0.010f, 0.014f, 0.014f, 5, KM_WHITE);
        TUBE(P(0.19f, S * 0.09f, 0.14f), P(0.16f, S * 0.33f, 0.17f), 0.006f, 0.003f, 3, KM_WHITE);
        TUBE(P(0.19f, S * 0.09f, 0.12f), P(0.16f, S * 0.32f, 0.10f), 0.006f, 0.003f, 3, KM_WHITE);
        /* the bow */
        kb_push(B, 0.02f, 0.13f + S * 0.065f, 0.415f);
        kb_turn(B, 'x', 24 * S - 20);
        kb_ball(B, 0, 0, 0, 0.032f, 0.068f, 0.046f, 8, KM_PINK);
        kb_pop(B);
    );
    kb_ball(B, 0.03f, 0.13f, 0.415f, 0.03f, 0.028f, 0.028f, 6, KM_CORAL);
}

static void extra_mila(void)
{
    /* the tail, up behind the seat */
    float p[3] = { 0, 0, 0 };
    static const float D[6][3] = { { -0.12f, 0, 0.06f }, { -0.12f, 0, 0.12f }, { -0.05f, 0, 0.16f }, { 0.03f, 0, 0.15f }, { 0.10f, 0, 0.10f }, { 0.10f, 0, 0.02f } };
    for (int i = 0; i < 6; i++) {
        float q[3] = { p[0] + D[i][0], p[1] + D[i][1], p[2] + D[i][2] };
        kb_tube(B, p, q, 0.045f, i == 5 ? 0.03f : 0.045f, 7, i == 5, i > 3 ? KM_FUR2 : KM_FUR);
        memcpy(p, q, sizeof p);
    }
}

static void spots(const float (*s)[4], int n)
{
    for (int i = 0; i < n; i++) kb_ball(B, s[i][0], s[i][1], s[i][2], s[i][3], s[i][3], s[i][3] * 0.6f, 6, KM_SPOT);
}

static void driver_gecko(void)
{
    kb_ball(B, 0, 0, 0.18f, 0.14f, 0.165f, 0.22f, 10, KM_GECKO);
    kb_ball(B, 0.05f, 0, 0.17f, 0.115f, 0.125f, 0.19f, 8, KM_GECKO2);
    limbs(KM_GECKO, KM_GECKO2, KM_GECKO, KM_GECKO2, 0.13f, 0.28f, 0.043f);
    static const float s[][4] = { { -0.12f, 0.05f, 0.26f, 0.034f }, { -0.13f, -0.05f, 0.17f, 0.03f }, { -0.11f, 0.09f, 0.12f, 0.028f }, { -0.08f, -0.11f, 0.28f, 0.03f } };
    spots(s, 4);
}

static void head_gecko(void)
{
    /* wide and flat, the snout ahead, the eyes at the sides over it */
    static const kb_sec_t h[] = { { -0.20f, 0.13f, 0.06f, 0.05f, 0 }, { -0.13f, 0.15f, 0.17f, 0.12f, 0 }, { 0.02f, 0.16f, 0.235f, 0.145f, 0 }, { 0.17f, 0.14f, 0.20f, 0.115f, 0 }, { 0.29f, 0.12f, 0.12f, 0.075f, 0 }, { 0.335f, 0.11f, 0.04f, 0.03f, 0 } };
    kb_hull(B, h, 6, 12, true, KM_GECKO);
    static const kb_sec_t j[] = { { -0.02f, 0.085f, 0.18f, 0.075f, 0 }, { 0.17f, 0.085f, 0.185f, 0.075f, 0 }, { 0.30f, 0.09f, 0.10f, 0.05f, 0 }, { 0.335f, 0.095f, 0.03f, 0.02f, 0 } };
    kb_hull(B, j, 4, 10, true, KM_GECKO2);
    BOTH(
        kb_ball(B, 0.065f, S * 0.175f, 0.255f, 0.078f, 0.07f, 0.078f, 10, KM_GECKO);
        kb_ball(B, 0.10f, S * 0.198f, 0.262f, 0.055f, 0.052f, 0.060f, 10, KM_AMBER);
        kb_ball(B, 0.132f, S * 0.215f, 0.264f, 0.022f, 0.030f, 0.046f, 8, KM_PUPIL);
        kb_ball(B, 0.150f, S * 0.218f, 0.285f, 0.008f, 0.012f, 0.012f, 5, KM_WHITE);
        kb_ball(B, 0.325f, S * 0.035f, 0.135f, 0.010f, 0.010f, 0.010f, 5, KM_SPOT);
    );
    static const float s[][4] = { { -0.06f, 0.05f, 0.295f, 0.036f }, { -0.10f, -0.07f, 0.265f, 0.034f }, { 0.04f, -0.03f, 0.302f, 0.032f }, { 0.16f, 0.05f, 0.255f, 0.026f }, { 0.19f, -0.06f, 0.236f, 0.024f }, { -0.15f, 0.03f, 0.24f, 0.026f }, { -0.09f, 0.14f, 0.24f, 0.026f } };
    spots(s, 7);
}

static void extra_gecko(void)
{
    static const kb_sec_t t[] = { { 0.02f, 0, 0.07f, 0.07f, 0 }, { -0.16f, 0.02f, 0.105f, 0.10f, 0 }, { -0.36f, 0.09f, 0.10f, 0.095f, 0 }, { -0.54f, 0.20f, 0.06f, 0.055f, 0 }, { -0.66f, 0.32f, 0.015f, 0.015f, 0 } };
    kb_hull(B, t, 5, 8, true, KM_GECKO);
    static const float s[][4] = { { -0.14f, 0.03f, 0.115f, 0.035f }, { -0.26f, -0.03f, 0.15f, 0.034f }, { -0.38f, 0.03f, 0.185f, 0.032f }, { -0.50f, -0.01f, 0.235f, 0.026f } };
    spots(s, 4);
}

static void driver_martian(void)
{
    kb_ball(B, 0, 0, 0.18f, 0.15f, 0.17f, 0.21f, 10, KM_SUIT);
    kb_box(B, 0.135f, 0, 0.20f, 0.02f, 0.07f, 0.05f, 0.012f, KM_PURPLE);
    kb_ball(B, 0.158f, 0.03f, 0.21f, 0.012f, 0.018f, 0.018f, 5, KM_GLOWRED);
    kb_ball(B, 0.158f, -0.03f, 0.21f, 0.012f, 0.018f, 0.018f, 5, KM_GLOWLIME);
    BOTH( TUBE(P(-0.16f, S * 0.07f, 0.08f), P(-0.16f, S * 0.07f, 0.34f), 0.05f, 0.05f, 8, KM_ORANGE); );
    limbs(KM_SUIT, KM_MARTIAN, KM_SUIT, KM_PURPLE, 0.135f, 0.28f, 0.045f);
    kb_push(B, 0, 0, 0.37f);
    PIPE(P(0, 0, -0.02f), P(0, 0, 0.03f), 0.15f, 0.15f, 12, KM_STEEL);
    kb_pop(B);
}

static void head_martian(void)
{
    /* a head wide above, three eyes, two antennae; the glass is a ring and
     * its shine: a bubble one sees through */
    static const kb_sec_t dummy[1] = { { 0, 0, 0, 0, 0 } };
    (void)dummy;
    kb_ball(B, 0, 0, 0.13f, 0.14f, 0.15f, 0.13f, 10, KM_MARTIAN);
    kb_ball(B, 0, 0, 0.25f, 0.185f, 0.225f, 0.15f, 12, KM_MARTIAN);
    static const float E[3][3] = { { 0.150f, 0.115f, 0.25f }, { 0.150f, -0.115f, 0.25f }, { 0.165f, 0, 0.32f } };
    for (int i = 0; i < 3; i++) {
        float r = i == 2 ? 0.050f : 0.060f;
        kb_ball(B, E[i][0], E[i][1], E[i][2], r, r, r, 8, KM_WHITE);
        kb_ball(B, E[i][0] + r * 0.72f, E[i][1] * 0.97f, E[i][2], r * 0.40f, r * 0.52f, r * 0.52f, 7, KM_PUPIL);
    }
    kb_ball(B, 0.13f, 0, 0.10f, 0.03f, 0.055f, 0.014f, 6, KM_SPOT);
    BOTH(
        TUBE(P(0, S * 0.09f, 0.37f), P(-0.03f, S * 0.16f, 0.56f), 0.014f, 0.010f, 5, KM_MARTIAN);
        kb_ball(B, -0.03f, S * 0.163f, 0.585f, 0.036f, 0.036f, 0.036f, 7, KM_GLOWLIME);
    );
}

static void driver_robot(void)
{
    kb_wedge(B, 0, 0, 0.19f, 0.13f, 0.17f, 0.18f, 1.1f, 1.18f, 0, KM_WHITE);
    kb_ball(B, 0.135f, 0, 0.22f, 0.03f, 0.065f, 0.065f, 10, KM_GLOW);
    kb_box(B, 0.02f, 0, 0.385f, 0.08f, 0.08f, 0.025f, 0, KM_DARK);
    BOTH( kb_ball(B, 0, S * 0.225f, 0.31f, 0.075f, 0.07f, 0.075f, 8, KM_CORAL); );
    limbs(KM_GREY, KM_DARK, KM_GREY, KM_CORAL, 0.20f, 0.29f, 0.042f);
}

static void head_robot(void)
{
    /* a tin with a visor, an ear at each side, a crooked aerial */
    kb_box(B, 0, 0, 0.19f, 0.17f, 0.205f, 0.155f, 0.05f, KM_WHITE);
    kb_box(B, 0.155f, 0, 0.21f, 0.03f, 0.165f, 0.075f, 0.025f, KM_VISOR);
    BOTH(
        kb_ball(B, 0.186f, S * 0.075f, 0.215f, 0.012f, 0.034f, 0.044f, 8, KM_GLOW);
        TUBE(P(0, S * 0.19f, 0.20f), P(0, S * 0.245f, 0.20f), 0.065f, 0.05f, 8, KM_CORAL);
    );
    kb_box(B, 0.172f, 0, 0.085f, 0.006f, 0.075f, 0.016f, 0, KM_DARK);
    kb_box(B, -0.02f, 0.07f, 0.348f, 0.07f, 0.07f, 0.012f, 0, KM_ORANGE);
    TUBE(P(-0.05f, -0.09f, 0.33f), P(-0.07f, -0.10f, 0.45f), 0.012f, 0.012f, 5, KM_STEEL);
    TUBE(P(-0.07f, -0.10f, 0.45f), P(-0.04f, -0.13f, 0.55f), 0.012f, 0.009f, 5, KM_STEEL);
    kb_ball(B, -0.04f, -0.13f, 0.57f, 0.032f, 0.032f, 0.032f, 7, KM_GLOWRED);
}

static void driver_tommy(void)
{
    /* the light blue shirt with its white band */
    kb_ball(B, 0, 0, 0.18f, 0.135f, 0.165f, 0.21f, 10, KM_SKY);
    kb_push(B, 0, 0, 0.19f);
    PIPE(P(0, 0, -0.045f), P(0, 0, 0.045f), 0.168f, 0.166f, 12, KM_WHITE);
    kb_pop(B);
    kb_ball(B, 0.165f, 0, 0.19f, 0.012f, 0.030f, 0.030f, 8, KM_YELLOW);
    TUBE(P(0, 0, 0.34f), P(0, 0, 0.42f), 0.055f, 0.055f, 8, KM_SKIN);
    limbs(KM_SKIN, KM_SKIN, KM_NAVY, KM_RED, 0.135f, 0.29f, 0.043f);
    BOTH( kb_ball(B, 0.04f, S * 0.150f, 0.285f, 0.066f, 0.062f, 0.066f, 8, KM_SKY); );
}

static void head_tommy(void)
{
    kb_ball(B, 0, 0, 0.20f, 0.195f, 0.205f, 0.200f, 14, KM_SKIN);
    /* the hair behind and at the temples, and the red cap over it */
    kb_ball(B, -0.055f, 0, 0.215f, 0.180f, 0.215f, 0.175f, 12, KM_BROWN);
    kb_dome(B, -0.01f, 0, 0.245f, 0.222f, 0.228f, 0.185f, 14, KM_RED);
    PIPE(P(-0.01f, 0, 0.225f), P(-0.01f, 0, 0.262f), 0.226f, 0.228f, 14, KM_RED);
    kb_wedge(B, 0.235f, 0, 0.250f, 0.115f, 0.155f, 0.014f, 0.96f, 0.94f, 0, KM_CORAL);
    kb_ball(B, -0.01f, 0, 0.432f, 0.026f, 0.026f, 0.014f, 6, KM_WHITE);
    BOTH(
        kb_ball(B, 0.0f, S * 0.205f, 0.180f, 0.036f, 0.026f, 0.046f, 7, KM_SKIN);
        kb_ball(B, 0.168f, S * 0.074f, 0.188f, 0.028f, 0.036f, 0.044f, 8, KM_WHITE);
        kb_ball(B, 0.187f, S * 0.070f, 0.186f, 0.014f, 0.022f, 0.030f, 7, KM_PUPIL);
        kb_box(B, 0.186f, S * 0.074f, 0.240f, 0.008f, 0.034f, 0.008f, 0, KM_BROWN);
    );
    kb_ball(B, 0.196f, 0, 0.145f, 0.022f, 0.020f, 0.018f, 6, KM_SKIN);
    kb_ball(B, 0.166f, 0, 0.088f, 0.020f, 0.050f, 0.012f, 7, KM_CORAL);
}

/* the whole of it with few triangles, for far away and the split screen's */
static void far_kart(int c)
{
    static const int SK[KC_COUNT] = { KM_FUR, KM_GECKO, KM_MARTIAN, KM_WHITE, KM_SKIN }, TR[KC_COUNT] = { KM_FUR, KM_GECKO, KM_SUIT, KM_GREY, KM_SKY };
    const kart_t *k = &KART[c];
    kb_wedge(B, 0.55f, 0, 0.32f, 0.50f, 0.34f, 0.15f, 0.7f, 0.8f, -0.06f, k->paint);
    kb_wedge(B, -0.10f, 0, 0.29f, 0.42f, 0.58f, 0.11f, 0.9f, 0.9f, 0, k->paint);
    kb_box(B, -0.74f, 0, 0.44f, 0.20f, 0.26f, 0.15f, 0, KM_GREY);
    kb_box(B, -0.88f, 0, 0.66f, 0.07f, 0.44f, 0.04f, 0, k->trim);
    BOTH(
        kb_push(B, k->wb, S * k->tr, k->rf);
        kb_scale(B, 1, 1, 1);
        TUBE(P(0, -k->wf, 0), P(0, k->wf, 0), k->rf, k->rf, 8, KM_TYRE);
        kb_pop(B);
        kb_push(B, -k->wb, S * k->tr, k->rr);
        TUBE(P(0, -k->wr, 0), P(0, k->wr, 0), k->rr, k->rr, 8, KM_TYRE);
        kb_pop(B);
    );
    kb_ball(B, -0.18f, 0, 0.50f, 0.16f, 0.19f, 0.22f, 6, TR[c]);
    kb_ball(B, -0.16f, 0, 0.92f, 0.22f, 0.25f, 0.20f, 8, SK[c]);
    if (c == KC_MILA) BOTH( kb_wedge(B, -0.16f, S * 0.16f, 1.12f, 0.05f, 0.09f, 0.10f, 0.2f, 0.1f, 0, KM_FUR); );
    if (c == KC_MARTIAN) BOTH( kb_ball(B, -0.18f, S * 0.16f, 1.28f, 0.05f, 0.05f, 0.05f, 5, KM_GLOWLIME); );
    if (c == KC_TOMMY) kb_dome(B, -0.16f, 0, 0.95f, 0.24f, 0.26f, 0.20f, 8, KM_RED);
    if (c == KC_ROBOT) kb_box(B, 0.03f, 0, 0.94f, 0.02f, 0.16f, 0.07f, 0, KM_VISOR);
}

static bool make_kart(int c)
{
    static void (*const BODY[KC_COUNT])(const kart_t *) = { body_mila, body_gecko, body_martian, body_robot, body_tommy };
    static void (*const DRV[KC_COUNT])(void) = { driver_mila, driver_gecko, driver_martian, driver_robot, driver_tommy };
    static void (*const HEAD[KC_COUNT])(void) = { head_mila, head_gecko, head_martian, head_robot, head_tommy };
    static void (*const EXT[KC_COUNT])(void) = { extra_mila, extra_gecko, NULL, NULL, NULL };
    const kart_t *k = &KART[c];
    kc_model_t *m = &kc_model[c];
    for (int l = 0; l < 2; l++) {
        kc_parts_t *q = &m->part[l];
        B->coarse = l > 0;
        kb_begin(B);
        chassis(k);
        BODY[c](k);
        if (!kb_end(B, &q->body)) return false;
        kb_begin(B);
        DRV[c]();
        if (!kb_end(B, &q->driver)) return false;
        kb_begin(B);
        HEAD[c]();
        if (!kb_end(B, &q->head)) return false;
        if (EXT[c]) {
            kb_begin(B);
            EXT[c]();
            if (!kb_end(B, &q->extra)) return false;
        }
        for (int i = 0; i < 2; i++) {
            kb_begin(B);
            kb_wheel(B, i ? k->rr : k->rf, i ? k->wr : k->wf, 14, k->rim);
            if (!kb_end(B, &q->wheel[i])) return false;
        }
    }
    B->coarse = false;
    for (int i = 0; i < 2; i++) {
        m->wx[i] = i ? -k->wb : k->wb;
        m->wy[i] = k->tr;
        m->wr[i] = i ? k->rr : k->rf;
    }
    kb_begin(B);
    far_kart(c);
    if (!kb_end(B, &m->far)) return false;
    m->seat[0] = -0.20f;
    m->seat[2] = 0.32f;
    m->neck[0] = -0.17f;
    m->neck[2] = c == KC_ROBOT ? 0.72f : 0.70f;
    m->tail[0] = c == KC_GECKO ? -0.44f : -0.46f;
    m->tail[2] = c == KC_GECKO ? 0.66f : 0.60f;
    for (int i = 0; i < 2; i++) {
        m->pipe[i][0] = -1.10f;
        m->pipe[i][1] = i ? 0.25f : -0.25f;
        m->pipe[i][2] = 0.61f;
    }
    return true;
}

/* --------------------------------------------------------------------------
 * The props, a metre tall
 * -------------------------------------------------------------------------- */
static kt_mesh_t s_prop[KP_KINDS][3][2];

/* a frond: a strip that rises and falls, folded along its middle */
static void frond(float yaw, float len, float drop, int parts, int mat)
{
    kb_push(B, 0, 0, 0);
    kb_turn(B, 'z', yaw);
    float px = 0, pz = 0, pw = 0.02f;
    for (int i = 1; i <= parts; i++) {
        float t = (float)i / (float)parts, x = len * t * (1 - 0.18f * t), z = 0.13f * sinf(t * 2.2f) - drop * t * t, w = i == parts ? 0.0f : 0.085f * sinf(0.5f + t * 2.0f);
        kb_quad(B, P(px, 0, pz), P(px, -pw, pz - pw * 0.55f), P(x, -w, z - w * 0.55f), P(x, 0, z), true, mat);
        kb_quad(B, P(px, pw, pz - pw * 0.55f), P(px, 0, pz), P(x, 0, z), P(x, w, z - w * 0.55f), true, mat);
        px = x;
        pz = z;
        pw = w;
    }
    kb_pop(B);
}

static void palm(int var, bool far, float lean)
{
    float p[3] = { 0, 0, -0.03f };
    int n = far ? 2 : 4;
    float bend = lean * (0.7f + 0.3f * (float)var);
    for (int i = 1; i <= n; i++) {
        float t = (float)i / (float)n;
        float q[3] = { bend * t * t, 0, 0.80f * t };
        kb_tube(B, p, q, 0.036f - 0.012f * (t - 1.0f / (float)n), 0.036f - 0.012f * t, far ? 4 : 6, false, i & 1 ? KM_TRUNK : KM_TAN);
        memcpy(p, q, sizeof p);
    }
    kb_push(B, p[0], p[1], p[2]);
    int f = far ? 6 : 9;
    for (int i = 0; i < f; i++)
        frond(360.0f * (float)i / (float)f + (float)(var * 17 + (i * 37) % 19), 0.46f + 0.05f * (float)((i * 7) % 3), 0.20f + 0.09f * (float)((i * 5) % 3), far ? 2 : 4, (i + var) % 3 ? KM_FROND : KM_FROND2);
    if (!far)
        for (int i = 0; i < 3; i++) kb_ball(B, 0.04f * cosf((float)i * 2.1f), 0.04f * sinf((float)i * 2.1f), -0.03f, 0.03f, 0.03f, 0.034f, 6, KM_COCO);
    kb_pop(B);
}

static void rock(int var, bool far)
{
    /* a ball with its corners moved */
    int a = B->nv;
    kb_ball(B, 0, 0, 0.32f, 0.72f, 0.62f, 0.62f, far ? 6 : 9, KM_STONE);
    for (int i = a; i < B->nv; i++) {
        kt_mvtx_t *v = &B->v[i];
        float k = 0.74f + 0.55f * kx_noise(v->x * 2.3f + (float)var * 9 + 20, v->y * 2.3f + v->z * 3.1f + 20, 0, 5);
        v->x *= k;
        v->y *= k;
        v->z = v->z * k - 0.05f;
        v->nx = (int8_t)kt_clamp((float)v->nx * (1.6f - k * 0.6f), -126, 126);
    }
}

static void bush(int var, bool far)
{
    int n = far ? 2 : 4;
    for (int i = 0; i < n; i++) {
        float a = (float)(i * 2 + var) * 1.7f, r = i ? 0.36f : 0;
        kb_ball(B, cosf(a) * r, sinf(a) * r, i ? 0.32f : 0.52f, 0.46f - 0.06f * (float)(i & 1), 0.46f, i ? 0.36f : 0.46f, far ? 5 : 7, (i + var) & 1 ? KM_LEAF : KM_FROND);
    }
    if (var == 1 && !far)
        for (int i = 0; i < 6; i++) kb_ball(B, 0.42f * cosf((float)i * 1.05f), 0.42f * sinf((float)i * 1.05f), 0.66f + 0.1f * (float)(i & 1), 0.07f, 0.07f, 0.07f, 5, i & 1 ? KM_CORAL : KM_YELLOW);
}

/* a sloop, its mast a metre over the water: the hull in proportion */
static void boat(int var, bool far)
{
    static const kb_sec_t h[] = { { -0.52f, 0.10f, 0.14f, 0.07f, 0.3f }, { -0.30f, 0.07f, 0.18f, 0.10f, 0.2f }, { 0.12f, 0.07f, 0.17f, 0.10f, 0.1f }, { 0.44f, 0.11f, 0.08f, 0.08f, 0 }, { 0.62f, 0.15f, 0.01f, 0.03f, 0 } };
    static const int HC[3] = { KM_WOOD, KM_TEAL, KM_CORAL };
    kb_hull(B, h, 5, far ? 6 : 10, true, HC[var]);
    kb_box(B, -0.05f, 0, 0.165f, 0.42f, 0.13f, 0.012f, 0, KM_CREAM);
    TUBE(P(0.05f, 0, 0.12f), P(0.05f, 0, 1.0f), 0.016f, 0.010f, 5, KM_WOOD2);
    kb_tri(B, P(0.02f, 0, 0.94f), P(0.02f, 0, 0.27f), P(-0.50f, 0.07f, 0.29f), true, KM_SAIL);
    kb_tri(B, P(0.08f, 0, 0.86f), P(0.58f, 0, 0.24f), P(0.09f, -0.05f, 0.27f), true, var == 1 ? KM_CORAL : KM_SAIL);
    kb_tri(B, P(0.05f, 0, 1.0f), P(0.05f, 0, 0.92f), P(-0.12f, 0.02f, 0.96f), true, KM_RED);
}

static void barrel(bool far)
{
    static const kb_sec_t s[] = { { 0, 0, 0.30f, 0.30f, 0 }, { 0.22f, 0, 0.37f, 0.37f, 0 }, { 0.5f, 0, 0.395f, 0.395f, 0 }, { 0.78f, 0, 0.37f, 0.37f, 0 }, { 1.0f, 0, 0.30f, 0.30f, 0 } };
    kb_push(B, 0, 0, 0);
    kb_turn(B, 'y', -90);
    kb_hull(B, s, 5, far ? 6 : 10, true, KM_WOOD);
    kb_pop(B);
    if (!far)
        for (int i = 0; i < 2; i++) PIPE(P(0, 0, i ? 0.72f : 0.20f), P(0, 0, i ? 0.80f : 0.28f), 0.385f, 0.385f, 10, KM_DARK);
}

static void crate(bool far)
{
    kb_box(B, 0, 0, 0.45f, 0.44f, 0.44f, 0.45f, 0, KM_WOOD);
    if (far) return;
    for (int i = 0; i < 2; i++) {
        float z = i ? 0.84f : 0.06f;
        kb_box(B, 0, 0, z, 0.48f, 0.48f, 0.06f, 0, KM_WOOD2);
    }
    BOTH( kb_box(B, S * 0.44f, S * 0.44f, 0.45f, 0.05f, 0.05f, 0.40f, 0, KM_WOOD2); kb_box(B, -S * 0.44f, S * 0.44f, 0.45f, 0.05f, 0.05f, 0.40f, 0, KM_WOOD2); );
}

static void buoy(void)
{
    TUBE(P(0, 0, -0.2f), P(0, 0, 0.35f), 0.42f, 0.36f, 9, KM_CORAL);
    TUBE(P(0, 0, 0.35f), P(0, 0, 0.95f), 0.20f, 0.06f, 7, KM_WHITE);
    kb_ball(B, 0, 0, 1.0f, 0.10f, 0.10f, 0.10f, 7, KM_GLOWRED);
}

/* a needle of rock in layers */
static void spire(int var, bool far)
{
    static const int M[3] = { KM_STONE, KM_LEAF, KM_FROND };
    int n = far ? 3 : 6, sides = far ? 5 : 8;
    float px = 0, pr = 0.26f, pz = -0.05f;
    for (int i = 1; i <= n; i++) {
        float t = (float)i / (float)n, w = kx_noise(t * 5 + (float)var * 7, 3.3f, 0, 9);
        float z = t * 0.98f, rr = (0.23f - 0.13f * t) * (0.72f + 0.60f * w) + (i == n ? 0.02f : 0), x = 0.06f * (w - 0.5f) * t;
        kb_tube(B, P(px, 0, pz), P(x, 0, z), pr, rr, sides, i == n, M[(i + var) % 3]);
        px = x;
        pr = rr * 1.10f;
        pz = z;
    }
}

static void crystal(int var, bool far)
{
    static const int M[3][2] = { { KM_CYAN, KM_GLOW }, { KM_PURPLE, KM_PINK }, { KM_TEAL, KM_GLOWLIME } };
    int n = far ? 2 : 5;
    for (int i = 0; i < n; i++) {
        float a = (float)i * 2.4f + (float)var, l = i ? 0.45f + 0.12f * (float)(i % 3) : 0.95f, q = i ? 0.42f : 0.06f, w = i ? 0.075f : 0.12f;
        float d[3] = { cosf(a) * q, sinf(a) * q, 1 }, e = l * 0.72f;
        TUBE(P(d[0] * 0.2f, d[1] * 0.2f, -0.05f), P(d[0] * e, d[1] * e, e), w, w * 1.1f, 6, M[var][i & 1]);
        TUBE(P(d[0] * e, d[1] * e, e), P(d[0] * l, d[1] * l, l), w * 1.1f, 0.005f, 6, M[var][i & 1]);
    }
}

static void dish(bool far)
{
    TUBE(P(0, 0, -0.05f), P(0, 0, 0.55f), 0.05f, 0.03f, 6, KM_STEEL);
    BOTH( TUBE(P(0.12f, S * 0.12f, -0.05f), P(0, 0, 0.30f), 0.016f, 0.016f, 4, KM_GREY); );
    kb_push(B, 0, 0, 0.62f);
    kb_turn(B, 'y', 38);
    static const float R[4] = { 0.05f, 0.20f, 0.31f, 0.38f }, Z[4] = { 0, 0.03f, 0.09f, 0.17f };
    for (int i = 0; i < 3; i++) {
        kb_tube(B, P(0, 0, Z[i]), P(0, 0, Z[i + 1]), R[i], R[i + 1], far ? 7 : 12, false, KM_WHITE);
        /* its inside: the same, seen from the other side */
        kb_tube(B, P(0, 0, Z[i + 1] + 0.006f), P(0, 0, Z[i] + 0.006f), R[i + 1], R[i], far ? 7 : 12, false, KM_STEEL);
    }
    TUBE(P(0, 0, 0), P(0, 0, 0.30f), 0.012f, 0.012f, 4, KM_GREY);
    kb_ball(B, 0, 0, 0.31f, 0.035f, 0.035f, 0.035f, 6, KM_GLOWRED);
    kb_pop(B);
}

static void saucer(int var, bool far)
{
    static const int M[3] = { KM_STEEL, KM_PURPLE, KM_TEAL };
    static const float R[5] = { 0.16f, 0.40f, 0.50f, 0.36f, 0.20f }, Z[5] = { 0, 0.06f, 0.14f, 0.23f, 0.27f };
    int n = far ? 8 : 16;
    for (int i = 0; i < 4; i++) PIPE(P(0, 0, Z[i]), P(0, 0, Z[i + 1]), R[i], R[i + 1], n, i == 1 || i == 2 ? M[var] : KM_GREY);
    kb_dome(B, 0, 0, 0.25f, 0.21f, 0.21f, 0.20f, far ? 6 : 10, KM_GLASS);
    kb_ball(B, 0, 0, 0.02f, 0.17f, 0.17f, 0.03f, 8, KM_GLOW);
    for (int i = 0; i < (far ? 4 : 9); i++) {
        float a = 6.2831853f * (float)i / (far ? 4 : 9);
        kb_ball(B, 0.48f * cosf(a), 0.48f * sinf(a), 0.14f, 0.03f, 0.03f, 0.03f, 5, i & 1 ? KM_GLOWLIME : KM_GLOWRED);
    }
}

static void tyres(int var, bool far)
{
    int n = 3, s = far ? 7 : 12;
    for (int i = 0; i < n; i++) {
        float z0 = (float)i * 0.32f, x = 0.04f * (float)((i * 5 + var) % 3 - 1), y = 0.04f * (float)((i * 7 + var) % 3 - 1);
        kb_push(B, x, y, z0);
        PIPE(P(0, 0, 0), P(0, 0, 0.09f), 0.33f, 0.42f, s, KM_TYRE);
        PIPE(P(0, 0, 0.09f), P(0, 0, 0.22f), 0.42f, 0.42f, s, i == var ? KM_RED : i == 2 ? KM_WHITE : KM_TYRE);
        PIPE(P(0, 0, 0.22f), P(0, 0, 0.31f), 0.42f, 0.33f, s, KM_TYRE);
        if (i == n - 1) {
            PIPE(P(0, 0, 0.31f), P(0, 0, 0.311f), 0.33f, 0.20f, s, KM_TYRE);
            PIPE(P(0, 0, 0.31f), P(0, 0, 0.05f), 0.20f, 0.18f, s, KM_BLACK);
        }
        kb_pop(B);
    }
}

/* scrap: plates, boxes, a wheel, pipes, one over another */
static void heap(int var, bool far)
{
    static const int M[8] = { KM_STONE, KM_CORAL, KM_GREY, KM_TEAL, KM_STONE, KM_GOLD, KM_DARK, KM_STEEL };
    int n = far ? 5 : 13;
    for (int i = 0; i < n; i++) {
        float a = (float)(i * 2 + var) * 2.39f, k = 1 - (float)i / (float)n, q = 0.52f * k * (0.5f + 0.5f * kx_noise((float)i * 1.7f, (float)var, 0, 3));
        float s = far ? 0.30f : 0.15f + 0.13f * kx_noise((float)i * 2.9f, (float)var + 4, 0, 4);
        kb_push(B, cosf(a) * q, sinf(a) * q, 0.10f + 0.72f * (1 - k));
        kb_turn(B, 'z', a * 40);
        kb_turn(B, 'x', 24.0f * sinf(a * 3));
        kb_turn(B, 'y', 20.0f * cosf(a * 5));
        if (i % 4 == 3 && !far) TUBE(P(-s * 1.6f, 0, 0), P(s * 1.6f, 0, 0.08f), 0.045f, 0.045f, 6, M[(i + var) & 7]);
        else if (i % 5 == 2 && !far) TUBE(P(0, -0.06f, 0), P(0, 0.06f, 0), 0.17f, 0.17f, 9, KM_TYRE);
        else kb_box(B, 0, 0, 0, s * 1.3f, s, s * (i & 1 ? 0.35f : 0.8f), 0, M[(i * 3 + var) & 7]);
        kb_pop(B);
    }
}

static void lamp(void)
{
    TUBE(P(0, 0, -0.05f), P(0, 0, 0.90f), 0.016f, 0.010f, 6, KM_DARK);
    TUBE(P(0, 0, 0.89f), P(0.14f, 0, 0.965f), 0.010f, 0.008f, 5, KM_DARK);
    kb_box(B, 0.18f, 0, 0.965f, 0.055f, 0.028f, 0.012f, 0, KM_DARK);
    kb_box(B, 0.18f, 0, 0.950f, 0.045f, 0.022f, 0.006f, 0, KM_YELLOW);
    kb_box(B, 0, 0, 0.0f, 0.045f, 0.045f, 0.05f, 0, KM_GREY);
}

static void mush(int var, bool far)
{
    static const int M[3] = { KM_CORAL, KM_PURPLE, KM_TEAL };
    static const int G[3] = { KM_GLOWRED, KM_GLOW, KM_GLOWLIME };
    int n = far ? 7 : 12;
    TUBE(P(0, 0, -0.05f), P(0.02f, 0, 0.35f), 0.105f, 0.070f, far ? 5 : 8, KM_CREAM);
    PIPE(P(0.02f, 0, 0.35f), P(0.03f, 0, 0.62f), 0.070f, 0.080f, far ? 5 : 8, KM_CREAM);
    kb_dome(B, 0.03f, 0, 0.60f, 0.42f, 0.42f, 0.38f, n, M[var]);
    /* the under side gives light */
    PIPE(P(0.03f, 0, 0.60f), P(0.03f, 0, 0.625f), 0.42f, 0.09f, n, KM_CREAM);
    kb_tube(B, P(0.03f, 0, 0.625f), P(0.03f, 0, 0.60f), 0.09f, 0.41f, n, false, G[var]);
    if (!far)
        for (int i = 0; i < 7; i++) {
            float a = (float)i * 2.4f, e = i ? 0.55f + 0.35f * (float)(i % 3) / 2 : 1.5f, c = cosf(e) * 0.42f;
            kb_ball(B, 0.03f + cosf(a) * c, sinf(a) * c, 0.60f + sinf(e) * 0.38f, 0.06f, 0.06f, 0.045f, 6, KM_WHITE);
        }
}

static void flower(int var, bool far)
{
    static const int M[3] = { KM_PINK, KM_WHITE, KM_YELLOW };
    TUBE(P(0, 0, -0.03f), P(0.04f, 0, 0.45f), 0.018f, 0.015f, far ? 3 : 5, KM_LEAF);
    PIPE(P(0.04f, 0, 0.45f), P(0, 0, 0.86f), 0.015f, 0.013f, far ? 3 : 5, KM_LEAF);
    BOTH( kb_quad(B, P(0.03f, 0, 0.22f), P(0.10f, S * 0.12f, 0.36f), P(0.04f, S * 0.26f, 0.42f), P(-0.02f, S * 0.12f, 0.34f), true, KM_FROND); );
    kb_push(B, 0, 0, 0.88f);
    kb_turn(B, 'y', 34);
    int n = far ? 5 : 8;
    for (int i = 0; i < n; i++) {
        float a = 6.2831853f * (float)i / (float)n, w = 3.0f / (float)n, c = cosf(a), s = sinf(a);
        kb_quad(B, P(c * 0.05f, s * 0.05f, 0), P(cosf(a - w * 0.55f) * 0.17f, sinf(a - w * 0.55f) * 0.17f, 0.04f), P(c * 0.27f, s * 0.27f, 0.02f), P(cosf(a + w * 0.55f) * 0.17f, sinf(a + w * 0.55f) * 0.17f, 0.04f), true, M[var]);
    }
    kb_ball(B, 0, 0, 0.02f, 0.075f, 0.075f, 0.045f, far ? 5 : 8, var == 2 ? KM_BROWN : KM_GOLD);
    kb_pop(B);
}

static void blades(int var, bool far)
{
    int n = far ? 4 : 8, parts = far ? 2 : 3;
    for (int i = 0; i < n; i++) {
        float a = (float)i * 2.4f + (float)var, c = cosf(a), s = sinf(a), l = 0.65f + 0.35f * kx_noise((float)i * 1.3f, (float)var, 0, 6), b = 0.12f + 0.24f * (float)(i % 3) / 2;
        float w = 0.040f, px = c * 0.10f, py = s * 0.10f, pz = -0.03f, pw = w;
        for (int k = 1; k <= parts; k++) {
            float t = (float)k / (float)parts, x = c * (0.10f + b * t * t), y = s * (0.10f + b * t * t), z = l * t, q = k == parts ? 0 : w * (1.15f - t * 0.6f);
            kb_quad(B, P(px + s * pw, py - c * pw, pz), P(x + s * q, y - c * q, z), P(x - s * q, y + c * q, z), P(px - s * pw, py + c * pw, pz), true, i & 1 ? KM_FROND : KM_FROND2);
            px = x;
            py = y;
            pz = z;
            pw = q;
        }
    }
}

static void lily(int var, bool far)
{
    int n = far ? 7 : 14;
    for (int i = 0; i < n - 1; i++) {
        float a = 6.2831853f * (float)i / (float)n, b = 6.2831853f * (float)(i + 1) / (float)n;
        kb_tri(B, P(0, 0, 0.05f), P(cosf(a) * 0.5f, sinf(a) * 0.5f, 0.055f), P(cosf(b) * 0.5f, sinf(b) * 0.5f, 0.055f), true, i & 1 ? KM_LEAF : KM_FROND);
    }
    if (var == 0) return;
    for (int r = 0; r < (far ? 1 : 2); r++)
        for (int i = 0; i < 6; i++) {
            float a = 1.0471976f * ((float)i + 0.5f * (float)r), q = r ? 0.09f : 0.17f, z = r ? 0.24f : 0.17f;
            kb_quad(B, P(0, 0, 0.06f), P(cosf(a - 0.45f) * q * 0.7f, sinf(a - 0.45f) * q * 0.7f, 0.12f), P(cosf(a) * q, sinf(a) * q, z), P(cosf(a + 0.45f) * q * 0.7f, sinf(a + 0.45f) * q * 0.7f, 0.12f), true, var == 1 ? KM_PINK : KM_WHITE);
        }
    kb_ball(B, 0, 0, 0.12f, 0.035f, 0.035f, 0.035f, 5, KM_GOLD);
}

#define K(k) (1u << (k))
static const uint32_t PROPS[KW_WORLDS] = {
    [KW_BAY] = K(KP_PALM) | K(KP_PALM2) | K(KP_ROCK) | K(KP_BUSH) | K(KP_BOAT) | K(KP_BARREL) | K(KP_CRATE) | K(KP_BUOY),
    [KW_RUST] = K(KP_ROCK) | K(KP_SPIRE) | K(KP_CRYSTAL) | K(KP_DISH) | K(KP_SAUCER),
    [KW_SCRAP] = K(KP_BUSH) | K(KP_BARREL) | K(KP_CRATE) | K(KP_TYRES) | K(KP_HEAP) | K(KP_LAMP),
    [KW_GARDEN] = K(KP_ROCK) | K(KP_BUSH) | K(KP_MUSH) | K(KP_FLOWER) | K(KP_BLADES) | K(KP_LILY),
};

bool kt_props_init(void)
{
    kt_props_free();
    B = kt_calloc(sizeof(kb_t));
    bool ok = B != NULL;
    for (int k = 0; ok && k < KP_KINDS; k++) {
        if (!(PROPS[kt_world_id] & K(k))) continue;
        for (int v = 0; ok && v < 3; v++)
            for (int f = 0; ok && f < 2; f++) {
                kb_begin(B);
                switch (k) {
                case KP_PALM: palm(v, f, 0.10f); break;
                case KP_PALM2: palm(v, f, 0.34f); break;
                case KP_ROCK: rock(v, f); break;
                case KP_BUSH: bush(v, f); break;
                case KP_BOAT: boat(v, f); break;
                case KP_BARREL: barrel(f); break;
                case KP_CRATE: crate(f); break;
                case KP_BUOY: buoy(); break;
                case KP_SPIRE: spire(v, f); break;
                case KP_CRYSTAL: crystal(v, f); break;
                case KP_DISH: dish(f); break;
                case KP_SAUCER: saucer(v, f); break;
                case KP_TYRES: tyres(v, f); break;
                case KP_HEAP: heap(v, f); break;
                case KP_LAMP: lamp(); break;
                case KP_MUSH: mush(v, f); break;
                case KP_FLOWER: flower(v, f); break;
                case KP_BLADES: blades(v, f); break;
                default: lily(v, f); break;
                }
                ok = kb_end(B, &s_prop[k][v][f]);
            }
    }
    kt_free(B);
    B = NULL;
    if (!ok) kt_props_free();
    return ok;
}

void kt_props_free(void)
{
    for (int k = 0; k < KP_KINDS; k++)
        for (int v = 0; v < 3; v++)
            for (int f = 0; f < 2; f++) kb_mesh_free(&s_prop[k][v][f]);
}

const kt_mesh_t *kt_prop_mesh(int kind, int var, bool far)
{
    return &s_prop[kind][var % 3][far ? 1 : 0];
}

float kt_prop_reach(int kind)
{
    static const float R[KP_KINDS] = { 0.62f, 0.85f, 0.95f, 0.85f, 0.65f, 0.45f, 0.65f, 0.5f, 0.32f, 0.55f, 0.45f, 0.55f, 0.5f, 0.85f, 0.26f, 0.48f, 0.34f, 0.50f, 0.52f };
    return R[kind];
}

float kt_prop_shade(int kind)
{
    static const float R[KP_KINDS] = { 0.40f, 0.40f, 0.8f, 0.8f, 0, 0.5f, 0.7f, 0, 0.26f, 0.35f, 0.34f, 0, 0.5f, 0.8f, 0, 0.42f, 0.16f, 0.26f, 0 };
    return R[kind];
}

/* --------------------------------------------------------------------------
 * The capsule and the ball of yarn
 * -------------------------------------------------------------------------- */
static bool make_thing(int l)
{
    kb_begin(B);
    /* two halves of a ball, a ring between them and a star inside its glass */
    kb_dome(B, 0, 0, 0.03f, 0.55f, 0.55f, 0.52f, 14, KM_CAPB);
    kb_push(B, 0, 0, -0.03f);
    kb_turn(B, 'x', 180);
    kb_dome(B, 0, 0, 0, 0.55f, 0.55f, 0.52f, 14, KM_CAPA);
    kb_pop(B);
    PIPE(P(0, 0, -0.06f), P(0, 0, 0.06f), 0.59f, 0.59f, 14, KM_TEAL);
    for (int s = -1; s <= 1; s += 2) {
        /* a paw on each side */
        float x = 0.50f * (float)s;
        kb_ball(B, x, 0, 0.17f, 0.07f, 0.13f, 0.10f, 8, KM_CORAL);
        for (int i = -1; i <= 1; i++) kb_ball(B, x * 0.90f, 0.11f * (float)i, i ? 0.31f : 0.345f, 0.06f, 0.048f, 0.055f, 6, KM_CORAL);
    }
    if (!kb_end(B, &kc_capsule[l])) return false;
    kb_begin(B);
    kb_ball(B, 0, 0, 0, 0.5f, 0.5f, 0.5f, 12, KM_YARN);
    /* its turns: rings a little bigger, crossed */
    for (int r = 0; r < 5; r++) {
        kb_push(B, 0, 0, 0);
        kb_turn(B, 'x', 37.0f * (float)r);
        kb_turn(B, 'y', 61.0f * (float)r);
        for (int i = 0; i < 12; i++) {
            float a = 6.2831853f * (float)i / 12, b = 6.2831853f * (float)(i + 1) / 12, z = 0.10f * (float)(r - 2);
            float q = sqrtf(0.262f - z * z);
            PIPE(P(cosf(a) * q, sinf(a) * q, z), P(cosf(b) * q, sinf(b) * q, z), 0.034f, 0.034f, 4, KM_YARN2);
        }
        kb_pop(B);
    }
    if (!kb_end(B, &kc_yarn[l])) return false;
    /* a tin of tuna: its label, its lid with the ring, a fish at both sides */
    kb_begin(B);
    PIPE(P(0, 0, -0.26f), P(0, 0, 0.26f), 0.48f, 0.48f, 14, KM_CORAL);
    BOTH(
        PIPE(P(0, 0, S * 0.26f - 0.03f), P(0, 0, S * 0.26f + 0.03f), 0.50f, 0.50f, 14, KM_CHROME);
        kb_push(B, 0, 0, S * 0.27f);
        if (S < 0) kb_turn(B, 'x', 180);
        kb_ball(B, 0, 0, 0, 0.48f, 0.48f, 0.03f, 12, KM_STEEL);
        kb_box(B, 0.16f, 0, 0.045f, 0.12f, 0.06f, 0.012f, 0, KM_GOLD);
        kb_pop(B);
        kb_ball(B, S * 0.47f, 0.05f, 0, 0.05f, 0.17f, 0.09f, 8, KM_WHITE);
        kb_tri(B, P(S * 0.505f, -0.08f, 0), P(S * 0.47f, -0.24f, 0.11f), P(S * 0.47f, -0.24f, -0.11f), true, KM_WHITE);
        kb_ball(B, S * 0.515f, 0.13f, 0.02f, 0.012f, 0.02f, 0.02f, 5, KM_PUPIL);
    );
    if (!kb_end(B, &kc_item[KI_TUNA][l])) return false;
    /* a ball of hair, with tufts */
    kb_begin(B);
    kb_ball(B, 0, 0, 0, 0.44f, 0.38f, 0.33f, 10, KM_FUR2);
    int n = l ? 12 : 34;
    for (int i = 0; i < n; i++) {
        /* each lies along the ball, more than it stands out of it */
        float z = 1 - 2 * ((float)i + 0.5f) / (float)n, q = sqrtf(1 - z * z), a = (float)i * 2.4f, c = cosf(a) * q, d = sinf(a) * q, w = i & 1 ? 0.30f : -0.26f;
        TUBE(P(c * 0.38f, d * 0.33f, z * 0.28f), P(c * 0.50f - d * w, d * 0.44f + c * w, z * 0.36f + 0.06f), 0.085f, 0.012f, 4, i % 4 == 0 ? KM_GREY : i % 3 ? KM_FUR2 : KM_FUR);
    }
    if (!kb_end(B, &kc_item[KI_HAIR][l])) return false;
    /* a cardboard box round the kart, open above, its flaps out; a paw on
     * each side and two holes to look through */
    kb_begin(B);
    kb_box(B, 1.12f, 0, 0.42f, 0.025f, 0.72f, 0.26f, 0, KM_TAN);
    kb_box(B, -1.00f, 0, 0.42f, 0.025f, 0.72f, 0.26f, 0, KM_TAN);
    kb_box(B, 1.148f, 0, 0.42f, 0.004f, 0.06f, 0.26f, 0, KM_CREAM);
    kb_box(B, -1.028f, 0, 0.42f, 0.004f, 0.06f, 0.26f, 0, KM_CREAM);
    kb_quad(B, P(1.13f, -0.70f, 0.68f), P(1.40f, -0.66f, 0.56f), P(1.40f, 0.66f, 0.56f), P(1.13f, 0.70f, 0.68f), true, KM_CREAM);
    kb_quad(B, P(-1.02f, 0.70f, 0.68f), P(-1.28f, 0.66f, 0.58f), P(-1.28f, -0.66f, 0.58f), P(-1.02f, -0.70f, 0.68f), true, KM_CREAM);
    BOTH(
        kb_box(B, 0.06f, S * 0.72f, 0.42f, 1.06f, 0.025f, 0.26f, 0, KM_TAN);
        kb_quad(B, P(-0.98f, S * 0.74f, 0.68f), P(-0.92f, S * 1.00f, 0.58f), P(1.04f, S * 1.00f, 0.58f), P(1.10f, S * 0.74f, 0.68f), true, KM_CREAM);
        kb_ball(B, -0.30f, S * 0.750f, 0.38f, 0.10f, 0.010f, 0.08f, 8, KM_BROWN);
        for (int i = -1; i <= 1; i++) kb_ball(B, -0.30f + 0.095f * (float)i, S * 0.750f, i ? 0.49f : 0.52f, 0.038f, 0.010f, 0.045f, 6, KM_BROWN);
        kb_ball(B, 1.150f, S * 0.30f, 0.50f, 0.010f, 0.09f, 0.055f, 8, KM_BLACK);
    );
    return kb_end(B, &kc_item[KI_BOX][l]);
}

bool kt_models_init(void)
{
    B = kt_calloc(sizeof(kb_t));
    bool ok = B != NULL;
    for (int c = 0; ok && c < KC_COUNT; c++) ok = make_kart(c);
    for (int l = 0; ok && l < 2; l++) {
        B->coarse = l > 0;
        ok = make_thing(l);
    }
    kt_free(B);
    B = NULL;
    if (!ok) kt_models_free();
    return ok;
}

void kt_models_free(void)
{
    for (int c = 0; c < KC_COUNT; c++) {
        kc_model_t *m = &kc_model[c];
        kb_mesh_free(&m->far);
        for (int l = 0; l < 2; l++) {
            kc_parts_t *q = &m->part[l];
            kb_mesh_free(&q->body);
            kb_mesh_free(&q->driver);
            kb_mesh_free(&q->head);
            kb_mesh_free(&q->extra);
            kb_mesh_free(&q->wheel[0]);
            kb_mesh_free(&q->wheel[1]);
        }
    }
    for (int l = 0; l < 2; l++) {
        kb_mesh_free(&kc_capsule[l]);
        for (int i = 0; i < KI_COUNT; i++) kb_mesh_free(&kc_item[i][l]);
    }
}
