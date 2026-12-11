# frank-sdk example: flash storage and multicore lockout.
cmake_minimum_required(VERSION 3.19)

set(FRANK_BOARD "M1P1" CACHE STRING "Board")
include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/board.cmake)
include(${FRANK_SDK_DIR}/pico_sdk_import.cmake)

project(flash_test C CXX ASM)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()

add_subdirectory(${FRANK_SDK_DIR} frank-sdk)

add_executable(flash_test main.c)
target_link_libraries(flash_test frank_flash)
frank_firmware(flash_test NAME flash)
