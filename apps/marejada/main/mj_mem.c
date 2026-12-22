/*
 * MAREJADA - memory: PSRAM for everything, internal RAM only when asked for
 * by name and only while a margin stays free for the rest of the watch
 */
#include "mj.h"

mj_prof_t *mj_lap_to;
uint32_t mj_lap_t;

#if defined(ESP_PLATFORM)
#include "esp_heap_caps.h"
#include "aos_hal.h"

#define FAST_SPARE (56 * 1024)

void *mj_malloc(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
void *mj_malloc_fast(size_t n)
{
    uint32_t hi = 0, hp = 0;
    aos_hal_heap_info(&hi, &hp);
    if (hi < n + FAST_SPARE) return NULL;
    return heap_caps_malloc(n, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}
#else
void *mj_malloc(size_t n) { return malloc(n); }
void *mj_malloc_fast(size_t n) { return malloc(n); }
#endif

void *mj_calloc(size_t n)
{
    void *p = mj_malloc(n);
    if (p) memset(p, 0, n);
    return p;
}

m3 m3_euler(float yaw, float pitch, float roll)
{
    float sy = sinf(yaw), cy = cosf(yaw), sp = sinf(pitch), cp = cosf(pitch);
    float sr = sinf(roll), cr = cosf(roll);
    v3 f = v3_make(sy * cp, sp, cy * cp);
    v3 r0 = v3_make(cy, 0, -sy);
    v3 u0 = v3_make(-sy * sp, cp, -cy * sp);
    m3 m;
    m.f = f;
    m.r = v3_sub(v3_mul(r0, cr), v3_mul(u0, sr));
    m.u = v3_add(v3_mul(u0, cr), v3_mul(r0, sr));
    return m;
}
