# SPDX-License-Identifier: Apache-2.0
# The devicetree entry crux,fstab,reliance-edge, before anything is compiled. The volume lies on the disk that
# holds the image slots, so an entry that the checks of the crux,flash-disk device do not cover stops the
# build. That device checks that no two of its enabled partitions share a byte (zephyr/drivers/flash), which
# keeps the volume away from the slots and from the partitions of the update agent. An image without an entry
# is checked in fstab.c.
dt_comp_path(crux_red_candidates COMPATIBLE "crux,fstab,reliance-edge")
set(crux_red_entries "")
foreach(crux_red_candidate IN LISTS crux_red_candidates)
    dt_node_has_status(crux_red_enabled PATH "${crux_red_candidate}" STATUS okay)
    if(crux_red_enabled)
        list(APPEND crux_red_entries "${crux_red_candidate}")
    endif()
endforeach()
list(LENGTH crux_red_entries crux_red_entry_count)
if(crux_red_entry_count GREATER 1)
    message(FATAL_ERROR "The adapter serves one volume, and the devicetree has ${crux_red_entry_count} enabled "
        "crux,fstab,reliance-edge entries: ${crux_red_entries}")
elseif(crux_red_entry_count EQUAL 1)
    set(crux_red_entry "${crux_red_entries}")
    if(NOT CONFIG_CRUX_FLASH_DISK)
        message(FATAL_ERROR "${crux_red_entry} needs CONFIG_CRUX_FLASH_DISK=y: the driver of the crux,flash-disk "
            "device checks that the partition of the volume overlaps no other partition")
    endif()
    dt_prop(crux_red_partition PATH "${crux_red_entry}" PROPERTY "partition")
    dt_comp_path(crux_red_flash_disks COMPATIBLE "crux,flash-disk")
    set(crux_red_on_flash_disk FALSE)
    string(REGEX REPLACE "/partitions/[^/]+$" "" crux_red_flash_disk "${crux_red_partition}")
    list(FIND crux_red_flash_disks "${crux_red_flash_disk}" crux_red_found)
    if(NOT crux_red_found EQUAL -1)
        dt_node_has_status(crux_red_disk_enabled PATH "${crux_red_flash_disk}" STATUS okay)
        dt_node_has_status(crux_red_partition_enabled PATH "${crux_red_partition}" STATUS okay)
        if(crux_red_disk_enabled AND crux_red_partition_enabled)
            set(crux_red_on_flash_disk TRUE)
        endif()
    endif()
    if(NOT crux_red_on_flash_disk)
        message(FATAL_ERROR "The partition ${crux_red_partition} of ${crux_red_entry} is not a partition of an "
            "enabled crux,flash-disk device: it has to be an enabled child of the partitions node of that device")
    endif()
    # The overlap check cannot see a volume that is exactly a slot. MCUboot, Zephyr and the update agent find
    # their partitions by node label, and the image that runs is the chosen code partition. A slot with a node
    # label of its own is known only by its text label.
    dt_chosen(crux_red_reserved PROPERTY "zephyr,code-partition")
    foreach(crux_red_label IN ITEMS boot scratch crux_update_counter crux_update_record slot0_ns slot1_ns
            slot0 slot1 slot2 slot3 slot4 slot5 slot6 slot7
            slot8 slot9 slot10 slot11 slot12 slot13 slot14 slot15)
        dt_nodelabel(crux_red_labelled NODELABEL "${crux_red_label}_partition")
        list(APPEND crux_red_reserved ${crux_red_labelled})
    endforeach()
    dt_prop(crux_red_text PATH "${crux_red_partition}" PROPERTY "label")
    string(TOLOWER "${crux_red_text}" crux_red_text)
    list(FIND crux_red_reserved "${crux_red_partition}" crux_red_reserved_index)
    if(NOT crux_red_reserved_index EQUAL -1 OR
       crux_red_text MATCHES "(^|[^a-z])(image|slot|mcuboot|crux-update)([^a-z]|$)")
        message(FATAL_ERROR "The partition ${crux_red_partition} of ${crux_red_entry} is not for a file system: "
            "its node label, its label or the chosen zephyr,code-partition says that it holds an image or data of "
            "the bootloader or the update agent. Give the volume a partition of its own")
    endif()
    # Whatever its no-format says: an application can pass other mount flags, and the partition is taken.
    dt_comp_path(crux_red_littlefs_entries COMPATIBLE "zephyr,fstab,littlefs")
    foreach(crux_red_littlefs IN LISTS crux_red_littlefs_entries)
        dt_node_has_status(crux_red_littlefs_enabled PATH "${crux_red_littlefs}" STATUS okay)
        dt_prop(crux_red_littlefs_partition PATH "${crux_red_littlefs}" PROPERTY "partition")
        if(crux_red_littlefs_enabled AND crux_red_littlefs_partition STREQUAL crux_red_partition)
            message(FATAL_ERROR "${crux_red_littlefs} and ${crux_red_entry} have the same partition "
                "${crux_red_partition}, and a LittleFS mount formats a partition that holds no LittleFS. Give each "
                "file system a partition of its own")
        endif()
    endforeach()
    dt_prop(crux_red_automount PATH "${crux_red_entry}" PROPERTY "automount")
    if(crux_red_automount)
        message(FATAL_ERROR "${crux_red_entry} has the property automount, which nothing here honours: the "
            "framework or the application mounts the volume")
    endif()
    dt_reg_addr(crux_red_address PATH "${crux_red_partition}")
    dt_reg_size(crux_red_size PATH "${crux_red_partition}")
    math(EXPR crux_red_first "${crux_red_address} / 512")
    math(EXPR crux_red_count "${crux_red_size} / 512")
    # A sector count of 0 means the rest of the disk (os_bdev.c), with whatever follows the partition.
    if(crux_red_count EQUAL 0)
        message(FATAL_ERROR "The partition ${crux_red_partition} of ${crux_red_entry} is smaller than one sector")
    endif()
    if(NOT CONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_OFFSET EQUAL crux_red_first OR
       NOT CONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_COUNT EQUAL crux_red_count)
        message(FATAL_ERROR "CONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_OFFSET and _SECTOR_COUNT are "
            "${CONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_OFFSET} and ${CONFIG_CRUX_FS_RELIANCE_EDGE_SECTOR_COUNT}, and "
            "the partition of ${crux_red_entry} is ${crux_red_first} and ${crux_red_count}. Leave both out of the "
            "configuration when the entry has the node label crux_framework_storage, or set these values")
    endif()
    if(CONFIG_FS_LITTLEFS_BLK_DEV)
        message(FATAL_ERROR "CONFIG_FS_LITTLEFS_BLK_DEV is on, and LittleFS on a block device takes the whole "
            "disk, with the partition of ${crux_red_entry} and the image slots. Turn it off")
    endif()
endif()
