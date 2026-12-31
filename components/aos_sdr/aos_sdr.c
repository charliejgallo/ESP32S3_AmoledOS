/*
 * AmoledOS - The session behind aos_sdr.h: borrows the radio, takes bursts in
 * a task of its own and keeps the last spectrum for the app to copy. The
 * chip specific part is sdr_radio_s3.c.
 */
#include "aos_sdr.h"
#include "aos_sdr_bank.h"

#include "sdkconfig.h"

#include <string.h>

#if !CONFIG_AOS_SDR

bool aos_hal_sdr_supported(void) { return false; }

bool aos_hal_sdr_caps(aos_sdr_caps_t *out)
{
    if (out) memset(out, 0, sizeof *out);
    return false;
}

aos_sdr_err_t aos_hal_sdr_open(const aos_sdr_config_t *cfg)
{
    (void)cfg;
    return AOS_SDR_UNSUPPORTED;
}

aos_sdr_err_t aos_hal_sdr_config(const aos_sdr_config_t *cfg)
{
    (void)cfg;
    return AOS_SDR_UNSUPPORTED;
}

aos_sdr_state_t aos_hal_sdr_state(aos_sdr_err_t *error)
{
    if (error) *error = AOS_SDR_UNSUPPORTED;
    return AOS_SDR_CLOSED;
}

int aos_hal_sdr_read(aos_sdr_frame_t *frame, int16_t *avg_db10, int16_t *peak_db10, int max)
{
    (void)frame; (void)avg_db10; (void)peak_db10; (void)max;
    return 0;
}

void aos_hal_sdr_close(void) {}

void aos_sdr_bank_boot_hold(void) {}
void aos_sdr_bank_boot_release(void) {}

#else

#include "sdr_fft.h"
#include "sdr_radio.h"

#include <math.h>

#include "aos_wifi_internal.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "aos_sdr";

#define NFFT_MIN        128
#define AVG_MAX         32
#define SEGS_PER_BURST  8       /* spread over the burst: more would cost frame rate */
#define SETTLE_MS       3       /* after tuning or changing the gain */
#define RETUNE_MS       2000    /* in case somebody else moved the tuner */
#define MAX_FAILS       10
#define BANK_TRIES      15      /* of 200 ms: the portal takes a second to go */

typedef struct {
    /* the request */
    aos_sdr_config_t cfg;
    uint32_t cfg_gen;
    volatile bool stop;
    volatile aos_sdr_state_t state;
    volatile aos_sdr_err_t error;
    /* the published frame, under lock */
    SemaphoreHandle_t lock, done;
    aos_sdr_frame_t frame;
    int16_t *avg_db, *peak_db;
    /* the task's own */
    float *work;                /* 2 * NFFT_MAX, internal */
    float *twiddle;             /* NFFT_MAX, internal */
    float *win, *acc, *peak;    /* NFFT_MAX */
    int16_t *tmp_avg, *tmp_peak;
    float win_sum;
    void *bank;                 /* the radio's 64 KB (sdr_bank.c) */
} sdr_t;

static sdr_t *s_sdr;

static bool config_ok(const aos_sdr_config_t *c)
{
    return c &&
           c->center_khz >= SDR_FREQ_MIN_KHZ && c->center_khz <= SDR_FREQ_MAX_KHZ &&
           (c->rate_msps == 80 || c->rate_msps == 40 || c->rate_msps == 16) &&
           c->filter < AOS_SDR_FILTER_COUNT &&
           c->gain >= -1 && c->gain <= SDR_GAIN_MAX &&
           c->nfft >= NFFT_MIN && c->nfft <= AOS_SDR_NFFT_MAX && !(c->nfft & (c->nfft - 1)) &&
           c->avg >= 1 && c->avg <= AVG_MAX;
}

/* -------------------------------------------------------------------------- */
/* Samples to spectrum                                                         */
/* -------------------------------------------------------------------------- */

static inline int sext10(uint32_t v)
{
    return (int)(v << 22) >> 22;
}

static void window_for(sdr_t *s, int nfft)
{
    sdr_fft_init(s->twiddle, nfft);
    s->win_sum = 0;
    for (int i = 0; i < nfft; i++) {
        s->win[i] = 0.5f - 0.5f * cosf(2.0f * (float)M_PI * i / nfft);      /* Hann */
        s->win_sum += s->win[i];
    }
}

/* Adds the spectra of some segments of the burst in the bank to acc/peak. */
static void burst_add(sdr_t *s, int nfft, int *segments, uint32_t *clipped, uint32_t *gain_sum)
{
    const uint32_t *iq = sdr_radio_samples();
    int n = SDR_SAMPLES / nfft;
    if (n > SEGS_PER_BURST) n = SEGS_PER_BURST;
    int step = n > 1 ? (SDR_SAMPLES - nfft) / (n - 1) : 0;

    for (int k = 0; k < n; k++) {
        const uint32_t *p = iq + k * step;
        float *w = s->work;
        float mean_i = 0, mean_q = 0;
        for (int i = 0; i < nfft; i++) {
            int vi = sext10(p[i]), vq = sext10(p[i] >> 10);
            if (vi >= 511 || vi <= -512 || vq >= 511 || vq <= -512) (*clipped)++;
            w[2 * i] = vi;
            w[2 * i + 1] = vq;
            mean_i += vi;
            mean_q += vq;
        }
        *gain_sum += (p[0] >> 20) & 0xff;
        mean_i /= nfft;
        mean_q /= nfft;
        for (int i = 0; i < nfft; i++) {
            w[2 * i] = (w[2 * i] - mean_i) * s->win[i];
            w[2 * i + 1] = (w[2 * i + 1] - mean_q) * s->win[i];
        }
        sdr_fft(w, s->twiddle, nfft);
        for (int i = 0; i < nfft; i++) {
            float pw = w[2 * i] * w[2 * i] + w[2 * i + 1] * w[2 * i + 1];
            s->acc[i] += pw;
            if (pw > s->peak[i]) s->peak[i] = pw;
        }
        (*segments)++;
    }
}

/* FFT order to lowest frequency first (the dump's spectrum is mirrored: bin k
 * of the baseband is LO - k), in tenths of dBFS. */
static void to_db(const sdr_t *s, const float *p, float scale, int nfft, int16_t *out)
{
    for (int i = 0; i < nfft; i++) {
        int k = (nfft / 2 - i + nfft) % nfft;
        out[i] = (int16_t)lroundf(100.0f * log10f(p[k] * scale + 1e-12f));
    }
    /* The receiver's own carrier sits in the middle: bridged from its sides. */
    int c = nfft / 2;
    int fill = (out[c - 3] + out[c + 3]) / 2;
    for (int i = c - 2; i <= c + 2; i++) out[i] = fill;
}

static void publish(sdr_t *s, const aos_sdr_config_t *c, int segments, uint32_t clipped, uint32_t gain_sum)
{
    int n = c->nfft;
    float full = s->win_sum * 512.0f;
    float scale = 1.0f / (full * full);
    to_db(s, s->acc, scale / segments, n, s->tmp_avg);
    to_db(s, s->peak, scale, n, s->tmp_peak);

    xSemaphoreTake(s->lock, portMAX_DELAY);
    memcpy(s->avg_db, s->tmp_avg, n * sizeof(int16_t));
    memcpy(s->peak_db, s->tmp_peak, n * sizeof(int16_t));
    s->frame.seq++;
    s->frame.cfg = *c;
    s->frame.center_khz = c->center_khz;
    s->frame.span_khz = c->rate_msps * 1000u;
    s->frame.nbins = n;
    s->frame.clip_permille = (uint16_t)((uint64_t)clipped * 1000 / ((uint64_t)segments * n));
    s->frame.gain = gain_sum / segments;
    xSemaphoreGive(s->lock);
}

/* -------------------------------------------------------------------------- */
/* The task                                                                    */
/* -------------------------------------------------------------------------- */

static void receive(sdr_t *s)
{
    aos_sdr_config_t c = {0};
    uint32_t gen = 0;
    int nfft = 0, fails = 0;
    TickType_t tuned = 0;

    while (!s->stop) {
        xSemaphoreTake(s->lock, portMAX_DELAY);
        bool fresh = gen != s->cfg_gen;
        if (fresh) {
            c = s->cfg;
            gen = s->cfg_gen;
        }
        xSemaphoreGive(s->lock);

        if (fresh || xTaskGetTickCount() - tuned > pdMS_TO_TICKS(RETUNE_MS)) {
            sdr_radio_tune(c.center_khz);
            sdr_radio_filter(c.filter);
            sdr_radio_gain(c.gain);
            tuned = xTaskGetTickCount();
            vTaskDelay(pdMS_TO_TICKS(SETTLE_MS));
        }
        if (c.nfft != nfft) {
            nfft = c.nfft;
            window_for(s, nfft);
        }

        memset(s->acc, 0, nfft * sizeof(float));
        memset(s->peak, 0, nfft * sizeof(float));
        int segments = 0;
        uint32_t clipped = 0, gain_sum = 0;
        for (int i = 0; i < c.avg && !s->stop; i++) {
            if (sdr_radio_capture(c.rate_msps)) {
                burst_add(s, nfft, &segments, &clipped, &gain_sum);
                fails = 0;
            } else if (++fails >= MAX_FAILS) {
                s->error = AOS_SDR_CAPTURE_FAILED;
                ESP_LOGE(TAG, "no samples from the radio");
                return;
            }
            vTaskDelay(1);      /* the idle task and the watchdog */
        }
        if (segments && !s->stop) publish(s, &c, segments, clipped, gain_sum);
    }
}

static void sdr_task(void *arg)
{
    sdr_t *s = arg;
    aos_wifi_lend_t lend;
    esp_pm_lock_handle_t cpu = NULL, awake = NULL;

    if (s->stop) goto out;      /* closed before it began */
    /* Bluetooth too: it would retune under our feet. */
    if (!aos_wifi_radio_borrow(&lend, true)) {
        s->error = AOS_SDR_BUSY;
        s->state = AOS_SDR_FAILED;
        goto out;
    }

    /* ESP_ERR_NOT_SUPPORTED is a build without power management: no need. */
    bool pm_ok = esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "aos_sdr", &cpu) != ESP_ERR_NO_MEM &&
                 esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "aos_sdr", &awake) != ESP_ERR_NO_MEM;
    if (cpu) esp_pm_lock_acquire(cpu);
    if (awake) esp_pm_lock_acquire(awake);

    /* Somebody was in the bank when the session opened. With the network gone
     * the portal stops, and Bluetooth has given its memory back: once more. */
    for (int i = 0; !s->bank && !s->stop && i < BANK_TRIES; i++) {
        vTaskDelay(pdMS_TO_TICKS(200));
        s->bank = sdr_bank_take();
    }

    /* Promiscuous keeps the receiver on; the frames themselves are unwanted. */
    wifi_promiscuous_filter_t none = { .filter_mask = 0 };
    esp_wifi_set_promiscuous_filter(&none);
    if (s->stop) {
        /* closed while it waited */
    } else if (!pm_ok || !s->bank) {
        s->error = AOS_SDR_NO_MEMORY;
    } else if (esp_wifi_set_promiscuous(true) != ESP_OK) {
        s->error = AOS_SDR_CAPTURE_FAILED;      /* no receiver to tune */
    } else {
        sdr_radio_begin();
        s->state = AOS_SDR_RUNNING;
        ESP_LOGI(TAG, "receiving");
        receive(s);
        sdr_radio_end();
    }

    wifi_promiscuous_filter_t all = { .filter_mask = WIFI_PROMIS_FILTER_MASK_ALL };
    esp_wifi_set_promiscuous_filter(&all);
    if (cpu) {
        esp_pm_lock_release(cpu);
        esp_pm_lock_delete(cpu);
    }
    if (awake) {
        esp_pm_lock_release(awake);
        esp_pm_lock_delete(awake);
    }
    /* The bank first: Wi-Fi and Bluetooth need more to start than they keep, and
     * with the 64 KB still taken that left 23 KB for everybody. The heap is
     * handed out from its low end, so what they keep lands before the bank. */
    heap_caps_free(s->bank);
    s->bank = NULL;
    aos_wifi_radio_return(&lend);
    if (s->error) s->state = AOS_SDR_FAILED;
    ESP_LOGI(TAG, "radio returned, stack left %u", (unsigned)uxTaskGetStackHighWaterMark(NULL));
out:
    xSemaphoreGive(s->done);
    vTaskDelete(NULL);
}

/* -------------------------------------------------------------------------- */
/* The API                                                                     */
/* -------------------------------------------------------------------------- */

static void sdr_free(sdr_t *s)
{
    if (!s) return;
    if (s->lock) vSemaphoreDelete(s->lock);
    if (s->done) vSemaphoreDelete(s->done);
    heap_caps_free(s->work);            /* and the twiddles */
    heap_caps_free(s->win);             /* one block with everything else */
    heap_caps_free(s->bank);            /* the task gave it back, if it ran */
    heap_caps_free(s);
}

static sdr_t *sdr_alloc(void)
{
    sdr_t *s = heap_caps_calloc(1, sizeof *s, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!s) return NULL;
    s->bank = sdr_bank_take();          /* first: the rest must not land in it */
    const int n = AOS_SDR_NFFT_MAX;
    float *big = heap_caps_calloc(1, 3 * n * sizeof(float) + 4 * n * sizeof(int16_t),
                                  MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s->work = heap_caps_aligned_alloc(16, 3 * n * sizeof(float), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    s->lock = xSemaphoreCreateMutex();
    s->done = xSemaphoreCreateBinary();
    s->win = big;
    if (!big || !s->work || !s->lock || !s->done) {
        sdr_free(s);
        return NULL;
    }
    s->twiddle = s->work + 2 * n;
    s->acc = big + n;
    s->peak = big + 2 * n;
    s->avg_db = (int16_t *)(big + 3 * n);
    s->peak_db = s->avg_db + n;
    s->tmp_avg = s->peak_db + n;
    s->tmp_peak = s->tmp_avg + n;
    return s;
}

bool aos_hal_sdr_supported(void) { return true; }

bool aos_hal_sdr_caps(aos_sdr_caps_t *out)
{
    if (!out) return false;
    *out = (aos_sdr_caps_t){
        .freq_min_khz = SDR_FREQ_MIN_KHZ, .freq_max_khz = SDR_FREQ_MAX_KHZ,
        .rates_msps = { 80, 40, 16 }, .gain_max = SDR_GAIN_MAX,
        .nfft_min = NFFT_MIN, .nfft_max = AOS_SDR_NFFT_MAX, .avg_max = AVG_MAX,
    };
    return true;
}

aos_sdr_err_t aos_hal_sdr_open(const aos_sdr_config_t *cfg)
{
    if (s_sdr) return AOS_SDR_BUSY;
    if (!config_ok(cfg)) return AOS_SDR_BAD_CONFIG;
    sdr_t *s = sdr_alloc();
    if (!s) return AOS_SDR_NO_MEMORY;
    s->cfg = *cfg;
    s->cfg_gen = 1;
    s->state = AOS_SDR_STARTING;
    s_sdr = s;
    /* Internal stack: the Wi-Fi and BLE stacks it starts reach the flash. */
    if (xTaskCreatePinnedToCore(sdr_task, "aos_sdr", 4096, s, 3, NULL, 0) != pdPASS) {
        s_sdr = NULL;
        sdr_free(s);
        return AOS_SDR_NO_MEMORY;
    }
    return AOS_SDR_OK;
}

aos_sdr_err_t aos_hal_sdr_config(const aos_sdr_config_t *cfg)
{
    sdr_t *s = s_sdr;
    if (!s) return AOS_SDR_BAD_CONFIG;
    if (!config_ok(cfg)) return AOS_SDR_BAD_CONFIG;
    xSemaphoreTake(s->lock, portMAX_DELAY);
    s->cfg = *cfg;
    s->cfg_gen++;
    xSemaphoreGive(s->lock);
    return AOS_SDR_OK;
}

aos_sdr_state_t aos_hal_sdr_state(aos_sdr_err_t *error)
{
    sdr_t *s = s_sdr;
    if (error) *error = s ? s->error : AOS_SDR_OK;
    return s ? s->state : AOS_SDR_CLOSED;
}

int aos_hal_sdr_read(aos_sdr_frame_t *frame, int16_t *avg_db10, int16_t *peak_db10, int max)
{
    sdr_t *s = s_sdr;
    if (!s || !frame || max <= 0) return 0;
    int n = 0;
    xSemaphoreTake(s->lock, portMAX_DELAY);
    if (s->frame.seq && s->frame.seq != frame->seq) {
        *frame = s->frame;
        n = s->frame.nbins < max ? s->frame.nbins : max;
        if (avg_db10) memcpy(avg_db10, s->avg_db, n * sizeof(int16_t));
        if (peak_db10) memcpy(peak_db10, s->peak_db, n * sizeof(int16_t));
    }
    xSemaphoreGive(s->lock);
    return n;
}

void aos_hal_sdr_close(void)
{
    sdr_t *s = s_sdr;
    if (!s) return;
    s->stop = true;
    /* The task owns the radio: nothing may be freed before it has let go. */
    xSemaphoreTake(s->done, portMAX_DELAY);
    s_sdr = NULL;
    sdr_free(s);
}

#endif /* CONFIG_AOS_SDR */
