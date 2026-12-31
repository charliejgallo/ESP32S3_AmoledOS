/*
 * AmoledOS - ESP32-S3 radio sample dump.
 *
 * The registers and PHY calls are undocumented; how they are used was learned
 * from the ESPARGOS ESP-SDR project (https://github.com/ESPARGOS/esp-sdr).
 * This is an independent implementation, with no code taken from it, and it
 * was checked on the board against ESP-IDF 5.5.7:
 *
 *  - a burst takes 207 us at 80 MS/s, 411 us at 40, 1026 us at 16;
 *  - the filter register takes 0 (the whole 80 MHz) to 63 (about +-6 MHz),
 *    the driver's own value (32 or 33) passes about +-11 MHz;
 *  - the spectrum comes out mirrored: baseband +f is LO - f;
 *  - after tuning by hand the driver still believes it is on its channel, so
 *    the stack has to be restarted before Wi-Fi is used again.
 */
#include "aos_sdr.h"
#include "sdr_radio.h"

#include "esp_idf_version.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "heap_memory_layout.h"
#include "soc/soc.h"

#if ESP_IDF_VERSION < ESP_IDF_VERSION_VAL(5, 5, 0) || ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 6, 0)
#error "CONFIG_AOS_SDR uses private PHY functions checked with ESP-IDF 5.5 only: see docs/SDR.md"
#endif

#define DUMP_BASE       0x3fcd0000u
#define DUMP_END        0x3fce0000u

#define REG_DUMP_CTRL   0x60033d5cu
#define REG_DUMP_LANES  0x60033d90u
#define REG_DUMP_OWNER  0x600c101cu

#define CTRL_40M        (1u << 15)
#define CTRL_16M        (1u << 16)
#define CTRL_DONE       (1u << 18)
#define CTRL_TRIGGER    (1u << 19)
#define CTRL_ENABLE     (1u << 31)
#define OWNER_DUMP      4u              /* this bank belongs to the radio */
#define LANES_IQ        (0u | (1u << 6) | (2u << 12) | (3u << 18))

#define SENTINEL        0xa5a0055au
#define DUMP_TIMEOUT_US 20000

#define I2C_RXFILTER    0x67
#define FILTER_WIDE     0u
#define FILTER_NARROW   63u

/* Kept out of the heap and, by sdr_guard.ld, out of the static sections. */
SOC_RESERVE_MEMORY_REGION(DUMP_BASE, DUMP_END, aos_sdr_dump);

/* libphy */
extern void set_chanfreq(unsigned mhz, unsigned arg);
extern void set_rf_freq_offset(unsigned arg, unsigned mhz, int khz);
/* ROM */
extern void rom_rx_gain_force(unsigned on, unsigned index);
extern unsigned rom_chip_i2c_readReg(unsigned block, unsigned host, unsigned reg);
extern void rom_chip_i2c_writeReg(unsigned block, unsigned host, unsigned reg, unsigned val);

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static unsigned s_filter_saved[2];

void sdr_radio_begin(void)
{
    for (int i = 0; i < 2; i++) {
        s_filter_saved[i] = rom_chip_i2c_readReg(I2C_RXFILTER, 0, 4 + i);
    }
}

void sdr_radio_tune(uint32_t khz)
{
    set_chanfreq(2412, 0);              /* a calibrated starting point */
    set_rf_freq_offset(0, khz / 1000, khz % 1000);
}

void sdr_radio_gain(int gain)
{
    /* Released first: forcing the same index again must be seen as an edge. */
    rom_rx_gain_force(0, 0);
    if (gain >= 0) {
        rom_rx_gain_force(1, gain > SDR_GAIN_MAX ? SDR_GAIN_MAX : gain);
    }
}

void sdr_radio_filter(int filter)
{
    for (int i = 0; i < 2; i++) {
        unsigned v = s_filter_saved[i];
        if (filter == AOS_SDR_FILTER_WIDE) v = (v & ~63u) | FILTER_WIDE;
        if (filter == AOS_SDR_FILTER_NARROW) v = (v & ~63u) | FILTER_NARROW;
        rom_chip_i2c_writeReg(I2C_RXFILTER, 0, 4 + i, v);
    }
}

void sdr_radio_end(void)
{
    rom_rx_gain_force(0, 0);
    sdr_radio_filter(AOS_SDR_FILTER_NORMAL);
}

bool sdr_radio_capture(int rate_msps)
{
    volatile uint32_t *buf = (volatile uint32_t *)DUMP_BASE;
    buf[0] = SENTINEL;
    buf[SDR_SAMPLES - 1] = SENTINEL;

    uint32_t ctrl = CTRL_ENABLE | SDR_SAMPLES;
    if (rate_msps == 40) ctrl |= CTRL_40M;
    if (rate_msps == 16) ctrl |= CTRL_16M;

    uint32_t owner = REG_READ(REG_DUMP_OWNER);
    int64_t start = esp_timer_get_time();
    portENTER_CRITICAL(&s_mux);
    REG_WRITE(REG_DUMP_CTRL, 0);
    REG_WRITE(REG_DUMP_LANES, LANES_IQ);
    REG_WRITE(REG_DUMP_OWNER, (owner & ~15u) | OWNER_DUMP);
    REG_WRITE(REG_DUMP_CTRL, ctrl);
    REG_WRITE(REG_DUMP_CTRL, ctrl | CTRL_TRIGGER);
    REG_WRITE(REG_DUMP_CTRL, ctrl);
    portEXIT_CRITICAL(&s_mux);

    bool done;
    do {
        done = REG_READ(REG_DUMP_CTRL) & CTRL_DONE;
    } while (!done && esp_timer_get_time() - start < DUMP_TIMEOUT_US);

    REG_WRITE(REG_DUMP_CTRL, 0);
    REG_WRITE(REG_DUMP_OWNER, owner);
    return done && buf[0] != SENTINEL && buf[SDR_SAMPLES - 1] != SENTINEL;
}

const uint32_t *sdr_radio_samples(void)
{
    return (const uint32_t *)DUMP_BASE;
}
