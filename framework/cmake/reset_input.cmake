# SPDX-License-Identifier: Apache-2.0

# What stops the build of an image with the reset record (CONFIG_CRUX_FRAMEWORK_RESET_RECORD) or the reset
# input (CONFIG_CRUX_FRAMEWORK_RESET_INPUT), checked at configuration time as in update.cmake.
# docs/framework/capabilities.md lists the rules.

# In the order of their dependencies, because Kconfig also drops what depends on a missing option, and the
# message names the first.
set(CRUX_FRAMEWORK_RESET_INPUT_NEEDED
    "CRUX_FRAMEWORK_ACCESS:Access"
    "CRUX_FRAMEWORK_SUPERVISION:health supervision, whose watchdog covers the reset"
    "CRUX_FRAMEWORK_STORAGE_KEEP:a volume that is kept, because a formatted one has nothing to reset")

function(crux_framework_reset_input_check)
    if(CONFIG_CRUX_FRAMEWORK_RESET_INPUT)
        foreach(entry IN LISTS CRUX_FRAMEWORK_RESET_INPUT_NEEDED)
            string(REPLACE ":" ";" parts "${entry}")
            list(GET parts 0 option)
            list(GET parts 1 words)
            if(NOT CONFIG_${option})
                message(FATAL_ERROR "CONFIG_CRUX_FRAMEWORK_RESET_INPUT needs ${words}, which this build leaves "
                                    "out (CONFIG_${option} is not set)")
            endif()
        endforeach()
        if(NOT CONFIG_CRUX_FRAMEWORK_RESET_RECORD)
            message(FATAL_ERROR "CONFIG_CRUX_FRAMEWORK_RESET_INPUT needs the reset record: give the device a "
                                "flash partition with the devicetree label crux_framework_reset_record")
        endif()
    endif()
    # Without the flash map the image could not read the record, and would mount and format unchecked.
    if(CONFIG_CRUX_FRAMEWORK_RESET_RECORD)
        foreach(option IN ITEMS FLASH_MAP FLASH_PAGE_LAYOUT)
            if(NOT CONFIG_${option})
                message(FATAL_ERROR "The partition crux_framework_reset_record needs Zephyr's flash map with the "
                                    "page layout (CONFIG_${option} is not set)")
            endif()
        endforeach()
    endif()
endfunction()
