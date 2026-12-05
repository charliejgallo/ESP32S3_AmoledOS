/*
 * AmoledOS - Crucigrama
 *
 * A 5x5 mini crossword a day, in Spanish, English or German: the watch's
 * language or one chosen in the app. Tap a square to choose it and again to
 * turn between across and down; the letters come from a keyboard of 4 rows
 * of 7 big keys under the grid, and the clue of the chosen word is read in
 * the band at the bottom that the finger does not reach. A calendar holds
 * the puzzles of past days; a letter or a whole word can be revealed, or the
 * grid checked. The time of each puzzle, and the streak of days.
 *
 * The puzzles are in crucigrama.pak, next to the .so on the card, built
 * offline by tools/mk_pack.py from a lexicon written for this app (README).
 *
 *   cr_core.c   the pack, the grid, the cursor, the hints, the save; no LVGL
 *   cr_ui.c     the three screens
 *
 * Development switches (the simulator; getenv() is NULL on the watch):
 *   CR_LANG=xx     the puzzles in this language (es, en, de)
 *   CR_SCREEN=n    open on 1 today's puzzle, 2 the calendar, 3 the hints,
 *                  4 a solved puzzle
 *   CR_FILL=k      the puzzle opens with all but k squares written in
 *   CR_DAY=n       today is n days later (or earlier, negative)
 *   CR_PUZ=i       screen 1 opens puzzle i instead of today's
 *   CR_HELP=1      screen 4 solves it with help
 */
#include "cr_ui.h"

#include "aos_icon_ops.h"

/* A grid of five by five with two black squares and a word lit, its square in yellow. */
static const uint8_t CRUCI_ICON[] = {
    AIC_HEADER,
    AIC_RECT(AIC_CENTER, 0, 0, 70, 70, 8, AIC_C_LIT(0x2B2B2B), 255),
    AIC_INTO,
    /* the squares: paper, 12 px with 2 px of line, a word lit in blue */
    AIC_RECT(AIC_CENTER, 0, 0, 66, 66, 4, AIC_C_LIT(0xF2EFE6), 255),
    AIC_RECT(AIC_CENTER, 0, -13, 66, 12, 0, AIC_C_LIT(0xA9CDF5), 255),
    AIC_RECT(AIC_CENTER, 13, -13, 12, 12, 0, AIC_C_LIT(0xFFD60A), 255),
    AIC_RECT(AIC_CENTER, -27, -27, 12, 12, 2, AIC_C_LIT(0x101010), 255),
    AIC_RECT(AIC_CENTER, 27, 27, 12, 12, 2, AIC_C_LIT(0x101010), 255),
    /* the lines */
    AIC_RECT(AIC_CENTER, -20, 0, 2, 66, 0, AIC_C_LIT(0x2B2B2B), 255),
    AIC_RECT(AIC_CENTER, -7, 0, 2, 66, 0, AIC_C_LIT(0x2B2B2B), 255),
    AIC_RECT(AIC_CENTER, 7, 0, 2, 66, 0, AIC_C_LIT(0x2B2B2B), 255),
    AIC_RECT(AIC_CENTER, 20, 0, 2, 66, 0, AIC_C_LIT(0x2B2B2B), 255),
    AIC_RECT(AIC_CENTER, 0, -20, 66, 2, 0, AIC_C_LIT(0x2B2B2B), 255),
    AIC_RECT(AIC_CENTER, 0, -7, 66, 2, 0, AIC_C_LIT(0x2B2B2B), 255),
    AIC_RECT(AIC_CENTER, 0, 7, 66, 2, 0, AIC_C_LIT(0x2B2B2B), 255),
    AIC_RECT(AIC_CENTER, 0, 20, 66, 2, 0, AIC_C_LIT(0x2B2B2B), 255),
    AIC_OUT,
    AIC_END
};

static void *create(aos_app_t *self, lv_obj_t *root)
{
    return cr_ui_create(self, root);
}

static void destroy(aos_app_t *self, void *inst)
{
    (void)self;
    cr_ui_destroy(inst);
}

static void hide(aos_app_t *self, void *inst)
{
    (void)self;
    cr_ui_hide(inst);
}

static void show(aos_app_t *self, void *inst)
{
    (void)self;
    cr_ui_show(inst);
}

static bool back(aos_app_t *self, void *inst)
{
    (void)self;
    return cr_ui_back(inst);
}

static bool cruci_init(aos_app_t *app)
{
    app->desc.id       = "demo.crucigrama";
    app->desc.name     = "Crucigrama";
    app->desc.icon     = "#";               /* the fallback, if the blob were refused */
    app->desc.icon_vec = AOS_ICON_NONE;
    aos_icon_set_ops(app, CRUCI_ICON, sizeof CRUCI_ICON);
    app->desc.color_a  = 0xE8B33A;
    app->desc.color_b  = 0x7A4A0E;
    app->desc.order    = 168;
    /* Nothing drags: the back swipe stays the system's. */
    app->desc.flags    = AOS_APP_FLAG_FULLSCREEN;
    app->create  = create;
    app->destroy = destroy;
    app->hide    = hide;
    app->show    = show;
    app->back    = back;
    return true;
}

AOS_APP_ENTRY(cruci_init);
