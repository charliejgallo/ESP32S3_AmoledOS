/*
 * MATE EN DOS - the rules of chess, with no LVGL: the position, the legal
 * moves (castling, en passant and promotion included), check, mate and
 * stalemate, a move in algebraic notation. Small and plain: a puzzle needs
 * the moves of one position at a time, never a search, so a board of 64
 * bytes and a move list is all there is. tools/mate_harness.c counts the
 * standard perft positions with it.
 *
 * Squares are 0..63, a1 = 0, h1 = 7, a8 = 56. Pieces are a nibble: the type
 * (MATE_P..MATE_K) and MATE_BLACK for black, 0 for an empty square.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

enum { MATE_P = 1, MATE_N, MATE_B, MATE_R, MATE_Q, MATE_K };
#define MATE_BLACK      8
#define MATE_TYPE(p)    ((p) & 7)
#define MATE_SIDE(p)    (((p) >> 3) & 1)     /* 0 white, 1 black */

/* castling rights */
#define MATE_WK  1
#define MATE_WQ  2
#define MATE_BK  4
#define MATE_BQ  8

/* a move: from | to << 6 | promotion << 12 (0 none, 1 N, 2 B, 3 R, 4 Q),
 * the same as the pack's */
typedef uint16_t mate_move_t;
#define MATE_FROM(m)    ((m) & 63)
#define MATE_TO(m)      (((m) >> 6) & 63)
#define MATE_PROMO(m)   (((m) >> 12) & 7)
#define MATE_MOVE(f, t, p) ((mate_move_t)((f) | (t) << 6 | (p) << 12))

#define MATE_MAX_MOVES  256

typedef struct {
    uint8_t sq[64];
    uint8_t side;           /* to move: 0 white, 1 black */
    uint8_t castle;         /* MATE_WK... */
    int8_t  ep;             /* the square a pawn may take en passant onto, -1 none */
    uint8_t king[2];
} mate_pos_t;

enum { MATE_PLAYING = 0, MATE_CHECK, MATE_MATE, MATE_STALEMATE };

void mate_pos_clear(mate_pos_t *p);
/* finds the kings after the squares were filled */
void mate_pos_fix(mate_pos_t *p);
/* the standard start, or a FEN (for the bench); false if it does not parse */
bool mate_pos_fen(mate_pos_t *p, const char *fen);

bool mate_attacked(const mate_pos_t *p, int sq, int by);
bool mate_in_check(const mate_pos_t *p);
/* every legal move; returns how many */
int  mate_legal(const mate_pos_t *p, mate_move_t *out);
bool mate_is_legal(const mate_pos_t *p, mate_move_t m);
/* plays m (legal) on p */
void mate_make(mate_pos_t *p, mate_move_t m);
int  mate_status(const mate_pos_t *p);
/* a king taken onto its own rook (e1h1) is castling (e1g1) */
mate_move_t mate_norm(const mate_pos_t *p, mate_move_t m);
/* m (legal) in algebraic notation, with + or #; 'letters' are the five
 * piece letters N B R Q K in the language of the screen ("CATDR" in
 * Spanish). out holds 12 bytes. */
void mate_san(const mate_pos_t *p, mate_move_t m, const char *letters, char *out);
uint64_t mate_perft(const mate_pos_t *p, int depth);
