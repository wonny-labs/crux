# SPDX-License-Identifier: Apache-2.0

# The storage start of the base composition on native_sim when the volume cannot be used, built as a
# product builds it: the framework is the Zephyr module of this repository, turned on by
# CONFIG_CRUX_CONTROLLER_FRAMEWORK in prj.conf. This file names no source and no include directory of
# this repository. The test prepares and reads the volume with Zephyr's file system API and reads
# Crux File through its public interface (crux::file).

cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(controller_framework_storage_port_native_sim LANGUAGES C)

if(NOT CONFIG_BOARD_NATIVE_SIM OR NOT CONFIG_FAKE_ENTROPY_NATIVE_SIM)
    message(FATAL_ERROR "This scenario is restricted to native_sim: its entropy source is a test source")
endif()
if(NOT CONFIG_CRUX_CONTROLLER_FRAMEWORK OR NOT CONFIG_CRUX_CONTROLLER_FRAMEWORK_MANAGEMENT
   OR NOT CONFIG_FAT_FILESYSTEM_ELM)
    message(FATAL_ERROR "The storage port scenario needs the framework with web management on FatFs")
endif()

target_sources(app PRIVATE src/test_storage_port.c)
target_link_libraries(app PRIVATE controller::framework crux::file)
controller_framework_image()
