/*
 * AmoledOS - Preguntas: the question bank, and which question comes next.
 * No LVGL here.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define PQ_CATS   7           /* geo sci his dep art nat tec; PQ_MIX is all of them */
#define PQ_MIX    PQ_CATS
#define PQ_MAX_Q  512         /* a language's questions; the history keeps this many bits */
#define PQ_LANGS  8

typedef struct {
    uint8_t     cat;          /* 0..PQ_CATS-1 */
    const char *q;            /* the question */
    const char *a[4];         /* a[0] is the right one */
} pq_item_t;

typedef struct {
    char       code[3];       /* the language of what was loaded, "es" */
    char      *text;          /* its section of the pack, split in place (PSRAM) */
    pq_item_t *item;
    int        count;
    int        per_cat[PQ_CATS];
    uint32_t   hash;          /* of the section: the history is only valid against it */
    char       langs[PQ_LANGS][3];   /* every language the pack has */
    int        nlangs;
} pq_bank_t;

/* Loads the section of 'want' from the pack at 'path', or of "es" if the pack
 * has not got that one, or of its first language. false if there is no usable
 * pack. */
bool pq_bank_load(pq_bank_t *b, const char *path, const char *want);
void pq_bank_free(pq_bank_t *b);

/* Category codes as the pack writes them, in PQ order. */
extern const char *const PQ_CAT_CODE[PQ_CATS];

/* --- choosing ----------------------------------------------------------- */

typedef struct {
    uint32_t seen[PQ_MAX_Q / 32];    /* shown in earlier games, kept in the prefs */
    uint32_t used[PQ_MAX_Q / 32];    /* shown in this game */
    uint32_t rng;
} pq_pick_t;

void pq_pick_init(pq_pick_t *p, uint32_t seed);
void pq_pick_new_game(pq_pick_t *p);
/* The next question of category 'cat' (PQ_MIX: any): never one already shown
 * in this game; one not seen in earlier games while there is one, and when
 * the category has been seen whole its history starts over. -1 when this game
 * has used every question of the category. Marks it seen and used. */
int  pq_pick_next(pq_pick_t *p, const pq_bank_t *b, int cat);
uint32_t pq_rand(pq_pick_t *p);

/* The history as text for a preference, "<hash8>:<hex bits>", and back. A
 * history of another bank (another hash) is dropped. */
void pq_seen_save(const pq_pick_t *p, const pq_bank_t *b, char *out, int out_len);
void pq_seen_load(pq_pick_t *p, const pq_bank_t *b, const char *in);
