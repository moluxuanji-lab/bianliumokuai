# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20.0)

list(APPEND BOARD_ROOT ${CMAKE_CURRENT_SOURCE_DIR})
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(bianliu_comm LANGUAGES C)

target_include_directories(app PRIVATE include)
target_sources(app PRIVATE src/main.c src/shell.c src/message.c src/router.c)
