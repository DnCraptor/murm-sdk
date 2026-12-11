# frank-sdk example: hello. Build: cmake -B build -DFRANK_BOARD=M2P2 && cmake --build build
cmake_minimum_required(VERSION 3.19)

set(FRANK_BOARD "M2P2" CACHE STRING "Board")
include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/board.cmake)
include(${FRANK_SDK_DIR}/pico_sdk_import.cmake)

project(hello C CXX ASM)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()

# Diagnostic variants are confined to this example. The default is unchanged.
set(FRANK_BOOT_DIAG "baseline" CACHE STRING "RP2040 boot diagnostic variant")
set(_boot_variants baseline no-safe-mode no-ctor no-guard no-clocks no-stall all-off sdk-only)
set_property(CACHE FRANK_BOOT_DIAG PROPERTY STRINGS ${_boot_variants})
if(NOT FRANK_BOOT_DIAG IN_LIST _boot_variants)
    message(FATAL_ERROR "Unknown FRANK_BOOT_DIAG=${FRANK_BOOT_DIAG}")
endif()
if(NOT FRANK_BOOT_DIAG STREQUAL "baseline" AND NOT FRANK_BOARD_MCU STREQUAL "rp2040")
    message(FATAL_ERROR "FRANK_BOOT_DIAG variants require RP2040")
endif()

if(FRANK_BOOT_DIAG STREQUAL "sdk-only")
    # Same SDK, board header and default boot2, but no frank platform/linker.
    add_executable(hello main_sdk.c)
    target_link_libraries(hello pico_stdlib)
    pico_enable_stdio_usb(hello 1)
    pico_enable_stdio_uart(hello 0)
    set_target_properties(hello PROPERTIES OUTPUT_NAME "${FRANK_BOARD_PREFIX}-hello")
    pico_add_extra_outputs(hello)
    return()
endif()

add_subdirectory(${FRANK_SDK_DIR} frank-sdk)

add_executable(hello main.c)
frank_firmware(hello)

if(FRANK_BOOT_DIAG STREQUAL "no-safe-mode" OR FRANK_BOOT_DIAG STREQUAL "all-off")
    target_compile_definitions(hello PRIVATE FRANK_BOOT_DIAG_NO_SAFE_MODE=1)
endif()
if(FRANK_BOOT_DIAG STREQUAL "no-ctor" OR FRANK_BOOT_DIAG STREQUAL "all-off")
    target_compile_definitions(hello PRIVATE FRANK_BOOT_DIAG_NO_CTOR=1)
endif()
if(FRANK_BOOT_DIAG STREQUAL "no-guard" OR FRANK_BOOT_DIAG STREQUAL "all-off")
    target_compile_definitions(hello PRIVATE FRANK_BOOT_DIAG_NO_GUARD=1)
endif()
if(FRANK_BOOT_DIAG STREQUAL "no-clocks" OR FRANK_BOOT_DIAG STREQUAL "all-off")
    target_compile_definitions(hello PRIVATE FRANK_BOOT_DIAG_NO_CLOCKS=1)
endif()
if(FRANK_BOOT_DIAG STREQUAL "no-stall" OR FRANK_BOOT_DIAG STREQUAL "all-off")
    target_compile_definitions(hello PRIVATE FRANK_BOOT_DIAG_NO_STALL=1)
endif()
