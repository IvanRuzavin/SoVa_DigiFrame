# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20.0)

# The credentials live in include/secrets.h, which is git-ignored.
if(NOT EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/include/secrets.h)
  message(FATAL_ERROR
    "firmware/include/secrets.h is missing.\n"
    "Copy firmware/include/secrets.example.h to firmware/include/secrets.h "
    "and fill in your Wi-Fi, Telegram and Firebase values.")
endif()

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(sova_digiframe LANGUAGES C)

target_include_directories(app PRIVATE include)

target_sources(app PRIVATE
  src/main.c
  src/clock.c
  src/digiframe64.c
  src/matrixrgb.c
  src/esp_uart.c
  src/esp_at_net.c
  src/weather_data.c
  src/telegram_control.c
  src/remote_control.c
  src/json_lite.c
)
