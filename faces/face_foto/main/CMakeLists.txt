idf_component_register(
    SRCS "face_foto.c"
    INCLUDE_DIRS "." "../../common"
    REQUIRES lvgl espressif__esp_new_jpeg
)
