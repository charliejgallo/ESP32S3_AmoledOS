/*
 * AmoledOS - Listening to the management frames around (aos_hal.h).
 *
 * The radio is borrowed (aos_wifi_internal.h) for as long as it runs: the
 * station is off its access point and walks channels 1 to 13. Frames land in
 * a ring in PSRAM that the app drains; nothing else is kept.
 */
#include "aos_hal.h"
#include "aos_wifi_internal.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include <string.h>

static const char *TAG = "aos_sniff";

#define RING        256             /* about 70 KB of PSRAM */
#define DWELL_MS    250             /* two beacons of an access point */
#define CHANNELS    13
#define HDR_LEN     24
#define FCS_LEN     4
#define ACTION_HEAD 14              /* says whose and what kind; the content comes after */

enum { SUB_PROBE_RESP = 5, SUB_BEACON = 8, SUB_ACTION = 13 };

typedef struct {
    aos_wifi_frame_t *ring;
    unsigned head, tail;            /* monotonic */
    volatile bool stop, alive;
    volatile int fixed;             /* a channel to stay on, 0 none */
    SemaphoreHandle_t done;
} sniff_t;

static sniff_t s_sn;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

/* Runs in the Wi-Fi task: copy and leave. */
static void on_frame(void *buf, wifi_promiscuous_pkt_type_t type)
{
    const wifi_promiscuous_pkt_t *pkt = buf;
    if (type != WIFI_PKT_MGMT || pkt->rx_ctrl.rx_state) return;
    int len = (int)pkt->rx_ctrl.sig_len - FCS_LEN;
    if (len < HDR_LEN) return;
    const uint8_t *h = pkt->payload;
    int subtype = h[0] >> 4;
    int body = len - HDR_LEN;
    int keep = 0;
    if (subtype == SUB_BEACON || subtype == SUB_PROBE_RESP) {
        keep = body < AOS_SNIFF_BODY_MAX ? body : AOS_SNIFF_BODY_MAX;
    } else if (subtype == SUB_ACTION) {
        keep = body < ACTION_HEAD ? body : ACTION_HEAD;
    }
    uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);

    portENTER_CRITICAL(&s_mux);
    if (s_sn.ring && s_sn.head - s_sn.tail < RING) {
        aos_wifi_frame_t *f = &s_sn.ring[s_sn.head % RING];
        memset(f, 0, sizeof *f);        /* the app gets the whole struct */
        f->t_ms = now;
        memcpy(f->sa, h + 10, 6);
        f->subtype = subtype;
        f->channel = pkt->rx_ctrl.channel;
        f->rssi = pkt->rx_ctrl.rssi;
        f->len = keep;
        memcpy(f->body, h + HDR_LEN, keep);
        s_sn.head++;
    }
    portEXIT_CRITICAL(&s_mux);
}

static void sniff_task(void *arg)
{
    (void)arg;
    aos_wifi_lend_t lend;
    if (!aos_wifi_radio_borrow(&lend, false)) {
        ESP_LOGW(TAG, "the radio is taken");
        goto out;
    }
    wifi_promiscuous_filter_t mgmt = { .filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT };
    bool ok = esp_wifi_set_promiscuous_filter(&mgmt) == ESP_OK &&
              esp_wifi_set_promiscuous_rx_cb(on_frame) == ESP_OK &&
              esp_wifi_set_promiscuous(true) == ESP_OK;
    if (!ok) ESP_LOGE(TAG, "the driver does not listen");

    for (int ch = 1, on = 0; ok && !s_sn.stop; ch = ch % CHANNELS + 1) {
        int want = s_sn.fixed ? s_sn.fixed : ch;
        /* Refused (a channel the country does not allow, a busy driver):
         * asked again next turn. */
        if (want != on && esp_wifi_set_channel(want, WIFI_SECOND_CHAN_NONE) == ESP_OK) {
            on = want;
        }
        for (int t = 0; t < DWELL_MS && !s_sn.stop; t += 50) vTaskDelay(pdMS_TO_TICKS(50));
    }

    esp_wifi_set_promiscuous(false);
    esp_wifi_set_promiscuous_rx_cb(NULL);
    wifi_promiscuous_filter_t all = { .filter_mask = WIFI_PROMIS_FILTER_MASK_ALL };
    esp_wifi_set_promiscuous_filter(&all);
    aos_wifi_radio_return(&lend);
out:
    s_sn.alive = false;
    xSemaphoreGive(s_sn.done);
    vTaskDelete(NULL);
}

bool aos_hal_wifi_sniff_start(void)
{
    if (s_sn.ring) return false;
    if (!s_sn.done) s_sn.done = xSemaphoreCreateBinary();
    aos_wifi_frame_t *ring = heap_caps_malloc(RING * sizeof *ring, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_sn.done || !ring) {
        heap_caps_free(ring);
        return false;
    }
    s_sn.head = s_sn.tail = 0;
    s_sn.stop = false;
    s_sn.fixed = 0;
    s_sn.alive = true;
    s_sn.ring = ring;
    /* Internal stack: the Wi-Fi driver's start may reach the flash. */
    if (xTaskCreate(sniff_task, "aos_sniff", 4096, NULL, 3, NULL) != pdPASS) {
        s_sn.ring = NULL;
        s_sn.alive = false;
        heap_caps_free(ring);
        return false;
    }
    return true;
}

bool aos_hal_wifi_sniff_running(void)
{
    return s_sn.ring && s_sn.alive;
}

void aos_hal_wifi_sniff_channel(int channel)
{
    s_sn.fixed = channel >= 1 && channel <= CHANNELS ? channel : 0;
}

int aos_hal_wifi_sniff_read(aos_wifi_frame_t *out, int max)
{
    int n = 0;
    while (out && n < max) {
        portENTER_CRITICAL(&s_mux);
        bool have = s_sn.ring && s_sn.tail != s_sn.head;
        if (have) out[n] = s_sn.ring[s_sn.tail++ % RING];
        portEXIT_CRITICAL(&s_mux);
        if (!have) break;
        n++;
    }
    return n;
}

void aos_hal_wifi_sniff_stop(void)
{
    if (!s_sn.ring) return;
    s_sn.stop = true;
    xSemaphoreTake(s_sn.done, portMAX_DELAY);
    portENTER_CRITICAL(&s_mux);
    aos_wifi_frame_t *ring = s_sn.ring;
    s_sn.ring = NULL;
    portEXIT_CRITICAL(&s_mux);
    heap_caps_free(ring);
}
