/*
 * AmoledOS - 21 KB of the H.264 decoder that are only there while it is used.
 *
 * tinyh264's six inner files run 18-22 % faster from internal RAM
 * (docs/CAMERAS.md), and until v0.25.0 they lived there from boot to power
 * off, on a watch with some 118 KB of it, for one app: Cameras. Now the
 * whole decoder is in flash and tools/gen_h264_hot.py makes, at build time,
 * a second copy of those six that can be put anywhere. Here it is put in the
 * heap when a decoder opens and let go when the last one closes.
 *
 * The copy is code: it is written through the data bus and run through the
 * instruction bus, which are the same RAM 0x6F0000 apart. Its tables of
 * constants are read through the data bus, because the other one only takes
 * whole aligned words.
 */
#include "aos_h264_hot.h"
#include "aos_h264_hot_image.h"

#include <string.h>
#include <sys/lock.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_memory_utils.h"
#include "soc/soc.h"

static const char *TAG = "h264_hot";

static _lock_t   s_lock;
static int       s_users;
static void     *s_block;       /* as the heap gave it */

static bool load(void)
{
    /* 12 more: the heap gives executable memory aligned to 4, and the loops
     * were laid out to 16 */
    uint8_t *raw = heap_caps_malloc(aos_h264_hot_size + 12, MALLOC_CAP_EXEC | MALLOC_CAP_INTERNAL);
    if (!raw) {
        ESP_LOGW(TAG, "no room for %u B of internal RAM (largest %u): decoding from flash",
                 (unsigned)aos_h264_hot_size,
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_EXEC));
        return false;
    }
    uint32_t code = ((uint32_t)raw + 15) & ~15u;
    if (!esp_ptr_in_diram_iram((void *)code) ||
        !esp_ptr_in_diram_iram((void *)(code + aos_h264_hot_size - 4))) {
        heap_caps_free(raw);        /* RAM with no data-bus side: no use */
        ESP_LOGW(TAG, "the block at %p is not on both buses: decoding from flash", raw);
        return false;
    }

    uint32_t *w = (uint32_t *)(code - SOC_I_D_OFFSET);
    memcpy(w, aos_h264_hot_words, aos_h264_hot_size);
    uint32_t moved = code - aos_h264_hot_base;
    for (int i = 0; i < aos_h264_hot_n_inside; i++) {
        w[aos_h264_hot_inside[i]] += moved;
    }
    for (int i = 0; i < aos_h264_hot_n_imports; i++) {
        w[aos_h264_hot_imports[i].word] = (uint32_t)aos_h264_hot_imports[i].addr;
    }
    /* all of it written before anything of it is fetched */
    __asm__ __volatile__("memw\n\tisync" ::: "memory");

    for (int i = 0; i < aos_h264_hot_n_entries; i++) {
        aos_h264_hot_now[i] = (const void *)(code + aos_h264_hot_entry[i]);
    }
    s_block = raw;
    ESP_LOGI(TAG, "%u B in internal RAM at 0x%08x", (unsigned)aos_h264_hot_size, (unsigned)code);
    return true;
}

bool aos_h264_hot_take(void)
{
    _lock_acquire(&s_lock);
    /* Only the first one loads it: with a decoder already running from flash
     * the functions are not changed under it. */
    if (s_users++ == 0) {
        load();
    }
    bool in_ram = s_block != NULL;
    _lock_release(&s_lock);
    return in_ram;
}

void aos_h264_hot_drop(void)
{
    _lock_acquire(&s_lock);
    if (s_users > 0 && --s_users == 0 && s_block) {
        for (int i = 0; i < aos_h264_hot_n_entries; i++) {
            aos_h264_hot_now[i] = aos_h264_hot_flash[i];
        }
        __asm__ __volatile__("memw" ::: "memory");
        heap_caps_free(s_block);
        s_block = NULL;
    }
    _lock_release(&s_lock);
}
