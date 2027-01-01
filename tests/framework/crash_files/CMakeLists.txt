# SPDX-License-Identifier: Apache-2.0

# The crash record scenario of the framework on native_sim: a record in retained memory becomes files on
# the framework's volume at the next start, who may read them, the commands, safe mode and the
# factory reset. The scenario's main() is the application, as in the storage scenario. This file names
# no source or include directory of the framework.

cmake_minimum_required(VERSION 3.20.0)
list(APPEND DTS_ROOT "${CMAKE_CURRENT_LIST_DIR}/../common")
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_framework_crash_files_native_sim LANGUAGES C)

if(NOT CONFIG_BOARD_NATIVE_SIM OR NOT CONFIG_FAKE_ENTROPY_NATIVE_SIM)
    message(FATAL_ERROR "This scenario is restricted to native_sim: its entropy source is a test source")
endif()
if(NOT CONFIG_CRUX_FRAMEWORK_CRASH_DUMP_STORE OR NOT CONFIG_CRUX_FRAMEWORK_FILE_AREA
   OR NOT CONFIG_CRUX_FRAMEWORK_REBOOT OR NOT CONFIG_CRUX_FRAMEWORK_SUPERVISION_CLI
   OR NOT CONFIG_FILE_SYSTEM_LITTLEFS)
    message(FATAL_ERROR "The crash record scenario needs the stored crash records with their commands, the "
                        "file area, Crux Reboot and LittleFS")
endif()

target_sources(app PRIVATE src/test_crash_files.c ../common/scenario.c ../common/retained_env.c
    ../common/reader_role.c)
target_include_directories(app PRIVATE ../common)
target_link_libraries(app PRIVATE crux::framework crux::access crux::file crux::file_service
    crux::security_event)
# Test-only: the session creation of Crux Access for channel adapters, as in the storage scenario.
target_include_directories(app PRIVATE "${ZEPHYR_CRUX_MODULE_DIR}/components/access/adapter")
crux_framework_image()
