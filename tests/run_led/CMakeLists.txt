# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20.0)

if(NOT DEFINED USER_CACHE_DIR)
  set(USER_CACHE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../build/test-cache" CACHE PATH
      "Zephyr user cache directory")
endif()

list(APPEND BOARD_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../firmware)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(bianliu_comm_run_led_tests LANGUAGES C)

target_include_directories(app PRIVATE ../../firmware/include)
target_sources(app PRIVATE ../../firmware/src/run_led.c src/main.c)
