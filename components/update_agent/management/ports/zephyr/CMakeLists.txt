# SPDX-License-Identifier: Apache-2.0
# The update commands on Zephyr (Experimental): the commands, the image source over the File service,
# the provider of their event port over the security events, and the update agent's progress port,
# which also reports the console thread during a serial command. The module's CMake adds this
# directory only under CONFIG_CRUX_UPDATE_AGENT_MANAGEMENT, which needs the update agent, the serial
# console (and so Access and the security events) and the File service. The first three sources are
# the ones the Host build lists in components/update_agent/management/CMakeLists.txt.
#
# The module record (update_agent_cli_record.c) puts the commands in the image, for a composition
# that collects the records. The library is registered with zephyr_append_cmake_library, which
# Zephyr links whole, so the record stays.
get_filename_component(CRUX_UPDATE_MANAGEMENT_DIR "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)

if(NOT CONFIG_CRUX_UPDATE_AGENT_MANAGEMENT)
    message(FATAL_ERROR "This directory is the update command selection of the module: "
        "set CONFIG_CRUX_UPDATE_AGENT_MANAGEMENT")
endif()

add_library(crux_update_agent_management_zephyr STATIC
    ${CRUX_UPDATE_MANAGEMENT_DIR}/src/update_agent_cli.c
    ${CRUX_UPDATE_MANAGEMENT_DIR}/src/update_agent_file_source.c
    ${CRUX_UPDATE_MANAGEMENT_DIR}/src/update_agent_management_events.c
    ${CRUX_UPDATE_MANAGEMENT_DIR}/src/update_agent_management_progress.c
    update_agent_cli_record.c)
target_include_directories(crux_update_agent_management_zephyr
    PUBLIC "${CRUX_UPDATE_MANAGEMENT_DIR}/include"
    PRIVATE "${CRUX_UPDATE_MANAGEMENT_DIR}/src" "${CRUX_UPDATE_MANAGEMENT_DIR}/../src")
target_link_libraries(crux_update_agent_management_zephyr PUBLIC crux_cli_api PRIVATE
    crux_update_agent_api crux::file_service crux::access crux::security_event crux::cli_zephyr
    crux_service_priority_placement zephyr_interface)
add_dependencies(crux_update_agent_management_zephyr zephyr_generated_headers)
target_compile_options(crux_update_agent_management_zephyr PRIVATE -Wall -Wextra -Werror)
# The request for serial recovery is a second record with its own option. An error here and not a
# Kconfig dependency, as for the other options that need a part of the devicetree.
if(CONFIG_CRUX_UPDATE_AGENT_RECOVERY_REQUEST)
    if(NOT CONFIG_RETENTION_BOOT_MODE)
        message(FATAL_ERROR "CONFIG_CRUX_UPDATE_AGENT_RECOVERY_REQUEST needs "
            "CONFIG_RETENTION_BOOT_MODE=y and the chosen node zephyr,boot-mode.")
    endif()
    target_sources(crux_update_agent_management_zephyr PRIVATE
        ${CRUX_UPDATE_MANAGEMENT_DIR}/src/update_agent_recovery_cli.c
        ${CMAKE_CURRENT_LIST_DIR}/update_agent_recovery_record.c
        ${CMAKE_CURRENT_LIST_DIR}/update_agent_recovery_zephyr.c)
endif()
zephyr_append_cmake_library(crux_update_agent_management_zephyr)

add_library(crux_update_agent_management INTERFACE)
add_library(crux::update_agent_management ALIAS crux_update_agent_management)
target_include_directories(crux_update_agent_management INTERFACE
    "${CRUX_UPDATE_MANAGEMENT_DIR}/include")
target_link_libraries(crux_update_agent_management INTERFACE crux_cli_api)
