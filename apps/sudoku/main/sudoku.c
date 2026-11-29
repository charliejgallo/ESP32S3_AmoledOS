/*
 * AmoledOS - Sudoku
 *
 * Classic 9x9 in five levels measured by the techniques they need, 6x6 to
 * start with, Diagonal, Killer and a daily challenge that is the same board
 * on every watch. Notes, undo and redo, hints that name the technique and
 * show it on the board, mistakes marked, coins and six themes to buy with
 * them.
 *
 * A port of P4OS's Sudoku (apps/sudoku): its engine (sd_core.c, unchanged
 * but for a yield hook), its rules and coins (sd_game.c) and its files
 * (sd_save.c). The screen is this watch's, made again: sd_draw.c says how a
 * 9x9 fits at 37 px a cell in the band the finger reaches and how a digit
 * goes in (a number pad of big keys over the half of the board away from
 * the cell); sd_ui.c has the screens. The files are listed in sd_app.h.
 *
 * Development switches (the simulator; getenv() is NULL on the watch):
 *   SD_COINS=n       start with n coins (not saved unless something else is)
 *   SD_FILL=k        a new game comes with all but k cells filled in
 *   SD_START=m,l     open on a new game of mode m (0 classic, 1 6x6,
 *                    2 diagonal, 3 killer) and level l
 *   SD_SCREEN=n      open on screen n (4 themes, 5 settings)
 *   SD_TRACE=1       log every touch on the board
 *   SD_STEPS=n       with SD_START, the solver plays n steps first
 *   SD_SLOW=ms       every board takes the generator that long (the waiting screen)
 */
#include "sd_app.h"

#include "aos_icon_ops.h"

#include <stdlib.h>

/* A board with its boxes, one cell chosen and notes in two others. */
static const uint8_t SUDOKU_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, 0, 0, 68, 68, 12, AIC_C_LIT(0xF4F1EA), 255),
    AIC_INTO,
    AIC_RECT(AIC_CENTER, 0, 0, 21, 21, 3, AIC_C_LIT(0x3D8BFF), 255),
    AIC_RECT(AIC_CENTER, -11, 0, 3, 64, 0, AIC_C_LIT(0x2B2B2B), 255),
    AIC_RECT(AIC_CENTER, 11, 0, 3, 64, 0, AIC_C_LIT(0x2B2B2B), 255),
    AIC_RECT(AIC_CENTER, 0, -11, 64, 3, 0, AIC_C_LIT(0x2B2B2B), 255),
    AIC_RECT(AIC_CENTER, 0, 11, 64, 3, 0, AIC_C_LIT(0x2B2B2B), 255),
    /* a digit in the middle cell, drawn as a 1 */
    AIC_RECT(AIC_CENTER, 1, 0, 4, 13, 2, AIC_C_TEXT, 255),
    AIC_RECT(AIC_CENTER, -2, -5, 5, 3, 1, AIC_C_TEXT, 255),
    /* notes: three dots up left, two down right */
    AIC_RECT(AIC_CENTER, -27, -27, 4, 4, AIC_CIRCLE, AIC_C_LIT(0x5E5E5E), 255),
    AIC_RECT(AIC_CENTER, -20, -27, 4, 4, AIC_CIRCLE, AIC_C_LIT(0x5E5E5E), 255),
    AIC_RECT(AIC_CENTER, -27, -20, 4, 4, AIC_CIRCLE, AIC_C_LIT(0x5E5E5E), 255),
    AIC_RECT(AIC_CENTER, 20, 22, 4, 4, AIC_CIRCLE, AIC_C_LIT(0x5E5E5E), 255),
    AIC_RECT(AIC_CENTER, 27, 27, 4, 4, AIC_CIRCLE, AIC_C_LIT(0x5E5E5E), 255),
    /* a given digit, a block, in the right middle cell */
    AIC_RECT(AIC_CENTER, 22, 0, 8, 12, 2, AIC_C_LIT(0x1A1A1A), 255),
    AIC_OUT,
    AIC_END
};

static void *create(aos_app_t *self, lv_obj_t *root)
{
    if (!sd_D.loaded) {
        sd_data_load();
        const char *c = getenv("SD_COINS");
        if (c) sd_D.coins = (uint32_t)atoi(c);
        sd_game_load();
    }
    sd_gen_start();
    sd_ui_create(root, self);
    return &sd_G;
}

static void destroy(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    sd_ui_destroy();
    sd_gen_stop();
}

static void hide(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    sd_ui_hide();
}

static void show(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    sd_ui_show();
}

static bool back(aos_app_t *self, void *inst)
{
    (void)self;
    (void)inst;
    return sd_ui_back();
}

static bool sudoku_init(aos_app_t *app)
{
    app->desc.id       = "demo.sudoku";
    app->desc.name     = "Sudoku";
    app->desc.icon     = "9";               /* the fallback, if the blob were refused */
    app->desc.icon_vec = AOS_ICON_NONE;
    aos_icon_set_ops(app, SUDOKU_ICON, sizeof SUDOKU_ICON);
    app->desc.color_a  = 0x2D6FD6;
    app->desc.color_b  = 0x0B2A66;
    app->desc.order    = 164;
    /* The back swipe stays the system's: nothing here drags further than a
     * cell. KEEP_AWAKE is a setting (sd_ui.c), off by default. */
    app->desc.flags    = AOS_APP_FLAG_FULLSCREEN;
    app->create  = create;
    app->destroy = destroy;
    app->hide    = hide;
    app->show    = show;
    app->back    = back;
    return true;
}

AOS_APP_ENTRY(sudoku_init);
