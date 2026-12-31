idf_component_register(
    SRCS "aos_dynapp.c" "aos_symbols.c"
    INCLUDE_DIRS "include"
    REQUIRES aos_ui aos_hal aos_sdr espressif__elf_loader espressif__esp_new_jpeg
    PRIV_REQUIRES esp_app_format spiffs
)

# Interceptamos esp_elf_malloc() para mandar los datos del cargador a PSRAM y
# dejar la RAM interna ejecutable entera para el .text de las apps.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_elf_malloc" INTERFACE "-Wl,--wrap=esp_elf_free")
