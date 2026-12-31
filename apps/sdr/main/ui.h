/*
 * SDR - what the screens share. sdr.c holds the app, the home page and the
 * helpers; spectrum.c and scan.c the two tools. Everything runs on LVGL's
 * thread, from one timer.
 */
#pragma once

#include "classify.h"

#include "aos_app.h"
#include "aos_fonts.h"
#include "aos_hal.h"
#include "aos_i18n.h"
#include "aos_theme.h"
#include "aos_ui.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SCR_W       368
#define SCR_H       448
#define TICK_MS     50

/* The glass: rows 24..410 take a finger (aos_hal.h). */
#define ROW_TOP     24
#define ROW_BOTTOM  410
#define SIDE        14
/* A button at the foot of a page: it runs past ROW_BOTTOM to use the glass,
 * and what is under that row is still enough to hit. */
#define BOTTOM_BTN_Y    362
#define BOTTOM_BTN_H    62

typedef enum { PAGE_HOME, PAGE_SPECTRUM, PAGE_SCAN, PAGE_DETAIL, PAGE_FIND } page_t;

/* sdr.c */
void      ui_go(page_t page);
page_t    ui_page(void);
lv_obj_t *ui_root(void);
void     *ui_psram(size_t n);                /* zeroed, NULL if it does not fit */
int32_t   ui_pref(const char *key, int32_t def);
void      ui_pref_set(const char *key, int32_t v);

lv_obj_t *ui_box(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h);
lv_obj_t *ui_label(lv_obj_t *parent, const char *text, const lv_font_t *f, lv_color_t c);
/* A button with a centred label; ui_button_text() changes it. */
lv_obj_t *ui_button(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h,
                    const char *text, lv_color_t bg, lv_event_cb_t cb, void *ud);
void      ui_button_text(lv_obj_t *b, const char *text);
void      ui_button_color(lv_obj_t *b, lv_color_t bg);

/* A sheet over the page with a back button, closed by it, by the BOOT button
 * or by the back swipe. Returns the part that scrolls, to fill from y 0. */
lv_obj_t *ui_sheet_open(const char *title);
void      ui_sheet_close(void);
bool      ui_sheet_is_open(void);

/* spectrum.c */
void spec_build(lv_obj_t *page);
void spec_tick(void);
void spec_leave(void);                       /* the page goes away: radio back */
void spec_hidden(bool hidden);

/* scan.c */
bool scan_init(void);
void scan_free(void);
void scan_build(lv_obj_t *page);             /* the list */
void scan_detail_build(lv_obj_t *page);
void scan_find_build(lv_obj_t *page);
void scan_tick(page_t page);
void scan_leave(void);                       /* leaving the tool: radios back */
void scan_hidden(bool hidden);
page_t scan_back(page_t page);               /* where back goes from a scan page */
