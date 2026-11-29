/*
 * AmoledOS - Fusión: what fusion.c needs of the screens (fu_ui.c)
 */
#pragma once

#include "aos_app.h"
#include "lvgl.h"

void fu_ui_create(lv_obj_t *root, aos_app_t *self);
void fu_ui_destroy(void);
void fu_ui_hide(void);
void fu_ui_show(void);
bool fu_ui_back(void);
void fu_ui_pause(void);
