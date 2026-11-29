/*
 * Hockey - the bench: the computer plays itself, without a screen.
 *
 *   cc -O2 -I../main hy_harness.c ../main/hy_game.c ../main/hy_draw.c -lm -o /tmp/hyh
 *   /tmp/hyh [matches]
 *
 * 1. Matches between two levels on both tables (one watch, two watches):
 *    goals, length, top speed, served-again pucks; the puck must never
 *    leave the table nor turn into NaN.
 * 2. The picture: a match drawn at 60 frames a second through the dirty
 *    rectangles, every frame compared with a full redraw from scratch; a
 *    rectangle that is missing shows up the frame it happens.
 * 3. How long painting the table and composing a frame take, on this
 *    machine (the board is some 20 to 30 times slower).
 */
#include "hy_draw.h"
#include "hy_game.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

static int check_puck(const hy_game_t *g)
{
    if (isnan(g->px) || isnan(g->py) || isnan(g->pvx) || isnan(g->pvy)) return 1;
    if (fabsf(g->px) > HY_FX + 1.0f) return 2;
    if (fabsf(g->py) > g->fy + 4.0f * HY_PUCK_R) return 3;
    return 0;
}

static int matches(float fy, int d0, int d1, int n, unsigned seed)
{
    int wins[2] = { 0, 0 }, bad = 0;
    double secs = 0, top = 0;
    int rescues = 0, goals = 0;
    static hy_game_t g;
    for (int k = 0; k < n; k++) {
        g.rnd = seed + (unsigned)k * 7919u;
        hy_game_setup(&g, fy, 7);
        hy_game_start(&g, true, d0, true, d1, -1);
        long steps = 0;
        while (g.state != HY_ST_END && steps < HY_HZ * 60L * 20) {
            hy_game_step(&g, NULL, NULL);
            g.nsnd = 0;
            steps++;
            int c = check_puck(&g);
            if (c) {
                if (bad < 5) printf("  !! puck out (%d) at step %ld: %.1f %.1f v %.1f %.1f\n", c, steps, g.px, g.py, g.pvx, g.pvy);
                bad++;
                break;
            }
        }
        if (g.state == HY_ST_END) wins[hy_winner(&g)]++;
        secs += steps / (double)HY_HZ;
        if (g.max_speed > top) top = g.max_speed;
        rescues += g.rescues;
        goals += g.score[0] + g.score[1];
    }
    printf("fy %4.0f  level %d vs %d: %2d-%2d, %.0f s a match, %.1f s a goal, top %.0f mm/s, %d served again%s\n",
           fy, d0, d1, wins[0], wins[1], secs / n, goals ? secs / goals : 0, top, rescues, bad ? "  BAD" : "");
    return bad;
}

/* a frame's scene, as hockey.c builds it for one watch */
static float trx[HY_TRAIL], tryy[HY_TRAIL];
static uint32_t trt[HY_TRAIL];
static int trn;

static void build_scene(const hy_view_t *v, const hy_game_t *g, hy_scene_t *s, uint32_t t, int frame)
{
    memset(s, 0, sizeof *s);
    float sx = v->cx + g->px * v->S, sy = v->cy + g->py * v->S;
    s->puck_on = g->puck_in;
    s->px = sx;
    s->py = sy;
    if (g->state == HY_ST_PLAY || g->state == HY_ST_GOAL) {
        if (trn == HY_TRAIL) {
            memmove(trx, trx + 1, sizeof(float) * (HY_TRAIL - 1));
            memmove(tryy, tryy + 1, sizeof(float) * (HY_TRAIL - 1));
            memmove(trt, trt + 1, sizeof(uint32_t) * (HY_TRAIL - 1));
            trn--;
        }
        trx[trn] = sx;
        tryy[trn] = sy;
        trt[trn] = t;
        trn++;
    } else {
        trn = 0;
    }
    for (int i = 0; i < trn; i++) {
        s->tx[i] = trx[i];
        s->ty[i] = tryy[i];
        s->tage[i] = (uint16_t)(t - trt[i]);
    }
    s->trail_n = trn;
    for (int k = 0; k < 2; k++) {
        s->mallet_on[k] = true;
        s->mx[k] = v->cx + g->m[k].x * v->S;
        s->my[k] = v->cy + g->m[k].y * v->S;
    }
    if (g->state == HY_ST_GOAL) {
        s->light = 1.0f - g->state_t / 1.5f;
        s->light_color = g->last_goal;
        s->light_top = g->last_goal == 0;
    }
    /* now and then the markers of the half view, to exercise them too */
    if (frame % 300 < 100) {
        s->edge_puck = true;
        s->edge_puck_x = 40.0f + (frame % 280);
        s->edge_puck_b = (frame % 100) / 100.0f;
        s->edge_mallet = true;
        s->edge_mallet_x = 300.0f - (frame % 250);
    }
}

static int picture(int frames)
{
    static hy_view_t v;
    static hy_game_t g;
    if (!hy_view_init(&v)) {
        printf("no memory\n");
        return 1;
    }
    double t0 = now_ms();
    hy_view_layout(&v, HY_VIEW_SOLO, HY_FY_SOLO);
    double t_bg = now_ms() - t0;
    uint16_t *ref = malloc((size_t)HY_W * HY_H * 2);
    g.rnd = 99;
    hy_game_setup(&g, HY_FY_SOLO, 7);
    hy_game_start(&g, true, HY_HARD, true, HY_CRACK, -1);
    int bad = 0;
    uint64_t px = 0;
    double t_frame = 0;
    uint32_t t = 0;
    int sc[2] = { 0, 0 };
    uint32_t hits = 0;
    trn = 0;
    for (int f = 0; f < frames && !bad; f++) {
        for (int i = 0; i < 4; i++) {
            hy_game_step(&g, NULL, NULL);
            g.nsnd = 0;
        }
        t += 16;
        if (g.hits[0] + g.hits[1] != hits && g.hit_v > 500.0f) hy_view_burst(&v, v.cx + g.hit_x * v.S, v.cy + g.hit_y * v.S, 6, 2, 300, 0);
        hits = g.hits[0] + g.hits[1];
        if (g.score[0] != sc[0] || g.score[1] != sc[1]) {
            sc[0] = g.score[0];
            sc[1] = g.score[1];
            hy_view_set_score(&v, sc[0], sc[1]);
            hy_view_burst(&v, v.cx, v.cy - v.hy, 30, 3, 380, 1);
        }
        if (g.state == HY_ST_END) {
            hy_game_start(&g, true, HY_HARD, true, HY_CRACK, -1);
            sc[0] = sc[1] = 0;
            hy_view_set_score(&v, 0, 0);
        }
        hy_scene_t s;
        build_scene(&v, &g, &s, t, f);
        double a = now_ms();
        hy_view_frame(&v, &s, 0.016f);
        t_frame += now_ms() - a;
        px += v.px_out;
        hy_view_reference(&v, &s, ref);
        for (int i = 0; i < HY_W * HY_H; i++) {
            if (v.fb[i] != ref[i]) {
                printf("  !! frame %d differs at %d,%d (%04x, should be %04x)\n", f, i % HY_W, i / HY_W, v.fb[i], ref[i]);
                bad++;
                break;
            }
        }
        if (v.nout > 30) {
            printf("  !! frame %d: %d rectangles\n", f, v.nout);
            bad++;
        }
    }
    printf("picture: %d frames %s, %.1f%% of the screen a frame; table %.1f ms, a frame %.3f ms (this machine)\n",
           frames, bad ? "WRONG" : "exact", px * 100.0 / frames / (HY_W * HY_H), t_bg, t_frame / frames);
    /* the half view's table as well */
    t0 = now_ms();
    hy_view_layout(&v, HY_VIEW_HALF, HY_FY_LINK);
    printf("half table painted in %.1f ms\n", now_ms() - t0);
    free(ref);
    hy_view_free(&v);
    return bad;
}

int main(int argc, char **argv)
{
    int n = argc > 1 ? atoi(argv[1]) : 20;
    int bad = 0;
    for (int d = 0; d < HY_DIFF_N; d++) bad += matches(HY_FY_SOLO, HY_NORMAL, d, n, 1000u + (unsigned)d);
    bad += matches(HY_FY_SOLO, HY_EASY, HY_CRACK, n, 77);
    bad += matches(HY_FY_LINK, HY_HARD, HY_HARD, n, 5);
    bad += picture(argc > 2 ? atoi(argv[2]) : 20000);
    printf(bad ? "FAILED\n" : "ok\n");
    return bad ? 1 : 0;
}
