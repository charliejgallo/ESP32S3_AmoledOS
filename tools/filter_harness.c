/* aos_filter.h on the Mac:
 *   cc -Wall -Wextra -O2 -fsanitize=address,undefined -Icomponents/aos_hal tools/filter_harness.c -o /tmp/fi && /tmp/fi */
#include "aos_filter.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int bad;
#define CHECK(what, ok) do { if (!(ok)) { bad++; printf("BAD %s\n", what); } } while (0)
static uint16_t sw(uint32_t v) { return (uint16_t)(v << 8 | (v & 0xFFFF) >> 8); }

int main(void)
{
    static uint16_t in[65536], out[65536], again[65536];
    for (uint32_t i = 0; i < 65536; i++) in[i] = sw(i);
    for (int mode = 0; mode < AOS_FILTER_COUNT_; mode++) {
        aos_filter_t f;
        aos_filter_build(&f, mode, 0);
        aos_filter_pixels(&f, out, in, 65536);
        memcpy(again, in, sizeof in);
        aos_filter_pixels(&f, again, again, 65536);
        CHECK("in place is the same", !memcmp(out, again, sizeof out));
        int off = 0, tint = 0;
        for (uint32_t i = 0; i < 65536; i++) {
            int o = sw(out[i]), r = o >> 11, g = o >> 5 & 63, b = o & 31;
            if (mode == AOS_FILTER_GREY_ && (abs(r * 2 - g) > 2 || abs(r - b) > 1)) tint++;
            if (mode == AOS_FILTER_OFF_ && out[i] != in[i]) off++;
            if (mode == AOS_FILTER_INVERT_ && o != (int)(~i & 0xFFFF)) off++;
        }
        CHECK("off and inverted exact", !off);
        CHECK("grey has no tint", !tint);
        if (mode != AOS_FILTER_INVERT_) for (int k = 0; k < 32; k++) {      /* the greys stay */
            int o = sw(out[k << 11 | (k * 2 + (k > 15)) << 5 | k]);
            CHECK("greys", abs((o >> 11) - k) <= 1 && abs((o & 31) - k) <= 1 && abs((o >> 5 & 63) - k * 2) <= 2);
        }
        if (mode != AOS_FILTER_INVERT_) CHECK("black and white", out[0] == 0 && sw(out[65535]) >= 0xF7BE);
        static const struct { const char *n; int v; } C[] = {
            { "red", 0xF800 }, { "green", 0x07E0 }, { "blue", 0x001F }, { "yellow", 0xFFE0 }, { "white", 0xFFFF } };
        printf("%d:", mode);
        for (int i = 0; i < 5; i++) {
            int o = sw(out[C[i].v]);
            printf("  %s %d,%d,%d", C[i].n, (o >> 11) * 255 / 31, (o >> 5 & 63) * 255 / 63, (o & 31) * 255 / 31);
        }
        puts("");
    }
    /* night mode: on top of each filter, warm never adds blue or green, never
     * touches red, and black stays black (white, inverted) */
    for (int mode = 0; mode < AOS_FILTER_COUNT_; mode++) {
        aos_filter_t cold, warm;
        aos_filter_build(&cold, mode, 0);
        aos_filter_build(&warm, mode, 100);
        aos_filter_pixels(&cold, out, in, 65536);
        aos_filter_pixels(&warm, again, in, 65536);
        int more = 0;
        for (uint32_t i = 0; i < 65536; i++) {
            int a = sw(out[i]), b = sw(again[i]);
            more += abs((a >> 11) - (b >> 11)) > 1 || (b >> 5 & 63) > (a >> 5 & 63) + 1 ||
                    (b & 31) > (a & 31) + 1;
        }
        CHECK("warm only takes away", !more);
        int w = sw(again[mode == AOS_FILTER_INVERT_ ? 0 : 65535]), k = sw(again[mode == AOS_FILTER_INVERT_ ? 65535 : 0]);
        CHECK("warm black", k == 0);
        printf("warm %d: white %d,%d,%d\n", mode, (w >> 11) * 255 / 31, (w >> 5 & 63) * 255 / 63, (w & 31) * 255 / 31);
    }
    puts(bad ? "BAD" : "all ok");
    return bad != 0;
}
