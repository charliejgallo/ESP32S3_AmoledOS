/*
 * FLIPPER - the bench: the table, the physics and the rules without LVGL
 *
 *   cc -O2 -DFP_HARNESS -Iapps/flipper/main apps/flipper/tools/fp_harness.c \
 *      apps/flipper/main/fp_table.c apps/flipper/main/fp_phys.c \
 *      apps/flipper/main/fp_game.c -lm -o /tmp/fph && /tmp/fph 200
 *
 * The bot plays N games at 30 frames a second. After every frame each
 * free ball is checked against every shape: a ball that sinks more than
 * 2 px into something has gone through it (tunnelling), and one in the
 * plunger lane that did not come from the plunger got in through a wall.
 * Then how long a ball lasts, what got made, and where balls sat still.
 */
#include "fp_game.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int pen_count, lane_count;
static float worst_pen;

static void check(const fp_game_t *g, uint8_t *in_lane_ok)
{
    const fp_table_t *t = g->t;
    const fp_phys_t *p = &g->ph;
    for (int i = 0; i < FP_MAX_BALLS; i++) {
        const fp_ball_t *b = &p->ball[i];
        if (b->state == BS_PLUNGER) in_lane_ok[i] = 1;
        if (b->state != BS_FREE) {
            continue;
        }
        if (b->x < 330) in_lane_ok[i] = 0;
        if (b->x > 340 && b->y > 240 && !in_lane_ok[i]) {
            if (lane_count < 5) printf("  ball %d in the lane from outside at %.0f,%.0f v %.0f,%.0f\n", i, b->x, b->y, b->vx, b->vy);
            lane_count++;
            in_lane_ok[i] = 1;
        }
        for (int s = 0; s < t->nseg; s++) {
            const fp_seg_t *sg = &t->seg[s];
            if (sg->obj >= 0 && OB_IS_DROP(sg->obj) && p->down[sg->obj]) continue;
            if (sg->oneway) continue;
            float qx = b->x - sg->x0, qy = b->y - sg->y0;
            float u = qx * sg->dx + qy * sg->dy;
            if (u < 0) u = 0;
            if (u > sg->len) u = sg->len;
            float dx = b->x - (sg->x0 + sg->dx * u), dy = b->y - (sg->y0 + sg->dy * u);
            float d = sqrtf(dx * dx + dy * dy);
            float pen = FP_BALL_R - d;
            if (pen > 2.0f) {
                if (pen_count < 8) printf("  ball %d %.1f px into segment %d (%.0f,%.0f-%.0f,%.0f) at %.1f,%.1f v %.0f,%.0f\n",
                                          i, pen, s, sg->x0, sg->y0, sg->x1, sg->y1, b->x, b->y, b->vx, b->vy);
                pen_count++;
                if (pen > worst_pen) worst_pen = pen;
            }
        }
        for (int c = 0; c < t->ncirc; c++) {
            const fp_circ_t *ci = &t->circ[c];
            float dx = b->x - ci->x, dy = b->y - ci->y;
            float pen = FP_BALL_R + ci->r - sqrtf(dx * dx + dy * dy);
            if (pen > 2.0f) {
                if (pen_count < 8) printf("  ball %d %.1f px into circle %d at %.1f,%.1f\n", i, pen, c, b->x, b->y);
                pen_count++;
                if (pen > worst_pen) worst_pen = pen;
            }
        }
    }
}

int main(int argc, char **argv)
{
    int games = argc > 1 ? atoi(argv[1]) : 100;
    static fp_table_t t;
    static fp_game_t g;
    fp_table_build(&t);
    if (!fp_game_init(&g, &t)) return 1;
    g.ph.rng = 12345;
    printf("table: %d segments, %d circles, ramp %.0f px\n", t.nseg, t.ncirc, t.ramp.total);

    double total_score = 0, total_time = 0;
    uint32_t balls = 0, ramps = 0, jack = 0, mb = 0, saves = 0, kicks0 = 0, locks = 0, banks = 0, saucers = 0, extra = 0;
    uint32_t max_score = 0;
    uint32_t stillmap[24][12];
    memset(stillmap, 0, sizeof stillmap);
    const float dt = 1.0f / 30.0f;
    for (int gi = 0; gi < games; gi++) {
        g.ph.rng = 7919u * (uint32_t)gi + 17u;
        fp_game_new(&g);
        uint8_t lane_ok[FP_MAX_BALLS] = { 0 };
        float tt = 0;
        fp_input_t in;
        memset(&in, 0, sizeof in);
        while (g.state != GS_OVER && tt < 1800) {
            fp_game_bot(&g, &in, dt);
            fp_game_step(&g, dt, &in);
            check(&g, lane_ok);
            for (int i = 0; i < FP_MAX_BALLS; i++) {
                const fp_ball_t *b = &g.ph.ball[i];
                if (b->state == BS_FREE && b->still > 1.0f) {
                    int cx = (int)(b->x / 32), cy = (int)(b->y / 32);
                    if (cx >= 0 && cx < 12 && cy >= 0 && cy < 24) stillmap[cy][cx]++;
                }
            }
            tt += dt;
        }
        total_score += g.score;
        if (g.score > max_score) max_score = g.score;
        total_time += tt;
        balls += 3;
        ramps += g.n_ramps;
        jack += g.n_jackpots;
        mb += g.n_multiballs;
        saves += g.n_saves;
        locks += g.n_locks;
        banks += g.n_banks;
        saucers += g.n_saucers;
        extra += g.n_extra;
    }
    kicks0 = g.ph.kicks;
    printf("%d games: avg score %.0f (max %u), avg game %.0f s, %.1f s a ball\n", games, total_score / games, max_score,
           total_time / games, total_time / balls);
    printf("ramps %.2f/game, multiballs %.2f/game, jackpots %.2f/game, saves %.2f/game\n", (double)ramps / games,
           (double)mb / games, (double)jack / games, (double)saves / games);
    printf("drop banks %.2f/game, saucers %.2f/game, locks %.2f/game, extra balls %.2f/game\n", (double)banks / games,
           (double)saucers / games, (double)locks / games, (double)extra / games);
    printf("stuck balls shaken loose: %u; penetrations > 2 px: %d (worst %.1f); lane intrusions: %d\n", kicks0, pen_count,
           worst_pen, lane_count);
    printf("where balls sat still (frames, 32 px cells):\n");
    for (int y = 0; y < 23; y++) {
        int any = 0;
        for (int x = 0; x < 12; x++) any |= stillmap[y][x] > 30;
        if (!any) continue;
        printf("  y %3d:", y * 32);
        for (int x = 0; x < 12; x++) printf(" %5u", stillmap[y][x]);
        printf("\n");
    }
    fp_game_free(&g);
    return 0;
}
