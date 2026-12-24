# SPDX-License-Identifier: Apache-2.0

# The scenario of the framework on native_sim for faults before startup step 1 and in interrupt
# context: each ends in an immediate reset, and the next boots count them. The framework is the
# Zephyr module of this repository with health supervision only; this file names no source or include
# directory of the module. The test-only retained memory and the helpers of the scenarios are in
# ../common.

cmake_minimum_required(VERSION 3.20.0)
list(APPEND DTS_ROOT "${CMAKE_CURRENT_LIST_DIR}/../common")
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_framework_fatal_reset_native_sim LANGUAGES C)

if(NOT CONFIG_BOARD_NATIVE_SIM)
    message(FATAL_ERROR "This scenario is restricted to native_sim")
endif()
if(NOT CONFIG_CRUX_FRAMEWORK_SUPERVISION OR CONFIG_CRUX_SYSTEM_NATIVE_SIM_WATCHDOG)
    message(FATAL_ERROR "The scenario needs supervision without a watchdog")
endif()

target_sources(app PRIVATE src/test_fatal_reset.c ../common/scenario.c ../common/retained_env.c)
target_include_directories(app PRIVATE ../common)
target_link_libraries(app PRIVATE crux::framework)
