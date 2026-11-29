/*
 * GECKO - the test bench on the Mac: the game's own code, no LVGL.
 *
 *   ./build.sh
 *   /tmp/gkb frame <seed> <seconds> out.ppm     the bot runs that long, one frame
 *   /tmp/gkb strip <seed> <seconds> out.ppm     eight frames up to then, a sheet
 *   /tmp/gkb drive <seed> <seconds>             the bot runs: how far, how it ended
 *   /tmp/gkb bench <seed>                       Mac time per frame, by part
 *   /tmp/gkb corner <seed> out.ppm              frames through the first corner
 */
#include "gk_art.h"
#include "gk_game.h"
#include "gk_pak.h"
#include "gk_render.h"
#include "gk_tex.h"
#include "gk_world.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

extern uint32_t gk_px_drawn;
extern int gk_dbg_parts;
extern int gk_dbg_kinds;
extern int gk_dbg_nopix;

static gk_theme_t s_th[TH_N];
static gk_world_t s_w;
static gk_game_t s_g;
static uint16_t s_fb[GK_W * GK_H];
static uint8_t s_mask[GK_W * GK_BAND];

static uint8_t s_fullmask[GK_W * GK_H];

static void render(gk_render_t *r, uint16_t *fb)
{
    gk_render_prepare(r, &s_g);
    for (int y0 = 0; y0 < GK_H; y0 += GK_BAND) {
        gk_img_t im;
        gk_img_init(&im, fb, GK_W, GK_H);
        gk_img_clip(&im, 0, y0, GK_W, y0 + GK_BAND);
        gk_render_band(r, &im, s_mask, y0, y0 + GK_BAND);
        memcpy(&s_fullmask[y0 * GK_W], s_mask, GK_W * GK_BAND);
    }
}

static void write_ppm(const char *path, const uint16_t *fb, int w, int h)
{
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int i = 0; i < w * h; i++) {
        uint16_t c = (uint16_t)((fb[i] >> 8) | (fb[i] << 8));
        uint8_t px[3] = { (uint8_t)(((c >> 11) & 31) << 3), (uint8_t)(((c >> 5) & 63) << 2), (uint8_t)((c & 31) << 3) };
        fwrite(px, 1, 3, f);
    }
    fclose(f);
}

static const char *state_name(int s)
{
    static const char *n[] = { "ready", "run", "fall", "crash", "over" };
    return s >= 0 && s <= 4 ? n[s] : "?";
}

static void setup(uint32_t seed)
{
    gk_world_init(&s_w, seed, 0.0f);
    gk_game_init(&s_g, &s_w, seed, 0.0f);
    s_g.bot = true;
}

/* the bot runs for 'secs'; returns false if the run ended */
static bool run_for(float secs, bool quiet)
{
    const float dt = 1.0f / 30.0f;
    for (float t = 0; t < secs; t += dt) {
        gk_game_bot(&s_g);
        gk_game_step(&s_g, dt);
        uint32_t ev = s_g.events;
        s_g.events = 0;
        if (!quiet && (ev & (EV_CRASH | EV_FALL)))
            printf("  %s at %.0f m (run s=%.1f/%.1f d=%.2f y=%.2f)\n", ev & EV_CRASH ? "crash" : "fall", s_g.dist,
                   s_g.s, s_w.run[s_g.slot].len, s_g.d, s_g.y);
        if (s_g.state == GS_OVER) return false;
    }
    return true;
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: gkb frame|strip|drive|bench|corner <seed> ...\n");
        return 1;
    }
    const char *pak0 = getenv("GKB_PAK");
    bool pak_ok = pak0 && gk_pak_open(pak0);
    for (int t = 0; t < TH_N; t++) {
        if (pak_ok && gk_tex_load(&s_th[t], t)) continue;
        gk_tex_free(&s_th[t]);
        if (!gk_tex_make(&s_th[t], t)) {
            fprintf(stderr, "textures failed\n");
            return 1;
        }
    }
    gk_render_t *r = gk_render_new();
    gk_render_themes(r, s_th);
    gk_render_gecko(r, getenv("GKB_NOGECKO") ? NULL : gk_render_gecko_shapes, NULL);
    static gk_art_t art;
    static gk_coins_t coins;
    /* GKB_PAK=assets/gecko.pak: the rendered gecko and worlds */
    if (pak_ok && gk_coins_load(&coins)) gk_render_coins(r, &coins);
    if (pak_ok && !getenv("GKB_NOGECKO") && gk_art_load(&art)) {
        gk_art_skin(&art, getenv("GKB_SKIN") ? atoi(getenv("GKB_SKIN")) : 0);
        gk_render_gecko(r, gk_art_draw_gecko, &art);
    }
    if (getenv("GKB_PARTS")) gk_dbg_parts = atoi(getenv("GKB_PARTS"));
    if (getenv("GKB_KINDS")) gk_dbg_kinds = atoi(getenv("GKB_KINDS"));
    if (getenv("GKB_NOPIX")) gk_dbg_nopix = 1;
    uint32_t seed = (uint32_t)atoi(argv[2]);
    setup(seed);
    const char *cmd = argv[1];
    if (!strcmp(cmd, "frame") && argc >= 5) {
        run_for((float)atof(argv[3]), false);
        render(r, s_fb);
        write_ppm(argv[4], s_fb, GK_W, GK_H);
        if (argc >= 6) {
            static uint16_t mk[GK_W * GK_H];
            for (int i = 0; i < GK_W * GK_H; i++) mk[i] = s_fullmask[i] == 1 ? 0xE007 : s_fullmask[i] == 2 ? 0x1FF8 : 0;
            write_ppm(argv[5], mk, GK_W, GK_H);
        }
        printf("%.0f m, %d coins, %s\n", s_g.dist, s_g.coins, state_name(s_g.state));
    } else if (!strcmp(cmd, "strip") && argc >= 5) {
        float secs = (float)atof(argv[3]);
        static uint16_t sheet[GK_W * 4 * GK_H * 2];
        for (int k = 0; k < 8; k++) {
            run_for(secs / 8.0f, false);
            render(r, s_fb);
            int ox = (k % 4) * GK_W, oy = (k / 4) * GK_H;
            for (int y = 0; y < GK_H; y++) memcpy(&sheet[(oy + y) * GK_W * 4 + ox], &s_fb[y * GK_W], GK_W * 2);
        }
        write_ppm(argv[4], sheet, GK_W * 4, GK_H * 2);
        printf("%.0f m, %d coins, %s\n", s_g.dist, s_g.coins, state_name(s_g.state));
    } else if (!strcmp(cmd, "corner") && argc >= 4) {
        /* to just before the first corner, then 8 frames 0.1 s apart */
        while (s_g.state != GS_OVER && s_g.turns_done == 0) {
            gk_run_t *run = &s_w.run[s_g.slot];
            if (s_g.s > run->len - 7.0f) break;
            run_for(1.0f / 30.0f, true);
        }
        static uint16_t sheet[GK_W * 4 * GK_H * 2];
        for (int k = 0; k < 8; k++) {
            run_for(0.08f, false);
            printf("frame %d: s %.1f/%.1f d %.2f y %.2f turns %d yaw %.2f cam %.2f wx %.1f wz %.1f cam %.1f %.1f\n", k, s_g.s,
                   s_w.run[s_g.slot].len, s_g.d, s_g.y, s_g.turns_done, s_g.heading, s_g.cam_yaw, s_g.wx, s_g.wz,
                   s_g.cam_x, s_g.cam_z);
            render(r, s_fb);
            int ox = (k % 4) * GK_W, oy = (k / 4) * GK_H;
            for (int y = 0; y < GK_H; y++) memcpy(&sheet[(oy + y) * GK_W * 4 + ox], &s_fb[y * GK_W], GK_W * 2);
        }
        write_ppm(argv[3], sheet, GK_W * 4, GK_H * 2);
    } else if (!strcmp(cmd, "runs")) {
        for (int i = 0; i < GK_RUNS; i++) {
            gk_run_t *q = &s_w.run[i];
            if (!q->used) continue;
            printf("slot %d: A (%.1f, %.1f) h %d len %.1f s0 %.1f end %d theme %d pieces %d items %d\n", i, q->ax, q->az,
                   q->h, q->len, q->s0, q->end, q->theme, q->npiece, q->nitem);
        }
        printf("chain:");
        for (int k = 0; k < s_w.nchain; k++) printf(" %d", s_w.chain[k]);
        printf("  alt %d %d\n", s_w.alt[0], s_w.alt[1]);
    } else if (!strcmp(cmd, "drive") && argc >= 4) {
        float secs = (float)atof(argv[3]);
        bool alive = run_for(secs, false);
        printf("%s: %.0f m, %d coins, %d corners, speed %.1f m/s\n", alive ? "still running" : "over", s_g.dist,
               s_g.coins, s_g.turns_done, s_g.speed);
    } else if (!strcmp(cmd, "prof")) {
        /* the frame by parts, as the app logs it on the board (Mac ms), over
         * 'secs' of the bot's run; then the sprites by kind */
        float secs = argc >= 4 ? (float)atof(argv[3]) : 30.0f;
        uint32_t *cyc = gk_render_cycles(r);
        uint64_t sum[GK_PROF_N] = { 0 };
        int frames = 0;
        /* the same run three times, each part's best of the three: other
         * work on the Mac only ever adds */
        uint64_t best[GK_PROF_N];
        for (int k = 0; k < GK_PROF_N; k++) best[k] = ~0ull;
        uint64_t px = 0;
        for (int rep = 0; rep < 3; rep++) {
            setup(seed);
            memset(sum, 0, sizeof sum);
            frames = 0;
            gk_px_drawn = 0;
            for (float t = 0; t < secs; t += 1.0f / 30.0f) {
                if (!run_for(1.0f / 30.0f, true)) break;
                render(r, s_fb);
                for (int k = 0; k < GK_PROF_N; k++) {
                    sum[k] += cyc[k];
                    cyc[k] = 0;
                }
                frames++;
            }
            for (int k = 0; k < GK_PROF_N; k++) if (sum[k] < best[k]) best[k] = sum[k];
            px = gk_px_drawn;
        }
        memcpy(sum, best, sizeof sum);
        printf("sprite pixels %.0f k/frame | ", (double)px / 1000.0 / frames);
        static const char *nm[GK_PROF_N] = { "step", "prep", "sky", "wall", "floor", "sprite", "hud", "copy", "wait" };
        printf("%d frames to %.0f m, us/frame on the Mac:", frames, s_g.dist);
        for (int k = 1; k < 6; k++) printf(" %s %.0f", nm[k], (double)sum[k] / 240.0 / frames);
        uint32_t *cnt, *kc = gk_render_kind_stats(r, &cnt);
        static const char *kn[6] = { "coin", "box", "scenery", "gecko", "shadow", "obstacle" };
        printf("\n  sprites by kind (us/frame, count/frame):");
        for (int k = 0; k < 6; k++) printf(" %s %.0f/%.1f", kn[k], (double)kc[k] / 240.0 / frames, (double)cnt[k] / frames);
        printf("\n");
    } else if (!strcmp(cmd, "bench")) {
        clock_t c0 = clock();
        int frames = 0;
        uint32_t *cyc = gk_render_cycles(r);
        (void)cyc;
        while (frames < 600 && run_for(1.0f / 30.0f, true)) {
            render(r, s_fb);
            frames++;
        }
        double ms = (double)(clock() - c0) * 1000.0 / CLOCKS_PER_SEC;
        printf("%d frames, %.2f ms a frame on the Mac (%.0f m)\n", frames, ms / frames, s_g.dist);
    } else {
        fprintf(stderr, "?\n");
        return 1;
    }
    return 0;
}
