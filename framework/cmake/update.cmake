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

# FAT takes a disk by its name and not a partition of the flash device on it, so a FAT volume on the disk of an
# update partition can cover that partition. FatFs reads the volume from the mount point after the slash (ff.c,
# get_ldnumber): the text before the first colon, in any case, is a disk name or a volume number, and a mount
# point without a colon is on volume 0. The build does not know the disk of a number, so it refuses a number.
# It reads the enabled zephyr,fstab,fatfs entries of the devicetree; a volume that code mounts without an entry
# is not seen. The update agent checks the volumes of the other file systems
# (CONFIG_CRUX_UPDATE_AGENT_DISK_VOLUME_CHECK).
function(crux_framework_update_check_fat)
    dt_comp_path(disks COMPATIBLE "crux,flash-disk")
    dt_comp_path(volumes COMPATIBLE "zephyr,fstab,fatfs")
    foreach(label slot0_partition slot1_partition crux_update_record_partition crux_update_counter_partition)
        dt_nodelabel(partition NODELABEL "${label}")
        foreach(disk IN LISTS disks)
            string(FIND "${partition}" "${disk}/" position)
            dt_node_has_status(enabled PATH "${disk}" STATUS okay)
            if(NOT position EQUAL 0 OR NOT enabled)
                continue()
            endif()
            dt_prop(name PATH "${disk}" PROPERTY "disk-name")
            string(TOUPPER "${name}" name)
            foreach(volume IN LISTS volumes)
                dt_node_has_status(enabled PATH "${volume}" STATUS okay)
                dt_prop(mount_point PATH "${volume}" PROPERTY "mount-point")
                set(on "0")
                if(mount_point MATCHES "^/([^:]*):")
                    string(TOUPPER "${CMAKE_MATCH_1}" on)
                endif()
                if(enabled AND ("${on}" STREQUAL "${name}" OR on MATCHES "^[0-9]+$"))
                    message(FATAL_ERROR "The FAT volume ${volume} (${mount_point}) is, or may be, on the disk "
                                        "${name} that holds ${label}. FAT takes the whole disk and can cover the "
                                        "partition: put the volume on another disk, by its name and a colon.")
                endif()
            endforeach()
        endforeach()
    endforeach()
endfunction()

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
    crux_framework_update_check_fat()
endfunction()
