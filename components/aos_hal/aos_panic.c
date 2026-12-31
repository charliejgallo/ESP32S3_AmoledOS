/*
 * The task watchdog's panic, with the interrupts held.
 *
 * A crash gets to the panic handler with every interrupt below the debug level
 * masked. The task watchdog does not: it calls the handler straight from its
 * own interrupt, a level 1 one, and levels 2 and 3 stay open while the core
 * dump is written. The Bluetooth controller's is a level 3 that lives in flash
 * (CONFIG_BT_CTRL_RUN_IN_FLASH_ONLY), and each erase and write of the dump
 * turns the flash's cache off: the first radio event in that time is a second
 * panic inside the first, and the dump is lost ("Re-entered core dump!", seen
 * by cable on 2026-12-30).
 *
 * The linker brings the call here (--wrap, CMakeLists.txt) and the IDF stays
 * as it is. The level is the one panic_handler_asm.S sets for every other
 * crash. It is never lowered again: the handler does not come back.
 */
#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "xtensa/xtruntime.h"
#include "xtensa/config/core.h"

void __real_xt_unhandled_exception(void *frame);
void __wrap_xt_unhandled_exception(void *frame);

void IRAM_ATTR __wrap_xt_unhandled_exception(void *frame)
{
    (void)XTOS_SET_MIN_INTLEVEL(XCHAL_DEBUGLEVEL - 2);
    __real_xt_unhandled_exception(frame);
}
