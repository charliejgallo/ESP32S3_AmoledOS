/* The part that touches the chip (sdr_radio_s3.c). One caller at a time, with
 * the Wi-Fi driver started and not connected. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define SDR_BANK         0x3fcd0000u    /* where the chip writes them */
#define SDR_BANK_END     0x3fce0000u
#define SDR_SAMPLES      16380          /* complex samples in one burst */
#define SDR_GAIN_MAX     80
#define SDR_FREQ_MIN_KHZ 2200000u
#define SDR_FREQ_MAX_KHZ 2700000u

/* The bank, taken from the heap: NULL while somebody has a piece of it.
 * heap_caps_free() gives it back (sdr_bank.c). */
void *sdr_bank_take(void);

void sdr_radio_begin(void);             /* remembers the analog filter */
void sdr_radio_tune(uint32_t khz);
void sdr_radio_gain(int gain);          /* -1: the radio's AGC */
void sdr_radio_filter(int filter);      /* AOS_SDR_FILTER_* */
void sdr_radio_end(void);               /* AGC and filter as begin found them */

/* One burst into the bank; false if the radio gave nothing. */
bool sdr_radio_capture(int rate_msps);
/* Its SDR_SAMPLES words, valid until the next capture:
 * I = bits 0-9, Q = bits 10-19 (two's complement), gain = bits 20-27. */
const uint32_t *sdr_radio_samples(void);
