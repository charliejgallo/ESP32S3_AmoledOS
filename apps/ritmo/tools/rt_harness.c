/*
 * RITMO - the songs off the watch
 *
 *   cc -O2 -DRT_HARNESS -I../main rt_harness.c ../main/rt_song.c \
 *      ../main/rt_songs.c ../main/rt_synth.c -lm -o rt_harness
 *   ./rt_harness [out_dir]
 *
 * Checks every pattern (sixteen steps, known characters, ids in range),
 * prints each map (notes, holds, doubles, the busiest eight seconds, the
 * shortest gap) and, with a folder, writes each song as a 16 kHz WAV, the
 * calibration's clicks too. It also times the synthesis: what a second of
 * music costs on this machine.
 */
#include "rt_song.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>

static int check_pats(const char *what, const char *const *p, int n, const char *ok)
{
    int bad = 0;
    for (int i = 0; i < n; i++) {
        if (strlen(p[i]) != 16) {
            printf("  %s %d: %zu steps\n", what, i, strlen(p[i]));
            bad++;
        }
        for (const char *c = p[i]; *c; c++)
            if (!strchr(ok, *c)) {
                printf("  %s %d: '%c'\n", what, i, *c);
                bad++;
            }
    }
    return bad;
}

static void wav(const char *path, const int16_t *pcm, uint32_t n)
{
    FILE *f = fopen(path, "wb");
    if (!f) return;
    uint32_t data = n * 2, riff = 36 + data, rate = RT_RATE, br = RT_RATE * 2, fmt = 16;
    uint16_t pcmf = 1, ch = 1, ba = 2, bits = 16;
    fwrite("RIFF", 1, 4, f);
    fwrite(&riff, 4, 1, f);
    fwrite("WAVEfmt ", 1, 8, f);
    fwrite(&fmt, 4, 1, f);
    fwrite(&pcmf, 2, 1, f);
    fwrite(&ch, 2, 1, f);
    fwrite(&rate, 4, 1, f);
    fwrite(&br, 4, 1, f);
    fwrite(&ba, 2, 1, f);
    fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f);
    fwrite(&data, 4, 1, f);
    fwrite(pcm, 2, n, f);
    fclose(f);
}

static void render_all(rt_song_t *s, const char *dir, const char *name)
{
    int16_t *pcm = malloc(sizeof(int16_t) * s->samples);
    clock_t c0 = clock();
    for (uint32_t p = 0; p < s->samples; p += 200) {
        int n = s->samples - p < 200 ? (int)(s->samples - p) : 200;
        rt_song_render(s, (int32_t)p, pcm + p, n);
    }
    double secs = (double)(clock() - c0) / CLOCKS_PER_SEC;
    int peak = 0, clip = 0;
    double rms = 0;
    for (uint32_t i = 0; i < s->samples; i++) {
        int v = abs(pcm[i]);
        if (v > peak) peak = v;
        if (v >= 32767) clip++;
        rms += (double)pcm[i] * pcm[i];
    }
    rms = sqrt(rms / s->samples);
    printf("  sound: %.1f s, peak %d, rms %.0f, %d clipped, synth %.2f ms per second of music\n",
           s->samples / (double)RT_RATE, peak, rms, clip, secs * 1000.0 / (s->samples / (double)RT_RATE));

    /* a seek must give the same samples as playing through */
    int16_t a[300];
    int32_t at = (int32_t)(s->samples / 3);
    rt_song_seek(s, at);
    rt_song_render(s, at, a, 300);
    int diff = 0;
    for (int i = 40; i < 300; i++)
        if (abs(a[i] - pcm[at + i]) > 64) diff++;
    printf("  seek check: %d samples differ\n", diff);

    if (dir) {
        char path[512];
        snprintf(path, sizeof path, "%s/ritmo-%s.wav", dir, name);
        wav(path, pcm, s->samples);
    }
    free(pcm);
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : NULL;
    if (!rt_synth_init()) return 1;
    int bad = 0;
    static const char *DIFF[] = { "easy", "normal", "hard" };
    for (int k = 0; k < RT_SONGS; k++) {
        const rt_song_def_t *d = &RT_SONG_DEFS[k];
        printf("%s, %d bpm\n", d->name, d->bpm);
        bad += check_pats("lead", d->lead, d->nlead, ".-0123456789ABCDEFuvw");
        bad += check_pats("bass", d->bass, d->nbass, ".-0123456789ABCDEFuvw");
        bad += check_pats("drum", d->drum, d->ndrum, ".kshoKSXc");
        rt_song_t s;
        if (!rt_song_build(&s, k, true)) {
            printf("  build failed\n");
            return 1;
        }
        printf("  %d bars, %.1f s\n", s.bars, s.ms / 1000.0);
        for (int f = 0; f < RT_DIFFS; f++) {
            int gap = 1 << 30, lanes[RT_LANES] = { 0 };
            for (int i = 0; i < s.nnotes[f]; i++) {
                lanes[s.notes[f][i].lane]++;
                if (i && s.notes[f][i].t != s.notes[f][i - 1].t) {
                    int g = s.notes[f][i].t - s.notes[f][i - 1].end;
                    if (g < gap) gap = g;
                }
            }
            printf("  %-6s %3d notes, %2d holds, %2d doubles, peak %d.%d/s, shortest gap %d ms, lanes %d %d %d %d, first at %d ms\n",
                   DIFF[f], s.nnotes[f], s.nholds[f], s.ndoubles[f], rt_song_peak_density(&s, f) / 10,
                   rt_song_peak_density(&s, f) % 10, gap, lanes[0], lanes[1], lanes[2], lanes[3],
                   s.nnotes[f] ? s.notes[f][0].t : -1);
        }
        render_all(&s, dir, d->name);
        rt_song_free(&s);
    }
    rt_song_t c;
    if (rt_song_build_clicks(&c, 100, 16)) {
        printf("clicks: %d beats, %.1f s\n", c.nnotes[RT_EASY], c.ms / 1000.0);
        render_all(&c, dir, "clicks");
        rt_song_free(&c);
    }
    rt_synth_free();
    printf(bad ? "%d PATTERN ERRORS\n" : "patterns ok\n", bad);
    return bad != 0;
}
