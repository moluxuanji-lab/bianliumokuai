# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20.0)
set(KCONFIG_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../firmware/Kconfig)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(bianliu_comm_core_tests LANGUAGES C)

target_include_directories(app PRIVATE ../../firmware/include)
target_sources(app PRIVATE ../../firmware/src/message.c ../../firmware/src/router.c src/main.c)
target_sources(app PRIVATE ../../firmware/src/can_transport.c src/test_can.c)
target_sources(app PRIVATE ../../firmware/src/stream.c src/test_stream.c)
target_sources(app PRIVATE ../../firmware/src/rs485_transport.c ../../firmware/src/rtu_framer.c
  src/test_rs485.c src/test_rtu_framer.c)
