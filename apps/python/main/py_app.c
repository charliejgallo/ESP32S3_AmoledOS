/*
 * PYTHON - MicroPython on the watch, which runs scripts: they are written
 * in the portal's page (web/python.html) and saved to the card's
 * /python/apps, and here they are run.
 *
 * This module declares one app per script, as Lua's does
 * (AOS_APP_ENTRY_MANY): index 0 is "aos.python", the list of the scripts
 * on the card; the others are "py.<name>", one per /python/apps/<name>.py,
 * in the launcher of their own. Both open the same view to run a script
 * (py_script.c). The interpreter (py_rt.c) is paid for once; every script
 * after that is data.
 *
 * The list reads the folder every time it is shown, so a script saved from
 * the portal is there at once (the launcher's entries are read at boot).
 * The page can also ask for a script to run: it writes its name to
 * python/apps/_correr.txt and opens this app (/api/accion, as /lua's
 * "open on the watch"); the app looks for that file when it opens and once
 * a second while it is in front, deletes it and runs the script. No
 * firmware learns what a script is.
 */
#include "py_app.h"
#include "py_mem.h"
#include "py_samples.h"

#include "aos_app.h"
#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_icon_ops.h"
#include "aos_ui.h"
#include "lvgl.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define LIST_MAX     128
#define RUN_FILE     "_correr.txt"

/* ">>>", the prompt, in Python's yellow on its blue, and a cursor. Each
 * chevron is five overlapping squares along its two strokes and not two
 * rotated bars: a rotated shape costs the launcher a layer of its own every
 * frame it scrolls (docs/APP-GUIDE.md). Python's logo is the PSF's trademark
 * and not used: the prompt says what this is. */
#define PY_SQ(x, y) AIC_RECT(AIC_CENTER, (x), (y), 8, 8, 1, AIC_C_LIT(0xFFD43B), 255)
#define PY_CHEVRON(x) PY_SQ((x) - 10, -14), PY_SQ((x) - 5, -7), PY_SQ((x), 0), \
                      PY_SQ((x) - 5, 7), PY_SQ((x) - 10, 14)

static const uint8_t PY_ICON[] = {
    AIC_HEADER,
    PY_CHEVRON(-12),
    PY_CHEVRON(5),
    PY_CHEVRON(22),
    AIC_RECT(AIC_CENTER, 29, 14, 11, 4, 1, AIC_C_TEXT, 255),
    AIC_END
};

typedef struct {
    aos_app_t  *app;
    lv_obj_t   *root, *list;
    pys_t      *run;                /* the script running, or NULL: the list */
    uint32_t    asked_at;           /* the last look for _correr.txt */
    char        names[LIST_MAX][48];
    int         count;
} lst_t;

static int by_name(const void *a, const void *b);
static void app_label(const char *file, char *out, size_t out_len);

/* ==========================================================================
 * The list
 * ========================================================================== */

static void list_build(lst_t *p);

static void run(lst_t *p, const char *file)
{
    if (p->run && !pys_close(p->run)) return;
    p->run = NULL;
    if (p->list) {
        lv_obj_delete(p->list);
        p->list = NULL;
    }
    p->run = pys_open(p->app, p->root, file);
    if (!p->run) list_build(p);
}

static void pick_cb(lv_event_t *e)
{
    lst_t *p = lv_event_get_user_data(e);
    lv_obj_t *btn = lv_event_get_current_target(e);
    int i = (int)(intptr_t)lv_obj_get_user_data(btn);
    if (i >= 0 && i < p->count) run(p, p->names[i]);
}

static void scan(lst_t *p)
{
    p->count = 0;
    char dir[128];
    if (!py_apps_path("", dir, sizeof dir)) return;
    dir[strlen(dir) - 1] = 0;
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL && p->count < LIST_MAX) {
        const char *dot = strrchr(e->d_name, '.');
        if (!dot || strcasecmp(dot, ".py") != 0 || e->d_name[0] == '.' || e->d_name[0] == '_') continue;
        size_t n = strlen(e->d_name);
        if (n >= sizeof p->names[0]) continue;
        memcpy(p->names[p->count++], e->d_name, n + 1);
    }
    closedir(d);
    qsort(p->names, (size_t)p->count, sizeof p->names[0], by_name);
}

static lv_obj_t *label(lv_obj_t *parent, const char *text, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    return l;
}

static void list_build(lst_t *p)
{
    scan(p);
    p->list = lv_obj_create(p->root);
    lv_obj_remove_style_all(p->list);
    lv_obj_set_size(p->list, 368, 448);
    lv_obj_set_flex_flow(p->list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_hor(p->list, 16, 0);
    lv_obj_set_style_pad_top(p->list, 18, 0);
    /* the last button can be scrolled up past y 390, where the touch stops */
    lv_obj_set_style_pad_bottom(p->list, 70, 0);
    lv_obj_set_style_pad_row(p->list, 8, 0);
    lv_obj_set_scroll_dir(p->list, LV_DIR_VER);

    lv_obj_t *title = label(p->list, "Python", &aos_montserrat_28, 0xFFD43B);
    (void)title;
    lv_obj_t *hint = label(p->list, _("Los scripts se escriben en el portal:"), &aos_montserrat_14, 0x8E8E93);
    lv_label_set_long_mode(hint, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(hint, 336);
    char where[64];
    snprintf(where, sizeof where, "%s.local/python", aos_hal_device_name());
    label(p->list, where, &aos_montserrat_16, 0x7FD4FF);

    if (p->count == 0) {
        lv_obj_t *empty = label(p->list, _("No hay scripts en python/apps de la tarjeta"),
                                &aos_montserrat_20, 0xE8E8F0);
        lv_label_set_long_mode(empty, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(empty, 336);
        return;
    }
    for (int i = 0; i < p->count; i++) {
        lv_obj_t *b = lv_obj_create(p->list);
        lv_obj_remove_style_all(b);
        lv_obj_set_size(b, 336, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_hor(b, 14, 0);
        lv_obj_set_style_pad_ver(b, 10, 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(0x1C2433), 0);
        lv_obj_set_style_bg_color(b, lv_color_hex(0x30405A), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(b, 12, 0);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_user_data(b, (void *)(intptr_t)i);
        lv_obj_add_event_cb(b, pick_cb, LV_EVENT_CLICKED, p);
        char name[48];
        app_label(p->names[i], name, sizeof name);
        lv_obj_t *n = label(b, name, &aos_montserrat_20, 0xF2F2F7);
        lv_obj_remove_flag(n, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_t *f = label(b, p->names[i], &aos_montserrat_14, 0x8E8E93);
        lv_obj_remove_flag(f, LV_OBJ_FLAG_CLICKABLE);
    }
}

/* The portal's "run on the watch": python/apps/_correr.txt with a name. */
static bool asked(char *file, size_t n)
{
    char path[160];
    if (!py_apps_path(RUN_FILE, path, sizeof path)) return false;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    char buf[64];
    size_t got = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    unlink(path);
    buf[got] = 0;
    size_t k = 0;
    while (buf[k] && buf[k] != '\n' && buf[k] != '\r') k++;
    buf[k] = 0;
    /* a name of the folder, nothing else: no slashes, a .py */
    const char *dot = strrchr(buf, '.');
    if (!k || strchr(buf, '/') || buf[0] == '.' || !dot || strcasecmp(dot, ".py") || k >= n) return false;
    memcpy(file, buf, k + 1);
    return true;
}

static void *lst_create(aos_app_t *self, lv_obj_t *root)
{
    lst_t *p = ps_calloc(1, sizeof *p);
    if (!p) return NULL;
    p->app = self;
    p->root = root;
    lv_obj_set_style_bg_color(root, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    char file[48];
    /* PY_RUN=hola.py opens straight into that script, for the simulator
     * (getenv is NULL on the watch, as Lua's LUA_RUN) */
    const char *env = getenv("PY_RUN");
    if (asked(file, sizeof file)) {
        run(p, file);
    } else if (env && *env) {
        run(p, env);
    } else {
        list_build(p);
    }
    p->asked_at = (uint32_t)aos_hal_uptime_ms();
    return p;
}

static void lst_destroy(aos_app_t *self, void *inst)
{
    (void)self;
    lst_t *p = inst;
    if (!p) return;
    if (p->run && !pys_close(p->run)) return;     /* leaked on purpose */
    ps_free(p);
}

static void lst_tick(aos_app_t *self, void *inst)
{
    (void)self;
    lst_t *p = inst;
    if (!p) return;
    if (p->run && pys_tick(p->run)) {
        /* ✕ or sys.exit(): back to the list */
        if (!pys_close(p->run)) return;
        p->run = NULL;
        list_build(p);
        return;
    }
    uint32_t now = (uint32_t)aos_hal_uptime_ms();
    if (now - p->asked_at < 1000) return;
    p->asked_at = now;
    char file[48];
    if (asked(file, sizeof file)) run(p, file);
}

/* Back, the swipe or the side button: from a script to the list, and from
 * the list out of the app. */
static bool lst_back(aos_app_t *self, void *inst)
{
    (void)self;
    lst_t *p = inst;
    if (!p || !p->run) return false;
    if (!pys_close(p->run)) return true;
    p->run = NULL;
    list_build(p);
    return true;
}

/* ==========================================================================
 * One app per script (as Lua's, apps/lua/main/lua_app.c)
 *
 * The index is not the identity: what an app is comes from its id,
 * "py.gatitos" is gatitos.py, which does not move when a script is added.
 * The scan is sorted so the same card gives the same answer twice.
 * ========================================================================== */

#define PY_MAX_APPS   128
#define AIC_SEEN_MAX  64

static char s_apps_names[PY_MAX_APPS][48];
static int  s_apps_count;
static char s_aic_names[AIC_SEEN_MAX][48];
static int  s_aic_count;
static bool s_aic_overflow;

bool py_apps_path(const char *name, char *out, size_t n)
{
    const char *sd = aos_hal_path_sd_root();
    if (!sd) return false;
    int k = snprintf(out, n, "%s/python/apps/%s", sd, name);
    return k > 0 && (size_t)k < n;
}

static int by_name(const void *a, const void *b)
{
    return strcmp((const char *)a, (const char *)b);
}

/* The samples (scripts/, carried as py_samples.c), the first time there is
 * no /python/apps at all: a folder that is there, even empty, is left
 * alone, so deleting a sample is for good. */
static void samples_write(const char *dir)
{
    char path[200];
    snprintf(path, sizeof path, "%s/python", aos_hal_path_sd_root());
    mkdir(path, 0777);
    if (mkdir(dir, 0777) != 0) return;
    for (const py_sample_t *x = py_samples; x->name; x++) {
        snprintf(path, sizeof path, "%s/%s", dir, x->name);
        FILE *f = fopen(path, "wb");
        if (!f) continue;
        fwrite(x->text, 1, x->len, f);
        fclose(f);
    }
    aos_hal_log("python", "%s: the samples written", dir);
}

static void app_scan(void)
{
    s_apps_count = 0;
    char dir[128];
    if (!py_apps_path("", dir, sizeof dir)) return;
    dir[strlen(dir) - 1] = 0;                   /* no slash at the end */
    struct stat st;
    if (stat(dir, &st) != 0) samples_write(dir);
    DIR *d = opendir(dir);
    if (!d) return;
    s_aic_count = 0;
    s_aic_overflow = false;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        const char *dot = strrchr(e->d_name, '.');
        if (dot && strcasecmp(dot, ".aic") == 0) {
            size_t base = (size_t)(dot - e->d_name);
            if (s_aic_count < AIC_SEEN_MAX && base < sizeof(s_aic_names[0])) {
                memcpy(s_aic_names[s_aic_count], e->d_name, base);
                s_aic_names[s_aic_count][base] = '\0';
                s_aic_count++;
            } else {
                s_aic_overflow = true;
            }
            continue;
        }
        /* a name starting with '_' is a module for the others, not an app */
        if (!dot || strcasecmp(dot, ".py") != 0 || e->d_name[0] == '.' || e->d_name[0] == '_' ||
            s_apps_count >= PY_MAX_APPS) {
            continue;
        }
        /* "py." and the name must fit the loader's 40-byte id: a truncated
         * id would open onto a file that does not exist */
        size_t n = strlen(e->d_name);
        if (n >= sizeof(s_apps_names[0]) || n + 3 >= 40) continue;
        memcpy(s_apps_names[s_apps_count], e->d_name, n + 1);
        s_apps_count++;
    }
    closedir(d);
    qsort(s_apps_names, (size_t)s_apps_count, sizeof(s_apps_names[0]), by_name);
    aos_hal_log("python", "%s: %d script%s for the launcher", dir, s_apps_count, s_apps_count == 1 ? "" : "s");
}

/* "# @name Gatitos" in the first lines; else the file's name */
static void app_label(const char *file, char *out, size_t out_len)
{
    snprintf(out, out_len, "%s", file);
    char *dot = strrchr(out, '.');
    if (dot) *dot = '\0';
    char path[160];
    if (!py_apps_path(file, path, sizeof path)) return;
    FILE *f = fopen(path, "rb");
    if (!f) return;
    char head[256];
    size_t got = fread(head, 1, sizeof(head) - 1, f);
    fclose(f);
    head[got] = '\0';
    const char *tag = strstr(head, "@name");
    if (!tag) return;
    tag += 5;
    while (*tag == ' ' || *tag == '\t') tag++;
    size_t n = 0;
    while (tag[n] && tag[n] != '\n' && tag[n] != '\r' && n < out_len - 1) n++;
    while (n > 0 && (tag[n - 1] == ' ' || tag[n - 1] == '\t')) n--;
    if (n > 0) {
        memcpy(out, tag, n);
        out[n] = '\0';
    }
}

/* a colour per script, from its name: Python's blues and yellows */
static uint32_t app_hue(const char *name, bool second)
{
    static const uint32_t PAIRS[][2] = {
        { 0x306998, 0x1B3D5C }, { 0xFFD43B, 0xB38F12 }, { 0x4B8BBE, 0x255A85 },
        { 0x646464, 0x2E2E2E }, { 0x30D158, 0x1A7F36 }, { 0xFF9F0A, 0xB36A00 },
        { 0xBF5AF2, 0x7A2FA0 }, { 0xFF375F, 0xA61E3A },
    };
    uint32_t h = 2166136261u;
    for (const char *c = name; *c; c++) h = (h ^ (uint8_t)*c) * 16777619u;
    return PAIRS[h % (sizeof(PAIRS) / sizeof(PAIRS[0]))][second ? 1 : 0];
}

static bool aic_listed(const char *file)
{
    if (s_aic_overflow) return true;
    const char *dot = strrchr(file, '.');
    size_t base = dot ? (size_t)(dot - file) : strlen(file);
    for (int i = 0; i < s_aic_count; i++) {
        if (strlen(s_aic_names[i]) == base && strncmp(s_aic_names[i], file, base) == 0) return true;
    }
    return false;
}

/* an .aic beside the script is its icon (docs/ICONS.md) */
static void app_icon(aos_app_t *app, const char *file)
{
    if (!aic_listed(file)) return;
    char path[176];
    if (!py_apps_path(file, path, sizeof path)) return;
    char *dot = strrchr(path, '.');
    if (!dot) return;
    snprintf(dot, sizeof(path) - (size_t)(dot - path), ".aic");
    FILE *f = fopen(path, "rb");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    rewind(f);
    if (len > 0 && len <= 2048) {
        uint8_t *blob = ps_malloc((size_t)len);
        if (blob) {
            if (fread(blob, 1, (size_t)len, f) == (size_t)len) aos_icon_set_ops(app, blob, (size_t)len);
            ps_free(blob);
        }
    }
    fclose(f);
}

/* the strings of a descriptor outlive this call, one buffer per app (the
 * simulator keeps the pointers; Lua's app found that out) */
static char s_ids[PY_MAX_APPS][52];
static char s_names[PY_MAX_APPS][48];

static bool describe_list(aos_app_t *app)
{
    app->desc.id       = "aos.python";
    app->desc.name     = "Python";
    app->desc.icon     = ">>>";
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = 0x306998;
    app->desc.color_b  = 0x1B3D5C;
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN;
    app->desc.order    = 905;
    aos_icon_set_ops(app, PY_ICON, sizeof PY_ICON);

    app->create  = lst_create;
    app->destroy = lst_destroy;
    app->tick    = lst_tick;
    app->back    = lst_back;
    return true;
}

static uint32_t py_count(void)
{
    app_scan();
    return 1u + (uint32_t)s_apps_count;
}

static bool py_describe(aos_app_t *app, uint32_t index)
{
    if (index == 0) return describe_list(app);
    if (s_apps_count == 0) app_scan();          /* reopened on the board: scan again */
    uint32_t i = index - 1;
    if (i >= (uint32_t)s_apps_count) return false;
    const char *file = s_apps_names[i];
    char *id = s_ids[i];
    char *name = s_names[i];
    snprintf(id, sizeof(s_ids[0]), "py.%s", file);
    char *dot = strrchr(id, '.');
    if (dot && strcasecmp(dot, ".py") == 0) *dot = '\0';
    app_label(file, name, sizeof(s_names[0]));

    app->desc.id       = id;
    app->desc.name     = name;
    app->desc.icon     = LV_SYMBOL_PLAY;
    app->desc.icon_vec = AOS_ICON_NONE;
    app->desc.color_a  = app_hue(file, false);
    app->desc.color_b  = app_hue(file, true);
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN;
    app->desc.order    = 906 + (int32_t)i;
    py_script_describe(app);
    app_icon(app, file);
    return true;
}

AOS_APP_ENTRY_MANY(py_count, py_describe);
