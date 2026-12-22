/*
 * MAREJADA - both ends of the link on the Mac, over a radio that loses,
 * delays, repeats and shuffles (the reliable channel, like the HAL's, only
 * delays: it repeats until it arrives, in order, once).
 *
 *   cc -O2 -Wall -Wextra -fsanitize=address,undefined -o /tmp/nt tools/net_test.c main/mj_net.c && /tmp/nt
 */
#include "../main/mj_net.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint32_t at, ord; int to, len; bool rel; uint8_t d[250]; } pkt_t;
static pkt_t s_q[4096];
static int s_nq;
static uint32_t s_now, s_ord, s_rel_at[2], s_rng;
static int s_loss, s_delay, s_dup;
static net_t N[2];
static int s_big;

static uint32_t rnd(void) { return s_rng = s_rng * 1664525u + 1013904223u, s_rng >> 8; }

static void put(int to, bool rel, const void *d, int len, uint32_t at)
{
    if (s_nq >= 4096) { fprintf(stderr, "queue\n"); exit(1); }
    pkt_t *p = &s_q[s_nq++];
    p->at = at;
    p->ord = s_ord++;
    p->to = to;
    p->rel = rel;
    p->len = len;
    memcpy(p->d, d, (size_t)len);
}

static void send(void *ctx, bool rel, const void *d, int len)
{
    int to = 1 - (int)(intptr_t)ctx;
    if (len > s_big) s_big = len;
    if (len > (rel ? 242 : 250)) { fprintf(stderr, "too long: %d\n", len); exit(1); }
    if (rel) {
        uint32_t at = s_now + 5;
        while ((int)(rnd() % 100) < s_loss) at += 40;
        if (at < s_rel_at[to]) at = s_rel_at[to];
        s_rel_at[to] = at;
        put(to, true, d, len, at);
        return;
    }
    if ((int)(rnd() % 100) < s_loss) return;
    put(to, false, d, len, s_now + 2 + rnd() % (uint32_t)(s_delay + 1));
    if ((int)(rnd() % 100) < s_dup) put(to, false, d, len, s_now + 2 + rnd() % (uint32_t)(s_delay + 1));
}

static void deliver(void)
{
    for (;;) {
        int b = -1;
        for (int i = 0; i < s_nq; i++) {
            if (s_q[i].at <= s_now && (b < 0 || s_q[i].at < s_q[b].at || (s_q[i].at == s_q[b].at && s_q[i].ord < s_q[b].ord))) b = i;
        }
        if (b < 0) return;
        pkt_t p = s_q[b];
        s_q[b] = s_q[--s_nq];
        net_recv(&N[p.to], p.d, p.len, p.rel, s_now);
    }
}

/* what: 0 a whole race, 1 one leaves half way, 2 one goes silent, 3 the
 * second arrives late, 4 one leaves the lobby and comes back */
static int run(int what, uint32_t seed)
{
    static const uint8_t mac[2][6] = { { 1, 2, 3, 4, 5, 9 }, { 1, 2, 3, 4, 5, 6 } };
    s_rng = seed * 7919u + 13;
    s_nq = 0;
    s_now = 1000 + seed;
    s_rel_at[0] = s_rel_at[1] = 0;
    memset(N, 0, sizeof N);
    net_race_t want[2] = { { 0, 0, 0, 1, 2 }, { 2, 1, 1, 2, 3 } };
    bool begun[2] = { false, false }, raced[2] = { false, false }, load[2] = { false, false }, sent[2] = { false, false };
    uint32_t load_at[2] = { 0, 0 }, go_at[2] = { 0, 0 };
    bool back = false, silent = false;
    float worst = 0;
    int npos = 0;
    uint32_t t0 = s_now;
    for (; s_now - t0 < 70000; s_now += 8) {
        for (int i = 0; i < 2; i++) {
            net_t *n = &N[i];
            uint32_t e = s_now - t0;
            if (!begun[i] && e >= (i == 1 && what == 3 ? 9000u : (uint32_t)(i * 150))) {
                begun[i] = true;
                n->ctx = (void *)(intptr_t)i;
                n->send = send;
                net_look_t l = { (uint8_t)i, 1, 2, 3, 4, (uint8_t)(40 + i) };
                net_begin(n, mac[i], rnd() | 1u, &l, &want[i], s_now);
            }
            if (what == 4 && i == 1 && !back && begun[1] && e > 300) {
                back = true;
                net_end(n);
                begun[1] = false;
                continue;
            }
            if (!begun[i]) continue;
            if (silent && i == 1) continue;
            net_tick(n, s_now);
            uint32_t ev = n->ev;
            n->ev = 0;
            if (ev & NE_LOBBY) load[i] = false;
            if (ev & NE_LOAD) load[i] = true, load_at[i] = s_now + 1500 + rnd() % 5000;
            if (load[i] && s_now >= load_at[i]) net_loaded(n);
            if (ev & NE_GO) raced[i] = true, go_at[i] = s_now;
            if (n->state == NS_RACE) {
                float t = (float)(s_now - go_at[i]) / 1000.0f;
                net_pos_t p = { .x = t * 9.0f + (float)i, .z = -t * 5.0f, .y = 0.3f, .vx = 9, .vz = -5, .yaw = 1.0f, .steer = -0.5f, .lap = 1, .prog = t * 10 };
                net_send_pos(n, &p, s_now);
                if (ev & NE_POS) {
                    float et = n->pos.prog / 10.0f, x = et * 9.0f + (float)(1 - i), d = n->pos.x - x;
                    npos++;
                    if (d < 0) d = -d;
                    if (d > worst) worst = d;           /* rounding only: 2 m of prog is 1.8 m of x */
                }
                if (what == 0 && t > 30 && !sent[i]) sent[i] = true, net_send_result(n, 30.0f + (float)i, 14.5f);
                if (what == 1 && i == 1 && t > 5) net_end(n);
                if (what == 2 && i == 1 && t > 5) silent = true;
            }
        }
        deliver();
        if (what == 0 && N[0].peer_done && N[1].peer_done) break;
        if ((what == 1 || what == 2) && raced[0] && N[0].state == NS_GONE) break;
    }
    bool ok = raced[0] && raced[1] && N[1].host && !N[0].host && !memcmp(&N[0].race, &want[1], sizeof want[1]) && N[0].seed == N[1].seed && N[0].peer_look.number == 41 &&
              N[1].peer_look.number == 40 && worst < 2.0f && npos > 20;
    if (what == 0) ok = ok && N[0].peer_done && N[1].peer_done && N[0].peer_time == 31.0f && N[1].peer_time == 30.0f;
    if (what == 1 || what == 2) ok = ok && N[0].state == NS_GONE;
    if (!ok) printf("  FAILED: case %d seed %u: states %d %d raced %d %d worst %.1f\n", what, seed, N[0].state, N[1].state, raced[0], raced[1], (double)worst);
    return ok;
}

int main(void)
{
    static const char *const W[] = { "a whole race", "one leaves", "one goes silent", "the other comes late", "one leaves the lobby and returns" };
    static const int L[][3] = { { 0, 0, 0 }, { 10, 40, 5 }, { 35, 150, 20 }, { 60, 300, 20 } };
    int bad = 0;
    for (int k = 0; k < 4; k++) {
        s_loss = L[k][0], s_delay = L[k][1], s_dup = L[k][2];
        for (int w = 0; w < 5; w++) {
            int ok = 0;
            for (uint32_t s = 1; s <= 60; s++) ok += run(w, s);
            printf("loss %2d%% delay up to %3d ms: %-34s %d/60\n", s_loss, s_delay, W[w], ok);
            bad += 60 - ok;
        }
    }
    /* rubbish must not hurt */
    s_rng = 5;
    net_t *n = &N[0];
    for (int i = 0; i < 200000; i++) {
        uint8_t d[64];
        int len = (int)(rnd() % 64);
        for (int j = 0; j < len; j++) d[j] = (uint8_t)rnd();
        if (len > 1) d[0] = (uint8_t)(1 + rnd() % 8), d[1] = NET_PROTO;
        n->state = 1 + (int)(rnd() % 3);
        net_recv(n, d, len, rnd() & 1, s_now);
        s_nq = 0;
    }
    printf("rubbish: survived; the longest message is %d bytes\n%s\n", s_big, bad ? "FAILED" : "all good");
    return bad != 0;
}
