/*
 * MILA KART - memory (see kt_mem.h)
 */
#include "kt_mem.h"

#include <stdlib.h>
#include <string.h>

#if defined(ESP_PLATFORM)
#include "aos_hal.h"
#include "esp_heap_caps.h"

#define FAST_SPARE (44 * 1024)

void *kt_malloc(size_t n) { return heap_caps_malloc(n ? n : 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
void *kt_malloc_int(size_t n, bool dma)
{
    return heap_caps_malloc(n, MALLOC_CAP_INTERNAL | (dma ? MALLOC_CAP_DMA : MALLOC_CAP_8BIT));
}
void *kt_malloc_fast(size_t n, bool *fast)
{
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    void *p = hi >= n + FAST_SPARE ? kt_malloc_int(n, false) : NULL;
    if (fast) *fast = p != NULL;
    return p ? p : kt_malloc(n);
}
#else
void *kt_malloc(size_t n) { return malloc(n ? n : 1); }
void *kt_malloc_int(size_t n, bool dma)
{
    (void)dma;
    return malloc(n);
}
void *kt_malloc_fast(size_t n, bool *fast)
{
    if (fast) *fast = true;
    return malloc(n);
}
#endif

int *kt_next;

void *kt_calloc(size_t n)
{
    void *p = kt_malloc(n);
    if (p) memset(p, 0, n ? n : 1);
    return p;
}

void kt_free(void *p) { free(p); }
