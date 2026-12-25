/*
 * MILA KART - what is seen from each stretch, worked out beforehand
 *
 * Working it out took the board from 7 to 12 seconds a world, and the answer
 * is always the same: kt_seen.c, written by tools/seen.c, keeps it. A thing
 * has a byte with how many runs follow and the runs, a byte each: stretches
 * it is not seen from, stretches it is, and so on in turn; after the last
 * one it goes on changed to the end.
 *
 * `want` says which world that was: a change of the land, the circuit or the
 * detail makes another, and then the world works it out itself, as slowly as
 * ever (kt_world.c). After such a change: tools/seen.sh.
 */
#pragma once

#include <stdint.h>

typedef struct {
    int      piece, prop, stretch, tris;
    float    sum[4];            /* of all the places and reaches: close, not equal */
} kt_seen_id_t;

typedef struct {
    kt_seen_id_t   want;
    uint32_t       bytes;
    const uint8_t *run;
} kt_seen_t;

extern const kt_seen_t kt_seen[4];      /* one a world */
