/*
 * MILA KART - two watches, one race: the protocol
 *
 * Knows nothing of the radio: it is handed what arrives and hands back what
 * to send, so tools/net_test.c runs both ends on the Mac with losses,
 * delays, repeats and disorder.
 *
 *   HELLO   (fast, every 400 ms in the lobby)  nonce, MAC, who drives
 *   START   (reliable, host -> guest)          the race: circuit, rivals, seed
 *   READY   (reliable, guest -> host)
 *   LOADED  (reliable, both)                   the circuit is in memory: when
 *                                              both have it, the count
 *   POS     (fast, 15 a second)                the karts that end moves: where
 *                                              they are and how they are
 *   CAST    (reliable)                         a yarn or a hair ball thrown
 *   BYE     (fast, three times)
 *
 * Each end moves its own kart, and the host also the two rivals; whether
 * something hits a kart is said by the watch that moves it.
 *
 * The lower MAC is the host, and its race is the one that is run.
 */
#pragma once

#include "kt_game.h"

#include <stdbool.h>
#include <stdint.h>

#define NET_PROTO 1

enum { NS_OFF = 0, NS_LOBBY, NS_LOADING, NS_RACE, NS_GONE };
/* what happened since the last time it was asked */
enum { NE_LOAD = 1, NE_GO = 2, NE_GONE = 4, NE_VERSION = 8, NE_POS = 32,
       NE_LOBBY = 64 };             /* the other left while loading: waiting again */

typedef struct { uint8_t world, diff; } ktp_race_t;
#define NET_KARTS 3                 /* the most that one end moves            */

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
    uint8_t  who, peer_who;         /* KC_*                                   */
    ktp_race_t race;                /* the host's, once START came            */
    uint32_t seed;
    int      npos;                  /* the other's last: how many karts       */
    struct { uint8_t i; kg_net_t k; } pos[NET_KARTS];   /* i: its number there */
    bool     have_pos;
    kg_cast_t cast[8];              /* what it threw                          */
    int      ncast;
} ktp_t;

void ktp_begin(ktp_t *n, const uint8_t mac[6], uint32_t nonce, uint8_t who, const ktp_race_t *mine, uint32_t now);
void ktp_end(ktp_t *n);             /* says goodbye                           */
void ktp_recv(ktp_t *n, const uint8_t *d, int len, bool reliable, uint32_t now);
void ktp_tick(ktp_t *n, uint32_t now);
void ktp_loaded(ktp_t *n);          /* this end has the place in memory       */
/* karts of this end, i their numbers here: the first is the player's */
void ktp_send_pos(ktp_t *n, const uint8_t *i, const kg_net_t *k, int count, uint32_t now);
void ktp_send_cast(ktp_t *n, const kg_cast_t *c);
void ktp_lost(ktp_t *n);            /* the reliable channel gave up           */
