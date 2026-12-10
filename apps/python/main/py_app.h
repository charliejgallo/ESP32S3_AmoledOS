/*
 * PYTHON - what the list (py_app.c) and the view that runs a script
 * (py_script.c) share.
 */
#pragma once

#include "aos_app.h"

#include <stdbool.h>
#include <stddef.h>

/* <card>/python/apps/<name>; false without a card or when it does not fit */
bool py_apps_path(const char *name, char *out, size_t n);

/* The view that runs one script, on root (py_script.c). pys_tick() from the
 * owner's tick; true when the view wants to be closed (✕, sys.exit()).
 * pys_close() stops the script and deletes the view; false if the
 * interpreter did not stop (its memory is then left, not freed). */
typedef struct pys pys_t;
pys_t *pys_open(aos_app_t *self, lv_obj_t *root, const char *file);
bool   pys_tick(pys_t *s);
bool   pys_close(pys_t *s);

/* the callbacks of a .py's own app, py.<name> (py_script.c) */
void py_script_describe(aos_app_t *app);
