/* The FFT against the definition, for every size the SDR uses. */
#include "../sdr_fft.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

int main(void)
{
    int bad = 0;
    for (int n = 128; n <= 1024; n *= 2) {
        float x[2048], tw[1024];
        double in[2048], worst = 0;
        for (int i = 0; i < 2 * n; i++) x[i] = in[i] = rand() % 1024 - 512;
        sdr_fft_init(tw, n);
        sdr_fft(x, tw, n);
        for (int k = 0; k < n; k++) {
            double re = 0, im = 0;
            for (int i = 0; i < n; i++) {
                double a = -2 * M_PI * ((long)k * i % n) / n, c = cos(a), s = sin(a);
                re += in[2 * i] * c - in[2 * i + 1] * s;
                im += in[2 * i] * s + in[2 * i + 1] * c;
            }
            double e = hypot(x[2 * k] - re, x[2 * k + 1] - im);
            if (e > worst) worst = e;
        }
        /* full scale is 512 * n; 1e-6 of it is 120 dB down */
        double rel = worst / (512.0 * n);
        printf("n=%d worst error %.1e of full scale\n", n, rel);
        if (rel > 1e-6) bad++;
    }
    return bad != 0;
}
