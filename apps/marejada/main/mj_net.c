/*
 * MAREJADA - two watches, one race (see mj_net.h)
 */
#include "mj_net.h"

#include <string.h>

enum { M_HELLO = 1, M_START, M_READY, M_LOADED, M_POS, M_RESULT, M_BYE };

#define SILENCE_LOAD 20000          /* ms without a word while it loads       */
#define SILENCE_RACE 7000

typedef struct __attribute__((packed)) { uint8_t type, proto; uint32_t nonce; uint8_t mac[6]; net_look_t look; } m_hello_t;
typedef struct __attribute__((packed)) { uint8_t type, proto; uint32_t host, guest, seed; net_race_t race; net_look_t look; } m_start_t;
typedef struct __attribute__((packed)) { uint8_t type, proto; uint32_t host, guest; net_look_t look; } m_ready_t;
typedef struct __attribute__((packed)) { uint8_t type, proto; uint32_t nonce; } m_loaded_t;
typedef struct __attribute__((packed)) {
    uint8_t  type, proto;
    uint32_t nonce;                 /* whose: an old race's stragglers do not count */
    uint16_t seq;
    int16_t  x, z, y;               /* 1/32 m, 1/64 m the height              */
    int16_t  vx, vz, vy;            /* 1/256 m/s                              */
    int16_t  yaw;                   /* 1/8192 rad                             */
    int8_t   steer;
    uint8_t  lap, boost;
    int16_t  prog;                  /* metres / 2                             */
} m_pos_t;
typedef struct __attribute__((packed)) { uint8_t type, proto; uint32_t nonce; float time, best; } m_result_t;
typedef struct __attribute__((packed)) { uint8_t type, proto; uint32_t nonce; } m_bye_t;

static void out(net_t *n, bool rel, const void *d, int len)
{
    if (n->send) n->send(n->ctx, rel, d, len);
}

static void hello(net_t *n)
{
    m_hello_t m = { .type = M_HELLO, .proto = NET_PROTO, .nonce = n->nonce, .look = n->look };
    memcpy(m.mac, n->mac, 6);
    out(n, false, &m, sizeof m);
}

void net_begin(net_t *n, const uint8_t mac[6], uint32_t nonce, const net_look_t *look, const net_race_t *mine, uint32_t now)
{
    void *ctx = n->ctx;
    void (*send)(void *, bool, const void *, int) = n->send;
    memset(n, 0, sizeof *n);
    n->ctx = ctx;
    n->send = send;
    memcpy(n->mac, mac, 6);
    n->nonce = nonce ? nonce : 1;
    n->look = *look;
    n->race = *mine;
    n->state = NS_LOBBY;
    n->heard_ms = now;
    n->hello_ms = now - 1000;
}

void net_end(net_t *n)
{
    if (n->state != NS_OFF) {
        m_bye_t m = { .type = M_BYE, .proto = NET_PROTO, .nonce = n->nonce };
        for (int i = 0; i < 3; i++) out(n, false, &m, sizeof m);
    }
    n->state = NS_OFF;
}

static void gone(net_t *n)
{
    if (n->state == NS_OFF || n->state == NS_GONE) return;
    n->state = NS_GONE;
    n->ev |= NE_GONE;
}

/* the other left before the race began: wait for it again */
static void relobby(net_t *n, uint32_t now)
{
    n->state = NS_LOBBY;
    n->started = n->me_loaded = n->peer_loaded = n->role = false;
    n->peer = 0;
    n->heard_ms = now;
    n->hello_ms = now - 1000;
    n->ev = (n->ev & ~(uint32_t)NE_LOAD) | NE_LOBBY;
}

void net_lost(net_t *n)
{
    if (n->state == NS_LOADING || n->state == NS_RACE) gone(n);
    /* in the lobby: START or READY went nowhere; the next HELLO starts over */
    if (n->state == NS_LOBBY) n->started = false;
}

static void load(net_t *n, uint32_t now)
{
    n->state = NS_LOADING;
    n->since_ms = now;
    n->ev |= NE_LOAD;
}

static void go(net_t *n, uint32_t now)
{
    if (n->state == NS_LOADING && n->me_loaded && n->peer_loaded) {
        n->state = NS_RACE;
        n->heard_ms = now;
        n->ev |= NE_GO;
    }
}

void net_loaded(net_t *n)
{
    if (n->state != NS_LOADING || n->me_loaded) return;
    n->me_loaded = true;
    m_loaded_t m = { .type = M_LOADED, .proto = NET_PROTO, .nonce = n->nonce };
    out(n, true, &m, sizeof m);
}

void net_recv(net_t *n, const uint8_t *d, int len, bool rel, uint32_t now)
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
            n->peer_look = m.look;
            memcpy(n->peer_mac, m.mac, 6);
            int c = memcmp(n->mac, m.mac, 6);
            n->host = c < 0 || (c == 0 && n->nonce < m.nonce);
            n->role = true;
            if (n->host && !n->started) {
                n->started = true;
                n->seed = n->nonce ^ (m.nonce * 2654435761u);
                m_start_t s = { .type = M_START, .proto = NET_PROTO, .host = n->nonce, .guest = m.nonce, .seed = n->seed, .race = n->race, .look = n->look };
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
        n->peer_look = m.look;
        n->race = m.race;
        n->seed = m.seed;
        m_ready_t r = { .type = M_READY, .proto = NET_PROTO, .host = m.host, .guest = n->nonce, .look = n->look };
        out(n, true, &r, sizeof r);
        load(n, now);
        break;
    }
    case M_READY: {
        m_ready_t m;
        if (!rel || n->state != NS_LOBBY || !n->host || len < (int)sizeof m) return;
        memcpy(&m, d, sizeof m);
        if (m.host != n->nonce || m.guest != n->peer) return;
        n->peer_look = m.look;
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
        if (n->state != NS_RACE || len < (int)sizeof m) return;
        memcpy(&m, d, sizeof m);
        if (m.nonce != n->peer) return;
        n->heard_ms = now;
        if (n->have_pos && (int16_t)(uint16_t)(m.seq - n->seq_in) <= 0) return;      /* late: there is a newer one */
        n->seq_in = m.seq;
        n->have_pos = true;
        net_pos_t *p = &n->pos;
        p->x = (float)m.x * (1.0f / 32.0f);
        p->z = (float)m.z * (1.0f / 32.0f);
        p->y = (float)m.y * (1.0f / 64.0f);
        p->vx = (float)m.vx * (1.0f / 256.0f);
        p->vy = (float)m.vy * (1.0f / 256.0f);
        p->vz = (float)m.vz * (1.0f / 256.0f);
        p->yaw = (float)m.yaw * (1.0f / 8192.0f);
        p->steer = (float)m.steer * (1.0f / 127.0f);
        p->lap = m.lap;
        p->boost = m.boost;
        p->prog = (float)m.prog * 2.0f;
        n->ev |= NE_POS;
        break;
    }
    case M_RESULT: {
        m_result_t m;
        if (!rel || len < (int)sizeof m) return;
        memcpy(&m, d, sizeof m);
        if (m.nonce != n->peer) return;
        n->peer_done = true;
        n->peer_time = m.time;
        n->peer_best = m.best;
        n->heard_ms = now;
        n->ev |= NE_RESULT;
        break;
    }
    case M_BYE: {
        m_bye_t m;
        if (len < (int)sizeof m) return;
        memcpy(&m, d, sizeof m);
        if (m.nonce != n->peer) return;
        if (n->state == NS_LOBBY) n->started = false, n->peer = 0;
        else if (n->state == NS_LOADING) relobby(n, now);
        else if (!n->peer_done) gone(n);
        break;
    }
    default:
        break;
    }
}

void net_tick(net_t *n, uint32_t now)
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
        if (!n->peer_done && now - n->heard_ms > SILENCE_RACE) gone(n);
        break;
    default:
        break;
    }
}

static int16_t q16(float v, float k)
{
    v *= k;
    if (v > 32760.0f) v = 32760.0f;
    if (v < -32760.0f) v = -32760.0f;
    return (int16_t)(int)(v < 0 ? v - 0.5f : v + 0.5f);
}

void net_send_pos(net_t *n, const net_pos_t *p, uint32_t now)
{
    if (n->state != NS_RACE || now - n->pos_ms < 66) return;
    n->pos_ms = now;
    m_pos_t m = { .type = M_POS, .proto = NET_PROTO, .nonce = n->nonce, .seq = ++n->seq_out, .lap = p->lap, .boost = p->boost };
    m.x = q16(p->x, 32);
    m.z = q16(p->z, 32);
    m.y = q16(p->y, 64);
    m.vx = q16(p->vx, 256);
    m.vy = q16(p->vy, 256);
    m.vz = q16(p->vz, 256);
    m.yaw = q16(p->yaw, 8192);
    m.steer = (int8_t)q16(p->steer, 127);
    m.prog = q16(p->prog, 0.5f);
    out(n, false, &m, sizeof m);
}

void net_send_result(net_t *n, float time, float best)
{
    if (n->state != NS_RACE) return;
    m_result_t m = { .type = M_RESULT, .proto = NET_PROTO, .nonce = n->nonce, .time = time, .best = best };
    out(n, true, &m, sizeof m);
}
