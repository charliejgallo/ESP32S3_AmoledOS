/*
 * MILA KART - a whole race between two watches, on the Mac: two games, two
 * ends of the protocol and a bad radio between them. The board's drivers
 * ride for both players. Says how far each one sees the other from where it
 * really is, and whether both watches give the same places.
 *
 *   tools/link_sim.sh <circuit> <loss %> <delay ms>
 */
#include "kt_mem.h"
#include "kt_net.h"
#include "kt_tex.h"
#include "kt_theme.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uint32_t kt_host_cycles(void);
uint32_t kt_host_cycles(void) { return 0; }
bool kt_rest(void) { return true; }

typedef struct { uint32_t at; int to, len; bool rel; uint8_t d[250]; } pkt_t;
static pkt_t s_q[512];
static int s_nq, s_loss, s_delay;
static uint32_t s_now, s_rng = 77, s_rel[2];
static ktp_t s_n[2];
static kg_t s_g[2];

static uint32_t rnd(void) { return s_rng = s_rng * 1664525u + 1013904223u, s_rng >> 8; }
static int turned(int i) { return i < 2 ? 1 - i : i; }

static void sends(void *ctx, bool rel, const void *d, int len)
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
    if (argc < 4) return 1;
    int w = atoi(argv[1]) & 3, casts = 0, hits = 0, cnt = 0;
    s_loss = atoi(argv[2]);
    s_delay = atoi(argv[3]);
    s_rng += (uint32_t)(w * 1000 + s_loss * 7 + s_delay);
    kt_next = calloc(1, sizeof(int));
    kt_theme_set(w);
    if (!ktr_init() || !kt_models_init() || !kx_init(NULL) || !kt_track_init(w) || !kt_world_init(NULL, NULL, NULL)) return 1;
    static const uint8_t mac[2][6] = { { 1 }, { 2 } };
    ktp_race_t race = { (uint8_t)w, KD_NORMAL };
    bool on[2] = { false, false };
    for (int i = 0; i < 2; i++) {
        s_n[i].send = sends;
        s_n[i].ctx = (void *)(intptr_t)i;
        ktp_begin(&s_n[i], mac[i], 100u + (uint32_t)i, (uint8_t)(i * 2), &race, 0);
    }
    float worst = 0, sum = 0;
    int end = 0;
    for (s_now = 1; s_now < 600000 && end < 2; s_now += 50) {
        for (int k = 0; k < s_nq;) {
            if (s_q[k].at > s_now) {
                k++;
                continue;
            }
            pkt_t p = s_q[k];
            memmove(&s_q[k], &s_q[k + 1], sizeof(pkt_t) * (size_t)(s_nq - k - 1));
            s_nq--;
            ktp_recv(&s_n[p.to], p.d, p.len, p.rel, s_now);
        }
        end = 0;
        for (int i = 0; i < 2; i++) {
            ktp_t *n = &s_n[i];
            kg_t *g = &s_g[i];
            ktp_tick(n, s_now);
            uint32_t ev = n->ev;
            n->ev = 0;
            if (ev & NE_LOAD) {
                kg_setup_t u;
                const uint8_t who[2] = { n->who, n->peer_who };
                kg_setup(&u, n->host ? KG_HOST : KG_GUEST, true, who, n->seed % 5);
                u.seed = n->seed | 1u;
                kg_start(g, &u);
                ktp_loaded(n);
            }
            if (ev & NE_GO) on[i] = true;
            if (ev & NE_GONE) return printf("the link was lost at %u ms\n", s_now), 1;
            if (!on[i]) continue;
            if (ev & NE_POS)
                for (int k = 0; k < n->npos; k++) kg_net_in(g, turned(n->pos[k].i), &n->pos[k].k);
            for (int k = 0; k < n->ncast; k++) {
                kg_cast_t c = n->cast[k];
                c.from = (uint8_t)turned(c.from);
                if (c.to >= 0) c.to = (int8_t)turned(c.to);
                kg_net_cast(g, &c);
                casts++;
            }
            n->ncast = 0;
            const kg_input_t in = { 0 };
            for (int k = 0; k < 3; k++) {
                kg_step(g, &in);
                hits += (g->k[0].ev & KG_EV_HIT) != 0;
            }
            for (int k = 0; k < g->ncast; k++) ktp_send_cast(n, &g->cast[k]);
            g->ncast = 0;
            static const uint8_t I[3] = { 0, 2, 3 };
            kg_net_t m[3];
            for (int k = 0; k < 3; k++) kg_net_out(g, I[k], &m[k]);
            ktp_send_pos(n, I, m, n->host ? 3 : 1, s_now);
            bool all = true;
            for (int k = 0; k < g->karts; k++) all = all && g->k[k].done;
            end += all;
        }
        if (on[0] && on[1])
            for (int i = 0; i < 2; i++) {
                const kg_kart_t *a = &s_g[i].k[1], *b = &s_g[1 - i].k[0];
                float d = sqrtf((a->x - b->x) * (a->x - b->x) + (a->y - b->y) * (a->y - b->y));
                if (++cnt > 40 && !b->done) sum += d, worst = d > worst ? d : worst;
            }
    }
    bool same = true;
    for (int k = 0; k < KG_KARTS; k++) same = same && s_g[0].k[k].place == s_g[1].k[turned(k)].place && fabsf(s_g[0].k[k].t_end - s_g[1].k[turned(k)].t_end) < 0.001f;
    printf("circuit %d loss %d%% delay %d ms: %s, places %d %d %d %d %s, %.1f and %.1f s; seen %.2f m off on average, %.1f at worst; %d thrown across, %d hits\n", w, s_loss, s_delay,
           end == 2 ? "all arrived" : "DID NOT FINISH", s_g[0].k[0].place, s_g[0].k[1].place, s_g[0].k[2].place, s_g[0].k[3].place, same ? "on both" : "NOT THE SAME",
           (double)s_g[0].k[0].t_end, (double)s_g[1].k[0].t_end, (double)(sum / (float)(cnt - 40)), (double)worst, casts, hits);
    return end != 2 || !same;
}
