# SPDX-License-Identifier: Apache-2.0
# Build only: what the Zephyr targets of the image state contract and the update agent export to a
# composition. One probe per target (src/header_probe.c) is compiled with nothing but that target's
# usage requirements, and fails to compile when a bootutil header or a private header of the two
# components is reachable, or when a public header is not. A further probe (src/key_port_probe.c) is
# a product's key source, with the key port's target only. The image also builds the providers with
# the boot data reader over blinfo_lookup() (CONFIG_CRUX_IMAGE_STATE_BLINFO), which the native_sim
# suite replaces, the flash-area counter store provider
# (CONFIG_CRUX_UPDATE_AGENT_COUNTER_STORE_FLASH) and the record-slot attempt record provider
# (CONFIG_CRUX_UPDATE_AGENT_RECORD_FLASH). It has the security counter check on and the service
# option off, as an image for the field; the native_sim suite has both on or both off. The
# application supplies the two public keys and nothing else, through public headers only: Crux
# supplies the progress port and, without the security events, the log line for a damaged store.
# scripts/check-update-agent-headers.sh runs it.
#
# Zephyr itself adds bootutil's include directories to every Zephyr library when the bootloader
# information of the retention subsystem is enabled (subsys/retention/CMakeLists.txt), so the probes
# name no Zephyr target: they see only what the Crux targets export.
cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(crux_update_agent_header_privacy LANGUAGES C)

target_sources(app PRIVATE src/main.c)
target_link_libraries(app PRIVATE crux::update_agent crux::update_agent_key_port)
target_compile_options(app PRIVATE -Wall -Wextra -Werror)

foreach(probe IN ITEMS crux::image_state crux_image_state_zephyr crux::update_agent
        crux_update_agent_zephyr)
    string(MAKE_C_IDENTIFIER "${probe}" name)
    add_library(header_probe_${name} OBJECT src/header_probe.c)
    target_link_libraries(header_probe_${name} PRIVATE ${probe})
    if(probe MATCHES "update_agent")
        target_compile_definitions(header_probe_${name} PRIVATE PROBE_UPDATE_AGENT)
    endif()
    target_compile_options(header_probe_${name} PRIVATE -std=c17 -Wall -Wextra -Wpedantic -Werror)
endforeach()

add_library(key_port_probe OBJECT src/key_port_probe.c)
target_link_libraries(key_port_probe PRIVATE crux::update_agent_key_port)
target_compile_options(key_port_probe PRIVATE -std=c17 -Wall -Wextra -Wpedantic -Werror
    -Wmissing-prototypes)
