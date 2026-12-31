/*
 * AmoledOS - Taking the radio's sample bank from the heap (aos_sdr_bank.h).
 */
#include "aos_sdr_bank.h"
#include "sdr_radio.h"

#include <stddef.h>

#include "esp_heap_caps.h"
#include "esp_log.h"

static const char *TAG = "aos_sdr";

#define CAPS    (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)
#define MARGIN  64u             /* more than the allocator's header and rounding */

static void *s_boot;

/* The largest free block. Its size comes rounded down (tlsf_fit_size: by up to
 * 2 KB at this size), so what is left of it past the end is still free. */
static uint8_t *grab(size_t *size)
{
    *size = heap_caps_get_largest_free_block(CAPS);
    return *size ? heap_caps_malloc(*size, CAPS) : NULL;
}

/* The block, made to end at `end`: shorter, or longer over free memory. Both are
 * done in place (tlsf_realloc); if it moved, or could not grow, it is let go. */
static uint8_t *end_at(uint8_t *p, uintptr_t end)
{
    if (!p) return NULL;
    uint8_t *q = (uintptr_t)p < end ? heap_caps_realloc(p, end - (uintptr_t)p, CAPS) : NULL;
    if (q == p) return p;
    heap_caps_free(q ? q : p);
    return NULL;
}

void *sdr_bank_take(void)
{
    /* The free block with the bank inside. What comes before the bank is kept
     * only while the bank's own piece is cut out, and given back. */
    size_t size;
    uint8_t *before = NULL, *p = grab(&size);
    if (p && (uintptr_t)p + 2 * MARGIN < SDR_BANK) {
        before = end_at(p, SDR_BANK - MARGIN);
        p = before ? grab(&size) : NULL;
    }
    if ((uintptr_t)p > SDR_BANK) {      /* it starts too late: not the bank's */
        heap_caps_free(p);
        p = NULL;
    }
    p = end_at(p, SDR_BANK_END);        /* NULL if somebody is living in it */
    heap_caps_free(before);
    return p;
}

void aos_sdr_bank_boot_hold(void)
{
    s_boot = sdr_bank_take();
    if (!s_boot) ESP_LOGW(TAG, "the sample bank was not free at boot");
}

void aos_sdr_bank_boot_release(void)
{
    if (!s_boot) return;
    heap_caps_free(s_boot);
    s_boot = NULL;
    void *again = sdr_bank_take();      /* the proof that a session will find it */
    heap_caps_free(again);
    ESP_LOGI(TAG, "sample bank given to everybody, %s", again ? "and it can be taken back"
                                                              : "BUT IT CANNOT BE TAKEN BACK");
}
