/*
 * BOLOS - frames to PPM without LVGL, to look at the picture and time it
 *
 *   cc -O2 -DBO_BENCH -I../main -o /tmp/bo_preview bo_preview.c ../main/bo_draw.c \
 *      ../main/bo_phys.c ../main/bo_game.c -lm && /tmp/bo_preview /tmp/bo
 *
 * Writes <prefix>-aim.ppm, -roll.ppm, -pins1..4.ppm (no words: the masks
 * come from LVGL) and prints how long each frame took.
 */
#include "bo_draw.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void save(const char *prefix, const char *name, const uint16_t *fb)
{
    char path[256];
    snprintf(path, sizeof path, "%s-%s.ppm", prefix, name);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n# bolos\n%d %d\n255\n", BO_W, BO_H);
    const uint8_t *p = (const uint8_t *)fb;
    for (int i = 0; i < BO_W * BO_H; i++) {
        uint16_t c = (uint16_t)(p[2 * i] << 8 | p[2 * i + 1]);
        uint8_t rgb[3] = { (uint8_t)((c >> 11) << 3), (uint8_t)(((c >> 5) & 63) << 2), (uint8_t)((c & 31) << 3) };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
    printf("wrote %s\n", path);
}

static double now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000.0 + t.tv_nsec / 1e6;
}

int main(int argc, char **argv)
{
    const char *prefix = argc > 1 ? argv[1] : "/tmp/bo";
    static bo_art_t art;
    static bo_phys_t ph;
    static bo_score_t sc;
    static uint16_t fb[BO_W * BO_H];
    double t0 = now_ms();
    if (!bo_art_bake(&art)) return 1;
    printf("baked in %.0f ms\n", now_ms() - t0);
    bo_phys_init(&ph, 3);
    bo_score_new(&sc);
    bo_score_add(&sc, 10, 0);
    bo_score_add(&sc, 7, 0x0C0);
    bo_score_add(&sc, 3, 0);
    bo_score_add(&sc, 8, 0x201);

    bo_view_t v;
    memset(&v, 0, sizeof v);
    v.ph = &ph;
    v.sc = &sc;
    v.show_ball = true;
    v.sweep_z = -1;
    v.cur_frame = sc.frame;
    bo_cam_aim(&v.cam);
    v.cam_still = true;
    v.show_aim = true;
    v.aim_x = 0.22f;
    v.target_x = 0.12f;
    ph.ball.p = v3_make(v.aim_x, 0.25f, BO_BALL_R);
    v.armed = BO_ARM_HAND;
    v.arm_t = 0.3f;
    v.show_map = true;
    v.map_mask = 0x3FF;
    t0 = now_ms();
    bo_render(&art, &v, fb);
    printf("aim: %.2f ms (with the background)\n", now_ms() - t0);
    t0 = now_ms();
    for (int i = 0; i < 20; i++) bo_render(&art, &v, fb);
    printf("aim: %.2f ms a frame from the cache\n", (now_ms() - t0) / 20);
    save(prefix, "aim", fb);

    /* a hook into the pocket */
    v.show_aim = false;
    v.armed = 0;
    v.show_map = false;
    float side = -1.6f, sp = 8.2f;
    float ang = bo_phys_aim(0.22f, 0.07f, sp, side);
    bo_phys_launch(&ph, 0.22f, ang, sp, side);
    bo_cam_t ca, cp;
    bo_cam_aim(&ca);
    bo_cam_pins(&cp);
    double worst = 0, sum = 0;
    int frames = 0, shot = 0;
    const float SHOTS[4] = { 0.05f, 0.25f, 0.55f, 1.4f };
    for (int step = 0; step < 9000 && !bo_phys_done(&ph); step++) {
        bo_phys_step(&ph, 0.001f);
        if (step % 33) continue;
        float s = bo_clampf((ph.ball.p.y - 3.0f) / (BO_HEAD_Y - 4.5f - 3.0f), 0, 1);
        s = s * s * (3 - 2 * s);
        bo_cam_mix(&v.cam, &ca, &cp, s);
        v.cam_still = s >= 1.0f;
        v.kmh = sp * 3.6f;
        t0 = now_ms();
        bo_render(&art, &v, fb);
        double ms = now_ms() - t0;
        sum += ms;
        frames++;
        if (ms > worst) worst = ms;
        if (ms > 4.0) printf("  slow frame %d: %.1f ms, ball y %.2f, s %.2f, still %d\n", frames, ms, ph.ball.p.y, s, v.cam_still);
        if (frames == 30) save(prefix, "roll", fb);
        if (shot < 4 && ph.t_deck >= SHOTS[shot]) {
            char name[16];
            snprintf(name, sizeof name, "pins%d", shot + 1);
            save(prefix, name, fb);
            shot++;
        }
    }
    printf("roll: %d frames, %.2f ms mean, %.2f worst; down %d\n", frames, sum / frames, worst,
           bo_phys_count_down(&ph, 0x3FF));
    return 0;
}
