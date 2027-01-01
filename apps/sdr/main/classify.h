/*
 * SDR - what was found on the air and on the network, and what it seems to be.
 *
 * Pure C with no LVGL and no HAL, so apps/sdr/test builds it on the Mac. The
 * BLE formats are decoded by apps/ble's decoder (bl_decode.c); what is added
 * here is the grouping into the four searches, the trackers it does not tell
 * apart, Wi-Fi management frames and the services of the local network.
 *
 * Texts for the screen are Spanish keys marked N_(); the caller translates.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "../../ble/main/bl_decode.h"

enum { SC_CAT_BT = 1, SC_CAT_TRACKER = 2, SC_CAT_WIFI = 4, SC_CAT_HOME = 8, SC_CAT_ALL = 15 };

typedef enum {
    SC_SRC_BLE,
    SC_SRC_AP,                  /* a Wi-Fi access point (beacon, probe response) */
    SC_SRC_STA,                 /* a Wi-Fi station heard asking, joining or sending */
    SC_SRC_LAN,                 /* a service announced on the local network */
} sc_src_t;

typedef enum {
    SC_TRK_NONE,
    SC_TRK_NEAR_OWNER,
    SC_TRK_SEPARATED,
    SC_TRK_UNKNOWN,             /* a tracker whose advert does not say */
} sc_trk_t;

typedef struct {
    uint8_t src;                /* sc_src_t */
    uint8_t addr[6];            /* LAN: a hash of service + instance */
    uint8_t addr_type;          /* BLE: 0 public, 1 random */
    uint8_t cats;               /* SC_CAT_* */
    uint8_t tracker;            /* sc_trk_t */
    uint8_t channel;            /* Wi-Fi */
    bool linked;                /* station: bssid says whose network it is on */
    uint8_t bssid[6];
    uint32_t up_bytes, down_bytes;      /* station: heard from it and to it, in all */
    bool hint;                  /* the smart home label is only a guess (its network name, ESP-NOW) */
    int8_t rssi;                /* last; 0 for LAN, which has none */
    int8_t level;               /* sc_sort()'s: the signal it is ranked by */
    float rssi_avg;
    uint32_t first_ms, last_ms, hits;
    char name[33];
    const char *type;           /* N_() key or a product name; never NULL after a feed */
    char detail[48];            /* plain facts: security, IP, company */
    bl_ad_t ad;                 /* BLE: the merged advertisement */
} sc_dev_t;

typedef struct {
    sc_dev_t *dev;              /* cap records, the caller's memory */
    int cap, n;
    uint32_t gen;               /* bumped when a record is added or reused */
    uint32_t dropped;           /* records made room for */
} sc_table_t;

void sc_init(sc_table_t *t, sc_dev_t *mem, int cap);
void sc_clear(sc_table_t *t);

/* Keeps order[0..*n) (table indexes, the caller's array of cap) strongest
 * first: who is heard now, then who has gone quiet, then the local network,
 * which has no signal. A record moves only once its signal has moved by
 * SC_SORT_STEP dB, so rows do not jump with every packet. */
#define SC_SORT_STEP    3
#define SC_QUIET_MS     30000
void sc_sort(sc_table_t *t, uint16_t *order, int *n, uint32_t now_ms);

/* Each feed returns the record it updated, or NULL if the input said nothing
 * worth keeping. now_ms is the caller's clock. */
sc_dev_t *sc_feed_ble(sc_table_t *t, const uint8_t addr[6], uint8_t addr_type,
                      const uint8_t *data, int len, int rssi, uint32_t now_ms);

/* One 802.11 management frame: its subtype, transmitter and body (what
 * follows the 24 byte header). */
sc_dev_t *sc_feed_wifi(sc_table_t *t, int subtype, const uint8_t sa[6], const uint8_t *body, int len,
                       int rssi, int channel, uint32_t now_ms);

/* What was counted of a station on a network since the last time. up_frames
 * of 0: it was not heard itself, so rssi and now_ms say nothing new. */
sc_dev_t *sc_feed_station(sc_table_t *t, const uint8_t sta[6], const uint8_t bssid[6], int rssi,
                          int channel, uint32_t up_frames, uint32_t up_bytes, uint32_t down_bytes,
                          uint32_t now_ms);

/* The access point of a linked station, if it was heard; else NULL. */
const sc_dev_t *sc_network(const sc_table_t *t, const sc_dev_t *d);

/* service is "_matter._tcp" and the like; host and ip may be "". */
sc_dev_t *sc_feed_lan(sc_table_t *t, const char *service, const char *instance, const char *host,
                      const char *ip, uint32_t now_ms);

/* The services sc_feed_lan() knows, for the caller to browse. */
extern const char *const SC_LAN_SERVICES[];
extern const int SC_LAN_SERVICES_N;

/* Whether d is this one. The same six bytes as a public and as a random
 * Bluetooth address are two devices; elsewhere addr_type is 0. */
bool sc_is(const sc_dev_t *d, int src, int addr_type, const uint8_t addr[6]);
