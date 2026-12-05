/*
 * AmoledOS - bench for the card apps' preference files.
 *
 * It links components/aos_hal/aos_app_prefs.c and aos_kvfile.c, which ask the
 * HAL for two things only: the card's root and aos_hal_pref_* (here a small
 * NVS in memory that counts what it is asked).
 *
 *   cc -Wall -Wextra -DAOS_SIM -I components/aos_hal/include -I components/aos_hal \
 *      tools/prefs_harness.c components/aos_hal/aos_app_prefs.c \
 *      components/aos_hal/aos_kvfile.c -o /tmp/prefs && /tmp/prefs
 *
 * Why it exists: the move from the NVS to the card happens once per key and
 * per watch, the first time each app reads each record. A mistake there loses
 * a record nobody can bring back, and nothing on the screen says so: the game
 * just shows 0. So every path of it is written out here and run.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

#include "aos_hal.h"
#include "aos_app_prefs_internal.h"

/* --- the HAL it asks for -------------------------------------------------- */

static char        s_root[256];
static const char *s_card;          /* NULL: no card */

const char *aos_hal_path_sd_root(void) { return s_card; }

typedef struct { char key[16]; bool is_str; int32_t v; char s[256]; bool used; } nvs_t;
static nvs_t s_nvs[64];
static int   s_nvs_reads, s_nvs_writes, s_nvs_erases;

static nvs_t *nvs_find(const char *key)
{
    for (int i = 0; i < 64; i++) {
        if (s_nvs[i].used && strcmp(s_nvs[i].key, key) == 0) {
            return &s_nvs[i];
        }
    }
    return NULL;
}

static nvs_t *nvs_new(const char *key)
{
    nvs_t *e = nvs_find(key);
    for (int i = 0; !e && i < 64; i++) {
        if (!s_nvs[i].used) {
            e = &s_nvs[i];
        }
    }
    memset(e, 0, sizeof(*e));
    e->used = true;
    snprintf(e->key, sizeof(e->key), "%s", key);
    return e;
}

bool aos_hal_pref_get_i32(const char *key, int32_t *out)
{
    s_nvs_reads++;
    nvs_t *e = nvs_find(key);
    if (!e || e->is_str) {
        return false;
    }
    *out = e->v;
    return true;
}

bool aos_hal_pref_set_i32(const char *key, int32_t value)
{
    s_nvs_writes++;
    nvs_new(key)->v = value;
    return true;
}

bool aos_hal_pref_get_str(const char *key, char *out, size_t out_len)
{
    s_nvs_reads++;
    nvs_t *e = nvs_find(key);
    if (!e || !e->is_str || strlen(e->s) >= out_len) {
        return false;
    }
    strcpy(out, e->s);
    return true;
}

bool aos_hal_pref_set_str(const char *key, const char *value)
{
    s_nvs_writes++;
    nvs_t *e = nvs_new(key);
    e->is_str = true;
    snprintf(e->s, sizeof(e->s), "%s", value);
    return true;
}

bool aos_hal_pref_erase(const char *key)
{
    s_nvs_erases++;
    nvs_t *e = nvs_find(key);
    if (e) {
        e->used = false;
    }
    return e != NULL;
}

/* --- checks --------------------------------------------------------------- */

static int s_fails, s_checks;

#define CHECK(cond) do { s_checks++; if (!(cond)) { s_fails++; \
    printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } } while (0)

static void reset_counts(void) { s_nvs_reads = s_nvs_writes = s_nvs_erases = 0; }

static bool file_has(const char *app, const char *line)
{
    char path[400], buf[1024];
    snprintf(path, sizeof(path), "%s/data/%s.prefs", s_root, app);
    FILE *f = fopen(path, "r");
    if (!f) {
        return false;
    }
    bool found = false;
    while (fgets(buf, sizeof(buf), f)) {
        buf[strcspn(buf, "\n")] = 0;
        if (strcmp(buf, line) == 0) {
            found = true;
        }
    }
    fclose(f);
    return found;
}

static bool exists(const char *rel)
{
    char path[400];
    struct stat st;
    snprintf(path, sizeof(path), "%s/%s", s_root, rel);
    return stat(path, &st) == 0;
}

typedef struct {
    int  n, apps, apps_switches;
    char last[32];
    char seen[32][32];
    int32_t deferida_best;
    bool mh_name_ok;
} bv_t;

static void backup_visit(const char *app, const char *key, bool is_str, int32_t v,
                         const char *s, void *ctx)
{
    bv_t *b = ctx;
    b->n++;
    if (strcmp(b->last, app) != 0) {
        b->apps_switches++;
        bool again = false;
        for (int i = 0; i < b->apps && i < 32; i++) {
            again |= strcmp(b->seen[i], app) == 0;
        }
        if (!again && b->apps < 32) {
            snprintf(b->seen[b->apps++], 32, "%s", app);
        }
        snprintf(b->last, sizeof(b->last), "%s", app);
    }
    if (strcmp(app, "deferida") == 0 && strcmp(key, "best") == 0 && !is_str) {
        b->deferida_best = v;
    }
    if (strcmp(app, "monsterhop") == 0 && strcmp(key, "mh_name") == 0 && is_str) {
        b->mh_name_ok = strcmp(s, "Charlie\tthe\\best\n") == 0;
    }
}

int main(void)
{
    snprintf(s_root, sizeof(s_root), "/tmp/prefs_harness_%d", (int)getpid());
    mkdir(s_root, 0777);
    s_card = s_root;
    int32_t v;
    char s[64];

    puts("1. a record from before moves to the card the first time it is read");
    aos_hal_pref_set_i32("mh_best", 4200);
    aos_hal_pref_set_str("mh_name", "Charlie\tthe\\best\n");
    reset_counts();
    CHECK(aos_hal_app_pref_get_i32("monsterhop", "mh_best", &v) && v == 4200);
    CHECK(nvs_find("mh_best") == NULL);
    CHECK(file_has("monsterhop", "i\tmh_best\t4200"));
    CHECK(aos_hal_app_pref_get_str("monsterhop", "mh_name", s, sizeof(s)) &&
          strcmp(s, "Charlie\tthe\\best\n") == 0);
    CHECK(nvs_find("mh_name") == NULL);
    CHECK(file_has("monsterhop", "s\tmh_name\tCharlie\\tthe\\\\best\\n"));
    reset_counts();
    CHECK(aos_hal_app_pref_get_i32("monsterhop", "mh_best", &v) && v == 4200);
    CHECK(s_nvs_reads == 0);            /* the second time it is all memory */

    puts("2. writes go to the file and never to the NVS");
    reset_counts();
    CHECK(aos_hal_app_pref_set_i32("monsterhop", "mh_best", 5000));
    CHECK(aos_hal_app_pref_set_i32("monsterhop", "mh_lvl", 7));
    CHECK(s_nvs_writes == 0);
    CHECK(file_has("monsterhop", "i\tmh_best\t5000") && file_has("monsterhop", "i\tmh_lvl\t7"));

    puts("3. a key nobody ever wrote: false, and nothing written");
    reset_counts();
    CHECK(!aos_hal_app_pref_get_i32("monsterhop", "nada", &v));
    CHECK(s_nvs_writes == 0 && s_nvs_erases == 0);

    puts("4. system keys stay in the NVS, both ways");
    aos_hal_pref_set_i32("rad_last", 3);
    CHECK(aos_hal_app_pref_get_i32("radio", "rad_last", &v) && v == 3);
    CHECK(nvs_find("rad_last") != NULL);
    CHECK(aos_hal_app_pref_set_i32("radio", "rad_last", 4));
    CHECK(nvs_find("rad_last") && nvs_find("rad_last")->v == 4);
    CHECK(!exists("data/radio.prefs"));
    /* the numbered ones: the portal's stations and cameras */
    aos_hal_pref_set_str("rad12", "Nacional|http://x");
    CHECK(aos_hal_app_pref_get_str("radio", "rad12", s, sizeof(s)) && nvs_find("rad12"));
    CHECK(aos_hal_app_pref_set_str("camaras", "cam0", "a|b|c|d") && nvs_find("cam0"));
    CHECK(aos_hal_app_pref_set_i32("clima", "clima_lat", -34) && nvs_find("clima_lat"));
    CHECK(aos_hal_app_pref_set_str("sensores", "rc_token", "t") && nvs_find("rc_token"));
    /* and what only looks like them goes to the app's file */
    CHECK(aos_hal_app_pref_set_i32("radio", "rad", 1) && !nvs_find("rad"));
    CHECK(aos_hal_app_pref_set_i32("radio", "rad1x", 1) && !nvs_find("rad1x"));
    CHECK(aos_hal_app_pref_set_i32("camaras", "cam_mode", 2) && !nvs_find("cam_mode"));
    CHECK(aos_hal_app_pref_set_i32("radio", "radar", 1) && !nvs_find("radar"));

    puts("5. two apps, two files: the same key does not mix");
    CHECK(aos_hal_app_pref_set_i32("tetris", "best", 10));
    CHECK(aos_hal_app_pref_set_i32("gemas", "best", 20));
    CHECK(aos_hal_app_pref_get_i32("tetris", "best", &v) && v == 10);
    CHECK(aos_hal_app_pref_get_i32("gemas", "best", &v) && v == 20);

    puts("6. it all comes back after the card goes and returns (from the files)");
    aos_app_prefs_forget();
    CHECK(aos_hal_app_pref_get_i32("monsterhop", "mh_best", &v) && v == 5000);
    CHECK(aos_hal_app_pref_get_str("monsterhop", "mh_name", s, sizeof(s)) &&
          strcmp(s, "Charlie\tthe\\best\n") == 0);
    CHECK(aos_hal_app_pref_get_i32("tetris", "best", &v) && v == 10);

    puts("7. more apps than the cache holds: the oldest is read again from its file");
    const char *apps[] = { "a1", "a2", "a3", "a4", "a5", "a6" };
    for (int i = 0; i < 6; i++) {
        CHECK(aos_hal_app_pref_set_i32(apps[i], "n", i));
    }
    for (int i = 0; i < 6; i++) {
        CHECK(aos_hal_app_pref_get_i32(apps[i], "n", &v) && v == i);
    }

    puts("8. erase: from the file and from the NVS, so it does not come back");
    aos_hal_pref_set_i32("mh_old", 1);          /* never read, still in the NVS */
    CHECK(aos_hal_app_pref_erase("monsterhop", "mh_old"));
    CHECK(nvs_find("mh_old") == NULL);
    CHECK(!aos_hal_app_pref_get_i32("monsterhop", "mh_old", &v));
    CHECK(aos_hal_app_pref_erase("monsterhop", "mh_lvl"));
    CHECK(!aos_hal_app_pref_get_i32("monsterhop", "mh_lvl", &v));
    CHECK(!file_has("monsterhop", "i\tmh_lvl\t7"));

    puts("9. types: an int is not a string and the other way round");
    CHECK(!aos_hal_app_pref_get_str("monsterhop", "mh_best", s, sizeof(s)));
    CHECK(!aos_hal_app_pref_get_i32("monsterhop", "mh_name", &v));
    CHECK(aos_hal_app_pref_set_str("monsterhop", "mh_best", "x"));
    CHECK(aos_hal_app_pref_get_str("monsterhop", "mh_best", s, sizeof(s)) && strcmp(s, "x") == 0);
    CHECK(aos_hal_app_pref_set_i32("monsterhop", "mh_best", 5000));

    puts("10. a buffer too short fails, as the NVS does");
    CHECK(!aos_hal_app_pref_get_str("monsterhop", "mh_name", s, 5));

    puts("11. no card: everything is the NVS, as before");
    s_card = NULL;
    reset_counts();
    CHECK(aos_hal_app_pref_set_i32("monsterhop", "nocard", 9));
    CHECK(s_nvs_writes == 1 && nvs_find("nocard") && nvs_find("nocard")->v == 9);
    CHECK(aos_hal_app_pref_get_i32("monsterhop", "nocard", &v) && v == 9);
    s_card = s_root;
    /* and when it comes back, that key moves on its first read */
    CHECK(aos_hal_app_pref_get_i32("monsterhop", "nocard", &v) && v == 9);
    CHECK(nvs_find("nocard") == NULL);

    puts("12. a name that cannot be a file goes to the NVS");
    reset_counts();
    CHECK(aos_hal_app_pref_set_i32("../etc", "k", 1));
    CHECK(aos_hal_app_pref_set_i32("a.b", "k2", 1));
    CHECK(aos_hal_app_pref_set_i32("", "k3", 1));
    CHECK(aos_hal_app_pref_set_i32(NULL, "k4", 1));
    CHECK(s_nvs_writes == 4);
    CHECK(!exists("etc.prefs") && !exists("data/a.b.prefs"));

    puts("13. a cut between removing the old file and the rename: the .p is read");
    {
        char a[400], b[400];
        snprintf(a, sizeof(a), "%s/data/monsterhop.prefs", s_root);
        snprintf(b, sizeof(b), "%s/data/monsterhop.prefs.p", s_root);
        CHECK(rename(a, b) == 0);
        aos_app_prefs_forget();
        CHECK(aos_hal_app_pref_get_i32("monsterhop", "mh_best", &v) && v == 5000);
        /* the next write leaves the file where it belongs */
        CHECK(aos_hal_app_pref_set_i32("monsterhop", "mh_best", 5001));
        CHECK(exists("data/monsterhop.prefs") && !exists("data/monsterhop.prefs.p"));
    }

    puts("14. the card cannot be written: false, and the NVS keeps what it had");
    {
        aos_hal_pref_set_i32("ro_key", 77);
        char d[400];
        snprintf(d, sizeof(d), "%s/data", s_root);
        chmod(d, 0555);
        aos_app_prefs_forget();
        CHECK(!aos_hal_app_pref_set_i32("rocard", "x", 1));
        CHECK(aos_hal_app_pref_get_i32("rocard", "ro_key", &v) && v == 77);
        CHECK(nvs_find("ro_key") != NULL);  /* not moved: the file could not take it */
        chmod(d, 0777);
        CHECK(aos_hal_app_pref_get_i32("rocard", "ro_key", &v) && v == 77);
        CHECK(aos_app_prefs_flush());       /* the board's timer, the next time */
        CHECK(nvs_find("ro_key") == NULL);  /* now it could */
        CHECK(file_has("rocard", "i\tro_key\t77") && file_has("rocard", "i\tx\t1"));
    }

    puts("15. a string as long as the format allows, and one longer");
    {
        char big[600];
        memset(big, 'z', 511);
        big[511] = 0;
        CHECK(aos_hal_app_pref_set_str("monsterhop", "big", big));
        aos_app_prefs_forget();
        char back[600];
        CHECK(aos_hal_app_pref_get_str("monsterhop", "big", back, sizeof(back)) &&
              strcmp(back, big) == 0);
        memset(big, 'z', 520);
        big[520] = 0;
        CHECK(!aos_hal_app_pref_set_str("monsterhop", "big2", big));
    }

    puts("16. deferred, as on the board: memory first, one write, then the NVS forgets");
    {
        aos_app_prefs_defer = true;
        for (int i = 0; i < 40; i++) {
            char k[16];
            snprintf(k, sizeof(k), "dk%d", i);
            aos_hal_pref_set_i32(k, 1000 + i);
        }
        int32_t sum = 0;
        for (int i = 0; i < 40; i++) {
            char k[16];
            snprintf(k, sizeof(k), "dk%d", i);
            CHECK(aos_hal_app_pref_get_i32("deferida", k, &v) && v == 1000 + i);
            sum += v;
        }
        CHECK(!exists("data/deferida.prefs"));          /* nothing written yet */
        CHECK(nvs_find("dk0") && nvs_find("dk39"));     /* and the NVS keeps them */
        CHECK(aos_hal_app_pref_set_i32("deferida", "best", 9));
        CHECK(!exists("data/deferida.prefs"));
        /* a key erased while pending: gone from both, and not erased twice */
        CHECK(aos_hal_app_pref_erase("deferida", "dk5"));
        CHECK(nvs_find("dk5") == NULL);
        CHECK(aos_app_prefs_flush());
        CHECK(exists("data/deferida.prefs"));
        CHECK(nvs_find("dk0") == NULL && nvs_find("dk39") == NULL);
        CHECK(file_has("deferida", "i\tdk39\t1039") && file_has("deferida", "i\tbest\t9"));
        CHECK(!file_has("deferida", "i\tdk5\t1005"));
        /* forget() writes what is pending before it lets go */
        CHECK(aos_hal_app_pref_set_i32("deferida", "best", 10));
        aos_app_prefs_forget();
        CHECK(file_has("deferida", "i\tbest\t10"));
        /* a crash before the write: the NVS still has the record, moved again later */
        aos_hal_pref_set_i32("dz", 5);
        CHECK(aos_hal_app_pref_get_i32("deferida", "dz", &v) && v == 5);
        aos_app_prefs_crash();
        CHECK(nvs_find("dz") != NULL);
        CHECK(aos_hal_app_pref_get_i32("deferida", "dz", &v) && v == 5);
        CHECK(aos_app_prefs_flush() && nvs_find("dz") == NULL);
        aos_app_prefs_defer = false;
        (void)sum;
    }

    puts("17. the backup walks every app's file, pending writes included");
    {
        aos_app_prefs_defer = true;
        CHECK(aos_hal_app_pref_set_i32("deferida", "best", 11));   /* still in memory */
        bv_t bv = { 0 };
        int n = aos_hal_app_pref_foreach(backup_visit, &bv);
        CHECK(n == bv.n && n > 40);
        CHECK(bv.deferida_best == 11);
        CHECK(bv.mh_name_ok);
        CHECK(bv.apps_switches == bv.apps);   /* each app's keys together */
        s_card = NULL;
        CHECK(aos_hal_app_pref_foreach(backup_visit, &bv) == 0);
        s_card = s_root;
        aos_app_prefs_defer = false;
    }

    printf("\n%d checks, %d failed\n", s_checks, s_fails);
    char cmd[300];
    snprintf(cmd, sizeof(cmd), "rm -rf %s", s_root);
    system(cmd);
    return s_fails ? 1 : 0;
}
