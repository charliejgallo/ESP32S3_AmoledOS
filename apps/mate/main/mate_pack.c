/*
 * MATE EN DOS - reading mate.pak. See mate_pack.h and tools/mk_pack.py.
 */
#include "mate_pack.h"

#include <string.h>

#define HEAD 64
#define REC  56

static uint32_t rd32(const uint8_t *b) { return b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24; }
static uint16_t rd16(const uint8_t *b) { return (uint16_t)(b[0] | b[1] << 8); }

bool mate_pack_open(mate_pack_t *pk, const char *path)
{
    memset(pk, 0, sizeof *pk);
    pk->f = fopen(path, "rb");
    if (!pk->f) {
        return false;
    }
    uint8_t h[HEAD];
    if (fread(h, 1, HEAD, pk->f) != HEAD || memcmp(h, "MTPK", 4) != 0 || h[4] != 1 || h[5] != REC
        || rd16(h + 6) < MATE_SETS) {
        fclose(pk->f);
        pk->f = NULL;
        return false;
    }
    for (int s = 0; s < MATE_SETS; s++) {
        pk->first[s] = rd32(h + 8 + s * 8);
        pk->count[s] = rd32(h + 12 + s * 8);
    }
    return true;
}

void mate_pack_close(mate_pack_t *pk)
{
    if (pk->f) {
        fclose(pk->f);
    }
    pk->f = NULL;
}

void mate_puzzle_decode(const uint8_t *rec, mate_puzzle_t *out)
{
    memset(out, 0, sizeof *out);
    mate_pos_clear(&out->start);
    int k = 0;
    for (int s = 0; s < 64; s++) {
        if (rec[s >> 3] & (1u << (s & 7))) {
            uint8_t b = rec[8 + (k >> 1)];
            out->start.sq[s] = (k & 1) ? b >> 4 : b & 15;
            k++;
        }
    }
    uint8_t fl = rec[24];
    out->start.side = fl & 1;
    out->start.castle = (fl >> 1) & 15;
    out->start.ep = -1;
    if (rec[25]) {
        /* the FEN's en passant square: behind the pawn that just went two */
        out->start.ep = (int8_t)((rec[25] - 1) + (out->start.side ? 2 : 5) * 8);
    }
    mate_pos_fix(&out->start);
    out->rating = rd16(rec + 26);
    out->themes = rd16(rec + 28);
    out->nmoves = rec[30] > MATE_PUZ_MOVES ? MATE_PUZ_MOVES : rec[30];
    for (int i = 0; i < out->nmoves; i++) {
        out->moves[i] = rd16(rec + 32 + 2 * i);
    }
    memcpy(out->id, rec + 48, 5);
    out->id[5] = 0;
}

bool mate_pack_get(mate_pack_t *pk, int set, int i, mate_puzzle_t *out)
{
    if (!pk->f || set < 0 || set >= MATE_SETS || i < 0 || (uint32_t)i >= pk->count[set]) {
        return false;
    }
    uint8_t rec[REC];
    long at = HEAD + (long)(pk->first[set] + (uint32_t)i) * REC;
    if (fseek(pk->f, at, SEEK_SET) != 0 || fread(rec, 1, REC, pk->f) != REC) {
        return false;
    }
    mate_puzzle_decode(rec, out);
    return true;
}
