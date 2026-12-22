# SPDX-License-Identifier: Apache-2.0

# The framework on native_sim with web management off, built as a product builds it: the framework is
# the Zephyr module of this repository, turned on by CONFIG_CRUX_FRAMEWORK in prj.conf. This file
# names no source and no include directory of the framework. It calls the module's image function, as
# a product does; with web management off the function adds nothing.

cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_framework_serial_only_native_sim LANGUAGES C)

if(NOT CONFIG_BOARD_NATIVE_SIM OR NOT CONFIG_FAKE_ENTROPY_NATIVE_SIM)
    message(FATAL_ERROR "This scenario is restricted to native_sim: its entropy source is a test source")
endif()
if(NOT CONFIG_CRUX_FRAMEWORK OR NOT CONFIG_CRUX_FRAMEWORK_ACCESS
   OR NOT CONFIG_CRUX_FRAMEWORK_CLI_SERIAL)
    message(FATAL_ERROR "The serial-only scenario needs the framework with Access and the serial command line")
endif()
if(CONFIG_CRUX_FRAMEWORK_MANAGEMENT)
    message(FATAL_ERROR "The serial-only scenario runs with web management off")
endif()

target_sources(app PRIVATE src/test_serial_only.c)
target_link_libraries(app PRIVATE crux::framework)
crux_framework_image()
