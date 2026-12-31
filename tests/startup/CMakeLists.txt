# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20.0)
set(KCONFIG_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../firmware/Kconfig)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(bianliu_comm_startup_tests LANGUAGES C)

target_include_directories(app PRIVATE ../../firmware/include)
target_sources(app PRIVATE
  ../../firmware/src/message.c
  ../../firmware/src/router.c
  ../../firmware/src/shell.c
  ../../firmware/src/startup.c
  src/main.c
)
