# SPDX-License-Identifier: Apache-2.0
#
# Cortex-M33 image of the dual-core build. Not built on its own: sysbuild
# adds it (../sysbuild.cmake) when you run
#   west build --sysbuild -b ek_ra8d2/r7ka8d2kflcac/cm85 firmware
cmake_minimum_required(VERSION 3.20.0)

set(FW ${CMAKE_CURRENT_SOURCE_DIR}/..)

# The network code needs the credentials (git-ignored).
if(NOT EXISTS ${FW}/include/secrets.h)
  message(FATAL_ERROR
    "firmware/include/secrets.h is missing.\n"
    "Copy firmware/include/secrets.example.h to firmware/include/secrets.h "
    "and fill in your Wi-Fi, Telegram and Firebase values.")
endif()

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(sova_digiframe_net LANGUAGES C)

target_include_directories(app PRIVATE ${FW}/include)

target_sources(app PRIVATE
  src/main.c
  src/frame_link_ipc.c
  ${FW}/src/network.c
  ${FW}/src/clock.c
  ${FW}/src/esp_uart.c
  ${FW}/src/esp_at_net.c
  ${FW}/src/weather_data.c
  ${FW}/src/telegram_control.c
  ${FW}/src/remote_control.c
  ${FW}/src/json_lite.c
  ${FW}/src/utf8_text.c
)
