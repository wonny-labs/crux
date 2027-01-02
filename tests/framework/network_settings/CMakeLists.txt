# SPDX-License-Identifier: Apache-2.0

# The network settings scenario of the framework on native_sim: the address that an operator sets on
# the serial command line, the listener of web management on it, the ways back to the default address,
# and a factory reset that no save survives. The scenario's main() is the application, as in the
# storage scenario. This file names no source or include directory of the framework.
#
# CRUX_NETWORK_SCENARIO, set by testcase.yaml, picks the test source: empty for the boots of
# src/test_network_settings.c, no_storage for a credential store that cannot start while a DHCP server
# answers (src/test_no_storage.c).

cmake_minimum_required(VERSION 3.20.0)
list(APPEND DTS_ROOT "${CMAKE_CURRENT_LIST_DIR}/../common")
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_framework_network_settings_native_sim LANGUAGES C)

if(NOT CONFIG_BOARD_NATIVE_SIM OR NOT CONFIG_FAKE_ENTROPY_NATIVE_SIM)
    message(FATAL_ERROR "This scenario is restricted to native_sim: its entropy source is a test source")
endif()
if(NOT CONFIG_CRUX_FRAMEWORK_NETWORK_SETTINGS OR NOT CONFIG_CRUX_NETWORK_SETTINGS_CLI
   OR NOT CONFIG_CRUX_FRAMEWORK_REBOOT OR NOT CONFIG_CRUX_FRAMEWORK_MANAGEMENT
   OR NOT CONFIG_FILE_SYSTEM_LITTLEFS OR NOT CONFIG_CRUX_CONFIGURATION_SETTINGS_PROVIDER)
    message(FATAL_ERROR "The network settings scenario needs the framework's network settings with "
                        "their commands, Crux Reboot, web management, and the Settings File provider "
                        "of Crux Configuration on LittleFS")
endif()

if(CRUX_NETWORK_SCENARIO STREQUAL "no_storage")
    target_sources(app PRIVATE src/test_no_storage.c ../common/scenario.c
        ../common/retained_env.c ../common/dhcp_server.c ../common/reader_role.c)
    target_include_directories(app PRIVATE ../common)
    target_link_libraries(app PRIVATE crux::framework crux::credential_store)
    # Test-only: Crux's credential store start resolves to __wrap_crux_credential_start in
    # src/test_no_storage.c, which answers that the store is unusable, as in the identity scenario.
    target_link_options(app PUBLIC -Wl,--wrap=crux_credential_start)
    crux_framework_image()
    return()
elseif(CRUX_NETWORK_SCENARIO)
    message(FATAL_ERROR "Unknown CRUX_NETWORK_SCENARIO: ${CRUX_NETWORK_SCENARIO}")
endif()

target_sources(app PRIVATE src/test_network_settings.c ../common/scenario.c ../common/retained_env.c
    ../common/https.c ../common/reader_role.c)
target_include_directories(app PRIVATE ../common)
target_link_libraries(app PRIVATE crux::framework crux::access crux::config_service
    crux::configuration crux::credential_store crux::logging crux::network_settings)
# Test-only: Crux's account erase, the last step of a factory reset, resolves to
# __wrap_crux_credential_erase_accounts in src/test_network_settings.c, so that the test tries to
# save after the settings file is removed. GNU ld's --wrap, as in the storage scenario.
target_link_options(app PUBLIC -Wl,--wrap=crux_credential_erase_accounts)
# Test-only: the session creation of Crux Access for channel adapters, as in the storage scenario.
target_include_directories(app PRIVATE "${ZEPHYR_CRUX_MODULE_DIR}/components/access/adapter")
crux_framework_image()
