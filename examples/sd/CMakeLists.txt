# frank-sdk example: standalone SPI microSD / FatFs UAT.
cmake_minimum_required(VERSION 3.19)

set(FRANK_BOARD "M1P1" CACHE STRING "Board")
include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/board.cmake)
include(${FRANK_SDK_DIR}/pico_sdk_import.cmake)

project(sd_test C CXX ASM)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()

add_subdirectory(${FRANK_SDK_DIR} frank-sdk)

if(NOT FRANK_BOARD_SD_MODE STREQUAL "spi")
    message(FATAL_ERROR "The SD UAT example requires a SPI microSD board")
endif()
add_executable(sd_test main.c)
target_link_libraries(sd_test frank_storage)
frank_firmware(sd_test NAME sd)
