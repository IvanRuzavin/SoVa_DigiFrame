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

# The display (this core in both builds).
target_sources(app PRIVATE
  src/main.c
  src/frame_state.c
  src/clock.c
  src/digiframe64.c
  src/matrixrgb.c
  src/weather_data.c   # weather texts and tips for the screens
  src/json_lite.c
  src/utf8_text.c
)

if(CONFIG_DIGIFRAME_DUAL_CORE)
  # The network runs on the Cortex-M33 (net_core/); talk to it over IPC.
  target_sources(app PRIVATE src/frame_ipc_display.c)
else()
  # The network runs here too.
  target_sources(app PRIVATE
    src/network.c
    src/frame_link_local.c
    src/esp_uart.c
    src/esp_at_net.c
    src/telegram_control.c
    src/remote_control.c
  )
endif()
