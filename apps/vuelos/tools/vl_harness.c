/*
 * VUELOS - a bench for what does not need LVGL: the reading of a saved
 * answer, the tracks between readings, the airports' band and the shapes.
 *
 *   cc -O2 -I apps/vuelos/main -I apps/vuelos/tools -o /tmp/vl_harness \
 *      apps/vuelos/tools/vl_harness.c apps/vuelos/main/vl_feed.c \
 *      apps/vuelos/main/vl_air.c apps/vuelos/main/vl_draw.c -lm
 *   /tmp/vl_harness reading.json lat lon [pak] [out.ppm]
 *
 * reading.json is a body of adsb.fi (or adsb.lol, or readsb's
 * aircraft.json) saved with curl. aos_hal.h next to this file stands in
 * for the firmware's. It prints what was read, moves the
 * aircraft 30 s on, reads the same body again 5 s after the first (nothing
 * may jump at that instant), finds
 * the airports around the place in the pack, and draws every shape at every
 * turn into a PPM to look at.
 */
#include "vuelos.h"
#include "aos_hal.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- the few HAL calls the files make ---------------------------------- */

aos_http_state_t aos_hal_http_state(int id) { (void)id; return AOS_HTTP_FAILED; }
int aos_hal_http_status(int id) { (void)id; return -1; }
const char *aos_hal_http_body(int id) { (void)id; return NULL; }
int aos_hal_http_len(int id) { (void)id; return 0; }
void aos_hal_http_release(int id) { (void)id; }
int aos_hal_http_get(const char *url, int max) { printf("  (would ask %s, %d KB)\n", url, max / 1024); return -1; }
aos_net_state_t aos_hal_net_state(void) { return AOS_NET_OFF; }
uint64_t aos_hal_uptime_ms(void) { return 0; }
void aos_hal_log(const char *tag, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    printf("  [%s] ", tag);
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
}

static char *slurp(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = malloc((size_t)n + 1);
    if (fread(b, 1, (size_t)n, f) != (size_t)n) n = 0;
    b[n] = 0;
    fclose(f);
    return b;
}

int main(int argc, char **argv)
{
    if (argc < 4) {
        fprintf(stderr, "usage: %s reading.json lat lon [pak] [out.ppm]\n", argv[0]);
        return 2;
    }
    char *body = slurp(argv[1]);
    if (!body) return 1;
    vl_feed_t f;
    memset(&f, 0, sizeof f);
    f.lat = strtof(argv[2], NULL);
    f.lon = strtof(argv[3], NULL);
    f.have_place = true;
    f.radius_km = 50;
    vl_feed_init(&f);
    int fails = 0;
    if (!vl_feed_parse(&f, body, 1000)) {
        printf("FAIL: not readsb's shape\n");
        return 1;
    }
    printf("%d aircraft within %.0f km, %d slots\n", f.count, (double)f.radius_km, f.nac);
    for (int i = 0; i < f.nac && i < 12; i++) {
        const vl_ac_t *a = &f.ac[i];
        printf("  %06X %-8s %-7s %-4s %-2s kind %d  %6.1f km E %6.1f km N  alt %s%d  gs %.0f  trk %.0f  sq %04u  %s\n",
               (unsigned)(a->hex & 0xFFFFFF), a->flight, a->reg, a->type, a->cat, a->kind, (double)a->fx,
               (double)a->fy, a->ground ? "gnd " : "", (int)a->alt_ft, (double)a->gs_kt, (double)a->trk, a->sq,
               a->desc);
    }
    /* 30 s later the same body again: the fixes are the same, so nothing
     * may jump, and each one carried on by its speed */
    for (int i = 0; i < f.nac; i++) {
        const vl_ac_t *a = &f.ac[i];
        if ((int32_t)(1000 - a->fix_ms) > 5000) continue;   /* an old fix: carried only so far */
        float x0, y0, x1, y1;
        vl_ac_pos(a, 1000, &x0, &y0);
        vl_ac_pos(a, 31000, &x1, &y1);
        float moved = sqrtf((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0));
        float want = a->has_gs && !(a->ground && a->gs_kt < 2) ? a->gs_kt * 0.000514444f * 30 : 0;
        if (fabsf(moved - want) > 0.05f) {
            printf("FAIL: %06X moved %.2f km in 30 s, %.2f expected\n", (unsigned)a->hex, (double)moved, (double)want);
            fails++;
        }
    }
    /* the source answers the same fixes again 5 s later: where each one is
     * drawn must not move at that instant (the correction fades from there) */
    float bx[VL_MAX_AC], by[VL_MAX_AC];
    for (int i = 0; i < f.nac; i++) vl_ac_pos(&f.ac[i], 6000, &bx[i], &by[i]);
    vl_feed_parse(&f, body, 6000);
    for (int i = 0; i < f.nac; i++) {
        float x, y;
        vl_ac_pos(&f.ac[i], 6000, &x, &y);
        if (fabsf(x - bx[i]) > 0.01f || fabsf(y - by[i]) > 0.01f) {
            printf("FAIL: %06X jumped %.2f km at the second reading\n", (unsigned)f.ac[i].hex,
                   (double)sqrtf((x - bx[i]) * (x - bx[i]) + (y - by[i]) * (y - by[i])));
            fails++;
        }
    }
    printf("tracks: %s\n", fails ? "FAIL" : "ok (carried by speed, no jump at a repeated reading)");

    if (argc > 4) {
        vl_air_t air;
        memset(&air, 0, sizeof air);
        vl_air_load(&air, argv[4], f.lat, f.lon, 60);
        for (int i = 0; i < air.n && i < 10; i++)
            printf("  %-4s kind %d  %6.1f km E %6.1f km N\n", air.ap[i].code, air.ap[i].kind, (double)air.ap[i].x,
                   (double)air.ap[i].y);
        vl_air_free(&air);
    }

    if (argc > 5) {
        const int cell = 40, W = cell * 24, H = cell * K_N;
        vl_fb_t fb = { calloc((size_t)W * H, 2), W, H, H };
        vl_shapes_init();
        for (int k = 0; k < K_N; k++)
            for (int t = 0; t < 24; t++)
                vl_shape_draw(&fb, k, (float)t * 15, (float)(t * cell + cell / 2), (float)(k * cell + cell / 2),
                              0xFFFFFF);
        vl_line(&fb, 3, 3, (float)W - 3, (float)H - 3, 0x3ED6C6, 200);
        vl_ring(&fb, (float)W / 2, (float)H / 2, 60, 2, 0xFF453A, 255);
        FILE *o = fopen(argv[5], "wb");
        fprintf(o, "P6\n%d %d\n255\n", W, H);
        for (int i = 0; i < W * H; i++) {
            uint16_t c = fb.px[i];
            unsigned char rgb[3] = { (unsigned char)((c >> 11) << 3), (unsigned char)(((c >> 5) & 63) << 2),
                                     (unsigned char)((c & 31) << 3) };
            fwrite(rgb, 1, 3, o);
        }
        fclose(o);
        vl_shapes_free();
        printf("shapes: %s\n", argv[5]);
    }
    vl_feed_free(&f);
    return fails ? 1 : 0;
}
