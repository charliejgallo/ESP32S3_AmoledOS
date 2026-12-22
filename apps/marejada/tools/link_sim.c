/*
 * MAREJADA - a whole race between two watches, on the Mac: two games, two
 * ends of the protocol and a bad radio between them. The pilot rides both.
 * Says how far each one sees the other from where it really is.
 *
 *   tools/link_sim.sh <place> <loss %> <delay ms>
 */
#include "../main/mj_game.h"
#include "../main/mj_net.h"
#include "../main/mj_pak.h"

#include <stdio.h>
#include <string.h>

uint32_t mj_host_cycles(void);
uint32_t mj_host_cycles(void) { return 0; }

typedef struct { uint32_t at; int to, len; bool rel; uint8_t d[250]; } pkt_t;
static pkt_t s_q[512];
static int s_nq, s_loss, s_delay;
static uint32_t s_now, s_rng = 77, s_rel[2];
static net_t s_n[2];
static game_t s_g[2];
static sea_t s_sea[2];

static uint32_t rnd(void) { return mj_rnd(&s_rng) >> 4; }

static void send(void *ctx, bool rel, const void *d, int len)
{
    int to = 1 - (int)(intptr_t)ctx;
    uint32_t at = s_now + 3 + rnd() % (uint32_t)(s_delay + 1);
    if (rel) {
        while ((int)(rnd() % 100) < s_loss) at += 80;
        if (at < s_rel[to]) at = s_rel[to];
        s_rel[to] = at;
    } else if ((int)(rnd() % 100) < s_loss) {
        return;
    }
    if (s_nq >= 512) exit(1);
    pkt_t *p = &s_q[s_nq++];
    p->at = at, p->to = to, p->rel = rel, p->len = len;
    memcpy(p->d, d, (size_t)len);
}

int main(int argc, char **argv)
{
    static world_t w;
    if (argc < 4 || !mj_pak_open("assets/marejada.pak") || !world_load(&w, atoi(argv[1]))) return 1;
    s_loss = atoi(argv[2]);
    s_delay = atoi(argv[3]);
    static const uint8_t mac[2][6] = { { 1 }, { 2 } };
    net_race_t race = { (uint8_t)atoi(argv[1]), 0, 0, 1, 2 };
    bool on[2] = { false, false };
    for (int i = 0; i < 2; i++) {
        sea_init(&s_sea[i]);
        world_to_sea(&w, &s_sea[i]);
        sea_state(&s_sea[i], 0.2f);
        net_look_t l = { (uint8_t)i, 0, 0, 0, 0, 0 };
        s_n[i].send = send;
        s_n[i].ctx = (void *)(intptr_t)i;
        net_begin(&s_n[i], mac[i], 100u + (uint32_t)i, &l, &race, 0);
    }
    float worst = 0, sum = 0, jump = 0;
    v3 seen[2] = { { 0, 0, 0 }, { 0, 0, 0 } };
    int cnt = 0, end = 0;
    for (s_now = 1; s_now < 400000 && end < 2; s_now += 40) {
        for (int k = 0; k < s_nq;) {
            if (s_q[k].at <= s_now) {
                pkt_t p = s_q[k];
                memmove(&s_q[k], &s_q[k + 1], sizeof(pkt_t) * (size_t)(s_nq - k - 1));
                s_nq--;
                net_recv(&s_n[p.to], p.d, p.len, p.rel, s_now);
            } else {
                k++;
            }
        }
        end = 0;
        for (int i = 0; i < 2; i++) {
            net_t *n = &s_n[i];
            game_t *g = &s_g[i];
            net_tick(n, s_now);
            uint32_t ev = n->ev;
            n->ev = 0;
            if (ev & NE_LOAD) {
                static const int team[GM_LEGS] = { 0, 0, 0 };
                game_start(g, &w, &s_sea[i], GM_LINK, DF_NORMAL, n->race.laps, false, i ? CR_AGIL : CR_CLASICA, team, n->seed);
                if (!n->host) {
                    v3 q = g->r[0].pos;
                    g->r[0].pos = g->r[1].pos;
                    g->r[1].pos = g->r[1].net_pos = q;
                }
                net_loaded(n);
            }
            if (ev & NE_GO) on[i] = true;
            if (ev & NE_GONE) return printf("the link was lost at %u ms\n", s_now), 1;
            if (!on[i]) continue;
            racer_t *o = &g->r[1], *m = &g->r[0];
            if (ev & NE_POS) {
                const net_pos_t *p = &n->pos;
                o->net_pos = v3_make(p->x, p->y, p->z);
                o->net_vel = v3_make(p->vx, p->vy, p->vz);
                o->net_yaw = p->yaw;
                o->net_age = 0;
            }
            if (ev & NE_RESULT) o->time = n->peer_time, o->done = true;
            m->skill = i ? 0.9f : 0.95f;
            game_pilot(g, 0, 0.04f);
            game_step(g, 0.04f);
            if (g->ev & EV_FINISH) net_send_result(n, m->time, m->best_lap);
            g->ev = 0;
            net_pos_t p = { .x = m->pos.x, .y = m->pos.y, .z = m->pos.z, .vx = m->vel.x, .vy = m->vel.y, .vz = m->vel.z, .yaw = m->yaw, .steer = m->steer, .prog = m->prog };
            net_send_pos(n, &p, s_now);
            end += m->done && n->peer_done;
        }
        if (on[0] && on[1]) {
            for (int i = 0; i < 2; i++) {
                if (s_g[1 - i].r[0].done) continue;
                v3 d = v3_sub(s_g[i].r[1].pos, s_g[1 - i].r[0].pos);
                d.y = 0;
                float e = sqrtf(v3_dot(d, d));
                /* what the eye sees: a step longer or shorter than its speed asks */
                v3 st = v3_sub(s_g[i].r[1].pos, seen[i]);
                st.y = 0;
                float j = mj_abs(sqrtf(v3_dot(st, st)) - 0.04f * sqrtf(s_g[i].r[1].vel.x * s_g[i].r[1].vel.x + s_g[i].r[1].vel.z * s_g[i].r[1].vel.z));
                if (cnt > 40) jump = mj_max(jump, j), worst = mj_max(worst, e), sum += e;
                seen[i] = s_g[i].r[1].pos;
                cnt++;
            }
        }
    }
    printf("place %s loss %d%% delay %d ms: %s, times %.1f and %.1f (each heard %.1f and %.1f); seen %.1f m off on average, %.1f at worst, a step of %.2f m at worst\n",
           argv[1], s_loss, s_delay, end == 2 ? "both finished" : "DID NOT FINISH", (double)s_g[0].r[0].time, (double)s_g[1].r[0].time, (double)s_n[1].peer_time,
           (double)s_n[0].peer_time, (double)(sum / (float)(cnt - 40)), (double)worst, (double)jump);
    return end != 2;
}
