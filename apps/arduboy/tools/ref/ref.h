/* The reference machine (ref.c) behind names of its own, so that a test can
 * run it beside the app's. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    const uint8_t *data, *eeprom, *gddram, *fr;
    uint64_t cycle, next_event, sleep_cycles;
    uint32_t pc, n_irq, frames_done;
    uint16_t sp;
    uint8_t  sreg, fr_n;
    bool     sleeping;
} ref_view_t;

void ref_new(const uint8_t *flash, uint8_t *fx, uint32_t fx_size);
void ref_ram(const uint8_t *data, size_t n);        /* the SRAM's first contents */
void ref_buttons(uint8_t b);
void ref_run(uint32_t cycles);
int  ref_audio(int16_t *out, int max);
void ref_display(uint8_t *out);
void ref_view(ref_view_t *v);
