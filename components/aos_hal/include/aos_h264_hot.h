/*
 * The H.264 decoder's fast part, in internal RAM only while there is a
 * decoder. Whoever calls tinyh264 (aos_h264.c, /api/h264bench) takes it
 * before h264bsdAlloc() and drops it after h264bsdFree().
 */
#pragma once

#include <stdbool.h>

/* Counted. True when it runs from internal RAM; false when there was no room
 * and the decoder runs from flash, 18-22 % slower. It has to be dropped in
 * both cases. */
bool aos_h264_hot_take(void);
void aos_h264_hot_drop(void);
