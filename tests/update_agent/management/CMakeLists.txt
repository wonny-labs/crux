# SPDX-License-Identifier: Apache-2.0
# The update commands (components/update_agent/management) on the real command line registry with
# the scripted access control of the command line suites, the real File service over the File fake,
# and the update agent over the Host fakes of this directory's parent. Built twice: over the default
# core, and over the core built with CRUX_UPDATE_AGENT_COUNTER, which adds the cases of that build.
# The suite wraps the File service's open, read and close and Access's check at link time, which
# needs the GNU linker's --wrap, as the network settings suites do. All of these exist only when
# Crux builds its own tests.
if(NOT (TARGET cli_test_scripted AND TARGET crux_file_service_api AND TARGET crux_file_fake))
    return()
endif()

set(UPDATE_MANAGEMENT_DIR ${UPDATE_AGENT_DIR}/management)
set(UPDATE_MANAGEMENT_TEST_SOURCES test_commands.c
    ${UPDATE_MANAGEMENT_DIR}/src/update_agent_cli.c
    ${UPDATE_MANAGEMENT_DIR}/src/update_agent_file_source.c
    ${CMAKE_CURRENT_LIST_DIR}/../../../components/file_service/src/file_service.c
    ../medium.c $<TARGET_OBJECTS:crux_image_state_host>)

foreach(variant IN ITEMS default counter_on)
    set(target update_agent_management_commands_${variant})
    add_executable(${target} ${UPDATE_MANAGEMENT_TEST_SOURCES})
    target_include_directories(${target} PRIVATE ${UPDATE_MANAGEMENT_DIR}/include
        ${UPDATE_MANAGEMENT_DIR}/src ${CMAKE_CURRENT_LIST_DIR}/.. ${UPDATE_AGENT_DIR}/src
        ${UPDATE_AGENT_IMAGE_STATE_DIR}/src ${UPDATE_AGENT_IMAGE_STATE_DIR}/ports/host
        ${CMAKE_CURRENT_LIST_DIR}/../../../components/file_service/src)
    if(variant STREQUAL "default")
        set(core crux::update_agent)
    else()
        set(core update_agent_core_counter)
        target_compile_definitions(${target} PRIVATE UPDATE_COMMANDS_COUNTER=1)
    endif()
    target_link_libraries(${target} PRIVATE ${core} cli_test_scripted crux_file_service_api
        crux_file_fake crux::sync Threads::Threads)
    target_compile_definitions(${target} PRIVATE _GNU_SOURCE)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
    target_link_options(${target} PRIVATE -Wl,--wrap=crux_file_service_open
        -Wl,--wrap=crux_file_service_close -Wl,--wrap=crux_file_service_read
        -Wl,--wrap=crux_access_check)
endforeach()
add_test(NAME UpdateAgent.management.commands COMMAND update_agent_management_commands_default)
add_test(NAME UpdateAgent.management.commands.counter_on
    COMMAND update_agent_management_commands_counter_on)
set_tests_properties(UpdateAgent.management.commands UpdateAgent.management.commands.counter_on
    PROPERTIES TIMEOUT 120)

# The command that asks the bootloader for serial recovery, which an image has only with its own option.
add_executable(update_agent_management_recovery test_recovery.c
    ${UPDATE_MANAGEMENT_DIR}/src/update_agent_recovery_cli.c)
target_include_directories(update_agent_management_recovery PRIVATE
    ${UPDATE_MANAGEMENT_DIR}/include ${UPDATE_MANAGEMENT_DIR}/src)
target_link_libraries(update_agent_management_recovery PRIVATE cli_test_scripted
    crux_update_agent_api)
target_compile_options(update_agent_management_recovery PRIVATE -Wall -Wextra -Wpedantic -Werror
    -UNDEBUG)
add_test(NAME UpdateAgent.management.recovery COMMAND update_agent_management_recovery)
set_tests_properties(UpdateAgent.management.recovery PROPERTIES TIMEOUT 20)

# The progress port of an image with the commands, over the real registration of the progress reports.
set(UPDATE_SERVICE_PRIORITY_DIR ${UPDATE_AGENT_DIR}/../service_priority)
add_executable(update_agent_management_progress ../test_progress.c ../harness.c
    ${UPDATE_MANAGEMENT_DIR}/src/update_agent_management_progress.c
    ${UPDATE_SERVICE_PRIORITY_DIR}/src/service_progress.c)
target_include_directories(update_agent_management_progress PRIVATE ${CMAKE_CURRENT_LIST_DIR}/..
    ${UPDATE_MANAGEMENT_DIR}/src ${UPDATE_AGENT_DIR}/src ${UPDATE_SERVICE_PRIORITY_DIR}/src
    ${UPDATE_SERVICE_PRIORITY_DIR}/ports/zephyr/include)
target_link_libraries(update_agent_management_progress PRIVATE crux_update_agent_api
    crux_access_api crux::base)
target_compile_definitions(update_agent_management_progress PRIVATE PROGRESS_WITH_COMMANDS=1)
target_compile_options(update_agent_management_progress PRIVATE -Wall -Wextra -Wpedantic -Werror)
add_test(NAME UpdateAgent.management.progress COMMAND update_agent_management_progress)
set_tests_properties(UpdateAgent.management.progress PROPERTIES TIMEOUT 20)

# The event provider against the recording fake of the security events and a real Access session.
if(TARGET crux_update_agent_management_events AND TARGET crux_security_event_fake AND
   TARGET crux_access_test_composition)
    add_executable(update_agent_management_events test_events.c)
    target_include_directories(update_agent_management_events PRIVATE ${UPDATE_MANAGEMENT_DIR}/src)
    target_link_libraries(update_agent_management_events PRIVATE
        crux_update_agent_management_events crux_security_event_fake crux_access_test_composition
        crux_update_agent_api Threads::Threads)
    target_compile_definitions(update_agent_management_events PRIVATE _POSIX_C_SOURCE=200809L)
    target_compile_options(update_agent_management_events PRIVATE -Wall -Wextra -Wpedantic -Werror
        -UNDEBUG)
    add_test(NAME UpdateAgent.management.events COMMAND update_agent_management_events)
    set_tests_properties(UpdateAgent.management.events PROPERTIES TIMEOUT 60)
endif()

# The public header must also compile for a C++ consumer.
add_library(update_agent_management_cpp_header OBJECT cpp_header.cpp)
target_include_directories(update_agent_management_cpp_header PRIVATE
    ${UPDATE_MANAGEMENT_DIR}/include)
target_link_libraries(update_agent_management_cpp_header PRIVATE crux_cli_api)
target_compile_options(update_agent_management_cpp_header PRIVATE -Wall -Wextra -Wpedantic -Werror)
