/*
 * MILA KART - two watches, one race (see kt_net.h)
 */
#include "kt_net.h"

#include <stddef.h>
#include <string.h>

enum { M_HELLO = 1, M_START, M_READY, M_LOADED, M_POS, M_CAST, M_BYE };

#define SILENCE_LOAD 20000          /* ms without a word while it loads       */
#define SILENCE_RACE 7000

typedef struct __attribute__((packed)) { uint8_t type, proto; uint32_t nonce; uint8_t mac[6], who; } m_hello_t;
typedef struct __attribute__((packed)) { uint8_t type, proto; uint32_t host, guest, seed; ktp_race_t race; uint8_t who; } m_start_t;
typedef struct __attribute__((packed)) { uint8_t type, proto; uint32_t host, guest; uint8_t who; } m_ready_t;
typedef struct __attribute__((packed)) { uint8_t type, proto; uint32_t nonce; } m_loaded_t;
typedef struct __attribute__((packed)) {
    uint8_t  i;                     /* the kart's number at its end           */
    int16_t  x, y, z;               /* 1/64 m, 1/128 m the height             */
    int16_t  vx, vy;                /* 1/256 m/s                              */
    int16_t  yaw;                   /* 1/8192 rad                             */
    int8_t   steer;
    uint8_t  heat, boost, tangle, sunk, ghost;      /* 1/50 s                 */
    uint8_t  box;                   /* 1/25 s                                 */
    uint8_t  flags;                 /* 1, 2: sliding left, right; 4 in the air; 8 it arrived; 16.. the item, why */
    float    dist, t_end, t_best;
} m_kart_t;
typedef struct __attribute__((packed)) {
    uint8_t  type, proto;
    uint32_t nonce;                 /* whose: an old race's stragglers do not count */
    uint16_t seq;
    uint8_t  n;
    m_kart_t k[NET_KARTS];
} m_pos_t;
typedef struct __attribute__((packed)) { uint8_t type, proto; uint32_t nonce; uint8_t kind, from; int8_t to; float s, lat, v; } m_cast_t;
typedef struct __attribute__((packed)) { uint8_t type, proto; uint32_t nonce; } m_bye_t;

static int16_t q16(float v, float k)
{
    v *= k;
    if (!(v < 32760.0f)) v = 32760.0f;
    if (v < -32760.0f) v = -32760.0f;
    return (int16_t)(int)(v < 0 ? v - 0.5f : v + 0.5f);
}
static uint8_t q8(float v, float k)
{
    v = v * k + 0.5f;
    return (uint8_t)(v > 255 ? 255 : v > 0 ? (int)v : 0);
}

static void pack(m_kart_t *m, const kg_net_t *k)
{
    m->x = q16(k->x, 64);
    m->y = q16(k->y, 64);
    m->z = q16(k->z, 128);
    m->vx = q16(k->vx, 256);
    m->vy = q16(k->vy, 256);
    m->yaw = q16(kt_ang(k->yaw), 8192);
    m->steer = (int8_t)q16(kt_clamp(k->steer, -1, 1), 127);
    m->heat = q8(k->heat, 50);
    m->boost = q8(k->boost, 50);
    m->tangle = q8(k->tangle, 50);
    m->sunk = q8(k->sunk, 50);
    m->ghost = q8(k->ghost, 50);
    m->box = q8(k->box, 25);
    m->flags = (uint8_t)((k->slide > 0 ? 1 : k->slide < 0 ? 2 : 0) | (k->air ? 4 : 0) | (k->done ? 8 : 0) | (k->item & 7) << 4 | (k->why == KI_HAIR ? 128 : 0));
    m->dist = k->dist;
    m->t_end = k->t_end;
    m->t_best = k->t_best;
}

/* a number of the radio's: what is not one, or is far out, is 0 */
static float num(float v, float most) { return v > -most && v < most ? v : 0; }

static void unpack(kg_net_t *k, const m_kart_t *m)
{
    memset(k, 0, sizeof *k);
    k->x = (float)m->x * (1.0f / 64);
    k->y = (float)m->y * (1.0f / 64);
    k->z = (float)m->z * (1.0f / 128);
    k->vx = (float)m->vx * (1.0f / 256);
    k->vy = (float)m->vy * (1.0f / 256);
    k->yaw = (float)m->yaw * (1.0f / 8192);
    k->steer = (float)m->steer * (1.0f / 127);
    k->heat = (float)m->heat * 0.02f;
    k->boost = (float)m->boost * 0.02f;
    k->tangle = (float)m->tangle * 0.02f;
    k->sunk = (float)m->sunk * 0.02f;
    k->ghost = (float)m->ghost * 0.02f;
    k->box = (float)m->box * 0.04f;
    k->slide = (int8_t)(m->flags & 1 ? 1 : m->flags & 2 ? -1 : 0);
    k->air = (m->flags & 4) != 0;
    k->done = (m->flags & 8) != 0;
    k->item = (m->flags >> 4) & 7;
    k->why = m->flags & 128 ? KI_HAIR : KI_YARN;
    k->dist = num(m->dist, 1e5f);
    k->t_end = num(m->t_end, 1e5f);
    k->t_best = num(m->t_best, 1e5f);
}

static void out(ktp_t *n, bool rel, const void *d, int len)
{
    if (n->send) n->send(n->ctx, rel, d, len);
}

static void hello(ktp_t *n)
{
    m_hello_t m = { .type = M_HELLO, .proto = NET_PROTO, .nonce = n->nonce, .who = n->who };
    memcpy(m.mac, n->mac, 6);
    out(n, false, &m, sizeof m);
}

void ktp_begin(ktp_t *n, const uint8_t mac[6], uint32_t nonce, uint8_t who, const ktp_race_t *mine, uint32_t now)
{
    void *ctx = n->ctx;
    void (*send)(void *, bool, const void *, int) = n->send;
    memset(n, 0, sizeof *n);
    n->ctx = ctx;
    n->send = send;
    memcpy(n->mac, mac, 6);
    n->nonce = nonce ? nonce : 1;
    n->who = who;
    n->race = *mine;
    n->state = NS_LOBBY;
    n->heard_ms = now;
    n->hello_ms = now - 1000;
}

void ktp_end(ktp_t *n)
{
    if (n->state != NS_OFF) {
        m_bye_t m = { .type = M_BYE, .proto = NET_PROTO, .nonce = n->nonce };
        for (int i = 0; i < 3; i++) out(n, false, &m, sizeof m);
    }
    n->state = NS_OFF;
}

static void gone(ktp_t *n)
{
    if (n->state == NS_OFF || n->state == NS_GONE) return;
    n->state = NS_GONE;
    n->ev |= NE_GONE;
}

/* the other left before the race began: wait for it again */
static void relobby(ktp_t *n, uint32_t now)
{
    n->state = NS_LOBBY;
    n->started = n->me_loaded = n->peer_loaded = n->role = false;
    n->peer = 0;
    n->heard_ms = now;
    n->hello_ms = now - 1000;
    n->ev = (n->ev & ~(uint32_t)NE_LOAD) | NE_LOBBY;
}

void ktp_lost(ktp_t *n)
{
    if (n->state == NS_LOADING || n->state == NS_RACE) gone(n);
    /* in the lobby: START or READY went nowhere; the next HELLO starts over */
    if (n->state == NS_LOBBY) n->started = false;
}

static void load(ktp_t *n, uint32_t now)
{
    n->state = NS_LOADING;
    n->since_ms = now;
    n->ev |= NE_LOAD;
}

static void go(ktp_t *n, uint32_t now)
{
    if (n->state == NS_LOADING && n->me_loaded && n->peer_loaded) {
        n->state = NS_RACE;
        n->heard_ms = now;
        n->ev |= NE_GO;
    }
}

void ktp_loaded(ktp_t *n)
{
    if (n->state != NS_LOADING || n->me_loaded) return;
    n->me_loaded = true;
    m_loaded_t m = { .type = M_LOADED, .proto = NET_PROTO, .nonce = n->nonce };
    out(n, true, &m, sizeof m);
}

void ktp_recv(ktp_t *n, const uint8_t *d, int len, bool rel, uint32_t now)
{
    if (n->state == NS_OFF || n->state == NS_GONE || len < 2) return;
    if (d[1] != NET_PROTO) {
        if (d[0] == M_HELLO && n->state == NS_LOBBY) n->ev |= NE_VERSION;
        return;
    }
    switch (d[0]) {
    case M_HELLO: {
        m_hello_t m;
        if (len < (int)sizeof m) return;
        memcpy(&m, d, sizeof m);
        if (n->state == NS_LOBBY) {
            n->heard_ms = now;
            if (m.nonce != n->peer) n->started = false;
            n->peer = m.nonce;
            n->peer_who = m.who;
            memcpy(n->peer_mac, m.mac, 6);
            int c = memcmp(n->mac, m.mac, 6);
            n->host = c < 0 || (c == 0 && n->nonce < m.nonce);
            n->role = true;
            if (n->host && !n->started) {
                n->started = true;
                n->seed = n->nonce ^ (m.nonce * 2654435761u);
                m_start_t s = { .type = M_START, .proto = NET_PROTO, .host = n->nonce, .guest = m.nonce, .seed = n->seed, .race = n->race, .who = n->who };
                out(n, true, &s, sizeof s);
            }
        } else if (m.nonce != n->peer && n->state == NS_LOADING) {
            relobby(n, now);
        } else if (m.nonce != n->peer) {
            gone(n);                /* it opened the lobby again: that race is over */
        }
        break;
    }
    case M_START: {
        m_start_t m;
        if (!rel || n->state != NS_LOBBY || len < (int)sizeof m) return;
        memcpy(&m, d, sizeof m);
        if (m.guest != n->nonce) return;
        n->host = false;
        n->role = true;
        n->peer = m.host;
        n->peer_who = m.who;
        n->race = m.race;
        n->seed = m.seed;
        m_ready_t r = { .type = M_READY, .proto = NET_PROTO, .host = m.host, .guest = n->nonce, .who = n->who };
        out(n, true, &r, sizeof r);
        load(n, now);
        break;
    }
    case M_READY: {
        m_ready_t m;
        if (!rel || n->state != NS_LOBBY || !n->host || len < (int)sizeof m) return;
        memcpy(&m, d, sizeof m);
        if (m.host != n->nonce || m.guest != n->peer) return;
        n->peer_who = m.who;
        load(n, now);
        break;
    }
    case M_LOADED: {
        m_loaded_t m;
        if (!rel || len < (int)sizeof m) return;
        memcpy(&m, d, sizeof m);
        /* it may come before READY did its work here: remember it */
        if (m.nonce != n->peer) return;
        n->peer_loaded = true;
        n->since_ms = now;
        break;
    }
    case M_POS: {
        m_pos_t m;
        const int head = (int)offsetof(m_pos_t, k);
        if (n->state != NS_RACE || len < head) return;
        memset(&m, 0, sizeof m);
        memcpy(&m, d, len < (int)sizeof m ? (size_t)len : sizeof m);
        if (len < head + (int)m.n * (int)sizeof m.k[0]) return;
        if (m.nonce != n->peer) return;
        n->heard_ms = now;
        if (n->have_pos && (int16_t)(uint16_t)(m.seq - n->seq_in) <= 0) return;      /* late: there is a newer one */
        n->seq_in = m.seq;
        n->have_pos = true;
        n->npos = m.n < NET_KARTS ? m.n : NET_KARTS;
        for (int i = 0; i < n->npos; i++) {
            n->pos[i].i = m.k[i].i;
            unpack(&n->pos[i].k, &m.k[i]);
        }
        n->ev |= NE_POS;
        break;
    }
    case M_CAST: {
        m_cast_t m;
        if (!rel || n->state != NS_RACE || len < (int)sizeof m) return;
        memcpy(&m, d, sizeof m);
        if (m.nonce != n->peer || n->ncast >= 8) return;
        n->heard_ms = now;
        n->cast[n->ncast++] = (kg_cast_t){ m.kind, m.from, m.to, num(m.s, 1e5f), num(m.lat, 100), num(m.v, 200) };
        break;
    }
    case M_BYE: {
        m_bye_t m;
        if (len < (int)sizeof m) return;
        memcpy(&m, d, sizeof m);
        if (m.nonce != n->peer) return;
        if (n->state == NS_LOBBY) n->started = false, n->peer = 0;
        else if (n->state == NS_LOADING) relobby(n, now);
        else gone(n);
        break;
    }
    default:
        break;
    }
}

void ktp_tick(ktp_t *n, uint32_t now)
{
    switch (n->state) {
    case NS_LOBBY:
        if (now - n->hello_ms >= 400) {
            n->hello_ms = now;
            hello(n);
        }
        break;
    case NS_LOADING:
        go(n, now);
        if (n->state == NS_LOADING && n->me_loaded && now - n->since_ms > SILENCE_LOAD) gone(n);
        break;
    case NS_RACE:
        if (now - n->heard_ms > SILENCE_RACE) gone(n);
        break;
    default:
        break;
    }
}

void ktp_send_pos(ktp_t *n, const uint8_t *i, const kg_net_t *k, int count, uint32_t now)
{
    if (n->state != NS_RACE || count <= 0 || now - n->pos_ms < 66) return;
    n->pos_ms = now;
    if (count > NET_KARTS) count = NET_KARTS;
    m_pos_t m = { .type = M_POS, .proto = NET_PROTO, .nonce = n->nonce, .seq = ++n->seq_out, .n = (uint8_t)count };
    for (int j = 0; j < count; j++) {
        pack(&m.k[j], &k[j]);
        m.k[j].i = i[j];
    }
    out(n, false, &m, (int)offsetof(m_pos_t, k) + count * (int)sizeof m.k[0]);
}

void ktp_send_cast(ktp_t *n, const kg_cast_t *c)
{
    if (n->state != NS_RACE) return;
    m_cast_t m = { .type = M_CAST, .proto = NET_PROTO, .nonce = n->nonce, .kind = c->kind, .from = c->from, .to = c->to, .s = c->s, .lat = c->lat, .v = c->v };
    out(n, true, &m, sizeof m);
}
