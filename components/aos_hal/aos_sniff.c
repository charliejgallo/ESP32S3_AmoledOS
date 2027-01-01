/*
 * AmoledOS - Listening to the Wi-Fi around (aos_hal.h).
 *
 * The radio is borrowed (aos_wifi_internal.h) for as long as it runs: the
 * station is off its access point and walks channels 1 to 13, 40 MHz wide
 * where a network there is (only when stations are counted). Management
 * frames land in a ring in PSRAM that the app drains. Data frames, when asked
 * for, are only counted per station, from their header: nothing of what they
 * carry is read or kept.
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
/* A power of two. In internal RAM, about 5 KB while it runs: every data frame
 * looks one up with interrupts off, which the PSRAM is too slow for. */
#define STATIONS    128
#define PROBES      8
#define TO_DS       0x01
#define FROM_DS     0x02
#define NO_DATA     0x40            /* in a data subtype: Null, QoS Null */
#define IE_HT_OPER  61
#define HT_OPER_LEN 22
#define WIDE_MS     10000           /* a network not heard this long says nothing any more */

enum { SUB_PROBE_RESP = 5, SUB_BEACON = 8, SUB_ACTION = 13 };

typedef struct {
    aos_wifi_station_t s;
    uint32_t used_ms;               /* last heard, it or its access point to it; 0: free */
    bool fresh;                     /* something to tell */
} station_t;

typedef struct {
    aos_wifi_frame_t *ring;
    station_t *sta;                 /* NULL: stations are not asked for */
    uint32_t n_data, n_wide, n_evicted;         /* for the log */
    unsigned head, tail;            /* monotonic */
    volatile bool stop, alive;
    volatile int fixed;             /* a channel to stay on, 0 none */
    SemaphoreHandle_t done;
    /* Per channel, the loudest network whose other half is above [0] and the
     * loudest whose is below [1]; ms 0: none. Under s_mux. */
    struct { uint32_t ms; int8_t rssi; } wide[CHANNELS + 1][2];
} sniff_t;

static sniff_t s_sn;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

/* Called with s_mux held. Looks in a few slots from the address's own; when
 * add is set and all are taken, the one quiet the longest makes room. */
static station_t *station_of(const uint8_t *mac, uint32_t now, bool add)
{
    unsigned h = (mac[3] * 31u + mac[4]) * 31u + mac[5];
    station_t *spare = NULL;
    for (int i = 0; i < PROBES; i++) {
        station_t *e = &s_sn.sta[(h + i) & (STATIONS - 1)];
        if (e->used_ms && !memcmp(e->s.sta, mac, 6)) return e;
        if (!spare || (spare->used_ms && (!e->used_ms || now - e->used_ms > now - spare->used_ms))) spare = e;
    }
    if (!add) return NULL;
    if (spare->used_ms) s_sn.n_evicted++;
    memset(spare, 0, sizeof *spare);
    memcpy(spare->s.sta, mac, 6);
    return spare;
}

/* A data frame between a station and its access point, by its header alone.
 * Mesh and bridge links (both DS bits) and station to station (neither) have
 * no such pair. */
static void on_data(const uint8_t *h, int len, const wifi_pkt_rx_ctrl_t *rx, uint32_t now)
{
    s_sn.n_data++;
    if (rx->cwb) s_sn.n_wide++;
    int ds = h[1] & (TO_DS | FROM_DS);
    if (ds != TO_DS && ds != FROM_DS) return;
    bool up = ds == TO_DS;
    const uint8_t *sta = up ? h + 10 : h + 4;
    const uint8_t *bssid = up ? h + 4 : h + 10;
    if ((sta[0] | bssid[0]) & 0x01) return;     /* a group address is nobody */

    portENTER_CRITICAL(&s_mux);
    /* Only what the station itself sends says which network it is on: a
     * stray frame from an old access point must not move it back. */
    station_t *e = s_sn.sta ? station_of(sta, now, up) : NULL;
    if (e && up) {
        if (memcmp(e->s.bssid, bssid, 6)) {     /* new here, or it moved */
            memcpy(e->s.bssid, bssid, 6);
            e->s.up_frames = e->s.up_bytes = e->s.down_bytes = 0;
        }
        e->used_ms = now ? now : 1;
        e->s.t_ms = now;
        e->s.rssi = rx->rssi;
        e->s.channel = rx->channel;
        e->s.up_frames++;
        if (!(h[0] & NO_DATA)) e->s.up_bytes += len;
        e->fresh = true;
    } else if (e && !memcmp(e->s.bssid, bssid, 6)) {
        e->used_ms = now ? now : 1;
        if (!(h[0] & NO_DATA)) e->s.down_bytes += len;
        e->fresh = true;
    }
    portEXIT_CRITICAL(&s_mux);
}

/* A beacon or probe response: whether its network is 40 MHz wide. A receiver
 * 20 MHz wide does not decode what such a network sends that wide. */
static void learn_width(const uint8_t *body, int len, int rssi, uint32_t now)
{
    for (int i = 12; i + 2 <= len && i + 2 + body[i + 1] <= len; i += 2 + body[i + 1]) {
        if (body[i] != IE_HT_OPER || body[i + 1] != HT_OPER_LEN) continue;
        /* bits 0-1: the other half above (1) or below (3); bit 2: in use */
        int ch = body[i + 2], how = body[i + 3] & 0x07;
        bool above = how == 5 && ch >= 1 && ch + 4 <= CHANNELS;
        bool below = how == 7 && ch - 4 >= 1 && ch <= CHANNELS;
        if (!above && !below) return;
        portENTER_CRITICAL(&s_mux);
        /* A quieter network does not speak for the loudest until that one has
         * been silent for a while; a few dB are the same one fading. */
        if (!s_sn.wide[ch][below].ms || now - s_sn.wide[ch][below].ms > WIDE_MS ||
            rssi >= s_sn.wide[ch][below].rssi - 6) {
            s_sn.wide[ch][below].ms = now ? now : 1;
            s_sn.wide[ch][below].rssi = rssi;
        }
        portEXIT_CRITICAL(&s_mux);
        return;
    }
}

/* Runs in the Wi-Fi task: copy and leave. */
static void on_frame(void *buf, wifi_promiscuous_pkt_type_t type)
{
    const wifi_promiscuous_pkt_t *pkt = buf;
    if ((type != WIFI_PKT_MGMT && type != WIFI_PKT_DATA) || pkt->rx_ctrl.rx_state) return;
    int len = (int)pkt->rx_ctrl.sig_len - FCS_LEN;
    if (len < HDR_LEN) return;
    const uint8_t *h = pkt->payload;
    uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    if (type == WIFI_PKT_DATA) {
        on_data(h, len, &pkt->rx_ctrl, now);
        return;
    }
    int subtype = h[0] >> 4;
    int body = len - HDR_LEN;
    int keep = 0;
    if (subtype == SUB_BEACON || subtype == SUB_PROBE_RESP) {
        keep = body < AOS_SNIFF_BODY_MAX ? body : AOS_SNIFF_BODY_MAX;
        if (s_sn.sta) learn_width(h + HDR_LEN, body, pkt->rx_ctrl.rssi, now);
    } else if (subtype == SUB_ACTION) {
        keep = body < ACTION_HEAD ? body : ACTION_HEAD;
    }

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

/* The half to add to a channel: the loudest wide network's there, if any. */
static wifi_second_chan_t second_of(int ch)
{
    portENTER_CRITICAL(&s_mux);
    uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    bool live[2];
    for (int k = 0; k < 2; k++) live[k] = s_sn.wide[ch][k].ms && (int32_t)(now - s_sn.wide[ch][k].ms) <= WIDE_MS;
    bool below = live[1] && (!live[0] || s_sn.wide[ch][1].rssi > s_sn.wide[ch][0].rssi);
    portEXIT_CRITICAL(&s_mux);
    return below ? WIFI_SECOND_CHAN_BELOW : live[0] ? WIFI_SECOND_CHAN_ABOVE : WIFI_SECOND_CHAN_NONE;
}

static void sniff_task(void *arg)
{
    (void)arg;
    aos_wifi_lend_t lend;
    if (!aos_wifi_radio_borrow(&lend, false)) {
        ESP_LOGW(TAG, "the radio is taken");
        goto out;
    }
    wifi_promiscuous_filter_t want_frames = { .filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT };
    if (s_sn.sta) want_frames.filter_mask |= WIFI_PROMIS_FILTER_MASK_DATA;
    bool ok = esp_wifi_set_promiscuous_filter(&want_frames) == ESP_OK &&
              esp_wifi_set_promiscuous_rx_cb(on_frame) == ESP_OK &&
              esp_wifi_set_promiscuous(true) == ESP_OK;
    if (!ok) ESP_LOGE(TAG, "the driver does not listen");

    int on = 0, side = WIFI_SECOND_CHAN_NONE;   /* what the driver took */
    for (int ch = 1; ok && !s_sn.stop; ch = ch % CHANNELS + 1) {
        int tried = 0, tried_side = 0;          /* refused: asked again next turn */
        for (int t = 0; t < DWELL_MS && !s_sn.stop; t += 50) {
            /* Looked at every time: the first beacon heard here may just have
             * said that the network is wide. */
            int want = s_sn.fixed ? s_sn.fixed : ch;
            int second = second_of(want);
            if ((want != on || second != side) && (want != tried || second != tried_side)) {
                tried = want;
                tried_side = second;
                if (esp_wifi_set_channel(want, second) == ESP_OK) {
                    on = want;
                    side = second;
                } else if (second && esp_wifi_set_channel(want, WIFI_SECOND_CHAN_NONE) == ESP_OK) {
                    on = want;
                    side = WIFI_SECOND_CHAN_NONE;
                }
            }
            vTaskDelay(pdMS_TO_TICKS(50));
        }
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

static bool start(bool clients)
{
    if (s_sn.ring) return false;
    if (!s_sn.done) s_sn.done = xSemaphoreCreateBinary();
    aos_wifi_frame_t *ring = heap_caps_malloc(RING * sizeof *ring, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    station_t *sta = clients ? heap_caps_calloc(STATIONS, sizeof *sta, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) : NULL;
    if (!s_sn.done || !ring || (clients && !sta)) {
        heap_caps_free(sta);
        heap_caps_free(ring);
        return false;
    }
    s_sn.head = s_sn.tail = 0;
    s_sn.stop = false;
    s_sn.fixed = 0;
    s_sn.alive = true;
    s_sn.ring = ring;
    s_sn.sta = sta;
    s_sn.n_data = s_sn.n_wide = s_sn.n_evicted = 0;
    memset(s_sn.wide, 0, sizeof s_sn.wide);
    /* Internal stack: the Wi-Fi driver's start may reach the flash. */
    if (xTaskCreate(sniff_task, "aos_sniff", 4096, NULL, 3, NULL) != pdPASS) {
        s_sn.ring = NULL;
        s_sn.sta = NULL;
        s_sn.alive = false;
        heap_caps_free(sta);
        heap_caps_free(ring);
        return false;
    }
    return true;
}

bool aos_hal_wifi_sniff_start(void) { return start(false); }

bool aos_hal_wifi_sniff_start_clients(void) { return start(true); }

int aos_hal_wifi_sniff_stations(aos_wifi_station_t *out, int max)
{
    /* Where the previous read stopped: a full buffer must not starve the rest
     * of the table. */
    static unsigned next;
    int n = 0;
    for (int i = 0; out && i < STATIONS && n < max; i++) {
        portENTER_CRITICAL(&s_mux);
        if (s_sn.sta) {
            station_t *e = &s_sn.sta[next++ % STATIONS];
            if (e->used_ms && e->fresh) {
                out[n++] = e->s;
                e->s.up_frames = e->s.up_bytes = e->s.down_bytes = 0;
                e->fresh = false;
            }
        }
        portEXIT_CRITICAL(&s_mux);
    }
    return n;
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
    station_t *sta = s_sn.sta;
    s_sn.ring = NULL;
    s_sn.sta = NULL;
    portEXIT_CRITICAL(&s_mux);
    if (sta) {
        ESP_LOGI(TAG, "%u data frames, %u of them 40 MHz wide; %u stations made room for others",
                 (unsigned)s_sn.n_data, (unsigned)s_sn.n_wide, (unsigned)s_sn.n_evicted);
    }
    heap_caps_free(sta);
    heap_caps_free(ring);
}
