/*
 * MAREJADA - two watches, one race: the protocol
 *
 * Knows nothing of the radio: it is handed what arrives and hands back what
 * to send, so tools/net_test.c runs both ends on the Mac with losses,
 * delays, repeats and disorder.
 *
 *   HELLO   (fast, every 400 ms in the lobby)  nonce, MAC, how it looks
 *   START   (reliable, host -> guest)          the race: place, sky, sea...
 *   READY   (reliable, guest -> host)
 *   LOADED  (reliable, both)                   the place is in memory: when
 *                                              both have it, the countdown
 *   POS     (fast, 15 a second)                where it is, how it goes
 *   RESULT  (reliable)                         its time
 *   BYE     (fast, three times)
 *
 * The lower MAC is the host, and its race is the one that is run.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define NET_PROTO 1

enum { NS_OFF = 0, NS_LOBBY, NS_LOADING, NS_RACE, NS_GONE };
/* what happened since the last time it was asked */
enum { NE_LOAD = 1, NE_GO = 2, NE_GONE = 4, NE_VERSION = 8, NE_RESULT = 16, NE_POS = 32,
       NE_LOBBY = 64 };             /* the other left while loading: waiting again */

typedef struct { uint8_t craft, paint, paint2, suit, helmet, number; } net_look_t;
typedef struct { uint8_t place, reverse, sky, sea, laps; } net_race_t;
typedef struct {
    float x, y, z, vx, vy, vz, yaw, steer;
    uint8_t lap, boost;
    float prog;
} net_pos_t;

typedef struct {
    void *ctx;
    void (*send)(void *ctx, bool reliable, const void *data, int len);
    int  state;
    uint32_t ev;
    bool host, role;
    uint8_t  mac[6], peer_mac[6];
    uint32_t nonce, peer;
    uint32_t hello_ms, pos_ms, heard_ms, since_ms;
    bool     me_loaded, peer_loaded, started;
    uint16_t seq_out, seq_in;
    net_look_t look, peer_look;
    net_race_t race;                /* the host's, once START came            */
    uint32_t seed;
    net_pos_t pos;                  /* the other's last                       */
    bool     have_pos;
    bool     peer_done;
    float    peer_time, peer_best;
} net_t;

void net_begin(net_t *n, const uint8_t mac[6], uint32_t nonce, const net_look_t *look, const net_race_t *mine, uint32_t now);
void net_end(net_t *n);             /* says goodbye                           */
void net_recv(net_t *n, const uint8_t *d, int len, bool reliable, uint32_t now);
void net_tick(net_t *n, uint32_t now);
void net_loaded(net_t *n);          /* this end has the place in memory       */
void net_send_pos(net_t *n, const net_pos_t *p, uint32_t now);
void net_send_result(net_t *n, float time, float best);
void net_lost(net_t *n);            /* the reliable channel gave up           */
