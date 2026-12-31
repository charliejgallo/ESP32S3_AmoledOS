set(srcs "aos_sdr.c")
if(CONFIG_AOS_SDR)
    list(APPEND srcs "sdr_radio_s3.c" "sdr_fft.c" "sdr_bank.c")
endif()

idf_component_register(
    SRCS ${srcs}
    INCLUDE_DIRS "include"
    PRIV_REQUIRES aos_hal esp_wifi esp_pm esp_timer heap soc
)

if(CONFIG_AOS_SDR)
    target_linker_script(${COMPONENT_LIB} INTERFACE "sdr_guard.ld")
endif()
