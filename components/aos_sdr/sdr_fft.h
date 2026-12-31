/* A plain radix-2 FFT, so that the component needs no library. Pure C: the
 * test in test/ runs it on a computer. */
#pragma once

/* n/2 cosine and sine pairs for a transform of n (a power of two) */
void sdr_fft_init(float *twiddle, int n);
/* In place over n complex numbers (re, im), result in natural order. */
void sdr_fft(float *x, const float *twiddle, int n);
