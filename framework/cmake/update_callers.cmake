# SPDX-License-Identifier: Apache-2.0
# The check that no product code of the image calls the update agent (scripts/framework/check_update_callers.py),
# in every framework image with the agent. The two places are those of the check of the commands
# (components/cli/ports/zephyr/cli_commands.cmake): a step of the final link on a board, and a target of every
# build after the runner's link on native_sim. The ELF, .hex and .bin files of a refused image stay in the build
# folder and must not be used.
get_filename_component(crux_update_callers_root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(crux_update_callers_check "${PYTHON_EXECUTABLE}"
    "${crux_update_callers_root}/scripts/framework/check_update_callers.py"
    --compile-commands "${CMAKE_BINARY_DIR}/compile_commands.json"
    --map "${ZEPHYR_BINARY_DIR}/${KERNEL_MAP_NAME}"
    --crux-root "${crux_update_callers_root}")
if(CONFIG_BUILD_OUTPUT_EXE)
    add_custom_target(crux_update_callers ALL
        COMMAND ${crux_update_callers_check}
        COMMENT "Checking that no product code calls the update agent"
        VERBATIM)
    add_dependencies(crux_update_callers native_runner_executable)
else()
    set_property(GLOBAL APPEND PROPERTY extra_post_build_commands
        COMMAND ${crux_update_callers_check})
endif()
