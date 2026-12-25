/*
 * MILA KART - both ends of the link on the Mac, over a radio that loses,
 * delays, repeats and shuffles (the reliable channel, like the HAL's, only
 * delays: it repeats until it arrives, in order, once).
 *
 *   cc -O2 -Wall -Wextra -fsanitize=address,undefined -Imain -o /tmp/nt tools/net_test.c main/kt_net.c && /tmp/nt
 */
#include "../main/kt_net.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint32_t at, ord; int to, len; bool rel; uint8_t d[250]; } pkt_t;
static pkt_t s_q[4096];
static int s_nq;
static uint32_t s_now, s_ord, s_rel_at[2], s_rng;
static int s_loss, s_delay, s_dup;
static ktp_t N[2];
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
        ktp_recv(&N[p.to], p.d, p.len, p.rel, s_now);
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
    ktp_race_t want[2] = { { 0, 0 }, { 2, 1 } };
    bool begun[2] = { false, false }, raced[2] = { false, false }, load[2] = { false, false }, sent[2] = { false, false };
    uint32_t load_at[2] = { 0, 0 }, go_at[2] = { 0, 0 };
    bool back = false, silent = false;
    float worst = 0;
    int npos = 0, casts = 0;
    bool cast_ok = true, whole = true, fin[2] = { false, false };
    uint32_t t0 = s_now;
    for (; s_now - t0 < 70000; s_now += 8) {
        for (int i = 0; i < 2; i++) {
            ktp_t *n = &N[i];
            uint32_t e = s_now - t0;
            if (!begun[i] && e >= (i == 1 && what == 3 ? 9000u : (uint32_t)(i * 150))) {
                begun[i] = true;
                n->ctx = (void *)(intptr_t)i;
                n->send = send;
                ktp_begin(n, mac[i], rnd() | 1u, (uint8_t)(1 + i), &want[i], s_now);
            }
            if (what == 4 && i == 1 && !back && begun[1] && e > 300) {
                back = true;
                ktp_end(n);
                begun[1] = false;
                continue;
            }
            if (!begun[i]) continue;
            if (silent && i == 1) continue;
            ktp_tick(n, s_now);
            uint32_t ev = n->ev;
            n->ev = 0;
            if (ev & NE_LOBBY) load[i] = false;
            if (ev & NE_LOAD) load[i] = true, load_at[i] = s_now + 1500 + rnd() % 5000;
            if (load[i] && s_now >= load_at[i]) ktp_loaded(n);
            if (ev & NE_GO) raced[i] = true, go_at[i] = s_now;
            if (n->state == NS_RACE) {
                float t = (float)(s_now - go_at[i]) / 1000.0f;
                kg_net_t p[3];
                static const uint8_t I[3] = { 0, 2, 3 };
                memset(p, 0, sizeof p);
                for (int k = 0; k < 3; k++) p[k] = (kg_net_t){ .x = t * 4.0f + (float)(i + k), .y = -t * 3, .z = 0.5f, .vx = 4, .vy = -3, .yaw = 4, .steer = -0.5f, .heat = 1.2f, .box = 7.5f, .slide = -1, .item = KI_BOX, .why = KI_HAIR, .air = true, .dist = t, .done = what == 0 && t > 30, .t_end = 30.5f };
                ktp_send_pos(n, I, p, n->host ? 3 : 1, s_now);
                if (!sent[i] && t > 3) sent[i] = true, ktp_send_cast(n, &(kg_cast_t){ KI_YARN, 0, 1, 123.5f, -2, 21 });
                if (n->ncast) {
                    const kg_cast_t *c = &n->cast[0];
                    casts += n->ncast;
                    cast_ok = cast_ok && c->kind == KI_YARN && c->from == 0 && c->to == 1 && c->s == 123.5f && c->lat == -2 && c->v == 21;
                    n->ncast = 0;
                }
                if (ev & NE_POS) {
                    npos++;
                    for (int k = 0; k < n->npos; k++) {
                        const kg_net_t *q = &n->pos[k].k;
                        float x = q->dist * 4.0f + (float)(1 - i + k), d = fabsf(q->x - x) + fabsf(q->y + q->dist * 3) + fabsf(q->z - 0.5f) + fabsf(q->vx - 4) + fabsf(q->vy + 3) + fabsf(q->yaw - (4 - 6.2831853f)) + fabsf(q->steer + 0.5f) + fabsf(q->heat - 1.2f) + fabsf(q->box - 7.5f);
                        if (d > worst) worst = d;           /* what the rounding costs */
                        whole = whole && q->slide == -1 && q->item == KI_BOX && q->why == KI_HAIR && q->air && n->pos[k].i == I[k] && n->npos == (n->host ? 1 : 3);
                        if (k == 0 && q->done && q->t_end == 30.5f) fin[i] = true;
                    }
                }
                if (what == 1 && i == 1 && t > 5) ktp_end(n);
                if (what == 2 && i == 1 && t > 5) silent = true;
            }
        }
        deliver();
        if (what == 0 && fin[0] && fin[1]) break;
        if ((what == 1 || what == 2) && raced[0] && N[0].state == NS_GONE) break;
    }
    bool ok = raced[0] && raced[1] && N[1].host && !N[0].host && !memcmp(&N[0].race, &want[1], sizeof want[1]) && N[0].seed == N[1].seed && N[0].peer_who == 2 &&
              N[1].peer_who == 1 && worst < 0.15f && npos > 20 && whole && cast_ok && casts == 2;
    if (what == 0) ok = ok && fin[0] && fin[1];
    if (what == 1 || what == 2) ok = ok && N[0].state == NS_GONE;
    if (!ok) printf("  FAILED: case %d seed %u: states %d %d raced %d %d worst %.2f casts %d whole %d\n", what, seed, N[0].state, N[1].state, raced[0], raced[1], (double)worst, casts, whole);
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
    ktp_t *n = &N[0];
    for (int i = 0; i < 200000; i++) {
        uint8_t d[200];
        int len = (int)(rnd() % 200);
        for (int j = 0; j < len; j++) d[j] = (uint8_t)rnd();
        if (len > 1) d[0] = (uint8_t)(1 + rnd() % 8), d[1] = NET_PROTO;
        n->ncast = n->ncast >= 8 ? 0 : n->ncast;
        n->state = 1 + (int)(rnd() % 3);
        ktp_recv(n, d, len, rnd() & 1, s_now);
        s_nq = 0;
    }
    printf("rubbish: survived; the longest message is %d bytes\n%s\n", s_big, bad ? "FAILED" : "all good");
    return bad != 0;
}
