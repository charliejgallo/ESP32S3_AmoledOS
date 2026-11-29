/*
 * AmoledOS - Foto, a watchface: a photo from the card behind the time.
 *
 * The photo comes from a folder of the card (photos/esfera unless its page
 * chose another; the photos folder if that one is empty), cropped to fill
 * the 368x448 screen. The time and the date go over it, at the top, the
 * middle or the bottom, with a dark halo round the digits and, unless the
 * page says otherwise, a veil: the photo darkened in a soft band behind
 * them, so they read over snow as well as over a night sky.
 *
 * It changes photo every hour, every day, every time the wrist is raised, or
 * only with a tap (a tap changes it in all of those), or never: then it
 * keeps the one chosen on its page, and a tap does nothing. Its page (/face_foto) chooses
 * all that, and uploads photos that the browser has already cut to 368x448.
 *
 * Decoding, with what the firmware lends a module (no code of its own):
 *   - JPEG: esp_new_jpeg (jpeg_dec_*), the decoder Radio's covers use. A
 *     big photo is decoded at 1/2, 1/4 or 1/8 by the decoder itself, so a
 *     camera's 12 MP fits; a photo from the page is decoded 1:1.
 *   - PNG and BMP, and any JPEG the first one refuses (progressive): LVGL's
 *     decoders (LODEPNG, BMP, TJPGD), drawn once into a canvas of the
 *     photo's own size, as the Fotos app does.
 * Then a box filter crops and shrinks it into 'photo' (RGB565, PSRAM).
 *
 * Drawing: nothing moves, so there is no frame(). 'big' (the canvas) is
 * 'photo' darkened by the veil, with the text masks of face_common.h over
 * it; a new photo redraws all of it, a new minute only the rows of the text.
 *
 * Dimmed: the time in grey on black, and, if the page asks for it, the
 * photo at AOD_DIM of its brightness behind (see AOD_DIM).
 *
 * Its settings are face_foto.cfg beside the face (key=value lines, written
 * by its page); the photo on the screen and when it was chosen are
 * preferences, so mounting the face again (every app that closes) shows the
 * same photo.
 */
#include "lvgl.h"
#include "aos_watchface.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "aos_hal.h"
#include "../../common/face_common.h"

#if __has_include("esp_jpeg_dec.h")
#include "esp_jpeg_dec.h"
#define FOTO_JPEG 1
#endif

/* lent by the firmware, its header is not among lvgl.h's (as in Clima) */
extern void lv_image_cache_drop(const void *src);

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define FACE_ID     "face.foto"
#define CFG_FILE    "face_foto.cfg"
#define DEF_FOLDER  "photos/esfera"
#define MAX_PHOTOS  200
#define NAME_LEN    64
#define NMASK       4

/* The biggest file read whole for the JPEG decoder, and the biggest photo
 * decoded before the crop (the Fotos app's ceiling). */
#define MAX_FILE    (3u * 1024u * 1024u)
#define MAX_DECODED (2u * 1024u * 1024u)

/* Dimmed with the photo (the page's "atenuada=foto"; the default is the
 * time alone): its colours at this much of their value (of 255), under the
 * panel's own AOD brightness (10 % by default). Measured in the simulator
 * as the mean light of the screen (linear, 0..1; docs/FACES.md),
 * four photos: lit 0.10-0.15; dimmed with the time alone 0.009 (the Digital
 * face dimmed: 0.008); with the photo at 24 0.010, at 40 0.011, at 64
 * 0.014-0.016. At 40 the photo adds a quarter to what the time costs and
 * can still be made out; at 64 it is two thirds more. */
#define AOD_DIM     40

enum { POS_TOP, POS_MIDDLE, POS_BOTTOM };
enum { CH_TAP, CH_HOUR, CH_DAY, CH_WRIST, CH_NEVER };

typedef struct {
    char folder[96];        /* relative to the card's root */
    int  pos;
    int  change;
    bool random;
    bool veil;
    bool aod_photo;
    bool date;
    char show[NAME_LEN + 24];   /* "name|stamp" from the page: show this one now */
} cfg_t;

typedef struct {
    lv_obj_t  *root;
    lv_obj_t  *canvas;
    uint16_t  *photo;       /* FC_W x FC_H, the photo cropped: never touched again */
    uint16_t  *big;         /* FC_W x FC_H, the canvas: photo + veil + text */
    uint8_t    shade[FC_H]; /* the veil, per row: 255 = the photo as it is */
    fc_mask_t  mask[NMASK]; /* the time, the date, a message in two lines */
    char       last[NMASK][64];
    bool       have_photo;
    bool       aod;
    bool       changed_dim; /* a photo was chosen as the screen dimmed */
    cfg_t      cfg;
    char       dir[160];    /* the folder in use, full path */
    char     (*names)[NAME_LEN];
    int        count;
    int        cur;
    uint32_t   seed;
    uint32_t   cfg_ms;
    int32_t    per;         /* the hour or day the photo was chosen in, -1 none */
    uint32_t   aod_dim;     /* AOD_DIM, or FOTO_AOD_DIM's in the simulator */
    int16_t    xs[FC_W + 1];
    int16_t    ys[FC_H + 1];
} foto_t;

/* -------------------------------------------------------------------------- */
/* Settings                                                                   */
/* -------------------------------------------------------------------------- */

static void cfg_path(char *out, size_t n)
{
    for (int i = 0; i < aos_watchface_count(); i++) {
        const aos_watchface_t *f = aos_watchface_at(i);
        const char *path = aos_watchface_path(i);
        if (f && path && strcmp(f->id, FACE_ID) == 0) {
            const char *slash = strrchr(path, '/');
            snprintf(out, n, "%.*s/" CFG_FILE, (int)(slash - path), path);
            return;
        }
    }
    snprintf(out, n, "%s/" CFG_FILE, aos_hal_path_data());
}

static void cfg_defaults(cfg_t *c)
{
    memset(c, 0, sizeof(*c));
    snprintf(c->folder, sizeof(c->folder), "%s", DEF_FOLDER);
    c->pos = POS_BOTTOM;
    c->change = CH_HOUR;
    c->random = true;
    c->veil = true;
    c->aod_photo = false;
    c->date = true;
}

static void cfg_load(cfg_t *c)
{
    cfg_defaults(c);
    char path[128];
    cfg_path(path, sizeof(path));
    FILE *f = fopen(path, "r");
    if (!f) {
        return;
    }
    char txt[512];
    size_t got = fread(txt, 1, sizeof(txt) - 1, f);
    fclose(f);
    txt[got] = '\0';
    char *line = txt;
    while (line && *line) {
        char *next = strchr(line, '\n');
        if (next) {
            *next++ = '\0';
        }
        size_t n = strlen(line);
        if (n && line[n - 1] == '\r') {
            line[--n] = '\0';
        }
        char *eq = strchr(line, '=');
        if (eq) {
            *eq = '\0';
            const char *k = line, *v = eq + 1;
            if (strcmp(k, "carpeta") == 0) {
                /* a path of the card: no way out of it */
                if (!strstr(v, "..")) {
                    while (*v == '/') {
                        v++;
                    }
                    snprintf(c->folder, sizeof(c->folder), "%s", v);
                }
            } else if (strcmp(k, "lugar") == 0) {
                c->pos = strcmp(v, "arriba") == 0 ? POS_TOP
                       : strcmp(v, "centro") == 0 ? POS_MIDDLE : POS_BOTTOM;
            } else if (strcmp(k, "cambio") == 0) {
                c->change = strcmp(v, "toque") == 0 ? CH_TAP
                          : strcmp(v, "nunca") == 0 ? CH_NEVER
                          : strcmp(v, "dia") == 0 ? CH_DAY
                          : strcmp(v, "muneca") == 0 ? CH_WRIST : CH_HOUR;
            } else if (strcmp(k, "orden") == 0) {
                c->random = strcmp(v, "nombre") != 0;
            } else if (strcmp(k, "legible") == 0) {
                c->veil = strcmp(v, "sombra") != 0;
            } else if (strcmp(k, "atenuada") == 0) {
                c->aod_photo = strcmp(v, "foto") == 0;
            } else if (strcmp(k, "fecha") == 0) {
                c->date = atoi(v) != 0;
            } else if (strcmp(k, "ver") == 0) {
                snprintf(c->show, sizeof(c->show), "%s", v);
            }
        }
        line = next;
    }
}

/* Which hour or day it is, as one number: a new one means a new photo. */
static int32_t period_of(const struct tm *t, int change)
{
    int32_t day = (int32_t)t->tm_year * 400 + t->tm_yday;
    return change == CH_DAY ? day : day * 24 + t->tm_hour;
}

static int32_t period_now(int change)
{
    struct tm t;
    aos_hal_time_now(&t);
    return period_of(&t, change);
}

/* -------------------------------------------------------------------------- */
/* The folder                                                                 */
/* -------------------------------------------------------------------------- */

static bool is_image(const char *name)
{
    const char *dot = strrchr(name, '.');
    return dot && name[0] != '.' &&
           (strcasecmp(dot, ".jpg") == 0 || strcasecmp(dot, ".jpeg") == 0 ||
            strcasecmp(dot, ".png") == 0 || strcasecmp(dot, ".bmp") == 0);
}

static int cmp_name(const void *a, const void *b)
{
    return strcasecmp((const char *)a, (const char *)b);
}

static int scan_dir(foto_t *p, const char *dir)
{
    p->count = 0;
    DIR *d = opendir(dir);
    if (!d) {
        return 0;
    }
    struct dirent *e;
    while ((e = readdir(d)) != NULL && p->count < MAX_PHOTOS) {
        size_t n = strlen(e->d_name);
        if (is_image(e->d_name) && n < NAME_LEN) {
            memcpy(p->names[p->count++], e->d_name, n + 1);
        }
    }
    closedir(d);
    qsort(p->names, (size_t)p->count, NAME_LEN, cmp_name);
    snprintf(p->dir, sizeof(p->dir), "%s", dir);
    return p->count;
}

/* The chosen folder, or the photos folder if that one has none. */
static void scan(foto_t *p)
{
    const char *root = aos_hal_path_sd_root();
    char dir[160];
    p->dir[0] = '\0';
    if (root) {
        snprintf(dir, sizeof(dir), "%s/%s", root, p->cfg.folder);
        if (scan_dir(p, dir) > 0) {
            return;
        }
    }
    scan_dir(p, aos_hal_path_photos());
}

static int find_name(const foto_t *p, const char *name)
{
    for (int i = 0; i < p->count; i++) {
        if (strcmp(p->names[i], name) == 0) {
            return i;
        }
    }
    return -1;
}

/* -------------------------------------------------------------------------- */
/* Decoding and cropping                                                      */
/* -------------------------------------------------------------------------- */

/* Fills the screen with src (sw x sh, 'stride' pixels a row, RGB565), cut
 * to the screen's shape round its centre: each pixel of the screen is the
 * mean of the box of the photo under it, or the nearest pixel when the
 * photo is smaller than the screen. */
static void crop_into(foto_t *p, const uint16_t *src, int sw, int sh, int stride)
{
    float s = LV_MAX((float)FC_W / sw, (float)FC_H / sh);
    float ww = FC_W / s, wh = FC_H / s;
    float ox = (sw - ww) * 0.5f, oy = (sh - wh) * 0.5f;
    for (int x = 0; x <= FC_W; x++) {
        int v = (int)(ox + x * ww / FC_W + 0.5f);
        p->xs[x] = (int16_t)LV_CLAMP(0, v, sw);
    }
    for (int y = 0; y <= FC_H; y++) {
        int v = (int)(oy + y * wh / FC_H + 0.5f);
        p->ys[y] = (int16_t)LV_CLAMP(0, v, sh);
    }
    for (int y = 0; y < FC_H; y++) {
        int y0 = p->ys[y], y1 = LV_MAX(p->ys[y + 1], y0 + 1);
        if (y1 > sh) {
            y0 = sh - 1;
            y1 = sh;
        }
        uint16_t *out = p->photo + y * FC_W;
        for (int x = 0; x < FC_W; x++) {
            int x0 = p->xs[x], x1 = LV_MAX(p->xs[x + 1], x0 + 1);
            if (x1 > sw) {
                x0 = sw - 1;
                x1 = sw;
            }
            if (x1 - x0 == 1 && y1 - y0 == 1) {
                out[x] = src[y0 * stride + x0];
                continue;
            }
            uint32_t r = 0, g = 0, b = 0, n = 0;
            for (int yy = y0; yy < y1; yy++) {
                const uint16_t *row = src + yy * stride;
                for (int xx = x0; xx < x1; xx++) {
                    uint16_t c = row[xx];
                    r += c >> 11;
                    g += (c >> 5) & 0x3F;
                    b += c & 0x1F;
                }
                n += (uint32_t)(x1 - x0);
            }
            out[x] = (uint16_t)(((r / n) << 11) | ((g / n) << 5) | (b / n));
        }
    }
}

#ifdef FOTO_JPEG
/* One try of esp_new_jpeg at 1/k. */
static bool jpeg_try(foto_t *p, uint8_t *data, int len, int w, int h, int k)
{
    jpeg_dec_config_t cfg = DEFAULT_JPEG_DEC_CONFIG();
    cfg.output_type = JPEG_PIXEL_FORMAT_RGB565_LE;
    int ow = w, oh = h;
    if (k > 1) {
        /* the decoder scales to multiples of 8 */
        ow = (w / k) & ~7;
        oh = (h / k) & ~7;
        cfg.scale.width = (uint16_t)ow;
        cfg.scale.height = (uint16_t)oh;
    }
    if ((uint32_t)ow * oh * 2u > MAX_DECODED || ow < 8 || oh < 8) {
        return false;
    }
    jpeg_dec_handle_t dec = NULL;
    if (jpeg_dec_open(&cfg, &dec) != JPEG_ERR_OK) {
        return false;
    }
    bool ok = false;
    uint16_t *raw = NULL;
    jpeg_dec_io_t io = { .inbuf = data, .inbuf_len = len, .inbuf_remain = len };
    jpeg_dec_header_info_t info = { 0 };
    int out_len = 0;
    if (jpeg_dec_parse_header(dec, &io, &info) != JPEG_ERR_OK ||
        jpeg_dec_get_outbuf_len(dec, &out_len) != JPEG_ERR_OK || out_len < ow * oh * 2) {
        goto done;
    }
    /* the decoder may pad the rows: the stride is what it asks for */
    int stride = out_len / (oh * 2);
    raw = jpeg_calloc_align((size_t)out_len, 16);
    if (!raw) {
        goto done;
    }
    io.outbuf = (uint8_t *)raw;
    if (jpeg_dec_process(dec, &io) != JPEG_ERR_OK) {
        goto done;
    }
    crop_into(p, raw, ow, oh, stride);
    ok = true;
done:
    if (raw) {
        jpeg_free_align(raw);
    }
    jpeg_dec_close(dec);
    return ok;
}

static bool load_jpeg(foto_t *p, const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        return false;
    }
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len < 64 || (unsigned long)len > MAX_FILE) {
        fclose(f);
        return false;
    }
    uint8_t *data = malloc((size_t)len);
    bool ok = data && fread(data, 1, (size_t)len, f) == (size_t)len;
    fclose(f);
    if (!ok) {
        free(data);
        return false;
    }
    ok = false;
    /* the header first, for the size */
    jpeg_dec_config_t cfg = DEFAULT_JPEG_DEC_CONFIG();
    cfg.output_type = JPEG_PIXEL_FORMAT_RGB565_LE;
    jpeg_dec_handle_t dec = NULL;
    int w = 0, h = 0;
    if (jpeg_dec_open(&cfg, &dec) == JPEG_ERR_OK) {
        jpeg_dec_io_t io = { .inbuf = data, .inbuf_len = (int)len, .inbuf_remain = (int)len };
        jpeg_dec_header_info_t info = { 0 };
        if (jpeg_dec_parse_header(dec, &io, &info) == JPEG_ERR_OK) {
            w = info.width;
            h = info.height;
        }
        jpeg_dec_close(dec);
    }
    if (w > 0 && h > 0) {
        /* as small as the decoder can make it and still fill the screen */
        float s = LV_MAX((float)FC_W / w, (float)FC_H / h);
        int k = 1;
        while (k < 8 && s * k * 2 <= 1.0f) {
            k *= 2;
        }
        for (; k >= 1 && !ok; k /= 2) {
            ok = jpeg_try(p, data, (int)len, w, h, k);
        }
    }
    free(data);
    return ok;
}
#endif

/* LVGL's decoders, drawn once into a canvas of the photo's own size. */
static bool load_lvgl(foto_t *p, const char *path)
{
    char src[176];
    snprintf(src, sizeof(src), "A:%s", path);
    lv_image_header_t header = { 0 };
    if (lv_image_decoder_get_info(src, &header) != LV_RESULT_OK ||
        header.w == 0 || header.h == 0 ||
        (uint32_t)header.w * header.h * 2u > MAX_DECODED) {
        return false;
    }
    int w = header.w, h = header.h;
    uint16_t *buf = malloc((size_t)w * h * 2u);
    if (!buf) {
        return false;
    }
    lv_obj_t *canvas = lv_canvas_create(p->root);
    lv_obj_add_flag(canvas, LV_OBJ_FLAG_HIDDEN);
    lv_canvas_set_buffer(canvas, buf, w, h, LV_COLOR_FORMAT_RGB565);
    /* LVGL says nothing when a decode fails (no memory): it just draws
     * nothing. A colour no photo is made of shows it. */
    lv_canvas_fill_bg(canvas, lv_color_hex(0xFF00FF), LV_OPA_COVER);
    lv_layer_t layer;
    lv_canvas_init_layer(canvas, &layer);
    lv_draw_image_dsc_t dsc;
    lv_draw_image_dsc_init(&dsc);
    dsc.src = src;
    lv_area_t area = { 0, 0, w - 1, h - 1 };
    lv_draw_image(&layer, &dsc, &area);
    lv_canvas_finish_layer(canvas, &layer);
    lv_obj_delete(canvas);
    lv_image_cache_drop(src);       /* a PNG left 4 bytes a pixel in the cache */
    int untouched = 0;
    const uint16_t magenta = 0xF81F;
    for (int i = 0; i < 64; i++) {
        untouched += buf[(size_t)(i * 7919u % (uint32_t)(w * h))] == magenta;
    }
    if (untouched == 64) {
        free(buf);
        return false;
    }
    crop_into(p, buf, w, h, w);
    free(buf);
    return true;
}

static bool load_photo(foto_t *p, int i)
{
    if (i < 0 || i >= p->count) {
        return false;
    }
    char path[240];
    snprintf(path, sizeof(path), "%s/%s", p->dir, p->names[i]);
    const char *dot = strrchr(p->names[i], '.');
    bool jpg = dot && (strcasecmp(dot, ".jpg") == 0 || strcasecmp(dot, ".jpeg") == 0);
    bool ok = false;
#ifdef FOTO_JPEG
    if (jpg) {
        ok = load_jpeg(p, path);
    }
#endif
    if (!ok) {
        ok = load_lvgl(p, path);
    }
    (void)jpg;
    return ok;
}

/* With no photo: a dark blue fading to black, not a flat black. */
static void placeholder(foto_t *p)
{
    for (int y = 0; y < FC_H; y++) {
        uint16_t c = fc_mix(fc_hex(0x0E1A30), 0, (uint32_t)(y * 255 / FC_H));
        uint16_t *row = p->photo + y * FC_W;
        for (int x = 0; x < FC_W; x++) {
            row[x] = c;
        }
    }
}

/* -------------------------------------------------------------------------- */
/* Drawing                                                                    */
/* -------------------------------------------------------------------------- */

/* Where the time goes, by the place chosen; the date is 74 rows under it,
 * and at the bottom without a date the time takes its place. */
static int time_y(const cfg_t *c)
{
    return c->pos == POS_TOP ? 92 : c->pos == POS_MIDDLE ? 200 : c->date ? 318 : 360;
}

static float smoothstep(float a, float b, float x)
{
    float t = LV_CLAMP(0.0f, (x - a) / (b - a), 1.0f);
    return t * t * (3 - 2 * t);
}

/* The veil: up to 55 % darker behind the text, fading out over 80 rows. */
static void shade_build(foto_t *p)
{
    int ty = time_y(&p->cfg);
    int top = ty - 60, bot = ty + (p->cfg.date ? 100 : 60);
    for (int y = 0; y < FC_H; y++) {
        float k = 0;
        if (p->cfg.veil && p->have_photo) {
            float in = y < top ? smoothstep(top - 80, top, y) : y > bot ? 1 - smoothstep(bot, bot + 80, y) : 1;
            k = 0.55f * in;
        }
        p->shade[y] = (uint8_t)(255 - k * 255);
    }
}

static void compose(foto_t *p, int y0, int y1)
{
    y0 = LV_MAX(0, y0);
    y1 = LV_MIN(FC_H, y1);
    if (y0 >= y1) {
        return;
    }
    for (int y = y0; y < y1; y++) {
        const uint16_t *s = p->photo + y * FC_W;
        uint16_t *t = p->big + y * FC_W;
        uint32_t v = p->shade[y];
        if (p->aod) {
            v = p->cfg.aod_photo && p->have_photo ? v * p->aod_dim / 255 : 0;
        }
        if (v >= 255) {
            memcpy(t, s, FC_W * sizeof(uint16_t));
        } else if (v == 0) {
            memset(t, 0, FC_W * sizeof(uint16_t));
        } else {
            for (int x = 0; x < FC_W; x++) {
                t[x] = fc_scale(s[x], v);
            }
        }
        for (int i = 0; i < NMASK; i++) {
            const fc_mask_t *m = &p->mask[i];
            if (!m->a || y < m->y || y >= m->y + m->h) {
                continue;
            }
            int mx0 = LV_MAX(0, m->x), mx1 = LV_MIN(FC_W, m->x + m->w);
            const uint8_t *a = m->a + (y - m->y) * m->w + (mx0 - m->x);
            for (int x = mx0; x < mx1; x++, a++) {
                uint32_t av = *a;
                if (!av) {
                    continue;
                }
                if (av < 128) {         /* the halo: see fc_mask_text() */
                    t[x] = fc_mix(t[x], 0, av * 3 / 2);
                } else {
                    t[x] = fc_mix(t[x], m->color, (av - 128) * 2 + 1);
                }
            }
        }
    }
    lv_area_t area = { 0, y0, FC_W - 1, y1 - 1 };
    lv_obj_invalidate_area(p->canvas, &area);
}

static void compose_mask(foto_t *p, const fc_mask_t *m)
{
    if (m->w > 0) {
        compose(p, m->y, m->y + m->h);
    }
}

static void text_update(foto_t *p, const struct tm *now, bool force)
{
    char line[NMASK][64];
    snprintf(line[0], sizeof(line[0]), "%02d:%02d", now->tm_hour, now->tm_min);
    line[1][0] = line[2][0] = line[3][0] = '\0';
    if (p->cfg.date) {
        snprintf(line[1], sizeof(line[1]), "%s %d %s", aos_day_name(now->tm_wday),
                 now->tm_mday, aos_month_name(now->tm_mon));
    }
    if (p->count == 0 && !p->aod) {
        snprintf(line[2], sizeof(line[2]), "%s", _("Sin fotos: subilas en"));
        snprintf(line[3], sizeof(line[3]), "%s.local/face_foto", aos_hal_device_name());
    }
    int ty = time_y(&p->cfg);
    /* the message goes where the text is not */
    int my = p->cfg.pos == POS_BOTTOM ? 100 : 366;
    const int at[NMASK] = { ty, ty + 74, my, my + 30 };
    uint16_t col[NMASK] = { fc_hex(0xFFFFFF), fc_hex(0xE8E8E8), fc_hex(0xD0D0D0), fc_hex(0xD0D0D0) };
    if (p->aod) {
        col[0] = fc_hex(0x8A8A8A);
        col[1] = fc_hex(0x5A5A5A);
    }
    for (int i = 0; i < NMASK; i++) {
        if (!force && strcmp(line[i], p->last[i]) == 0) {
            continue;
        }
        fc_mask_t old = p->mask[i];
        p->mask[i].a = NULL;
        p->mask[i].w = p->mask[i].h = 0;
        snprintf(p->last[i], sizeof(p->last[i]), "%s", line[i]);
        fc_mask_text(&p->mask[i], p->root, line[i],
                     i == 0 ? aos_font_huge : i == 1 ? aos_font_title : aos_font_body,
                     i == 0 ? 2.1f : i == 1 ? 0.9f : 1.0f, FC_W / 2, at[i], col[i], true);
        if (!force) {
            compose_mask(p, &old);
            compose_mask(p, &p->mask[i]);
        }
        free(old.a);
    }
}

static void redraw(foto_t *p)
{
    struct tm now;
    aos_hal_time_now(&now);
    shade_build(p);
    text_update(p, &now, true);
    compose(p, 0, FC_H);
}

/* -------------------------------------------------------------------------- */
/* Choosing the photo                                                         */
/* -------------------------------------------------------------------------- */

/* Shows photo i, or the next one that decodes. */
static void show(foto_t *p, int i)
{
    p->have_photo = false;
    for (int tries = 0; tries < p->count && tries < 8; tries++) {
        int k = (i + tries) % p->count;
        if (load_photo(p, k)) {
            p->cur = k;
            p->have_photo = true;
            /* NVS only when it changed: the face is mounted after every app */
            char was[NAME_LEN] = "";
            aos_hal_pref_get_str("foto_cur", was, sizeof(was));
            if (strcmp(was, p->names[k]) != 0) {
                aos_hal_pref_set_str("foto_cur", p->names[k]);
            }
            break;
        }
    }
    if (!p->have_photo) {
        placeholder(p);
    }
    redraw(p);
}

static void next_photo(foto_t *p)
{
    scan(p);                        /* the page may have added some */
    if (p->count == 0) {
        p->cur = -1;
        show(p, 0);
        return;
    }
    int i;
    if (p->cfg.random && p->count > 1) {
        int prev = p->cur;
        do {
            i = (int)(fc_rand(&p->seed) % (uint32_t)p->count);
        } while (i == prev);
    } else {
        i = p->cur + 1;
        if (i >= p->count || i < 0) {
            i = 0;
        }
    }
    show(p, i);
    if (p->cfg.change == CH_HOUR || p->cfg.change == CH_DAY) {
        p->per = period_now(p->cfg.change);
        aos_hal_pref_set_i32("foto_per", p->per);
    }
}

/* The page asked for one photo ("ver=name|stamp"): once per stamp. */
static bool show_asked(foto_t *p)
{
    if (!p->cfg.show[0]) {
        return false;
    }
    char done[NAME_LEN + 24] = "";
    aos_hal_pref_get_str("foto_ver", done, sizeof(done));
    if (strcmp(done, p->cfg.show) == 0) {
        return false;
    }
    aos_hal_pref_set_str("foto_ver", p->cfg.show);
    /* the name is what comes before the '|' */
    char name[NAME_LEN];
    size_t n = 0;
    while (p->cfg.show[n] && p->cfg.show[n] != '|' && n < NAME_LEN - 1) {
        name[n] = p->cfg.show[n];
        n++;
    }
    name[n] = '\0';
    scan(p);
    int i = find_name(p, name);
    if (i < 0) {
        return false;
    }
    show(p, i);
    return true;
}

/* Reads the settings again; true if something on the screen changed. */
static bool cfg_reload(foto_t *p)
{
    cfg_t old = p->cfg;
    cfg_load(&p->cfg);
    if (show_asked(p)) {
        return true;
    }
    if (strcmp(old.folder, p->cfg.folder) != 0) {
        next_photo(p);
        return true;
    }
    if (old.pos != p->cfg.pos || old.veil != p->cfg.veil || old.date != p->cfg.date ||
        (p->aod && old.aod_photo != p->cfg.aod_photo)) {
        redraw(p);
        return true;
    }
    return false;
}

/* An hour or a day gone by since the photo was chosen. */
static bool check_period(foto_t *p, const struct tm *now)
{
    if (p->cfg.change != CH_HOUR && p->cfg.change != CH_DAY) {
        return false;
    }
    int32_t per = now ? period_of(now, p->cfg.change) : period_now(p->cfg.change);
    if (per == p->per) {
        return false;
    }
    if (p->per < 0) {
        /* none recorded: the photo on the screen is this period's */
        p->per = per;
        aos_hal_pref_set_i32("foto_per", per);
        return false;
    }
    next_photo(p);
    return true;
}

/* -------------------------------------------------------------------------- */
/* The contract                                                               */
/* -------------------------------------------------------------------------- */

static void *create(lv_obj_t *root)
{
    foto_t *p = calloc(1, sizeof(foto_t));
    if (!p) {
        return NULL;
    }
    p->photo = malloc(FC_W * FC_H * sizeof(uint16_t));
    p->big = malloc(FC_W * FC_H * sizeof(uint16_t));
    p->names = malloc((size_t)MAX_PHOTOS * NAME_LEN);
    if (!p->photo || !p->big || !p->names) {
        free(p->photo);
        free(p->big);
        free(p->names);
        free(p);
        return NULL;
    }
    p->root = root;
    p->seed = (uint32_t)aos_hal_uptime_ms() * 2654435761u | 1u;
    p->cur = -1;
    p->per = -1;
    p->aod = aos_watchface_is_aod();
    /* a development switch, for measuring: getenv() is always NULL on the
     * board, so this costs nothing there */
    const char *dim = getenv("FOTO_AOD_DIM");
    p->aod_dim = dim ? (uint32_t)LV_CLAMP(0, atoi(dim), 255) : AOD_DIM;
    memset(p->big, 0, FC_W * FC_H * sizeof(uint16_t));
    p->canvas = lv_canvas_create(root);
    lv_canvas_set_buffer(p->canvas, p->big, FC_W, FC_H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(p->canvas, 0, 0);
    lv_image_set_antialias(p->canvas, false);
    lv_obj_remove_flag(p->canvas, LV_OBJ_FLAG_CLICKABLE);

    cfg_load(&p->cfg);
    p->cfg_ms = (uint32_t)aos_hal_uptime_ms();
    scan(p);
    if (show_asked(p)) {
        return p;
    }
    /* the same photo as before: the face is mounted again after every app */
    char cur[NAME_LEN] = "";
    aos_hal_pref_get_str("foto_cur", cur, sizeof(cur));
    int i = find_name(p, cur);
    p->per = -1;
    aos_hal_pref_get_i32("foto_per", &p->per);
    /* an hour may have gone by under an app: then the next one, decoded once */
    bool timed = p->cfg.change == CH_HOUR || p->cfg.change == CH_DAY;
    if (i >= 0 && !(timed && p->per >= 0 && p->per != period_now(p->cfg.change))) {
        p->cur = i;
        show(p, i);
        check_period(p, NULL);      /* records the period if there was none */
    } else {
        p->cur = i;
        next_photo(p);
    }
    return p;
}

static void refresh(void *ctx, const struct tm *now)
{
    foto_t *p = ctx;
    if (!p) {
        return;
    }
    if (!p->aod) {
        /* the page's changes, every 10 s while lit */
        uint32_t up = (uint32_t)aos_hal_uptime_ms();
        if (up - p->cfg_ms > 10000) {
            p->cfg_ms = up;
            if (cfg_reload(p)) {
                return;
            }
        }
    }
    if (check_period(p, now)) {
        return;
    }
    text_update(p, now, false);
}

static void set_aod(void *ctx, bool aod)
{
    foto_t *p = ctx;
    if (!p || p->aod == aod) {
        return;
    }
    p->aod = aod;
    if (aod) {
        /* the next photo, chosen as the screen dims: it is there, already
         * decoded, when the wrist comes up */
        p->changed_dim = false;
        if (p->cfg.change == CH_WRIST) {
            next_photo(p);
            p->changed_dim = true;
            return;
        }
        redraw(p);
        return;
    }
    p->cfg_ms = (uint32_t)aos_hal_uptime_ms();
    bool shown = cfg_reload(p);
    if (p->cfg.change == CH_WRIST && !p->changed_dim && !shown) {
        next_photo(p);
        shown = true;
    }
    p->changed_dim = false;
    if (!check_period(p, NULL) && !shown) {
        redraw(p);
    }
}

static bool touch(void *ctx, aos_face_touch_t what, int x, int y)
{
    (void)x;
    (void)y;
    foto_t *p = ctx;
    /* "never": the photo stays until the page chooses another, and a tap
     * brushed by a sleeve does not change it ("only with a tap" is the
     * choice for changing it by hand) */
    if (!p || what != AOS_FACE_TOUCH_TAP || p->aod || p->cfg.change == CH_NEVER) {
        return false;
    }
    next_photo(p);
    return true;
}

static void destroy(void *ctx)
{
    foto_t *p = ctx;
    if (!p) {
        return;
    }
    for (int i = 0; i < NMASK; i++) {
        fc_mask_free(&p->mask[i]);
    }
    /* the canvas goes with the face's root; its buffer is ours */
    free(p->photo);
    free(p->big);
    free(p->names);
    free(p);
}

static bool foto_get(aos_watchface_t *face)
{
    face->id      = FACE_ID;
    face->name    = N_("Foto");
    face->create  = create;
    face->refresh = refresh;
    face->set_aod = set_aod;
    face->destroy = destroy;
    face->flags   = AOS_FACE_FLAG_TOUCH;
    face->touch   = touch;
    return true;
}

AOS_FACE_ENTRY(foto_get);
