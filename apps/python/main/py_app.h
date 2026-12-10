/*
 * PYTHON - what the console (py_app.c) and the apps' view (py_script.c)
 * share.
 */
#pragma once

#include "aos_app.h"

#include <stdbool.h>
#include <stddef.h>

/* <card>/python/apps/<name>; false without a card or when it does not fit */
bool py_apps_path(const char *name, char *out, size_t n);

/* the callbacks of a .py's app (py_script.c) */
void py_script_describe(aos_app_t *app);
