# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20.0)
set(KCONFIG_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../firmware/Kconfig)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(bianliu_rs485_adapter_tests LANGUAGES C)
target_include_directories(app PRIVATE ../../firmware/include)
target_sources(app PRIVATE ../../firmware/src/message.c ../../firmware/src/router.c
  ../../firmware/src/link_stats.c ../../firmware/src/rs485_transport.c ../../firmware/src/rs485_link.c
  src/backend.c src/main.c)
