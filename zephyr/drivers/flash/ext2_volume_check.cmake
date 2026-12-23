# SPDX-License-Identifier: Apache-2.0
# Refuse an ext2 volume on the disk under a crux,flash-disk device. ext2 takes the disk that the disk-name of
# its entry gives and not a partition of the device, and its mount can format.
#
# The check reads the enabled zephyr,fstab,ext2 entries of the devicetree. It cannot see a volume that code
# mounts without an entry.
if(CONFIG_FILE_SYSTEM_EXT2)
    dt_comp_path(crux_flash_disks COMPATIBLE "crux,flash-disk")
    dt_comp_path(crux_ext2_volumes COMPATIBLE "zephyr,fstab,ext2")
    foreach(crux_flash_disk IN LISTS crux_flash_disks)
        dt_node_has_status(crux_enabled PATH "${crux_flash_disk}" STATUS okay)
        if(NOT crux_enabled)
            continue()
        endif()
        dt_prop(crux_disk PATH "${crux_flash_disk}" PROPERTY "disk-name")
        foreach(crux_ext2_volume IN LISTS crux_ext2_volumes)
            dt_node_has_status(crux_enabled PATH "${crux_ext2_volume}" STATUS okay)
            dt_prop(crux_ext2_disk PATH "${crux_ext2_volume}" PROPERTY "disk-name")
            if(crux_enabled AND "${crux_ext2_disk}" STREQUAL "${crux_disk}")
                message(FATAL_ERROR "The ext2 volume ${crux_ext2_volume} is on the disk ${crux_disk} of the "
                    "flash device ${crux_flash_disk}. ext2 takes the disk and not a partition, so it can "
                    "cover the partitions of that device. Put the volume on another disk, or use a file "
                    "system on a partition of its own.")
            endif()
        endforeach()
    endforeach()
endif()
