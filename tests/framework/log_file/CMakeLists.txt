# SPDX-License-Identifier: Apache-2.0

# The file log scenario of the framework on native_sim: the log files on the framework's volume, their
# commands, who may read them, what no file may hold, a file system that is slow or hangs, turning
# the file log off across a restart, and the factory reset. The scenario's main() is the application,
# as in the storage scenario. This file names no source or include directory of the framework.

cmake_minimum_required(VERSION 3.20.0)
list(APPEND DTS_ROOT "${CMAKE_CURRENT_LIST_DIR}/../common")
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_framework_log_file_native_sim LANGUAGES C)

if(NOT CONFIG_BOARD_NATIVE_SIM OR NOT CONFIG_FAKE_ENTROPY_NATIVE_SIM)
    message(FATAL_ERROR "This scenario is restricted to native_sim: its entropy source is a test source")
endif()
if(NOT CONFIG_CRUX_FRAMEWORK_LOG_FILE OR NOT CONFIG_CRUX_FRAMEWORK_FILE_AREA
   OR NOT CONFIG_CRUX_FRAMEWORK_REBOOT OR NOT CONFIG_CRUX_FRAMEWORK_SUPERVISION_CLI
   OR NOT CONFIG_FILE_SYSTEM_LITTLEFS OR NOT CONFIG_CRUX_CONFIGURATION_SETTINGS_PROVIDER)
    message(FATAL_ERROR "The file log scenario needs the framework's file log with its commands, the file "
                        "area, Crux Reboot, and the Settings File provider of Crux Configuration on LittleFS")
endif()

target_sources(app PRIVATE src/test_log_file.c ../common/scenario.c ../common/retained_env.c
    ../common/reader_role.c)
target_include_directories(app PRIVATE ../common)
target_link_libraries(app PRIVATE crux::framework crux::access crux::file crux::file_service
    crux::log_file crux::logging crux::security_event)
# Test-only: the write of LittleFS to the flash resolves to __wrap_flash_area_write in
# src/test_log_file.c, which can hold it, with the file system's lock taken, as a slow or a stuck
# medium does. GNU ld's --wrap, as in the storage scenario.
target_link_options(app PUBLIC -Wl,--wrap=flash_area_write)
# Test-only: the session creation of Crux Access for channel adapters, as in the storage scenario.
target_include_directories(app PRIVATE "${ZEPHYR_CRUX_MODULE_DIR}/components/access/adapter")
crux_framework_image()
