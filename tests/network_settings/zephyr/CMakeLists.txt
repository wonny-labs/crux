# SPDX-License-Identifier: Apache-2.0
# The Zephyr apply port of the network settings service on native_sim. The port is compiled here
# from the source that CONFIG_CRUX_NETWORK_SETTINGS_APPLY_ZEPHYR builds in the module, because the
# module's symbol needs Access and the Configuration service, which this image does not need: the
# port uses only the header's types and Zephyr's interface calls.
cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_network_settings_apply_zephyr LANGUAGES C)

get_filename_component(components "${CMAKE_CURRENT_SOURCE_DIR}/../../../components" ABSOLUTE)
target_sources(app PRIVATE src/main.c
    "${components}/network_settings/ports/zephyr/network_settings_apply_zephyr.c")
target_include_directories(app PRIVATE
    "${components}/network_settings/include"
    "${components}/access/include"
    "${components}/config_service/include"
    "${components}/configuration/include")
target_compile_options(app PRIVATE -Wall -Wextra -Werror)
