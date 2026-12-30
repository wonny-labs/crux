# SPDX-License-Identifier: Apache-2.0

# The second network interface on native_sim: Crux's port of the network settings service on two dummy
# interfaces, each with the small DHCP server of tests/framework/common on its other end, and the
# filter that keeps TCP services off the second one. The two sources are compiled here from
# where the module builds them, as in network_dhcp, because they need only the headers and Zephyr.

cmake_minimum_required(VERSION 3.20.0)
list(APPEND DTS_ROOT "${CMAKE_CURRENT_LIST_DIR}/../common")
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_framework_network_second_native_sim LANGUAGES C)

if(NOT CONFIG_BOARD_NATIVE_SIM)
    message(FATAL_ERROR "This scenario is restricted to native_sim: its random source is a test source")
endif()

get_filename_component(root "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)
target_sources(app PRIVATE src/test_network_second.c ../common/dhcp_server.c
    "${root}/components/network_settings/ports/zephyr/network_settings_apply_zephyr.c"
    "${root}/components/network_settings/ports/zephyr/network_second_filter_zephyr.c")
target_compile_definitions(app PRIVATE CRUX_NETWORK_SETTINGS_DHCP=1 CRUX_NETWORK_SETTINGS_SECOND=1)
target_include_directories(app PRIVATE ../common
    "${root}/components/network_settings/include"
    "${root}/components/access/include"
    "${root}/components/base/include"
    "${root}/components/config_service/include"
    "${root}/components/configuration/include")
