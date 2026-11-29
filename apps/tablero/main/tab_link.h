/*
 * TABLERO between two watches - what goes over the link
 *
 * Lockstep on the reliable channel. Both watches run the same tab_game.c,
 * which is deterministic, so only the moves travel. The host (the lower
 * MAC) deals: it chooses the game (its menu's) and who has which colour;
 * after that the two are equals, because a board game has one player to
 * move at a time and only that one may send. The side to move plays on
 * its own watch, applies the move there and sends it as a MOVE; the other
 * checks that it is the mover's turn, that the ply and the hash of the
 * game before the move are its own, and that the move is legal, and then
 * plays it when its board is quiet (the last move's animation over).
 * A pass (reversi) is a MOVE with no steps, sent by the side that has to
 * pass, so both lists stay the same.
 *
 * HELLO travels on the fast channel (twice a second in the waiting room,
 * the last one wins); everything else on the reliable one, but BYE.
 */
#pragma once

#include <stdint.h>

#include "tab_game.h"

#define TBL_PROTO   1
#define TBL_APP     "tablero"
#define TBL_INBOX   8

enum {
    TBL_HELLO = 1,  /* fast: here I am, in Tablero's waiting room */
    TBL_START,      /* host -> guest: a game */
    TBL_READY,      /* guest -> host: set up, go */
    TBL_MOVE,       /* the side to move -> the other: this move */
    TBL_AGAIN,      /* either: I want another game */
    TBL_RESIGN,     /* either: I give this game up */
    TBL_BYE,        /* fast, three times: I am leaving */
};

typedef struct __attribute__((packed)) {
    uint8_t  type, proto;
    uint8_t  mac[6];
    uint32_t nonce;         /* this visit to the waiting room */
    uint8_t  game;          /* what this watch's menu has chosen */
} tbl_hello_t;

typedef struct __attribute__((packed)) {
    uint8_t  type, proto;
    uint32_t host_nonce, guest_nonce;
    uint8_t  game;          /* TB_C4, TB_RV, TB_DM */
    uint8_t  host_side;     /* the side (0 moves first) the host plays */
    uint8_t  match;         /* counts the games of this visit */
} tbl_start_t;

typedef struct __attribute__((packed)) {
    uint8_t  type, proto;
    uint32_t host_nonce;
    uint8_t  match;
} tbl_ready_t;

typedef struct __attribute__((packed)) {
    uint8_t  type, proto;
    uint8_t  match;
    uint8_t  side;          /* who moves */
    uint16_t ply;           /* the game's ply before the move */
    uint32_t hash;          /* tab_hash() of the game before the move */
    uint8_t  n;
    uint8_t  step[TB_MAX_STEPS];
} tbl_move_t;

typedef struct __attribute__((packed)) {
    uint8_t  type, proto;
    uint8_t  match;
} tbl_match_t;              /* AGAIN and RESIGN */
