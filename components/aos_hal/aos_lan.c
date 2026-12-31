/*
 * AmoledOS - What the local network announces over mDNS (aos_hal.h). One
 * query per service type, all in flight at once, collected when the app asks.
 */
#include "aos_hal.h"

#include "freertos/FreeRTOS.h"
#include "lvgl.h"
#include "mdns.h"

#include <stdio.h>
#include <string.h>

#define QUERY_MS        3000
#define PER_SERVICE     12

typedef struct {
    mdns_search_once_t *search;
    mdns_result_t *result;      /* ours once done */
    bool done;                  /* get_results() answers true only once */
    char name[24];
} query_t;

static query_t s_q[AOS_LAN_SERVICES_MAX];
static int s_n;
static bool s_cancelled;
static lv_timer_t *s_reaper;    /* while a cancelled browse has queries in flight */

static bool poll(query_t *q, uint32_t wait_ms)
{
    if (q->search && !q->done) {
        q->done = mdns_query_async_get_results(q->search, wait_ms, &q->result, NULL);
    }
    return !q->search || q->done;
}

static void drop(query_t *q)
{
    if (!q->search) return;
    mdns_query_results_free(q->result);
    mdns_query_async_delete(q->search);
    memset(q, 0, sizeof *q);
}

/* Frees the queries that have finished; true when none is left. */
static bool reap(void)
{
    bool clear = true;
    for (int i = 0; i < s_n; i++) {
        if (poll(&s_q[i], 0)) drop(&s_q[i]);
        else clear = false;
    }
    if (clear) s_n = 0;
    return clear;
}

static void reaper_cb(lv_timer_t *t)
{
    if (s_cancelled && !reap()) return;
    s_reaper = NULL;
    lv_timer_delete(t);
}

/* Does not wait: an app cancels from its UI. A query still in flight can only
 * be freed once it has finished, which the timer sees to. */
void aos_hal_lan_browse_cancel(void)
{
    s_cancelled = true;
    if (!reap() && !s_reaper) s_reaper = lv_timer_create(reaper_cb, 500, NULL);
}

bool aos_hal_lan_browse_start(const char *const *services, int n)
{
    if (s_n && s_cancelled) reap();
    if (s_n || !services || n <= 0 || aos_hal_net_state() != AOS_NET_CONNECTED) {
        return false;
    }
    s_cancelled = false;
    if (n > AOS_LAN_SERVICES_MAX) n = AOS_LAN_SERVICES_MAX;
    int started = 0;
    for (int i = 0; i < n; i++) {
        query_t *q = &s_q[i];
        memset(q, 0, sizeof *q);
        if (!services[i]) continue;
        snprintf(q->name, sizeof q->name, "%s", services[i]);
        char type[24];
        snprintf(type, sizeof type, "%s", services[i]);
        char *proto = strrchr(type, '.');
        if (!proto) continue;
        *proto++ = 0;
        q->search = mdns_query_async_new(NULL, type, proto, MDNS_TYPE_PTR, QUERY_MS, PER_SERVICE, NULL);
        if (q->search) started++;
    }
    s_n = started ? n : 0;
    return s_n > 0;
}

int aos_hal_lan_browse_result(aos_lan_service_t *out, int max)
{
    if (!s_n || s_cancelled || !out) return 0;
    for (int i = 0; i < s_n; i++) {
        if (!poll(&s_q[i], 0)) return -1;
    }

    int n = 0;
    for (int i = 0; i < s_n; i++) {
        for (mdns_result_t *r = s_q[i].result; r && n < max; r = r->next) {
            const char *name = r->instance_name ? r->instance_name : r->hostname;
            if (!name) continue;
            aos_lan_service_t *o = &out[n++];
            memset(o, 0, sizeof *o);
            snprintf(o->service, sizeof o->service, "%s", s_q[i].name);
            snprintf(o->instance, sizeof o->instance, "%s", name);
            snprintf(o->host, sizeof o->host, "%s", r->hostname ? r->hostname : "");
            for (mdns_ip_addr_t *a = r->addr; a; a = a->next) {
                if (a->addr.type == ESP_IPADDR_TYPE_V4) {
                    snprintf(o->ip, sizeof o->ip, IPSTR, IP2STR(&a->addr.u_addr.ip4));
                    break;
                }
            }
        }
        drop(&s_q[i]);
    }
    s_n = 0;
    return n;
}
