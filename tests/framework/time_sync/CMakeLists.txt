# SPDX-License-Identifier: Apache-2.0

# Time synchronisation in the base composition on native_sim, built as a product builds it: the
# framework is the Zephyr module of this repository, turned on by CONFIG_CRUX_CONTROLLER_FRAMEWORK in
# prj.conf, and its own thread polls the SNTP server. This file names no source and no include
# directory of this repository. The test reads the clock through the public interface of Crux Time
# (crux::time) and never sets it.

cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(controller_framework_time_sync_native_sim LANGUAGES C)

if(NOT CONFIG_BOARD_NATIVE_SIM OR NOT CONFIG_FAKE_ENTROPY_NATIVE_SIM)
    message(FATAL_ERROR "This scenario is restricted to native_sim: its entropy source is a test source")
endif()
if(NOT CONFIG_CRUX_CONTROLLER_FRAMEWORK OR NOT CONFIG_CRUX_CONTROLLER_FRAMEWORK_TIME_SYNC)
    message(FATAL_ERROR "The time synchronisation scenario needs the framework with time synchronisation")
endif()

target_sources(app PRIVATE src/test_time_sync.c)
target_link_libraries(app PRIVATE controller::framework crux::time)
controller_framework_image()
