/*
 * AmoledOS - Lienzo ("Canvas"): a watchface drawn by whoever wears it.
 *
 * The design is made in the portal, on this face's page (/face_lienzo): a
 * background painted by hand or a photo, the time in digits or in hands, and
 * the watch's figures dragged to where they are wanted. The page saves it as
 * one file, lienzo_<n>.lnz (lz_format.h), beside the face in the flash, so
 * it needs no card. This face opens the one chosen and shows it.
 *
 * Who does what: the browser draws the fonts, the hands and the icons, and
 * puts everything that never changes into one picture. Here there are only
 * pictures to place: the background, a glyph for each character, a hand that
 * turns. Each thing that changes is one LVGL object that draws itself, so
 * what is redrawn when the minute turns is the minute.
 *
 * Dimmed: black (or the dimmed background the design brings), and only what
 * the design keeps, at the opacity it says. Seconds never, still ones lie.
 *
 * Settings: face_lienzo.cfg beside the face (written by its page), key=value:
 *   diseno=<n>      the design on the screen
 *   sello=<text>    changes with every save, so the same design saved again
 *                   is read again
 *   tocar=0|1       a tap goes on to the next design
 */
#include "lvgl.h"
#include "aos_theme.h"
#include "aos_i18n.h"
#include "lz_data.h"

#include "src/libs/lodepng/lodepng.h"

#if __has_include("esp_jpeg_dec.h")
#include "esp_jpeg_dec.h"
#define LZ_HW_JPEG 1
#endif

#include <dirent.h>

/* lent by the firmware, its header is not among lvgl.h's */
extern void lv_image_cache_drop(const void *src);

#define FACE_ID         "face.lienzo"
#define CFG_FILE        "face_lienzo.cfg"
#define W               368
#define H               448
#define CFG_EVERY_MS    4000
#define READ_SLICE      (4 * 1024)
#define MAX_FILE        (1024 * 1024)

/* what a file may ask for: it can come from anywhere */
#define MAX_CHUNK       (1536 * 1024)
#define MAX_FONTS       24
#define MAX_GLYPHS      400
#define MAX_LISTS       24
#define MAX_WORDS       16
#define MAX_ELS         64
#define MAX_PICS        32
#define MAX_CODES       64

typedef struct {
    lv_image_dsc_t dsc;
    void          *mem;         /* lv_malloc'd */
} pic_t;

typedef struct {
    uint32_t       code;
    int16_t        adv, ox, oy;
    lv_image_dsc_t dsc;         /* w = 0: a space */
} glyph_t;

typedef struct {
    int      id, n;
    glyph_t *g;
    void    *mem;
} font_t;

typedef struct {
    int       id, n;
    uint16_t *mem;              /* n times: length, codes */
    size_t    len;              /* in codes */
} list_t;

typedef enum { E_TEXT, E_HAND, E_ARC, E_BAR, E_ISET, E_SPRITE } el_kind_t;

struct lienzo;

typedef struct {
    el_kind_t   kind;
    struct lienzo *f;
    lv_obj_t   *obj;
    lz_el_t     h;
    union {
        lz_text_t text;
        lz_hand_t hand;
        lz_arc_t  arc;
        lz_bar_t  bar;
        lz_iset_t iset;
    } u;
    uint16_t   *tpl;            /* E_TEXT: the codes with the data in them */
    uint16_t    out[MAX_CODES]; /* and as they are on the screen */
    int         nout;
    pic_t      *pics;           /* E_HAND, E_ISET, E_SPRITE */
    int16_t     px[2];          /* E_SPRITE: where */
    int         npics;
    int         value;          /* what is drawn; -1 nothing */
    int16_t     ox, oy;         /* the object's corner on the face */
} el_t;

typedef struct lienzo {
    lv_obj_t *root;
    lv_obj_t *back;             /* the background's image */
    lv_obj_t *hint;             /* with no design yet */
    bool      aod;

    int       design;           /* 0: none chosen */
    char      stamp[24];
    bool      tap;
    bool      loaded;
    uint32_t  cfg_ms;

    pic_t     lit, dim;         /* the two backgrounds */
    uint8_t  *dim_z;            /* the dimmed one as it came, until it is needed */
    uint32_t  dim_len;
    struct {                    /* a design being read, a slice at a time */
        lv_timer_t *timer;
        FILE       *fp;
        char       *buf;
        uint8_t    *mem;
        uint32_t    size, len, next, t0;
    } rd;
    font_t    font[MAX_FONTS];
    int       nfonts;
    list_t    list[MAX_LISTS];
    int       nlists;
    el_t     *el[MAX_ELS];
    int       nels;
    bool      weather;          /* the design shows it */

    int       last_sec, last_min;
    lz_data_t d;
} lienzo_t;

/* -------------------------------------------------------------------------- */
/* Pictures                                                                   */
/* -------------------------------------------------------------------------- */

static void pic_free(pic_t *p)
{
    if (p->mem) {
        lv_image_cache_drop(&p->dsc);
        lv_free(p->mem);
    }
    memset(p, 0, sizeof(*p));
}

static size_t fmt_size(int fmt, uint32_t w, uint32_t h)
{
    return (size_t)w * h * (fmt == LZ_RGB565 ? 2 : (fmt == LZ_RGB565A8 ? 3 : 1));
}

static void dsc_set(lv_image_dsc_t *d, int fmt, int w, int h, const uint8_t *data)
{
    memset(d, 0, sizeof(*d));
    d->header.magic = LV_IMAGE_HEADER_MAGIC;
    d->header.cf = fmt == LZ_RGB565 ? LV_COLOR_FORMAT_RGB565
                 : (fmt == LZ_RGB565A8 ? LV_COLOR_FORMAT_RGB565A8 : LV_COLOR_FORMAT_A8);
    d->header.w = (uint32_t)w;
    d->header.h = (uint32_t)h;
    d->header.stride = (uint32_t)(fmt == LZ_A8 ? w : w * 2);
    d->data_size = (uint32_t)fmt_size(fmt, (uint32_t)w, (uint32_t)h);
    d->data = data;
}

/* 'len' bytes as they travel into 'raw' bytes of LVGL's heap; NULL if wrong. */
static uint8_t *unpack(const uint8_t *in, size_t len, size_t raw)
{
    if (raw == 0 || raw > MAX_CHUNK) {
        return NULL;
    }
    if (len == raw) {
        uint8_t *p = lv_malloc(raw);
        if (p) memcpy(p, in, raw);
        return p;
    }
    unsigned char *out = NULL;
    size_t n = 0;
    if (lodepng_zlib_decompress(&out, &n, in, len, &lodepng_default_decompress_settings) != 0 || n != raw) {
        lv_free(out);
        return NULL;
    }
    return out;
}

#ifdef LZ_HW_JPEG
static uint8_t *unpack_jpeg(lienzo_t *f, const uint8_t *in, size_t len, int w, int h)
{
    (void)f;
    jpeg_dec_config_t cfg = DEFAULT_JPEG_DEC_CONFIG();
    cfg.output_type = JPEG_PIXEL_FORMAT_RGB565_LE;
    jpeg_dec_handle_t dec = NULL;
    if (jpeg_dec_open(&cfg, &dec) != JPEG_ERR_OK) {
        return NULL;
    }
    jpeg_dec_io_t io = { .inbuf = (uint8_t *)in, .inbuf_len = (int)len, .inbuf_remain = (int)len };
    jpeg_dec_header_info_t info = { 0 };
    int out_len = 0;
    uint8_t *out = NULL, *raw = NULL;
    if (jpeg_dec_parse_header(dec, &io, &info) == JPEG_ERR_OK && info.width == w && info.height == h &&
        jpeg_dec_get_outbuf_len(dec, &out_len) == JPEG_ERR_OK && out_len >= w * h * 2 &&
        (raw = jpeg_calloc_align((size_t)out_len, 16)) != NULL) {
        io.outbuf = raw;
        if (jpeg_dec_process(dec, &io) == JPEG_ERR_OK && (out = lv_malloc((size_t)w * h * 2)) != NULL) {
            /* the decoder may pad the rows */
            int stride = out_len / h;
            for (int y = 0; y < h; y++) {
                memcpy(out + (size_t)y * w * 2, raw + (size_t)y * stride, (size_t)w * 2);
            }
        }
    }
    if (raw) {
        jpeg_free_align(raw);
    }
    jpeg_dec_close(dec);
    return out;
}
#else
/* The simulator: LVGL's own decoder, which wants a file. */
static uint8_t *unpack_jpeg(lienzo_t *f, const uint8_t *in, size_t len, int w, int h)
{
    char path[160], src[170];
    snprintf(path, sizeof(path), "%s/lienzo_tmp.jpg", aos_hal_path_data());
    snprintf(src, sizeof(src), "A:%s", path);
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        return NULL;
    }
    fwrite(in, 1, len, fp);
    fclose(fp);
    uint8_t *out = lv_malloc((size_t)w * h * 2);
    if (out) {
        lv_obj_t *canvas = lv_canvas_create(f->root);
        lv_obj_add_flag(canvas, LV_OBJ_FLAG_HIDDEN);
        lv_canvas_set_buffer(canvas, out, w, h, LV_COLOR_FORMAT_RGB565);
        lv_canvas_fill_bg(canvas, lv_color_hex(0), LV_OPA_COVER);
        lv_layer_t layer;
        lv_canvas_init_layer(canvas, &layer);
        lv_draw_image_dsc_t dsc;
        lv_draw_image_dsc_init(&dsc);
        dsc.src = src;
        lv_area_t a = { 0, 0, w - 1, h - 1 };
        lv_draw_image(&layer, &dsc, &a);
        lv_canvas_finish_layer(canvas, &layer);
        lv_obj_delete(canvas);
        lv_image_cache_drop(src);
    }
    remove(path);
    return out;
}
#endif

/* An image chunk, or one of a set: how many bytes it took, 0 if it is wrong. */
static size_t pic_read(lienzo_t *f, const uint8_t *p, size_t n, pic_t *out, int16_t *x, int16_t *y)
{
    lz_img_t h;
    if (n < sizeof(h)) {
        return 0;
    }
    memcpy(&h, p, sizeof(h));
    if (h.w == 0 || h.h == 0 || h.w > 1024 || h.h > 1024 || h.fmt > LZ_A8 || h.packed > n - sizeof(h)) {
        return 0;
    }
    uint8_t *data;
    if (h.codec == LZ_JPEG) {
        if (h.fmt != LZ_RGB565) {
            return 0;
        }
        data = unpack_jpeg(f, p + sizeof(h), h.packed, h.w, h.h);
    } else {
        data = unpack(p + sizeof(h), h.packed, fmt_size(h.fmt, h.w, h.h));
    }
    if (!data) {
        return 0;
    }
    out->mem = data;
    dsc_set(&out->dsc, h.fmt, h.w, h.h, data);
    if (x) *x = h.x;
    if (y) *y = h.y;
    return sizeof(h) + ((h.packed + 3u) & ~3u);
}

/* -------------------------------------------------------------------------- */
/* Reading a design                                                           */
/* -------------------------------------------------------------------------- */

static bool font_read(lienzo_t *f, const uint8_t *p, size_t n)
{
    lz_font_t h;
    if (f->nfonts >= MAX_FONTS || n < sizeof(h)) {
        return false;
    }
    memcpy(&h, p, sizeof(h));
    size_t table = (size_t)h.count * sizeof(lz_glyph_t);
    if (h.count == 0 || h.count > MAX_GLYPHS || (h.fmt != LZ_A8 && h.fmt != LZ_RGB565A8) ||
        n < sizeof(h) + table || h.packed > n - sizeof(h) - table) {
        return false;
    }
    font_t *ft = &f->font[f->nfonts];
    ft->mem = unpack(p + sizeof(h) + table, h.packed, h.raw);
    ft->g = lv_malloc_zeroed(h.count * sizeof(glyph_t));
    if (!ft->mem || !ft->g) {
        lv_free(ft->mem);
        lv_free(ft->g);
        memset(ft, 0, sizeof(*ft));
        return false;
    }
    for (int i = 0; i < h.count; i++) {
        lz_glyph_t g;
        memcpy(&g, p + sizeof(h) + (size_t)i * sizeof(g), sizeof(g));
        glyph_t *o = &ft->g[i];
        o->code = g.code;
        o->adv = g.adv;
        o->ox = g.ox;
        o->oy = g.oy;
        size_t need = fmt_size(h.fmt, g.w, g.h);
        if (need && g.w <= 512 && g.h <= 512 && g.off <= h.raw && need <= h.raw - g.off) {
            dsc_set(&o->dsc, h.fmt, g.w, g.h, (const uint8_t *)ft->mem + g.off);
        }
    }
    ft->id = h.id;
    ft->n = h.count;
    f->nfonts++;
    return true;
}

static bool list_read(lienzo_t *f, const uint8_t *p, size_t n)
{
    if (f->nlists >= MAX_LISTS || n < 4) {
        return false;
    }
    uint16_t id, count;
    memcpy(&id, p, 2);
    memcpy(&count, p + 2, 2);
    size_t codes = (n - 4) / 2;
    if (count == 0 || count > MAX_WORDS || codes == 0) {
        return false;
    }
    list_t *l = &f->list[f->nlists];
    l->mem = lv_malloc(codes * 2);
    if (!l->mem) {
        return false;
    }
    memcpy(l->mem, p + 4, codes * 2);
    l->id = id;
    l->n = count;
    l->len = codes;
    f->nlists++;
    return true;
}

static void el_draw(lv_event_t *e);

static void el_free(el_t *e)
{
    for (int i = 0; i < e->npics; i++) {
        pic_free(&e->pics[i]);
    }
    lv_free(e->pics);
    lv_free(e->tpl);
    if (e->obj) {
        lv_obj_delete(e->obj);
    }
    lv_free(e);
}

static bool el_read(lienzo_t *f, el_kind_t kind, const uint8_t *p, size_t n)
{
    static const uint8_t HEAD[] = {
        [E_TEXT] = sizeof(lz_text_t), [E_HAND] = sizeof(lz_hand_t), [E_ARC] = sizeof(lz_arc_t),
        [E_BAR] = sizeof(lz_bar_t), [E_ISET] = sizeof(lz_iset_t), [E_SPRITE] = sizeof(lz_el_t),
    };
    size_t head = HEAD[kind];
    if (f->nels >= MAX_ELS || n < head) {
        return false;
    }
    el_t *e = lv_malloc_zeroed(sizeof(el_t));
    if (!e) {
        return false;
    }
    e->kind = kind;
    e->f = f;
    e->value = -2;
    e->nout = -1;
    memcpy(&e->h, p, sizeof(e->h));
    memcpy(&e->u, p, head);
    p += head;
    n -= head;
    bool ok = true;
    if (kind == E_TEXT) {
        size_t codes = e->u.text.n;
        ok = codes > 0 && codes <= MAX_CODES && codes * 2 <= n && (e->tpl = lv_malloc(codes * 2)) != NULL;
        if (ok) {
            memcpy(e->tpl, p, codes * 2);
            for (size_t i = 0; i < codes; i++) {
                int c = e->tpl[i];
                f->weather |= (c >= LZ_NUM + LZN_TEMP && c <= LZ_NUM + LZN_TMAX) ||
                              (c >= LZ_WORD && ((c - LZ_WORD) >> 8) == LZW_SKY);
                if (c == LZ_NUM + LZN_SS) {
                    e->h.flags &= (uint8_t)~LZ_AOD;
                }
            }
        }
    } else if (kind == E_HAND || kind == E_ISET || kind == E_SPRITE) {
        int count = kind == E_ISET ? e->u.iset.count : 1;
        ok = count > 0 && count <= MAX_PICS && (e->pics = lv_malloc_zeroed((size_t)count * sizeof(pic_t))) != NULL;
        for (int i = 0; ok && i < count; i++) {
            size_t used = pic_read(f, p, n, &e->pics[i], &e->px[0], &e->px[1]);
            ok = used > 0;
            used = used > n ? n : used;
            p += used;
            n -= used;
            e->npics = i + 1;
        }
        f->weather |= kind == E_ISET && e->u.iset.src == LZI_SKY;
    }
    if ((kind == E_HAND && e->u.hand.src == LZS_SEC) || (kind == E_ARC && e->u.arc.src == LZS_SEC) ||
        (kind == E_BAR && e->u.bar.src == LZS_SEC)) {
        e->h.flags &= (uint8_t)~LZ_AOD;
    }
    f->weather |= (kind == E_HAND && e->u.hand.src == LZS_TEMP) || (kind == E_ARC && e->u.arc.src == LZS_TEMP) ||
                  (kind == E_BAR && e->u.bar.src == LZS_TEMP);
    if (!ok) {
        el_free(e);
        return false;
    }
    e->obj = lv_obj_create(f->root);
    lv_obj_remove_style_all(e->obj);
    lv_obj_remove_flag(e->obj, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(e->obj, el_draw, LV_EVENT_DRAW_MAIN, e);
    lv_obj_set_size(e->obj, 0, 0);
    f->el[f->nels++] = e;
    return true;
}

static void folder(char *out, size_t n)
{
    for (int i = 0; i < aos_watchface_count(); i++) {
        const aos_watchface_t *fc = aos_watchface_at(i);
        const char *path = aos_watchface_path(i);
        if (fc && path && strcmp(fc->id, FACE_ID) == 0) {
            const char *slash = strrchr(path, '/');
            snprintf(out, n, "%.*s", (int)(slash - path), path);
            return;
        }
    }
    snprintf(out, n, "%s", aos_hal_path_data());
}

static void design_path(char *out, size_t n, int design)
{
    char dir[100];
    folder(dir, sizeof(dir));
    snprintf(out, n, "%s/lienzo_%d.lnz", dir, design);
}

static void design_free(lienzo_t *f)
{
    for (int i = 0; i < f->nels; i++) {
        el_free(f->el[i]);
    }
    for (int i = 0; i < f->nfonts; i++) {
        for (int j = 0; j < f->font[i].n; j++) {
            if (f->font[i].g[j].dsc.data) lv_image_cache_drop(&f->font[i].g[j].dsc);
        }
        lv_free(f->font[i].g);
        lv_free(f->font[i].mem);
    }
    for (int i = 0; i < f->nlists; i++) {
        lv_free(f->list[i].mem);
    }
    if (f->back) {
        lv_obj_delete(f->back);
        f->back = NULL;
    }
    pic_free(&f->lit);
    pic_free(&f->dim);
    memset(f->font, 0, sizeof(f->font));
    memset(f->list, 0, sizeof(f->list));
    f->nels = f->nfonts = f->nlists = 0;
    free(f->dim_z);
    f->dim_z = NULL;
    f->weather = false;
    f->loaded = false;
}

static void hint_show(lienzo_t *f);
static void look_apply(lienzo_t *f);

/* A design in memory, cut before the editor's part: 'len' bytes from the
 * header on. What the screen shows is let go of only now. */
static void design_build(lienzo_t *f, const uint8_t *mem, uint32_t len, uint32_t t0)
{
    design_free(f);
    int bad = 0;
    for (uint32_t at = sizeof(lz_head_t); at + sizeof(lz_chunk_t) <= len;) {
        lz_chunk_t c;
        memcpy(&c, mem + at, sizeof(c));
        const uint8_t *p = mem + at + sizeof(c);
        if (c.len > len - at - sizeof(c)) {
            bad++;
            break;
        }
        at += sizeof(c) + ((c.len + 3u) & ~3u);
        static const struct { char id[5]; int8_t kind; } EL[] = {
            { "TEXT", E_TEXT }, { "HAND", E_HAND }, { "ARC_", E_ARC }, { "BAR_", E_BAR },
            { "ISET", E_ISET }, { "SPRT", E_SPRITE },
        };
        bool ok = true;
        if (memcmp(c.id, "BACK", 4) == 0) {
            ok = pic_read(f, p, c.len, &f->lit, NULL, NULL) > 0;
        } else if (memcmp(c.id, "BAOD", 4) == 0) {
            /* kept as it came (a few KB) and opened when the screen first dims */
            free(f->dim_z);
            f->dim_z = malloc(c.len ? c.len : 1);
            f->dim_len = c.len;
            if (f->dim_z) memcpy(f->dim_z, p, c.len);
        } else if (memcmp(c.id, "FONT", 4) == 0) {
            ok = font_read(f, p, c.len);
        } else if (memcmp(c.id, "LIST", 4) == 0) {
            ok = list_read(f, p, c.len);
        } else {
            for (int k = 0; k < 6; k++) {
                if (memcmp(c.id, EL[k].id, 4) == 0) {
                    ok = el_read(f, (el_kind_t)EL[k].kind, p, c.len);
                }
            }
        }
        bad += !ok;
    }

    f->back = lv_image_create(f->root);
    lv_obj_remove_flag(f->back, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_move_to_index(f->back, 0);
    lv_obj_add_flag(f->back, LV_OBJ_FLAG_HIDDEN);
    f->loaded = true;
    aos_hal_log("lienzo", "design %d: %d things, %d fonts, %d bad, read in %lu ms, built in %lu", f->design,
                f->nels, f->nfonts, bad, (unsigned long)(t0 - f->rd.t0), (unsigned long)(up_ms() - t0));
}

/* The flash's file system reads some 50 KB/s, more than a second for a design
 * with a lot of drawing in it: read in one go, the screen would stop for that
 * long. So a timer reads a slice at a time, the design that was there stays on
 * the screen, and the new one is put together once it is whole. */
static void load_stop(lienzo_t *f)
{
    if (f->rd.timer) {
        lv_timer_delete(f->rd.timer);
    }
    if (f->rd.fp) {
        fclose(f->rd.fp);
    }
    free(f->rd.mem);
    free(f->rd.buf);
    memset(&f->rd, 0, sizeof(f->rd));
}

static void load_step(lv_timer_t *t)
{
    lienzo_t *f = lv_timer_get_user_data(t);
    uint32_t want = LV_MIN(READ_SLICE, f->rd.size - f->rd.len);
    size_t got = fread(f->rd.mem + f->rd.len, 1, want, f->rd.fp);
    f->rd.len += (uint32_t)got;
    bool end = got != want || f->rd.len == f->rd.size;
    while (!end && f->rd.next + sizeof(lz_chunk_t) <= f->rd.len) {
        lz_chunk_t c;
        memcpy(&c, f->rd.mem + f->rd.next, sizeof(c));
        if (memcmp(c.id, "JSON", 4) == 0 || c.len > MAX_CHUNK) {
            f->rd.len = f->rd.next;     /* the rest is the editor's */
            end = true;
        } else {
            f->rd.next += sizeof(c) + ((c.len + 3u) & ~3u);
        }
    }
    if (end) {
        design_build(f, f->rd.mem, f->rd.len, up_ms());
        load_stop(f);
        hint_show(f);
        look_apply(f);
    }
}

/* Starts reading f->design. False if there is nothing to read. */
static bool load_start(lienzo_t *f)
{
    load_stop(f);
    if (f->design <= 0) {
        return false;
    }
    char path[140];
    design_path(path, sizeof(path), f->design);
    FILE *fp = f->rd.fp = fopen(path, "rb");
    if (!fp) {
        return false;
    }
    f->rd.t0 = up_ms();
    f->rd.buf = malloc(READ_SLICE);     /* a FILE reads by little bits on its own */
    if (f->rd.buf) {
        setvbuf(fp, f->rd.buf, _IOFBF, READ_SLICE);
    }
    fseek(fp, 0, SEEK_END);
    long size = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    lz_head_t head;
    if (size > (long)sizeof(head) && size <= MAX_FILE && fread(&head, 1, sizeof(head), fp) == sizeof(head) &&
        memcmp(head.magic, "LNZ1", 4) == 0 && head.version == LZ_VERSION && (long)head.len == size &&
        (f->rd.mem = malloc((size_t)size)) != NULL) {
        memcpy(f->rd.mem, &head, sizeof(head));
        f->rd.size = (uint32_t)size;
        f->rd.len = f->rd.next = sizeof(head);
        f->rd.timer = lv_timer_create(load_step, 10, f);
    }
    if (!f->rd.timer) {
        load_stop(f);                   /* half a file: the page is still sending it */
        return false;
    }
    return true;
}

/* The dimmed background, the first time it is needed. */
static void dim_load(lienzo_t *f)
{
    if (f->dim_z && !f->dim.mem) {
        pic_read(f, f->dim_z, f->dim_len, &f->dim, NULL, NULL);
        free(f->dim_z);
        f->dim_z = NULL;
    }
}

/* -------------------------------------------------------------------------- */
/* Drawing                                                                    */
/* -------------------------------------------------------------------------- */

static const font_t *font_of(const lienzo_t *f, int id)
{
    for (int i = 0; i < f->nfonts; i++) {
        if (f->font[i].id == id) return &f->font[i];
    }
    return NULL;
}

static const glyph_t *glyph_of(const font_t *ft, uint32_t code)
{
    for (int i = 0; i < ft->n; i++) {
        if (ft->g[i].code == code) return &ft->g[i];
    }
    return NULL;
}

/* The object over what the element covers now, in the face's coordinates.
 * Moving it redraws what it left and what it took. */
static void el_place(el_t *e, int x0, int y0, int x1, int y1)
{
    bool same = e->ox == x0 && e->oy == y0 && lv_obj_get_style_width(e->obj, 0) == x1 - x0 &&
                lv_obj_get_style_height(e->obj, 0) == y1 - y0;
    e->ox = (int16_t)x0;
    e->oy = (int16_t)y0;
    if (!same) {
        lv_obj_set_pos(e->obj, x0, y0);
        lv_obj_set_size(e->obj, x1 - x0, y1 - y0);
    }
    lv_obj_invalidate(e->obj);
}

static int text_codes(const lienzo_t *f, const el_t *e, uint16_t *out)
{
    int n = 0;
    for (int i = 0; i < e->u.text.n; i++) {
        uint16_t c = e->tpl[i];
        if (c >= LZ_WORD && c < LZ_WORD + 0x800) {
            int id = c & 0xFF, k = data_word(&f->d, (c - LZ_WORD) >> 8);
            for (int j = 0; j < f->nlists && k >= 0; j++) {
                const list_t *l = &f->list[j];
                if (l->id != id || k >= l->n) {
                    continue;
                }
                size_t at = 0;
                for (int w = 0; w < k && at < l->len; w++) {
                    at += 1u + l->mem[at];
                }
                for (size_t q = 1; at < l->len && q <= l->mem[at] && at + q < l->len && n < MAX_CODES; q++) {
                    out[n++] = l->mem[at + q];
                }
                break;
            }
        } else if (c >= LZ_NUM && c < LZ_WORD) {
            char s[16];
            data_number(&f->d, c - LZ_NUM, s, sizeof(s));
            for (const char *q = s; *q && n < MAX_CODES; q++) {
                out[n++] = (uint8_t)*q;
            }
        } else if (n < MAX_CODES) {
            out[n++] = c;
        }
    }
    return n;
}

static int text_width(const font_t *ft, const el_t *e)
{
    int w = 0;
    for (int i = 0; i < e->nout; i++) {
        const glyph_t *g = glyph_of(ft, e->out[i]);
        if (g) w += g->adv + e->u.text.space;
    }
    return w - (e->nout ? e->u.text.space : 0);
}

static int text_left(const font_t *ft, const el_t *e)
{
    int w = text_width(ft, e);
    return e->u.text.x - (e->u.text.align == 1 ? w / 2 : (e->u.text.align == 2 ? w : 0));
}

static void text_update(lienzo_t *f, el_t *e, bool force)
{
    uint16_t now[MAX_CODES];
    int n = text_codes(f, e, now);
    const font_t *ft = font_of(f, e->u.text.font);
    if (!ft || (!force && n == e->nout && memcmp(now, e->out, (size_t)n * 2) == 0)) {
        return;
    }
    memcpy(e->out, now, (size_t)n * 2);
    e->nout = n;
    int pen = text_left(ft, e), x0 = 9999, y0 = 9999, x1 = -9999, y1 = -9999;
    for (int i = 0; i < n; i++) {
        const glyph_t *g = glyph_of(ft, now[i]);
        if (!g) continue;
        if (g->dsc.data) {
            x0 = LV_MIN(x0, pen + g->ox);
            y0 = LV_MIN(y0, e->u.text.y + g->oy);
            x1 = LV_MAX(x1, pen + g->ox + (int)g->dsc.header.w);
            y1 = LV_MAX(y1, e->u.text.y + g->oy + (int)g->dsc.header.h);
        }
        pen += g->adv + e->u.text.space;
    }
    if (x1 <= x0) {
        x0 = y0 = x1 = y1 = 0;
    }
    el_place(e, x0, y0, x1, y1);
}

static int hand_angle(const el_t *e)
{
    int v = e->value < 0 ? 0 : e->value;
    int a = e->u.hand.start + e->u.hand.sweep * v / 10000;
    a %= 3600;
    return a < 0 ? a + 3600 : a;
}

static void hand_place(el_t *e)
{
    const lz_hand_t *h = &e->u.hand;
    float a = (float)hand_angle(e) * 3.14159265f / 1800.0f, s = sinf(a), c = cosf(a);
    float x0 = 1e6f, y0 = 1e6f, x1 = -1e6f, y1 = -1e6f;
    for (int i = 0; i < 4; i++) {
        float dx = (float)((i & 1 ? (int)e->pics[0].dsc.header.w : 0) - h->ax);
        float dy = (float)((i & 2 ? (int)e->pics[0].dsc.header.h : 0) - h->ay);
        float x = dx * c - dy * s, y = dx * s + dy * c;
        x0 = LV_MIN(x0, x);  x1 = LV_MAX(x1, x);
        y0 = LV_MIN(y0, y);  y1 = LV_MAX(y1, y);
    }
    el_place(e, h->px + (int)floorf(x0) - 2, h->py + (int)floorf(y0) - 2,
             h->px + (int)ceilf(x1) + 3, h->py + (int)ceilf(y1) + 3);
}

static void el_update(lienzo_t *f, el_t *e, bool force)
{
    const lz_data_t *d = &f->d;
    int v = 0;
    switch (e->kind) {
    case E_TEXT:
        text_update(f, e, force);
        return;
    case E_HAND:
        v = data_value(d, e->u.hand.src);
        if (force || v != e->value) {
            e->value = v;
            hand_place(e);
        }
        return;
    case E_ARC: {
        const lz_arc_t *a = &e->u.arc;
        v = data_value(d, a->src);
        if (force || v != e->value) {
            e->value = v;
            int r = a->r + a->width / 2 + 2;
            el_place(e, a->cx - r, a->cy - r, a->cx + r, a->cy + r);
        }
        return;
    }
    case E_BAR:
        v = data_value(d, e->u.bar.src);
        if (force || v != e->value) {
            e->value = v;
            el_place(e, e->u.bar.x, e->u.bar.y, e->u.bar.x + e->u.bar.w, e->u.bar.y + e->u.bar.h);
        }
        return;
    case E_ISET:
        v = data_picture(d, e->u.iset.src, e->npics);
        break;
    case E_SPRITE:
        break;
    }
    if (force || v != e->value) {
        e->value = v;
        if (v >= 0) {
            const lv_image_dsc_t *p = &e->pics[v].dsc;
            el_place(e, e->px[0], e->px[1], e->px[0] + (int)p->header.w, e->px[1] + (int)p->header.h);
        } else {
            lv_obj_invalidate(e->obj);
        }
    }
}

static lv_opa_t mul(int a, int b)
{
    return (lv_opa_t)(a * b / 255);
}

static void el_draw(lv_event_t *ev)
{
    el_t *e = lv_event_get_user_data(ev);
    lienzo_t *f = e->f;
    lv_layer_t *layer = lv_event_get_layer(ev);
    lv_area_t c;
    lv_obj_get_coords(e->obj, &c);
    /* the face's own origin on the screen */
    int fx = c.x1 - e->ox, fy = c.y1 - e->oy;
    int opa = f->aod ? e->h.aod_opa : e->h.opa;

    if (e->kind == E_TEXT) {
        const font_t *ft = font_of(f, e->u.text.font);
        if (!ft) return;
        lv_draw_image_dsc_t d;
        lv_draw_image_dsc_init(&d);
        d.opa = (lv_opa_t)opa;
        d.recolor = lv_color_hex(e->u.text.col);
        int pen = text_left(ft, e);
        for (int i = 0; i < e->nout; i++) {
            const glyph_t *g = glyph_of(ft, e->out[i]);
            if (!g) continue;
            if (g->dsc.data) {
                lv_area_t a;
                a.x1 = fx + pen + g->ox;
                a.y1 = fy + e->u.text.y + g->oy;
                a.x2 = a.x1 + (int)g->dsc.header.w - 1;
                a.y2 = a.y1 + (int)g->dsc.header.h - 1;
                d.src = &g->dsc;
                lv_draw_image(layer, &d, &a);
            }
            pen += g->adv + e->u.text.space;
        }
        return;
    }

    if (e->kind == E_HAND || e->kind == E_ISET || e->kind == E_SPRITE) {
        if (e->value < 0) return;
        const lv_image_dsc_t *p = &e->pics[e->kind == E_ISET ? e->value : 0].dsc;
        lv_draw_image_dsc_t d;
        lv_draw_image_dsc_init(&d);
        d.src = p;
        d.opa = (lv_opa_t)opa;
        lv_area_t a = c;
        if (e->kind == E_HAND) {
            const lz_hand_t *h = &e->u.hand;
            d.rotation = hand_angle(e);
            d.pivot.x = h->ax;
            d.pivot.y = h->ay;
            d.antialias = 1;
            a.x1 = fx + h->px - h->ax;
            a.y1 = fy + h->py - h->ay;
        }
        a.x2 = a.x1 + (int)p->header.w - 1;
        a.y2 = a.y1 + (int)p->header.h - 1;
        lv_draw_image(layer, &d, &a);
        return;
    }

    if (e->kind == E_ARC) {
        const lz_arc_t *q = &e->u.arc;
        lv_draw_arc_dsc_t d;
        lv_draw_arc_dsc_init(&d);
        d.center.x = fx + q->cx;
        d.center.y = fy + q->cy;
        d.radius = (uint16_t)(q->r + q->width / 2);
        d.width = q->width;
        d.rounded = q->round;
        /* LVGL counts from three o'clock and wants the two ends in order */
        float from = (float)q->start / 10.0f - 90.0f, span = (float)q->sweep / 10.0f;
        for (int part = 0; part < 2; part++) {
            float s = part ? span * (float)e->value / 10000.0f : span;
            d.opa = part ? (lv_opa_t)opa : mul(opa, q->bg_opa);
            d.color = lv_color_hex(part ? q->col : q->bg);
            if (d.opa == 0 || fabsf(s) < 0.5f) continue;
            float a0 = s < 0 ? from + s : from, a1 = a0 + fabsf(s);
            while (a0 < 0) {
                a0 += 360.0f;
                a1 += 360.0f;
            }
            d.start_angle = a0;
            d.end_angle = a1;
            lv_draw_arc(layer, &d);
        }
        return;
    }

    const lz_bar_t *b = &e->u.bar;
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius = b->radius;
    if (b->bg_opa) {
        d.bg_color = lv_color_hex(b->bg);
        d.bg_opa = mul(opa, b->bg_opa);
        lv_draw_rect(layer, &d, &c);
    }
    lv_area_t a = c;
    if (b->up) {
        int len = b->h * e->value / 10000;
        a.y1 = a.y2 - LV_MAX(len, LV_MIN(b->radius * 2, b->h)) + 1;
    } else {
        int len = b->w * e->value / 10000;
        a.x2 = a.x1 + LV_MAX(len, LV_MIN(b->radius * 2, b->w)) - 1;
    }
    if (e->value > 0) {
        d.bg_color = lv_color_hex(b->col);
        d.bg_opa = (lv_opa_t)opa;
        lv_draw_rect(layer, &d, &a);
    }
}

static void show(lv_obj_t *o, bool on)
{
    if (on) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    else    lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

/* Lit or dimmed: the background and who is there. */
static void look_apply(lienzo_t *f)
{
    if (f->aod) {
        dim_load(f);
    }
    if (f->back) {
        const pic_t *p = f->aod ? &f->dim : &f->lit;
        if (p->mem) {
            lv_image_set_src(f->back, &p->dsc);
        }
        show(f->back, p->mem != NULL);
    }
    for (int i = 0; i < f->nels; i++) {
        el_t *e = f->el[i];
        show(e->obj, (e->h.flags & (f->aod ? LZ_AOD : LZ_LIT)) != 0);
        el_update(f, e, true);
    }
    if (f->hint) {
        lv_obj_set_style_text_color(f->hint, lv_color_hex(f->aod ? 0x3A3A3C : 0x8E8E93), 0);
    }
}

/* -------------------------------------------------------------------------- */
/* With no design                                                             */
/* -------------------------------------------------------------------------- */

static void hint_show(lienzo_t *f)
{
    if (f->loaded) {
        if (f->hint) {
            lv_obj_delete(f->hint);
            f->hint = NULL;
        }
        return;
    }
    if (!f->hint) {
        f->hint = lv_label_create(f->root);
        lv_obj_set_width(f->hint, W - 60);
        lv_label_set_long_mode(f->hint, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(f->hint, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_font(f->hint, aos_font_body, 0);
        lv_obj_center(f->hint);
    }
    lv_label_set_text_fmt(f->hint, "%02d:%02d\n\n%s\n\n%s.local/face_lienzo", aos_ui_hour(f->d.now.tm_hour),
                          f->d.now.tm_min, _("Dibujá tu esfera desde el portal"), aos_hal_device_name());
    lv_obj_set_style_text_color(f->hint, lv_color_hex(f->aod ? 0x3A3A3C : 0x8E8E93), 0);
}

/* -------------------------------------------------------------------------- */
/* Settings                                                                   */
/* -------------------------------------------------------------------------- */

static void cfg_path(char *out, size_t n)
{
    char dir[100];
    folder(dir, sizeof(dir));
    snprintf(out, n, "%s/" CFG_FILE, dir);
}

/* Reads the file; true if there is another design to open. */
static bool cfg_load(lienzo_t *f)
{
    int design = -1;
    char stamp[24] = "", path[140], txt[200];
    bool tap = false;
    f->cfg_ms = up_ms();
    cfg_path(path, sizeof(path));
    FILE *fp = fopen(path, "r");
    if (fp) {
        size_t got = fread(txt, 1, sizeof(txt) - 1, fp);
        fclose(fp);
        txt[got] = '\0';
        char *line = txt;
        while (line && *line) {
            char *next = strchr(line, '\n');
            if (next) *next++ = '\0';
            size_t n = strlen(line);
            if (n && line[n - 1] == '\r') line[n - 1] = '\0';
            if (strncmp(line, "diseno=", 7) == 0) {
                design = atoi(line + 7);
            } else if (strncmp(line, "sello=", 6) == 0) {
                snprintf(stamp, sizeof(stamp), "%s", line + 6);
            } else if (strncmp(line, "tocar=", 6) == 0) {
                tap = line[6] == '1';
            }
            line = next;
        }
    }
    if (design < 0) {
        return false;           /* not there, or being written right now: as it was */
    }
    f->tap = tap;
    if (design == f->design && strcmp(stamp, f->stamp) == 0) {
        return false;
    }
    f->design = design;
    snprintf(f->stamp, sizeof(f->stamp), "%s", stamp);
    return true;
}

static void design_open(lienzo_t *f)
{
    if (load_start(f)) {
        return;                 /* what was there stays until it is whole */
    }
    design_free(f);
    hint_show(f);
    look_apply(f);
}

/* The next design there is, round to the first. */
static bool design_next(lienzo_t *f)
{
    char dir[100], path[140];
    folder(dir, sizeof(dir));
    DIR *d = opendir(dir);
    int first = 0, next = 0;
    if (!d) {
        return false;
    }
    for (struct dirent *en; (en = readdir(d)) != NULL;) {
        int n = 0;
        const char *name = strstr(en->d_name, "lienzo_");
        const char *dot = strrchr(en->d_name, '.');
        if (name != en->d_name || !dot || strcmp(dot, ".lnz") != 0 || (n = atoi(name + 7)) <= 0) {
            continue;
        }
        if (!first || n < first) first = n;
        if (n > f->design && (!next || n < next)) next = n;
    }
    closedir(d);
    if (!next) next = first;
    if (!next || next == f->design) {
        return false;
    }
    f->design = next;
    cfg_path(path, sizeof(path));
    FILE *fp = fopen(path, "w");
    if (fp) {
        fprintf(fp, "diseno=%d\nsello=%s\ntocar=1\n", f->design, f->stamp);
        fclose(fp);
    }
    return true;
}

/* -------------------------------------------------------------------------- */
/* The contract                                                               */
/* -------------------------------------------------------------------------- */

static void *create(lv_obj_t *root)
{
    lienzo_t *f = lv_malloc_zeroed(sizeof(lienzo_t));
    if (!f) {
        return NULL;
    }
    f->root = root;
    f->design = -1;
    data_init(&f->d);
    cfg_load(f);
    f->last_sec = f->d.now.tm_sec;
    f->last_min = f->d.now.tm_min;
    design_open(f);
    return f;
}

static void refresh(void *ctx, const struct tm *now_in)
{
    (void)now_in;
    lienzo_t *f = ctx;
    if (!f) {
        return;
    }
    lz_data_t *d = &f->d;
    read_now(d);
    bool all = wx_poll(d);
    uint32_t t = up_ms();

    if (f->aod) {
        if (d->now.tm_min == f->last_min && !all) {
            return;
        }
        read_local(d);
    } else {
        if (t - f->cfg_ms >= CFG_EVERY_MS && (cfg_load(f) || (!f->loaded && !f->rd.timer && f->design > 0))) {
            design_open(f);
            return;
        }
        if (t - d->local_ms >= LOCAL_EVERY_MS) {
            read_local(d);
            all = true;
        }
        if (d->now.tm_sec == f->last_sec && !all) {
            return;
        }
    }
    if (f->hint && d->now.tm_min != f->last_min) {
        hint_show(f);
    }
    f->last_sec = d->now.tm_sec;
    f->last_min = d->now.tm_min;
    for (int i = 0; i < f->nels; i++) {
        if (f->el[i]->h.flags & (f->aod ? LZ_AOD : LZ_LIT)) {
            el_update(f, f->el[i], false);
        }
    }
    wx_maybe_fetch(d, f->weather, f->aod);
}

static void set_aod(void *ctx, bool aod)
{
    lienzo_t *f = ctx;
    if (!f || f->aod == aod) {
        return;
    }
    f->aod = aod;
    read_now(&f->d);
    read_local(&f->d);
    f->last_sec = f->d.now.tm_sec;
    f->last_min = f->d.now.tm_min;
    if (!aod && cfg_load(f)) {
        design_open(f);         /* a save from the page while it was dark */
        return;
    }
    if (f->hint) {
        hint_show(f);
    }
    look_apply(f);
}

static bool touch(void *ctx, aos_face_touch_t what, int x, int y)
{
    (void)x;
    (void)y;
    lienzo_t *f = ctx;
    if (!f || !f->tap || what != AOS_FACE_TOUCH_TAP || !design_next(f)) {
        return false;
    }
    design_open(f);
    return true;
}

static void destroy(void *ctx)
{
    lienzo_t *f = ctx;
    if (!f) {
        return;
    }
    if (f->d.req) {
        aos_hal_http_release(f->d.req);     /* the slots are the whole system's */
    }
    load_stop(f);
    design_free(f);
    lv_free(f);
}

static bool lienzo_get(aos_watchface_t *face)
{
    face->id      = FACE_ID;
    face->name    = N_("Lienzo");
    face->create  = create;
    face->refresh = refresh;
    face->set_aod = set_aod;
    face->destroy = destroy;
    face->flags   = AOS_FACE_FLAG_TOUCH;
    face->touch   = touch;
    return true;
}

AOS_FACE_ENTRY(lienzo_get);
