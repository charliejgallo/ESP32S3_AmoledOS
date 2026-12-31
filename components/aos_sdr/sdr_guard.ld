/* The radio writes over 0x3FCD0000..0x3FCE0000 (0x403C0000 seen as code
 * memory): nothing placed at link time may live there. */
ASSERT(_iram_end <= 0x403c0000, "aos_sdr: IRAM code overlaps the radio's sample bank")
ASSERT(_data_end <= 0x3fcd0000, "aos_sdr: .data overlaps the radio's sample bank")
ASSERT(_bss_end <= 0x3fcd0000, "aos_sdr: .bss overlaps the radio's sample bank")
