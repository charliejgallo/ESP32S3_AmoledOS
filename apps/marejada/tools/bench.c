/*
 * MAREJADA - the bench: the engine on the Mac, without LVGL nor the HAL
 *
 *   tools/bench.sh ski <kind> <lod> <sky> <angle> <lean> <dist> out.ppm
 *   tools/bench.sh sea <sky> <sigma> <yaw> <roll> out.ppm
 */
#include "../main/mj_model.h"
#include "../main/mj_pak.h"
#include "../main/mj_ras.h"
#include "../main/mj_sea.h"
#include "../main/mj_view.h"

#include <mach/mach_time.h>
#include <stdio.h>
#include <string.h>

uint32_t mj_host_cycles(void) { return (uint32_t)mach_absolute_time(); }

static uint16_t *s_fb;

static void ppm(const char *path)
{
    FILE *f = fopen(path, "wb");
    fprintf(f, "P6\n%d %d\n255\n", MJ_W, MJ_H);
    for (int i = 0; i < MJ_W * MJ_H; i++) {
        uint16_t c = mj_swap(s_fb[i]);
        int r = c >> 11, g = (c >> 5) & 63, b = c & 31;
        uint8_t o[3] = { (uint8_t)(r << 3 | r >> 2), (uint8_t)(g << 2 | g >> 4), (uint8_t)(b << 3 | b >> 2) };
        fwrite(o, 1, 3, f);
    }
    fclose(f);
}

static void raster(ras_core_t *co, const ras_frame_t *f)
{
    for (int b = 0; b < RAS_NBAND; b++) {
        ras_band(co, f, b);
        memcpy(s_fb + b * RAS_BAND * MJ_W, co->c, MJ_W * RAS_BAND * 2);
    }
}

int main(int argc, char **argv)
{
    if (argc < 2 || !mj_pak_open("assets/marejada.pak")) return fprintf(stderr, "no pack or no command\n"), 1;
    s_fb = malloc(MJ_W * MJ_H * 2);
    static ras_frame_t f;
    static ras_core_t co;
    static sea_t sea;
    static view_t view;
    ras_frame_alloc(&f);
    ras_core_alloc(&co);
    sea_init(&sea);
    if (!strcmp(argv[1], "sea")) {
        view_sky(&view, atoi(argv[2]));
        sea_state(&sea, strtof(argv[3], NULL));
        sea_light(&sea, &view.light);
        mj_cam_t cam;
        float yaw = strtof(argv[4], NULL);
        for (int i = 0; i < 60; i++) {
            sea_step(&sea, 0.033f, 0, 8);
            float z = -16.0f + (float)i * 0.6f, x = 3.0f * sinf((float)i * 0.05f);
            sea_push(&sea, x, z, 0.9f, -1.2f);
            sea_foam(&sea, x, z, 0.8f, 235);
        }
        cam_set(&cam, v3_make(0, 2.3f + sea_height(&sea, 0, 0, NULL, NULL) * 0.5f, 0), yaw, -0.16f, strtof(argv[5], NULL), 320);
        sea_ripples(&sea, yaw);
        ras_frame_reset(&f);
        view_sky_frame(&view, &f, &cam);
        sea_mesh(&sea, &f, &cam, &view.light, NULL);
        raster(&co, &f);
        printf("v %d t %d st %d n %d full %d\n", f.nv, f.nt, f.nst, f.nn, f.full);
        ppm(argv[6]);
    }
    if (!strcmp(argv[1], "ski")) {
        static mats_t mats;
        static stcache_t sc;
        static uint16_t own[OWN_LUT];
        mesh_t ski, rid;
        char n[40];
        snprintf(n, sizeof n, "m_ski_%s_%s", argv[2], argv[3]);
        if (!mesh_load(&ski, n)) snprintf(n, sizeof n, "m_%s_%s", argv[2], argv[3]), mesh_load(&ski, n);
        snprintf(n, sizeof n, "m_rider_%s", argv[3]);
        mesh_load(&rid, n);
        view_sky(&view, atoi(argv[4]));
        sea_state(&sea, 0.12f);
        sea_light(&sea, &view.light);
        sea_step(&sea, 0.033f, 0, 0);
        mats_load(&mats);
        mats_light(&mats, &view.light);
        mats_own(own, mats.col, mats.shine, &view.light);
        float a = strtof(argv[5], NULL), le = strtof(argv[6], NULL), di = strtof(argv[7], NULL);
        mj_cam_t cam;
        cam_set(&cam, v3_make(-sinf(a) * di, 0.75f + di * 0.32f, -cosf(a) * di), a, -0.20f, 0, 320);
        sea_ripples(&sea, a);
        ras_frame_reset(&f);
        stcache_reset(&sc);
        view_sky_frame(&view, &f, &cam);
        draw_t d = { .mesh = &ski, .pos = v3_make(0, 0, 0), .rot = m3_euler(0, 0.05f, le * 0.35f), .scale = 1, .racer = 0, .own = own, .steer = le * 0.4f, .dim = 1 };
        mesh_draw(&f, &sc, &mats, &view.light, &cam, &d);
        d.mesh = &rid;
        d.lean = le;
        mesh_draw(&f, &sc, &mats, &view.light, &cam, &d);
        sea_mesh(&sea, &f, &cam, &view.light, NULL);
        raster(&co, &f);
        ppm(argv[8]);
    }
    return 0;
}
