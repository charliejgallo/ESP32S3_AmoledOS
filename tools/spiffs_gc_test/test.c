/*
 * aos_spiffs_gc.c over the IDF's SPIFFS and a 5 MB flash made of memory that
 * behaves like one (a write only clears bits). Files are written, replaced and
 * deleted at random with the collector in between, and every so often each one
 * is read back against a copy, the partition is mounted again and SPIFFS's own
 * check goes over it. It also measures: what one save costs, with this and
 * with the original.
 */
#include <assert.h>
#include "spiffs.h"
#include "spiffs_nucleus.h"

s32_t __wrap_SPIFFS_gc(spiffs *fs, u32_t size);

#define FLASH   (5 * 1024 * 1024)
#define FILES   90
#define BIG     130000

static uint8_t flash[FLASH], work[512], fds[4 * sizeof(spiffs_fd)], cache[4096];
static uint8_t *copy[FILES], buf[BIG];
static int len[FILES];
static spiffs fs;
static double us;               /* the time the operations would take on the watch */
static long erases, problems;

void spiffs_api_lock(spiffs *f) { (void)f; }
void spiffs_api_unlock(spiffs *f) { (void)f; }

static s32_t rd(spiffs *f, u32_t a, u32_t n, u8_t *d) { (void)f; memcpy(d, flash + a, n); us += 25 + n * .06; return 0; }
static s32_t wr(spiffs *f, u32_t a, u32_t n, u8_t *s)
{
    (void)f;
    for (u32_t i = 0; i < n; i++) flash[a + i] &= s[i];
    us += 60 + n * 2.4;
    return 0;
}
static s32_t er(spiffs *f, u32_t a, u32_t n) { (void)f; memset(flash + a, 0xff, n); us += 40000; erases++; return 0; }

static void on_check(spiffs *f, spiffs_check_type t, spiffs_check_report r, u32_t a, u32_t b)
{
    (void)f; (void)t; (void)a; (void)b;
    if (r != SPIFFS_CHECK_PROGRESS) problems++;
}

static s32_t mount(void)
{
    spiffs_config c = { .hal_read_f = rd, .hal_write_f = wr, .hal_erase_f = er, .phys_size = FLASH,
                        .phys_erase_block = 4096, .log_block_size = 4096, .log_page_size = 256 };
    memset(&fs, 0, sizeof(fs));
    return SPIFFS_mount(&fs, &c, work, fds, sizeof(fds), cache, sizeof(cache), on_check);
}

static void name(char *s, int i) { sprintf(s, "/faces/f%d.so", i); }

static bool put(int i, int n, bool ours, int *rounds)
{
    char s[32]; name(s, i);
    for (int k = 0; k < n; k++) buf[k] = (uint8_t)rand();
    bool room = false;
    for (int t = 0; ours && t < 200 && !room; t++) {
        room = __wrap_SPIFFS_gc(&fs, (u32_t)(n + n / 24 + 4096)) == SPIFFS_OK;
        *rounds += !room;
    }
    spiffs_file f = SPIFFS_open(&fs, s, SPIFFS_CREAT | SPIFFS_TRUNC | SPIFFS_RDWR, 0);
    assert(f >= 0);
    bool ok = true;
    for (int at = 0; ok && at < n; at += 4096) {
        int m = n - at < 4096 ? n - at : 4096;
        ok = SPIFFS_write(&fs, f, buf + at, m) == m;
    }
    SPIFFS_close(&fs, f);
    if (!ok) { SPIFFS_clearerr(&fs); SPIFFS_remove(&fs, s); len[i] = 0; return false; }
    copy[i] = realloc(copy[i], (size_t)n); memcpy(copy[i], buf, (size_t)n); len[i] = n;
    return true;
}

static void verify(void)
{
    static uint8_t b[BIG];
    for (int i = 0; i < FILES; i++) {
        char s[32]; name(s, i);
        spiffs_stat st;
        if (!len[i]) { assert(SPIFFS_stat(&fs, s, &st) < 0); continue; }
        assert(SPIFFS_stat(&fs, s, &st) == 0 && (int)st.size == len[i]);
        spiffs_file f = SPIFFS_open(&fs, s, SPIFFS_RDONLY, 0);
        assert(f >= 0 && SPIFFS_read(&fs, f, b, len[i]) == len[i] && memcmp(b, copy[i], (size_t)len[i]) == 0);
        SPIFFS_close(&fs, f);
    }
    /* the counters against the flash itself: a second mount counts them anew */
    u32_t fb = fs.free_blocks, al = fs.stats_p_allocated, de = fs.stats_p_deleted;
    SPIFFS_unmount(&fs);
    assert(mount() == SPIFFS_OK);
    if (fb != fs.free_blocks || al != fs.stats_p_allocated || de != fs.stats_p_deleted) {
        printf("counters differ: free %u/%u alloc %u/%u deleted %u/%u\n", fb, fs.free_blocks, al,
               fs.stats_p_allocated, de, fs.stats_p_deleted);
        exit(1);
    }
}

int main(int argc, char **argv)
{
    int seed = argc > 1 ? atoi(argv[1]) : 1, ours = argc > 2 ? atoi(argv[2]) : 1, steps = argc > 3 ? atoi(argv[3]) : 1500;
    srand((unsigned)seed);
    memset(flash, 0xff, FLASH);
    mount(); SPIFFS_unmount(&fs); assert(SPIFFS_format(&fs) == 0 && mount() == 0);
    int fails = 0, saves = 0, rounds = 0;
    double worst = 0, sum = 0;
    for (int i = 0; i < 60; i++) put(i, 2000 + rand() % 60000, false, &rounds);     /* the installed faces */
    long e0 = erases;
    rounds = 0;
    for (int k = 0; k < steps; k++) {
        int i = rand() % FILES;
        char s[32]; name(s, i);
        if (rand() % 6 == 0 && len[i]) {
            assert(SPIFFS_remove(&fs, s) == 0); len[i] = 0;
        } else {
            int n = rand() % 3 ? 200 + rand() % 30000 : 20000 + rand() % (BIG - 20000);
            u32_t total = 0, used = 0; SPIFFS_info(&fs, &total, &used);
            if (used - (u32_t)len[i] + (u32_t)n > total * 7 / 10) continue;
            us = 0;
            bool ok = put(i, n, ours, &rounds);
            saves++; fails += !ok; sum += us; if (us > worst) worst = us;
        }
        if (k % 100 == 99) verify();
    }
    verify();
    problems = 0;
    s32_t c = SPIFFS_check(&fs);
    long p = problems;
    verify();
    printf("%s seed %d: %d saves, %d failed, %.1f s each (worst %.1f), %d extra rounds, %ld erases, check %d with %ld problems\n",
           ours ? "room first" : "write only", seed, saves, fails, sum / saves / 1e6, worst / 1e6, rounds, erases - e0, c, p);
    return fails && ours ? 1 : 0;
}
