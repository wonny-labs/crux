# SPDX-License-Identifier: Apache-2.0

# The network flood scenario of the framework on native_sim: health supervision, an application with
# a control thread, and the flood log of Crux Netif, on an Ethernet driver of the test that receives at a
# chosen rate. This file names no source or include directory of the module.

cmake_minimum_required(VERSION 3.20.0)
list(APPEND DTS_ROOT "${CMAKE_CURRENT_LIST_DIR}/../common")
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_framework_network_flood_native_sim LANGUAGES C)

if(NOT CONFIG_BOARD_NATIVE_SIM)
    message(FATAL_ERROR "This scenario is restricted to native_sim")
endif()
if(NOT CONFIG_CRUX_FRAMEWORK_SUPERVISION OR NOT CONFIG_CRUX_SYSTEM_NATIVE_SIM_WATCHDOG
   OR NOT CONFIG_CRUX_NETIF_FLOOD_LOG)
    message(FATAL_ERROR "The scenario needs supervision, the simulated watchdog and the flood log")
endif()

target_sources(app PRIVATE src/test_network_flood.c src/flood_ethernet.c ../common/scenario.c
    ../common/retained_env.c)
target_include_directories(app PRIVATE ../common)
target_link_libraries(app PRIVATE crux::framework)
