/*
 * AmoledOS - The 64 KB of internal RAM the radio writes its samples in.
 *
 * The address is the chip's, so the bank cannot be asked for like any other
 * memory. It is not set aside either: it belongs to everybody, and the
 * spectrum takes it while it is open. For that it has to be found free, and
 * what stays for good (tasks' stacks, drivers) must not land there. So the
 * boot holds it while those are made, and then lets it go.
 *
 * For main.c and this component; without CONFIG_AOS_SDR both do nothing.
 */
#pragma once

void aos_sdr_bank_boot_hold(void);      /* first thing in app_main() */
void aos_sdr_bank_boot_release(void);   /* once all has started; again is harmless */
