/*
 * AmoledOS - Borrowing the radio for a scan.
 *
 * Listing the networks around needs two things the watch does not always
 * have: the wifi stack up, and the station NOT in the middle of connecting.
 * Measured on the board (2026-09-25): with the wifi off, or on but unable to
 * reach its access point, the scanner app found "0 networks" instantly. The
 * first because there was no stack to scan with; the second because the
 * disconnect handler retries esp_wifi_connect() forever, and the IDF refuses
 * to scan while the station is connecting (ESP_ERR_WIFI_STATE, "WiFi still
 * connecting when invoke esp_wifi_scan_start").
 *
 * So a scan borrows the radio: prepare brings the stack up if it was down and
 * pauses the reconnect loop if it was running, and finish puts both back
 * exactly as they were. Used by aos_scan.c and by aos_hal_net_scan() (the
 * portal's /wifi page, which had the same bug in the one situation where you
 * most need it: fixing credentials that do not work). Nothing here is for apps.
 */
#pragma once

#include <stdbool.h>
#include "aos_hal.h"

typedef struct {
    bool            stack_was_off;  /* brought up just for this scan: taken down after */
    bool            held;           /* the reconnect loop was paused */
    aos_net_state_t state_before;
    bool            enabled_before; /* the user's wifi preference when it started */
} aos_wifi_scan_ctx_t;

/* Leaves the radio ready to scan. false if the stack could not come up. */
bool aos_wifi_scan_prepare(aos_wifi_scan_ctx_t *ctx);

/* Puts the radio back the way prepare found it. Always call it after a
 * successful prepare, also when the scan itself failed. */
void aos_wifi_scan_finish(const aos_wifi_scan_ctx_t *ctx);

/* Who has the radio. Ordinary users (a scan, the link between two watches, a
 * hotspot or switch being changed, FTM, an update being written) are counted
 * and get along as they always did; a borrower wants it alone. Either side is
 * refused while the other has it.
 *
 * use() is false while the radio is lent. Each true needs one unuse(), once
 * the driver is no longer being used. */
bool aos_wifi_radio_use(void);
void aos_wifi_radio_unuse(void);

/* The whole radio, for a tool that listens to it raw (the sniffer of
 * aos_sniff.c, the SDR of components/aos_sdr): the station leaves its access
 * point, the watch's own hotspot goes quiet and power save is off until it is
 * given back. The Wi-Fi and Bluetooth switches only take note meanwhile. */
typedef struct {
    aos_wifi_scan_ctx_t scan;
} aos_wifi_lend_t;

/* false, with everything as it was, if the radio has a user or an internet
 * radio is playing, or if the stacks do not do as told. quiet_ble also stops
 * Bluetooth until the radio is returned. */
bool aos_wifi_radio_borrow(aos_wifi_lend_t *lend, bool quiet_ble);

/* Restarts the driver (raw tools leave the tuner where they please) and puts
 * the network, the hotspot and Bluetooth back as the switches say now. */
void aos_wifi_radio_return(const aos_wifi_lend_t *lend);
