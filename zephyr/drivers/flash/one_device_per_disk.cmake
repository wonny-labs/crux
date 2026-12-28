# SPDX-License-Identifier: Apache-2.0
# Refuse two enabled crux,flash-disk devices on one disk. Each device compares its own partitions only
# (flash_disk_layout.h), so a partition of one could cover an image slot of the other. Zephyr finds a disk by
# its exact name, so the names are compared as they are.
dt_comp_path(crux_flash_disks COMPATIBLE "crux,flash-disk")
set(crux_seen_disks "")
set(crux_seen_devices "")
foreach(crux_flash_disk IN LISTS crux_flash_disks)
    dt_node_has_status(crux_enabled PATH "${crux_flash_disk}" STATUS okay)
    if(NOT crux_enabled)
        continue()
    endif()
    dt_prop(crux_disk PATH "${crux_flash_disk}" PROPERTY "disk-name")
    list(FIND crux_seen_disks "${crux_disk}" crux_index)
    if(NOT crux_index EQUAL -1)
        list(GET crux_seen_devices ${crux_index} crux_first)
        message(FATAL_ERROR "The flash devices ${crux_first} and ${crux_flash_disk} are on the same disk, "
            "${crux_disk}. The build compares the partitions of one device only. Put all partitions of a "
            "disk under one crux,flash-disk node.")
    endif()
    list(APPEND crux_seen_disks "${crux_disk}")
    list(APPEND crux_seen_devices "${crux_flash_disk}")
endforeach()
