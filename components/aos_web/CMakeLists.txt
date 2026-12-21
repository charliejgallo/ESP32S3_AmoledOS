idf_component_register(
    SRCS "aos_web.c" "aos_web_access.c" "aos_log.c" "aos_mem.c" "aos_jpegbench.c" "aos_h264bench.c" "aos_player_api.c" "aos_radio_api.c" "aos_ble_api.c" "aos_store.c"
    INCLUDE_DIRS "include"
    REQUIRES aos_hal aos_ui mbedtls aos_apps aos_dynapp aos_usb aos_board spi_flash esp_mm esp_http_server espcoredump esp_partition app_update esp_app_format espressif__esp_new_jpeg espressif__esp_h264
)

# The portal's pages, gzipped when the firmware is built (tools/gz.py): 331 KB
# become 114, and that is what travels to the browser too. Each gives
# _binary_<name>_gz_start/_end; the sources here stay as they are written.
# The pages of the card's apps (clima, radio, mapas...) are not here: each
# lives in its app, apps/<app>/web/<app>.html, and is served from the card.
set(GZ ${CMAKE_CURRENT_SOURCE_DIR}/../../tools/gz.py)
foreach(PAGE portal.html wifi.html red.html ap.html pato.html usb.html iconos.html
             inicio.html ajustes.html pantalla.html registro.html alarmas.html
             aos.css aos.js menu.html aic.js glifos.js tienda.html)
    set(PAGE_SRC ${CMAKE_CURRENT_SOURCE_DIR}/${PAGE})
    set(PAGE_GZ  ${CMAKE_CURRENT_BINARY_DIR}/${PAGE}.gz)
    add_custom_command(OUTPUT ${PAGE_GZ}
        COMMAND ${PYTHON} ${GZ} ${PAGE_SRC} ${PAGE_GZ}
        DEPENDS ${PAGE_SRC} ${GZ} VERBATIM)
    list(APPEND PAGES_GZ ${PAGE_GZ})
    target_add_binary_data(${COMPONENT_LIB} ${PAGE_GZ} BINARY)
endforeach()
add_custom_target(aos_web_pages DEPENDS ${PAGES_GZ})
add_dependencies(${COMPONENT_LIB} aos_web_pages)
