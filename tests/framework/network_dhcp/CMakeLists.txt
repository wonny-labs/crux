# SPDX-License-Identifier: Apache-2.0

# The DHCP port of the network settings service on native_sim, on a dummy interface whose other end
# is the small DHCP server of tests/framework/common. The port is compiled here from the source that the module
# builds, as in tests/network_settings/zephyr, because it needs only the headers and Zephyr. The
# suite is in tests/framework because the framework's CI job runs every scenario of this directory.

cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_framework_network_dhcp_native_sim LANGUAGES C)

if(NOT CONFIG_BOARD_NATIVE_SIM)
    message(FATAL_ERROR "This scenario is restricted to native_sim: its random source is a test source")
endif()

get_filename_component(components "${CMAKE_CURRENT_SOURCE_DIR}/../../../components" ABSOLUTE)
target_sources(app PRIVATE src/test_network_dhcp.c ../common/dhcp_server.c
    "${components}/network_settings/ports/zephyr/network_settings_apply_zephyr.c")
target_compile_definitions(app PRIVATE CRUX_NETWORK_SETTINGS_DHCP=1)
target_include_directories(app PRIVATE ../common
    "${components}/network_settings/include"
    "${components}/access/include"
    "${components}/config_service/include"
    "${components}/configuration/include")
