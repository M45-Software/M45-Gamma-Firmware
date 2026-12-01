cmake_minimum_required(VERSION 3.16.0)

# Components are supplied by ESP-IDF or this repository. Avoid registry/cache
# writes into the SDK installation, which is read-only in non-root Docker runs.
# The environment setting is also inherited by the bootloader sub-build.
set(ENV{IDF_COMPONENT_MANAGER} 0)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)

execute_process(
    COMMAND git describe --tags --always --dirty
    WORKING_DIRECTORY ${CMAKE_CURRENT_LIST_DIR}
    OUTPUT_VARIABLE M45_RELEASE_VERSION
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
)
if(DEFINED ENV{M45_RELEASE_VERSION} AND NOT "$ENV{M45_RELEASE_VERSION}" STREQUAL "")
    set(M45_RELEASE_VERSION "$ENV{M45_RELEASE_VERSION}")
endif()
if(NOT M45_RELEASE_VERSION)
    set(M45_RELEASE_VERSION "dev")
endif()
set(PROJECT_VER "cfg1-${M45_RELEASE_VERSION}")

set(M45_BOARD_VERSION "602" CACHE STRING "Bitaxe board version")
set(M45_BUILDABLE_BOARDS 0.11 2.2 102 201 202 203 204 205 207 302 303 400 401 402 403 600 601 602 603 650 701 702 801 1201 1300)
if(NOT M45_BOARD_VERSION IN_LIST M45_BUILDABLE_BOARDS)
    message(FATAL_ERROR "No M45 hardware backend for board '${M45_BOARD_VERSION}'")
endif()
set(M45_COLOR_BOARDS 1201 1300)
if(M45_BOARD_VERSION IN_LIST M45_COLOR_BOARDS)
    if(NOT SDKCONFIG_DEFAULTS)
        if(DEFINED ENV{SDKCONFIG_DEFAULTS} AND NOT "$ENV{SDKCONFIG_DEFAULTS}" STREQUAL "")
            set(SDKCONFIG_DEFAULTS "$ENV{SDKCONFIG_DEFAULTS}")
        else()
            set(SDKCONFIG_DEFAULTS "sdkconfig.defaults")
        endif()
    endif()
    list(APPEND SDKCONFIG_DEFAULTS "sdkconfig.defaults.color")
endif()
if(M45_BOARD_VERSION STREQUAL "602")
    # Keep the project identity expected by existing Gamma 602 installations.
    project(M45-Gamma-602)
else()
    project(M45-Board-${M45_BOARD_VERSION})
endif()
if(M45_BOARD_VERSION IN_LIST M45_COLOR_BOARDS AND CONFIG_ESP_CONSOLE_UART)
    message(FATAL_ERROR "Bitaxe Color uses GPIO43/GPIO44 for I2C. Select USB Serial/JTAG in the SDK configuration or start a fresh board-specific sdkconfig.")
endif()
