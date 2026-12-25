/*
 * The reference: P4OS's machine (ab_avr.c and ab_avr.h in this folder, as
 * they are there, apps/arduboy/main of commit 22889429), which
 * played the community's games on the ESP32-P4. The app's interpreter was
 * written again for the ESP32-S3 and must do exactly the same: tools/abtest.c
 * runs both, side by side.
 */
#define ab_init         r_init
#define ab_load_hex     r_load_hex
#define ab_set_fx       r_set_fx
#define ab_reset        r_reset
#define ab_set_buttons  r_set_buttons
#define ab_run          r_run
#define ab_display_grab r_display_grab
#define ab_screen_render r_screen_render
#define ab_display_take r_display_take
#define ab_audio_take   r_audio_take
#define ab_state_size   r_state_size
#define ab_state_save   r_state_save
#define ab_state_load   r_state_load
#include "ab_avr.c"
#include "ref.h"

static ab_mach_t M;
static uint8_t F[AB_FLASH_BYTES];
static ab_op_t D[AB_FLASH_WORDS + 2];

void ref_new(const uint8_t *flash, uint8_t *fx, uint32_t fx_size)
{
    ab_init(&M, F, D);
    memcpy(F, flash, sizeof F);
    decode_all(&M);
    if (fx) ab_set_fx(&M, fx, fx_size);
    ab_reset(&M);
}

void ref_ram(const uint8_t *data, size_t n) { memcpy(M.data + 0x100, data, n); }
void ref_buttons(uint8_t b) { ab_set_buttons(&M, b); }
void ref_run(uint32_t cycles) { ab_run(&M, cycles); }
int  ref_audio(int16_t *out, int max) { return ab_audio_take(&M, out, max); }
void ref_display(uint8_t *out) { ab_display_take(&M, out); }

void ref_view(ref_view_t *v)
{
    *v = (ref_view_t){ M.data, M.eeprom, M.gddram, M.fr[0], M.cycle, M.next_event, M.sleep_cycles,
                       M.pc, M.n_irq, M.frames_done, M.sp, M.sreg, M.fr_n, M.sleeping };
}
