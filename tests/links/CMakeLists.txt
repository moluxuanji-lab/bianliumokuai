# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.20.0)

# Keep Zephyr's toolchain capability cache inside the project. Without this the
# cache falls back to <ZEPHYR_BASE>/.cache, which is the read-only Zephyr workspace.
if(NOT DEFINED USER_CACHE_DIR)
  set(USER_CACHE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../build/test-cache" CACHE PATH
      "Zephyr user cache directory")
endif()

set(KCONFIG_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../firmware/Kconfig)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(bianliu_comm_link_tests LANGUAGES C)

target_include_directories(app PRIVATE ../../firmware/include)
target_sources(app PRIVATE
  src/main.c
  ../../firmware/src/message.c
  ../../firmware/src/router.c
  ../../firmware/src/can_transport.c
  ../../firmware/src/can_link.c
  ../../firmware/src/udp_link.c
  ../../firmware/src/link_stats.c
)
