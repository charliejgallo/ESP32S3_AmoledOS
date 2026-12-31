/* The index of installed faces: what a boot opens after each kind of change. */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define AOS_MAX_WATCHFACES 64
#undef snprintf
#define snprintf(b, n, ...) test_snprintf(b, n, __VA_ARGS__)
/* the paths of the Mac are longer than the watch's 48 bytes */
static char s_path[512];
static int test_snprintf(char *b, size_t n, const char *fmt, ...);

typedef struct { char id[24]; const char *name; } aos_watchface_t;
static int s_opened;
static void vTaskDelay(int t) { (void)t; }
static void *face_open(const char *path, aos_watchface_t *out);
static void face_close(void *h) { (void)h; }
static int test_stat(const char *path, struct stat *st);
#define stat(p, s) test_stat(p, s)

#include "idx.inc"
#undef stat
#undef snprintf
#include <stdarg.h>

static int test_snprintf(char *b, size_t n, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    char big[512];
    int r = vsnprintf(big, sizeof(big), fmt, ap);
    va_end(ap);
    if (strncmp(big, AOS_FACES_DIR, strlen(AOS_FACES_DIR)) == 0) {
        strcpy(s_path, big);
    }
    strncpy(b, big, n - 1);
    b[n - 1] = '\0';
    return r;
}

static int test_stat(const char *path, struct stat *st)
{
    (void)path;
    return (stat)(s_path, st);
}

/* a face of the test holds its own name */
static void *face_open(const char *path, aos_watchface_t *out)
{
    (void)path;
    static char name[32];
    FILE *f = fopen(s_path, "r");
    if (!f) return NULL;
    s_opened++;
    if (!fgets(name, sizeof(name), f)) name[0] = '\0';
    fclose(f);
    if (!name[0]) return NULL;                  /* a broken one */
    (snprintf)(out->id, sizeof(out->id), "face.%s", name);
    out->name = name;
    return out;
}

static int s_bad;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); s_bad++; } } while (0)

static void put(const char *file, const char *text)
{
    char p[512];
    (snprintf)(p, sizeof(p), "%s/%s", AOS_FACES_DIR, file);
    FILE *f = fopen(p, "w");
    fputs(text, f);
    fclose(f);
}

static void del(const char *file)
{
    char p[512];
    (snprintf)(p, sizeof(p), "%s/%s", AOS_FACES_DIR, file);
    unlink(p);
}

/* what aos_dynapp_faces_init() does with the index; -1: it has to be rebuilt */
static int boot(void)
{
    s_opened = 0;
    memset(s_frec, 0, FACE_RECS * sizeof(*s_frec));
    s_nfrec = 0;
    if (!idx_load()) return -1;
    int changed = idx_refresh();
    if (changed) idx_save();
    return changed;
}

int main(void)
{
    s_frec = calloc(FACE_RECS, sizeof(*s_frec));

    aos_dynapp_faces_changed("face_a.so");      /* no index: none is born */
    CHECK(access(FACES_IDX, F_OK) != 0);
    CHECK(boot() == -1);

    for (int i = 0; i < 46; i++) {
        char file[24], text[24];
        (snprintf)(file, sizeof(file), "face_n%d.so", i);
        (snprintf)(text, sizeof(text), "n%d", i);
        put(file, text);
        face_rec_t *r = rec_add(file);
        r->size = (uint32_t)strlen(text);
        rec_describe(r);
    }
    idx_save();
    CHECK(boot() == 0 && s_nfrec == 46 && s_opened == 0);

    /* one updated: that one is opened, the rest is as it was */
    put("face_n7.so", "seven");
    aos_dynapp_faces_changed("face_n7.so");
    CHECK(boot() == 1 && s_nfrec == 46 && s_opened == 1);
    CHECK(strcmp(rec_find("face_n7.so")->id, "face.seven") == 0 && rec_find("face_n7.so")->size == 5);
    CHECK(strcmp(rec_find("face_n8.so")->id, "face.n8") == 0);
    CHECK(boot() == 0 && s_opened == 0 && strcmp(rec_find("face_n7.so")->id, "face.seven") == 0);

    /* added, with its page; the same one twice; one deleted; settings do not count */
    put("face_new.so", "new");
    put("face_new.html", "<p>");
    aos_dynapp_faces_changed("face_new.so");
    aos_dynapp_faces_changed("face_new.html");
    aos_dynapp_faces_changed("face_new.so");
    del("face_n0.so");
    aos_dynapp_faces_changed("face_n0.so");
    del("face_n45.so");
    aos_dynapp_faces_changed("face_n45.so");
    aos_dynapp_faces_changed("face_casa.cfg");
    aos_dynapp_faces_changed("other.so");
    aos_dynapp_faces_changed(NULL);
    CHECK(boot() == 4 && s_nfrec == 46 && s_opened == 1);
    CHECK(!rec_find("face_n0.so") && !rec_find("face_n45.so"));
    CHECK(rec_find("face_new.so") && rec_find("face_new.html") && !rec_find("face_new.html")->id[0]);
    CHECK(boot() == 0 && s_nfrec == 46);

    /* added and deleted before the boot; a broken one */
    put("face_x.so", "x");
    aos_dynapp_faces_changed("face_x.so");
    del("face_x.so");
    aos_dynapp_faces_changed("face_x.so");
    put("face_bad.so", "");
    aos_dynapp_faces_changed("face_bad.so");
    CHECK(boot() == 2 && s_nfrec == 47 && !rec_find("face_x.so") && !rec_find("face_bad.so")->id[0]);

    /* a power cut while the index was written */
    struct stat st;
    (stat)(FACES_IDX, &st);
    CHECK(truncate(FACES_IDX, st.st_size / 2) == 0);
    CHECK(boot() == -1 && s_nfrec == 0);

    /* the index of v0.27.1, with no count, and a change noted on it */
    FILE *f = fopen(FACES_IDX, "w");
    fputs("aosfaces 1\nface_n1.so\t2\t0\tface.n1\tn1\nface_new.html\t3\t0\t-\t-\n", f);
    fclose(f);
    CHECK(boot() == 0 && s_nfrec == 2);
    put("face_n1.so", "one");
    aos_dynapp_faces_changed("face_n1.so");
    CHECK(boot() == 1 && s_nfrec == 2 && strcmp(rec_find("face_n1.so")->id, "face.one") == 0);

    printf(s_bad ? "%d checks failed\n" : "faces index: all checks passed\n", s_bad);
    return s_bad != 0;
}
