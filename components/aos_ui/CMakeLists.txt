# ESP-IDF evalua este archivo tambien con 'cmake -P' (modo script) para juntar
# las dependencias entre componentes, y ahi CONFIGURE_DEPENDS esta prohibido.
# En la pasada de verdad si lo usamos, para que un archivo nuevo entre al build
# sin tener que reconfigurar a mano.
if(CMAKE_SCRIPT_MODE_FILE)
    file(GLOB UI_SRCS ${CMAKE_CURRENT_SOURCE_DIR}/*.c)
else()
    file(GLOB UI_SRCS CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.c)
endif()

# The embedded languages are kept as text and compiled compressed.
list(FILTER UI_SRCS EXCLUDE REGEX "aos_lang_embedded\\.c$")

idf_component_register(
    SRCS ${UI_SRCS}
    INCLUDE_DIRS "include"
    REQUIRES aos_hal aos_fonts lvgl
)

set(LANG_SRC  ${CMAKE_CURRENT_SOURCE_DIR}/aos_lang_embedded.c)
set(LANG_PACK ${CMAKE_CURRENT_SOURCE_DIR}/../../tools/pack_lang.py)
set(LANG_OUT  ${CMAKE_CURRENT_BINARY_DIR}/aos_lang_packed.c)
add_custom_command(OUTPUT ${LANG_OUT}
    COMMAND ${PYTHON} ${LANG_PACK} ${LANG_SRC} ${LANG_OUT}
    DEPENDS ${LANG_SRC} ${LANG_PACK} VERBATIM)
target_sources(${COMPONENT_LIB} PRIVATE ${LANG_OUT})
target_include_directories(${COMPONENT_LIB} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
