idf_component_register(
    SRCS "aos_hal_esp32.c" "aos_audio.c" "aos_lvmem.c" "aos_http.c" "aos_scan.c" "aos_notif.c" "aos_steps.c" "aos_device_name.c" "aos_link.c" "aos_link_esp32.c" "aos_stats.c" "aos_soc.c" "aos_tcp.c" "aos_h264.c" "aos_h264_hot.c" "aos_radio.c" "aos_aac_esp.c" "aos_fetch.c" "aos_update.c" "aos_nets.c" "aos_alarm_snd.c" "aos_prefs_kv.c" "aos_kvfile.c" "aos_app_prefs.c" "aos_tts.c" "aos_spiffs_gc.c" "aos_panic.c" "aos_sniff.c" "aos_lan.c"
    INCLUDE_DIRS "include"
    REQUIRES aos_ble aos_board lvgl esp_wifi esp_netif nvs_flash esp_timer espressif__mdns lwip esp_mm
             waveshare__esp32_s3_touch_amoled_1_8 espressif__esp_lcd_touch
             espressif__esp_lvgl_port
    # mbedtls es de aos_http.c: el bundle de certificados y el handshake.
    PRIV_REQUIRES fatfs spiffs bootloader_support esp_driver_gpio esp_driver_i2c esp_driver_i2s esp_lcd mbedtls app_update esp_mm
                  esp_driver_tsens espressif__esp_h264 espressif__esp_audio_codec picotts
)

# El reloj del QSPI del panel lo fija un macro del BSP, que es un componente
# gestionado. Se intercepta la creacion del panel para subirlo (ver
# __wrap_esp_lcd_new_panel_io_spi en aos_hal_esp32.c).
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_lcd_new_panel_io_spi" "-Wl,--wrap=i2s_new_channel")

# The downloaded mDNS component does not say that there is no IPv6: added on
# the way out (aos_mdns_nsec.h).
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=mdns_priv_if_write")

# A panic of the task watchdog, with the interrupts held (aos_panic.c).
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=xt_unhandled_exception"
                      "-u __wrap_xt_unhandled_exception")

# Making room in the internal flash by the blocks that give it (aos_spiffs_gc.c).
# It uses SPIFFS's own insides, whose headers the IDF keeps to itself.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=SPIFFS_gc" "-Wl,--wrap=spiffs_gc_check"
                      "-u __wrap_SPIFFS_gc")
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    idf_component_get_property(SPIFFS_DIR spiffs COMPONENT_DIR)
    set_source_files_properties(aos_spiffs_gc.c PROPERTIES INCLUDE_DIRECTORIES "${SPIFFS_DIR}/spiffs/src"
                                COMPILE_FLAGS -Wno-tautological-compare)
endif()

# The H.264 decoder's fast part, loaded in internal RAM only while a decoder
# is open (aos_h264_hot.c). The entries are what the rest of tinyh264 calls of
# it; the script checks them against the library and says which they are.
set(H264_ENTRIES
    h264bsdDecodeExpGolombMapped h264bsdDecodeExpGolombSigned h264bsdDecodeExpGolombTruncated
    h264bsdDecodeExpGolombUnsigned h264bsdDecodeResidualBlockCavlc h264bsdFlushBits h264bsdGetBits
    h264bsdIntraPrediction h264bsdIsByteAligned h264bsdPredictSamples h264bsdProcessBlock
    h264bsdProcessChromaDc h264bsdProcessLumaDc h264bsdShowBits32)
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    if(CONFIG_ESP_H264_DECODER_IRAM)
        message(FATAL_ERROR "CONFIG_ESP_H264_DECODER_IRAM=y puts the decoder in internal RAM "
                            "for good; sdkconfig.defaults turns it off (aos_h264_hot.c)")
    endif()
    idf_component_get_property(H264_DIR espressif__esp_h264 COMPONENT_DIR)
    set(H264_LIB ${H264_DIR}/sw/libs/${IDF_TARGET}/libtinyh264.a)
    set(H264_GEN ${CMAKE_CURRENT_SOURCE_DIR}/../../tools/gen_h264_hot.py)
    set(H264_OUT ${CMAKE_CURRENT_BINARY_DIR}/aos_h264_hot_image.c ${CMAKE_CURRENT_BINARY_DIR}/aos_h264_hot_jump.S)
    string(REPLACE ";" "," H264_ENTRY_LIST "${H264_ENTRIES}")
    add_custom_command(OUTPUT ${H264_OUT}
        COMMAND ${PYTHON} ${H264_GEN} --lib ${H264_LIB} --prefix ${_CMAKE_TOOLCHAIN_PREFIX}
                --out ${CMAKE_CURRENT_BINARY_DIR} --entries ${H264_ENTRY_LIST}
        DEPENDS ${H264_LIB} ${H264_GEN} VERBATIM)
    target_sources(${COMPONENT_LIB} PRIVATE ${H264_OUT})
    target_include_directories(${COMPONENT_LIB} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    foreach(_fn ${H264_ENTRIES})
        # -u: the jumps have to be in before tinyh264, the last library, asks
        target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=${_fn}" "-u __wrap_${_fn}")
    endforeach()
endif()

# RAM audit switches (docs/RAM-AUDIT.md). All ON by default since the
# candidate build of 2026-09-12; pass -D<name>=0 to idf.py to turn one off.
foreach(_sw AOS_AUDIT_LVGL_PSRAM AOS_AUDIT_LVGL_STACK16)
    if(NOT DEFINED ${_sw})
        set(${_sw} 1)
    endif()
endforeach()
#   AOS_AUDIT_LVGL_PSRAM    LVGL objects, styles and layers go to PSRAM (aos_lvmem.c)
#   AOS_AUDIT_LVGL_STACK16  LVGL task stack 16 KB instead of 20
if(AOS_AUDIT_LVGL_PSRAM)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=lv_malloc_core" "-Wl,--wrap=lv_realloc_core")
endif()
if(AOS_AUDIT_LVGL_STACK16)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE AOS_AUDIT_LVGL_STACK16=1)
endif()

# Test-only, OFF by default and never for a release: the brightness write
# WITHOUT the LVGL lock, the way it was before 2026-09-15, so that
# /api/mem?spin=N reproduces the SPI bus assert on the A side of an A/B
# (docs/POWER.md 5.9). Like the switches above it sticks in the CMake cache:
# build with -DAOS_TEST_UNLOCKED_BRIGHTNESS=0 afterwards.
if(AOS_TEST_UNLOCKED_BRIGHTNESS)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE AOS_TEST_UNLOCKED_BRIGHTNESS=1)
endif()
