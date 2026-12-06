/*
 * CRUCIGRAMA - the screens. See crucigrama.c.
 */
#pragma once

#include "aos_app.h"
#include "cr_core.h"

void *cr_ui_create(aos_app_t *self, lv_obj_t *root);
void  cr_ui_destroy(void *inst);
void  cr_ui_hide(void *inst);
void  cr_ui_show(void *inst);
bool  cr_ui_back(void *inst);
