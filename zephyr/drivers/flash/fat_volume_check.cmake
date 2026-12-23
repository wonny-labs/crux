# SPDX-License-Identifier: Apache-2.0
# Refuse a FAT volume on the disk under a crux,flash-disk device. FAT takes a disk by its name and not a
# partition of the device, so it can cover the image slots and the other partitions. FatFs reads the volume
# from the mount point after the slash (ff.c, get_ldnumber): the text before the first colon, in any case and
# whatever follows it ("/MMC:", "/mmc:/sub"), is a disk name or a volume number ("/0:"), and a mount point
# without a colon ("/data") is on volume 0. The build does not know the disk of a number, so a number and a
# mount point without a colon are refused.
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
        string(TOUPPER "${crux_disk}" crux_disk_upper)
        foreach(crux_fat_volume IN LISTS crux_fat_volumes)
            dt_node_has_status(crux_enabled PATH "${crux_fat_volume}" STATUS okay)
            if(NOT crux_enabled)
                continue()
            endif()
            dt_prop(crux_mount_point PATH "${crux_fat_volume}" PROPERTY "mount-point")
            set(crux_volume "0")
            if(crux_mount_point MATCHES "^/([^:]*):")
                string(TOUPPER "${CMAKE_MATCH_1}" crux_volume)
            endif()
            if("${crux_volume}" STREQUAL "${crux_disk_upper}" OR crux_volume MATCHES "^[0-9]+$")
                message(FATAL_ERROR "The FAT volume ${crux_fat_volume} (${crux_mount_point}) is, or may be, "
                    "on the disk ${crux_disk} of the flash device ${crux_flash_disk}. FAT takes the disk and "
                    "not a partition, so it can cover the partitions of that device. Put the volume on "
                    "another disk, by its name and a colon, or use a file system on a partition of its own.")
            endif()
        endforeach()
    endforeach()
endif()
