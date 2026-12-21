/*
 * AmoledOS - "Share this network": a QR of the Wi-Fi the watch is on.
 *
 * A phone that scans it joins the same network, as with a router's sticker.
 * The firmware draws it itself, over whatever is on screen, so the password
 * never reaches an app: Settings > Wi-Fi opens it, and so can a card app
 * (the QR app) through these two calls, without ever seeing what it encodes.
 */
#pragma once
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Opens the screen with the network's name and its QR. False -and nothing
 * opens- when the watch has no network saved or the QR would not fit. It
 * stays until its Done button or aos_ui_wifi_share_close(). (v0.24.0) */
bool aos_ui_wifi_share_open(void);

/* Closes it; true if it was open. An app that opened it calls this from its
 * back and its destroy, so a swipe back closes the QR first. */
bool aos_ui_wifi_share_close(void);

#ifdef __cplusplus
}
#endif
