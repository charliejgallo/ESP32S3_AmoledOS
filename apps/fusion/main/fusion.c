/*
 * AmoledOS - Fusión
 *
 * A board of numbered tiles: a swipe slides every tile that way, two equal
 * tiles that meet become one of double the value, and after each move a new
 * one appears. The game ends when no move is left.
 *
 * Boards of 3x3, 4x4 and 5x5 and three modes: Clásico (a goal per level,
 * each one higher, each worth an extra undo), Contra reloj (two minutes,
 * goals add time, undoing costs time) and Bloques (stones that never move
 * and cut the lines). Eleven achievements, a record per size and mode, two
 * themes drawn in code and the game in course kept on the card.
 *
 * A port of P4OS's Fusión (apps/sumar): its rules and its ideas of play.
 * The screen is this watch's: see fu_ui.c for the layout and fu_draw.c for
 * how it is painted. The files are described in fu_app.h.
 *
 * Controls: a swipe anywhere moves; the HUD's left button pauses and the
 * right one undoes. The watch's button pauses, then goes to the menu, then
 * leaves; in the menu a swipe right leaves too.
 */
#include "fu_app.h"
#include "fu_ui.h"

#include "aos_icon_ops.h"

/* A small tile with its wake runs into a bigger one: they add up. */
static const uint8_t FUSION_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, -35, -7, 11, 4, 2, AIC_C_LIT(0x22CDE8), 140),
    AIC_RECT(AIC_CENTER, -37, 6, 8, 4, 2, AIC_C_LIT(0x22CDE8), 100),
    AIC_RECT(AIC_CENTER, -16, 0, 24, 24, 6, AIC_C_LIT(0x22CDE8), 255),
    AIC_RECT(AIC_CENTER, 14, 0, 36, 36, 9, AIC_C_LIT(0xF2982D), 255),
    AIC_GRAD(AIC_C_LIT(0xEE5C3A), AIC_GRAD_VER),
    AIC_BORDER(AIC_DIV(34), AIC_C_LIT(0xFFD9A0), 200),
    AIC_INTO,
    AIC_RECT(AIC_CENTER, 0, 0, 17, 5, 2, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, 0, 0, 5, 17, 2, AIC_C_TEXT, 255),
    AIC_OUT,
    AIC_END
};

static void *create(aos_app_t *self, lv_obj_t *root)
{
    static bool loaded;
    if (!loaded) {
        fu_prefs_load();
        loaded = true;
    }
    fu_ui_create(root, self);
    return &fu_G;
}

static void destroy(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    fu_ui_destroy();
}

static void hide(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    fu_ui_hide();
}

static void show(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    fu_ui_show();
}

static bool back(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    return fu_ui_back();
}

static bool fusion_init(aos_app_t *app)
{
    app->desc.id       = "demo.fusion";
    app->desc.name     = "Fusión";
    app->desc.icon     = "+";               /* the fallback, if the blob were refused */
    app->desc.icon_vec = AOS_ICON_NONE;
    aos_icon_set_ops(app, FUSION_ICON, sizeof FUSION_ICON);
    app->desc.color_a  = 0x1A1F4A;
    app->desc.color_b  = 0x070914;
    app->desc.order    = 158;
    /* NO_SWIPE: every swipe is a move here, the four of them, and the way
     * out is the app's (the button, or a swipe right in the menu). */
    app->desc.flags    = AOS_APP_FLAG_KEEP_AWAKE | AOS_APP_FLAG_FULLSCREEN |
                         AOS_APP_FLAG_NO_SWIPE | AOS_APP_FLAG_LONG_DRAG;
    app->create  = create;
    app->destroy = destroy;
    app->hide    = hide;
    app->show    = show;
    app->back    = back;
    return true;
}

AOS_APP_ENTRY(fusion_init);
