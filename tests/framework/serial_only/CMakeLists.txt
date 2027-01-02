# SPDX-License-Identifier: Apache-2.0

# The framework on native_sim with web management off, built as a product builds it: the framework is
# the Zephyr module of this repository, turned on by CONFIG_CRUX_FRAMEWORK in prj.conf. This file
# names no source and no include directory of the framework. It calls the module's image function, as
# a product does; with web management off the function adds nothing.
#
# CRUX_SERIAL_ONLY_SCENARIO, set by testcase.yaml, picks the test source: empty for the serial command
# line, file_area for the file area without SSH (src/test_file_area.c), status_refused for a services
# part that refuses after the configuration service took the application's parameters
# (src/test_status_refused.c).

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

if(CRUX_SERIAL_ONLY_SCENARIO STREQUAL "status_refused")
    if(NOT CONFIG_CRUX_FRAMEWORK_SUPERVISION OR NOT CONFIG_CRUX_FRAMEWORK_START_WITHOUT_WATCHDOG)
        message(FATAL_ERROR "The status_refused scenario needs supervision and a start without a watchdog")
    endif()
    target_sources(app PRIVATE src/test_status_refused.c)
    # crux::configuration and crux::config_service: the application's parameter, and its read
    # through the service.
    target_link_libraries(app PRIVATE crux::framework crux::configuration crux::config_service)
    # Test-only: Crux's status start resolves to __wrap_crux_mgmt_status_start in
    # src/test_status_refused.c, which refuses. GNU ld's --wrap, as the application scenario wraps
    # the TLS start.
    target_link_options(app PUBLIC -Wl,--wrap=crux_mgmt_status_start)
elseif(CRUX_SERIAL_ONLY_SCENARIO STREQUAL "file_area")
    if(NOT CONFIG_CRUX_FRAMEWORK_FILE_AREA OR CONFIG_CRUX_FRAMEWORK_SSH)
        message(FATAL_ERROR "The file_area scenario needs the file area and no SSH")
    endif()
    target_sources(app PRIVATE src/test_file_area.c ../common/scenario.c ../common/reader_role.c)
    target_include_directories(app PRIVATE ../common)
    # crux::access and crux::file_service: the logins and the transfers of the test.
    target_link_libraries(app PRIVATE crux::framework crux::access crux::file_service)
    # Test-only: the session creation of Crux Access for channel adapters, which no product reaches,
    # for the logins of the test. PRIVATE to this test image, as in the storage scenario.
    target_include_directories(app PRIVATE "${ZEPHYR_CRUX_MODULE_DIR}/components/access/adapter")
elseif(NOT CRUX_SERIAL_ONLY_SCENARIO)
    target_sources(app PRIVATE src/test_serial_only.c)
    target_link_libraries(app PRIVATE crux::framework)
else()
    message(FATAL_ERROR "Unknown CRUX_SERIAL_ONLY_SCENARIO: ${CRUX_SERIAL_ONLY_SCENARIO}")
endif()
crux_framework_image()
