/*
 * PYTHON - what MicroPython's core asks of the port's HAL (mpconfigport.h
 * points MICROPY_MPHALPORT_H here; py_rt.c has them).
 */
#pragma once

/* no pins here: there is no machine module */
#define mp_hal_pin_obj_t

/* Ctrl-C is the console's Stop (py_interrupt), not a character */
static inline void mp_hal_set_interrupt_char(int c) { (void)c; }

/* os.urandom() */
#include <stddef.h>
void mp_hal_get_random(size_t n, void *buf);
