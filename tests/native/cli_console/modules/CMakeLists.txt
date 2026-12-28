# SPDX-License-Identifier: Apache-2.0
# Commands that modules register at build time with CRUX_CLI_MODULE(), and the build's check of them. The
# configuration and devicetree of the console fixture one level up. Built with the Mbed profile by run.sh.
#
# CRUX_TEST_CLI_MODULES picks a wrong image, which the build must refuse:
#   duplicate  a second record with the id pump
#   clash      a module whose command clashes with a built-in command
#   reserved   a module of the product with an id that starts with crux_
#   plain      a record in a library that the application links by reference
#   late       a record in a Zephyr library that the application declares, which Zephyr links no more
# unlinked is a right one: it compiles a record that is no part of the image.
cmake_minimum_required(VERSION 3.20.0)
set(CONF_FILE "${CMAKE_CURRENT_LIST_DIR}/../prj.conf")
set(DTC_OVERLAY_FILE "${CMAKE_CURRENT_LIST_DIR}/../app.overlay")
get_filename_component(CRUX_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)
list(APPEND ZEPHYR_EXTRA_MODULES "${CRUX_ROOT}")
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_cli_console_modules LANGUAGES C)

if(NOT CONFIG_BOARD_NATIVE_SIM OR NOT CONFIG_FAKE_ENTROPY_NATIVE_SIM)
    message(FATAL_ERROR "This fixture is restricted to native_sim: its entropy is test-only")
endif()

target_sources(app PRIVATE src/main.c src/pump.c src/fan_cli_record.c)
target_sources_ifdef(CONFIG_PUMP_CLI app PRIVATE src/pump_cli.c src/pump_cli_record.c)
target_link_libraries(app PRIVATE crux::access crux::credential_store crux::security_event crux::cli
    crux::cli_zephyr crux::file_zephyr crux::time)
target_compile_options(app PRIVATE -Wall -Wextra -Werror)

set(CRUX_TEST_CLI_MODULES "" CACHE STRING "The wrong image to build")
if(CRUX_TEST_CLI_MODULES MATCHES "^(duplicate|clash|reserved)$")
    target_sources(app PRIVATE "src/${CRUX_TEST_CLI_MODULES}.c")
elseif(CRUX_TEST_CLI_MODULES MATCHES "^(plain|late|unlinked)$")
    if(CRUX_TEST_CLI_MODULES STREQUAL "late")
        zephyr_library_named(valve)
    else()
        add_library(valve STATIC)
        target_link_libraries(valve PRIVATE zephyr_interface)
    endif()
    target_sources(valve PRIVATE src/valve_cli_record.c)
    target_link_libraries(valve PRIVATE crux::cli_zephyr)
    if(CRUX_TEST_CLI_MODULES STREQUAL "plain")
        target_link_libraries(app PRIVATE valve)
    endif()
elseif(CRUX_TEST_CLI_MODULES)
    message(FATAL_ERROR "CRUX_TEST_CLI_MODULES has no case '${CRUX_TEST_CLI_MODULES}'")
endif()
