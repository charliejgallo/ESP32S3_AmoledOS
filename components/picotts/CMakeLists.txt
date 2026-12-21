# PicoTTS (SVOX Pico, Apache-2.0) with DiUS's resource loader from memory
# (esp-picotts, Apache-2.0): AMOLEDOS.md here. The voices are not here: they are
# read from the card (components/aos_hal/aos_tts.c).
set(PICO_SRCS
  picopr.c picosa.c picokpr.c picodata.c picokfst.c picodbg.c picokdt.c picoctrl.c
  picoktab.c picoacph.c picokdbg.c picoos.c picospho.c picotok.c picosig.c picocep.c
  picofftsg.c picotrns.c picosig2.c picoextapi.c picopal.c picokpdf.c picobase.c
  picopam.c picowa.c picoklex.c picoapi.c picoknow.c)
list(TRANSFORM PICO_SRCS PREPEND "pico/lib/")

idf_component_register(
  SRCS "esp_picorsrc.c" "pico_port.c" ${PICO_SRCS}
  INCLUDE_DIRS "." "pico/lib")

set_source_files_properties(${PICO_SRCS} "esp_picorsrc.c"
  PROPERTIES COMPILE_FLAGS
  "-w")    # SVOX's code as it is: its warnings are not ours to fix
set_source_files_properties("pico/lib/picoos.c"
  PROPERTIES COMPILE_OPTIONS "-Dpicoos_quick_exp=picoos_quick_nope")
