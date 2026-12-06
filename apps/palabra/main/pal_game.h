/*
 * PALABRA - the words and the rules, no LVGL.
 *
 * The words come from palabra.pak on the card (tools/mk_pack.py writes it and
 * describes the format). A word is five letter codes, 1..30:
 *
 *     1..26  A..Z      27  Ñ      28  Ä      29  Ö      30  Ü
 *
 * packed five bits a letter into a u32, the first letter lowest. Only the
 * language being played is loaded, into PSRAM: its solutions (in the order
 * of the days) and its accepted guesses (sorted, for a binary search).
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define PAL_LEN      5
#define PAL_ROWS     6
#define PAL_LETTERS  30

enum { PAL_ES = 0, PAL_EN, PAL_DE, PAL_LANGS };

/* a tile's or a key's state; the order is the precedence on the keyboard */
enum { PAL_UNKNOWN = 0, PAL_ABSENT, PAL_PRESENT, PAL_CORRECT };

typedef struct {
    uint32_t *sol;      /* malloc: PSRAM on the watch */
    uint32_t *acc;
    int       nsol, nacc;
    int       lang;     /* -1 none loaded */
} pal_dict_t;

/* Loads one language of the pack. false if the file or the language is not
 * there (the dictionary is left empty). */
bool pal_dict_load(pal_dict_t *d, const char *path, int lang);
void pal_dict_free(pal_dict_t *d);
bool pal_dict_has(const pal_dict_t *d, const uint8_t w[PAL_LEN]);
/* the solution i: its letters and, in Spanish, the position + 1 of the vowel
 * that carries an acute accent (0 none) */
void pal_dict_solution(const pal_dict_t *d, int i, uint8_t w[PAL_LEN], int *accent);

uint32_t pal_encode(const uint8_t w[PAL_LEN]);
void     pal_decode(uint32_t v, uint8_t w[PAL_LEN]);

/* Wordle's colours: green where the letter is, yellow for a letter that is
 * elsewhere (as many times as the solution has it left), grey otherwise. */
void pal_score(const uint8_t sol[PAL_LEN], const uint8_t guess[PAL_LEN], uint8_t out[PAL_LEN]);

/* "A".."Z", "Ñ", "Ä", "Ö", "Ü" (UTF-8); "" for 0 */
const char *pal_letter(int code);
/* the word in capitals, with its accent when it has one (ÁRBOL) */
void pal_word_text(const uint8_t w[PAL_LEN], int accent, char *out, int n);
/* UTF-8 to codes: as many letters as it reads (at most max), unknown ones
 * skipped. For the development switches. */
int pal_parse(const char *s, uint8_t *out, int max);

/* days since 1970-01-01 of a civil date */
int32_t pal_days(int y, int m, int d);

/* ------------------------------------------------------------- the save
 * One file in aos_hal_path_data(), palabra.dat: the settings, the records of
 * each language and the game in progress of each language and mode. */

enum { PAL_DAILY = 0, PAL_FREE, PAL_MODES };
enum { PAL_PLAYING = 0, PAL_WON, PAL_LOST };

typedef struct {
    uint16_t played, won;           /* daily games */
    uint16_t streak, best;          /* days in a row with the daily solved */
    uint16_t dist[PAL_ROWS];        /* daily wins in 1..6 */
    int32_t  last_day;              /* the last daily finished (day number) */
    int32_t  last_win;              /* the last daily won */
    uint16_t free_played, free_won;
    uint8_t  last_rows;             /* rows of the last daily won, for the chart */
    uint8_t  spare[3];
} pal_stats_t;

typedef struct {
    uint8_t  used;                  /* this slot holds a game */
    uint8_t  state;                 /* PAL_PLAYING, _WON, _LOST */
    uint8_t  nrows;                 /* guesses made */
    uint8_t  ncur;                  /* letters typed in the next one */
    int32_t  day;                   /* the daily's day; 0 for a free game */
    uint16_t sol;                   /* index of the solution */
    uint8_t  rows[PAL_ROWS][PAL_LEN];
    uint8_t  cur[PAL_LEN];
    uint8_t  spare[2];
} pal_slot_t;

#define PAL_SAVE_VERSION 1

typedef struct {
    char        magic[4];           /* "PALS" */
    uint8_t     version;
    uint8_t     lang_pref;          /* 0 the watch's, 1 + PAL_ES.. */
    uint8_t     layout;             /* 0 QWERTY, 1 ABC */
    uint8_t     spare;
    pal_stats_t st[PAL_LANGS];
    pal_slot_t  slot[PAL_LANGS][PAL_MODES];
} pal_save_t;

bool pal_save_read(pal_save_t *s, const char *path);
bool pal_save_write(const pal_save_t *s, const char *path);
void pal_save_init(pal_save_t *s);

/* a daily finished: the records move */
void pal_stats_daily(pal_stats_t *st, int32_t day, bool won, int rows);
/* the streak as it stands today: 0 if the last daily won is older than
 * yesterday */
int pal_stats_streak(const pal_stats_t *st, int32_t today);
