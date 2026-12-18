# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20.0)

list(APPEND BOARD_ROOT ${CMAKE_CURRENT_SOURCE_DIR})
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(bianliu_comm LANGUAGES C)

target_include_directories(app PRIVATE include)
target_sources(app PRIVATE src/main.c src/shell.c src/message.c src/router.c)
target_sources_ifdef(CONFIG_COMM_M1 app PRIVATE
  src/can_transport.c src/can_link.c src/udp_link.c src/link_stats.c)
target_sources_ifdef(CONFIG_COMM_M2 app PRIVATE src/stream.c src/usb_link.c src/usb_backend.c)
target_sources_ifdef(CONFIG_COMM_M4 app PRIVATE src/rs485_transport.c src/rtu_framer.c
  src/rs485_link.c src/rs485_backend.c)
target_sources_ifdef(CONFIG_COMM_M5 app PRIVATE src/storage.c src/storage_shell.c)
