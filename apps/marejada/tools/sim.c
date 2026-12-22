/*
 * MAREJADA - the race without pictures: the pilots run it alone and this
 * prints what came of it.
 *
 *   tools/sim.sh <place> <mode> <diff> <reverse> <sigma> [fps]
 */
#include "../main/mj_game.h"
#include "../main/mj_pak.h"

#include <mach/mach_time.h>
#include <stdio.h>

uint32_t mj_host_cycles(void) { return (uint32_t)mach_absolute_time(); }

int main(int argc, char **argv)
{
    if (argc < 6 || !mj_pak_open("assets/marejada.pak")) return fprintf(stderr, "usage\n"), 1;
    static sea_t sea;
    static world_t w;
    static game_t g;
    sea_init(&sea);
    if (!world_load(&w, atoi(argv[1]))) return 1;
    world_to_sea(&w, &sea);
    sea_state(&sea, strtof(argv[5], NULL));
    float fps = argc > 6 ? strtof(argv[6], NULL) : 24;
    int team[GM_LEGS] = { 0, 1, 2 };
    sea_step(&sea, 0.03f, 0, 0);
    game_start(&g, &w, &sea, atoi(argv[2]), atoi(argv[3]), 2, atoi(argv[4]) != 0, CR_CLASICA, team, 7);
    int crash = 0, bump = 0, miss = 0, land = 0;
    float vmax = 0, vsum = 0;
    int nf = 0;
    while (g.t < 420 && !(g.over && g.over_t > 1)) {
        g.r[g.me].skill = 0.97f;
        game_pilot(&g, g.me, 1 / fps);
        game_step(&g, 1 / fps);
        w.t += 1 / fps;
        crash += !!(g.ev & EV_CRASH);
        bump += !!(g.ev & EV_BUMP);
        miss += !!(g.ev & EV_MISS);
        land += !!(g.ev & EV_LAND);
        if (getenv("V") && g.ev & (EV_CRASH | EV_MISS | EV_BUMP)) printf("   %.1f ev %x at %d (%.0f, %.0f) v %.1f\n", (double)g.t, g.ev, g.r[g.me].at, (double)g.r[g.me].pos.x, (double)g.r[g.me].pos.z, (double)g.r[g.me].speed);
        g.ev = 0;
        vmax = mj_max(vmax, g.r[g.me].speed);
        if (g.t > 0) vsum += g.r[g.me].speed, nf++;
        if (g.r[g.me].pos.y != g.r[g.me].pos.y) return printf("NaN at %.1f\n", (double)g.t), 1;
    }
    printf("place %s mode %s diff %s rev %s: %.1f s, lap %d, best %.1f, v max %.1f mean %.1f | crashes %d bumps %d missed %d landings %d jump %.1f s gates %d | place %d\n",
           argv[1], argv[2], argv[3], argv[4], (double)g.t, g.r[g.me].lap, (double)g.r[g.me].best_lap, (double)vmax, (double)(vsum / (float)nf), crash, bump, miss, land,
           (double)g.air_best, g.gates, game_place(&g, NULL));
    for (int i = 0; i < g.n && getenv("V"); i++)
        printf("   %d craft %d lap %d prog %.0f missed %d time %.1f best %.1f %s\n", i, g.r[i].craft, g.r[i].lap, (double)g.r[i].prog, g.r[i].missed, (double)g.r[i].time, (double)g.r[i].best_lap, g.r[i].done ? "done" : "");
    return 0;
}
