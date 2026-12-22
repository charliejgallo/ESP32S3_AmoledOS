/*
 * MAREJADA - the bench: the engine on the Mac, without LVGL nor the HAL
 *
 *   tools/bench.sh ski <kind> <lod> <sky> <angle> <lean> <dist> out.ppm
 *   tools/bench.sh place <place> <sky> <path index> <aside> <height> <turn> out.ppm
 *   tools/bench.sh race <place> <mode> <sky> <sigma> <camera> <reverse> <seconds> out.ppm
 *   tools/bench.sh sea <sky> <sigma> <yaw> <roll> out.ppm
 */
#include "../main/mj_model.h"
#include "../main/mj_pak.h"
#include "../main/mj_ras.h"
#include "../main/mj_sea.h"
#include "../main/mj_scene.h"
#include "../main/mj_view.h"
#include "../main/mj_world.h"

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
    static uint16_t above[RAS_W];
    int high = f->rows < MJ_H ? RAS_BAND * 2 : RAS_BAND;
    for (int b = 0; b < MJ_H / high; b++) {
        ras_band(co, f, b);
        ras_out(co->c, b ? above : NULL, s_fb + b * high * MJ_W, RAS_BAND, high > RAS_BAND);
        memcpy(above, co->c + (RAS_BAND - 1) * RAS_W, sizeof above);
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
    if (!strcmp(argv[1], "race")) {
        static scene_t sc;
        static game_t g;
        if (!scene_init(&sc) || !scene_place(&sc, atoi(argv[2]), atoi(argv[4]), strtof(argv[5], NULL))) return fprintf(stderr, "no scene\n"), 1;
        style_t me = { CR_CLASICA, 0, 8, 1, 8, 7 };
        look_t l;
        look_of(&l, &me);
        scene_look(&sc, 0, &l);
        for (int i = 1; i <= GM_MAXR; i++) look_rival(&l, i - 1, 0), scene_look(&sc, i, &l);
        sc.low = getenv("LOW") != NULL;
        if (getenv("DETAIL")) sc.detail = strtof(getenv("DETAIL"), NULL);
        sc.cam_mode = atoi(argv[6]) % 3;
        if (atoi(argv[6]) == 3) sc.orbit = 0.6f;
        int team[3] = { 0, 1, 2 };
        sc.world.reverse = atoi(argv[7]) != 0;
        int craft = getenv("CRAFT") ? atoi(getenv("CRAFT")) : CR_CLASICA;
        sea_step(&sc.sea, 0.03f, 0, 0);
        game_start(&g, &sc.world, &sc.sea, atoi(argv[3]), DF_NORMAL, 2, atoi(argv[7]) != 0, craft, team, 7);
        float until = strtof(argv[8], NULL);
        int full = 0, fbits = 0, fr = 0, sv = 0, stt = 0, mv = 0, mt = 0, ms = 0, mn = 0;
        while (g.t < until) {
            g.r[g.me].skill = 0.93f;
            game_pilot(&g, g.me, 0.045f);
            game_step(&g, 0.045f);
            g.ev = 0;
            scene_step(&sc, &g, 0.045f);
            if (getenv("ALL") || g.t >= until) {
                scene_build(&sc, &g, &f);
                full += f.full != 0;
                fbits |= f.full;
                fr++;
                if (getenv("DRAW")) raster(&co, &f);
                sv += f.nv;
                stt += f.nt;
                if (f.nv > mv) mv = f.nv;
                if (f.nt > mt) mt = f.nt;
                if (f.nst > ms) ms = f.nst;
                if (f.nn > mn) mn = f.nn;
            }
        }
        raster(&co, &f);
        printf("mean v %d t %d | ", sv / fr, stt / fr);
        printf("%d frames, full %d (%x), at most v %d t %d st %d n %d; now v %d t %d sp %d | speed %.1f\n", fr, full, (unsigned)fbits, mv, mt, ms, mn, f.nv, f.nt, f.nsp, (double)g.r[g.me].speed);
        ppm(argv[9]);
        scene_free(&sc);
    }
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
    if (!strcmp(argv[1], "place")) {
        static mats_t mats;
        static stcache_t sc;
        static world_t w;
        static uint16_t own[3][OWN_LUT];
        if (!world_load(&w, atoi(argv[2]))) return fprintf(stderr, "the place does not load\n"), 1;
        view_sky(&view, atoi(argv[3]));
        world_light(&w, &view.light);
        world_to_sea(&w, &sea);
        sea_state(&sea, 0.22f);
        sea_light(&sea, &view.light);
        mats_load(&mats);
        mats_light(&mats, &view.light);
        int i = atoi(argv[4]), j = (i + 2) % w.npath;
        float x = w.path[i * 2] / 16.0f, z = w.path[i * 2 + 1] / 16.0f;
        float yaw = atan2f(w.path[j * 2] / 16.0f - x, w.path[j * 2 + 1] / 16.0f - z);
        float as = strtof(argv[5], NULL), up = strtof(argv[6], NULL), tu = strtof(argv[7], NULL);
        x += cosf(yaw) * as;
        z -= sinf(yaw) * as;
        yaw += tu;
        mesh_t ski[2], rid[2];
        mesh_load(&ski[0], "m_ski_clasica_0");
        mesh_load(&rid[0], "m_rider_0");
        mesh_load(&ski[1], "m_ski_agil_1");
        mesh_load(&rid[1], "m_rider_1");
        for (int k = 0; k < 40; k++) {
            float q = (float)(k - 40) * 0.75f;
            sea_step(&sea, 0.033f, x, z);
            sea_push(&sea, x + sinf(yaw) * q, z + cosf(yaw) * q, 0.9f, -1.2f);
            sea_foam(&sea, x + sinf(yaw) * q, z + cosf(yaw) * q, 0.8f, 235);
        }
        w.t = 3;
        mj_cam_t cam;
        cam_set(&cam, v3_make(x - sinf(yaw) * 5.6f, up, z - cosf(yaw) * 5.6f), yaw, up > 5 ? -0.22f : -0.12f, up > 5 ? 0 : 0.05f, 320);
        sea_ripples(&sea, yaw);
        uint32_t t0 = mj_cycles();
        ras_frame_reset(&f);
        stcache_reset(&sc);
        view_sky_frame(&view, &f, &cam);
        world_draw(&w, &f, &sc, &mats, &view.light, &sea, &cam, 1, 4000);
        int wt = f.nt, wv = f.nv;
        for (int k = 2; k >= 0; k--) {
            rgbf c[MAT_OWN];
            memcpy(c, mats.col, sizeof c);
            if (k == 1) c[0] = rgb_hex(0x1C6FD0), c[4] = rgb_hex(0xF0D020), c[5] = rgb_hex(0x1C6FD0);
            if (k == 2) c[0] = rgb_hex(0x28A050), c[4] = rgb_hex(0xFFFFFF), c[5] = rgb_hex(0x28A050);
            mats_own(own[k], c, mats.shine, &view.light);
            float ahead = k == 0 ? 0 : (k == 1 ? 7.0f : 15.0f), si = k == 0 ? 0 : (k == 1 ? -2.6f : 3.4f), sx, sz;
            float px = x + sinf(yaw) * ahead + cosf(yaw) * si, pz = z + cosf(yaw) * ahead - sinf(yaw) * si;
            float py = sea_height(&sea, px, pz, &sx, &sz);
            draw_t d = { .mesh = &ski[k > 0], .pos = v3_make(px, py + 0.05f, pz), .rot = m3_euler(yaw, 0.10f, 0.12f), .scale = 1, .racer = k, .own = own[k], .steer = 0.2f, .dim = 1 };
            mesh_draw(&f, &sc, &mats, &view.light, &cam, &d);
            d.mesh = &rid[k > 0];
            d.lean = 0.3f;
            mesh_draw(&f, &sc, &mats, &view.light, &cam, &d);
        }
        sea_mesh(&sea, &f, &cam, &view.light, &w.sil);
        raster(&co, &f);
        printf("land v %d t %d; all v %d t %d sp %d st %d n %d full %d; %u ticks\n", wv, wt, f.nv, f.nt, f.nsp, f.nst, f.nn, f.full, mj_cycles() - t0);
        ppm(argv[8]);
    }
    if (!strcmp(argv[1], "prop")) {
        /* prop <name> <lod> <sky> <angle> <times its radius> out.ppm */
        static mats_t mats;
        static stcache_t sc;
        mesh_t m;
        char n[40];
        snprintf(n, sizeof n, "m_p_%s_%s", argv[2], argv[3]);
        if (!mesh_load(&m, n)) return fprintf(stderr, "no %s\n", n), 1;
        view_sky(&view, atoi(argv[4]));
        sea_state(&sea, 0.12f);
        sea_light(&sea, &view.light);
        sea_step(&sea, 0.033f, 0, 0);
        mats_load(&mats);
        mats_light(&mats, &view.light);
        float a = strtof(argv[5], NULL), di = strtof(argv[6], NULL) * m.radius;
        mj_cam_t cam;
        cam_set(&cam, v3_make(-sinf(a) * di, 0.4f + di * 0.22f, -cosf(a) * di), a, -0.06f, 0, 320);
        sea_ripples(&sea, a);
        ras_frame_reset(&f);
        stcache_reset(&sc);
        view_sky_frame(&view, &f, &cam);
        draw_t d = { .mesh = &m, .rot = m3_euler(0, 0, 0), .scale = 1, .racer = -1, .dim = 1 };
        mesh_draw(&f, &sc, &mats, &view.light, &cam, &d);
        sea_mesh(&sea, &f, &cam, &view.light, NULL);
        raster(&co, &f);
        ppm(argv[7]);
    }
    return 0;
}
