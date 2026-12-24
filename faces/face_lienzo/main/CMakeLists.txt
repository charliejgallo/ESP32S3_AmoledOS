idf_component_register(
    SRCS "face_lienzo.c"
    INCLUDE_DIRS "." "../../common"
    REQUIRES lvgl espressif__esp_new_jpeg
)
