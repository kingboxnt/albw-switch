# The Legend of Zelda: A Link Between Worlds — Nintendo Switch Port (Thin Per-Game Repo)
#
# Generic 3DS HLE, PICA200/deko3d/Vulkan/GL rendering, audio, plugin loader,
# and updater live in `deps/starboard-ctr`. ARM32 -> AArch64 AOT compilation
# and setup tooling live in `deps/starboard-recomp`.

cmake_minimum_required(VERSION 3.26.0 FATAL_ERROR)

project(AlbwSwitch VERSION 0.2.1 LANGUAGES C CXX)

if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/deps/starboard-ctr/CMakeLists.txt")
    message(FATAL_ERROR
        "deps/starboard-ctr is missing. Initialise submodules first:\n"
        "  git submodule update --init --recursive")
endif()

# Auto-stamp `<VERSION>-dev.<5sha>` (<= 15 chars for Switch NACP, valid SemVer)
# unless a release build explicitly passes -DSM3DL_SWITCH_NRO_VERSION=<ver>.
include("${CMAKE_CURRENT_SOURCE_DIR}/deps/starboard-ctr/CMake/StarboardSwitchVersion.cmake")

# Pin title identity & Switch metadata before loading Starboard CTR.
set(STARBOARD_TITLE_NAME "A Link Between Worlds" CACHE STRING "" FORCE)
set(STARBOARD_TITLE_SLUG "albw" CACHE STRING "" FORCE)
set(STARBOARD_SWITCH_ROOT_DIR "sdmc:/switch/albw" CACHE STRING "" FORCE)
set(STARBOARD_SWITCH_NRO_AUTHOR "Starboard" CACHE STRING "" FORCE)
set(STARBOARD_SWITCH_NRO_ICON "${CMAKE_CURRENT_SOURCE_DIR}/res/switch/icon.jpg" CACHE FILEPATH "")
set(STARBOARD_SWITCH_UPDATE_MANIFEST_URL
    "https://github.com/starboard-nx/albw-switch/releases/latest/download/albw-switch-release.json"
    CACHE STRING "")
set(STARBOARD_RECOMP_DIR "${CMAKE_CURRENT_SOURCE_DIR}/deps/starboard-recomp" CACHE PATH "")

if(CMAKE_SYSTEM_NAME STREQUAL "NintendoSwitch")
    option(SM3DL_DIRECT_AOT_PLUGIN "Build dump-free NRO that loads albw_title_aot.so from SD" ON)
    option(SM3DL_ENABLE_SWITCH_UPDATER "Enable opt-in Settings -> Update game" ON)
endif()

add_subdirectory(deps/starboard-ctr "${CMAKE_BINARY_DIR}/starboard-ctr")

starboard_ctr_add_title_sources(
    SOURCES
        "${CMAKE_CURRENT_SOURCE_DIR}/src/albw_hooks_runtime.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/albw_native_menu_draw.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/albw_overworld_lod.cpp"
    INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/src"
    HOOKS_HEADER "albw_title_hooks.h"
    HOOKS_REGISTER "StarboardTitle::RegisterTitleHooks"
)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "NintendoSwitch")
    add_executable(albw_hooks_tests EXCLUDE_FROM_ALL
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/albw_hooks_tests.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/albw_hooks_runtime.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/albw_native_menu_draw.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/albw_overworld_lod.cpp")
    target_include_directories(albw_hooks_tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${CMAKE_CURRENT_SOURCE_DIR}/deps/starboard-ctr/tools/sm3dl/native_game_runtime")
    target_compile_features(albw_hooks_tests PRIVATE cxx_std_20)
    add_test(NAME albw_hooks_tests COMMAND albw_hooks_tests)

    add_executable(albw_cosmetics_tests EXCLUDE_FROM_ALL
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/albw_cosmetics_tests.cpp")
    target_include_directories(albw_cosmetics_tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${CMAKE_CURRENT_SOURCE_DIR}/deps/starboard-ctr/tools/sm3dl/native_game_runtime")
    target_compile_features(albw_cosmetics_tests PRIVATE cxx_std_20)
    add_test(NAME albw_cosmetics_tests COMMAND albw_cosmetics_tests)
endif()
