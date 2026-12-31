/*
 * AmoledOS - The FFT of the SDR (sdr_fft.h).
 */
#include "sdr_fft.h"

#include <math.h>

void sdr_fft_init(float *twiddle, int n)
{
    for (int i = 0; i < n / 2; i++) {
        float a = 2.0f * (float)M_PI * i / n;
        twiddle[2 * i] = cosf(a);
        twiddle[2 * i + 1] = -sinf(a);
    }
}

void sdr_fft(float *x, const float *twiddle, int n)
{
    /* bit reversal */
    for (int i = 1, j = 0; i < n; i++) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            float re = x[2 * i], im = x[2 * i + 1];
            x[2 * i] = x[2 * j];
            x[2 * i + 1] = x[2 * j + 1];
            x[2 * j] = re;
            x[2 * j + 1] = im;
        }
    }
    for (int half = 1; half < n; half *= 2) {
        int stride = n / (2 * half);
        for (int k = 0; k < half; k++) {
            float wr = twiddle[2 * k * stride], wi = twiddle[2 * k * stride + 1];
            for (int i = k; i < n; i += 2 * half) {
                float *a = x + 2 * i, *b = x + 2 * (i + half);
                float re = b[0] * wr - b[1] * wi;
                float im = b[0] * wi + b[1] * wr;
                b[0] = a[0] - re;
                b[1] = a[1] - im;
                a[0] += re;
                a[1] += im;
            }
        }
    }
}
