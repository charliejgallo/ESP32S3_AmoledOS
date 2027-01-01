# The radio as an instrument: spectrum and listening

Three small additions to the OS that let an app look at the air, all used by
`apps/sdr`. The first two only receive; the third asks the local network the
usual mDNS questions.

| Addition | Where | Cost when unused |
|---|---|---|
| Spectrum of the 2.4 GHz band (`aos_sdr.h`) | `components/aos_sdr` | some flash; its 64 KB of RAM only while it is open |
| Listening to Wi-Fi (`aos_hal_wifi_sniff_*`) | `components/aos_hal/aos_sniff.c` | some flash |
| Browsing mDNS services (`aos_hal_lan_browse_*`) | `components/aos_hal/aos_lan.c` | some flash |

## The 64 KB it needs

The radio writes its samples at an address of its own, `0x3FCD0000`, 64 KB of
internal RAM. Set aside for good they would be missed: a game like Mila Kart
leaves 71 KB free with all of it. So the bank is part of the heap like the
rest, and the spectrum takes it when it opens and gives it back when it closes
(`components/aos_sdr/sdr_bank.c`).

For that it has to be found empty, and what is made at boot and stays (tasks'
stacks, drivers) would land in it. `app_main()` holds the bank from its first
line until the portal is up, so all that goes elsewhere, and then lets it go.
Apps may use it meanwhile. If somebody is in it when the spectrum opens, it is
asked for again for 3 seconds, with the network and Bluetooth down, and then
the app says there is no memory.

`CONFIG_AOS_SDR=n` leaves the receiver out of a build. The `aos_hal_sdr_*`
functions still exist and answer "unsupported", so the symbol table and the
apps are the same either way.

## How the capture works

The ESP32-S3 can copy what its receiver's ADC sees into the SRAM bank at
`0x3FCD0000`: 16380 complex samples of 10+10 bits, at 80, 40 or 16 MS/s. The
registers and PHY calls are not documented by Espressif; how they are used was
learned from [ESP-SDR by ESPARGOS](https://github.com/ESPARGOS/esp-sdr), which
is GPL. `sdr_radio_s3.c` is an independent implementation under this project's
licence, with no code taken from it.

Measured on the Waveshare 1.8" board with ESP-IDF 5.5.7:

- A burst takes 207 µs at 80 MS/s, 411 µs at 40 and 1026 µs at 16. Bursts are
  milliseconds apart: most of the air is never seen.
- At 40 and 16 MS/s the radio keeps one sample of every 2 or 5 and filters
  nothing before: with the filter open, signals outside that width fold into
  it. In quiet pieces of the band that put the median of the max hold 11 to 26
  dB too high. The app always receives at 80 and draws the middle: about 3 dB
  or less from the whole view. What that costs at 16 MHz: bins of 78 kHz
  instead of 31 (with the default FFT), and less of each burst analysed (102
  µs instead of 256), so a short packet is missed more often.
- The analog filter register takes 0 (the whole 80 MHz) to 63 (about ±6 MHz);
  the driver's own value passes about ±11 MHz.
- The spectrum of the samples is mirrored: baseband +f is LO − f.
- `set_rf_freq_offset()` tunes off the Wi-Fi channels. LTE band 7 (2.63–2.67
  GHz) stayed put across retunes; the limits of 2200–2700 MHz are accepted,
  not verified at the ends.
- `rom_rx_gain_force()` sets the gain; the samples carry the value back.
- After tuning by hand the Wi-Fi driver still believes it is on its channel:
  the stack is restarted before the network is used again.
- A few steady spurs show as thin lines (for one, near 2448 MHz).
- No `--wrap` hooks, no RF test library, no `CONFIG_ESP_PHY_ENABLE_CERT_TEST`.

It leans on private PHY functions, so a new ESP-IDF has to be checked on the
board before it is trusted: outside 5.5 `sdr_radio_s3.c` refuses to compile.
It cannot be combined with TRAX (`CONFIG_ESP32S3_TRAX`), whose trace memory is
the same bank.

The FFT is the component's own (`sdr_fft.c`), tested on a computer with
`components/aos_sdr/test/run.sh`; no library is added to the firmware.

## Who owns the radio

`aos_wifi_radio_borrow()` / `return()` (`aos_wifi_internal.h`) lend the whole
radio to one borrower: the station leaves its access point, the hotspot goes
quiet, power save is off, the reconnect loop is held. Returning restarts the
driver and puts everything back.

- Everybody else who needs the radio to stay put (a scan, the link between two
  watches, a hotspot being raised, an FTM measurement, a firmware update) is
  counted with `aos_wifi_radio_use()` / `unuse()`. The radio is lent only with
  the count at zero and no internet radio playing; while it is lent, `use()`
  is refused. Both sides change under one spinlock.
- The Wi-Fi and Bluetooth switches, and taking the hotspot down, only leave a
  note while it is lent. The return applies the notes before it lets go.
- The SDR also asks for Bluetooth to be stopped for the session; if NimBLE
  cannot stop (a connection that does not close), the radio is not lent. The
  sniffer lives with Bluetooth on.

While the radio is lent the watch is off Wi-Fi: no portal over the air, no
streaming.

Known limit, not new: the BLE scan ring (`aos_hal_ble_scan_read`) has no
owner, so an app and the portal's BLE page reading at once share the reports.

## Stations

`aos_hal_wifi_sniff_start_clients()` also takes data frames, to say who is on
which network. The callback reads the 24 byte header and the length, never what
the frame carries: the station, its BSSID, the signal of the station's own
frames and a count of bytes. Nothing is stored beyond the scan.

It costs about 5 KB of internal RAM while it runs. A data frame took about 15
µs of the Wi-Fi task, measured with some 7 of them a second; a crowded channel
has not been measured.

What it cannot say:

- Only channels 1 to 13 of 2.4 GHz, one at a time. The S3 is an 802.11b/g/n
  radio with one stream: what is sent with two streams or as Wi-Fi 6
  (802.11ax) is not decoded.
- Where a beacon says its network is 40 MHz wide, the driver is asked to
  listen that wide; the log of each scan says how many frames came that way.
  Two such networks on one channel with their other halves on opposite sides:
  the louder one is followed, and of the other only what it sends 20 MHz wide
  is heard.
- A station that sleeps or says nothing while its channel is listened to is
  not seen. Being listed means it transmitted; not being listed proves nothing.
- The network is the one it was last heard sending to.
- The byte counts are of the frames heard, with headers and retries: a sample,
  not the station's traffic.
- The network's name comes from the access point's beacon, by BSSID. A hidden
  network stays without one.

## For apps

See `aos_sdr.h` and the block "Listening to the Wi-Fi around" in `aos_hal.h`.
Close or stop in `destroy()`, and also when the screen is switched off with the
power button: the runtime does not call `hide` for that.
