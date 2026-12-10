/*
 * PYTHON - the console's keyboard (see py_kbd.h).
 *
 * One buttonmatrix, its map swapped by page: one LVGL object for forty keys,
 * which is what a keyboard costs to draw on this board. The bubble is one
 * label, moved over the key under the finger.
 */
#include "py_kbd.h"

#include "aos_fonts.h"

#include <stdlib.h>
#include <string.h>

#define BS      LV_SYMBOL_BACKSPACE
#define ENTER   LV_SYMBOL_NEW_LINE
#define UP      LV_SYMBOL_UP
#define DOWN    LV_SYMBOL_DOWN
#define TAB     "Tab"
#define SPACE   " "

typedef enum { PAGE_ABC, PAGE_CAPS, PAGE_NUM, PAGE_WORDS, PAGES } page_t;

/* eight units a row; a space is two */
static const char *const MAP_ABC[] = {
    "(", ")", ":", ".", ",", "\"", "'", "=", "\n",
    "a", "b", "c", "d", "e", "f", "g", BS, "\n",
    "h", "i", "j", "k", "l", "m", "n", ENTER, "\n",
    "o", "p", "q", "r", "s", "t", "u", "Aa", "\n",
    "v", "w", "x", "y", "z", SPACE, "123", "",
};

static const char *const MAP_CAPS[] = {
    "(", ")", ":", ".", ",", "\"", "'", "=", "\n",
    "A", "B", "C", "D", "E", "F", "G", BS, "\n",
    "H", "I", "J", "K", "L", "M", "N", ENTER, "\n",
    "O", "P", "Q", "R", "S", "T", "U", "aa", "\n",
    "V", "W", "X", "Y", "Z", SPACE, "123", "",
};

static const char *const MAP_NUM[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "\n",
    "9", "0", "+", "-", "*", "/", "%", BS, "\n",
    "[", "]", "{", "}", "<", ">", "!", ENTER, "\n",
    "_", "#", "&", "|", "\\", "~", "@", TAB, "\n",
    ";", "?", UP, DOWN, SPACE, "Py", "abc", "",
};

static const char *const MAP_WORDS[] = {
    "print(", "range(", "len(", "def", "\n",
    "for", "in", "if", "else:", "\n",
    "return", "import", "while", "elif", "\n",
    "True", "False", "None", "aos.", "\n",
    "not", BS, ENTER, "abc", "",
};

/* widths: 1 for every key but the space (2). A key types when the finger
 * lifts, not when it lands: it can slide to the right one watching the
 * bubble. Only ⌫ repeats when held, and goes on landing: a finger resting on
 * the glass of a watch is not a finger that means "jjjj". */
#define KEY_ (LV_BUTTONMATRIX_CTRL_NO_REPEAT | LV_BUTTONMATRIX_CTRL_CLICK_TRIG)
#define K1 (LV_BUTTONMATRIX_CTRL_WIDTH_1 | KEY_)
#define K2 (LV_BUTTONMATRIX_CTRL_WIDTH_2 | KEY_)
#define KB (LV_BUTTONMATRIX_CTRL_WIDTH_1)

static const lv_buttonmatrix_ctrl_t CTRL_ABC[] = {
    K1, K1, K1, K1, K1, K1, K1, K1,
    K1, K1, K1, K1, K1, K1, K1, KB,
    K1, K1, K1, K1, K1, K1, K1, K1,
    K1, K1, K1, K1, K1, K1, K1, K1,
    K1, K1, K1, K1, K1, K2, K1,
};

static const lv_buttonmatrix_ctrl_t CTRL_NUM[] = {
    K1, K1, K1, K1, K1, K1, K1, K1,
    K1, K1, K1, K1, K1, K1, K1, KB,
    K1, K1, K1, K1, K1, K1, K1, K1,
    K1, K1, K1, K1, K1, K1, K1, K1,
    K1, K1, K1, K1, K2, K1, K1,
};

static const lv_buttonmatrix_ctrl_t CTRL_WORDS[] = {
    K1, K1, K1, K1,
    K1, K1, K1, K1,
    K1, K1, K1, K1,
    K1, K1, K1, K1,
    K1, KB, K1, K1,
};

/* what a word types: keywords take their space */
static const char *word_text(const char *w)
{
    static const char *const SPACED[] = { "def", "for", "in", "if", "return", "import", "while",
                                          "elif", "not" };
    static char buf[16];
    for (size_t i = 0; i < sizeof SPACED / sizeof SPACED[0]; i++) {
        if (!strcmp(w, SPACED[i])) {
            strcpy(buf, w);
            strcat(buf, " ");
            return buf;
        }
    }
    return w;
}

typedef struct {
    lv_obj_t *m, *bubble;
    page_t    page;
    kbd_cb_t  cb;
    void     *user;
} kbd_t;

static void set_page(kbd_t *k, page_t p)
{
    k->page = p;
    switch (p) {
    case PAGE_ABC:
        lv_buttonmatrix_set_map(k->m, MAP_ABC);
        lv_buttonmatrix_set_ctrl_map(k->m, CTRL_ABC);
        break;
    case PAGE_CAPS:
        lv_buttonmatrix_set_map(k->m, MAP_CAPS);
        lv_buttonmatrix_set_ctrl_map(k->m, CTRL_ABC);
        break;
    case PAGE_NUM:
        lv_buttonmatrix_set_map(k->m, MAP_NUM);
        lv_buttonmatrix_set_ctrl_map(k->m, CTRL_NUM);
        break;
    default:
        lv_buttonmatrix_set_map(k->m, MAP_WORDS);
        lv_buttonmatrix_set_ctrl_map(k->m, CTRL_WORDS);
        break;
    }
    lv_obj_set_style_text_font(k->m, p == PAGE_WORDS ? &aos_montserrat_16 : &aos_montserrat_20, LV_PART_ITEMS);
}

static bool is_key(const char *t)
{
    /* a page key or a special one: no bubble, nothing typed */
    return !strcmp(t, "Aa") || !strcmp(t, "aa") || !strcmp(t, "123") || !strcmp(t, "abc") ||
           !strcmp(t, "Py") || !strcmp(t, BS) || !strcmp(t, ENTER) || !strcmp(t, UP) ||
           !strcmp(t, DOWN) || !strcmp(t, TAB) || !strcmp(t, SPACE);
}

static void bubble_hide(kbd_t *k)
{
    if (k->bubble) lv_obj_add_flag(k->bubble, LV_OBJ_FLAG_HIDDEN);
}

/* the key under the finger, in big letters above it */
static void bubble_show(kbd_t *k)
{
    uint32_t id = lv_buttonmatrix_get_selected_button(k->m);
    const char *t = id == LV_BUTTONMATRIX_BUTTON_NONE ? NULL : lv_buttonmatrix_get_button_text(k->m, id);
    if (!t || is_key(t) || k->page == PAGE_WORDS) {
        bubble_hide(k);
        return;
    }
    /* where that key is: the matrix's rows and units, as it lays them out */
    lv_area_t a;
    lv_obj_get_content_coords(k->m, &a);
    int row = 0, unit = 0, idx = 0, units = 8;
    const char *const *map = lv_buttonmatrix_get_map(k->m);
    for (int i = 0; map[i][0]; i++) {
        if (!strcmp(map[i], "\n")) {
            row++;
            unit = 0;
            continue;
        }
        if ((uint32_t)idx == id) break;
        unit += !strcmp(map[i], SPACE) ? 2 : 1;
        idx++;
    }
    int cw = lv_area_get_width(&a) / units, rh = lv_area_get_height(&a) / 5;
    int cx = a.x1 + unit * cw + cw / 2, top = a.y1 + row * rh;
    lv_label_set_text(k->bubble, t);
    lv_obj_remove_flag(k->bubble, LV_OBJ_FLAG_HIDDEN);
    lv_obj_update_layout(k->bubble);
    int bw = lv_obj_get_width(k->bubble), bh = lv_obj_get_height(k->bubble);
    int x = cx - bw / 2;
    if (x < 2) x = 2;
    if (x + bw > 366) x = 366 - bw;
    lv_area_t ma;
    lv_obj_get_coords(k->m, &ma);
    lv_obj_set_pos(k->bubble, x - ma.x1, top - bh - 4 - ma.y1);
}

static void event_cb(lv_event_t *e)
{
    kbd_t *k = lv_event_get_user_data(e);
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED || code == LV_EVENT_PRESSING) {
        bubble_show(k);
        return;
    }
    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        bubble_hide(k);
        return;
    }
    if (code == LV_EVENT_DELETE) {
        lv_free(k);                 /* the bubble is the matrix's child */
        return;
    }
    if (code != LV_EVENT_VALUE_CHANGED) return;
    uint32_t id = lv_buttonmatrix_get_selected_button(k->m);
    if (id == LV_BUTTONMATRIX_BUTTON_NONE) return;
    const char *t = lv_buttonmatrix_get_button_text(k->m, id);
    if (!t) return;
    if (!strcmp(t, "Aa")) { set_page(k, PAGE_CAPS); return; }
    if (!strcmp(t, "aa") || !strcmp(t, "abc")) { set_page(k, PAGE_ABC); return; }
    if (!strcmp(t, "123")) { set_page(k, PAGE_NUM); return; }
    if (!strcmp(t, "Py")) { set_page(k, PAGE_WORDS); return; }
    const char *out = t;
    if (!strcmp(t, BS)) out = "/bs";
    else if (!strcmp(t, ENTER)) out = "/enter";
    else if (!strcmp(t, UP)) out = "/up";
    else if (!strcmp(t, DOWN)) out = "/down";
    else if (!strcmp(t, TAB)) out = "/tab";
    else if (k->page == PAGE_WORDS) out = word_text(t);
    k->cb(k->user, out);
    /* a capital or a word is one: back to the letters */
    if ((k->page == PAGE_CAPS && out[0] != '/') || (k->page == PAGE_WORDS && out[0] != '/')) set_page(k, PAGE_ABC);
}

lv_obj_t *kbd_create(lv_obj_t *parent, kbd_cb_t cb, void *user)
{
    kbd_t *k = lv_malloc_zeroed(sizeof *k);
    lv_obj_t *m = lv_buttonmatrix_create(parent);
    if (!k) return m;
    k->m = m;
    k->cb = cb;
    k->user = user;
    lv_obj_set_size(m, 368, KBD_H);
    lv_obj_set_style_bg_opa(m, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(m, 0, 0);
    lv_obj_set_style_radius(m, 0, 0);
    lv_obj_set_style_pad_all(m, 0, 0);
    lv_obj_set_style_pad_left(m, 4, 0);
    lv_obj_set_style_pad_right(m, 4, 0);
    lv_obj_set_style_pad_row(m, 4, 0);
    lv_obj_set_style_pad_column(m, 3, 0);
    lv_obj_set_style_bg_color(m, lv_color_hex(0x2A2A30), LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(m, LV_OPA_COVER, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(m, lv_color_hex(0x5A5A66), LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_set_style_text_color(m, lv_color_hex(0xF2F2F7), LV_PART_ITEMS);
    lv_obj_set_style_radius(m, 7, LV_PART_ITEMS);
    lv_obj_set_style_border_width(m, 0, LV_PART_ITEMS);
    lv_obj_set_style_shadow_width(m, 0, LV_PART_ITEMS);
    lv_obj_remove_flag(m, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(m, event_cb, LV_EVENT_ALL, k);

    /* the bubble is the matrix's own child, drawn outside it, above the
     * key: it goes when the keyboard goes */
    lv_obj_add_flag(m, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    k->bubble = lv_label_create(m);
    lv_obj_set_style_text_font(k->bubble, &aos_montserrat_36, 0);
    lv_obj_set_style_text_color(k->bubble, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_color(k->bubble, lv_color_hex(0x3A6EA5), 0);
    lv_obj_set_style_bg_opa(k->bubble, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(k->bubble, 10, 0);
    lv_obj_set_style_pad_hor(k->bubble, 14, 0);
    lv_obj_set_style_pad_ver(k->bubble, 4, 0);
    lv_obj_set_style_min_width(k->bubble, 48, 0);
    lv_obj_set_style_text_align(k->bubble, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_add_flag(k->bubble, LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_IGNORE_LAYOUT | LV_OBJ_FLAG_FLOATING);
    lv_obj_remove_flag(k->bubble, LV_OBJ_FLAG_CLICKABLE);

    /* PY_KBD_PAGE=123|Py|ABC, for the simulator's pictures (NULL on the
     * watch) */
    const char *pg = getenv("PY_KBD_PAGE");
    set_page(k, !pg ? PAGE_ABC : !strcmp(pg, "123") ? PAGE_NUM : !strcmp(pg, "Py") ? PAGE_WORDS :
                !strcmp(pg, "ABC") ? PAGE_CAPS : PAGE_ABC);
    return m;
}
