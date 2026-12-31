cmake_minimum_required(VERSION 3.16)
project(amoledos_sim C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL2 REQUIRED sdl2)
# The camera viewer's decoders (branch rtsp): H.264 and JPEG through
# libavcodec, behind the same interfaces the board has (sim/sim_codec.c).
#   brew install ffmpeg
pkg_check_modules(AVCODEC REQUIRED libavcodec libavutil libswscale)

# mbedtls para el https:// de aos_http.c. Es la MISMA biblioteca que usa la
# placa (el IDF trae 3.6.7, Homebrew 3.4.1) y por eso el cliente sigue siendo
# uno solo: lo unico que cambia entre plataformas es de donde sale el almacen
# de CAs, y eso son cinco lineas adentro de trust_attach().
#   brew install mbedtls
find_path(MBEDTLS_INCLUDE_DIR mbedtls/ssl.h
          HINTS /opt/homebrew/opt/mbedtls/include /usr/local/opt/mbedtls/include)
find_library(MBEDTLS_LIB     mbedtls     HINTS /opt/homebrew/opt/mbedtls/lib /usr/local/opt/mbedtls/lib)
find_library(MBEDX509_LIB    mbedx509    HINTS /opt/homebrew/opt/mbedtls/lib /usr/local/opt/mbedtls/lib)
find_library(MBEDCRYPTO_LIB  mbedcrypto  HINTS /opt/homebrew/opt/mbedtls/lib /usr/local/opt/mbedtls/lib)
if(NOT MBEDTLS_INCLUDE_DIR OR NOT MBEDTLS_LIB)
    message(FATAL_ERROR "falta mbedtls: brew install mbedtls")
endif()

# LVGL toma la configuracion de ../sim/lv_conf.h (ruta relativa a lvgl/src)
# LVGL incluye <SDL2/SDL.h>, asi que necesita el directorio padre del include
foreach(dir ${SDL2_INCLUDE_DIRS})
    get_filename_component(_parent ${dir} DIRECTORY)
    include_directories(${dir} ${_parent})
endforeach()
link_directories(${SDL2_LIBRARY_DIRS})

# Los ejemplos y demos de LVGL, apagados. Las variables que MANDAN son estas
# dos: os_desktop.cmake las declara con option(... ON) y no mira ninguna
# LV_CONF_BUILD_DISABLE_*, asi que las tres lineas que habia antes no apagaban
# nada y el simulador venia compilando demos y ejemplos en cada build. Se noto
# recien al sacar las Montserrat de LVGL: lv_example_style_21.c las nombra
# directo y fue lo unico que no compilo.
#
# FORCE porque option() no pisa una entrada de cache que ya exista.
set(CONFIG_LV_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_BUILD_DEMOS    OFF CACHE BOOL "" FORCE)
set(LV_CONF_BUILD_DISABLE_THORVG_INTERNAL 1 CACHE INTERNAL "")
add_subdirectory(lvgl)
target_link_libraries(lvgl PUBLIC ${SDL2_LIBRARIES})

file(GLOB AOS_UI_SRC   CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/../components/aos_ui/*.c)
# The embedded languages, compressed as in the firmware (tools/pack_lang.py).
find_package(Python3 REQUIRED COMPONENTS Interpreter)
list(FILTER AOS_UI_SRC EXCLUDE REGEX "aos_lang_embedded\\.c$")
set(LANG_SRC  ${CMAKE_CURRENT_SOURCE_DIR}/../components/aos_ui/aos_lang_embedded.c)
set(LANG_PACK ${CMAKE_CURRENT_SOURCE_DIR}/../tools/pack_lang.py)
set(LANG_OUT  ${CMAKE_CURRENT_BINARY_DIR}/aos_lang_packed.c)
add_custom_command(OUTPUT ${LANG_OUT}
    COMMAND ${Python3_EXECUTABLE} ${LANG_PACK} ${LANG_SRC} ${LANG_OUT}
    DEPENDS ${LANG_SRC} ${LANG_PACK} VERBATIM)
list(APPEND AOS_UI_SRC ${LANG_OUT})
file(GLOB AOS_APPS_SRC CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/../components/aos_apps/*.c)

# Generated font set (tools/gen_fonts.py). Same sources as the board, so the
# simulator renders accented text exactly the way the hardware does.
file(GLOB AOS_FONT_SRC CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/../components/aos_fonts/*.c)

# Las apps dinamicas de apps/ tambien se compilan adentro del simulador, para
# poder disenarlas sin la placa. AOS_SIM_BUILTIN hace que se auto-registren en
# lugar de exportar el simbolo de entrada del .so.
file(GLOB AOS_DYNAPP_SRC CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/../apps/*/main/*.c)
# Each one with its name, as apps/common.cmake does on the board: aos_hal.h
# sends its preferences to sim_fs/data/<app>.prefs (aos_app_prefs.c). The
# watchfaces below get nothing, like on the board: they stay in prefs.txt.
foreach(_src ${AOS_DYNAPP_SRC})
    string(REGEX REPLACE ".*/apps/([^/]+)/main/[^/]+$" "\\1" _app "${_src}")
    set_property(SOURCE ${_src} APPEND PROPERTY COMPILE_DEFINITIONS "AOS_APP_STORE_ID=${_app}")
endforeach()

# And the watchfaces of faces/ (v0.15.0): modules on the board, compiled in
# here, where AOS_FACE_ENTRY registers them at startup.
file(GLOB AOS_FACE_SRC CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/../faces/*/main/*.c)

# El interprete de apps/lua vive un nivel mas abajo que ese glob, que no es
# recursivo. Se compila como biblioteca aparte y no dentro del ejecutable
# porque es codigo de terceros: no le caben nuestras -Wall -Wextra (Lua sale
# con decenas de avisos que no vamos a arreglar) ni nos interesa releerlos en
# cada build. En la placa no hace falta nada de esto: project_so() junta el
# arbol entero con GLOB_RECURSE.
file(GLOB AOS_LUA_SRC CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/../apps/lua/main/lua/*.c)
if(AOS_LUA_SRC)
    add_library(aos_lua STATIC ${AOS_LUA_SRC})
    # PUBLIC: lua_app.c y lua_init.c entran por el glob de arriba, o sea que
    # los compila el ejecutable, y necesitan ver los headers y el LUA_32BITS.
    target_include_directories(aos_lua PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../apps/lua/main/lua)
    target_compile_definitions(aos_lua PUBLIC LUA_32BITS=1)
    target_compile_options(aos_lua PRIVATE -w)
endif()

# MicroPython (apps/python/main/upy, written by apps/python/tools/gen_upy.sh)
# is below the glob too, and builds apart for Lua's reasons. Its float maths
# (lib/libm) is the board's; on the Mac the system's libm does. PUBLIC: the
# app's own files (py_rt.c, mod_aos.c...) come in through the glob above and
# need MicroPython's headers.
file(GLOB_RECURSE AOS_UPY_SRC CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/../apps/python/main/upy/*.c)
list(FILTER AOS_UPY_SRC EXCLUDE REGEX "/lib/libm/")
if(AOS_UPY_SRC)
    add_library(aos_upy STATIC ${AOS_UPY_SRC})
    target_include_directories(aos_upy PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../apps/python/main
        ${CMAKE_CURRENT_SOURCE_DIR}/../apps/python/main/upy)
    target_include_directories(aos_upy PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../components/aos_hal/include)
    target_compile_definitions(aos_upy PRIVATE NDEBUG AOS_SIM)
    # -fno-sanitize=address: the collector reads the whole stack on purpose,
    # dead frames and all, which AddressSanitizer reports as an overflow
    # (gc_get_ptr). The app's own files stay instrumented.
    target_compile_options(aos_upy PRIVATE -w -fno-sanitize=address)
endif()

# Doom's engine (apps/doom/main/doomgeneric, GPL, third-party) and its port
# live below the glob too, and for the same reasons as Lua they build apart:
# Chocolate Doom does not survive our warnings, and the port's files see the
# engine's headers, which reroute malloc and exit (port/dg_compat.h) - that
# must not leak into the rest of the simulator.
file(GLOB AOS_DOOM_SRC CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/../apps/doom/main/doomgeneric/*.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../apps/doom/main/port/*.c)
if(AOS_DOOM_SRC)
    add_library(aos_doom STATIC ${AOS_DOOM_SRC})
    target_include_directories(aos_doom PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/../apps/doom/main/doomgeneric
        ${CMAKE_CURRENT_SOURCE_DIR}/../apps/doom/main/port
        ${CMAKE_CURRENT_SOURCE_DIR}/../components/aos_hal/include)
    target_compile_definitions(aos_doom PRIVATE AOS_SIM)
    target_compile_options(aos_doom PRIVATE -w)
endif()

# The NES's core (apps/nes/main/core: nofrendo, LGPL, third-party, and its
# adapter) builds apart for the same reasons as Doom's, and with
# nes_rename.h forced in: every app shares this one executable, and
# nofrendo's globals (apu_init, mem_reset, ppu_*...) must not meet another
# emulator's. -O2: the CPU and PPU loops are the whole frame.
file(GLOB AOS_NES_SRC CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/../apps/nes/main/core/*.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../apps/nes/main/core/nofrendo/*.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../apps/nes/main/core/nofrendo/nes/*.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../apps/nes/main/core/nofrendo/mappers/*.c)
if(AOS_NES_SRC)
    add_library(aos_nes STATIC ${AOS_NES_SRC})
    set(_aos_nes_core ${CMAKE_CURRENT_SOURCE_DIR}/../apps/nes/main/core)
    target_include_directories(aos_nes PRIVATE
        ${_aos_nes_core} ${_aos_nes_core}/nofrendo ${_aos_nes_core}/nofrendo/nes
        ${CMAKE_CURRENT_SOURCE_DIR}/../components/aos_hal/include)
    target_compile_definitions(aos_nes PRIVATE AOS_SIM)
    target_compile_options(aos_nes PRIVATE -w -O2 -include ${_aos_nes_core}/nes_rename.h)
endif()

# The Game Boy's emulator (apps/gameboy/main/core: gnuboy, GPL, third-party,
# and its adapter) lives below the glob too and builds apart, for Doom's
# reasons, plus one: gnuboy's globals have generic names (GB, cart, cpu...)
# and this executable holds every app. Its objects are linked with -r into
# one, in which only the adapter's gbx_* stay global (as P4OS's Emulador
# does with its cores).
file(GLOB AOS_GAMEBOY_SRC CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/../apps/gameboy/main/core/*.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../apps/gameboy/main/core/gnuboy/*.c)
if(AOS_GAMEBOY_SRC)
    add_library(aos_gameboy_objs OBJECT ${AOS_GAMEBOY_SRC})
    target_compile_definitions(aos_gameboy_objs PRIVATE AOS_SIM)
    # -fno-common: a tentative definition would stay a common symbol, which
    # the -r link cannot make local.
    target_compile_options(aos_gameboy_objs PRIVATE -O2 -fno-common -w)
    set(_gb_one ${CMAKE_CURRENT_BINARY_DIR}/aos_gameboy_one.o)
    if(APPLE)
        add_custom_command(OUTPUT ${_gb_one}
            COMMAND ${CMAKE_C_COMPILER} -r -nostdlib -Wl,-exported_symbol,_gbx_*
                    -o ${_gb_one} $<TARGET_OBJECTS:aos_gameboy_objs>
            DEPENDS aos_gameboy_objs $<TARGET_OBJECTS:aos_gameboy_objs>
            COMMAND_EXPAND_LISTS
            COMMENT "Linking the Game Boy core into one object")
    else()
        add_custom_command(OUTPUT ${_gb_one}
            COMMAND ${CMAKE_LINKER} -r -o ${_gb_one}.all $<TARGET_OBJECTS:aos_gameboy_objs>
            COMMAND ${CMAKE_OBJCOPY} -w --keep-global-symbol=gbx_* ${_gb_one}.all ${_gb_one}
            DEPENDS aos_gameboy_objs $<TARGET_OBJECTS:aos_gameboy_objs>
            COMMAND_EXPAND_LISTS
            COMMENT "Linking the Game Boy core into one object")
    endif()
    set_source_files_properties(${_gb_one} PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
    add_library(aos_gameboy STATIC ${_gb_one})
    set_target_properties(aos_gameboy PROPERTIES LINKER_LANGUAGE C)
endif()

add_executable(amoledos_sim
    main.c
    hal_sim.c
    ble_sim.c
    sdr_sim.c
    sim_codec.c
    sim_aac.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/aos_hal/aos_http.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/aos_hal/aos_tcp.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/aos_hal/aos_radio.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/aos_hal/aos_fetch.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/aos_hal/aos_update.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/aos_hal/aos_alarm_snd.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/aos_hal/aos_kvfile.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/aos_hal/aos_app_prefs.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/aos_hal/aos_notif.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/aos_hal/aos_steps.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/aos_hal/aos_device_name.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/aos_hal/aos_link.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/aos_hal/aos_audio.c
    ${AOS_UI_SRC}
    ${AOS_APPS_SRC}
    ${AOS_FONT_SRC}
    ${AOS_DYNAPP_SRC}
    ${AOS_FACE_SRC}
)

target_include_directories(amoledos_sim PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/aos_hal/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/aos_hal
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/aos_ui/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/aos_ui
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/aos_apps/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/aos_fonts/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../components/aos_sdr/include
    ${SDL2_INCLUDE_DIRS}
    ${MBEDTLS_INCLUDE_DIR}
    ${AVCODEC_INCLUDE_DIRS}
)
# esp_new_jpeg's headers only: sim_codec.c implements them on libavcodec. They
# come with the firmware's managed components (git-ignored), so a clone that
# never configured the firmware builds the simulator without the JPEG half;
# the code checks with __has_include.
set(AOS_ESP_JPEG_INC ${CMAKE_CURRENT_SOURCE_DIR}/../managed_components/espressif__esp_new_jpeg/include)
if(EXISTS ${AOS_ESP_JPEG_INC}/esp_jpeg_dec.h)
    target_include_directories(amoledos_sim PRIVATE ${AOS_ESP_JPEG_INC})
endif()

target_compile_options(amoledos_sim PRIVATE -Wall -Wextra -Wno-unused-parameter)
target_compile_definitions(amoledos_sim PRIVATE AOS_SIM_BUILTIN AOS_SIM)
target_link_libraries(amoledos_sim PRIVATE lvgl ${SDL2_LIBRARIES} m
    $<$<BOOL:${AOS_LUA_SRC}>:aos_lua>
    $<$<BOOL:${AOS_UPY_SRC}>:aos_upy>
    $<$<BOOL:${AOS_DOOM_SRC}>:aos_doom>
    $<$<BOOL:${AOS_NES_SRC}>:aos_nes>
    $<$<BOOL:${AOS_GAMEBOY_SRC}>:aos_gameboy>
    ${MBEDTLS_LIB} ${MBEDX509_LIB} ${MBEDCRYPTO_LIB} ${AVCODEC_LIBRARIES})
target_link_directories(amoledos_sim PRIVATE ${SDL2_LIBRARY_DIRS} ${AVCODEC_LIBRARY_DIRS})
