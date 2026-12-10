/*
 * PYTHON - the console's keyboard (py_kbd.c).
 *
 * Made for a finger on a 368 px screen, not shrunk from a computer's: eight
 * keys across (42 px each) and five rows (41 px), all of it above the line
 * where the watch's touch stops reading (y 390). Three pages:
 *
 *   abc   the most used signs of Python on the top row, ( ) : . , " ' =,
 *         the letters in alphabetical order below, ⌫ ↵ ⇧ on the right
 *   123   digits and every other sign, Tab and the history (↑ ↓)
 *   Py    whole words: print( range( len( def for in if else: return
 *         import while elif True False None aos. not
 *
 * ⇧ capitalises the next letter. A word or a capital takes the keyboard back
 * to abc. A bubble above the finger shows the key it is on, since the
 * finger covers it.
 *
 * A key hands over the text it types, or one of these:
 *   "/enter" "/bs" "/tab" "/up" "/down"
 */
#pragma once

#include "lvgl.h"

typedef void (*kbd_cb_t)(void *user, const char *key);

#define KBD_H   222             /* five rows and their gaps */

lv_obj_t *kbd_create(lv_obj_t *parent, kbd_cb_t cb, void *user);
