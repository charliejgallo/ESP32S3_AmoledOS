/*
 * AmoledOS - NES: the few Retro-Go functions nofrendo calls.
 *
 * Retro-Go's nofrendo logs through rg_system_log() and finds a game in its
 * database by rg_crc32() of the ROM. Both are given here instead of pulling
 * Retro-Go's system code: the log goes to aos_hal_log() and the CRC is the
 * usual zlib one, which the database's entries are made with. strdup() is
 * here too, because the firmware's symbol table does not export it.
 * (From P4OS's Emulador, cores/nes/nes_rg_shim.h.)
 *
 * Every file of the core includes this header (nofrendo's nes/utils.h
 * does, at the end of nes/nes.h), so it is also where the core asks for
 * -O2: the .so is compiled at -Os by elf_loader.cmake, per-file options do
 * not reach that step, and the CPU and PPU loops are the whole frame. The
 * simulator's clang does not know the pragma and builds the core with -O2
 * anyway (sim/CMakeLists.txt).
 */
#pragma once

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>  /* rg_system.h brings it, and nes.c and state.c count on it */

#define RG_LOG_PRINTF 0

/* nofrendo's levels: 1 error, 2 warning, 3 info, 4 debug. */
void nes_rg_log(int level, const char *context, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
uint32_t nes_rg_crc32(uint32_t crc, const uint8_t *buf, size_t len);
char *nes_rg_strdup(const char *s);

/* How much of the log passes: messages up to 'max_level'. The count of
 * messages is reset too: a broken game that logs on every frame is cut off
 * after a few dozen lines. */
void nes_rg_shim_init(int max_level);

#define rg_system_log nes_rg_log
#define rg_crc32      nes_rg_crc32
/* nofrendo's two strdup() calls (rom.c, nes.c): the firmware does not lend
 * it. This header comes after <string.h> in every file of the core. */
#define strdup        nes_rg_strdup

/* Retro-Go puts the CPU loop in IRAM; a card app has no IRAM of its own and
 * runs from PSRAM through the MMU. */
#ifndef IRAM_ATTR
#define IRAM_ATTR
#endif
