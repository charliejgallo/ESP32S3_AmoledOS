/*
 * AmoledOS - The 2.4 GHz radio as a receive only spectrum analyser.
 *
 * The ESP32-S3 can copy what its radio's ADC sees into a bank of internal
 * RAM: a burst of 16380 complex samples at 80, 40 or 16 MS/s. This component
 * takes bursts, turns them into a power spectrum and hands the last one to
 * whoever asks. It never transmits.
 *
 * The bank is 64 KB of internal RAM, taken from the heap when a session opens
 * and given back when it closes (aos_sdr_bank.h). A build may leave all this
 * out (CONFIG_AOS_SDR): the functions below always exist, so an app loads on
 * any firmware, and they say so.
 *
 * While a session is open the radio belongs to it: the watch leaves its Wi-Fi
 * network and Bluetooth is off. Closing gives both back, without touching the
 * user's settings.
 *
 * A burst lasts 0.2 to 1 ms and they are some milliseconds apart, so most of
 * the air is never seen: a short packet may be missed. Levels are relative
 * (dB under the converter's full scale, not dBm).
 *
 * One session, driven from one thread: call these from LVGL's (an app's
 * callbacks), like the rest of the app API.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AOS_SDR_NFFT_MAX   1024

enum { AOS_SDR_FILTER_WIDE, AOS_SDR_FILTER_NORMAL, AOS_SDR_FILTER_NARROW, AOS_SDR_FILTER_COUNT };

typedef enum {
    AOS_SDR_CLOSED,
    AOS_SDR_STARTING,
    AOS_SDR_RUNNING,
    AOS_SDR_FAILED,             /* see the error; close it */
} aos_sdr_state_t;

typedef enum {
    AOS_SDR_OK,
    AOS_SDR_UNSUPPORTED,        /* this firmware was built without it */
    AOS_SDR_BUSY,               /* already open, or the radio is taken (link) */
    AOS_SDR_NO_MEMORY,
    AOS_SDR_BAD_CONFIG,
    AOS_SDR_CAPTURE_FAILED,     /* the radio gives no samples */
} aos_sdr_err_t;

typedef struct {
    uint32_t freq_min_khz, freq_max_khz;
    uint8_t  rates_msps[3];     /* the sample rate is also the width shown */
    uint8_t  gain_max;          /* manual gain 0..gain_max, about 1 dB a step */
    uint16_t nfft_min, nfft_max;
    uint16_t avg_max;
} aos_sdr_caps_t;

typedef struct {
    uint32_t center_khz;
    uint8_t  rate_msps;         /* one of caps.rates_msps */
    uint8_t  filter;            /* AOS_SDR_FILTER_*: the analog filter before the ADC */
    int16_t  gain;              /* 0..gain_max, or -1 for the radio's own AGC */
    uint16_t nfft;              /* bins: a power of two */
    uint16_t avg;               /* bursts put into one frame, 1..avg_max */
} aos_sdr_config_t;

typedef struct {
    uint32_t seq;               /* 0 before the first frame */
    aos_sdr_config_t cfg;       /* what it was taken with: a new one shows up a frame late */
    uint32_t center_khz, span_khz;
    uint16_t nbins;
    uint16_t clip_permille;     /* samples at the converter's rail */
    uint8_t  gain;              /* the gain the samples report */
} aos_sdr_frame_t;

bool aos_hal_sdr_supported(void);
bool aos_hal_sdr_caps(aos_sdr_caps_t *out);

/* Takes the radio and starts receiving, in the background: watch the state. */
aos_sdr_err_t aos_hal_sdr_open(const aos_sdr_config_t *cfg);
/* A new configuration for the open session. */
aos_sdr_err_t aos_hal_sdr_config(const aos_sdr_config_t *cfg);
aos_sdr_state_t aos_hal_sdr_state(aos_sdr_err_t *error);

/* The newest frame, if its seq differs from frame->seq (start with 0). avg and
 * peak are tenths of dBFS, lowest frequency first; bin i is at
 * center - span / 2 + i * span / nbins. Returns the bins copied, 0 when
 * there is nothing new. */
int aos_hal_sdr_read(aos_sdr_frame_t *frame, int16_t *avg_db10, int16_t *peak_db10, int max);

/* Gives the radio back. Safe to call at any time, also twice; an app calls it
 * from destroy(). Returns once Wi-Fi and Bluetooth are on their way back. */
void aos_hal_sdr_close(void);

#ifdef __cplusplus
}
#endif
