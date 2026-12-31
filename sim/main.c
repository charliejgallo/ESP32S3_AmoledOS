/*
 * AmoledOS - Desktop simulator (SDL2).
 *
 *   cd sim && cmake -B build && cmake --build build && ./build/amoledos_sim
 *
 * A 368x448 window, the same size as the AMOLED. The mouse plays the finger
 * and the keyboard replaces the board's physical buttons.
 */
#include "lvgl.h"
#include <SDL2/SDL.h>
#include "aos_ui.h"
#include "aos_splash.h"
#include "../components/aos_hal/aos_filter.h"
#include "aos_i18n.h"
#include "aos_apps.h"
#include "aos_alarm_ui.h"
#include "aos_hal.h"
void aos_hal_sim_link_tick(void);   /* hal_sim.c: the UDP link */
#include "aos_watchface.h"
#include "aos_theme.h"
#include "aos_icon_ops.h"
#include "aos_control.h"
#include <sys/stat.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define ZOOM    1       /* set to 2 for a window twice as large */

/* implemented in hal_sim.c */
void aos_hal_sim_idle_tick(void);
void aos_hal_sim_set_pose(int pose);
void aos_hal_sim_notificacion(void);            /* key 'n' */
void aos_hal_sim_notificaciones_previas(void);  /* key 'N' */
void aos_hal_sim_rafaga(void);                  /* key 'r' */
int  aos_hal_sim_get_pose(void);
int  aos_hal_effective_brightness(void);
int  aos_hal_sim_warm(void);
void aos_hal_sim_button(int action);
void aos_hal_sim_set_tilt(float x, float y);
void aos_hal_sim_set_touch(int count, int x1, int y1, int x2, int y2);

/* --------------------------------------------------------------------------
 * Simulated dimming
 *
 * On the board the brightness is lowered by the AMOLED panel with command
 * 0x51. Here there is no panel, so we put a black veil on top with the
 * corresponding opacity: it is enough to see how the real always-on looks.
 * -------------------------------------------------------------------------- */
static lv_obj_t *s_dim_veil;

static void dim_veil_init(void)
{
    s_dim_veil = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_dim_veil);
    lv_obj_set_size(s_dim_veil, AOS_SCREEN_W, AOS_SCREEN_H);
    lv_obj_set_pos(s_dim_veil, 0, 0);
    lv_obj_set_style_bg_color(s_dim_veil, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_dim_veil, LV_OPA_TRANSP, 0);
    lv_obj_remove_flag(s_dim_veil, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(s_dim_veil, LV_OBJ_FLAG_SCROLLABLE);
}

static void dim_veil_update(void)
{
    if (!s_dim_veil) {
        return;
    }
    int brightness = aos_hal_effective_brightness();
    int opa = brightness <= 0 ? 255 : (100 - brightness) * 2;
    if (opa > 255) opa = 255;
    if (opa < 0)   opa = 0;
    lv_obj_set_style_bg_opa(s_dim_veil, (lv_opa_t)opa, 0);
}

/* --------------------------------------------------------------------------
 * Preloaded dynamic apps
 *
 * The apps in apps/ are also compiled into the simulator with
 * AOS_SIM_BUILTIN: the AOS_APP_ENTRY macro self-registers them here instead of
 * exporting the .so's symbol. That way the same source that goes onto the
 * microSD is tested on the desktop.
 * -------------------------------------------------------------------------- */

/* Ceiling of apps/ apps the simulator preloads. It was at 12 with 14 apps in
 * the tree: the ones left over were discarded SILENTLY and the new app simply
 * did not appear ("no such app X"), with no error at all. Same problem
 * AOS_MAX_APPS and AOS_MAX_WATCHFACES have in the firmware.
 *
 * And it happened again at 32: 34 apps in the tree by v0.4.13, two of them
 * gone from the simulator with a warning nobody was reading. Now it follows
 * the firmware's ceiling, since a registration here is at most one app of
 * the launcher. */
#define MAX_SIM_APPS    AOS_MAX_APPS

/* One entry per registration, not per app: a module that brings several -only
 * the Lua one today- registers once and says how many when it is asked, which
 * is the same thing the loader does on the board. */
typedef struct {
    bool     (*init)(aos_app_t *);                      /* one app        */
    uint32_t (*count)(void);                            /* or many...     */
    bool     (*init_at)(aos_app_t *, uint32_t);
} sim_reg_t;

static sim_reg_t s_sim_regs[MAX_SIM_APPS];
static int       s_sim_app_count;

static sim_reg_t *sim_slot(void)
{
    if (s_sim_app_count >= MAX_SIM_APPS) {
        printf("[sim] WARNING: no room for another app from apps/ (max %d)\n",
               MAX_SIM_APPS);
        return NULL;
    }
    return &s_sim_regs[s_sim_app_count++];
}

void aos_sim_register_app(bool (*init)(aos_app_t *app))
{
    sim_reg_t *r = sim_slot();
    if (r) {
        r->init = init;
    }
}

/* The watchfaces of faces/ (v0.15.0): on the board they are modules
 * installed into the flash; here they are compiled in and registered at
 * startup, after the firmware's seven, which aos_watchface_register() puts
 * first whoever comes first. Constructors run before main(): nothing here
 * touches LVGL. */
void aos_sim_register_face(bool (*init)(aos_watchface_t *face))
{
    aos_watchface_t face;
    memset(&face, 0, sizeof(face));
    if (init && init(&face)) {
        aos_watchface_register(&face);
    }
}

void aos_sim_register_app_many(uint32_t (*count)(void),
                               bool (*init_at)(aos_app_t *app, uint32_t index))
{
    sim_reg_t *r = sim_slot();
    if (r) {
        r->count   = count;
        r->init_at = init_at;
    }
}

static void sim_register_dynamic_apps(void)
{
    int total = 0;
    for (int i = 0; i < s_sim_app_count; i++) {
        sim_reg_t *r = &s_sim_regs[i];
        uint32_t n = r->init_at ? r->count() : 1;
        for (uint32_t k = 0; k < n; k++) {
            aos_app_t app;
            memset(&app, 0, sizeof(app));
            bool ok = r->init_at ? r->init_at(&app, k) : r->init(&app);
            if (ok && aos_ui_register_app(&app)) {
                total++;
            }
        }
    }
    if (total > 0) {
        printf("[sim] %d apps from apps/ preloaded\n", total);
    }
}

/* --------------------------------------------------------------------------
 * Icon test bench (docs/ICONS.md, phase F1)
 *
 * AOS_SIM_VIEW=icontest draws one icon twice at the launcher's three sizes:
 * by its switch case on the left, from its AIC table on the right, on a
 * black screen with the right column exactly ICONTEST_SPLIT px to the right
 * of the left one. `tools/aic.py halves` then compares the two halves of the
 * AOS_SIM_SHOT dump pixel by pixel. Before that, the two object trees are
 * walked side by side here and any mismatch in geometry or style is printed,
 * which points at the op that is wrong instead of just saying "differs".
 *
 * The icon under test is AOS_ICON_MOLE (Topos), the one ported so far.
 * -------------------------------------------------------------------------- */

#define ICONTEST_SPLIT  (AOS_SCREEN_W / 2)

static int icontest_compare(lv_obj_t *a, lv_obj_t *b, int depth)
{
    int bad = 0;
    uint32_t na = lv_obj_get_child_count(a), nb = lv_obj_get_child_count(b);
    if (na != nb) {
        printf("ICONTEST depth %d: %u children by case, %u by ops\n", depth, na, nb);
        return 1;
    }
    for (uint32_t i = 0; i < na; i++) {
        lv_obj_t *ca = lv_obj_get_child(a, i), *cb = lv_obj_get_child(b, i);
        int32_t xa = lv_obj_get_x(ca), ya = lv_obj_get_y(ca);
        int32_t wa = lv_obj_get_width(ca), ha = lv_obj_get_height(ca);
        int32_t xb = lv_obj_get_x(cb), yb = lv_obj_get_y(cb);
        int32_t wb = lv_obj_get_width(cb), hb = lv_obj_get_height(cb);
        int32_t ra = lv_obj_get_style_radius(ca, 0), rb = lv_obj_get_style_radius(cb, 0);
        lv_opa_t oa = lv_obj_get_style_bg_opa(ca, 0), ob = lv_obj_get_style_bg_opa(cb, 0);
        bool color_ok = lv_color_eq(lv_obj_get_style_bg_color(ca, 0),
                                    lv_obj_get_style_bg_color(cb, 0));
        int32_t bwa = lv_obj_get_style_border_width(ca, 0);
        int32_t bwb = lv_obj_get_style_border_width(cb, 0);
        if (xa != xb || ya != yb || wa != wb || ha != hb || ra != rb || oa != ob ||
            !color_ok || bwa != bwb) {
            printf("ICONTEST depth %d child %u: case x%d y%d %dx%d r%d opa%d bw%d | "
                   "ops x%d y%d %dx%d r%d opa%d bw%d%s\n", depth, i,
                   xa, ya, wa, ha, ra, oa, bwa, xb, yb, wb, hb, rb, ob, bwb,
                   color_ok ? "" : " | colour differs");
            bad++;
        }
        bad += icontest_compare(ca, cb, depth + 1);
    }
    return bad;
}

/* AOS_SIM_ICONDUMP=<file>: every built-in icon drawn by its switch case at
 * 66, 74 and 82 px, and every LVGL object of each written out - class,
 * position, size, radius, colours, border, gradient, rotation, the arc's
 * angles, the label's text. tools/aic_gen.py turns that into
 * aos_icon_tables.c, solving each value as a percent or a divisor of the
 * size that reproduces all three. It is how the 36 cases were ported
 * without transcribing 1271 lines by hand (docs/ICONS.md, F4). */
static const char *class_name(const lv_obj_t *o)
{
    const lv_obj_class_t *c = lv_obj_get_class(o);
    if (c == &lv_arc_class)   return "arc";
    if (c == &lv_label_class) return "label";
    return "obj";
}

static uint32_t color_hex(lv_color_t c)
{
    return ((uint32_t)c.red << 16) | ((uint32_t)c.green << 8) | c.blue;
}

static void icondump_obj(FILE *f, lv_obj_t *o, int depth)
{
    fprintf(f, "o depth=%d class=%s x=%d y=%d w=%d h=%d r=%d bg=%06X opa=%d "
               "bw=%d bc=%06X bo=%d gc=%06X gd=%d rot=%d px=%d py=%d",
            depth, class_name(o),
            (int)lv_obj_get_x(o), (int)lv_obj_get_y(o),
            (int)lv_obj_get_width(o), (int)lv_obj_get_height(o),
            (int)lv_obj_get_style_radius(o, 0),
            (unsigned)color_hex(lv_obj_get_style_bg_color(o, 0)),
            (int)lv_obj_get_style_bg_opa(o, 0),
            (int)lv_obj_get_style_border_width(o, 0),
            (unsigned)color_hex(lv_obj_get_style_border_color(o, 0)),
            (int)lv_obj_get_style_border_opa(o, 0),
            (unsigned)color_hex(lv_obj_get_style_bg_grad_color(o, 0)),
            (int)lv_obj_get_style_bg_grad_dir(o, 0),
            (int)lv_obj_get_style_transform_rotation(o, 0),
            (int)lv_obj_get_style_transform_pivot_x(o, 0),
            (int)lv_obj_get_style_transform_pivot_y(o, 0));
    if (lv_obj_get_class(o) == &lv_arc_class) {
        fprintf(f, " arot=%d bs=%d be=%d is=%d ie=%d wt=%d wi=%d ct=%06X ot=%d ci=%06X oi=%d",
                (int)lv_arc_get_rotation(o),
                (int)lv_arc_get_bg_angle_start(o), (int)lv_arc_get_bg_angle_end(o),
                (int)lv_arc_get_angle_start(o), (int)lv_arc_get_angle_end(o),
                (int)lv_obj_get_style_arc_width(o, LV_PART_MAIN),
                (int)lv_obj_get_style_arc_width(o, LV_PART_INDICATOR),
                (unsigned)color_hex(lv_obj_get_style_arc_color(o, LV_PART_MAIN)),
                (int)lv_obj_get_style_arc_opa(o, LV_PART_MAIN),
                (unsigned)color_hex(lv_obj_get_style_arc_color(o, LV_PART_INDICATOR)),
                (int)lv_obj_get_style_arc_opa(o, LV_PART_INDICATOR));
    }
    if (lv_obj_get_class(o) == &lv_label_class) {
        const lv_font_t *font = lv_obj_get_style_text_font(o, 0);
        fprintf(f, " font=%s text=%s",
                font == aos_font_title ? "title" : font == aos_font_body ? "body" : "other",
                lv_label_get_text(o));
    }
    fprintf(f, "\n");
    uint32_t n = lv_obj_get_child_count(o);
    for (uint32_t i = 0; i < n; i++) {
        icondump_obj(f, lv_obj_get_child(o, i), depth + 1);
    }
}

/* AOS_SIM_STOREDUMP=<file>: every app and watchface the simulator has, as
 * JSON - id, name, the icon's colours and its AIC bytes in hex - for
 * tools/gen_store.py, which builds the Store's catalogue from it. The
 * simulator registers the card's apps and faces from their own sources
 * (AOS_SIM_BUILTIN), so what is dumped is what the .so files say of
 * themselves. Writes the file and exits. */
static void storedump(const char *path)
{
    FILE *f = fopen(path, "w");
    if (!f) {
        printf("STOREDUMP: cannot write %s\n", path);
        exit(1);
    }
    fprintf(f, "{\"apps\":[\n");
    int n = aos_ui_app_count();
    for (int i = 0; i < n; i++) {
        const aos_app_t *a = aos_ui_app_at(i);
        size_t len = 0;
        const uint8_t *ops = aos_icon_ops_for(a->desc.id, &len);
        if (!ops) {
            ops = aos_icon_ops_builtin(a->desc.icon_vec, &len);
        }
        fprintf(f, "%s{\"id\":\"%s\",\"name\":\"%s\",\"color_a\":\"%06X\",\"color_b\":\"%06X\",\"icon\":\"",
                i ? ",\n" : "", a->desc.id, a->desc.name ? a->desc.name : "",
                (unsigned)a->desc.color_a, (unsigned)a->desc.color_b);
        for (size_t k = 0; ops && k < len; k++) {
            fprintf(f, "%02x", ops[k]);
        }
        fprintf(f, "\"}");
    }
    fprintf(f, "\n],\"faces\":[\n");
    int m = aos_watchface_count();
    for (int i = 0; i < m; i++) {
        const aos_watchface_t *w = aos_watchface_at(i);
        fprintf(f, "%s{\"id\":\"%s\",\"name\":\"%s\"}", i ? ",\n" : "", w->id, w->name ? w->name : "");
    }
    fprintf(f, "\n]}\n");
    fclose(f);
    printf("STOREDUMP: %d apps, %d faces -> %s\n", n, m, path);
    exit(0);
}

static void icondump(const char *path)
{
    FILE *f = fopen(path, "w");
    if (!f) {
        printf("ICONDUMP: cannot write %s\n", path);
        exit(1);
    }
    static const int32_t sizes[3] = { 66, 74, 82 };
    lv_obj_t *scr = lv_obj_create(NULL);
    int icons = 0;
    for (int id = AOS_ICON_NONE + 1; id < AOS_ICON_COUNT; id++) {
        aos_app_desc_t desc = { .id = "dump", .icon_vec = (aos_icon_id_t)id,
                                .color_a = 0x000000, .color_b = 0x000000 };
        for (int i = 0; i < 3; i++) {
            fprintf(f, "icon id=%d size=%d\n", id, (int)sizes[i]);
            /* Since F4 this draws the TABLE (the switch is gone): running
             * the generator on this dump reproduces aos_icon_tables.c, which
             * is the check that dump, generator and interpreter agree. */
            lv_obj_t *base = aos_icon_create(scr, &desc, sizes[i]);
            lv_obj_update_layout(scr);
            uint32_t n = lv_obj_get_child_count(base);
            for (uint32_t k = 0; k < n; k++) {
                icondump_obj(f, lv_obj_get_child(base, k), 0);
            }
            lv_obj_delete(base);
        }
        icons++;
    }
    fclose(f);
    lv_obj_delete(scr);
    printf("ICONDUMP: %d icons x 3 sizes -> %s\n", icons, path);
    exit(0);
}

static void icontest_build(void)
{
    /* AOS_SIM_ICON=<n> picks the icon under test; the mole otherwise. Since
     * F4 the left column is the switch case and the right one the generated
     * table, so every built-in icon can be put through the same gate. */
    const char *pick = getenv("AOS_SIM_ICON");
    aos_icon_id_t which = pick ? (aos_icon_id_t)atoi(pick) : AOS_ICON_MOLE;
    static aos_app_desc_t desc = {
        .id = "demo.topos", .name = "Topos", .icon = LV_SYMBOL_PLAY,
        .icon_vec = AOS_ICON_MOLE, .color_a = 0x3E8E2E, .color_b = 0x6B4020,
    };
    desc.icon_vec = which;
    if (which != AOS_ICON_MOLE) {
        desc.id = "bench";      /* no file, no registry: the built-in table */
    }
    static const int32_t sizes[3] = { 66, 74, 82 };   /* list, honeycomb, grid */
    static const int32_t rows[3]  = { 90, 224, 358 };

    size_t len = 0;
    const uint8_t *ops = aos_icon_ops_builtin(desc.icon_vec, &len);
    if (!ops) {
        printf("ICONTEST: AOS_ICON_MOLE has no table\n");
        exit(1);
    }

    size_t bad_at = 0;
    int shapes = aos_icon_ops_check(ops, len, &bad_at);
    printf("ICONTEST blob: %zu bytes, %d shapes%s\n", len, shapes,
           shapes < 0 ? " (INVALID)" : "");

    /* The blob as a file, for tools/aic.py to read back. In the bench's own
     * folder and NOT in sim_fs/icons: a file there is an F3 override, and
     * the bench once wrote the icon under test over demo.topos.aic and then
     * spent a run comparing every icon against the mole. */
    mkdir("sim_fs/bench", 0755);
    char blob_path[64];
    snprintf(blob_path, sizeof(blob_path), "sim_fs/bench/icon_%d.aic", (int)which);
    FILE *f = fopen(blob_path, "wb");
    if (f) {
        fwrite(ops, 1, len, f);
        fclose(f);
    }

    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_remove_style_all(scr);
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    /* The right column takes the PRODUCTION path, aos_icon_create(), with
     * the descriptor Topos itself registered: since F2 that app brings its
     * icon with aos_icon_set_ops() and has icon_vec = NONE, so what is drawn
     * comes out of the runtime's copy of the .so's blob - the very bytes the
     * board will use. Without Topos registered (it is compiled into the
     * simulator, so that would be a build problem) it falls back to the
     * firmware's own table for the mole. */
    const aos_app_desc_t *prod = &desc;
    for (int i = 0, n = aos_ui_app_count(); which == AOS_ICON_MOLE && i < n; i++) {
        const aos_app_t *a = aos_ui_app_at(i);
        if (a && a->desc.id && strcmp(a->desc.id, "demo.topos") == 0) {
            prod = &a->desc;
            break;
        }
    }
    size_t reg_len = 0;
    aos_icon_source_t src = prod != &desc ? aos_icon_source(prod->id) : AOS_ICON_SRC_NONE;
    if (src != AOS_ICON_SRC_NONE) {
        aos_icon_ops_for(prod->id, &reg_len);
    }
    printf("ICONTEST right column: %s\n",
           src == AOS_ICON_SRC_FILE ? "the file sim_fs/icons/demo.topos.aic (F3 override)"
         : src == AOS_ICON_SRC_APP  ? "the blob Topos registered from its init()"
                                    : "the firmware's built-in table (Topos not registered)");
    if (reg_len) {
        printf("ICONTEST registered blob: %zu bytes, %s the built-in table\n", reg_len,
               reg_len == len && memcmp(aos_icon_ops_for(prod->id, NULL), ops, len) == 0
                   ? "byte-identical to" : "DIFFERENT from");
    }

    int mismatches = 0;
    for (int i = 0; i < 3; i++) {
        int32_t s = sizes[i];
        /* Left: the built-in table through aos_icon_create_ops(). Right: the
         * production path. With the switch gone (F4) the pixel gate against
         * the ORIGINAL drawings is icon_bench.sh --golden, which compares the
         * right half with the halves kept from the last run that had it. */
        lv_obj_t *by_case = aos_icon_create_ops(scr, &desc, ops, len, s);
        lv_obj_set_pos(by_case, ICONTEST_SPLIT / 2 - s / 2, rows[i] - s / 2);
        lv_obj_t *by_ops = aos_icon_create(scr, prod, s);
        lv_obj_set_pos(by_ops, ICONTEST_SPLIT + ICONTEST_SPLIT / 2 - s / 2, rows[i] - s / 2);
        lv_obj_update_layout(scr);
        int bad = icontest_compare(by_case, by_ops, 0);
        printf("ICONTEST %d px: %s\n", s, bad ? "trees DIFFER" : "trees identical");
        mismatches += bad;
    }
    printf("ICONTEST trees: %d mismatch(es)\n", mismatches);
    lv_screen_load(scr);
}

/* AOS_SIM_SHOT=<file.ppm> dumps the active screen after AOS_SIM_SHOT_MS
 * (default 1500) and exits. RGB888 P6, so tools/ppm2png.py and
 * tools/aic.py halves read it with no dependencies. */
static void shot_dump(const char *path)
{
    lv_draw_buf_t *buf = lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_RGB888);
    if (!buf) {
        printf("[shot] snapshot failed\n");
        exit(1);
    }
    uint32_t w = buf->header.w, h = buf->header.h;
    /* Copied out and freed before anything else: LVGL's heap does not hold
     * two whole-screen snapshots at once. LVGL's RGB888 is B, G, R. */
    uint8_t *rgb = malloc((size_t)w * h * 3);
    if (!rgb) {
        printf("[shot] out of memory\n");
        exit(1);
    }
    for (uint32_t y = 0; y < h; y++) {
        const uint8_t *row = (const uint8_t *)buf->data + y * buf->header.stride;
        for (uint32_t x = 0; x < w; x++) {
            uint8_t *px = rgb + ((size_t)y * w + x) * 3;
            px[0] = row[x * 3 + 2];
            px[1] = row[x * 3 + 1];
            px[2] = row[x * 3 + 0];
        }
    }
    lv_draw_buf_destroy(buf);

    /* What hangs off lv_layer_top (the setup network's window, the control
     * centre, a notification, a prompt) is not part of the screen, though the
     * panel and the watch's /api/captura show it: each visible child is
     * snapshotted with its alpha (ARGB8888 is B, G, R, A) and laid over. */
    lv_obj_t *layer = lv_layer_top();
    for (uint32_t i = 0; i < lv_obj_get_child_count(layer); i++) {
        lv_obj_t *c = lv_obj_get_child(layer, (int32_t)i);
        if (lv_obj_has_flag(c, LV_OBJ_FLAG_HIDDEN)) {
            continue;
        }
        /* Not from LVGL's own 1 MB: with a phone connected a full screen of
         * ARGB (644 KB) no longer fits there. */
        static uint8_t shot[(AOS_SCREEN_W + 64) * (AOS_SCREEN_H + 64) * 4 + 64];
        lv_draw_buf_t  top_buf, *top = &top_buf;
        lv_draw_buf_init(top, AOS_SCREEN_W + 64, AOS_SCREEN_H + 64, LV_COLOR_FORMAT_ARGB8888,
                         LV_STRIDE_AUTO, lv_draw_buf_align(shot, LV_COLOR_FORMAT_ARGB8888),
                         sizeof(shot) - 64);
        if (lv_snapshot_take_to_draw_buf(c, LV_COLOR_FORMAT_ARGB8888, top) != LV_RESULT_OK) {
            printf("[shot] could not snapshot an overlay\n");
            continue;
        }
        lv_area_t a;
        lv_obj_get_coords(c, &a);
        for (uint32_t y = 0; y < top->header.h; y++) {
            int32_t sy = a.y1 + (int32_t)y;
            if (sy < 0 || sy >= (int32_t)h) {
                continue;
            }
            const uint8_t *trow = (const uint8_t *)top->data + y * top->header.stride;
            for (uint32_t x = 0; x < top->header.w; x++) {
                int32_t sx = a.x1 + (int32_t)x;
                if (sx < 0 || sx >= (int32_t)w) {
                    continue;
                }
                const uint8_t *t = trow + x * 4;
                unsigned a8 = t[3];
                uint8_t *px = rgb + ((size_t)sy * w + (size_t)sx) * 3;
                for (int k = 0; k < 3; k++) {
                    px[k] = (uint8_t)((t[2 - k] * a8 + px[k] * (255u - a8)) / 255u);
                }
            }
        }
    }

    /* The colour filter, as the panel gets it: RGB565 with its bytes swapped. */
    static aos_filter_t filter;
    aos_filter_build(&filter, (int)aos_hal_display_filter(), aos_hal_sim_warm());
    for (size_t i = 0; (filter.mode || filter.warm) && i < (size_t)w * h; i++) {
        uint8_t *px = rgb + i * 3;
        uint16_t v = (uint16_t)((px[0] >> 3) << 11 | (px[1] >> 2) << 5 | px[2] >> 3);
        v = (uint16_t)(v << 8 | v >> 8);
        aos_filter_pixels(&filter, &v, &v, 1);
        v = (uint16_t)(v << 8 | v >> 8);
        px[0] = (uint8_t)((v >> 11) * 255 / 31);
        px[1] = (uint8_t)((v >> 5 & 63) * 255 / 63);
        px[2] = (uint8_t)((v & 31) * 255 / 31);
    }

    FILE *f = fopen(path, "wb");
    if (!f) {
        printf("[shot] cannot write %s\n", path);
        exit(1);
    }
    fprintf(f, "P6\n%u %u\n255\n", w, h);
    fwrite(rgb, 1, (size_t)w * h * 3, f);
    fclose(f);
    free(rgb);
    printf("[shot] %s: %ux%u\n", path, w, h);
}

/* --------------------------------------------------------------------------
 * Keyboard
 *
 * On the board the swipe-right gesture is enough to go back, but on the
 * desktop dragging with the mouse is awkward, so we map keys. As a bonus it
 * leaves shortcuts for jumping between apps while designing.
 * -------------------------------------------------------------------------- */

static void open_by_index(int index)
{
    const aos_app_t *app = aos_ui_app_at(index);
    if (app) {
        aos_ui_open(app->desc.id);
    }
}

/* It subscribes to LV_EVENT_PRESSED on the input device and not to
 * LV_EVENT_KEY: the KEY event is emitted on every read cycle while the key is
 * held down, whereas PRESSED arrives once per press. */
static void key_cb(lv_event_t *event)
{
    (void)event;

    lv_indev_t *indev = lv_indev_active();
    uint32_t key = lv_indev_get_key(indev);

    /* 'a' enters and leaves dimmed mode by hand, so it can be designed without
     * waiting the 15 seconds of inactivity. Any other key wakes. */
    if (key == 'a') {
        aos_hal_display_set_state(
            aos_hal_display_state() == AOS_DISPLAY_ACTIVE ? AOS_DISPLAY_AOD
                                                          : AOS_DISPLAY_ACTIVE);
        return;
    }
    aos_hal_activity();

    switch (key) {
    case LV_KEY_ESC:
    case LV_KEY_BACKSPACE:
    case LV_KEY_LEFT:
        aos_ui_back();
        break;

    case LV_KEY_HOME:
    case 'h':
        aos_ui_home();
        break;

    case LV_KEY_UP:
    case 'm':
        aos_ui_show_launcher();
        break;

    case 'w':
        aos_ui_request_watchface_picker();
        break;

    case 'i':
        aos_hal_sim_set_pose(aos_hal_sim_get_pose() + 1);
        break;

    /* 'n' makes a notification arrive from the imaginary phone, and 'N' the
     * flood of those already pending on connecting, which is the case you have
     * to see fail before fixing it: without a filter, plugging the watch in is
     * thirty screens in a row. */
    case 'n':
        aos_hal_sim_notificacion();
        break;

    /* 'b' switches bluetooth on and off, 'B' starts pairing. Both are there so
     * the four states of the bar's icon can be looked at without having to go
     * into Settings, which does not exist yet. */
    case 'b':
        aos_hal_bt_enable(!aos_hal_bt_enabled());
        break;
    case 'B':
        aos_hal_bt_pair_begin();
        break;

    /* 'W' switches WiFi on and off. It exists for the same reason as 'b': so
     * the status bar can be seen with one radio, with both and with neither
     * without having to go into Settings. */
    case 'W':
        aos_hal_net_enable(!aos_hal_net_enabled());
        break;
    case 'N':
        aos_hal_sim_notificaciones_previas();
        break;
    case 'r':
        aos_hal_sim_rafaga();
        break;

    /* 't' rotates through whatever languages are in sim_fs/lang/, going down
     * the same deferred path as the Settings dropdown. Changing language by
     * hand is six taps and it has to be looked at on every screen being
     * checked, so this gets a lot of use during F2 and F4. */
    case 't': {
        aos_lang_t langs[AOS_LANG_MAX];
        int n = aos_i18n_scan(langs, AOS_LANG_MAX);
        if (n < 2) {
            printf("[sim] no packs in sim_fs/lang/\n");
            break;
        }
        int cur = 0;
        for (int i = 0; i < n; i++) {
            if (strcmp(langs[i].code, aos_i18n_current()) == 0) {
                cur = i;
            }
        }
        const char *next = langs[(cur + 1) % n].code;
        printf("[sim] language -> %s\n", next);
        aos_ui_request_language(next);
        break;
    }

    case 'l':
        aos_ui_launcher_set_style(AOS_LAUNCHER_LIST);
        aos_ui_show_launcher();
        break;

    case 'g':
        aos_ui_launcher_set_style(AOS_LAUNCHER_GRID);
        aos_ui_show_launcher();
        break;

    case 'p':
        aos_ui_launcher_set_style(AOS_LAUNCHER_HONEYCOMB);
        aos_ui_show_launcher();
        break;

    default:
        if (key >= '1' && key <= '9') {
            open_by_index((int)(key - '1'));
        }
        break;
    }
}

/* --------------------------------------------------------------------------
 * Side button and tilt
 *
 * The board's BOOT button is played by the space bar, with the complete
 * press/release pair: an app using the button as a trigger needs to know how
 * long it was held down, not merely that there was a click.
 *
 * SDL's keyboard events do not travel past LVGL's driver (which keeps only
 * what interests it), so we watch them with an SDL_AddEventWatch. That watch
 * runs inside SDL_PollEvent, that is, inside lv_timer_handler(): we cannot
 * call anything there that deletes LVGL objects. So we note it down and the
 * main loop dispatches it afterwards.
 *
 * The tilt comes from the mouse position, which is the only two-axis
 * continuous input there is on the desktop.
 * -------------------------------------------------------------------------- */

#define SIM_BTN_LONG_MS     800

static int      s_btn_queue[8];
static int      s_btn_queued;
static uint32_t s_btn_down_ms;

static void btn_queue(int action)
{
    if (s_btn_queued < (int)(sizeof(s_btn_queue) / sizeof(s_btn_queue[0]))) {
        s_btn_queue[s_btn_queued++] = action;
    }
}

/* The mouse as the finger(s) of aos_hal_touch_frame(); see sim_touch_tick. */
static int  s_mouse_x, s_mouse_y;
static bool s_mouse_down;

static int sim_event_watch(void *userdata, SDL_Event *event)
{
    (void)userdata;

    if ((event->type == SDL_MOUSEBUTTONDOWN || event->type == SDL_MOUSEBUTTONUP) &&
        event->button.button == SDL_BUTTON_LEFT) {
        s_mouse_down = event->type == SDL_MOUSEBUTTONDOWN;
        s_mouse_x = event->button.x / ZOOM;
        s_mouse_y = event->button.y / ZOOM;
        return 1;
    }

    if (event->type == SDL_MOUSEMOTION) {
        s_mouse_x = event->motion.x / ZOOM;
        s_mouse_y = event->motion.y / ZOOM;
        /* centre of the window = flat; the edges, half a g each way */
        float x = ((float)event->motion.x / (float)(AOS_SCREEN_W * ZOOM)) - 0.5f;
        float y = ((float)event->motion.y / (float)(AOS_SCREEN_H * ZOOM)) - 0.5f;
        aos_hal_sim_set_tilt(x, y);
        return 1;
    }

    if (event->type != SDL_KEYDOWN && event->type != SDL_KEYUP) {
        return 1;       /* SDL_Event is a union: only look at 'key' if it is one */
    }
    if (event->key.keysym.sym != SDLK_SPACE) {
        return 1;
    }
    if (event->type == SDL_KEYDOWN && event->key.repeat == 0) {
        s_btn_down_ms = SDL_GetTicks();
        btn_queue(0);           /* AOS_BUTTON_PRESS */
    } else if (event->type == SDL_KEYUP) {
        uint32_t held = SDL_GetTicks() - s_btn_down_ms;
        btn_queue(held >= SIM_BTN_LONG_MS ? 2 : 1);     /* LONG : CLICK */
    }
    return 1;
}

static void btn_dispatch(void)
{
    for (int i = 0; i < s_btn_queued; i++) {
        aos_hal_activity();
        aos_hal_sim_button(s_btn_queue[i]);
    }
    s_btn_queued = 0;
}

/* The same dispatch as main/main.c: it is offered to the app first and, if it
 * does not consume it, click = back and long press = clock. Without this the
 * space bar emulates the button but nobody listens to it, and the physical
 * button's path cannot be tested on the Mac. */
static void sim_button_cb(aos_button_t button, aos_button_action_t action)
{
    if (button != AOS_BUTTON_BOOT) {
        return;
    }
    if (aos_ui_button((int)action)) {
        return;
    }
    if (action == AOS_BUTTON_LONG) {
        aos_ui_home();
    } else if (action == AOS_BUTTON_CLICK) {
        aos_ui_back();
    }
}

/* --------------------------------------------------------------------------
 * Scripted keys
 *
 * AOS_SIM_KEYS="esc,m,1" pushes those keys into SDL's queue, one per second.
 * Useful for verifying navigation hands-free and for taking screenshots always
 * in the same state. It goes through LVGL's real keyboard driver, not through
 * an internal shortcut.
 * -------------------------------------------------------------------------- */

static char     s_script[512];
static char    *s_script_cursor;
static uint64_t s_script_next_ms;
static bool     s_script_release_pending;
static SDL_Keycode s_script_key;

static SDL_Keycode keycode_from_name(const char *name)
{
    if (strcmp(name, "esc") == 0)   return SDLK_ESCAPE;
    if (strcmp(name, "home") == 0)  return SDLK_HOME;
    if (strcmp(name, "up") == 0)    return SDLK_UP;
    if (strcmp(name, "down") == 0)  return SDLK_DOWN;
    if (strcmp(name, "left") == 0)  return SDLK_LEFT;
    if (strcmp(name, "right") == 0) return SDLK_RIGHT;
    if (strcmp(name, "back") == 0)  return SDLK_BACKSPACE;
    return (SDL_Keycode)name[0];
}

/* There is only one window; LVGL's driver routes by windowID. */
static uint32_t sdl_window_id(void)
{
    static uint32_t cached;
    if (cached == 0) {
        for (uint32_t id = 1; id < 16; id++) {
            if (SDL_GetWindowFromID(id) != NULL) {
                cached = id;
                break;
            }
        }
    }
    return cached;
}

/* Printable keys (letters and digits) reach LVGL's driver as SDL_TEXTINPUT,
 * not as SDL_KEYDOWN: only control keys travel there. With a real keyboard SDL
 * generates them itself; when injecting them the correct event has to be
 * built. */
static void script_push_text(char c)
{
    SDL_Event event;
    memset(&event, 0, sizeof(event));
    event.type = SDL_TEXTINPUT;
    event.text.windowID = sdl_window_id();
    event.text.text[0] = c;
    event.text.text[1] = '\0';
    SDL_PushEvent(&event);
}

static void script_push(SDL_Keycode key, bool down)
{
    SDL_Event event;
    memset(&event, 0, sizeof(event));
    event.type            = down ? SDL_KEYDOWN : SDL_KEYUP;
    event.key.state       = down ? SDL_PRESSED : SDL_RELEASED;
    event.key.keysym.sym  = key;
    event.key.keysym.scancode = SDL_GetScancodeFromKey(key);
    SDL_PushEvent(&event);
}

/* Synthetic swipe: LVGL's mouse driver is purely event-driven, so by pushing
 * SDL_MOUSEMOTION we reproduce a real drag. Useful for testing gesture
 * navigation, which is what is used on the board. */
static int s_swipe_left;        /* steps remaining, 0 = no swipe in flight */
static int s_swipe_x, s_swipe_y, s_swipe_dx, s_swipe_dy;

/* Virtual pointer for the script.
 *
 * Pushing SDL events does not work: LVGL's mouse driver routes by windowID and
 * discards anything not coming from the real window. A second pointer-type
 * input device, on the other hand, comes in by the same path as the real mouse
 * (indev_proc_press -> indev_gesture -> LV_EVENT_GESTURE), which is exactly
 * what we want to exercise. */
static lv_indev_t *s_virtual_pointer;
static lv_point_t  s_virtual_point;
static bool        s_virtual_down;

static void virtual_pointer_read(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    data->point = s_virtual_point;
    data->state = s_virtual_down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

static void virtual_pointer_init(lv_display_t *display)
{
    s_virtual_pointer = lv_indev_create();
    lv_indev_set_type(s_virtual_pointer, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(s_virtual_pointer, virtual_pointer_read);
    lv_indev_set_display(s_virtual_pointer, display);
}

static int s_swipe_left;        /* steps remaining, 0 = no swipe in flight */
static int s_swipe_dx, s_swipe_dy;
static bool s_tap_pending;      /* there is a touch waiting to be released */
static uint32_t s_script_gap_ms = 900;

static void swipe_start(const char *dir)
{
    s_swipe_left = 8;

    if (strcmp(dir, "right") == 0) {
        s_virtual_point.x = 40;  s_virtual_point.y = 300; s_swipe_dx = 30;  s_swipe_dy = 0;
    } else if (strcmp(dir, "left") == 0) {
        s_virtual_point.x = 320; s_virtual_point.y = 300; s_swipe_dx = -30; s_swipe_dy = 0;
    } else if (strcmp(dir, "down") == 0) {
        s_virtual_point.x = 184; s_virtual_point.y = 120; s_swipe_dx = 0;   s_swipe_dy = 30;
    } else {    /* up */
        s_virtual_point.x = 184; s_virtual_point.y = 400; s_swipe_dx = 0;   s_swipe_dy = -30;
    }

    s_virtual_down = true;
    printf("[script] swipe %s from (%d,%d)\n", dir,
           (int)s_virtual_point.x, (int)s_virtual_point.y);
}

/* Sustained touch: press and stay. Without this there is no way to test on the
 * desktop anything depending on holding the finger still, which is how 2043
 * opens the pause. Format: hold:184x14:1200 (position and milliseconds). */
static uint64_t s_hold_until;

static void hold_start(const char *arg)
{
    int x = AOS_SCREEN_W / 2, y = AOS_SCREEN_H / 2, ms = 1200;

    if (arg && *arg) {
        sscanf(arg, "%dx%d:%d", &x, &y, &ms);
    }
    s_virtual_point.x = x;
    s_virtual_point.y = y;
    s_virtual_down = true;
    s_hold_until = aos_hal_uptime_ms() + (uint64_t)ms;
    printf("[script] hold at (%d,%d) for %d ms\n", x, y, ms);
}

/* Tilt from the script: tilt:X,Y with both between -0.5 and 0.5, which is the
 * same the mouse gives (the centre of the window is 0,0). Without this there
 * is no way to test hands-free anything driven by moving the board -Remoto's
 * dial, the spirit level- because the script's virtual touch generates no
 * mouse events. It can be asked for in tenths so as not to type decimal
 * points: tilt:-25,0 means -0.25, and tilt:-0.25,0 does too. */
static void tilt_start(const char *arg)
{
    float x = 0.0f, y = 0.0f;
    char  buf[48];
    snprintf(buf, sizeof(buf), "%s", arg ? arg : "");

    char *comma = strchr(buf, 'x');
    if (!comma) {
        comma = strchr(buf, ';');
    }
    if (comma) {
        *comma = '\0';
        y = strtof(comma + 1, NULL);
    }
    x = strtof(buf, NULL);
    if (x > 1.0f || x < -1.0f) x /= 100.0f;
    if (y > 1.0f || y < -1.0f) y /= 100.0f;

    aos_hal_sim_set_tilt(x, y);
    printf("[script] tilt %.3f, %.3f\n", (double)x, (double)y);
}

static void tap_start(const char *arg)
{
    int x = AOS_SCREEN_W / 2;
    int y = AOS_SCREEN_H / 2;
    /* separator 'x' and not a comma: the comma already separates the script's
     * steps */
    if (arg && *arg) {
        sscanf(arg, "%dx%d", &x, &y);
    }
    s_virtual_point.x = x;
    s_virtual_point.y = y;
    s_virtual_down = true;
    s_tap_pending = true;
    printf("[script] tap at (%d,%d)\n", x, y);
}

/* Scripted two-finger pinch and one-finger drag, for aos_gesture without
 * hands (docs/GESTURES.md).
 *
 *   pinch:CXxCY:D0:D1:MS   two fingers side by side around (CX,CY), their
 *                          distance going from D0 to D1 in MS milliseconds
 *   drag:X0xY0:X1xY1:MS    one finger from (X0,Y0) to (X1,Y1) in MS, then up
 *                          (so it also flings: the speed at release is real)
 *
 * The first finger is the virtual pointer, so LVGL sees the press as on the
 * board; the second exists only in aos_hal_touch_frame(). */
static bool     s_pinch_active, s_drag_active;
static uint64_t s_gest_start, s_gest_ms;
static int      s_pinch_cx, s_pinch_cy, s_pinch_d0, s_pinch_d1;
static int      s_drag_x0, s_drag_y0, s_drag_x1, s_drag_y1;
static int      s_pinch_x2, s_pinch_y2;     /* the second finger, for sim_touch_tick */

static void pinch_start(const char *arg)
{
    s_pinch_cx = AOS_SCREEN_W / 2; s_pinch_cy = AOS_SCREEN_H / 2;
    s_pinch_d0 = 80; s_pinch_d1 = 300;
    int ms = 800;
    if (arg && *arg) {
        sscanf(arg, "%dx%d:%d:%d:%d", &s_pinch_cx, &s_pinch_cy,
               &s_pinch_d0, &s_pinch_d1, &ms);
    }
    s_gest_ms = (uint64_t)(ms > 0 ? ms : 1);
    s_gest_start = aos_hal_uptime_ms();
    s_pinch_active = true;
    s_virtual_point.x = s_pinch_cx - s_pinch_d0 / 2;
    s_virtual_point.y = s_pinch_cy;
    s_pinch_x2 = s_pinch_cx + s_pinch_d0 / 2;
    s_pinch_y2 = s_pinch_cy;
    s_virtual_down = true;
    printf("[script] pinch around (%d,%d) from %d to %d px in %d ms\n",
           s_pinch_cx, s_pinch_cy, s_pinch_d0, s_pinch_d1, ms);
}

static void drag_start(const char *arg)
{
    int ms = 500;
    s_drag_x0 = 100; s_drag_y0 = 224; s_drag_x1 = 268; s_drag_y1 = 224;
    if (arg && *arg) {
        sscanf(arg, "%dx%d:%dx%d:%d", &s_drag_x0, &s_drag_y0,
               &s_drag_x1, &s_drag_y1, &ms);
    }
    s_gest_ms = (uint64_t)(ms > 0 ? ms : 1);
    s_gest_start = aos_hal_uptime_ms();
    s_drag_active = true;
    s_virtual_point.x = s_drag_x0;
    s_virtual_point.y = s_drag_y0;
    s_virtual_down = true;
    printf("[script] drag (%d,%d) -> (%d,%d) in %d ms\n",
           s_drag_x0, s_drag_y0, s_drag_x1, s_drag_y1, ms);
}

/* true while a scripted pinch or drag is still moving */
static bool gesture_script_tick(uint64_t now_ms)
{
    if (!s_pinch_active && !s_drag_active) {
        return false;
    }
    uint64_t t = now_ms - s_gest_start;
    if (t >= s_gest_ms) {
        s_pinch_active = s_drag_active = false;
        s_virtual_down = false;
        s_script_next_ms = now_ms + s_script_gap_ms;
        return true;
    }
    float f = (float)t / (float)s_gest_ms;
    if (s_pinch_active) {
        int d = s_pinch_d0 + (int)((float)(s_pinch_d1 - s_pinch_d0) * f);
        s_virtual_point.x = s_pinch_cx - d / 2;
        s_pinch_x2 = s_pinch_cx + d / 2;
    } else {
        s_virtual_point.x = s_drag_x0 + (int)((float)(s_drag_x1 - s_drag_x0) * f);
        s_virtual_point.y = s_drag_y0 + (int)((float)(s_drag_y1 - s_drag_y0) * f);
    }
    return true;
}

/* The sample aos_hal_touch_frame() hands out, built from whoever is touching:
 * the script's virtual finger(s) or the mouse.
 *
 * With Option held the mouse is TWO fingers: the second is the mirror image
 * of the first around the centre of the screen (iOS Simulator does the
 * same), so dragging away from the centre is a pinch out. Adding Shift
 * freezes the gap between them and both move together: a two-finger pan.
 *
 * Samples are rationed to AOS_SIM_TOUCH_HZ (73 by default), the rate the
 * CST820 gives the touch task (docs/GESTURES.md; the 14 first measured was
 * LVGL's task polling it). Set 14 to feel what an app that reads the touch
 * from its own timer gets; AOS_SIM_TOUCH_HZ=0 lifts the ration. */
static void sim_touch_tick(uint64_t now_ms)
{
    static int      hz = -1;
    static uint64_t last_ms;
    static bool     parallel;
    static int      par_dx, par_dy;

    if (hz < 0) {
        const char *env = getenv("AOS_SIM_TOUCH_HZ");
        hz = env ? atoi(env) : 73;
        if (hz < 0) hz = 0;
    }
    if (hz && now_ms - last_ms < (uint64_t)(1000 / hz)) {
        return;
    }
    last_ms = now_ms;

    if (s_pinch_active) {
        aos_hal_sim_set_touch(2, s_virtual_point.x, s_virtual_point.y,
                              s_pinch_x2, s_pinch_y2);
        return;
    }
    if (s_virtual_down) {
        aos_hal_sim_set_touch(1, s_virtual_point.x, s_virtual_point.y, 0, 0);
        return;
    }
    if (!s_mouse_down) {
        parallel = false;
        aos_hal_sim_set_touch(0, 0, 0, 0, 0);
        return;
    }
    SDL_Keymod mod = SDL_GetModState();
    if (!(mod & KMOD_ALT)) {
        parallel = false;
        aos_hal_sim_set_touch(1, s_mouse_x, s_mouse_y, 0, 0);
        return;
    }
    int mx = AOS_SCREEN_W - 1 - s_mouse_x;
    int my = AOS_SCREEN_H - 1 - s_mouse_y;
    if (mod & KMOD_SHIFT) {
        if (!parallel) {
            parallel = true;
            par_dx = mx - s_mouse_x;
            par_dy = my - s_mouse_y;
        }
        mx = s_mouse_x + par_dx;
        my = s_mouse_y + par_dy;
    } else {
        parallel = false;
    }
    aos_hal_sim_set_touch(2, s_mouse_x, s_mouse_y, mx, my);
}

static void script_tick(uint64_t now_ms)
{
    if (gesture_script_tick(now_ms)) {
        return;
    }
    if (now_ms < s_script_next_ms) {
        return;
    }

    if (s_hold_until) {
        if (now_ms < s_hold_until) {
            /* While the finger is down the script does not advance... except
             * to tilt the board. It is the only way to test hands-free
             * something driven by both at once: Remoto's dial latches on press
             * and then follows the turn of the wrist, and if the tilt had to
             * wait for the release, all that could be tested is the latch. */
            if (s_script_cursor && strncmp(s_script_cursor, "tilt:", 5) == 0) {
                char *comma = strchr(s_script_cursor, ',');
                if (comma) {
                    *comma = '\0';
                }
                tilt_start(s_script_cursor + 5);
                s_script_cursor = comma ? comma + 1 : NULL;
            }
            s_script_next_ms = now_ms + 30;     /* the finger is still down */
            return;
        }
        s_virtual_down = false;
        s_hold_until = 0;
        s_script_next_ms = now_ms + s_script_gap_ms;
        return;
    }

    if (s_tap_pending) {
        s_virtual_down = false;
        s_tap_pending = false;
        s_script_next_ms = now_ms + s_script_gap_ms;
        return;
    }

    /* Mind the order: the swipe and the key release are still in flight after
     * the script's last token has been consumed. */
    if (s_swipe_left > 0) {
        s_virtual_point.x += s_swipe_dx;
        s_virtual_point.y += s_swipe_dy;
        s_swipe_left--;
        if (s_swipe_left == 0) {
            s_virtual_down = false;
            s_script_next_ms = now_ms + s_script_gap_ms;
        } else {
            s_script_next_ms = now_ms + 50;
        }
        return;
    }

    if (s_script_release_pending) {
        script_push(s_script_key, false);
        s_script_release_pending = false;
        s_script_next_ms = now_ms + s_script_gap_ms;
        return;
    }

    if (!s_script_cursor) {
        return;
    }

    char *comma = strchr(s_script_cursor, ',');
    if (comma) {
        *comma = '\0';
    }

    if (strncmp(s_script_cursor, "swipe:", 6) == 0) {
        swipe_start(s_script_cursor + 6);
        s_script_next_ms = now_ms + 50;
    } else if (strncmp(s_script_cursor, "pose:", 5) == 0) {
        aos_hal_sim_set_pose(atoi(s_script_cursor + 5));
        s_script_next_ms = now_ms + 50;
    } else if (strncmp(s_script_cursor, "tilt:", 5) == 0) {
        tilt_start(s_script_cursor + 5);
        s_script_next_ms = now_ms + 50;
    } else if (strncmp(s_script_cursor, "ms:", 3) == 0) {
        s_script_gap_ms = (uint32_t)atoi(s_script_cursor + 3);
        printf("[script] gap between steps: %u ms\n",
               (unsigned)s_script_gap_ms);
        /* besides setting the spacing, it waits: that way "ms:3000,tap" is
         * enough to give something time to connect before the first step */
        s_script_next_ms = now_ms + s_script_gap_ms;
    } else if (strncmp(s_script_cursor, "pinch", 5) == 0) {
        pinch_start(s_script_cursor[5] == ':' ? s_script_cursor + 6 : NULL);
        s_script_next_ms = now_ms + 30;
    } else if (strncmp(s_script_cursor, "drag", 4) == 0) {
        drag_start(s_script_cursor[4] == ':' ? s_script_cursor + 5 : NULL);
        s_script_next_ms = now_ms + 30;
    } else if (strncmp(s_script_cursor, "hold:", 5) == 0) {
        hold_start(s_script_cursor + 5);
        s_script_next_ms = now_ms + 30;
    } else if (strncmp(s_script_cursor, "tap", 3) == 0) {
        tap_start(s_script_cursor[3] == ':' ? s_script_cursor + 4 : NULL);
        s_script_next_ms = now_ms + 60;
    } else if (s_script_cursor[0] != '\0') {
        printf("[script] key '%s'\n", s_script_cursor);
        if (s_script_cursor[1] == '\0' && s_script_cursor[0] > ' ' &&
            s_script_cursor[0] < 127) {
            script_push_text(s_script_cursor[0]);
            s_script_next_ms = now_ms + s_script_gap_ms;
        } else {
            s_script_key = keycode_from_name(s_script_cursor);
            script_push(s_script_key, true);
            s_script_release_pending = true;
            s_script_next_ms = now_ms + 120;
        }
    }

    s_script_cursor = comma ? comma + 1 : NULL;
}

/* --------------------------------------------------------------------------
 * Centring check
 *
 * AOS_SIM_LAYOUT=1 walks the screen and reports, for every scaled text, where
 * it really ends up drawn. Useful for verifying alignment without depending on
 * screenshots.
 *
 * AOS_SIM_AUDIT=1 does the version that is useful for multi-language: it walks
 * the tree and prints ONLY the problems, one line per problem and with a fixed
 * prefix, so it can be run over every app and both languages in one go.
 *
 * It looks for three things, which are the three ways a longer translation
 * breaks a screen:
 *
 *   CORTADO  the natural text does not fit in the label's own box. It is what
 *            happens with long_mode CLIP or DOTS and a fixed width designed
 *            for Spanish.
 *   AFUERA   the label runs off the 368x448. It is "AUTO OFF" running off the
 *            edge in 2043.
 *   DESBORDA the label runs out of its container. It may be intentional -text
 *            centred over a smaller background- so it is reported separately.
 *
 * It does not replace looking at the screen: it sees no overlaps and no
 * ugliness. But it finds without eyes the kind of breakage that matters, and
 * it works just as well for the fourth language as for the second.
 * -------------------------------------------------------------------------- */
static void layout_report(lv_obj_t *obj, int depth)
{
    int32_t scale = lv_obj_get_style_transform_scale_x(obj, LV_PART_MAIN);

    if (lv_obj_check_type(obj, &lv_label_class)) {
        /* get_transformed_area transforms the area you pass it: it has to be
         * seeded with the object's coordinates */
        lv_area_t area;
        lv_obj_get_coords(obj, &area);
        lv_obj_get_transformed_area(obj, &area, LV_OBJ_POINT_TRANSFORM_FLAG_RECURSIVE);
        int32_t cx = (area.x1 + area.x2) / 2;
        int32_t cy = (area.y1 + area.y2) / 2;
        printf("  %*s\"%s\"  scale %ld  box x %ld..%ld  centre x=%ld "
               "(screen %d, offset %+ld)\n",
               depth * 2, "", lv_label_get_text(obj), (long)scale,
               (long)area.x1, (long)area.x2, (long)cx,
               AOS_SCREEN_W / 2, (long)(cx - AOS_SCREEN_W / 2));
        (void)cy;
    }

    uint32_t count = lv_obj_get_child_count(obj);
    for (uint32_t i = 0; i < count; i++) {
        layout_report(lv_obj_get_child(obj, i), depth + 1);
    }
}

static int s_audit_hits;

/* A page that scrolls has content off screen by design: that is not an
 * overflow. The width is: nothing in this UI scrolls horizontally. */
static bool ancestro_scrollea(lv_obj_t *obj)
{
    for (lv_obj_t *p = lv_obj_get_parent(obj); p; p = lv_obj_get_parent(p)) {
        if (lv_obj_has_flag(p, LV_OBJ_FLAG_SCROLLABLE)) {
            return true;
        }
    }
    return false;
}

/* A button hardly ever has text of its own: its child label has it. Without
 * this the INTOCABLE line would only say "an object at y 398..442" and you
 * would have to go and count children to know which. */
static const char *audit_nombre(lv_obj_t *obj)
{
    if (lv_obj_check_type(obj, &lv_label_class)) {
        const char *t = lv_label_get_text(obj);
        if (t && *t) {
            return t;
        }
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(obj); i++) {
        lv_obj_t *h = lv_obj_get_child(obj, i);
        if (lv_obj_check_type(h, &lv_label_class)) {
            const char *t = lv_label_get_text(h);
            if (t && *t) {
                return t;
            }
        }
    }
    return "(no text)";
}

static void audit_obj(lv_obj_t *obj, const char *tag)
{
    /* What is hidden is not audited: a tab that is not on screen has its
     * objects wherever and bothers nobody. Without this, the tuner reported a
     * text at y=478 on a 448 screen that was really in the noise tab, hidden. */
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) {
        return;
    }

    /* INTOCABLE: clickable ending below where the touch panel reaches.
     *
     * This board's CST816 reports nothing below y = 395 even though the panel
     * draws down to 448 (the full measurement is in aos_hal.h, next to
     * AOS_TOUCH_Y_MAX). A button down there gives no error: it simply does not
     * respond, and on top of that it looks perfect in the simulator, where the
     * mouse reaches everywhere. That is why the check lives in the audit and
     * not in the eyes: it is exactly the kind of bug a screenshot does not
     * show.
     *
     * The object entirely below the limit is reported (dead) and so is the one
     * crossing it (a usable strip is left at the top), because the second case
     * is the more deceptive: it works "sometimes" and you blame your finger. */
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_CLICKABLE)) {
        lv_area_t a;
        lv_obj_get_coords(obj, &a);
        /* Reach is measured against the landing rows (AOS_TOUCH_LAND_*): the
         * map takes a touch down to 410 and up to 24 (see aos_ui_touch_map);
         * AOS_TOUCH_Y_MIN/MAX stay the comfortable window, where the fit is
         * exact, and only decide what gets a LOWEDGE / HIGHEDGE note. */
        int32_t vivos = AOS_TOUCH_LAND_BOTTOM - a.y1 + 1;   /* reachable px of the object */

        /* Anything hanging off something that scrolls is NOT reported: its
         * coordinates are those of this instant and a finger moves them up.
         * Without this filter, Settings turned up whole -fourteen buttons, one
         * of them at y=1366- and the noise buried the real findings. */
        /* It starts from the PARENT and not from the object: a button made
         * with lv_obj_create() is born with LV_OBJ_FLAG_SCROLLABLE set even
         * though it scrolls nothing, so by looking at itself it excluded
         * itself. With that version of the filter Vida's five buttons -which
         * are dead- did not show up, and Nivel's did, only because they use
         * aos_button(). */
        bool scrollea = false;
        for (lv_obj_t *p = lv_obj_get_parent(obj); p; p = lv_obj_get_parent(p)) {
            if (lv_obj_has_flag(p, LV_OBJ_FLAG_SCROLLABLE)) {
                scrollea = true;
                break;
            }
        }

        /* Two ways of being unreachable, and for a while only the first was
         * checked.
         *
         *   1. Almost nothing is left. Under 20 px of live strip there is no
         *      target at all, whatever the object's size.
         *
         *   2. THE CENTRE IS DEAD. A finger goes to the middle of a control,
         *      not to its top edge, so a button whose centre falls below the
         *      limit does not work in the hand even if a sliver of it is
         *      technically live.
         *
         * The second one was missing and it cost a real bug: the watchface
         * picker's buttons span y 369..415, which leaves vivos = 22 and passed
         * the "< 20" test by two pixels, while their centre sat at 392 -below
         * the limit-. On the board the picker opened and then would not
         * respond. See docs/internal/HANDOFF-PUBLICACION.md, section 3.
         *
         * BUT a dead centre is NOT breakage, and that had to be learnt from the
         * board rather than from the arithmetic. Measured on the four controls
         * that sit low today:
         *
         *     picker's button   46 px tall, 22 live (47%), centre 392
         *     alarm's Nueva     60 px tall, 23 live (38%), centre 397
         *     convert's 0 , +/- 54 px tall, 25 live (46%), centre 392
         *     dice's TIRAR      62 px tall, 27 live (43%), centre 394
         *
         * They are the same case geometrically, and yet three of them are used
         * every day without trouble. What made the picker feel broken was not
         * its shape: it was that the touch calibration had been wiped at the
         * same time, so every press landed offset as well. With cal_* in place
         * a live strip of 40% is plenty of target.
         *
         * So this half is reported as LOWEDGE and does NOT count as a problem:
         * it is the list of what to look at on the board if something feels
         * unresponsive, not a list of defects. UNTOUCHABLE stays for what has
         * almost nothing left, which is breakage in any hand. */
        int32_t centro = (a.y1 + a.y2) / 2;

        /* A finger in a dead band lands on a known row (AOS_TOUCH_LAND_*,
         * see aos_hal.h): a control that contains that row is reachable from
         * the whole band, however little of it lies inside the window. */
        bool lands_bottom = a.y1 <= AOS_TOUCH_LAND_BOTTOM && a.y2 >= AOS_TOUCH_LAND_BOTTOM;
        bool lands_top    = a.y1 <= AOS_TOUCH_LAND_TOP    && a.y2 >= AOS_TOUCH_LAND_TOP;

        if (!scrollea && a.y2 > AOS_TOUCH_Y_MAX && !lands_bottom) {
            if (vivos < 20) {
                printf("AUDIT UNTOUCHABLE %s | %s | y %ld..%ld (centre %ld, %ld px live) | %s\n",
                       tag, audit_nombre(obj), (long)a.y1, (long)a.y2,
                       (long)centro, (long)vivos,
                       vivos <= 0 ? "DEAD" : "only a few px left");
                s_audit_hits++;
            } else if (centro > AOS_TOUCH_Y_MAX && vivos < 40) {
                printf("AUDIT LOWEDGE %s | %s | y %ld..%ld (centre %ld, %ld px live)\n",
                       tag, audit_nombre(obj), (long)a.y1, (long)a.y2,
                       (long)centro, (long)vivos);
            }
        }

        /* And the TOP, measured on 2026-09-11 (AOS_TOUCH_Y_MIN): the panel
         * reports nothing above y = 55. Bars of buttons at y = 8..48 had
         * "worked" for weeks only because an uncalibrated panel reported the
         * touch 50 px too high; once calibrated, every one of them was dead.
         * Same rule mirrored: what has almost nothing left below the line is
         * broken, a wide object that merely crosses it is HIGHEDGE. */
        int32_t vivos_top = a.y2 - AOS_TOUCH_LAND_TOP + 1;
        if (!scrollea && a.y1 < AOS_TOUCH_Y_MIN && !lands_top) {
            if (vivos_top < 20) {
                printf("AUDIT UNTOUCHABLE %s | %s | y %ld..%ld (centre %ld, %ld px live) | %s\n",
                       tag, audit_nombre(obj), (long)a.y1, (long)a.y2,
                       (long)centro, (long)vivos_top,
                       vivos_top <= 0 ? "DEAD, above the touch panel" : "only a few px left at the top");
                s_audit_hits++;
            } else if (centro < AOS_TOUCH_Y_MIN && vivos_top < 40) {
                printf("AUDIT HIGHEDGE %s | %s | y %ld..%ld (centre %ld, %ld px live)\n",
                       tag, audit_nombre(obj), (long)a.y1, (long)a.y2,
                       (long)centro, (long)vivos_top);
            }
        }
    }

    if (lv_obj_check_type(obj, &lv_label_class)) {
        const char *txt = lv_label_get_text(obj);
        if (txt && *txt) {
            lv_area_t a;
            lv_obj_get_coords(obj, &a);
            int32_t w = lv_area_get_width(&a);
            int32_t h = lv_area_get_height(&a);

            /* How large the loose text is, with the font and letter spacing
             * this label has set. */
            const lv_font_t *font = lv_obj_get_style_text_font(obj, LV_PART_MAIN);
            int32_t ls = lv_obj_get_style_text_letter_space(obj, LV_PART_MAIN);
            int32_t lsp = lv_obj_get_style_text_line_space(obj, LV_PART_MAIN);
            lv_label_long_mode_t lm = lv_label_get_long_mode(obj);
            int32_t maxw = (lm == LV_LABEL_LONG_MODE_WRAP) ? w : LV_COORD_MAX;

            lv_point_t nat;
            lv_text_get_size(&nat, txt, font, ls, lsp, maxw, LV_TEXT_FLAG_NONE);

            /* No "fixed width" filter.
             *
             * It had one, looking at lv_obj_get_style_width() !=
             * LV_SIZE_CONTENT, and it left out precisely the labels the PARENT
             * sizes: the ones in the app menu were clipped to "Taschenla..."
             * in German and this said not a word, because their style still
             * says SIZE_CONTENT.
             *
             * It is not needed: a content-sized label has a width EQUAL to the
             * natural one, so the comparison below is never true for it. The
             * filter only covered up real cases.
             *
             * Thresholds, not equalities. lv_text_get_size() returns the full
             * line height -descender included- and comes out some 3 px more
             * than the box even when the text fits perfectly: against that,
             * +4. In width +2 is enough, and width is what a translation
             * breaks. */
            /* LVGL with LONG_DOT OVERWRITES the label's own text: from then on
             * lv_label_get_text() returns "Taschenla..." and not
             * "Taschenlampe". Which means the clipping cannot be MEASURED,
             * only inferred: if the mode is the dotted one, the text ends in
             * "..." and its width reaches almost to the edge of the box, then
             * it was clipped.
             *
             * The closeness to the edge is what separates this from a string
             * that ends in dots in its own right -"Buscando...",
             * "verbinde..."-, which in a roomy box measures rather less. */
            if (lm == LV_LABEL_LONG_MODE_DOTS) {
                size_t n = strlen(txt);
                if (n >= 3 && strcmp(txt + n - 3, "...") == 0 && nat.x > w - 12) {
                    printf("AUDIT ELLIPSIS %s | \"%s\" | box %ldx%ld\n",
                           tag, txt, (long)w, (long)h);
                }
            }

            if (lm != LV_LABEL_LONG_MODE_SCROLL &&
                lm != LV_LABEL_LONG_MODE_SCROLL_CIRCULAR &&
                (nat.x > w + 2 || nat.y > h + 4)) {
                /* DOTS is a declaration by whoever wrote the screen: "I know
                 * it may not fit, clip it". That is not breakage and cannot
                 * count as such, but it IS worth seeing: it says which strings
                 * have to be shortened in that language to be understood. That
                 * is why it comes out under a different name and does not add
                 * to the total. */
                printf("AUDIT %s %s | \"%s\" | box %ldx%ld text %ldx%ld\n",
                       lm == LV_LABEL_LONG_MODE_DOTS ? "ELLIPSIS" : "CLIPPED ",
                       tag, txt, (long)w, (long)h, (long)nat.x, (long)nat.y);
                if (lm != LV_LABEL_LONG_MODE_DOTS) {
                    s_audit_hits++;
                }
            }

            lv_area_t t = a;
            lv_obj_get_transformed_area(obj, &t, LV_OBJ_POINT_TRANSFORM_FLAG_RECURSIVE);
            bool scroll = ancestro_scrollea(obj);
            /* LVGL's areas are inclusive, but get_transformed_area adds a
             * pixel of margin: a full-width label reports 0..368 and not
             * 0..367. Hence ">" and not ">=". */
            bool fuera_x = (t.x1 < 0 || t.x2 > AOS_SCREEN_W);
            bool fuera_y = !scroll && (t.y1 < 0 || t.y2 > AOS_SCREEN_H);
            if (fuera_x || fuera_y) {
                printf("AUDIT OFFSCREEN %s | \"%s\" | x %ld..%ld y %ld..%ld\n",
                       tag, txt, (long)t.x1, (long)t.x2, (long)t.y1, (long)t.y2);
                s_audit_hits++;
            }

            lv_obj_t *par = lv_obj_get_parent(obj);
            if (par && !lv_obj_check_type(par, &lv_label_class)) {
                lv_area_t pa;
                lv_obj_get_coords(par, &pa);
                /* Width AND height. Looking only at the width let through a
                 * calendar label that, not fitting lengthwise, wrapped onto
                 * two lines and spilled below its header: horizontally it fit
                 * perfectly. A screenshot found it, not this. */
                bool ancho = (a.x1 < pa.x1 - 1 || a.x2 > pa.x2 + 1);
                /* The height only counts if nothing scrolls, the same as in
                 * AFUERA: on a page that scrolls ALL the content below is
                 * outside the parent by design. */
                bool alto  = !scroll && (a.y1 < pa.y1 - 1 || a.y2 > pa.y2 + 1);
                if (lv_area_get_width(&pa) > 0 && (ancho || alto)) {
                    printf("AUDIT OVERFLOW %s | \"%s\" | label %ld..%ld/%ld..%ld parent %ld..%ld/%ld..%ld\n",
                           tag, txt, (long)a.x1, (long)a.x2, (long)a.y1, (long)a.y2,
                           (long)pa.x1, (long)pa.x2, (long)pa.y1, (long)pa.y2);
                    s_audit_hits++;
                }
            }
        }
    }

    uint32_t count = lv_obj_get_child_count(obj);
    for (uint32_t i = 0; i < count; i++) {
        audit_obj(lv_obj_get_child(obj, i), tag);
    }
}

static void audit_run(const char *tag)
{
    s_audit_hits = 0;
    audit_obj(lv_screen_active(), tag);
    printf("AUDIT END %s | %d problems\n", tag, s_audit_hits);
}

static void print_help(void)
{
    printf("\n  AmoledOS - simulator\n"
           "  ---------------------------------------------------------\n"
           "  mouse: drag up = menu, drag right = back\n"
           "  Option + drag: two fingers (pinch around the centre),\n"
           "  Option + Shift + drag: both fingers move together\n"
           "  ESC / backspace / left arrow ....... back\n"
           "  H / Home key ....................... watch\n"
           "  M / up arrow ....................... app menu\n"
           "  L / G / P .......................... list/grid/honeycomb menu\n"
           "  1..9 ............................... open app N\n"
           "  W .................................. change watchface\n"
           "  T .................................. cycle language\n"
           "  A .................................. dimmed mode (always-on)\n"
           "  I .................................. board posture (IMU)\n"
           "  SPACE .............................. side button (BOOT)\n"
           "  mouse .............................. tilt (accelerometer)\n"
           "  ---------------------------------------------------------\n\n");
}

int main(void)
{
    /* line by line: if you redirect the output to a file, the logs appear
     * straight away and not when the buffer fills */
    setvbuf(stdout, NULL, _IOLBF, 0);

    lv_init();

    lv_display_t *display = lv_sdl_window_create(AOS_SCREEN_W * ZOOM,
                                                 AOS_SCREEN_H * ZOOM);
    lv_sdl_window_set_zoom(display, ZOOM);
    lv_sdl_window_set_title(display, "AmoledOS - ESP32-S3-Touch-AMOLED-1.8");

    SDL_AddEventWatch(sim_event_watch, NULL);

    lv_indev_t *mouse = lv_sdl_mouse_create();
    lv_indev_set_display(mouse, display);

    /* With no group attached: we do not want the keyboard moving focus
     * between widgets, only telling us which key was pressed. */
    lv_indev_t *keyboard = lv_sdl_keyboard_create();
    lv_indev_set_display(keyboard, display);
    lv_indev_add_event_cb(keyboard, key_cb, LV_EVENT_PRESSED, NULL);

    /* The virtual pointer has to exist before aos_ui_init(), which is what
     * hooks the gesture handler onto each input device. */
    /* AOS_SIM_BT=3 fires a pairing request at startup, so
     * tools/audit_layout.sh can look at that overlay: it hangs off
     * lv_layer_top and appears only when the phone asks, so there is no key
     * script that reaches it reproducibly. Values 1 and 2 are used by
     * Settings. */
    {
        const char *sim_bt = getenv("AOS_SIM_BT");
        if (sim_bt && sim_bt[0] == '3') {
            aos_hal_bt_pair_begin();
        }
    }

    if (getenv("AOS_SIM_KEYS")) {
        virtual_pointer_init(display);
    }

    aos_hal_init();
    aos_hal_set_button_cb(sim_button_cb);
    /* AOS_SIM_FACE=face.agua starts on that watchface: the preference the
     * picker writes, set before the clock is mounted. */
    {
        const char *face = getenv("AOS_SIM_FACE");
        if (face && *face) {
            aos_hal_pref_set_str("face", face);
        }
    }
    aos_ui_init();
    /* AOS_SIM_SPLASH=60 leaves the boot's loading screen up, at that per cent */
    if (getenv("AOS_SIM_SPLASH")) {
        aos_splash_progress(atoi(getenv("AOS_SIM_SPLASH")), 100);
    }
    dim_veil_init();
    aos_apps_register_builtin();
    sim_register_dynamic_apps();

    /* AOS_SIM_VIEW=launcher|grid|honeycomb|<app.id> starts straight on that
     * screen, to iterate on the design without having to navigate every
     * time. */
    const char *sdump = getenv("AOS_SIM_STOREDUMP");
    if (sdump && *sdump) {
        storedump(sdump);       /* writes the file and exits */
    }
    const char *dump = getenv("AOS_SIM_ICONDUMP");
    if (dump && *dump) {
        icondump(dump);         /* writes the file and exits */
    }

    /* AOS_SIM_PLAY=sim_fs/music/x/y.mp3 starts the (silent) player with that
     * file and its folder, for screens that show what is playing. */
    const char *play = getenv("AOS_SIM_PLAY");
    if (play) {
        aos_hal_player_play_folder(play);
    }

    const char *view = getenv("AOS_SIM_VIEW");
    if (view) {
        if (strcmp(view, "launcher") == 0) {
            aos_ui_show_launcher();
        } else if (strcmp(view, "grid") == 0) {
            aos_ui_launcher_set_style(AOS_LAUNCHER_GRID);
            aos_ui_show_launcher();
        } else if (strcmp(view, "honeycomb") == 0) {
            aos_ui_launcher_set_style(AOS_LAUNCHER_HONEYCOMB);
            aos_ui_show_launcher();
        } else if (strcmp(view, "control") == 0) {
            aos_control_open();             /* the control centre, v0.5.1 */
        } else if (strcmp(view, "setup") == 0) {
            aos_setup_open();               /* AOS_SIM_SETUP=<page> */
        } else if (strcmp(view, "firstboot") == 0) {
            aos_setup_check();              /* as at boot: needs empty prefs */
        } else if (strcmp(view, "icontest") == 0) {
            icontest_build();
        } else {
            aos_ui_open(view);
        }
    }

    const char *shot_env = getenv("AOS_SIM_SHOT");
    uint64_t shot_at = 0;
    if (shot_env && *shot_env) {
        const char *ms = getenv("AOS_SIM_SHOT_MS");
        long value = ms ? atol(ms) : 0;
        shot_at = (value > 100) ? (uint64_t)value : 1500;
    }

    const char *script = getenv("AOS_SIM_KEYS");
    if (script) {
        /* Truncating silently costs a good while: the script runs half way,
         * the last step comes out split ("key 'swip'") and you start looking
         * for the bug in the app. */
        if (strlen(script) >= sizeof(s_script)) {
            printf("[script] WARNING: the script is %zu characters and the "
                   "maximum is %zu; it gets cut\n",
                   strlen(script), sizeof(s_script) - 1);
        }
        snprintf(s_script, sizeof(s_script), "%s", script);
        s_script_cursor  = s_script;
        s_script_next_ms = 1200;    /* give the screen time to draw */
    }

    /* AOS_SIM_POS="x,y" pins the window at a known place; useful for taking
     * screenshots always of the same crop. Either way we print where it ended
     * up, which is what screencapture -R needs. */
    SDL_Window *window = SDL_GetWindowFromID(sdl_window_id());
    if (window) {
        const char *pos = getenv("AOS_SIM_POS");
        int x = 0, y = 0;
        if (pos && sscanf(pos, "%d,%d", &x, &y) == 2) {
            SDL_SetWindowPosition(window, x, y);
        }
        SDL_GetWindowPosition(window, &x, &y);
        printf("[sim] window at %d,%d  (screencapture -R %d,%d,%d,%d)\n",
               x, y, x, y, AOS_SCREEN_W * ZOOM, AOS_SCREEN_H * ZOOM);
    }

    print_help();

    /* AOS_SIM_LAYOUT=1 reports at 1500 ms; with a larger number it can be
     * looked at after the script has done its work. */
    const char *layout_env = getenv("AOS_SIM_LAYOUT");
    uint64_t layout_at = 0;
    if (layout_env) {
        long value = atol(layout_env);
        layout_at = (value > 100) ? (uint64_t)value : 1500;
    }

    /* AOS_SIM_AUDIT=<label> audits the layout at 2 s and exits. The label goes
     * on every line so the output of many runs can be collected together.
     * AOS_SIM_AUDIT_MS changes the wait if the screen takes a while to
     * assemble. */
    const char *audit_env = getenv("AOS_SIM_AUDIT");
    uint64_t audit_at = 0;
    if (audit_env && *audit_env) {
        const char *ms = getenv("AOS_SIM_AUDIT_MS");
        long value = ms ? atol(ms) : 0;
        audit_at = (value > 100) ? (uint64_t)value : 2000;
    }

    uint64_t last_tick = 0;
    while (1) {
        uint32_t idle = lv_timer_handler();
        if (idle > 10) {
            idle = 10;
        }
        usleep(idle * 1000);

        btn_dispatch();

        uint64_t now = aos_hal_uptime_ms();
        script_tick(now);
        sim_touch_tick(now);
        {
            static uint64_t last_steps_tick;
            if (now - last_steps_tick >= 5000) {
                last_steps_tick = now;
                aos_steps_tick();
            }
        }
        aos_hal_sim_link_tick();        /* the UDP link's frames and clockwork */

        if (shot_at && now >= shot_at && lv_anim_count_running() == 0) {
            shot_dump(shot_env);
            exit(0);
        }

        if (layout_at && now >= layout_at) {
            layout_at = 0;
            printf("[layout] on-screen texts:\n");
            layout_report(lv_screen_active(), 0);
        }

        if (audit_at && now >= audit_at) {
            /* With an animation in flight, the WHOLE screen is shifted: on
             * opening an app its root starts at x=368 and slides to 0. If the
             * audit looks right then, every text of that app is reported as
             * AFUERA by exactly one screen width, and the report accuses a
             * regression that does not exist -and a different app on each run,
             * which is what made it hard to believe-.
             *
             * It waits until no animation is left alive, with a cap in case
             * some screen animates forever. */
            if (lv_anim_count_running() > 0 && now < audit_at + 3000) {
                continue;
            }
            audit_run(audit_env);
            fflush(stdout);
            return 0;
        }

        if (now - last_tick >= 200) {
            last_tick = now;
            aos_hal_sim_idle_tick();
            aos_ui_tick();
            aos_alarm_service_tick();
            aos_update_note_tick();
            /* AOS_SIM_RING=1: an alarm rings two seconds in */
            static bool rung;
            if (!rung && getenv("AOS_SIM_RING") && aos_hal_uptime_ms() > 2000) {
                rung = true;
                aos_alarm_ui_ring(7 * 60 + 30);
            }
            dim_veil_update();
        }
    }
    return 0;
}
