# SPDX-License-Identifier: Apache-2.0
# The list of every command in the image, and the check that refuses a bad one: scripts/check-cli-commands.py
# reads the linked image, prints the list and stores it as zephyr/crux_cli_commands.tsv.
# docs/cli-contract.md describes both. The port includes this file under CONFIG_CRUX_CLI_CONSOLE.
#
# A composition adds its own rules to the global property CRUX_CLI_COMMANDS_ARGUMENTS, before the
# CMakeLists.txt of the application ends:
#   set_property(GLOBAL APPEND PROPERTY CRUX_CLI_COMMANDS_ARGUMENTS --modules-max 16)
get_filename_component(crux_cli_commands_root "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)
set(crux_cli_commands_list "${ZEPHYR_BINARY_DIR}/crux_cli_commands.tsv")
set(crux_cli_commands_arguments_file "${ZEPHYR_BINARY_DIR}/crux_cli_commands.args")
set(crux_cli_commands_script "${crux_cli_commands_root}/scripts/check-cli-commands.py")
set(crux_cli_commands_check "${PYTHON_EXECUTABLE}" "${crux_cli_commands_script}"
    "@${crux_cli_commands_arguments_file}")

# The inputs and the two places are those of Zephyr's own check_init_priorities.py. On native_sim zephyr.elf
# is a relocatable file, and the image is the executable that the runner links from it. The target there runs in
# every build.
if(CONFIG_BUILD_OUTPUT_EXE)
    set(crux_cli_commands_image "${KERNEL_EXE_NAME}")
    add_custom_target(crux_cli_commands ALL
        COMMAND ${crux_cli_commands_check}
        BYPRODUCTS "${crux_cli_commands_list}"
        COMMENT "Listing and checking the commands of the image"
        VERBATIM)
    add_dependencies(crux_cli_commands native_runner_executable)
else()
    # Zephyr reads both properties before an application's CMakeLists.txt continues, so a module sets them. The
    # check is a step of the final link, so no other target uses the image before it. The ELF, .hex and .bin files
    # of a refused image stay in the build folder and must not be used.
    set(crux_cli_commands_image "${KERNEL_ELF_NAME}")
    set_property(GLOBAL APPEND PROPERTY extra_post_build_commands
        COMMAND ${crux_cli_commands_check})
    set_property(GLOBAL APPEND PROPERTY extra_post_build_byproducts "${crux_cli_commands_list}")
endif()

set_property(GLOBAL APPEND PROPERTY CRUX_CLI_COMMANDS_ARGUMENTS
    --elf "${ZEPHYR_BINARY_DIR}/${crux_cli_commands_image}"
    --map "${ZEPHYR_BINARY_DIR}/${KERNEL_MAP_NAME}"
    --compile-commands "${CMAKE_BINARY_DIR}/compile_commands.json"
    --crux-root "${crux_cli_commands_root}"
    --output "${crux_cli_commands_list}"
    --tokens-max "${CONFIG_CRUX_CLI_TOKENS_MAX}")
if(CONFIG_CRUX_SSH_CLI)
    set_property(GLOBAL APPEND PROPERTY CRUX_CLI_COMMANDS_ARGUMENTS --ssh)
endif()

# Runs at the end of the application's CMakeLists.txt, when every library is declared.
#
# Zephyr links the libraries of ZEPHYR_LIBS whole, and reads that list before the application continues. A
# library that the application adds later is on the list and not in the link, so its records are lost without
# a message from the linker. The check gets the whole list and refuses such a record.
#
# LINK_DEPENDS makes the final link, and the check with it, run again when an input of the check changes: a
# library, an argument or the script. A late library is no input of the link by itself, and add_dependencies()
# only orders the two. Zephyr uses the property for the linker script of the same target.
function(crux_cli_commands_finish)
    get_property(script GLOBAL PROPERTY CRUX_CLI_COMMANDS_SCRIPT)
    get_property(arguments_file GLOBAL PROPERTY CRUX_CLI_COMMANDS_ARGUMENTS_FILE)
    get_property(arguments GLOBAL PROPERTY CRUX_CLI_COMMANDS_ARGUMENTS)
    get_property(libraries GLOBAL PROPERTY ZEPHYR_LIBS)
    set(image ${logical_target_for_zephyr_elf})
    set_property(TARGET ${image} APPEND PROPERTY LINK_DEPENDS "${script}" "${arguments_file}")
    foreach(library IN LISTS libraries)
        if(NOT TARGET ${library})
            continue()
        endif()
        get_target_property(type ${library} TYPE)
        get_target_property(excluded ${library} EXCLUDE_FROM_ALL)
        if(NOT type STREQUAL "STATIC_LIBRARY" OR excluded)
            continue()
        endif()
        list(APPEND arguments --library "$<TARGET_FILE:${library}>")
        set_property(TARGET ${image} APPEND PROPERTY LINK_DEPENDS "$<TARGET_FILE:${library}>")
        get_target_property(imported ${library} IMPORTED)
        if(NOT imported)
            add_dependencies(${image} ${library})
        endif()
    endforeach()
    list(JOIN arguments "\n" arguments)
    file(GENERATE OUTPUT "${arguments_file}" CONTENT "${arguments}\n")
endfunction()
# CMake expands the arguments of a deferred call when it runs, so the paths go through properties.
set_property(GLOBAL PROPERTY CRUX_CLI_COMMANDS_SCRIPT "${crux_cli_commands_script}")
set_property(GLOBAL PROPERTY CRUX_CLI_COMMANDS_ARGUMENTS_FILE "${crux_cli_commands_arguments_file}")
cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL crux_cli_commands_finish)
