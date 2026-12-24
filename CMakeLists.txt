cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# Va ANTES de project(): despues, las flags de los componentes ya estan puestas.
include(${CMAKE_CURRENT_LIST_DIR}/components/aos_fonts/aos_fonts.cmake)

# The ELF goes out with every release (amoledos.elf.xz, since v0.14.0), and
# its debug information carried the build machine's paths: the user's home
# and folders, ~10,000 times. They are written relative instead: the project
# as ".", the IDF as "/IDF" (what CONFIG_COMPILER_HIDE_PATHS_MACROS already
# does for __FILE__), and anything else under the home as "~" (the
# toolchain's own headers). gdb and tools/coredump.sh need the symbols, not
# where the sources were. CONFIG_APP_REPRODUCIBLE_BUILD would do it too, and
# would also take the build date out of the firmware's description.
idf_build_set_property(COMPILE_OPTIONS "-fdebug-prefix-map=${CMAKE_CURRENT_LIST_DIR}=." APPEND)
idf_build_set_property(COMPILE_OPTIONS "-fdebug-prefix-map=$ENV{IDF_PATH}=/IDF" APPEND)
idf_build_set_property(COMPILE_OPTIONS "-fdebug-prefix-map=$ENV{HOME}=~" APPEND)

# La version del firmware sale de 'git describe --tags', pero NO se fija aca:
# lo hace el propio IDF, que la calcula en cada build y la mete en el descriptor
# de la app. aos_hal_firmware_version() la lee de ahi.
#
# Fijarla con PROJECT_VER parecia mas explicito y es peor: CMake la evaluaria en
# el configure y no en el build, asi que un commit o un tag posterior dejarian la
# version vieja pegada hasta el siguiente reconfigure. Se probo y pasa
# exactamente eso.

project(amoledos)

# RAM audit: building the IDF components that own IRAM code with -Os was
# measured at -4.5 K of IRAM in all (docs/RAM-AUDIT.md, section 7); not
# worth a bisection of its own, so it is not applied.

# Built for size: code that waits for a finger, the network or a radio, never
# for the next frame. What draws (LVGL's core and its 565/8888 blending), the
# HAL, the codecs and lwip keep -O2. The option goes after the global one, so
# it wins.
foreach(comp aos_apps aos_ui aos_web aos_ble aos_usb bt wpa_supplicant
             espressif__mdns esp_http_client esp_http_server http_parser)
    idf_component_get_property(lib ${comp} COMPONENT_LIB)
    get_target_property(kind ${lib} TYPE)
    if(NOT kind STREQUAL "INTERFACE_LIBRARY")
        # With -Os GCC no longer sees the lengths it needs to accept our
        # bounded snprintf()s, and calls them possibly truncated.
        target_compile_options(${lib} PRIVATE -Os -Wno-format-truncation)
    endif()
endforeach()
idf_component_get_property(lvgl_lib lvgl__lvgl COMPONENT_LIB)
idf_component_get_property(lvgl_dir lvgl__lvgl COMPONENT_DIR)
file(GLOB_RECURSE LVGL_SMALL
    ${lvgl_dir}/src/widgets/*.c ${lvgl_dir}/src/themes/*.c
    ${lvgl_dir}/src/layouts/*.c ${lvgl_dir}/src/others/*.c
    ${lvgl_dir}/src/libs/qrcode/*.c
    ${lvgl_dir}/src/draw/sw/blend/lv_draw_sw_blend_to_al88.c
    ${lvgl_dir}/src/draw/sw/blend/lv_draw_sw_blend_to_i1.c
    ${lvgl_dir}/src/draw/sw/blend/lv_draw_sw_blend_to_l8.c)
set_source_files_properties(${LVGL_SMALL} TARGET_DIRECTORY ${lvgl_lib}
    PROPERTIES COMPILE_OPTIONS "-Os")

# Genera la tabla de simbolos que ven las apps dinamicas y habilita
# 'idf.py so' para compilar los .so de las apps.
include(elf_loader OPTIONAL)
