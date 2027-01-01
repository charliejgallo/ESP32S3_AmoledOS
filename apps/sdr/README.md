# SDR: a receive only radio scanner

A spectrum with a waterfall, and a finder of what is around. Inspired by what
[ESPsoup](https://github.com/pit711/ESPsoup) does with an ESP32-C5 and a
phone; no code of it is used.

## Spectrum

How it works: [docs/SDR.md](../../docs/SDR.md).
While it runs the watch is off Wi-Fi and Bluetooth; pause (the button on the
left) gives them back. The frequency at the top opens tuning, the gear
the settings; both close with their back button, BOOT or a swipe.

- **Tuning:** presets (wide view, Wi-Fi 1/6/11, BLE 37/38/39, Zigbee), ±1 and
  ±10 MHz, or any frequency from 2200 to 2700 MHz on the keypad.
- **Settings:** width (80/40/16 MHz), AGC or manual gain, filter, FFT size
  (the two narrow widths always use the finest), averaging, waterfall of peaks or average, max hold, dB range, palette,
  channel marks, and at the end a button that puts everything back to its
  defaults, the frequency too.
- A tap on the curve or the waterfall puts a marker.

Levels are relative (dBFS), not dBm.

## Scan

Chips choose what to look for: **BLE**, **Trackers**, **Wi-Fi**, **Home**.
The radios take turns, as the chips need them: Bluetooth for 8 s (if it is on),
the Wi-Fi channels the country allows for 7 s and, one round in four and with
the watch on a network, the local network over mDNS. During the Wi-Fi turn the
watch leaves its network and rejoins after.

| Found | By |
|---|---|
| Phones, computers, audio, sensors, beacons | BLE advertisements (`apps/ble`'s decoder) |
| AirTag / Find My, SmartTag, Tile, Chipolo, Google Find My | BLE, with "away from its owner" where the advert says so |
| Access points, stations asking around | Wi-Fi beacons and probe requests |
| Stations on a network: which one, how much | Wi-Fi data frames, headers only |
| Smart home | Matter, HomeKit, Mesh, Tuya, sensor formats over BLE; mDNS services; network name and ESP-NOW as hints only |

The list runs from the strongest to the weakest, then those gone quiet, then
what only the local network knows. The number is a smoothed level and a row
moves when it changes by 3 dB, never while the list is being touched.

What a thing is comes from what it transmits, and anybody can transmit
anything: take a label as what it says it is.

A client's row says the end of its address, what it was heard to send and its
network. It appears only once it transmits on the channel while the watch is
there; only 2.4 GHz is heard, and not every fast frame, so an empty list does
not prove nothing is there ([docs/SDR.md](../../docs/SDR.md#stations)).

A card shows the details; **Find** follows one device's signal, hot or cold,
with an optional beep. A tracker listed here is not a warning that it follows
you: the search only runs while the app is open.

Zigbee and Thread cannot be found: the S3 has no 802.15.4 radio. Their
channels are marked on the spectrum.

## Build, test, install

    ./tools/build_apps.sh sdr
    ./tools/install_apps.sh <watch-ip> sdr
    apps/sdr/test/run.sh                    # the classifier, on the computer

The English catalog is `sim/sim_fs/lang/en/aos.sdr.lang`; on the watch it goes
in `/lang/en/`. `tools/gen_labels.py` rebuilds the list of strings taken from
`apps/ble`'s decoder.
