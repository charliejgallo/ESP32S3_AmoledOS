/*
 * PAREJAS between two watches - what goes over the link
 *
 * Host-ordered lockstep, like Truco. Both watches run the same pj_game.c
 * from the same seed, so the table is identical card for card; only the
 * touches travel. The host (the lower MAC) deals: it chooses the seed, the
 * board and the theme, and every card turned over goes through it. A touch
 * on the host is applied there and sent as a FLIP; a touch on the guest is
 * sent as a PICK, and the guest turns the card over only when the host's
 * FLIP comes back. FLIPs wait in an inbox until the guest's table is quiet
 * (the two cards of the last try settled), so each screen keeps its own
 * pace and the animations are never cut.
 *
 * Each FLIP carries the host's digest of the game before it and the card's
 * pair, so a guest that drifted apart says so on the first move instead of
 * playing a different game.
 *
 * HELLO travels on the fast channel (twice a second in the waiting room,
 * the last one wins); everything else on the reliable one.
 */
#pragma once

#include <stdint.h>

#define PJL_PROTO   1
#define PJL_APP     "parejas"
#define PJL_INBOX   16

enum {
    PJL_HELLO = 1,  /* fast: here I am, in Parejas's waiting room */
    PJL_START,      /* host -> guest: a game, from this seed */
    PJL_READY,      /* guest -> host: dealt, go */
    PJL_PICK,       /* guest -> host: I touched this card */
    PJL_FLIP,       /* host -> guest: this card is turned over (anybody's) */
    PJL_AGAIN,      /* either: I want another game */
    PJL_BYE,        /* fast, three times: I am leaving */
};

typedef struct __attribute__((packed)) {
    uint8_t  type, proto;
    uint8_t  mac[6];
    uint32_t nonce;         /* this visit to the waiting room */
} pjl_hello_t;

typedef struct __attribute__((packed)) {
    uint8_t  type, proto;
    uint32_t seed;
    uint32_t host_nonce, guest_nonce;
    uint8_t  size, theme;
    uint8_t  first;         /* 0 the host plays first, 1 the guest */
    uint8_t  game;          /* counts the games of this visit */
} pjl_start_t;

typedef struct __attribute__((packed)) {
    uint8_t  type, proto;
    uint32_t host_nonce;
    uint8_t  game;
} pjl_ready_t;

typedef struct __attribute__((packed)) {
    uint8_t  type, proto;
    uint8_t  game;
    uint8_t  card;
} pjl_pick_t;

typedef struct __attribute__((packed)) {
    uint8_t  type, proto;
    uint8_t  game;
    uint8_t  card;
    uint8_t  who;           /* 0 host, 1 guest */
    uint8_t  sym;           /* the card's pair, as the host sees it */
    uint16_t seq;           /* flips of this game, from 0 */
    uint32_t hash;          /* pj_hash() of the host's game before the flip */
} pjl_flip_t;

typedef struct __attribute__((packed)) {
    uint8_t  type, proto;
    uint8_t  game;          /* the game that just ended */
} pjl_again_t;
