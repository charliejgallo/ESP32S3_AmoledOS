/*
 * BOLOS - the bench: the swing reader and the lane, without LVGL
 *
 *   cc -O2 -I../main -o /tmp/bo_bench bo_bench.c ../main/bo_swing.c \
 *      ../main/bo_synth.c ../main/bo_phys.c ../main/bo_game.c -lm
 *
 *   bo_bench swing            the reader against the synthetic arm: wrist and
 *                             hand, the watch turned every which way
 *   bo_bench replay f.csv     a recorded swing from the watch (t_ms,ax..gz)
 *   bo_bench pins [n]         n balls at every spot of the lane: pinfall
 *   bo_bench game [n]         n whole games of a bot that aims at the pocket
 */
#ifndef BO_NO_PHYS
#include "bo_game.h"
#include "bo_phys.h"
#endif
#include "bo_swing.h"
#include "bo_synth.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bo_swing_t SW;

static uint32_t rng = 777;
static float frnd(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return (float)(rng & 0xFFFFFF) / 16777216.0f;
}

static v3 rand_rot(void)
{
    v3 ax = v3_norm(v3_make(frnd() * 2 - 1, frnd() * 2 - 1, frnd() * 2 - 1));
    return v3_scale(ax, frnd() * BO_PI);
}

/* one synthetic swing through the reader */
static int run_swing(const bo_synth_params_t *p, bo_throw_t *out)
{
    static bo_synth_t sy;
    bo_synth_init(&sy, p);
    bo_swing_defaults(&SW.cfg);
    bo_swing_reset(&SW, 1000);
    float t = 0, end = bo_synth_duration(&sy);
    int got = 0;
    while (t < end) {
        bo_imu_s s;
        bo_synth_sample(&sy, t, &s);
        s.t = 1000 + (uint32_t)(t * 1000.0f);
        bo_swing_add(&SW, &s);
        if (p->hold == BO_HOLD_WRIST && !got) {
            int r = bo_swing_poll_wrist(&SW, s.t, 8000, out);
            if (r) got = r;
        }
        t += 0.007f + frnd() * 0.002f;
    }
    if (p->hold == BO_HOLD_HAND) {
        uint32_t lift = 1000 + (uint32_t)((bo_synth_release_t(&sy) * 1000.0f) + p->lift_ms);
        bo_swing_eval_hand(&SW, lift, out);
        return out->why == BO_SW_OK;
    }
    return got == 1;
}

static void cmd_swing(void)
{
    static const float OM[] = { 90, 150, 210, 300 };
    static const float LAT[] = { -25, 0, 25 };
    static const float TW[] = { -45, 0, 45 };
    for (int hold = 0; hold < 2; hold++) {
        for (int pass = 0; pass < 2; pass++) {
            /* pass 0: the watch as it is usually worn / held; 1: turned at random */
            double e_spd = 0, e_dir = 0, e_tw = 0, m_spd = 0, m_dir = 0, m_tw = 0;
            int n = 0, fail = 0;
            for (int rep = 0; rep < (pass ? 12 : 1); rep++) {
                for (unsigned a = 0; a < 4; a++)
                    for (unsigned b = 0; b < 3; b++)
                        for (unsigned c = 0; c < 3; c++) {
                            bo_synth_params_t p;
                            bo_synth_defaults(&p);
                            p.hold = hold;
                            p.omega_dps = OM[a];
                            p.lat_dps = LAT[b];
                            p.twist_deg = TW[c];
                            p.yaw_deg = frnd() * 360;
                            p.seed = rng;
                            if (pass) p.mount = rand_rot();
                            p.lift_ms = 10 + frnd() * 40;
                            bo_throw_t t;
                            if (!run_swing(&p, &t)) {
                                fail++;
                                if (fail < 4)
                                    printf("   fail: hold %d om %.0f lat %.0f tw %.0f why %d peak %.0f sweep %.0f\n",
                                           hold, p.omega_dps, p.lat_dps, p.twist_deg, t.why, t.peak_dps, t.sweep_deg);
                                continue;
                            }
                            float want_dir = atan2f(p.lat_dps, p.omega_dps) / BO_DEG;
                            float want_spd = sqrtf(p.omega_dps * p.omega_dps + p.lat_dps * p.lat_dps);
                            float ds = bo_minf(t.peak_dps, 256) - bo_minf(want_spd, 256);
                            float dd = t.dir_deg - want_dir, dt = t.twist_deg - p.twist_deg;
                            if ((bo_absf(dd) > 6 || bo_absf(dt) > 10) && getenv("BO_VERBOSE"))
                                printf("   off: hold %d om %.0f lat %+.0f tw %+.0f | dir %.1f (%.1f) twist %.1f peak %.0f"
                                       " sweep %.0f clip %d chk %.2f\n", hold, p.omega_dps, p.lat_dps, p.twist_deg,
                                       t.dir_deg, want_dir, t.twist_deg, t.peak_dps, t.sweep_deg, t.clipped, t.gyro_check);
                            e_spd += ds * ds; e_dir += dd * dd; e_tw += dt * dt;
                            if (bo_absf(ds) > m_spd) m_spd = bo_absf(ds);
                            if (bo_absf(dd) > m_dir) m_dir = bo_absf(dd);
                            if (bo_absf(dt) > m_tw) m_tw = bo_absf(dt);
                            n++;
                        }
            }
            printf("%-6s %-9s: %3d swings, %d not read | rms err: speed %5.1f dps, dir %4.1f deg, twist %4.1f deg"
                   " | worst %5.1f %4.1f %4.1f\n",
                   hold ? "hand" : "wrist", pass ? "any angle" : "as worn", n, fail, n ? sqrt(e_spd / n) : 0,
                   n ? sqrt(e_dir / n) : 0, n ? sqrt(e_tw / n) : 0, m_spd, m_dir, m_tw);
        }
    }
    /* the mapping, and what is not a throw */
    bo_swing_cfg_t c;
    bo_swing_defaults(&c);
    printf("\nspeed map: ");
    for (int d = 40; d <= 280; d += 40) printf("%d dps -> %.1f km/h  ", d, bo_swing_speed_of(&c, (float)d) * 3.6f);
    printf("\n");
    {
        /* a still watch, a twitch, a slow wave */
        bo_synth_params_t p;
        bo_synth_defaults(&p);
        bo_throw_t t;
        p.omega_dps = 40;
        run_swing(&p, &t);
        printf("slow wave (40 dps):  why %d (2 = weak)\n", t.why);
        p.omega_dps = 200;
        p.back_deg = 10;
        run_swing(&p, &t);
        printf("twitch (10 deg):     why %d (3 = short), sweep %.0f\n", t.why, t.sweep_deg);
        p.back_deg = 60;
        p.hold = BO_HOLD_WRIST;
        p.omega_dps = 45;
        run_swing(&p, &t);
        printf("wrist, too slow:     why %d\n", t.why);
    }
    /* the sign check: the gyro turned the other way round must be caught */
    {
        bo_synth_params_t p;
        bo_synth_defaults(&p);
        p.twist_deg = 30;
        p.lat_dps = 20;
        static bo_synth_t sy;
        bo_synth_init(&sy, &p);
        bo_swing_defaults(&SW.cfg);
        bo_swing_reset(&SW, 1000);
        for (float t = 0; t < bo_synth_duration(&sy); t += 0.008f) {
            bo_imu_s s;
            bo_synth_sample(&sy, t, &s);
            s.t = 1000 + (uint32_t)(t * 1000);
            for (int k = 0; k < 3; k++) s.g[k] = -s.g[k];
            bo_swing_add(&SW, &s);
        }
        bo_throw_t t;
        bo_swing_eval_hand(&SW, 1000 + (uint32_t)(bo_synth_release_t(&sy) * 1000 + 20), &t);
        printf("gyro sign flipped:   check %+.2f after correction, dir %.1f (want %.1f), twist %.1f (want 30)\n",
               t.gyro_check, t.dir_deg, atan2f(20, 170) / BO_DEG, t.twist_deg);
    }
}

static void cmd_replay(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) {
        printf("no %s\n", path);
        return;
    }
    bo_swing_defaults(&SW.cfg);
    char line[256];
    int first = 1;
    uint32_t lift = 0;
    int wrist = 0;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#') {
            unsigned v;
            if (sscanf(line, "# lift %u", &v) == 1) lift = v;
            if (strstr(line, "wrist")) wrist = 1;
            continue;
        }
        bo_imu_s s;
        unsigned t;
        if (sscanf(line, "%u,%f,%f,%f,%f,%f,%f", &t, &s.a[0], &s.a[1], &s.a[2], &s.g[0], &s.g[1], &s.g[2]) != 7)
            continue;
        s.t = t;
        if (first) {
            bo_swing_reset(&SW, t);
            first = 0;
        }
        bo_swing_add(&SW, &s);
        if (wrist) {
            bo_throw_t o;
            if (bo_swing_poll_wrist(&SW, t, 8000, &o) == 1) {
                printf("wrist: thrown at %u: %.1f km/h dir %.1f twist %.1f peak %.0f dps\n", o.t_peak,
                       o.speed * 3.6f, o.dir_deg, o.twist_deg, o.peak_dps);
                wrist = 2;
            }
        }
    }
    fclose(f);
    if (lift) {
        bo_throw_t o;
        bo_swing_eval_hand(&SW, lift, &o);
        printf("hand: why %d, %.1f km/h, peak %.0f dps, sweep %.0f back %.0f, dir %.1f, twist %.1f, |a| %.2f g,"
               " clipped %d, check %+.2f, %d samples at %.0f Hz\n",
               o.why, o.speed * 3.6f, o.peak_dps, o.sweep_deg, o.back_deg, o.dir_deg, o.twist_deg, o.acc_g, o.clipped,
               o.gyro_check, o.n, o.hz);
    }
}

#ifndef BO_NO_PHYS
/* ------------------------------------------------------------------ pins */

static int roll_one(bo_phys_t *ph, float x, float ang, float v, float spin, uint16_t standing)
{
    bo_phys_rack(ph, standing);
    bo_phys_launch(ph, x, ang, v, spin);
    for (int i = 0; i < 9000 && !bo_phys_done(ph); i++) bo_phys_step(ph, 0.001f);
    return bo_phys_count_down(ph, standing);
}

static void cmd_pins(int n)
{
    static bo_phys_t ph;
    bo_phys_init(&ph, 99);
    printf("strike rate by where the ball meets the head pin (x at the pins), straight balls at 8 m/s\n");
    for (float xh = -0.30f; xh <= 0.301f; xh += 0.05f) {
        int strikes = 0, total = 0;
        for (int k = 0; k < n; k++) {
            float ang = (-1.5f + 3.0f * frnd()) * BO_DEG;
            float x0 = xh - tanf(ang) * BO_HEAD_Y;
            int d = roll_one(&ph, x0, ang, 8.0f, 0, 0x3FF);
            strikes += d == 10;
            total += d;
        }
        printf("  x %+5.2f: strikes %3d%%  mean %.1f\n", xh, strikes * 100 / n, (float)total / n);
    }
    printf("hooks aimed at a point: the pocket is the 1-3 (x +0.06) for a ball hooking left\n");
    static const float TGT[] = { -0.02f, 0.02f, 0.04f, 0.06f, 0.08f, 0.10f, 0.13f };
    for (int sp = 0; sp < 3; sp++) {
        float side = sp == 0 ? -0.8f : (sp == 1 ? -1.6f : -2.4f);
        printf(" side %.1f m/s (from x 0.25, 8 m/s):\n", side);
        for (unsigned k = 0; k < sizeof TGT / sizeof TGT[0]; k++) {
            float a = bo_phys_aim(0.25f, TGT[k], 8.0f, side);
            int strikes = 0, total = 0;
            float xm = 0;
            for (int r = 0; r < n; r++) {
                float aa = a + (frnd() - 0.5f) * 0.10f * BO_DEG;
                int d = roll_one(&ph, 0.25f, aa, 8.0f, side, 0x3FF);
                strikes += d == 10;
                total += d;
                xm += ph.hit_x;
            }
            printf("   aim %+.2f (%.2f deg): at pins %+.3f, strikes %3d%%, mean %.1f\n", TGT[k], a / BO_DEG,
                   xm / n, strikes * 100 / n, (float)total / n);
        }
    }
}

static void cmd_game(int n)
{
    static bo_phys_t ph;
    static bo_score_t sc;
    bo_phys_init(&ph, 5);
    int sum = 0, best = 0, strikes = 0, spares = 0, balls = 0;
    for (int g = 0; g < n; g++) {
        bo_score_new(&sc);
        while (!bo_score_over(&sc)) {
            uint16_t st = bo_score_standing(&sc);
            float x = 0.22f, spin = -1.6f, ang = bo_phys_aim(0.22f, 0.065f, 8.2f, -1.6f);
            if (st != 0x3FF) {
                /* a spare: aim at the middle of what stands */
                float sx = 0;
                int c = 0;
                for (int i = 0; i < 10; i++)
                    if (st & (1 << i)) {
                        sx += bo_pin_spot[i][0];
                        c++;
                    }
                sx = c ? sx / c : 0;
                x = sx * 0.5f;
                ang = atanf((sx - x) / BO_HEAD_Y);
                spin = 0;
            }
            x += (frnd() - 0.5f) * 0.10f;
            ang += (frnd() - 0.5f) * 0.6f * BO_DEG;
            int d = roll_one(&ph, x, ang, 7.5f + frnd() * 1.5f, spin, st);
            uint16_t left = st & ~bo_phys_down_mask(&ph, st);
            int ev = bo_score_add(&sc, (int)d, left);
            if (ev & BO_EV_STRIKE) strikes++;
            if (ev & BO_EV_SPARE) spares++;
            balls++;
        }
        int s = bo_score_total(&sc);
        sum += s;
        if (s > best) best = s;
    }
    printf("%d games: mean %.1f, best %d, strikes %.1f a game, spares %.1f a game, %d balls\n", n, (float)sum / n,
           best, (float)strikes / n, (float)spares / n, balls);
    /* the scoring itself: a perfect game, all spares, all nines */
    bo_score_new(&sc);
    for (int i = 0; i < 12; i++) bo_score_add(&sc, 10, 0);
    printf("twelve strikes: %d (300)\n", bo_score_total(&sc));
    bo_score_new(&sc);
    for (int i = 0; i < 21; i++) bo_score_add(&sc, (i & 1) ? 1 : 9, (i & 1) ? 0 : 1);
    printf("all 9-spare + 9: %d (190)\n", bo_score_total(&sc));
    bo_score_new(&sc);
    for (int i = 0; i < 20; i++) bo_score_add(&sc, (i & 1) ? 0 : 9, 1);
    printf("all 9-miss: %d (90)\n", bo_score_total(&sc));
}

#endif

int main(int argc, char **argv)
{
    const char *cmd = argc > 1 ? argv[1] : "swing";
    if (!strcmp(cmd, "swing")) cmd_swing();
    else if (!strcmp(cmd, "replay") && argc > 2) cmd_replay(argv[2]);
#ifndef BO_NO_PHYS
    else if (!strcmp(cmd, "pins")) cmd_pins(argc > 2 ? atoi(argv[2]) : 40);
    else if (!strcmp(cmd, "game")) cmd_game(argc > 2 ? atoi(argv[2]) : 50);
#endif
    else printf("swing | replay f.csv | pins [n] | game [n]\n");
    return 0;
}
