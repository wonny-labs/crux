# SPDX-License-Identifier: Apache-2.0

# The framework on native_sim with its volume on Reliance Edge, on a partition of an eMMC beside two image
# slots and the metadata partitions of the update agent. The devicetree entry crux,fstab,reliance-edge is
# all that the image adds for the volume: the framework mounts it, as it mounts one on LittleFS.
#
# The cases of tests/framework/persistent_volume run here from the same sources. The scenario services
# (src/test_services.c) is this folder's own. The folder is not below tests/framework, because the jobs that
# run that folder require a workspace without Reliance Edge. scripts/test-storage-emmc.sh runs it. The images
# link GPLv2 source: they are test images, and nobody uploads or keeps them.
#
# CRUX_RELIANCE_VOLUME_SCENARIO, set by testcase.yaml, picks the case: power_cut, blank, damaged,
# unreadable, prepare or services.

cmake_minimum_required(VERSION 3.20.0)
get_filename_component(CRUX_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
list(APPEND ZEPHYR_EXTRA_MODULES "${CRUX_ROOT}")
set(crux_volume_sources "${CRUX_ROOT}/tests/framework/persistent_volume/src")
include("${CRUX_ROOT}/tests/support/emmc_sim/emmc_sim.cmake")
list(APPEND DTS_ROOT "${CRUX_ROOT}/tests/support/emmc_sim")
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_framework_reliance_volume_native_sim LANGUAGES C)

if(NOT CONFIG_BOARD_NATIVE_SIM OR NOT CONFIG_FAKE_ENTROPY_NATIVE_SIM)
    message(FATAL_ERROR "This scenario is restricted to native_sim: its entropy source is a test source")
endif()
if(NOT CONFIG_CRUX_FRAMEWORK_FILE_AREA OR NOT CONFIG_CRUX_FILE_RELIANCE_EDGE
   OR CONFIG_CRUX_FRAMEWORK_MANAGEMENT)
    message(FATAL_ERROR "The scenario needs the framework's file area and the Reliance Edge File provider, "
                        "without web management")
endif()
if(CRUX_RELIANCE_VOLUME_SCENARIO STREQUAL "prepare")
    if(CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP)
        message(FATAL_ERROR "The prepare case needs CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP=n")
    endif()
elseif(NOT CONFIG_CRUX_FRAMEWORK_STORAGE_KEEP)
    message(FATAL_ERROR "The volume is kept by default with this File provider")
endif()

if(CRUX_RELIANCE_VOLUME_SCENARIO STREQUAL "power_cut")
    target_sources(app PRIVATE "${crux_volume_sources}/test_volume_power_cut.c")
elseif(CRUX_RELIANCE_VOLUME_SCENARIO MATCHES "^(blank|damaged|unreadable|prepare)$")
    target_sources(app PRIVATE "${crux_volume_sources}/test_volume_start.c")
    string(TOUPPER "VOLUME_${CRUX_RELIANCE_VOLUME_SCENARIO}" crux_volume_case)
    target_compile_definitions(app PRIVATE "${crux_volume_case}=1")
elseif(CRUX_RELIANCE_VOLUME_SCENARIO STREQUAL "services")
    target_sources(app PRIVATE src/test_services.c "${CRUX_ROOT}/tests/framework/common/reader_role.c")
    if(NOT CONFIG_CRUX_FRAMEWORK_LOG_FILE)
        message(FATAL_ERROR "The services case needs the framework's file log")
    endif()
    target_link_libraries(app PRIVATE crux::access crux::file_service crux::log_file crux::logging)
    # Test-only: the logins, which only a channel adapter makes in a product, and the storage calls of the
    # factory reset.
    target_include_directories(app PRIVATE "${CRUX_ROOT}/components/access/adapter" "${CRUX_ROOT}/framework/src")
    # Reliance Edge asks for the identifier of each thread that calls it, so this sees every such thread.
    target_link_options(app PUBLIC -Wl,--wrap=RedOsTaskId)
else()
    message(FATAL_ERROR "Unknown CRUX_RELIANCE_VOLUME_SCENARIO: ${CRUX_RELIANCE_VOLUME_SCENARIO}")
endif()
target_sources(app PRIVATE "${crux_volume_sources}/volume_disk.c")
target_include_directories(app PRIVATE "${crux_volume_sources}")
crux_emmc_sim_add(app)
target_link_libraries(app PRIVATE crux::framework crux::file)
crux_framework_image()
