# SPDX-License-Identifier: Apache-2.0

# The application scenario of the framework on native_sim: the fixture application of
# ../fixture with its own main(), prj.conf and descriptor, built with the framework as a Zephyr module,
# as a product builds it (criterion 4). This file names no source or include directory of the
# framework; the fixture reaches it through <crux/app.h>, <crux/app_management.h> and the Kconfig symbols only.
#
# CRUX_APPLICATION_SCENARIO=commands builds the commands scenario in its place, with the same
# prj.conf: a product module that adds commands to the command line (testcase.yaml).
# CRUX_APPLICATION_SCENARIO=alarm_reset builds that of the reset after an alarm that lasts.

cmake_minimum_required(VERSION 3.20.0)
list(APPEND DTS_ROOT "${CMAKE_CURRENT_LIST_DIR}/../common")
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_framework_application_native_sim LANGUAGES C)

if(NOT CONFIG_BOARD_NATIVE_SIM OR NOT CONFIG_FAKE_ENTROPY_NATIVE_SIM)
    message(FATAL_ERROR "This scenario is restricted to native_sim: its entropy source is a test source")
endif()
if(NOT CONFIG_CRUX_FRAMEWORK_SUPERVISION OR NOT CONFIG_CRUX_FRAMEWORK_REBOOT
   OR NOT CONFIG_CRUX_FRAMEWORK_MANAGEMENT OR NOT CONFIG_CRUX_FRAMEWORK_FAULT_INJECTION
   OR NOT CONFIG_CRUX_SYSTEM_NATIVE_SIM_WATCHDOG)
    message(FATAL_ERROR "The application scenario needs supervision, Crux Reboot, web management, fault "
                        "injection and the simulated watchdog")
endif()

target_sources(app PRIVATE ../fixture/fixture.c ../common/scenario.c ../common/retained_env.c
    ../common/reader_role.c)
target_include_directories(app PRIVATE ../common ../fixture)
target_link_libraries(app PRIVATE crux::framework crux::access crux::file crux::configuration
    crux::logging)
if(CRUX_APPLICATION_SCENARIO STREQUAL "commands")
    if(NOT CONFIG_CRUX_FRAMEWORK_CLI_SERIAL OR NOT CONFIG_CRUX_FRAMEWORK_SAFE_MODE_THRESHOLD EQUAL 1)
        message(FATAL_ERROR "The commands scenario needs the serial command line and safe mode after one fault")
    endif()
    # The record of the pump module is in the target app itself: Zephyr links app whole, and it does
    # not link whole a library that an application makes, so a record there would be lost.
    target_sources(app PRIVATE src/test_commands.c src/pump.c src/pump_record.c)
    target_link_libraries(app PRIVATE crux::cli crux::cli_zephyr)
elseif(CRUX_APPLICATION_SCENARIO STREQUAL "alarm_reset")
    if(NOT CONFIG_CRUX_FRAMEWORK_ALARM_RESET)
        message(FATAL_ERROR "The alarm reset scenario needs CONFIG_CRUX_FRAMEWORK_ALARM_RESET")
    endif()
    target_sources(app PRIVATE src/test_alarm_reset.c)
elseif(NOT CRUX_APPLICATION_SCENARIO)
    target_sources(app PRIVATE src/test_application.c ../common/https.c)
    target_link_libraries(app PRIVATE crux::tls_certificate)
    # Test-only: Crux's TLS certificate start resolves to __wrap_crux_tls_certificate_start in
    # src/test_application.c, which refuses it in boot 11 and calls Crux's start in the other boots. GNU
    # ld's --wrap, as Zephyr's own native-based tests use it (tests/bsim/bluetooth/host/iso/frag).
    target_link_options(app PUBLIC -Wl,--wrap=crux_tls_certificate_start)
else()
    message(FATAL_ERROR "Unknown CRUX_APPLICATION_SCENARIO: ${CRUX_APPLICATION_SCENARIO}")
endif()
# Test-only: the session creation of Crux Access for channel adapters, which no product reaches,
# so that the test can make an account of the role reader. Crux offers no command or route for
# a second account. PRIVATE to this test image; Crux checks only its public targets for this header.
target_include_directories(app PRIVATE "${ZEPHYR_CRUX_MODULE_DIR}/components/access/adapter")
crux_framework_image()
