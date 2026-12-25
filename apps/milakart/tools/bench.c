/*
 * The engine and the race without the watch: how much each circuit's lists
 * hold at the most, against their caps, and pictures of it.
 *   tools/bench.sh [folder for the pictures]
 */
#include "kt_game.h"
#include "kt_mem.h"
#include "kt_tex.h"
#include "kt_theme.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

uint32_t kt_host_cycles(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000000 + t.tv_nsec / 1000);
}
bool kt_rest(void) { return true; }

#define MOST(A, B) if ((B) > (A)) (A) = (B)

static void picture(const char *dir, int w, int n, const uint16_t *o)
{
    char p[300];
    snprintf(p, sizeof p, "%s/w%d-%02d.ppm", dir, w, n);
    FILE *f = fopen(p, "wb");
    if (!f) return;
    fprintf(f, "P6 %d %d 255\n", KT_W, KT_H);
    for (int i = 0; i < KT_W * KT_H; i++) {
        uint8_t b[3] = { (uint8_t)((o[i] >> 11) << 3), (uint8_t)(((o[i] >> 5) & 63) << 2), (uint8_t)((o[i] & 31) << 3) };
        fwrite(b, 1, 3, f);
    }
    fclose(f);
}

int main(int argc, char **argv)
{
    kt_next = calloc(1, sizeof(int));
    ktr_slot_t *s = NULL;
    ktr_work_t *k = ktr_work_new(NULL);
    uint16_t *o = malloc(KT_W * KT_H * 2);
    if (!ktr_init() || !kt_models_init() || !(s = ktr_slot_new()) || !k || !o) return 1;
    for (int w = 0; w < KW_WORLDS; w++) {
        kt_theme_set(w);
        if (!kx_init(NULL) || !kt_track_init(w) || !kt_world_init(NULL, NULL, NULL)) return 1;
        static kg_t g;
        static const uint8_t WHO[2] = { KC_MILA, KC_GECKO };
        kg_setup_t u;
        kg_setup(&u, KG_ALONE, true, WHO, 2);
        kg_start(&g, &u);
        const kg_input_t in = { 0 };
        ktr_info_t m = { 0 }, t = { 0 };
        int flats = 0, discs = 0, n = 0, pics = 0;
        uint32_t c0 = kt_host_cycles();
        for (int step = 0; step < 60 * 100; step++) {
            kg_step(&g, &in);
            if (step % 6) continue;
            kt_scene_t *sc = ktr_slot_scene(s);
            ktr_time = g.clock + 3;
            kg_scene(&g, sc);
            ktr_info_t i;
            ktr_build(s, &i);
            MOST(m.items, i.items);
            MOST(m.tris, i.tris);
            MOST(m.mtris, i.mtris);
            MOST(m.corners, i.corners);
            MOST(m.verts, i.verts);
            MOST(m.dropped, i.dropped);
            MOST(flats, sc->nflat);
            MOST(discs, sc->ndisc);
            t.tris += i.tris;
            t.mtris += i.mtris;
            t.verts += i.verts;
            n++;
            for (int b = 0; b < KT_BANDS; b++) ktr_band(s, b, k, o + b * KT_BAND * KT_W);
            if (argc > 1 && step % 240 == 120 && pics < 24) picture(argv[1], w, pics++, o);
        }
        printf("circuit %d (seen: %s): a frame %d + %d triangles, %d corners; at the most %d items, %d + %d triangles, %d corners kept of %d, %d flats, %d discs, %d dropped; %.2f ms here\n",
               w, kw_info.kept ? "kept" : "made", t.tris / n, t.mtris / n, t.verts / n, m.items, m.tris, m.mtris, m.corners, m.verts, flats, discs, m.dropped,
               (double)(kt_host_cycles() - c0) / 1000 / n);
        kt_world_free();
        kt_track_free();
        kx_free();
    }
    return 0;
}
