/*
 * The simulator's radio tools (apps/sdr): a made up spectrum for aos_sdr.h, a
 * few access points for the sniffer and a few services on the "network".
 */
#include "aos_hal.h"
#include "aos_sdr.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* -------------------------------------------------------------------------- */
/* aos_sdr.h                                                                   */
/* -------------------------------------------------------------------------- */

static bool s_open, s_refused;
static bool s_sniff;                    /* one radio: whoever has it, the other waits */
static aos_sdr_config_t s_cfg;
static uint64_t s_last;
static uint32_t s_seq;

bool aos_hal_sdr_supported(void) { return true; }

bool aos_hal_sdr_caps(aos_sdr_caps_t *out)
{
    if (!out) return false;
    *out = (aos_sdr_caps_t){ .freq_min_khz = 2200000, .freq_max_khz = 2700000, .rates_msps = { 80, 40, 16 },
                             .gain_max = 80, .nfft_min = 128, .nfft_max = AOS_SDR_NFFT_MAX, .avg_max = 32 };
    return true;
}

/* As aos_sdr.c's */
static bool config_ok(const aos_sdr_config_t *c)
{
    return c && c->center_khz >= 2200000 && c->center_khz <= 2700000 &&
           (c->rate_msps == 80 || c->rate_msps == 40 || c->rate_msps == 16) &&
           c->filter < AOS_SDR_FILTER_COUNT && c->gain >= -1 && c->gain <= 80 &&
           c->nfft >= 128 && c->nfft <= AOS_SDR_NFFT_MAX && !(c->nfft & (c->nfft - 1)) &&
           c->avg >= 1 && c->avg <= 32;
}

aos_sdr_err_t aos_hal_sdr_open(const aos_sdr_config_t *cfg)
{
    if (s_open) return AOS_SDR_BUSY;
    if (!config_ok(cfg)) return AOS_SDR_BAD_CONFIG;
    s_cfg = *cfg;
    s_open = true;
    s_refused = s_sniff;                /* found out later, as on the watch */
    s_seq = 0;
    return AOS_SDR_OK;
}

aos_sdr_err_t aos_hal_sdr_config(const aos_sdr_config_t *cfg)
{
    if (!s_open || !config_ok(cfg)) return AOS_SDR_BAD_CONFIG;
    s_cfg = *cfg;
    return AOS_SDR_OK;
}

aos_sdr_state_t aos_hal_sdr_state(aos_sdr_err_t *error)
{
    if (error) *error = s_open && s_refused ? AOS_SDR_BUSY : AOS_SDR_OK;
    return !s_open ? AOS_SDR_CLOSED : s_refused ? AOS_SDR_FAILED : AOS_SDR_RUNNING;
}

/* A transmitter: centre and width in MHz, level in dB, share of the time on. */
static const struct { float mhz, width, db, duty; } AIR[] = {
    { 2412, 20, -55, 0.3f }, { 2437, 20, -42, 0.6f }, { 2462, 20, -66, 0.2f },
    { 2402, 1, -50, 0.15f }, { 2426, 1, -52, 0.15f }, { 2480, 1, -58, 0.15f },
    { 2450, 6, -48, 0.05f },
};

int aos_hal_sdr_read(aos_sdr_frame_t *frame, int16_t *avg_db10, int16_t *peak_db10, int max)
{
    uint64_t now = aos_hal_uptime_ms();
    if (!s_open || s_refused || !frame || max <= 0 || now - s_last < 50) return 0;
    s_last = now;
    bool on[sizeof AIR / sizeof AIR[0]];
    for (size_t k = 0; k < sizeof AIR / sizeof AIR[0]; k++) on[k] = rand() % 100 < AIR[k].duty * 100;

    int n = s_cfg.nfft < max ? s_cfg.nfft : max;
    float span = s_cfg.rate_msps, lo = s_cfg.center_khz / 1000.0f - span / 2;
    for (int i = 0; i < n; i++) {
        float f = lo + i * span / s_cfg.nfft;
        float db = -88 + (rand() % 60) / 10.0f, peak = db + 6;
        for (size_t k = 0; k < sizeof AIR / sizeof AIR[0]; k++) {
            if (fabsf(f - AIR[k].mhz) > AIR[k].width / 2) continue;
            float level = AIR[k].db - (rand() % 80) / 10.0f;
            if (on[k] && level > db) db = level;
            if (on[k] && level + 4 > peak) peak = level + 4;
        }
        if (avg_db10) avg_db10[i] = (int16_t)(db * 10);
        if (peak_db10) peak_db10[i] = (int16_t)(peak * 10);
    }
    *frame = (aos_sdr_frame_t){ .seq = ++s_seq, .cfg = s_cfg, .center_khz = s_cfg.center_khz,
                                .span_khz = s_cfg.rate_msps * 1000u, .nbins = s_cfg.nfft,
                                .gain = (uint8_t)(s_cfg.gain < 0 ? 60 : s_cfg.gain) };
    return n;
}

void aos_hal_sdr_close(void) { s_open = false; }

/* -------------------------------------------------------------------------- */
/* The sniffer                                                                 */
/* -------------------------------------------------------------------------- */

static const struct { const char *ssid; uint8_t mac[6]; int channel, rssi; } APS[] = {
    { "Home",          { 0x00, 0x11, 0x22, 0x33, 0x44, 0x01 }, 6,  -48 },
    { "Neighbour 5G?", { 0x00, 0x11, 0x22, 0x33, 0x44, 0x02 }, 1,  -77 },
    { "shelly1-4A2F",  { 0x00, 0x11, 0x22, 0x33, 0x44, 0x03 }, 11, -66 },
    { "",              { 0x24, 0x0A, 0xC4, 0x01, 0x02, 0x03 }, 11, -71 },
};
#define APS_N ((int)(sizeof APS / sizeof APS[0]))

static bool s_heard;                    /* false: the radio was taken */
static bool s_clients;
static int s_fixed, s_next;
static uint64_t s_beacon;

bool aos_hal_wifi_sniff_start(void)
{
    if (s_sniff) return false;
    s_sniff = true;
    s_heard = !s_open;
    s_fixed = 0;
    s_clients = false;
    return true;
}

static uint64_t s_told;

bool aos_hal_wifi_sniff_start_clients(void)
{
    if (!aos_hal_wifi_sniff_start()) return false;
    s_clients = true;
    return true;
}

/* A phone at home, a camera that never stops sending, and one whose access
 * point was not heard. */
int aos_hal_wifi_sniff_stations(aos_wifi_station_t *out, int max)
{
    static const struct { uint8_t sta[6]; int ap, rssi; uint32_t up, down; } STA[] = {
        { { 0x3A, 0x11, 0x22, 0x33, 0x44, 0x10 }, 0, -55, 2000, 60000 },
        { { 0x00, 0x11, 0x22, 0x33, 0x44, 0x20 }, 0, -63, 90000, 1000 },
        { { 0x00, 0x11, 0x22, 0x33, 0x44, 0x30 }, -1, -79, 400, 400 },
    };
    uint64_t now = aos_hal_uptime_ms();
    if (!s_sniff || !s_clients || !s_heard || !out || max < 1 || now - s_told < 500) return 0;
    s_told = now;
    int n = 0;
    for (int i = 0; i < 3 && n < max; i++) {
        int ap = STA[i].ap, channel = ap < 0 ? 3 : APS[ap].channel;
        if (s_fixed && channel != s_fixed) continue;
        aos_wifi_station_t *s = &out[n++];
        memset(s, 0, sizeof *s);
        s->t_ms = (uint32_t)now;
        memcpy(s->sta, STA[i].sta, 6);
        if (ap >= 0) memcpy(s->bssid, APS[ap].mac, 6);
        else s->bssid[5] = 0x99;
        s->rssi = STA[i].rssi + rand() % 7 - 3;
        s->channel = channel;
        s->up_frames = 5;
        s->up_bytes = STA[i].up;
        s->down_bytes = STA[i].down;
    }
    return n;
}

bool aos_hal_wifi_sniff_running(void) { return s_sniff && s_heard; }
void aos_hal_wifi_sniff_channel(int channel) { s_fixed = channel; }
void aos_hal_wifi_sniff_stop(void) { s_sniff = false; }

int aos_hal_wifi_sniff_read(aos_wifi_frame_t *out, int max)
{
    uint64_t now = aos_hal_uptime_ms();
    if (!s_sniff || !s_heard || !out || max < 1 || now - s_beacon < 100) return 0;
    s_beacon = now;
    int k = s_next = (s_next + 1) % APS_N;
    if (s_fixed && APS[k].channel != s_fixed) return 0;

    aos_wifi_frame_t *f = &out[0];
    memset(f, 0, sizeof *f);
    f->t_ms = (uint32_t)now;
    memcpy(f->sa, APS[k].mac, 6);
    f->subtype = 8;                     /* a beacon */
    f->channel = APS[k].channel;
    f->rssi = APS[k].rssi + rand() % 7 - 3;
    int n = 12, len = (int)strlen(APS[k].ssid);
    f->body[10] = 0x11;
    f->body[n++] = 0;
    f->body[n++] = len;
    memcpy(f->body + n, APS[k].ssid, len);
    n += len;
    f->body[n++] = 3;
    f->body[n++] = 1;
    f->body[n++] = APS[k].channel;
    static const uint8_t rsn[] = { 48, 18, 1, 0, 0x00, 0x0F, 0xAC, 4, 1, 0, 0x00, 0x0F, 0xAC, 4,
                                   1, 0, 0x00, 0x0F, 0xAC, 2 };
    memcpy(f->body + n, rsn, sizeof rsn);
    f->len = n + sizeof rsn;
    return 1;
}

/* -------------------------------------------------------------------------- */
/* The network                                                                 */
/* -------------------------------------------------------------------------- */

static uint64_t s_browse;
static char s_asked[AOS_LAN_SERVICES_MAX][24];
static int s_nasked;

bool aos_hal_lan_browse_start(const char *const *services, int n)
{
    if (s_browse || !services || n <= 0 || aos_hal_net_state() != AOS_NET_CONNECTED) return false;
    s_nasked = n < AOS_LAN_SERVICES_MAX ? n : AOS_LAN_SERVICES_MAX;
    for (int i = 0; i < s_nasked; i++) snprintf(s_asked[i], sizeof s_asked[i], "%s", services[i] ? services[i] : "");
    s_browse = aos_hal_uptime_ms();
    return true;
}

int aos_hal_lan_browse_result(aos_lan_service_t *out, int max)
{
    static const aos_lan_service_t FOUND[] = {
        { "_hap._tcp", "Living room lamp", "lamp", "192.168.1.20" },
        { "_matter._tcp", "AAAA-0001", "B0CE18112233", "192.168.1.21" },
        { "_googlecast._tcp", "TV", "tv", "192.168.1.22" },
    };
    if (!s_browse || !out) return 0;
    if (aos_hal_uptime_ms() - s_browse < 1000) return -1;
    s_browse = 0;
    int n = 0;
    for (size_t k = 0; k < sizeof FOUND / sizeof FOUND[0]; k++) {
        for (int i = 0; i < s_nasked && n < max; i++) {
            if (!strcmp(s_asked[i], FOUND[k].service)) out[n++] = FOUND[k];
        }
    }
    return n;
}

void aos_hal_lan_browse_cancel(void) { s_browse = 0; }
