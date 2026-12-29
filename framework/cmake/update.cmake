# SPDX-License-Identifier: Apache-2.0

# What stops the build of an image with the update commands (CONFIG_CRUX_FRAMEWORK_UPDATE), checked at
# configuration time. Kconfig only warns about an option whose dependency is missing and leaves it out, so the
# switch has no dependency and the check is here. docs/framework/capabilities.md lists the rules.
#
# The check of product code that calls the agent runs after the link (update_callers.cmake).

# In the order of their dependencies, because Kconfig also drops what depends on a missing option, and the
# message names the first.
set(CRUX_FRAMEWORK_UPDATE_NEEDED
    "CRUX_FRAMEWORK_ACCESS:Access"
    "CRUX_FILE_SERVICE:the File service, which holds the uploaded image"
    "CRUX_CLI_CONSOLE:the serial console"
    "CRUX_FRAMEWORK_CLI_SERIAL:the serial command line"
    "CRUX_FRAMEWORK_SUPERVISION:health supervision"
    "CRUX_FRAMEWORK_REBOOT:the restart through Crux Reboot, which boots the new image"
    "CRUX_UPDATE_AGENT:the update agent"
    "CRUX_UPDATE_AGENT_MANAGEMENT:the update commands")

function(crux_framework_update_check)
    if(NOT CONFIG_CRUX_FRAMEWORK_UPDATE)
        if(CONFIG_CRUX_UPDATE_AGENT_MANAGEMENT)
            message(FATAL_ERROR "CONFIG_CRUX_UPDATE_AGENT_MANAGEMENT gives a framework image update commands that "
                                "nothing starts and no role may use: set CONFIG_CRUX_FRAMEWORK_UPDATE=y")
        endif()
        return()
    endif()
    foreach(entry IN LISTS CRUX_FRAMEWORK_UPDATE_NEEDED)
        string(REPLACE ":" ";" parts "${entry}")
        list(GET parts 0 option)
        list(GET parts 1 words)
        if(NOT CONFIG_${option})
            message(FATAL_ERROR "CONFIG_CRUX_FRAMEWORK_UPDATE needs ${words}, which this build leaves out "
                                "(CONFIG_${option} is not set)")
        endif()
    endforeach()
    math(EXPR header_size "${CONFIG_CRUX_FRAMEWORK_UPDATE_HEADER_SIZE}")
    if(header_size EQUAL 0)
        message(FATAL_ERROR "CONFIG_CRUX_FRAMEWORK_UPDATE needs the header size that the images are signed with: "
                            "CONFIG_CRUX_FRAMEWORK_UPDATE_HEADER_SIZE is 0. CONFIG_BOOTLOADER_MCUBOOT gives it")
    endif()
    # An application is healthy at the end of its stable period, so with an earlier deadline every new image
    # would go back.
    if(CONFIG_CRUX_FRAMEWORK_UPDATE_HEALTH_CONFIRM AND
       NOT CONFIG_CRUX_FRAMEWORK_UPDATE_TRIAL_DEADLINE_S GREATER CONFIG_CRUX_FRAMEWORK_STABLE_PERIOD_S)
        message(FATAL_ERROR "CONFIG_CRUX_FRAMEWORK_UPDATE_TRIAL_DEADLINE_S "
                            "(${CONFIG_CRUX_FRAMEWORK_UPDATE_TRIAL_DEADLINE_S}) must be longer than "
                            "CONFIG_CRUX_FRAMEWORK_STABLE_PERIOD_S (${CONFIG_CRUX_FRAMEWORK_STABLE_PERIOD_S}), or "
                            "no new image could be confirmed in time")
    endif()
    # The health of time synchronisation needs an answer of a server outside the device.
    foreach(option IN ITEMS CRUX_FRAMEWORK_PREREQUISITE_TIME CRUX_FRAMEWORK_DEPENDENCY_TIME)
        if(CONFIG_CRUX_FRAMEWORK_UPDATE_HEALTH_CONFIRM AND CONFIG_${option})
            message(FATAL_ERROR "CONFIG_${option} and CONFIG_CRUX_FRAMEWORK_UPDATE_HEALTH_CONFIRM exclude each "
                                "other: time synchronisation is healthy only after an answer of the time server, "
                                "so a good new image would go back while the server cannot be reached")
        endif()
    endforeach()
endfunction()
