# SPDX-License-Identifier: Apache-2.0
# The devicetree entry crux,fstab,littlefs-disk, before anything is compiled. The volume is the whole disk, so
# an entry on a disk that also has partitions stops the build, as does one that nothing would mount.
dt_comp_path(crux_lfs_candidates COMPATIBLE "crux,fstab,littlefs-disk")
set(crux_lfs_entries "")
foreach(crux_lfs_candidate IN LISTS crux_lfs_candidates)
    dt_node_has_status(crux_lfs_enabled PATH "${crux_lfs_candidate}" STATUS okay)
    if(crux_lfs_enabled)
        list(APPEND crux_lfs_entries "${crux_lfs_candidate}")
    endif()
endforeach()
list(LENGTH crux_lfs_entries crux_lfs_entry_count)
if(crux_lfs_entry_count GREATER 1)
    message(FATAL_ERROR "The image can have one volume on a whole disk, and the devicetree has "
        "${crux_lfs_entry_count} enabled crux,fstab,littlefs-disk entries: ${crux_lfs_entries}")
elseif(crux_lfs_entry_count EQUAL 1)
    set(crux_lfs_entry "${crux_lfs_entries}")
    if(NOT CONFIG_CRUX_FILE_LITTLEFS_BLK_DEV)
        message(FATAL_ERROR "${crux_lfs_entry} needs CONFIG_CRUX_FILE_LITTLEFS_BLK_DEV=y: that selection refuses "
            "FatFs, and an eMMC disk without the cache flush correction")
    endif()
    dt_prop(crux_lfs_automount PATH "${crux_lfs_entry}" PROPERTY "automount")
    if(crux_lfs_automount)
        message(FATAL_ERROR "${crux_lfs_entry} has the property automount, which nothing here honours: the "
            "framework or the application mounts the volume")
    endif()
    dt_prop(crux_lfs_disk PATH "${crux_lfs_entry}" PROPERTY "disk")
    dt_node_has_status(crux_lfs_enabled PATH "${crux_lfs_disk}" STATUS okay)
    if(NOT crux_lfs_enabled)
        message(FATAL_ERROR "The disk ${crux_lfs_disk} of ${crux_lfs_entry} is not enabled")
    endif()
    dt_prop(crux_lfs_disk_name PATH "${crux_lfs_disk}" PROPERTY "disk-name")
    dt_comp_path(crux_lfs_flash_disks COMPATIBLE "crux,flash-disk")
    foreach(crux_lfs_flash_disk IN LISTS crux_lfs_flash_disks)
        dt_node_has_status(crux_lfs_enabled PATH "${crux_lfs_flash_disk}" STATUS okay)
        dt_prop(crux_lfs_other_name PATH "${crux_lfs_flash_disk}" PROPERTY "disk-name")
        if(crux_lfs_enabled AND "${crux_lfs_other_name}" STREQUAL "${crux_lfs_disk_name}")
            message(FATAL_ERROR "${crux_lfs_entry} takes the whole disk ${crux_lfs_disk_name}, which holds the "
                "partitions of ${crux_lfs_flash_disk}, such as image slots. Give the volume a partition of that "
                "device, with a zephyr,fstab,littlefs entry")
        endif()
    endforeach()
endif()
