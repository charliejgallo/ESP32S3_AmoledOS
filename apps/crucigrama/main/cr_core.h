/*
 * CRUCIGRAMA - the puzzle without the screen: the pack, the grid, the
 * cursor, the hints and the saved progress. No LVGL here, so that
 * tools/cr_harness.c runs it on the Mac.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#define CR_N        5           /* the grid is CR_N x CR_N              */
#define CR_CELLS    (CR_N * CR_N)
#define CR_MAXW     10          /* words in a grid, at most            */
#define CR_CLUE_MAX 160         /* bytes of one clue, UTF-8, with NUL  */
#define CR_LANGS    3
#define CR_PUZ_MAX  400         /* puzzles per language the save keeps */

#define CR_NYE      0xD1        /* Ñ in the pack and in the save       */

/* ---------------------------------------------------------------- pack */

typedef struct {
    char     code[3];
    uint16_t count;
    uint32_t edition;
    uint32_t rec_off, nclues, cidx_off, ctext_off;
} cr_lang_t;

typedef struct {
    FILE     *f;
    int       nlang;
    uint16_t  rec;
    cr_lang_t lang[CR_LANGS];
} cr_pack_t;

bool cr_pack_open(cr_pack_t *pk, const char *path);
void cr_pack_close(cr_pack_t *pk);
/* index of a language in the pack, -1 if it has none */
int  cr_pack_lang(const cr_pack_t *pk, const char *code);

/* ---------------------------------------------------------------- puzzle */

typedef struct {
    uint8_t cells[CR_N];        /* the squares, in order               */
    uint8_t len;
    uint8_t down;               /* 0 across, 1 down                    */
    uint8_t num;                /* the number printed in its first square */
    char    clue[CR_CLUE_MAX];
} cr_word_t;

typedef struct {
    uint8_t   sol[CR_CELLS];    /* 0 black, else 'A'..'Z' or CR_NYE     */
    uint8_t   num[CR_CELLS];    /* number in the square, 0 none         */
    int8_t    wa[CR_CELLS];     /* across word of a square, -1 none     */
    int8_t    wd[CR_CELLS];     /* down word of a square, -1 none       */
    int       nwords;
    cr_word_t w[CR_MAXW];
} cr_puzzle_t;

/* reads puzzle i of language li: grid, words, numbers and clues */
bool cr_pack_get(cr_pack_t *pk, int li, int i, cr_puzzle_t *out);
/* the same derivation from a bare grid (the harness uses it) */
void cr_puzzle_derive(cr_puzzle_t *p);

/* ---------------------------------------------------------------- play */

enum {
    CR_F_STARTED = 1,           /* a letter was ever put in            */
    CR_F_SOLVED  = 2,
    CR_F_HELP    = 4,           /* a letter or word revealed            */
    CR_F_CHECKED = 8,           /* the grid was checked                 */
};

/* what is saved of one puzzle: 32 bytes */
typedef struct {
    uint8_t  put[CR_CELLS];     /* the letters put in, 0 empty          */
    uint8_t  flags;
    uint16_t secs;              /* time spent on it                     */
    uint32_t shown;             /* squares revealed, a bit per square   */
} __attribute__((packed)) cr_rec_t;

typedef struct {
    cr_puzzle_t p;
    cr_rec_t    r;
    uint32_t    wrong;          /* squares marked wrong by a check      */
    int         cur;            /* square of the cursor                 */
    int         down;           /* direction of the cursor              */
} cr_play_t;

void cr_play_start(cr_play_t *g);                   /* after p and r are set */
int  cr_play_word(const cr_play_t *g);              /* the word of the cursor, -1 none */
void cr_play_tap(cr_play_t *g, int cell);           /* a tap on a square */
void cr_play_type(cr_play_t *g, uint8_t letter);    /* a letter key */
void cr_play_erase(cr_play_t *g);                   /* the erase key */
void cr_play_next_word(cr_play_t *g, int dir);      /* +1 / -1 through the clues */
bool cr_play_reveal_letter(cr_play_t *g);
bool cr_play_reveal_word(cr_play_t *g);
int  cr_play_check(cr_play_t *g);                   /* marks wrong squares, returns how many */
bool cr_play_full(const cr_play_t *g);
bool cr_play_solved(const cr_play_t *g);

/* ---------------------------------------------------------------- dates */

/* days since 1970-01-01 of a civil date, and back */
int32_t cr_days(int y, int m, int d);
void    cr_civil(int32_t days, int *y, int *m, int *d);
/* the puzzle of a day: the same on every watch */
int     cr_daily_index(int32_t day, int count);
#define CR_EPOCH_DAY 20788      /* 2026-12-01, puzzle 0 */

/* ---------------------------------------------------------------- save */

typedef struct {
    int32_t last_day;           /* last day whose daily puzzle was solved on the day */
    int32_t streak, best;
    int32_t solved;             /* puzzles solved in all                */
    int32_t clean;              /* of those, without help               */
} cr_stats_t;

typedef struct {
    char       path[256];
    cr_stats_t st;
} cr_save_t;

void cr_save_open(cr_save_t *s, const char *path);  /* reads the stats; creates nothing */
bool cr_save_stats(cr_save_t *s);
bool cr_save_get(cr_save_t *s, int li, int i, cr_rec_t *out);   /* zeros if none */
bool cr_save_put(cr_save_t *s, int li, int i, const cr_rec_t *r);
/* the flags of a whole language at once, for the calendar: n bytes */
int  cr_save_flags(cr_save_t *s, int li, uint8_t *out, int n);
/* a daily puzzle solved: the streak moves */
void cr_save_solved(cr_save_t *s, int32_t day, int32_t today, bool help);
int  cr_save_streak_now(const cr_save_t *s, int32_t today);
/* the pack's edition of a language: when it is not the one the save knows,
 * that language's progress is wiped (its puzzles are other puzzles now) */
void cr_save_edition(cr_save_t *s, int li, uint32_t edition);
