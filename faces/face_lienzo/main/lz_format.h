/*
 * AmoledOS - Lienzo: the file of a design (lienzo_<n>.lnz).
 *
 * Written by the page (web/face_lienzo.html), read by the face. The page does
 * the work: it draws the fonts, the hands and the icons with the browser and
 * sends pieces ready to be put on the screen. The watch only composes them.
 *
 * Little-endian. A header and then chunks, each padded to 4 bytes:
 *
 *   header   "LNZ1", u32 length of the whole file, u16 version, u16 chunks, u32 0
 *   chunk    4 letters, u32 length (without the padding), data
 *
 *   NAME     the design's name, UTF-8
 *   BACK     an image: everything still, under what changes, 368x448
 *   BAOD     an image: the same for the dimmed look (none = black)
 *   FONT     u16 id, u8 fmt, u8 0, u16 glyphs, u16 0, u32 raw, u32 packed,
 *            the glyphs (lz_glyph_t), then their pixels
 *   LIST     u16 id, u16 count, then count times: u16 n, u16 code[n]
 *   TEXT HAND ARC_ BAR_ ISET SPRT   what changes, bottom to top (lz_*_t)
 *   JSON     what the editor needs to open the design again. The watch stops
 *            reading here: SRC_ chunks (its pictures) follow.
 *
 * An image is lz_img_t and then its data. Pixels are what LVGL wants: RGB565,
 * RGB565A8 (the colours and then the alphas) or A8 (tinted by the element).
 * "packed" is a zlib stream unless it says otherwise.
 */
#pragma once

#include <stdint.h>

#define LZ_VERSION  1

enum { LZ_RAW = 0, LZ_ZLIB = 1, LZ_JPEG = 2 };              /* codec */
enum { LZ_RGB565 = 0, LZ_RGB565A8 = 1, LZ_A8 = 2 };         /* fmt */
enum { LZ_LIT = 1, LZ_AOD = 2 };                            /* flags: shown in */

/* A text's codes: below 0xF000 a glyph; numbers from 0xF000; and words, the
 * list in the low byte and what picks the word in the bits above it. */
#define LZ_NUM      0xF000
#define LZ_WORD     0xF400

enum {
    LZN_HH = 0, LZN_H, LZN_MM, LZN_SS,          /* the hour as the setting wants it */
    LZN_D, LZN_DD, LZN_MO, LZN_YEAR, LZN_YY,
    LZN_BATT, LZN_STEPS, LZN_GOAL, LZN_STEPS_PCT,
    LZN_TEMP, LZN_TMIN, LZN_TMAX,
    LZN_ALARM, LZN_PHONE, LZN_NOTIF, LZN_MOON,
    LZN_H24, LZN_H12, LZN_WEEK, LZN_YDAY,
};
enum { LZW_WDAY = 0, LZW_MONTH, LZW_SKY, LZW_MOON, LZW_AMPM };

/* What a hand, an arc or a bar follows, 0..10000 */
enum {
    LZS_HOUR12 = 0, LZS_HOUR24, LZS_MIN, LZS_SEC,
    LZS_BATT, LZS_STEPS, LZS_PHONE, LZS_MOON, LZS_TEMP, LZS_WDAY, LZS_YDAY,
};
enum { LZI_SKY = 0, LZI_MOON };                 /* what picks a picture */

#pragma pack(push, 1)
typedef struct { char magic[4]; uint32_t len; uint16_t version, chunks; uint32_t zero; } lz_head_t;
typedef struct { char id[4]; uint32_t len; } lz_chunk_t;
typedef struct { uint8_t codec, fmt; uint16_t w, h; int16_t x, y; uint16_t zero; uint32_t packed; } lz_img_t;
typedef struct { uint16_t id; uint8_t fmt, zero; uint16_t count, zero2; uint32_t raw, packed; } lz_font_t;
typedef struct { uint32_t code, off; int16_t adv, ox, oy; uint16_t w, h, zero; } lz_glyph_t;
typedef struct { uint8_t flags, opa, aod_opa, zero; } lz_el_t;
/* y is the baseline; align 0 left, 1 centre, 2 right of x */
typedef struct { lz_el_t el; uint16_t font; int16_t x, y; uint8_t align; int8_t space; uint32_t col;
                 uint16_t n, zero; } lz_text_t;
/* px, py: the pivot on the screen; ax, ay: in the image; tenths of a degree */
typedef struct { lz_el_t el; uint8_t src, zero[3]; int16_t px, py, ax, ay, start, sweep; } lz_hand_t;
typedef struct { lz_el_t el; uint8_t src, round, bg_opa, zero; uint16_t width, r; int16_t cx, cy;
                 int16_t start, sweep; uint32_t col, bg; } lz_arc_t;
typedef struct { lz_el_t el; uint8_t src, up, bg_opa, radius; int16_t x, y; uint16_t w, h;
                 uint32_t col, bg; } lz_bar_t;
typedef struct { lz_el_t el; uint8_t src, count; uint16_t zero; } lz_iset_t;
#pragma pack(pop)
