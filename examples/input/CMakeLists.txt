# frank-sdk example: standalone input UAT.
cmake_minimum_required(VERSION 3.19)

set(FRANK_BOARD "M2P1" CACHE STRING "Board")
include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/board.cmake)
include(${FRANK_SDK_DIR}/pico_sdk_import.cmake)
project(input C CXX ASM)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()
add_subdirectory(${FRANK_SDK_DIR} frank-sdk)

option(FRANK_TEST_USB_ONLY "Test native USB HID alone, with UART console" OFF)
add_executable(input main.c)
if(FRANK_TEST_USB_ONLY)
    if(NOT FRANK_USB_HOST STREQUAL "native" OR NOT FRANK_CONSOLE STREQUAL "uart")
        message(FATAL_ERROR "USB-only input UAT requires native host and UART console")
    endif()
    # UART overlaps PS/2 or NES on these carriers. Do not touch wired pins.
    target_compile_definitions(input PRIVATE FRANK_NO_PS2=1 FRANK_NO_NESPAD=1)
endif()
target_link_libraries(input frank_input)
frank_firmware(input)
