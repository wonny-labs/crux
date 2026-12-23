# SPDX-License-Identifier: Apache-2.0
# Refuse a FAT volume on the disk under a crux,flash-disk device. FAT takes a disk by its name and not a
# partition of the device, so it can cover the image slots and the other partitions. FatFs finds the disk by
# the mount point after the slash, in any case ("/MMC:"), or by its place in FatFs's list of volumes ("/0:").
# The build does not know the disk of a number, so a number is refused.
#
# The check reads the enabled zephyr,fstab,fatfs entries of the devicetree. It cannot see a volume that code
# mounts without an entry.
if(CONFIG_FAT_FILESYSTEM_ELM)
    dt_comp_path(crux_flash_disks COMPATIBLE "crux,flash-disk")
    dt_comp_path(crux_fat_volumes COMPATIBLE "zephyr,fstab,fatfs")
    foreach(crux_flash_disk IN LISTS crux_flash_disks)
        dt_node_has_status(crux_enabled PATH "${crux_flash_disk}" STATUS okay)
        if(NOT crux_enabled)
            continue()
        endif()
        dt_prop(crux_disk PATH "${crux_flash_disk}" PROPERTY "disk-name")
        string(TOUPPER "/${crux_disk}:" crux_disk_mount_point)
        foreach(crux_fat_volume IN LISTS crux_fat_volumes)
            dt_node_has_status(crux_enabled PATH "${crux_fat_volume}" STATUS okay)
            if(NOT crux_enabled)
                continue()
            endif()
            dt_prop(crux_mount_point PATH "${crux_fat_volume}" PROPERTY "mount-point")
            string(TOUPPER "${crux_mount_point}" crux_upper)
            if(crux_upper STREQUAL crux_disk_mount_point OR crux_upper MATCHES "^/[0-9]+:")
                message(FATAL_ERROR "The FAT volume ${crux_fat_volume} (${crux_mount_point}) is, or may be, "
                    "on the disk ${crux_disk} of the flash device ${crux_flash_disk}. FAT takes the disk and "
                    "not a partition, so it can cover the partitions of that device. Put the volume on "
                    "another disk, by its name, or use a file system on a partition of its own.")
            endif()
        endforeach()
    endforeach()
endif()
