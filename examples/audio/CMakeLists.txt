# frank-sdk example: standalone analog audio UAT.
cmake_minimum_required(VERSION 3.19)

set(FRANK_BOARD "M1P1" CACHE STRING "Board")
include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/board.cmake)
include(${FRANK_SDK_DIR}/pico_sdk_import.cmake)

project(audio C CXX ASM)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()

add_subdirectory(${FRANK_SDK_DIR} frank-sdk)

set(FRANK_TEST_AUDIO_OUT "pwm" CACHE STRING "Analog audio test: pwm or i2s")
set_property(CACHE FRANK_TEST_AUDIO_OUT PROPERTY STRINGS pwm i2s)
if(FRANK_TEST_AUDIO_OUT STREQUAL "pwm")
    set(_out FRANK_AUDIO_PWM)
elseif(FRANK_TEST_AUDIO_OUT STREQUAL "i2s")
    set(_out FRANK_AUDIO_I2S)
else()
    message(FATAL_ERROR "FRANK_TEST_AUDIO_OUT must be pwm or i2s")
endif()
add_executable(audio main.c)
target_compile_definitions(audio PRIVATE FRANK_TEST_AUDIO_OUT=${_out})
target_link_libraries(audio frank_audio)
frank_firmware(audio)
