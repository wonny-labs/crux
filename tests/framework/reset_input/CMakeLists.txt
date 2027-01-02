# SPDX-License-Identifier: Apache-2.0

# The reset input scenario of the framework on native_sim: a factory reset by an input of the test, with
# the record in its own flash partition, across restarts of the simulated process. With
# CRUX_RESET_SCENARIO=prepare, the image that prepares such a device instead. The configuration and the
# devicetree are those of the storage scenario, with the files of this folder added.
# This file names no source or include directory of the framework.

cmake_minimum_required(VERSION 3.20.0)
set(crux_storage_scenario "${CMAKE_CURRENT_LIST_DIR}/../storage")
list(APPEND DTS_ROOT "${CMAKE_CURRENT_LIST_DIR}/../common")
set(CRUX_RESET_SCENARIO input CACHE STRING "input or prepare")
if(CRUX_RESET_SCENARIO STREQUAL "input")
    set(crux_reset_conf prj.conf)
elseif(CRUX_RESET_SCENARIO STREQUAL "prepare")
    set(crux_reset_conf prepare.conf)
else()
    message(FATAL_ERROR "Unknown CRUX_RESET_SCENARIO: ${CRUX_RESET_SCENARIO}")
endif()
set(CONF_FILE "${crux_storage_scenario}/prj.conf" "${CMAKE_CURRENT_LIST_DIR}/${crux_reset_conf}")
set(DTC_OVERLAY_FILE "${crux_storage_scenario}/app.overlay" "${CMAKE_CURRENT_LIST_DIR}/app.overlay")
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_framework_reset_input_native_sim LANGUAGES C)

if(NOT CONFIG_BOARD_NATIVE_SIM OR NOT CONFIG_FAKE_ENTROPY_NATIVE_SIM)
    message(FATAL_ERROR "This scenario is restricted to native_sim: its entropy source is a test source")
endif()
if(NOT CONFIG_CRUX_FRAMEWORK_RESET_RECORD OR NOT CONFIG_CRUX_FRAMEWORK_MANAGEMENT
   OR NOT CONFIG_CRUX_FILE_SIMULATOR)
    message(FATAL_ERROR "The reset input scenario needs the reset record, web management and LittleFS on the "
                        "flash simulator")
endif()

target_sources(app PRIVATE ../common/scenario.c ../common/retained_env.c ../common/reader_role.c)
target_include_directories(app PRIVATE ../common)
target_link_libraries(app PRIVATE crux::framework crux::credential_store crux::file)
if(CRUX_RESET_SCENARIO STREQUAL "prepare")
    if(CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP)
        message(FATAL_ERROR "The preparation image must be able to format the volume")
    endif()
    target_sources(app PRIVATE src/test_reset_prepare.c)
else()
    if(NOT CONFIG_CRUX_FRAMEWORK_RESET_INPUT)
        message(FATAL_ERROR "The reset input scenario needs the reset input")
    endif()
    target_sources(app PRIVATE src/test_reset_start.c)
    # Test-only: as in the storage scenario, the account erase resolves to a function of the test, which cuts
    # the power before it in one boot and never ends in another.
    target_link_options(app PUBLIC -Wl,--wrap=crux_credential_erase_accounts)
endif()
crux_framework_image()
