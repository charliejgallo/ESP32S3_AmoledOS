/*
 * Making room in the internal flash's file system, by the blocks that give it.
 *
 * SPIFFS writes over nothing: what is deleted stays there until its whole 4 KB
 * block is erased, and what is still alive in it is moved out first. Its own
 * collector (spiffs_gc_check) looks for the block to clean among all of them,
 * 1,280 here, and weighs how long ago each was erased fifty times more than
 * what there is to win: it moves blocks full of live data from one place to
 * another, one per search, gives up after ten and says the flash is full. On
 * the watch, with 2.4 MB free, a 72 KB file went in at the seventh try, and
 * asking it over and over took from 6 to 29 seconds (2026-12-24).
 *
 * Here one search finds the ten blocks with the most deleted in them, and
 * those are cleaned with SPIFFS's own functions. The linker brings two calls
 * here (--wrap, CMakeLists.txt), and the IDF stays as it is:
 *   SPIFFS_gc()        what esp_spiffs_gc() calls: room for a whole file
 *   spiffs_gc_check()  what every write calls first: room for its bytes
 * One write in LEVEL that needs room goes to the original, which with its
 * liking for the oldest blocks keeps levelling the wear.
 *
 * tools/spiffs_gc_test/run.sh tries it on the Mac, over the IDF's SPIFFS.
 */
#include "spiffs.h"
#include "spiffs_nucleus.h"

#define BATCH   10
#define LEVEL   16

s32_t __real_spiffs_gc_check(spiffs *fs, u32_t len);
s32_t __wrap_spiffs_gc_check(spiffs *fs, u32_t len);
s32_t __wrap_SPIFFS_gc(spiffs *fs, u32_t size);

/* As spiffs_gc_check() counts it: the two blocks SPIFFS keeps for itself out. */
static s32_t free_pages(spiffs *fs)
{
    return (s32_t)((SPIFFS_PAGES_PER_BLOCK(fs) - SPIFFS_OBJ_LOOKUP_PAGES(fs)) * (fs->block_count - 2)) -
           (s32_t)fs->stats_p_allocated - (s32_t)fs->stats_p_deleted;
}

static bool enough(spiffs *fs, u32_t size)
{
    return fs->free_blocks > 3 && (s32_t)size < free_pages(fs) * (s32_t)SPIFFS_DATA_PAGE_SIZE(fs);
}

/* The blocks that give the most for the least, best first; how many. */
static int find(spiffs *fs, spiffs_block_ix *best, s32_t *res)
{
    s32_t score[BATCH];
    int n = 0;
    const int entries = SPIFFS_PAGES_PER_BLOCK(fs) - SPIFFS_OBJ_LOOKUP_PAGES(fs);
    const int bytes = entries * (int)sizeof(spiffs_obj_id);
    spiffs_obj_id *lu = (spiffs_obj_id *)fs->lu_work;
    *res = SPIFFS_OK;
    for (u32_t b = 0; b < fs->block_count; b++) {
        /* The names of what is in each page, at the start of the block: read
         * past the cache, which never holds a write to them back. */
        *res = SPIFFS_HAL_READ(fs, SPIFFS_BLOCK_TO_PADDR(fs, b), (u32_t)bytes, (u8_t *)lu);
        if (*res < SPIFFS_OK) {
            return 0;
        }
        int dead = 0, alive = 0;
        for (int i = 0; i < entries; i++) {
            if (lu[i] == SPIFFS_OBJ_ID_DELETED) {
                dead++;
            } else if (lu[i] != SPIFFS_OBJ_ID_FREE) {
                alive++;
            }
        }
        if (dead == 0) {
            continue;       /* nothing to win, and a clean one is not to be counted twice */
        }
        s32_t s = dead * 2 - alive;     /* what is alive is copied, page by page */
        int at = n;
        while (at > 0 && score[at - 1] < s) {
            at--;
        }
        if (at >= BATCH) {
            continue;
        }
        n = n < BATCH ? n + 1 : BATCH;
        for (int i = n - 1; i > at; i--) {
            score[i] = score[i - 1];
            best[i] = best[i - 1];
        }
        score[at] = s;
        best[at] = (spiffs_block_ix)b;
    }
    return n;
}

static s32_t clean(spiffs *fs, spiffs_block_ix b)
{
    fs->cleaning = 1;
    s32_t res = spiffs_gc_clean(fs, b);
    fs->cleaning = 0;
    if (res >= SPIFFS_OK) {
        res = spiffs_gc_erase_page_stats(fs, b);
    }
    if (res >= SPIFFS_OK) {
        res = spiffs_erase_block(fs, b);
#if SPIFFS_CACHE
        for (u32_t i = 0; i < SPIFFS_PAGES_PER_BLOCK(fs); i++) {
            spiffs_cache_drop_page(fs, SPIFFS_PAGE_FOR_BLOCK(fs, b) + i);
        }
#endif
    }
    return res;
}

/* One batch, or less if it is enough before. SPIFFS_ERR_FULL if it is not. */
static s32_t batch(spiffs *fs, u32_t size)
{
    spiffs_block_ix best[BATCH];
    s32_t res;
    int n = find(fs, best, &res);
    for (int i = 0; i < n && res >= SPIFFS_OK && !enough(fs, size); i++) {
        res = clean(fs, best[i]);
    }
    if (res >= SPIFFS_OK && !enough(fs, size)) {
        res = SPIFFS_ERR_FULL;
    }
    return res;
}

/* SPIFFS_OK if 'size' bytes fit now; SPIFFS_ERR_FULL if not yet, and then it is
 * asked again: between one batch and the next the others get their turn. */
s32_t __wrap_SPIFFS_gc(spiffs *fs, u32_t size)
{
    SPIFFS_API_CHECK_CFG(fs);
    SPIFFS_API_CHECK_MOUNT(fs);
    SPIFFS_LOCK(fs);
    s32_t res = enough(fs, size) ? SPIFFS_OK : batch(fs, size);
    SPIFFS_API_CHECK_RES_UNLOCK(fs, res);
    SPIFFS_UNLOCK(fs);
    return SPIFFS_OK;
}

/* Called with the lock, from inside a write. */
s32_t __wrap_spiffs_gc_check(spiffs *fs, u32_t len)
{
    static uint8_t turn;
    if (enough(fs, len)) {
        return SPIFFS_OK;
    }
    if (++turn % LEVEL == 0) {
        s32_t res = __real_spiffs_gc_check(fs, len);
        if (res != SPIFFS_ERR_FULL) {
            return res;
        }
    }
    s32_t res = SPIFFS_ERR_FULL;
    for (int i = 0; i < 4 && res == SPIFFS_ERR_FULL; i++) {
        res = batch(fs, len);
    }
    /* less strict than enough(): the last few pages can be used too */
    return res == SPIFFS_ERR_FULL && (s32_t)len <= free_pages(fs) * (s32_t)SPIFFS_DATA_PAGE_SIZE(fs) ? SPIFFS_OK : res;
}
