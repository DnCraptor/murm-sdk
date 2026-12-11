# frank-sdk example: video. Build: cmake -B build -DFRANK_BOARD=M2P2 && cmake --build build
cmake_minimum_required(VERSION 3.19)

set(FRANK_BOARD "M2P2" CACHE STRING "Board")
include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/board.cmake)
include(${FRANK_SDK_DIR}/pico_sdk_import.cmake)

project(video C CXX ASM)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()

add_subdirectory(${FRANK_SDK_DIR} frank-sdk)

add_executable(video main.c)
target_link_libraries(video frank_video)
option(FRANK_TEST_COMPOSITE_PAL "Test the composite output in PAL instead of NTSC" OFF)
if(FRANK_TEST_COMPOSITE_PAL)
    if(NOT FRANK_VIDEO_OUT STREQUAL "composite")
        message(FATAL_ERROR "FRANK_TEST_COMPOSITE_PAL requires FRANK_VIDEO_OUT=composite")
    endif()
    target_compile_definitions(video PRIVATE FRANK_TEST_COMPOSITE_PAL=1)
endif()
frank_firmware(video)
