# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20.0)

list(APPEND BOARD_ROOT ${CMAKE_CURRENT_SOURCE_DIR})

# Keep Zephyr's toolchain capability cache inside the project instead of the
# read-only Zephyr workspace. tools/build_firmware.py does not pass
# -DUSER_CACHE_DIR, so this default is what every command-line and Workbench
# build uses.
if(NOT DEFINED USER_CACHE_DIR)
  set(USER_CACHE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/build/workbench-cache" CACHE PATH
      "Zephyr user cache directory")
endif()

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(bianliu_comm LANGUAGES C)

target_include_directories(app PRIVATE include)
target_sources(app PRIVATE src/main.c src/shell.c src/message.c src/router.c)
