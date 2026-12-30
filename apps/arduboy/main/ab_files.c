/*
 * AmoledOS - Arduboy: the games on the card.
 *
 *   <card>/arduboy/
 *       *.hex, *.arduboy       the games, here or one folder down (a folder
 *                              per game, as the collections come)
 *       saves/<game>.eep       its EEPROM (1 KB, as the Arduboy's)
 *       saves/<game>.fxs       its save area in the FX flash
 *       states/<game>.st0      where it was left, written on the way out
 *       states/<game>.st1      the menu's quick save
 *
 * An .arduboy package is a zip with an info.json (the binaries, with their
 * FX data and save) beside the .hex and its pictures. From P4OS's Arduboy;
 * the pictures and the packages' titles are not read here: the list is the
 * files' names, so it opens at once.
 */
#include "ab_app.h"

#include "aos_hal.h"
#include "aos_i18n.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#ifndef AOS_SIM
#include "esp_heap_caps.h"
#endif

#define ZENTS       32                  /* a package's files, at most             */
#define FX_MAX      (16u * 1024 * 1024) /* the chip                               */
#define IO_BLOCK    (32 * 1024)

void *ab_psram(size_t n)
{
#ifndef AOS_SIM
    return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return malloc(n);
#endif
}

/* ---- small things -------------------------------------------------------- */

static bool ends_with(const char *s, const char *ext)
{
    size_t n = strlen(s), e = strlen(ext);
    return n > e && !strcasecmp(s + n - e, ext);
}

static const char *base_of(const char *path)
{
    const char *b = strrchr(path, '/');
    return b ? b + 1 : path;
}

/* "Ardu-Racer.hex" -> "Ardu-Racer" */
static void bare(const char *name, char *out, size_t n)
{
    size_t l = strlen(name);
    if (l >= n) l = n - 1;
    memcpy(out, name, l);
    out[l] = '\0';
    char *dot = strrchr(out, '.');
    if (dot && dot != out) *dot = '\0';
}

static long file_size(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode) ? (long)st.st_size : -1;
}

static bool read_into(const char *path, uint8_t *to, size_t n)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    size_t at = 0;
    while (at < n) {
        size_t k = n - at < IO_BLOCK ? n - at : IO_BLOCK;
        if (fread(to + at, 1, k, f) != k) break;
        at += k;
    }
    fclose(f);
    return at == n;
}

uint8_t *ab_file_read(const char *path, size_t *n)
{
    long l = file_size(path);
    if (l < 0 || (size_t)l > FX_MAX) return NULL;
    uint8_t *p = ab_psram((size_t)l + 1);
    if (p && !read_into(path, p, (size_t)l)) {
        free(p);
        p = NULL;
    }
    if (p) {
        p[l] = 0;
        *n = (size_t)l;
    }
    return p;
}

bool ab_file_write(const char *path, const void *p, size_t n)
{
    char tmp[AB_PATH_MAX + 8];
    snprintf(tmp, sizeof tmp, "%.300s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return false;
    bool ok = fwrite(p, 1, n, f) == n;
    if (fclose(f) != 0) ok = false;
    if (ok) {
        remove(path);                       /* FAT's rename does not replace */
        ok = rename(tmp, path) == 0;
    }
    if (!ok) remove(tmp);
    return ok;
}

/* ---------------------------------------------------------------------------
 * info.json: a few strings, found by their depth (1 the package's own
 * fields, 3 those of the binaries' objects). Not a JSON parser: enough to
 * pick strings out of a well-formed file.
 * ------------------------------------------------------------------------ */

static const char *json_string(const char *p, char *out, size_t n)
{
    /* p at the opening quote */
    size_t j = 0;
    p++;
    while (*p && *p != '"') {
        char c = *p++;
        if (c == '\\' && *p) {
            c = *p++;
            if (c == 'n') c = ' ';
            else if (c == 't') c = ' ';
            else if (c == 'u') {
                /* \uXXXX: kept only when ASCII */
                unsigned v = 0;
                for (int i = 0; i < 4 && *p; i++, p++) {
                    char h = *p;
                    v = v * 16 + (unsigned)(h >= '0' && h <= '9' ? h - '0' : (h | 32) - 'a' + 10);
                }
                c = v < 128 ? (char)v : '?';
            }
        }
        if (j + 1 < n) out[j++] = c;
    }
    out[j] = 0;
    return *p ? p + 1 : p;
}

/* The first string value of 'key' at depth 'want' (1: the top object; 3: an
 * object inside the top object's array), inside the array named 'within'
 * when given. */
static bool json_get(const char *js, const char *key, int want, const char *within, char *out, size_t n)
{
    int depth = 0;
    bool inside = within == NULL;
    int within_depth = -1;
    const char *p = js;
    char tok[64];
    while (*p) {
        char c = *p;
        if (c == '"') {
            const char *after = json_string(p, tok, sizeof tok);
            const char *q = after;
            while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') q++;
            if (*q == ':') {
                q++;
                while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') q++;
                if (within && depth == 1 && !strcmp(tok, within)) {
                    inside = true;
                    within_depth = 1;
                }
                if (inside && depth == want && !strcmp(tok, key) && *q == '"') {
                    json_string(q, out, n);
                    return true;
                }
                p = q;
                continue;
            }
            p = after;
            continue;
        }
        if (c == '{' || c == '[') depth++;
        else if (c == '}' || c == ']') {
            depth--;
            if (within && inside && within_depth >= 0 && depth <= within_depth) inside = false;
        }
        p++;
    }
    return false;
}

/* ---- the list ------------------------------------------------------------- */

static bool game_file(const char *name, bool *pkg)
{
    *pkg = ends_with(name, ".arduboy");
    return *pkg || ends_with(name, ".hex");
}

static int scan_dir(const char *root, const char *sub, ab_game_t *out, int n, int max)
{
    char dir[AB_PATH_MAX];
    snprintf(dir, sizeof dir, "%.120s%s%.150s", root, sub ? "/" : "", sub ? sub : "");
    DIR *d = opendir(dir);
    if (!d) return n;
    int first = n;
    struct dirent *e;
    while (n < max && (e = readdir(d)) != NULL) {
        bool pkg;
        if (e->d_name[0] == '.' || !game_file(e->d_name, &pkg)) continue;
        ab_game_t *g = &out[n];
        int l = snprintf(g->rel, sizeof g->rel, "%s%s%s", sub ? sub : "", sub ? "/" : "", e->d_name);
        if (l < 0 || l >= (int)sizeof g->rel) continue;         /* the paths would not fit */
        n++;
        g->pkg = pkg;
        bare(e->d_name, g->title, sizeof g->title);
    }
    closedir(d);
    /* a folder with one game: the folder's name is the game's */
    if (sub && n == first + 1) snprintf(out[first].title, sizeof out[first].title, "%.63s", sub);
    return n;
}

static int cmp_games(const void *a, const void *b)
{
    return strcasecmp(((const ab_game_t *)a)->title, ((const ab_game_t *)b)->title);
}

int ab_scan(const char *root, ab_game_t *out, int max)
{
    int n = scan_dir(root, NULL, out, 0, max);
    DIR *d = opendir(root);
    struct dirent *e;
    while (d && n < max && (e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.' || strlen(e->d_name) > AB_REL_MAX / 2) continue;
        if (!strcmp(e->d_name, "saves") || !strcmp(e->d_name, "states")) continue;
#ifdef DT_DIR
        if (e->d_type != DT_UNKNOWN) {
            if (e->d_type != DT_DIR) continue;
        } else
#endif
        {
            char p[AB_PATH_MAX];
            struct stat st;
            snprintf(p, sizeof p, "%.120s/%.150s", root, e->d_name);
            if (stat(p, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
        }
        n = scan_dir(root, e->d_name, out, n, max);
    }
    if (d) closedir(d);
    qsort(out, (size_t)n, sizeof out[0], cmp_games);
    return n;
}

/* The name of a game's own files: its path without the extension, with
 * what is not a letter, a digit, '-' or '_' made '_'. Two games whose names
 * come out equal (or longer than fits) are told apart by a sum of the path. */
void ab_game_path(const char *root, const ab_game_t *g, const char *sub, const char *ext, char *out, size_t n)
{
    char key[AB_KEY_MAX];
    size_t j = 0;
    bool plain = true;
    const char *dot = strrchr(g->rel, '.');
    uint32_t h = 2166136261u;
    for (const char *p = g->rel; *p && p < dot; p++) {
        char c = *p;
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
        h = (h ^ (uint8_t)c) * 16777619u;
        if (j + 10 >= sizeof key) { plain = false; continue; }
        if (!ok && c != ' ' && c != '/') plain = false;
        key[j++] = ok ? c : '_';
    }
    if (!plain) j += (size_t)snprintf(key + j, sizeof key - j, "-%08x", (unsigned)h);
    key[j] = '\0';
    snprintf(out, n, "%.120s/%s/%s%s", root, sub, key, ext);
}

/* ---- a game's files --------------------------------------------------------- */

/* The FX data and the save as the chip holds them: the data padded to a
 * page, the save to a sector. */
static bool fx_alloc(ab_image_t *im, size_t dlen, size_t slen, const char **err)
{
    size_t dpad = (dlen + 255) & ~(size_t)255, spad = (slen + 4095) & ~(size_t)4095;
    if (dpad + spad > FX_MAX) {
        *err = N_("Los datos del juego no entran en la memoria");
        return false;
    }
    im->fx = ab_psram(dpad + spad);
    if (!im->fx) {
        *err = N_("Los datos del juego no entran en la memoria");
        return false;
    }
    memset(im->fx, 0xFF, dpad + spad);
    im->fx_len = (uint32_t)(dpad + spad);
    im->fx_save_off = (uint32_t)dpad;
    return true;
}

/* A .hex, and beside it its FX data and save: <name>.bin, <name>-data.bin or
 * fxdata.bin, and <name>-save.bin or fxsave.bin. */
static bool load_loose(const char *path, ab_image_t *im, const char **err)
{
    im->hex = (char *)ab_file_read(path, &im->hex_len);
    if (!im->hex) return false;
    char dir[AB_PATH_MAX], base[AB_REL_MAX], p[2][AB_PATH_MAX];
    snprintf(dir, sizeof dir, "%.300s", path);
    char *slash = strrchr(dir, '/');
    bare(slash ? slash + 1 : dir, base, sizeof base);
    if (slash) *slash = '\0';
    static const char *const NAMES[2][3] = { { "%.150s/%.150s.bin", "%.150s/%.150s-data.bin", "%.150s/%.0sfxdata.bin" },
                                             { "%.150s/%.150s-save.bin", "%.150s/%.0sfxsave.bin", NULL } };
    long len[2] = { -1, -1 };
    for (int k = 0; k < 2; k++)
        for (int i = 0; i < 3 && NAMES[k][i] && len[k] < 0; i++) {
            snprintf(p[k], sizeof p[k], NAMES[k][i], dir, base);
            len[k] = file_size(p[k]);
        }
    if (len[0] <= 0 && len[1] <= 0) return true;
    if (!fx_alloc(im, len[0] > 0 ? (size_t)len[0] : 0, len[1] > 0 ? (size_t)len[1] : 0, err)) return false;
    return (len[0] <= 0 || read_into(p[0], im->fx, (size_t)len[0])) &&
           (len[1] <= 0 || read_into(p[1], im->fx + im->fx_save_off, (size_t)len[1]));
}

static bool load_package(const char *path, ab_image_t *im, const char **err)
{
    ab_zent_t *z = ab_psram(ZENTS * sizeof *z);
    char *names = ab_psram(3 * 128);
    bool ok = false;
    if (!z || !names) goto done;
    int n = ab_zip_list(path, z, ZENTS);
    char *hname = names, *dname = names + 128, *sname = names + 256;
    hname[0] = dname[0] = sname[0] = '\0';
    for (int i = 0; i < n; i++) {
        if (strcasecmp(base_of(z[i].name), "info.json") || z[i].usize > 64 * 1024) continue;
        char *js = ab_psram(z[i].usize + 1);
        if (js && ab_zip_read(path, &z[i], (uint8_t *)js)) {
            js[z[i].usize] = '\0';
            json_get(js, "filename", 3, "binaries", hname, 128);
            json_get(js, "flashdata", 3, "binaries", dname, 128);
            json_get(js, "flashsave", 3, "binaries", sname, 128);
        }
        free(js);
        break;
    }
    const ab_zent_t *h = NULL, *d = NULL, *s = NULL;
    for (int i = 0; i < n; i++) {
        const char *b = base_of(z[i].name);
        if (!h && (hname[0] ? !strcasecmp(b, base_of(hname)) : ends_with(b, ".hex"))) h = &z[i];
        else if (!d && dname[0] && !strcasecmp(b, base_of(dname))) d = &z[i];
        else if (!s && sname[0] && !strcasecmp(b, base_of(sname))) s = &z[i];
    }
    if (!h || h->usize > 1024 * 1024) goto done;
    im->hex = ab_psram(h->usize + 1);
    if (!im->hex || !ab_zip_read(path, h, (uint8_t *)im->hex)) goto done;
    im->hex[h->usize] = '\0';
    im->hex_len = h->usize;
    if (d || s) {
        if (!fx_alloc(im, d ? d->usize : 0, s ? s->usize : 0, err)) goto done;
        if (d && !ab_zip_read(path, d, im->fx)) goto done;
        if (s && !ab_zip_read(path, s, im->fx + im->fx_save_off)) goto done;
    }
    ok = true;
done:
    free(z);
    free(names);
    return ok;
}

bool ab_image_load(const char *path, bool pkg, const char *fxs, ab_image_t *im, const char **err)
{
    memset(im, 0, sizeof *im);
    *err = N_("No se pudo leer el juego");
    if (!(pkg ? load_package(path, im, err) : load_loose(path, im, err))) {
        ab_image_free(im);
        return false;
    }
    /* what the game wrote last time, over the save it came with */
    if (im->fx && im->fx_len > im->fx_save_off) {
        size_t n = 0;
        uint8_t *old = ab_file_read(fxs, &n);
        if (old && n == im->fx_len - im->fx_save_off) memcpy(im->fx + im->fx_save_off, old, n);
        free(old);
    }
    return true;
}

void ab_image_free(ab_image_t *im)
{
    free(im->hex);
    free(im->fx);
    memset(im, 0, sizeof *im);
}
