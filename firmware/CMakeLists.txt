# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20.0)

list(APPEND BOARD_ROOT ${CMAKE_CURRENT_SOURCE_DIR})

# Default to a project-local cache before Zephyr probes the toolchain.
if(NOT DEFINED USER_CACHE_DIR)
  set(USER_CACHE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/build/workbench-cache" CACHE PATH
      "Zephyr user cache directory")
endif()

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(bianliu_comm LANGUAGES C)

target_include_directories(app PRIVATE include)
target_sources(app PRIVATE
  src/main.c
  src/shell.c
  src/message.c
  src/router.c
  src/run_led.c
  src/startup.c
)
target_sources_ifdef(CONFIG_COMM_ETH_CAN3 app PRIVATE
  src/can_transport.c
  src/can_link.c
  src/udp_link.c
  src/link_stats.c
)
