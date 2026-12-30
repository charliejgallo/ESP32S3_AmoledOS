/*
 * AmoledOS - the Wi-Fi networks the watch knows.
 *
 * Up to AOS_NETS_MAX, the last one used first. That one stays in the two
 * preferences there always were (wifi_ssid, wifi_pass), so an older firmware
 * finds its network and one that comes from it loses nothing; the others are
 * wifi_ssid1, wifi_pass1... All of them start with "wifi_", which is what
 * keeps them out of a backup made without the passwords (aos_web.c).
 *
 * Read from the preferences once and kept in memory: the Wi-Fi events look
 * here, and their task must not touch the flash. Any task may call.
 */
#pragma once

#include <stdbool.h>

#define AOS_NETS_MAX 6

typedef struct {
    char ssid[33];
    char pass[65];
} aos_net_cred_t;

int  aos_nets_count(void);
bool aos_nets_get(int i, aos_net_cred_t *out);
int  aos_nets_find(const char *ssid);                       /* -1 when unknown */

/* These three write the preferences. */
bool aos_nets_add(const char *ssid, const char *pass);      /* first; the last one out if full */
bool aos_nets_front(const char *ssid);                      /* it is the one in use now */
bool aos_nets_remove(const char *ssid);
