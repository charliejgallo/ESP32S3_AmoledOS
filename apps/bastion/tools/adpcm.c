/* IMA ADPCM, 4 bits a sample: s16le on stdin, nibbles (the low one first)
 * on stdout. The decoder is in ../main/bs_audio.c. Built by pack.py. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
static const int16_t STEP[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107,
    118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963,
    1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894,
    6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794,
    32767 };
static const int8_t IDX[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };
int main(void)
{
    int pred = 0, ix = 0, n = 0, lo = 0, a, b;
    while ((a = getchar()) != EOF && (b = getchar()) != EOF) {
        int s = (int16_t)(a | (b << 8)), step = STEP[ix], d = s - pred, code = 0;
        if (d < 0) { code = 8; d = -d; }
        int v = step >> 3;
        if (d >= step) { code |= 4; d -= step; v += step; }
        if (d >= step >> 1) { code |= 2; d -= step >> 1; v += step >> 1; }
        if (d >= step >> 2) { code |= 1; v += step >> 2; }
        pred += code & 8 ? -v : v;
        if (pred > 32767) pred = 32767;
        if (pred < -32768) pred = -32768;
        ix += IDX[code & 7];
        if (ix < 0) ix = 0;
        if (ix > 88) ix = 88;
        if (n++ & 1) putchar(lo | (code << 4)); else lo = code;
    }
    if (n & 1) putchar(lo);
    return 0;
}
