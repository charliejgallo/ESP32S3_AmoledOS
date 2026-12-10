/*
 * PYTHON - small allocations in PSRAM.
 *
 * malloc() below 1 KB returns internal RAM on the watch
 * (CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL, docs/APP-GUIDE.md), and the console
 * makes hundreds of them: a line of text each, a line of history each. They
 * go to PSRAM explicitly. In the simulator it is plain malloc.
 */
#pragma once

#include <stddef.h>
#include <stdlib.h>

#ifdef AOS_SIM
static inline void *ps_malloc(size_t n)             { return malloc(n); }
static inline void *ps_calloc(size_t n, size_t k)   { return calloc(n, k); }
static inline void *ps_realloc(void *p, size_t n)   { return realloc(p, n); }
static inline void  ps_free(void *p)                { free(p); }
#else
#include <string.h>
#include "esp_heap_caps.h"
#define PS_CAPS (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
static inline void *ps_malloc(size_t n)             { return heap_caps_malloc(n, PS_CAPS); }
static inline void *ps_realloc(void *p, size_t n)   { return heap_caps_realloc(p, n, PS_CAPS); }
static inline void  ps_free(void *p)                { heap_caps_free(p); }
static inline void *ps_calloc(size_t n, size_t k)
{
    void *p = heap_caps_malloc(n * k, PS_CAPS);
    if (p) memset(p, 0, n * k);
    return p;
}
#endif
