# SPDX-License-Identifier: Apache-2.0

# The framework on native_sim with its volume on a partition of an eMMC, beside two image slots and the
# two metadata partitions of the update agent: LittleFS over the crux,flash-disk driver on the eMMC
# model of tests/support/emmc_sim. The framework is turned on by CONFIG_CRUX_FRAMEWORK in prj.conf, as a
# product does it, with web management off.
#
# CRUX_PERSISTENT_VOLUME_SCENARIO, set by testcase.yaml, picks the case: power_cut
# (src/test_volume_power_cut.c), blank, damaged, unreadable and prepare (src/test_volume_start.c), or
# log_power_cut, log_small and log_blank (src/test_volume_log.c), which add log_file.conf.

cmake_minimum_required(VERSION 3.20.0)
include("${CMAKE_CURRENT_LIST_DIR}/../../support/emmc_sim/emmc_sim.cmake")
list(APPEND DTS_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../support/emmc_sim")
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_framework_persistent_volume_native_sim LANGUAGES C)

if(NOT CONFIG_BOARD_NATIVE_SIM OR NOT CONFIG_FAKE_ENTROPY_NATIVE_SIM)
    message(FATAL_ERROR "This scenario is restricted to native_sim: its entropy source is a test source")
endif()
if(NOT CONFIG_CRUX_FRAMEWORK_FILE_AREA OR NOT CONFIG_CRUX_FILE_LITTLEFS_FLASH_DISK
   OR CONFIG_CRUX_FRAMEWORK_MANAGEMENT)
    message(FATAL_ERROR "The persistent volume scenario needs the framework's file area and the LittleFS "
                        "flash disk File provider, without web management")
endif()
if(CRUX_PERSISTENT_VOLUME_SCENARIO STREQUAL "prepare")
    if(CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP)
        message(FATAL_ERROR "The prepare case needs CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP=n")
    endif()
elseif(NOT CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP)
    message(FATAL_ERROR "The volume is kept by default with this File provider")
endif()

if(CRUX_PERSISTENT_VOLUME_SCENARIO STREQUAL "power_cut")
    target_sources(app PRIVATE src/test_volume_power_cut.c)
elseif(CRUX_PERSISTENT_VOLUME_SCENARIO MATCHES "^(blank|damaged|unreadable|prepare)$")
    target_sources(app PRIVATE src/test_volume_start.c)
    string(TOUPPER "VOLUME_${CRUX_PERSISTENT_VOLUME_SCENARIO}" crux_volume_case)
    target_compile_definitions(app PRIVATE "${crux_volume_case}=1")
elseif(CRUX_PERSISTENT_VOLUME_SCENARIO MATCHES "^log_(power_cut|small|blank)$")
    # Nothing sets CONFIG_CRUX_LOG_FILE: a kept volume with the settings on it turns it on.
    if(NOT CONFIG_CRUX_FRAMEWORK_LOG_FILE)
        message(FATAL_ERROR "The file log is on by default with a kept volume and settings in a file")
    endif()
    target_sources(app PRIVATE src/test_volume_log.c)
    string(TOUPPER "VOLUME_${CRUX_PERSISTENT_VOLUME_SCENARIO}" crux_volume_case)
    target_compile_definitions(app PRIVATE "${crux_volume_case}=1")
    target_link_libraries(app PRIVATE crux::log_file crux::logging)
    # Test-only: the count of a root's bytes, which a restart makes and this process does not.
    target_include_directories(app PRIVATE "${ZEPHYR_CRUX_MODULE_DIR}/components/file/src")
else()
    message(FATAL_ERROR "Unknown CRUX_PERSISTENT_VOLUME_SCENARIO: ${CRUX_PERSISTENT_VOLUME_SCENARIO}")
endif()
target_sources(app PRIVATE src/volume_disk.c)
crux_emmc_sim_add(app)
target_link_libraries(app PRIVATE crux::framework crux::file)
crux_framework_image()
