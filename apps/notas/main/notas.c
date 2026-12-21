/*
 * AmoledOS - Notas (notes and lists)
 *
 * Notes to read and lists to tick - the shopping list, the to-dos - written
 * in the app's portal page and carried on the wrist. The watch has no
 * keyboard, so it writes nothing but ticks: a touch ticks an item, another
 * unticks it, and "Limpiar tachados" deletes the ticked ones.
 *
 * Decisions worth writing down:
 *
 *   - One plain text file, <data>/notas.txt, read as Markdown (the format is
 *     in nt_doc.h). The page writes it whole; the watch only changes the
 *     bytes of what it ticks or clears, so whatever else the file holds,
 *     hand-written or not, survives the watch untouched.
 *   - Two writers, one file, no lock. What keeps them from undoing each
 *     other: a touch on the watch is not written at once but queued as an
 *     intention ("item 3 of Súper, which reads Pan, ticked"), and 0.4 s later
 *     the queue is applied to what is on the card AT THAT MOMENT, re-read if
 *     the page changed it, finding each item again by its text. The page
 *     does the same from its side: it downloads the file, applies the one
 *     change and uploads it. Both sides only lose a change if both write
 *     within the same fraction of a second.
 *   - The watch notices the page by the file's date and size every 2 s, as
 *     Sorteos does. A tick changes neither (one byte, and FAT dates go in
 *     steps of 2 s), so while the date is recent the file is also read and
 *     compared by its hash.
 *   - The watch writes to notas.txt.tmp and renames it over the file. If the
 *     watch dies between the two, the next open finds the .tmp and uses it.
 *   - The menu puts the last entry opened first, and the rest in the page's
 *     order.
 *   - Everything of any size is in PSRAM: the file, its parsed form (~100 KB
 *     at the limits) and the context.
 */
#include "aos_app.h"
#include "aos_theme.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_ui.h"
#include "aos_icon_ops.h"

#include "nt_doc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

/* -------------------------------------------------------------------------- */
/* Geometry. The app's root is 368 x 418 (the status bar takes 30). The touch  */
/* panel never reports below screen y=390, root y=360: what is tapped ends     */
/* above that, and the strip below only carries text.                          */

#define SCR_W           AOS_SCREEN_W
#define TOUCH_BOTTOM    360

#define HDR_H           54
#define BACK_X          8
#define BACK_Y          4
#define BACK_W          60
#define BACK_H          46
#define AA_W            60
#define TITLE_X         (BACK_X + BACK_W + 8)
#define TITLE_W         (SCR_W - TITLE_X - AA_W - 16)

#define LIST_Y          (HDR_H + 4)
#define MENU_Y          8
#define FOOT_Y          372
#define FOOT_H          24

#define ROW_X           8
#define ROW_W           (SCR_W - 2 * ROW_X)
#define ROW_GAP         6
#define ROW_PAD_Y       13
#define ROW_MIN_H       56
#define DOT_D           30
#define DOT_X           12
#define TEXT_X          54
#define TEXT_W          (ROW_W - TEXT_X - 14)

#define CARD_H          76
#define CARD_ICON_D     44

#define MAX_ROWS        200         /* rows built in one list */
#define MAX_OPS         32
#define FRAME_MS        40
#define FLUSH_MS        400         /* a burst of taps is one write */
#define CHECK_MS        2000
#define HASH_EVERY_MS   10000
#define RECENT_S        5
#define ARM_MS          3000        /* "Limpiar tachados" waits this for the second tap */
#define NOTE_MAX        (16 * 1024)

enum { VIEW_MENU, VIEW_LIST, VIEW_NOTE };
enum { OP_SET, OP_CLEAR };

typedef struct {
    uint8_t kind;
    bool    done;                   /* OP_SET: the state wanted */
    int16_t entry;                  /* where it was when tapped */
    int16_t item;
    char    title[ND_TITLE_MAX];
    char    text[ND_ITEM_MAX];
} nt_op_t;

typedef struct {
    /* the file */
    nd_doc_t   *doc;
    char       *buf;                /* ND_FILE_MAX + 1 */
    size_t      len;
    bool        too_big;            /* read only part of it: never written back */
    bool        exists;
    char        path[160];
    char        tmp[168];
    time_t      mtime;
    off_t       size;
    uint32_t    hash;
    uint32_t    checked_ms;
    uint32_t    hashed_ms;

    /* what is shown */
    int         view;
    int         open_idx;           /* index in the doc */
    char        open_title[ND_TITLE_MAX];
    bool        big;                /* the larger font */
    int         order[ND_MAX_ENTRIES];
    int         n_order;

    lv_obj_t   *page;
    lv_obj_t   *scroll;
    lv_obj_t   *lbl_title;
    lv_obj_t   *lbl_foot;
    lv_obj_t   *btn_clear, *lbl_clear;
    lv_obj_t  **row;                /* MAX_ROWS each */
    lv_obj_t  **dot;
    lv_obj_t  **tick;
    lv_obj_t  **text;
    bool       *row_done;
    int         n_rows;
    uint32_t    clear_armed_ms;     /* 0 = not armed */
    char       *note;               /* NOTE_MAX */

    /* what the touches left for the timer */
    nt_op_t     ops[MAX_OPS];
    int         n_ops;
    uint32_t    dirty_ms;
    int         want_open;          /* menu position, -1 none */
    bool        want_menu;
    bool        want_big;
    bool        closing;

    lv_timer_t *timer;
} nt_t;

static nt_t *S;

/* -------------------------------------------------------------------------- */
/* Memory                                                                      */

static void *nt_alloc(size_t n)
{
#ifdef ESP_PLATFORM
    void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    void *p = malloc(n);
#endif
    if (p) {
        memset(p, 0, n);
    }
    return p;
}

static void nt_free(void *p)
{
#ifdef ESP_PLATFORM
    heap_caps_free(p);
#else
    free(p);
#endif
}

/* -------------------------------------------------------------------------- */
/* Small helpers                                                               */

static lv_obj_t *plain(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static lv_obj_t *label(lv_obj_t *parent, const char *text, const lv_font_t *font,
                       lv_color_t color)
{
    lv_obj_t *l = aos_label(parent, text, font, color);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

static lv_obj_t *flat_button(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h,
                             lv_color_t color, const lv_font_t *font, const char *text,
                             lv_event_cb_t cb, void *ud, lv_obj_t **out_label)
{
    lv_obj_t *btn = plain(parent);
    lv_obj_set_size(btn, w, h);
    lv_obj_set_pos(btn, x, y);
    lv_obj_set_style_radius(btn, 14, 0);
    lv_obj_set_style_bg_color(btn, color, 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_60, LV_STATE_PRESSED);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, ud);
    lv_obj_t *l = label(btn, text, font, AOS_C_TEXT);
    lv_obj_center(l);
    if (out_label) {
        *out_label = l;
    }
    return btn;
}

static const lv_font_t *text_font(void)
{
    return S->big ? aos_font_title : aos_font_body;
}

static const char *title_of(const nd_entry_t *en)
{
    return en->title[0] ? en->title : _("Sin título");
}

/* A copy of s the fonts can draw, in a static buffer: one call at a time. */
static const char *shown(const char *s)
{
    static char b[ND_ITEM_MAX];
    snprintf(b, sizeof b, "%s", s);
    nd_fold(b);
    return b;
}

/* -------------------------------------------------------------------------- */
/* The file                                                                    */

static void remember_stat(void)
{
    struct stat st;
    if (stat(S->path, &st) == 0) {
        S->exists = true;
        S->mtime  = st.st_mtime;
        S->size   = st.st_size;
    } else {
        S->exists = false;
        S->mtime  = 0;
        S->size   = -1;
    }
}

/* Reads the file into buf and parses it. */
static void load_file(void)
{
    S->len     = 0;
    S->too_big = false;
    FILE *f = fopen(S->path, "rb");
    if (!f) {
        /* the watch died between writing the temporary and renaming it */
        f = fopen(S->tmp, "rb");
        if (f) {
            fclose(f);
            if (rename(S->tmp, S->path) == 0) {
                aos_hal_log("notas", "recovered notas.txt from its .tmp");
            }
            f = fopen(S->path, "rb");
        }
    }
    if (f) {
        size_t got = fread(S->buf, 1, ND_FILE_MAX, f);
        char extra;
        if (got == ND_FILE_MAX && fread(&extra, 1, 1, f) == 1) {
            S->too_big = true;
        }
        fclose(f);
        S->len = got;
    }
    S->buf[S->len] = '\0';
    remember_stat();
    S->hash      = nd_hash(S->buf, S->len);
    S->hashed_ms = lv_tick_get();
    nd_parse(S->doc, S->buf, S->len);
    aos_hal_log("notas", "%d entries, %d items, %u bytes%s%s", S->doc->n_entries,
                S->doc->n_items, (unsigned)S->len, S->doc->truncated ? " (some did not fit)" : "",
                S->too_big ? " (file too big: read only)" : "");
}

static bool write_file(void)
{
    if (S->too_big) {
        return false;
    }
    FILE *f = fopen(S->tmp, "wb");
    if (!f) {
        aos_hal_log("notas", "cannot write %s", S->tmp);
        return false;
    }
    bool ok = fwrite(S->buf, 1, S->len, f) == S->len;
    ok = (fclose(f) == 0) && ok;
    if (ok) {
        remove(S->path);            /* FAT's rename does not replace */
        ok = rename(S->tmp, S->path) == 0;
    }
    if (!ok) {
        remove(S->tmp);
        aos_hal_log("notas", "write failed");
        return false;
    }
    remember_stat();
    S->hash      = nd_hash(S->buf, S->len);
    S->hashed_ms = lv_tick_get();
    return true;
}

/* Did someone else change the file since it was read or written here? */
static bool file_changed(uint32_t now)
{
    struct stat st;
    bool   ex = stat(S->path, &st) == 0;
    time_t mt = ex ? st.st_mtime : 0;
    off_t  sz = ex ? st.st_size : -1;
    if (!ex) {
        /* between the page's delete and its write, or the .tmp of a cut write:
         * nothing to reload from; keep what is shown */
        return false;
    }
    if (ex != S->exists || mt != S->mtime || sz != S->size) {
        return true;
    }
    /* same date and size: a tick changes neither, and FAT dates go in steps of
     * two seconds. Compare the contents while the date is recent, and now and
     * then anyway, in case the clocks do not agree. */
    long age = (long)(time(NULL) - mt);
    if ((age > -RECENT_S && age < RECENT_S) || (uint32_t)(now - S->hashed_ms) >= HASH_EVERY_MS) {
        S->hashed_ms = now;
        FILE *f = fopen(S->path, "rb");
        if (!f) {
            return false;
        }
        uint32_t h = 2166136261u;
        size_t   total = 0;
        char     chunk[512];
        size_t   n;
        while ((n = fread(chunk, 1, sizeof chunk, f)) > 0 && total < ND_FILE_MAX) {
            for (size_t i = 0; i < n; i++) {
                h = (h ^ (uint8_t)chunk[i]) * 16777619u;
            }
            total += n;
        }
        fclose(f);
        if (total <= ND_FILE_MAX && h != S->hash) {
            return true;
        }
    }
    return false;
}

/* The first time, an example of each, so the watch shows what it does. */
static void seed_file(void)
{
    int32_t seeded = 0;
    if (S->exists || (aos_hal_pref_get_i32("nt_seeded", &seeded) && seeded)) {
        return;
    }
    char name[48];
    snprintf(name, sizeof name, "%s", aos_hal_device_name());
    S->len = (size_t)snprintf(S->buf, ND_FILE_MAX,
        "# list: %s\n- [ ] %s\n- [ ] %s\n- [x] %s\n- [ ] %s\n- [ ] %s\n\n"
        "# note: %s\n%s\n\n%s\n%s.local/notas\n",
        _("Súper"), _("Leche"), _("Pan"), _("Yerba"), _("Tomates"), _("Café"),
        _("Cómo se usa"),
        _("Tocá un ítem de una lista para tacharlo, y otra vez para destacharlo."),
        _("Las notas y las listas se escriben en el portal:"), name);
    if (write_file()) {
        aos_hal_pref_set_i32("nt_seeded", 1);
        nd_parse(S->doc, S->buf, S->len);
    }
}

/* -------------------------------------------------------------------------- */
/* Finding things again after the file changed                                 */

static int find_entry(const char *title, int hint, bool is_list)
{
    nd_doc_t *d = S->doc;
    if (hint >= 0 && hint < d->n_entries && d->entry[hint].is_list == is_list &&
        strcmp(d->entry[hint].title, title) == 0) {
        return hint;
    }
    for (int i = 0; i < d->n_entries; i++) {
        if (d->entry[i].is_list == is_list && strcmp(d->entry[i].title, title) == 0) {
            return i;
        }
    }
    return -1;
}

static int find_item(int e, int hint, const char *text)
{
    const nd_entry_t *en = &S->doc->entry[e];
    nd_item_t *it = nd_items(S->doc, e);
    if (hint >= 0 && hint < en->n_items && strcmp(it[hint].text, text) == 0) {
        return hint;
    }
    for (int i = 0; i < en->n_items; i++) {
        if (strcmp(it[i].text, text) == 0) {
            return i;
        }
    }
    return -1;
}

/* -------------------------------------------------------------------------- */
/* The views                                                                   */

static void open_cb(lv_event_t *e);
static void row_cb(lv_event_t *e);
static void clear_cb(lv_event_t *e);
static void back_cb(lv_event_t *e);
static void big_cb(lv_event_t *e);

static lv_obj_t *make_scroll(int32_t y, int32_t h)
{
    lv_obj_t *s = plain(S->page);
    lv_obj_set_pos(s, 0, y);
    lv_obj_set_size(s, SCR_W, h);
    lv_obj_add_flag(s, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(s, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_bg_color(s, AOS_C_DIM, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(s, LV_OPA_60, LV_PART_SCROLLBAR);
    lv_obj_set_style_width(s, 4, LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(s, 2, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_right(s, 3, LV_PART_SCROLLBAR);
    return s;
}

static void make_foot(void)
{
    S->lbl_foot = aos_label_boxed(S->page, "", aos_font_small, AOS_C_DIM, SCR_W - 60, FOOT_H);
    lv_obj_set_pos(S->lbl_foot, 30, FOOT_Y);
    lv_label_set_long_mode(S->lbl_foot, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_remove_flag(S->lbl_foot, LV_OBJ_FLAG_CLICKABLE);
}

/* The order of the menu: the last one opened first, the rest as in the file. */
static void compute_order(void)
{
    char last[ND_TITLE_MAX] = "";
    int32_t last_list = -1;
    aos_hal_pref_get_str("nt_last", last, sizeof last);
    aos_hal_pref_get_i32("nt_last_list", &last_list);
    int first = -1;
    if (last_list >= 0) {
        first = find_entry(last, -1, last_list != 0);
    }
    S->n_order = 0;
    if (first >= 0) {
        S->order[S->n_order++] = first;
    }
    for (int i = 0; i < S->doc->n_entries; i++) {
        if (i != first) {
            S->order[S->n_order++] = i;
        }
    }
}

static void entry_summary(int e, char *out, size_t n)
{
    const nd_entry_t *en = &S->doc->entry[e];
    if (en->is_list) {
        if (en->n_items == 0) {
            snprintf(out, n, "%s", _("Lista vacía"));
        } else if (en->n_done == en->n_items) {
            snprintf(out, n, _("Todo tachado (%d)"), en->n_items);
        } else {
            snprintf(out, n, _("Quedan %d de %d"), en->n_items - en->n_done, en->n_items);
        }
        return;
    }
    /* a note: its first line */
    size_t s = en->body_start, x = s;
    while (x < en->body_end && S->buf[x] != '\n' && S->buf[x] != '\r') {
        x++;
    }
    if (x == s) {
        snprintf(out, n, "%s", _("Nota vacía"));
        return;
    }
    if (S->buf[s] == '\\' && s + 1 < x && S->buf[s + 1] == '#') {
        s++;
    }
    size_t len = x - s;
    if (len > n - 1) {
        len = n - 1;
        while (len > 0 && ((unsigned char)S->buf[s + len] & 0xC0) == 0x80) {
            len--;
        }
    }
    memcpy(out, S->buf + s, len);
    out[len] = '\0';
    nd_fold(out);
}

static void build_menu(void)
{
    compute_order();
    S->scroll = make_scroll(MENU_Y, TOUCH_BOTTOM - MENU_Y);
    make_foot();
    char addr[96];
    snprintf(addr, sizeof addr, "%s.local/notas", aos_hal_device_name());
    lv_label_set_text(S->lbl_foot, addr);

    if (S->doc->n_entries == 0) {
        char msg[200];
        snprintf(msg, sizeof msg, "%s\n\n%s\n%s", _("Todavía no hay notas ni listas."),
                 _("Escribilas desde el portal:"), addr);
        lv_obj_t *l = aos_label_boxed(S->scroll, msg, aos_font_body, AOS_C_TEXT, SCR_W - 40, 260);
        lv_obj_set_pos(l, 20, 60);
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
        return;
    }

    int32_t y = 0;
    for (int k = 0; k < S->n_order; k++) {
        const nd_entry_t *en = &S->doc->entry[S->order[k]];
        lv_obj_t *card = plain(S->scroll);
        lv_obj_set_pos(card, ROW_X, y);
        lv_obj_set_size(card, ROW_W, CARD_H);
        lv_obj_set_style_radius(card, 18, 0);
        lv_obj_set_style_bg_color(card, AOS_C_CARD, 0);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(card, AOS_C_CARD2, LV_STATE_PRESSED);
        lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(card, open_cb, LV_EVENT_CLICKED, (void *)(intptr_t)k);

        bool all_done = en->is_list && en->n_items > 0 && en->n_done == en->n_items;
        lv_obj_t *ic = plain(card);
        lv_obj_set_size(ic, CARD_ICON_D, CARD_ICON_D);
        lv_obj_set_pos(ic, 14, (CARD_H - CARD_ICON_D) / 2);
        lv_obj_set_style_radius(ic, en->is_list ? LV_RADIUS_CIRCLE : 10, 0);
        lv_obj_set_style_bg_color(ic, !en->is_list ? lv_color_hex(0xE0A526)
                                      : all_done ? AOS_C_GREEN : AOS_C_ACCENT, 0);
        lv_obj_set_style_bg_opa(ic, LV_OPA_COVER, 0);
        lv_obj_t *g = label(ic, en->is_list ? LV_SYMBOL_OK : LV_SYMBOL_FILE, aos_font_body,
                            en->is_list ? AOS_C_TEXT : lv_color_hex(0x2A1C00));
        lv_obj_center(g);

        lv_obj_t *t = aos_label_boxed(card, shown(title_of(en)), aos_font_body, AOS_C_TEXT,
                                      ROW_W - 86, lv_font_get_line_height(aos_font_body));
        lv_obj_set_pos(t, 72, 12);
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_remove_flag(t, LV_OBJ_FLAG_CLICKABLE);

        char sum[ND_ITEM_MAX];
        entry_summary(S->order[k], sum, sizeof sum);
        lv_obj_t *u = aos_label_boxed(card, sum, aos_font_small, AOS_C_DIM, ROW_W - 86,
                                      lv_font_get_line_height(aos_font_small));
        lv_obj_set_pos(u, 72, 44);
        lv_label_set_long_mode(u, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_align(u, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_remove_flag(u, LV_OBJ_FLAG_CLICKABLE);

        y += CARD_H + ROW_GAP;
    }
    /* room under the last one, so it can be scrolled clear of the edge */
    lv_obj_t *pad = plain(S->scroll);
    lv_obj_set_pos(pad, 0, y);
    lv_obj_set_size(pad, 1, 20);
}

static void build_header(const char *title)
{
    flat_button(S->page, BACK_X, BACK_Y, BACK_W, BACK_H, AOS_C_CARD, aos_font_body,
                LV_SYMBOL_LEFT, back_cb, NULL, NULL);
    /* the 28 px font if the title fits in it, else the 20 px one, then dots */
    const char *t = shown(title);
    const lv_font_t *font = aos_font_title;
    lv_point_t sz;
    lv_text_get_size(&sz, t, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    if (sz.x > TITLE_W) {
        font = aos_font_body;
    }
    int32_t lh = lv_font_get_line_height(font);
    S->lbl_title = aos_label_boxed(S->page, t, font, AOS_C_TEXT, TITLE_W, lh);
    lv_obj_set_pos(S->lbl_title, TITLE_X, BACK_Y + (BACK_H - lh) / 2);
    lv_label_set_long_mode(S->lbl_title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_remove_flag(S->lbl_title, LV_OBJ_FLAG_CLICKABLE);
    flat_button(S->page, SCR_W - AA_W - 8, BACK_Y, AA_W, BACK_H,
                S->big ? AOS_C_ACCENT : AOS_C_CARD, aos_font_body, "Aa", big_cb, NULL, NULL);
}

static void paint_row(int i)
{
    bool done = S->row_done[i];
    lv_obj_set_style_bg_color(S->dot[i], done ? AOS_C_GREEN : AOS_C_BG, 0);
    lv_obj_set_style_border_color(S->dot[i], done ? AOS_C_GREEN : AOS_C_DIM, 0);
    if (done) {
        lv_obj_remove_flag(S->tick[i], LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(S->tick[i], LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_set_style_text_color(S->text[i], done ? AOS_C_DIM : AOS_C_TEXT, 0);
    lv_obj_set_style_text_decor(S->text[i], done ? LV_TEXT_DECOR_STRIKETHROUGH
                                                 : LV_TEXT_DECOR_NONE, 0);
}

static void list_foot(void)
{
    const nd_entry_t *en = &S->doc->entry[S->open_idx];
    int left = 0;
    for (int i = 0; i < S->n_rows; i++) {
        left += !S->row_done[i];
    }
    char buf[96];
    if (en->n_items == 0) {
        snprintf(buf, sizeof buf, "%s", _("Lista vacía: agregá ítems en el portal"));
    } else if (left == 0) {
        snprintf(buf, sizeof buf, "%s", _("¡Todo tachado!"));
    } else {
        snprintf(buf, sizeof buf, _("Quedan %d de %d"), left, en->n_items);
    }
    lv_label_set_text(S->lbl_foot, buf);
}

static void paint_clear(uint32_t now)
{
    if (!S->btn_clear) {
        return;
    }
    int done = 0;
    for (int i = 0; i < S->n_rows; i++) {
        done += S->row_done[i];
    }
    bool armed = S->clear_armed_ms && (uint32_t)(now - S->clear_armed_ms) < ARM_MS;
    if (!armed) {
        S->clear_armed_ms = 0;
    }
    char buf[96];
    if (armed) {
        snprintf(buf, sizeof buf, done == 1 ? _("¿Borrar 1? Tocá otra vez") : _("¿Borrar %d? Tocá otra vez"), done);
    } else {
        snprintf(buf, sizeof buf, _("Limpiar tachados (%d)"), done);
    }
    lv_label_set_text(S->lbl_clear, buf);
    lv_obj_set_style_bg_color(S->btn_clear, armed ? AOS_C_RED : AOS_C_CARD2, 0);
    if (done == 0) {
        lv_obj_add_flag(S->btn_clear, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(S->btn_clear, LV_OBJ_FLAG_HIDDEN);
    }
}

static void build_list(void)
{
    const nd_entry_t *en = &S->doc->entry[S->open_idx];
    build_header(title_of(en));
    S->scroll = make_scroll(LIST_Y, TOUCH_BOTTOM - LIST_Y);
    make_foot();

    const lv_font_t *font = text_font();
    nd_item_t *it = nd_items(S->doc, S->open_idx);
    S->n_rows = en->n_items < MAX_ROWS ? en->n_items : MAX_ROWS;
    int32_t y = 0;
    for (int i = 0; i < S->n_rows; i++) {
        const char *txt = it[i].text[0] ? shown(it[i].text) : "-";
        lv_point_t sz;
        lv_text_get_size(&sz, txt, font, 0, 0, TEXT_W, LV_TEXT_FLAG_NONE);
        int32_t h = sz.y + 2 * ROW_PAD_Y;
        if (h < ROW_MIN_H) {
            h = ROW_MIN_H;
        }
        lv_obj_t *row = plain(S->scroll);
        lv_obj_set_pos(row, ROW_X, y);
        lv_obj_set_size(row, ROW_W, h);
        lv_obj_set_style_radius(row, 16, 0);
        lv_obj_set_style_bg_color(row, AOS_C_CARD, 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(row, AOS_C_CARD2, LV_STATE_PRESSED);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(row, row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);

        lv_obj_t *dot = plain(row);
        lv_obj_set_size(dot, DOT_D, DOT_D);
        int32_t first_line = lv_font_get_line_height(font);
        int32_t dy = ROW_PAD_Y + (first_line - DOT_D) / 2;
        if (h == ROW_MIN_H && sz.y <= first_line) {
            dy = (h - DOT_D) / 2;
        }
        lv_obj_set_pos(dot, DOT_X, dy);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(dot, 3, 0);
        lv_obj_set_style_border_opa(dot, LV_OPA_COVER, 0);
        lv_obj_t *tick = label(dot, LV_SYMBOL_OK, aos_font_small, AOS_C_BG);
        lv_obj_center(tick);

        lv_obj_t *t = aos_label_boxed(row, txt, font, AOS_C_TEXT, TEXT_W, sz.y);
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_set_pos(t, TEXT_X, (h - sz.y) / 2);
        lv_obj_remove_flag(t, LV_OBJ_FLAG_CLICKABLE);

        S->row[i]      = row;
        S->dot[i]      = dot;
        S->tick[i]     = tick;
        S->text[i]     = t;
        S->row_done[i] = it[i].done;
        paint_row(i);
        y += h + ROW_GAP;
    }
    if (en->n_items > MAX_ROWS) {
        char buf[80];
        snprintf(buf, sizeof buf, _("y %d más: el reloj muestra %d"), en->n_items - MAX_ROWS, MAX_ROWS);
        lv_obj_t *l = aos_label_boxed(S->scroll, buf, aos_font_small, AOS_C_DIM, ROW_W, 30);
        lv_obj_set_pos(l, ROW_X, y);
        y += 36;
    }

    S->btn_clear = flat_button(S->scroll, ROW_X + 20, y + 8, ROW_W - 40, 54, AOS_C_CARD2,
                               aos_font_body, "", clear_cb, NULL, &S->lbl_clear);
    lv_obj_t *pad = plain(S->scroll);
    lv_obj_set_pos(pad, 0, y + 8 + 54);
    lv_obj_set_size(pad, 1, 24);
    S->clear_armed_ms = 0;
    paint_clear(lv_tick_get());
    list_foot();
}

static void build_note(void)
{
    const nd_entry_t *en = &S->doc->entry[S->open_idx];
    build_header(title_of(en));
    S->scroll = make_scroll(LIST_Y, TOUCH_BOTTOM - LIST_Y);
    make_foot();

    size_t n = nd_note_text(S->doc, S->open_idx, S->buf, S->note, NOTE_MAX);
    nd_fold(S->note);
    if (n == 0) {
        snprintf(S->note, NOTE_MAX, "%s", _("(nota vacía)"));
    }
    lv_obj_t *t = aos_label(S->scroll, S->note, text_font(), n ? AOS_C_TEXT : AOS_C_DIM);
    lv_obj_set_width(t, SCR_W - 36);
    lv_obj_set_pos(t, 18, 6);
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_line_space(t, S->big ? 6 : 5, 0);
    lv_obj_remove_flag(t, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_pad_bottom(t, 40, 0);
    if (n >= NOTE_MAX - 1) {
        aos_ui_toast(_("La nota es muy larga: se ve el principio"), 2000);
    }
}

/* Builds the current view again; a list or note keeps its scroll. */
static void rebuild(bool keep_scroll)
{
    int32_t y = (keep_scroll && S->scroll) ? lv_obj_get_scroll_y(S->scroll) : 0;
    lv_obj_clean(S->page);
    S->scroll = S->lbl_title = S->lbl_foot = S->btn_clear = S->lbl_clear = NULL;
    S->n_rows = 0;
    switch (S->view) {
    case VIEW_LIST: build_list(); break;
    case VIEW_NOTE: build_note(); break;
    default:        build_menu(); break;
    }
    if (y > 0) {
        lv_obj_update_layout(S->scroll);
        lv_obj_scroll_to_y(S->scroll, y, LV_ANIM_OFF);
    }
}

/* After the file was read again: the open entry, found by its title, or by
 * its place if it was renamed; gone, back to the menu. */
static void after_reload(void)
{
    if (S->view != VIEW_MENU) {
        bool list = S->view == VIEW_LIST;
        int e = find_entry(S->open_title, S->open_idx, list);
        if (e < 0 && S->open_idx < S->doc->n_entries &&
            S->doc->entry[S->open_idx].is_list == list) {
            e = S->open_idx;    /* renamed */
        }
        if (e < 0) {
            S->view = VIEW_MENU;
            aos_ui_toast(_("La borraron desde el portal"), 1500);
        } else {
            S->open_idx = e;
            snprintf(S->open_title, sizeof S->open_title, "%s", S->doc->entry[e].title);
        }
    }
    rebuild(true);
}

static void open_entry(int doc_idx)
{
    const nd_entry_t *en = &S->doc->entry[doc_idx];
    S->open_idx = doc_idx;
    snprintf(S->open_title, sizeof S->open_title, "%s", en->title);
    S->view = en->is_list ? VIEW_LIST : VIEW_NOTE;
    aos_hal_pref_set_str("nt_last", en->title);
    aos_hal_pref_set_i32("nt_last_list", en->is_list ? 1 : 0);
    rebuild(false);
}

/* -------------------------------------------------------------------------- */
/* Applying the touches to the file                                            */

static void flush_ops(void)
{
    if (S->n_ops == 0) {
        return;
    }
    bool reloaded = false;
    if (file_changed(lv_tick_get())) {
        load_file();
        reloaded = true;
    }
    bool wrote = false, missed = false, cleared = false;
    for (int k = 0; k < S->n_ops; k++) {
        cleared = cleared || S->ops[k].kind == OP_CLEAR;
    }
    for (int k = 0; k < S->n_ops; k++) {
        nt_op_t *op = &S->ops[k];
        int e = find_entry(op->title, op->entry, true);
        if (e < 0) {
            missed = true;
            continue;
        }
        if (op->kind == OP_CLEAR) {
            int n = nd_clear_done(S->doc, e, S->buf, &S->len);
            if (n > 0) {
                wrote = true;
                aos_hal_log("notas", "cleared %d ticked items", n);
            }
        } else {
            int i = find_item(e, op->item, op->text);
            if (i < 0) {
                missed = true;
                continue;
            }
            if (nd_items(S->doc, e)[i].done == op->done) {
                continue;
            }
            if (!nd_toggle(S->doc, e, i, S->buf, &S->len, ND_FILE_MAX)) {
                missed = true;
                continue;
            }
            wrote = true;
        }
        S->buf[S->len] = '\0';
        nd_parse(S->doc, S->buf, S->len);
    }
    S->n_ops = 0;
    if (wrote && !write_file()) {
        if (S->closing) {
            return;
        }
        aos_ui_toast(_("No se pudo guardar en la tarjeta"), 2000);
        load_file();
        reloaded = true;
    }
    if (S->closing) {
        return;     /* destroy(): the file is written, the screen is going */
    }
    if (reloaded || missed || cleared) {
        after_reload();
    } else if (S->view == VIEW_LIST) {
        list_foot();
    }
}

/* Called from a touch, so it never flushes: the flush may rebuild the
 * screen, which would delete the object being clicked. The caller checks
 * there is room first. */
static void queue_op(int kind, int item, bool done)
{
    nt_op_t *op = &S->ops[S->n_ops++];
    memset(op, 0, sizeof *op);
    op->kind  = (uint8_t)kind;
    op->done  = done;
    op->entry = (int16_t)S->open_idx;
    op->item  = (int16_t)item;
    snprintf(op->title, sizeof op->title, "%s", S->open_title);
    if (kind == OP_SET) {
        snprintf(op->text, sizeof op->text, "%s", nd_items(S->doc, S->open_idx)[item].text);
    }
    S->dirty_ms = lv_tick_get();
}

/* -------------------------------------------------------------------------- */
/* Touches. They only change what is drawn and leave a note for the timer:     */
/* anything that rebuilds the screen would delete the object being clicked.    */

static void open_cb(lv_event_t *e)
{
    if (S && !S->closing) {
        S->want_open = (int)(intptr_t)lv_event_get_user_data(e);
    }
}

static void row_cb(lv_event_t *e)
{
    if (!S || S->closing || S->view != VIEW_LIST) {
        return;
    }
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= S->n_rows || S->n_ops >= MAX_OPS) {
        return;     /* 32 touches in 0.4 s: the next frame writes them */
    }
    S->row_done[i] = !S->row_done[i];
    paint_row(i);
    queue_op(OP_SET, i, S->row_done[i]);
    S->clear_armed_ms = 0;
    paint_clear(lv_tick_get());
    list_foot();
    aos_hal_beep(S->row_done[i] ? 1760 : 1180, 12);
}

static void clear_cb(lv_event_t *e)
{
    (void)e;
    if (!S || S->closing || S->view != VIEW_LIST || S->n_ops >= MAX_OPS) {
        return;
    }
    uint32_t now = lv_tick_get();
    if (S->clear_armed_ms && (uint32_t)(now - S->clear_armed_ms) < ARM_MS) {
        S->clear_armed_ms = 0;
        queue_op(OP_CLEAR, -1, false);
        S->dirty_ms = now - FLUSH_MS;       /* now, not in a while */
        aos_hal_beep(660, 40);
        return;
    }
    S->clear_armed_ms = now ? now : 1;
    paint_clear(now);
}

static void back_cb(lv_event_t *e)
{
    (void)e;
    if (S && !S->closing) {
        S->want_menu = true;
    }
}

static void big_cb(lv_event_t *e)
{
    (void)e;
    if (S && !S->closing) {
        S->want_big = true;
    }
}

/* -------------------------------------------------------------------------- */

static void frame_cb(lv_timer_t *timer)
{
    (void)timer;
    if (!S || S->closing) {
        return;
    }
    uint32_t now = lv_tick_get();

    if (S->n_ops && (uint32_t)(now - S->dirty_ms) >= FLUSH_MS) {
        flush_ops();
    }
    if (S->want_menu) {
        S->want_menu = false;
        flush_ops();
        if (S->view != VIEW_MENU) {
            S->view = VIEW_MENU;
            rebuild(false);
        }
    }
    if (S->want_open >= 0) {
        int k = S->want_open;
        S->want_open = -1;
        if (S->view == VIEW_MENU && k < S->n_order) {
            open_entry(S->order[k]);
        }
    }
    if (S->want_big) {
        S->want_big = false;
        flush_ops();
        S->big = !S->big;
        aos_hal_pref_set_i32("nt_big", S->big);
        rebuild(true);
    }
    if (S->view == VIEW_LIST && S->clear_armed_ms &&
        (uint32_t)(now - S->clear_armed_ms) >= ARM_MS) {
        paint_clear(now);
    }

    if (S->n_ops == 0 && (uint32_t)(now - S->checked_ms) >= CHECK_MS) {
        S->checked_ms = now;
        if (file_changed(now)) {
            aos_hal_log("notas", "the file changed, reloading");
            load_file();
            after_reload();
        }
    }
}

/* -------------------------------------------------------------------------- */

static void destroy(aos_app_t *self, void *inst);

static void *create(aos_app_t *self, lv_obj_t *root)
{
    (void)self;
    S = nt_alloc(sizeof(nt_t));
    if (!S) {
        return NULL;
    }
    S->doc      = nt_alloc(sizeof(nd_doc_t));
    S->buf      = nt_alloc(ND_FILE_MAX + 1);
    S->note     = nt_alloc(NOTE_MAX);
    S->row      = nt_alloc(MAX_ROWS * sizeof(lv_obj_t *));
    S->dot      = nt_alloc(MAX_ROWS * sizeof(lv_obj_t *));
    S->tick     = nt_alloc(MAX_ROWS * sizeof(lv_obj_t *));
    S->text     = nt_alloc(MAX_ROWS * sizeof(lv_obj_t *));
    S->row_done = nt_alloc(MAX_ROWS * sizeof(bool));
    if (!S->doc || !S->buf || !S->note || !S->row || !S->dot || !S->tick || !S->text ||
        !S->row_done) {
        aos_hal_log("notas", "no memory");
        destroy(self, S);
        return NULL;
    }
    const char *data = aos_hal_path_data();
    snprintf(S->path, sizeof S->path, "%s/notas.txt", data ? data : ".");
    snprintf(S->tmp, sizeof S->tmp, "%s.tmp", S->path);

    int32_t v = 0;
    S->big       = aos_hal_pref_get_i32("nt_big", &v) && v;
    S->want_open = -1;
    S->view      = VIEW_MENU;

    S->page = aos_page(root);
    load_file();
    seed_file();

    const char *open = getenv("NOTAS_OPEN");        /* simulator only */
    if (open && open[0]) {
        int k = atoi(open);         /* the k-th entry of the file */
        if (k >= 0 && k < S->doc->n_entries) {
            open_entry(k);
        }
    }
    if (S->view == VIEW_MENU) {
        rebuild(false);
    }
    const char *scroll = getenv("NOTAS_SCROLL");    /* simulator only */
    if (scroll && scroll[0] && S->scroll) {
        lv_obj_update_layout(S->scroll);
        lv_obj_scroll_to_y(S->scroll, atoi(scroll), LV_ANIM_OFF);
    }

    uint32_t now = lv_tick_get();
    S->checked_ms = now;
    S->timer = lv_timer_create(frame_cb, FRAME_MS, NULL);
    return S;
}

static void destroy(aos_app_t *self, void *inst)
{
    (void)inst;
    if (!S) {
        return;
    }
    if (S->timer) {
        lv_timer_delete(S->timer);
    }
    S->closing = true;
    if (S->doc && S->buf && S->n_ops) {
        flush_ops();                /* touches of the last 0.4 s */
    }
    if (self && self->root) {
        lv_obj_clean(self->root);
    }
    nt_free(S->doc);
    nt_free(S->buf);
    nt_free(S->note);
    nt_free(S->row);
    nt_free(S->dot);
    nt_free(S->tick);
    nt_free(S->text);
    nt_free(S->row_done);
    nt_free(S);
    S = NULL;
}

/* Back (the gesture or the button) from a list or a note goes to the menu;
 * from the menu, out of the app. Deferred to the timer, like a touch. */
static bool back(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    if (S && !S->closing && S->view != VIEW_MENU) {
        S->want_menu = true;
        return true;
    }
    return false;
}

/* The icon: a sheet of paper with a list on it, the first line ticked. */
static const uint8_t NOTAS_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, 0, 0, 56, 68, 10, AIC_C_TEXT, 255),
    AIC_INTO,
    AIC_RECT(AIC_TOP_LEFT, 9, 13, 12, 12, AIC_CIRCLE, AIC_C_GREEN, 255),
    AIC_RECT(AIC_TOP_LEFT, 26, 17, 21, 4, 2, AIC_C_DIM, 255),
    AIC_RECT(AIC_TOP_LEFT, 9, 31, 12, 12, AIC_CIRCLE, AIC_C_BG, 255),
    AIC_INTO,
    AIC_RECT(AIC_CENTER, 0, 0, 6, 6, AIC_CIRCLE, AIC_C_TEXT, 255),
    AIC_OUT,
    AIC_RECT(AIC_TOP_LEFT, 26, 35, 21, 4, 2, AIC_C_BG, 255),
    AIC_RECT(AIC_TOP_LEFT, 9, 49, 12, 12, AIC_CIRCLE, AIC_C_BG, 255),
    AIC_INTO,
    AIC_RECT(AIC_CENTER, 0, 0, 6, 6, AIC_CIRCLE, AIC_C_TEXT, 255),
    AIC_OUT,
    AIC_RECT(AIC_TOP_LEFT, 26, 53, 15, 4, 2, AIC_C_BG, 255),
    AIC_OUT,
    AIC_END
};

static bool notas_init(aos_app_t *app)
{
    app->desc.id       = "demo.notas";
    app->desc.name     = "Notas";
    app->desc.icon     = LV_SYMBOL_LIST;
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = 0x6A4A12;
    app->desc.color_b  = 0x1E1405;
    app->desc.order    = 77;
    aos_icon_set_ops(app, NOTAS_ICON, sizeof NOTAS_ICON);

    app->create  = create;
    app->destroy = destroy;
    app->back    = back;
    return true;
}

AOS_APP_ENTRY(notas_init);
