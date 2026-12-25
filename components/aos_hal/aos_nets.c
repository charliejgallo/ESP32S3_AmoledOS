/* AmoledOS - the Wi-Fi networks the watch knows. See aos_nets.h. */
#include "aos_nets.h"
#include "aos_hal.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#define NETS_ALLOC(n) heap_caps_calloc(1, (n), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#else
#define NETS_ALLOC(n) calloc(1, (n))
#endif

static pthread_mutex_t  s_mux = PTHREAD_MUTEX_INITIALIZER;
static aos_net_cred_t  *s_nets;         /* AOS_NETS_MAX */
static int              s_n;

static void key_of(char *out, size_t len, const char *base, int i)
{
    if (i == 0) snprintf(out, len, "%s", base);
    else        snprintf(out, len, "%s%d", base, i);
}

static int find(const char *ssid)
{
    for (int i = 0; i < s_n; i++) {
        if (strcmp(s_nets[i].ssid, ssid) == 0) return i;
    }
    return -1;
}

/* With the lock. false with no memory for the list. */
static bool load(void)
{
    if (s_nets) return true;
    s_nets = NETS_ALLOC(sizeof(*s_nets) * AOS_NETS_MAX);
    if (!s_nets) return false;
    for (int i = 0; i < AOS_NETS_MAX; i++) {
        char key[16];
        aos_net_cred_t c = {0};
        key_of(key, sizeof key, "wifi_ssid", i);
        if (!aos_hal_pref_get_str(key, c.ssid, sizeof c.ssid) || !c.ssid[0] || find(c.ssid) >= 0) {
            continue;
        }
        key_of(key, sizeof key, "wifi_pass", i);
        aos_hal_pref_get_str(key, c.pass, sizeof c.pass);
        s_nets[s_n++] = c;
    }
    return true;
}

/* From 'from' to 'to', and the empty places up to there. */
static void store(int from, int to)
{
    for (int i = from; i <= to && i < AOS_NETS_MAX; i++) {
        char key[16];
        key_of(key, sizeof key, "wifi_ssid", i);
        aos_hal_pref_set_str(key, i < s_n ? s_nets[i].ssid : "");
        key_of(key, sizeof key, "wifi_pass", i);
        aos_hal_pref_set_str(key, i < s_n ? s_nets[i].pass : "");
    }
}

int aos_nets_count(void)
{
    pthread_mutex_lock(&s_mux);
    int n = load() ? s_n : 0;
    pthread_mutex_unlock(&s_mux);
    return n;
}

bool aos_nets_get(int i, aos_net_cred_t *out)
{
    pthread_mutex_lock(&s_mux);
    bool ok = load() && i >= 0 && i < s_n;
    if (ok) *out = s_nets[i];
    pthread_mutex_unlock(&s_mux);
    return ok;
}

int aos_nets_find(const char *ssid)
{
    pthread_mutex_lock(&s_mux);
    int i = load() ? find(ssid) : -1;
    pthread_mutex_unlock(&s_mux);
    return i;
}

/* With the lock: c goes first and the ones before 'at' move one place down. */
static void to_front(aos_net_cred_t c, int at)
{
    memmove(&s_nets[1], &s_nets[0], sizeof(*s_nets) * (size_t)at);
    s_nets[0] = c;
    store(0, at);
}

bool aos_nets_add(const char *ssid, const char *pass)
{
    if (!ssid || !ssid[0]) return false;
    aos_net_cred_t c = {0};
    snprintf(c.ssid, sizeof c.ssid, "%s", ssid);
    snprintf(c.pass, sizeof c.pass, "%s", pass ? pass : "");
    pthread_mutex_lock(&s_mux);
    bool ok = load();
    if (ok) {
        int at = find(c.ssid);
        if (at < 0) {
            if (s_n < AOS_NETS_MAX) s_n++;
            at = s_n - 1;
        }
        to_front(c, at);
    }
    pthread_mutex_unlock(&s_mux);
    return ok;
}

bool aos_nets_front(const char *ssid)
{
    pthread_mutex_lock(&s_mux);
    int at = load() ? find(ssid) : -1;
    if (at > 0) to_front(s_nets[at], at);
    pthread_mutex_unlock(&s_mux);
    return at >= 0;
}

bool aos_nets_remove(const char *ssid)
{
    pthread_mutex_lock(&s_mux);
    int at = load() ? find(ssid) : -1;
    if (at >= 0) {
        int was = s_n--;
        memmove(&s_nets[at], &s_nets[at + 1], sizeof(*s_nets) * (size_t)(s_n - at));
        memset(&s_nets[s_n], 0, sizeof *s_nets);
        store(at, was - 1);
    }
    pthread_mutex_unlock(&s_mux);
    return at >= 0;
}
