/*
 * AmoledOS - Adiviná quién soy: the word bank, and which word comes next.
 * No LVGL here.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define AD_CATS   8           /* ani pro obj com dep per acc mix */
#define AD_MIX    7           /* "de todo un poco": its own words and every other's */
#define AD_MAX_W  1024        /* a language's words; the history keeps this many bits */
#define AD_LANGS  8

typedef struct {
    uint8_t     cat;          /* 0..AD_CATS-1 */
    const char *w;            /* the word as written, '~' marks included */
} ad_item_t;

typedef struct {
    char       code[3];       /* the language of what was loaded, "es" */
    char      *text;          /* its section of the pack, split in place (PSRAM) */
    ad_item_t *item;
    int        count;
    int        per_cat[AD_CATS];
    uint32_t   hash;          /* of the section: the history is only valid against it */
} ad_bank_t;

/* Loads the section of 'want' from the pack at 'path', or of "es" if the pack
 * has not got that one, or of its first language. false if there is no usable
 * pack. */
bool ad_bank_load(ad_bank_t *b, const char *path, const char *want);
void ad_bank_free(ad_bank_t *b);

extern const char *const AD_CAT_CODE[AD_CATS];

/* --- choosing ----------------------------------------------------------- */

typedef struct {
    uint32_t seen[AD_MAX_W / 32];    /* shown in earlier rounds, kept in the prefs */
    uint32_t used[AD_MAX_W / 32];    /* shown in this game (every player's turn) */
    uint32_t rng;
} ad_pick_t;

void     ad_pick_init(ad_pick_t *p, uint32_t seed);
void     ad_pick_new_game(ad_pick_t *p);
/* The next word of category 'cat' (AD_MIX: any): never one already shown in
 * this game while the category has others; one not seen in earlier games
 * while there is one, and when the category has been seen whole its history
 * starts over. When the game has used the whole category, it starts over too.
 * Marks it seen and used. -1 only for an empty bank. */
int      ad_pick_next(ad_pick_t *p, const ad_bank_t *b, int cat);
uint32_t ad_rand(ad_pick_t *p);

/* The history as text for a preference, "<hash8>:<hex bits>", and back. A
 * history of another bank (another hash) is dropped. */
void ad_seen_save(const ad_pick_t *p, const ad_bank_t *b, char *out, int out_len);
void ad_seen_load(ad_pick_t *p, const ad_bank_t *b, const char *in);

/* The word to show: '~' left out, or turned into a break. Upper case for the
 * big screen (Latin-1 aware; ß becomes SS). */
void ad_word_plain(const char *w, char *out, int out_len);
void ad_word_upper(const char *in, char *out, int out_len);
