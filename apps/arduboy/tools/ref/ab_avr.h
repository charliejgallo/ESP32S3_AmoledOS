/*
 * P4OS - Arduboy: the machine.
 *
 * An Arduboy is an ATmega32U4 at 16 MHz with a 128x64 SSD1306 OLED on its
 * SPI port, six buttons on input pins and a piezo speaker between PC6 and
 * PC7. This is that machine, written for this app (no third-party code):
 *
 *   - the AVR core: the whole AVRe+ instruction set of the 32U4, with its
 *     cycle counts, predecoded once from the flash into a table of
 *     operations so the interpreter's inner loop decodes nothing;
 *   - the peripherals the games use: timers 0, 1, 3 and 4 (every waveform
 *     mode, their interrupts and the compare outputs that drive the
 *     speaker), SPI, the EEPROM, the ADC (a random seed), the PLL, sleep,
 *     the watchdog, and enough of the USB device registers for the Arduino
 *     core to start without a cable;
 *   - the SSD1306: its command set and its 1 KB of display RAM;
 *   - the optional FX flash (a W25Q128 on the same SPI, chip select on PD1
 *     or PD2) that Arduboy FX games read their data from;
 *   - the speaker: the level of the two pins, integrated over each sample.
 *
 * Time is kept in CPU cycles. The peripherals are lazy: a timer is brought
 * up to date when the program touches it or when its next event is due,
 * and the interpreter runs flat out between events. SLEEP jumps straight
 * to the next event, which is where most of an Arduboy's frame goes.
 *
 * Plain C, no P4OS headers: tools/abhost.c runs it on the Mac.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AB_CLOCK        16000000u
#define AB_FLASH_BYTES  32768
#define AB_FLASH_WORDS  (AB_FLASH_BYTES / 2)
#define AB_RAM_END      0x0B00          /* data space: registers, I/O, 2.5 KB of SRAM */
#define AB_EEPROM_BYTES 1024
#define AB_W            128
#define AB_H            64

/* The sound: one sample every 512 cycles (31250 Hz), so a sample's index is
 * a shift of the cycle count. */
#define AB_AUDIO_SHIFT  9
#define AB_AUDIO_RATE   (AB_CLOCK >> AB_AUDIO_SHIFT)
#define AB_AUDIO_MAX    2048            /* samples held between two reads (a step makes 521) */

/* The buttons, as ab_set_buttons() takes them. */
enum {
    AB_BTN_UP    = 1u << 0,
    AB_BTN_DOWN  = 1u << 1,
    AB_BTN_LEFT  = 1u << 2,
    AB_BTN_RIGHT = 1u << 3,
    AB_BTN_A     = 1u << 4,
    AB_BTN_B     = 1u << 5,
};

/* One predecoded instruction: the address of its handler in the
 * interpreter (filled on the first run: the table is "pre-threaded") and
 * the operation and its operands packed in a word: op in bits 0-7, the
 * first operand in 8-15, the second (an address, an offset, a constant)
 * in 16-31. */
typedef struct {
    const void *h;
    uint32_t    w;
} ab_op_t;

/* A 16-bit (or the 10-bit) timer's running state. */
typedef struct {
    uint64_t last;          /* the cycle tcnt was last brought up to          */
    uint64_t tick;          /* the timer's own clock count at 'last'          */
    uint16_t tcnt;
    int8_t   dir;           /* +1 counting up, -1 down (dual-slope modes)     */
    uint8_t  temp;          /* the high-byte latch of 16-bit accesses         */
    uint8_t  oc;            /* compare outputs' levels, bit per channel A,B,C/D */
    uint16_t ocr_buf[4];    /* the compare values in use (double buffered in PWM) */
} ab_timer_t;

typedef struct ab_mach {
    /* ---- the core ---- */
    uint8_t  data[AB_RAM_END + 64];     /* registers, I/O, SRAM (+ a guard)  */
    uint16_t sp;
    uint8_t  sreg;
    uint32_t pc;                        /* in words                          */
    uint64_t cycle;                     /* since reset                       */
    uint64_t next_event;                /* the peripherals' next due cycle   */
    bool     sleeping;
    bool     brk;                       /* the loop must stop and look again */
    bool     dirty;                     /* the peripherals' plan is stale     */
    bool     threaded;                  /* dec[].h filled for this program    */
    uint8_t  irq_hold;                  /* an instruction runs after SEI/RETI before an interrupt */

    uint8_t  *flash;                    /* AB_FLASH_BYTES                    */
    ab_op_t  *dec;                      /* AB_FLASH_WORDS + 2                */

    /* ---- peripherals ---- */
    ab_timer_t t0, t1, t3, t4;
    uint8_t  buttons;                   /* AB_BTN_* held                     */
    uint8_t  pin_in[6];                 /* what the outside drives on B..F (1 = high) */

    uint64_t spi_done;                  /* the byte in flight ends here       */
    bool     spi_busy;
    uint8_t  spi_in;                    /* the byte received                  */

    uint8_t  eeprom[AB_EEPROM_BYTES];
    bool     eeprom_dirty;
    uint64_t ee_busy_until;
    uint64_t ee_mpe_until;

    uint64_t adc_done;
    bool     adc_busy;
    uint32_t rng;

    uint64_t wdt_due;                   /* 0: off                             */
    uint64_t wdt_kick;

    /* ---- the display (SSD1306) ---- */
    uint8_t  gddram[AB_W * AB_H / 8];
    uint8_t  cmd[8];                    /* a command being received           */
    uint8_t  cmd_n, cmd_need;
    uint8_t  col, col_lo, col_hi;       /* the column window                  */
    uint8_t  page, page_lo, page_hi;
    uint8_t  addr_mode;                 /* 0 horizontal, 1 vertical, 2 page   */
    uint8_t  contrast;
    bool     disp_on, invert, all_on, seg_remap, com_flip;
    uint8_t  start_line, disp_offset, mux;
    uint32_t data_bytes;                /* display data received since reset  */
    uint32_t frames_done;               /* times the write pointer wrapped    */
    /* the last frames completed since the last ab_display_take() (a ring) */
    uint8_t  fr[4][AB_W * AB_H / 8];
    uint8_t  fr_n, fr_head;

    /* ---- the FX flash (W25Q128) ---- */
    uint8_t  *fx;                       /* the game's data and save, or NULL */
    uint32_t fx_size;
    uint32_t fx_base;                   /* where the data sits in the chip's 16 MB */
    uint8_t  fx_cmd, fx_n;
    uint32_t fx_addr;
    bool     fx_sel;
    uint8_t  fx_cs_bit;                 /* PD1 or PD2                         */
    bool     fx_wel;                    /* write enabled                      */
    bool     fx_dirty;                  /* the game wrote to its save area    */

    /* ---- the speaker ---- */
    int32_t  a_level;                   /* -256..256: PC6 minus PC7           */
    uint64_t a_last;
    int32_t  a_acc;
    int16_t  audio[AB_AUDIO_MAX];
    int      audio_n;

    /* ---- a byte written to the USART (UDR1): tests and debugging ---- */
    void   (*uart)(void *ctx, uint8_t byte);
    void    *uart_ctx;

    /* ---- counters, for the log ---- */
    uint64_t sleep_cycles;
    uint32_t n_irq;
    uint8_t  led;                       /* the RGB LED and the TX/RX LEDs, bits */
} ab_mach_t;

/* Allocation is the caller's (the machine is ~200 KB with its tables): it
 * hands a zeroed ab_mach_t and the flash and decode buffers. */
void ab_init(ab_mach_t *m, uint8_t *flash, ab_op_t *dec);

/* Loads an Intel HEX image into the flash. false (and err filled) if the
 * file is not one, or does not fit. */
bool ab_load_hex(ab_mach_t *m, const char *text, size_t len, char *err, size_t errlen);

/* The FX data (optional): the game's data followed by its save area, both
 * already padded (the data to 256 bytes, the save to 4 KB), placed at the
 * end of the chip's 16 MB as the FX tools place a single game. The buffer
 * stays the caller's and is written to when the game saves. */
void ab_set_fx(ab_mach_t *m, uint8_t *data, uint32_t size);

/* Power-on reset: registers, peripherals and display; the EEPROM stays. */
void ab_reset(ab_mach_t *m);

void ab_set_buttons(ab_mach_t *m, uint8_t buttons);

/* Runs the machine for this many cycles (one frame of 60 Hz: 266667). */
void ab_run(ab_mach_t *m, uint32_t cycles);

/* The display, in two halves so that the machine's core does only the
 * cheap one: ab_display_grab() copies the frames the game completed since
 * the last call (or the display RAM, when it completed none) with the
 * panel's settings, and ab_screen_render() turns them, anywhere, into one
 * byte per pixel (0 dark, 255 lit, in between for a pixel lit in some of
 * those frames: the games that draw grey by flickering) with the panel's
 * flips, inversion, contrast and on/off applied. out: AB_W * AB_H bytes.
 * ab_display_take() is the two together. They return the frames the game
 * completed. */
typedef struct {
    uint8_t fr[4][AB_W * AB_H / 8];     /* the newest first                    */
    uint8_t n;                          /* frames in fr, 1..4                  */
    uint8_t done;                       /* frames the game completed           */
    uint8_t on, all_on, invert, seg_remap, com_flip;
    uint8_t start_line, contrast;
    uint8_t led;                        /* the RGB LED: bit 0 red, 1 green, 2 blue */
} ab_screen_t;

int ab_display_grab(ab_mach_t *m, ab_screen_t *s);
int ab_screen_render(const ab_screen_t *s, uint8_t *out);
int ab_display_take(ab_mach_t *m, uint8_t *out);

/* The sound made since the last call, AB_AUDIO_RATE mono, -32767..32767
 * before the caller's volume. Returns the number of samples. */
int ab_audio_take(ab_mach_t *m, int16_t *out, int max);

/* Where the game was left: the whole machine but its program, its FX data
 * and the caller's hooks. ab_state_size() bytes; ab_state_load() refuses a
 * state of another program (or of another build of this app). */
size_t ab_state_size(void);
void   ab_state_save(const ab_mach_t *m, uint8_t *out);
bool   ab_state_load(ab_mach_t *m, const uint8_t *in, size_t n);
