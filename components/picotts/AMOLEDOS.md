# PicoTTS in AmoledOS

Text to speech for `aos_hal_say()` (`components/aos_hal/aos_tts.c`), the
same copy P4OS carries (`P4OS/components/picotts`, 2026-12-08), brought here
on 2026-12-21 untouched.

- `pico/lib/`: SVOX Pico, the engine Android shipped, as DiUS carries it in
  [esp-picotts](https://github.com/DiUS/esp-picotts) (Apache-2.0, `pico/lib/NOTICE`).
  Untouched; built with its warnings off (`-w`, `CMakeLists.txt`).
- `esp_picorsrc.c/.h`: DiUS's loader of a voice from memory instead of a file
  (Apache-2.0, J Mattsson, DiUS Computing 2024), untouched. The voice is read
  from the card into PSRAM.
- `pico_port.c`: DiUS's `picoos_quick_exp()` (the library's own detects the
  float layout in a way that does not hold everywhere; `picoos.c` is built
  with its own renamed).

The voices (`<lang>_ta.bin`, `<lang>_<speaker>_sg.bin`, Apache-2.0, 0.7 to
1.4 MB each language) are not in git: they go to the card's `/tts`.
