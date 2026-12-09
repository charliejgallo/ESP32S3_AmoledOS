/* VUELOS - the few HAL declarations vl_feed.c and vl_air.c use, for
 * vl_harness.c on the Mac (the firmware's own header pulls in the board). */
#pragma once
#include <stdint.h>
typedef enum { AOS_HTTP_BUSY = 0, AOS_HTTP_DONE, AOS_HTTP_FAILED } aos_http_state_t;
typedef enum { AOS_NET_OFF = 0, AOS_NET_CONNECTING, AOS_NET_CONNECTED, AOS_NET_FAILED } aos_net_state_t;
#define AOS_HTTP_ERR_RECV     (-4)
#define AOS_HTTP_ERR_MEM      (-6)
#define AOS_HTTP_ERR_SIN_HORA (-7)
aos_http_state_t aos_hal_http_state(int id);
int aos_hal_http_status(int id);
const char *aos_hal_http_body(int id);
int aos_hal_http_len(int id);
void aos_hal_http_release(int id);
int aos_hal_http_get(const char *url, int max_bytes);
aos_net_state_t aos_hal_net_state(void);
uint64_t aos_hal_uptime_ms(void);
void aos_hal_log(const char *tag, const char *fmt, ...);
