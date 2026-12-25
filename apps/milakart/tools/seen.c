/*
 * Writes main/kt_seen.c: what is seen from each stretch of the four worlds
 * (main/kt_seen.h says how it is kept). tools/seen.sh builds and runs it.
 */
#include <stdio.h>
#include <stdlib.h>

#define KT_SEEN_OUT(S) seen_out(S)
static void seen_out(void *seen);
#include "../main/kt_world.c"
#include "kt_mem.h"
#include "kt_tex.h"

const kt_seen_t kt_seen[4];             /* none: all is worked out */
uint32_t kt_host_cycles(void);
uint32_t kt_host_cycles(void) { return 0; }
bool kt_rest(void) { return true; }

static char s_table[4096];
static int s_len;

static void seen_out(void *seen)
{
    const seen_t *S = seen;
    kt_seen_id_t id;
    seen_id(&id);
    printf("\nstatic const uint8_t RUN%d[] = {", kt_world_id);
    int bytes = 0;
    for (int i = 0; i < S->n; i++) {
        uint8_t run[256];
        int n = 0, last = 0;
        for (int st = 0; st < kw_nstretch; st++) {
            int in = (S->seen[(size_t)st * (size_t)S->row + (size_t)(i >> 3)] >> (i & 7)) & 1;
            if (in == (n & 1)) continue;
            if (st - last > 255 || n >= 255) {
                fprintf(stderr, "a run that does not fit a byte\n");
                exit(1);
            }
            run[n++] = (uint8_t)(st - last);
            last = st;
        }
        for (int j = -1; j < n; j++) printf("%s%d,", bytes++ % 32 ? "" : "\n    ", j < 0 ? n : run[j]);
    }
    printf("\n};\n");
    s_len += snprintf(s_table + s_len, sizeof s_table - (size_t)s_len, "    { { %d, %d, %d, %d, { %.3ff, %.3ff, %.3ff, %.3ff } }, sizeof RUN%d, RUN%d },\n", id.piece, id.prop,
                      id.stretch, id.tris, (double)id.sum[0], (double)id.sum[1], (double)id.sum[2], (double)id.sum[3], kt_world_id, kt_world_id);
}

int main(void)
{
    printf("/* Written by tools/seen.c: not by hand. See kt_seen.h */\n#include \"kt_seen.h\"\n");
    if (!(kt_next = calloc(1, sizeof *kt_next)) || !ktr_init() || !kt_models_init()) return 1;     /* the first also makes the table of sines */
    for (int w = 0; w < 4; w++) {
        kt_theme_set(w);
        if (!kt_track_init(w) || !kt_world_init(NULL, NULL, NULL)) return 1;
        kt_world_free();
        kt_track_free();
    }
    printf("\nconst kt_seen_t kt_seen[4] = {\n%s};\n", s_table);
    return 0;
}
