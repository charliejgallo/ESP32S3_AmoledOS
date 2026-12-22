/* A small LZ4 block compressor for the pack (hash chains, 64 KB window). */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define HB 16
static uint32_t rd(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint32_t hs(uint32_t v) { return (v * 2654435761u) >> (32 - HB); }

long mj_lz4(const uint8_t *s, long n, uint8_t *d, long cap)
{
    int32_t *head = malloc(sizeof(int32_t) << HB), *prev = malloc(sizeof(int32_t) * (size_t)(n + 1));
    for (int i = 0; i < 1 << HB; i++) head[i] = -1;
    long o = 0, a = 0, i = 0;
    while (1) {
        long bl = 0, bo = 0;
        if (i < n - 12) {
            uint32_t h = hs(rd(s + i));
            int depth = 48;
            for (int32_t c = head[h]; c >= 0 && i - c <= 65535 && depth--; c = prev[c]) {
                long m = 0;
                while (i + m < n - 5 && s[c + m] == s[i + m]) m++;
                if (m > bl) { bl = m; bo = i - c; }
            }
            prev[i] = head[h];
            head[h] = (int32_t)i;
        }
        int end = i >= n - 12;
        if (bl < 4 && !end) { i++; continue; }
        long lit = (end ? n : i) - a;
        if (o + lit + lit / 255 + 16 > cap) { o = -1; break; }
        long mm = end ? 0 : bl - 4;
        d[o++] = (uint8_t)(((lit < 15 ? lit : 15) << 4) | (mm < 15 ? mm : 15));
        if (lit >= 15) { long r = lit - 15; for (; r >= 255; r -= 255) d[o++] = 255; d[o++] = (uint8_t)r; }
        memcpy(d + o, s + a, (size_t)lit);
        o += lit;
        if (end) break;
        d[o++] = (uint8_t)bo; d[o++] = (uint8_t)(bo >> 8);
        if (mm >= 15) { long r = mm - 15; for (; r >= 255; r -= 255) d[o++] = 255; d[o++] = (uint8_t)r; }
        for (long k = i + 1; k < i + bl && k < n - 12; k++) {
            uint32_t h = hs(rd(s + k));
            prev[k] = head[h];
            head[h] = (int32_t)k;
        }
        i += bl;
        a = i;
    }
    free(head); free(prev);
    return o;
}
