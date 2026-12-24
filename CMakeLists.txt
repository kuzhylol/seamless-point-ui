cmake_minimum_required(VERSION 3.14)
project(seamless-point-ui C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_EXTENSIONS ON)

include(GNUInstallDirs)

option(SP_UI_SYSTEM_LVGL "Use system lvgl via pkg-config (Yocto)" OFF)
option(SP_UI_SDL "Build SDL2 simulator" OFF)

if(SP_UI_SYSTEM_LVGL AND SP_UI_SDL)
    message(FATAL_ERROR "SP_UI_SDL is only supported with the fetched LVGL (SP_UI_SYSTEM_LVGL=OFF)")
endif()

if(SP_UI_SYSTEM_LVGL)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(LVGL REQUIRED IMPORTED_TARGET lvgl)
    set(LVGL_TARGET PkgConfig::LVGL)
else()
    # lvgl uses CMP0077 OLD, so options must be forced into the cache
    set(LV_BUILD_CONF_PATH ${CMAKE_CURRENT_SOURCE_DIR}/lv_conf.h CACHE PATH "" FORCE)
    set(CONFIG_LV_BUILD_DEMOS OFF CACHE BOOL "" FORCE)
    set(CONFIG_LV_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(CONFIG_LV_USE_THORVG_INTERNAL OFF CACHE BOOL "" FORCE)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)

    include(FetchContent)
    FetchContent_Declare(lvgl
        GIT_REPOSITORY https://github.com/lvgl/lvgl.git
        GIT_TAG v9.4.0
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(lvgl)
    set(LVGL_TARGET lvgl)

    if(SP_UI_SDL)
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
        target_compile_definitions(lvgl PUBLIC SP_UI_SDL=1)
        target_link_libraries(lvgl PUBLIC PkgConfig::SDL2)
    endif()
endif()

add_executable(seamless-point-ui src/main.c src/ui.c src/airplay.c src/volume.c src/bt.c src/bt_ui.c src/gesture.c src/home.c src/net.c src/meta.c src/cover.c src/dacp.c src/touch.c src/touch_q.c src/font.c src/memlog.c src/dim.c src/theme.c src/grad.c src/keys.c src/pin.c)
target_compile_options(seamless-point-ui PRIVATE -Wall -Wextra)
# DACP remote control requests run on a short-lived thread
find_package(Threads REQUIRED)
target_link_libraries(seamless-point-ui PRIVATE ${LVGL_TARGET} m Threads::Threads)

# Hardware volume through alsa-lib, optional so the host simulator builds without it
find_package(PkgConfig)
if(PkgConfig_FOUND)
    pkg_check_modules(ALSA IMPORTED_TARGET alsa)
endif()
if(ALSA_FOUND)
    target_compile_definitions(seamless-point-ui PRIVATE SP_UI_ALSA=1)
    target_link_libraries(seamless-point-ui PRIVATE PkgConfig::ALSA)
else()
    message(STATUS "alsa-lib not found, building without hardware volume")
endif()
# Cover art decoding through libavcodec, optional like alsa-lib
if(PkgConfig_FOUND)
    pkg_check_modules(AVCODEC IMPORTED_TARGET libavcodec libavutil)
endif()
if(AVCODEC_FOUND)
    target_compile_definitions(seamless-point-ui PRIVATE SP_UI_AVCODEC=1)
    target_link_libraries(seamless-point-ui PRIVATE PkgConfig::AVCODEC)
else()
    message(STATUS "libavcodec not found, building without cover art")
endif()
# AirPlay 2 track position from the now playing plist, optional like libavcodec
if(PkgConfig_FOUND)
    pkg_check_modules(PLIST IMPORTED_TARGET libplist-2.0)
endif()
if(PLIST_FOUND)
    target_compile_definitions(seamless-point-ui PRIVATE SP_UI_PLIST=1)
    target_link_libraries(seamless-point-ui PRIVATE PkgConfig::PLIST)
else()
    message(STATUS "libplist not found, building without AirPlay 2 track position")
endif()

# Headless host tests: the real ui.c, home.c and dim.c on a dummy display
option(SP_UI_TESTS "Build the headless host tests" OFF)
if(SP_UI_TESTS)
    enable_testing()
    # A failed LVGL assert aborts instead of halting, so a test sees it
    if(NOT SP_UI_SYSTEM_LVGL)
        target_compile_definitions(lvgl PUBLIC SP_UI_TEST_ASSERT=1)
    endif()
    add_executable(sp-ui-test tests/ui_test.c tests/stubs.c src/ui.c src/home.c src/dim.c src/theme.c src/grad.c)
    target_include_directories(sp-ui-test PRIVATE src)
    target_compile_definitions(sp-ui-test PRIVATE SP_LOUD_ON=1)
    target_compile_options(sp-ui-test PRIVATE -Wall -Wextra -Werror)
    target_link_libraries(sp-ui-test PRIVATE ${LVGL_TARGET} m)
    add_test(NAME dim-overlay COMMAND sp-ui-test overlay)
    add_test(NAME dim-backlight COMMAND sp-ui-test backlight)
    add_test(NAME tile-tap COMMAND sp-ui-test tap)
    add_test(NAME bt-connect COMMAND sp-ui-test btconnect)
    # bt_ui.c itself on a faked bt layer, for the list scrolling
    add_executable(sp-ui-bt-test tests/ui_test.c tests/stubs.c src/ui.c src/home.c src/dim.c src/theme.c src/grad.c src/bt_ui.c)
    target_compile_definitions(sp-ui-bt-test PRIVATE SP_TEST_REAL_BT_UI=1 SP_LOUD_ON=1)
    target_include_directories(sp-ui-bt-test PRIVATE src)
    target_compile_options(sp-ui-bt-test PRIVATE -Wall -Wextra -Werror)
    target_link_libraries(sp-ui-bt-test PRIVATE ${LVGL_TARGET} m)
    add_test(NAME screen-bg COMMAND sp-ui-test bg)
    add_test(NAME bt-scroll COMMAND sp-ui-bt-test btscroll)
    add_test(NAME bt-back COMMAND sp-ui-bt-test btback)
    add_test(NAME screen-bg-bt COMMAND sp-ui-bt-test bg)
    # meta.c on real FIFOs fed with shairport-sync items, no LVGL
    add_executable(sp-meta-test tests/meta_test.c src/meta.c)
    target_include_directories(sp-meta-test PRIVATE src)
    target_compile_options(sp-meta-test PRIVATE -Wall -Wextra -Werror)
    add_test(NAME meta COMMAND sp-meta-test)
    # bt.c without LVGL: file parsing, pairing state, keep-awake state and command cleanup
    add_executable(sp-bt-unit-test tests/bt_unit_test.c src/bt.c)
    target_include_directories(sp-bt-unit-test PRIVATE src)
    target_compile_options(sp-bt-unit-test PRIVATE -Wall -Wextra -Werror)
    add_test(NAME bt-unit COMMAND sp-bt-unit-test)
endif()

install(TARGETS seamless-point-ui RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
