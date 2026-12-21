/*
 * ESPECTROS - a bench for the filter and the game, on the Mac
 *
 *   cc -O2 -I../main es_test.c ../main/es_orient.c ../main/es_game.c -lm -o /tmp/es_test && /tmp/es_test
 *
 * The filter: a synthetic watch turned around with a biased, noisy
 * gyroscope, against the truth. The game: a bot that aims like a patient
 * player, every kind, mode and difficulty, checking the sitting limits and
 * that rounds and waves move on.
 */
#include "es_game.h"
#include "es_orient.h"

#include <stdio.h>
#include <stdlib.h>

void *es_malloc(size_t n) { return malloc(n); }

static uint32_t s_rng = 99;
static float noise(float a) { return es_randr(&s_rng, -a, a); }

/* the true watch: yaw, pitch, roll in degrees -> its axes in the world */
static void truth(float yaw, float pitch, float roll, es_v3 *R, es_v3 *U, es_v3 *D)
{
    es_v3 d = es_dir(yaw * ES_DEG, pitch * ES_DEG);
    es_v3 u = es_dir(yaw * ES_DEG, (pitch + 90) * ES_DEG);
    es_v3 r = es_cross(d, u);
    float c = cosf(roll * ES_DEG), s = sinf(roll * ES_DEG);
    *U = es_add(es_scale(u, c), es_scale(r, -s));
    *R = es_add(es_scale(r, c), es_scale(u, s));
    *D = d;
}

static float ang(es_v3 a, es_v3 b) { return acosf(es_clampf(es_dot(a, b), -1, 1)) / ES_DEG; }

static void test_filter(void)
{
    es_orient_t o;
    es_orient_reset(&o);
    const float dt = 0.008f, bias[3] = { 0.9f, -0.6f, 0.5f };
    float yaw = 0, pitch = -35, roll = 8, t = 0;
    float worst = 0, err = 0;
    es_v3 R0, U0, D0;
    truth(yaw, pitch, roll, &R0, &U0, &D0);
    for (int step = 0; step < (int)(150.0f / dt); step++, t += dt) {
        /* still 10 s (the bias is learnt), then 20 s around the room, then
         * in the hand with a tremor, then turning again */
        float yr = 0, pr = 0, rr = 0;
        if (t > 10 && t < 30) {
            yr = 60.0f * sinf((t - 10) * 0.6f);
            pr = 25.0f * cosf((t - 10) * 1.1f);
            rr = 10.0f * sinf((t - 10) * 1.7f);
        } else if (t >= 30 && t < 90) {
            yr = 3.0f * sinf(t * 9.0f);
            pr = 2.0f * sinf(t * 7.0f);
        } else if (t >= 90) {
            yr = 90.0f * sinf((t - 90) * 0.4f);
        }
        es_v3 R, U, D;
        truth(yaw, pitch, roll, &R, &U, &D);
        /* angular velocity in the world: yaw about -Z, pitch about R, roll about D */
        es_v3 r0 = es_cross(D, es_dir(yaw * ES_DEG, (pitch + 90) * ES_DEG));   /* pitch turns about the unrolled right */
        es_v3 w = es_add(es_add(es_scale(es_v3_make(0, 0, -1), yr), es_scale(r0, pr)), es_scale(D, -rr));
        float acc[3] = { U.z + noise(0.01f), R.z + noise(0.01f), D.z + noise(0.01f) };
        float gyro[3] = { es_dot(w, U) + bias[0] + noise(0.15f), es_dot(w, R) + bias[1] + noise(0.15f),
                          es_dot(w, D) + bias[2] + noise(0.15f) };
        es_orient_update(&o, acc, gyro, dt);
        yaw += yr * dt;
        pitch = es_clampf(pitch + pr * dt, -80, 80);
        roll += rr * dt;
        es_view_t v;
        es_orient_view(&o, &v);
        es_v3 Rn, Un, Dn;
        truth(yaw, pitch, roll, &Rn, &Un, &Dn);
        err = ang(v.d, Dn);
        if (t > 1 && err > worst) worst = err;
        float el_err = fabsf(es_el(v.d) - es_el(Dn)) / ES_DEG;
        if ((step % (int)(10.0f / dt)) == 0)
            printf("  t %5.1f s  view off by %5.2f deg (elevation %4.2f)  bias %5.2f %5.2f %5.2f  rate %5.1f\n", t, err,
                   el_err, o.bias[0], o.bias[1], o.bias[2], v.rate);
    }
    printf("filter: worst %.2f deg, last %.2f deg\n", worst, err);
    /* recentring: the view's heading becomes 0 */
    es_orient_recenter(&o);
    es_view_t v;
    es_orient_view(&o, &v);
    printf("recentred: heading %.2f deg, elevation %.1f deg (truth %.1f)\n", es_az(v.d) / ES_DEG, es_el(v.d) / ES_DEG, pitch);
}

/* a bot: turns toward the nearest ghost at a human pace, waits, taps */
static void play(int kind, int mode, int diff, float seconds, bool bot, float *out_s, int *out_level, int *bad)
{
    es_game_t *g = calloc(1, sizeof *g);
    es_game_new(g, kind, mode, diff, 1, 4242);
    float yaw = 0, pitch = 0, t = 0, lock_t = 0;
    uint32_t taps = 0;
    const float dt = 1.0f / 30;
    int over_at = -1;
    while (t < seconds) {
        es_input_t in = { 0 };
        truth(yaw, pitch, 0, &in.view.r, &in.view.u, &in.view.d);
        float yr = 0, pr = 0;
        if (bot && g->nearest >= 0 && g->state == GM_PLAY) {
            es_v3 n = g->g[g->nearest].dir;
            float x = es_dot(n, in.view.r), y = es_dot(n, in.view.u), z = es_dot(n, in.view.d);
            float ey = atan2f(x, z) / ES_DEG, ep = atan2f(y, sqrtf(x * x + z * z)) / ES_DEG;
            if (fabsf(ey) > 1.5f) yr = es_clampf(ey * 3, -90, 90);
            if (fabsf(ep) > 1.5f) pr = es_clampf(ep * 3, -60, 60);
        }
        in.view.rate = sqrtf(yr * yr + pr * pr);
        bool finger = false;
        if (diff == ES_DIFF_EASY && g->lock >= 0) {
            lock_t += dt;
            if (g->g[g->lock].type == GT_BIG) finger = true;
            else if (lock_t > 0.4f) {
                taps++;
                lock_t = -5;
            }
        } else {
            lock_t = 0;
        }
        in.taps = taps;
        in.finger = finger;
        es_game_step(g, &in, dt);
        yaw += yr * dt;
        pitch = es_clampf(pitch + pr * dt, -80, 80);
        /* sitting: nothing outside +-100 degrees */
        for (int i = 0; i < ES_MAX_GHOSTS; i++) {
            es_ghost_t *o = &g->g[i];
            if (o->state != GS_LIVE && o->state != GS_APPEAR) continue;
            if (mode == ES_MODE_SEAT && fabsf(es_az(o->dir)) > 100.0f * ES_DEG) (*bad)++;
        }
        t += dt;
        if (g->state == GM_OVER) {
            over_at = (int)t;
            break;
        }
    }
    *out_s = over_at >= 0 ? (float)over_at : t;
    *out_level = kind == ES_KIND_LEVELS ? g->level : g->wave;
    printf("  %-7s %-8s %-6s %s: %s at %5.1f s, %s %2d, %3d caught, %d escaped, %5d points\n",
           kind ? "endless" : "levels", mode ? "seated" : "standing", diff ? "normal" : "easy", bot ? "bot " : "idle",
           over_at >= 0 ? "over" : "still on", *out_s, kind ? "wave" : "level", *out_level, g->caught_total, g->escaped,
           g->score);
    free(g);
}

int main(void)
{
    test_filter();
    printf("game:\n");
    int bad = 0;
    for (int k = 0; k < 2; k++)
        for (int m = 0; m < 2; m++)
            for (int d = 0; d < 2; d++) {
                float s;
                int lv;
                play(k, m, d, 900, true, &s, &lv, &bad);
            }
    for (int k = 0; k < 2; k++) {
        float s;
        int lv;
        play(k, ES_MODE_STAND, ES_DIFF_EASY, 300, false, &s, &lv, &bad);
    }
    printf("sitting: %d ghost-frames outside +-100 degrees\n", bad);
    return bad ? 1 : 0;
}
