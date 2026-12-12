# frank-sdk example: diag — every driver on the board, one console command each.
cmake_minimum_required(VERSION 3.19)

set(FRANK_BOARD "M2" CACHE STRING "Board")
include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/board.cmake)
include(${FRANK_SDK_DIR}/pico_sdk_import.cmake)

project(diag C CXX ASM)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
pico_sdk_init()

add_subdirectory(${FRANK_SDK_DIR} frank-sdk)

add_executable(diag main.c)
option(FRANK_DIAG_USB_ONLY "RP2040 integration test with native USB HID and UART" OFF)
if(FRANK_DIAG_USB_ONLY)
    if(NOT FRANK_BOARD_MCU STREQUAL "rp2040" OR NOT FRANK_USB_HOST STREQUAL "native" OR NOT FRANK_CONSOLE STREQUAL "uart")
        message(FATAL_ERROR "FRANK_DIAG_USB_ONLY requires RP2040, native host and UART")
    endif()
    # As with examples/input: UART shares pins with PS/2 or NES.
    target_compile_definitions(diag PRIVATE FRANK_NO_PS2=1 FRANK_NO_NESPAD=1)
endif()
target_link_libraries(diag frank_audio frank_rtc)
if(FRANK_BOARD_SD_MODE)
    target_link_libraries(diag frank_storage)
endif()
if(FRANK_BOARD_VIDEO_BACKEND)
    target_link_libraries(diag frank_video)
endif()
if(TARGET frank_input)
    target_link_libraries(diag frank_input)
endif()
frank_firmware(diag)
