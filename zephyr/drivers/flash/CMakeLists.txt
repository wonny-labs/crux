# SPDX-License-Identifier: Apache-2.0
# The flash-API device over a disk. Off by default (CONFIG_CRUX_FLASH_DISK).

# The guard of the eMMC flush correction: the trailer writes of MCUboot are ordered by flush.
if(NOT CONFIG_CRUX_FLASH_DISK_READ_ONLY AND
   NOT CONFIG_CRUX_MMC_CACHE_FLUSH AND NOT CONFIG_CRUX_FLASH_DISK_FLUSH_CONTROL)
    message(FATAL_ERROR "CONFIG_CRUX_FLASH_DISK writing to an MMC disk requires "
        "CONFIG_CRUX_MMC_CACHE_FLUSH=y, because without it a disk sync does not flush the eMMC "
        "cache. Select CONFIG_CRUX_FLASH_DISK_READ_ONLY=y for a device that only reads.")
endif()

# The guards of a driver that refuses erase. They are errors here and not Kconfig dependencies: an
# unmet dependency only warns, and the build would go on with a driver that erases.
if(CONFIG_CRUX_FLASH_DISK_REFUSE_ERASE)
    if(CONFIG_CRUX_UPDATE_AGENT)
        message(FATAL_ERROR "CONFIG_CRUX_FLASH_DISK_REFUSE_ERASE excludes "
            "CONFIG_CRUX_UPDATE_AGENT: the update agent must erase.")
    endif()
    if(NOT CONFIG_IS_BOOTLOADER)
        message(FATAL_ERROR "CONFIG_CRUX_FLASH_DISK_REFUSE_ERASE is for a bootloader image only "
            "(CONFIG_IS_BOOTLOADER=y).")
    endif()
    if(CONFIG_CRUX_FLASH_DISK_READ_ONLY)
        message(FATAL_ERROR "CONFIG_CRUX_FLASH_DISK_REFUSE_ERASE excludes "
            "CONFIG_CRUX_FLASH_DISK_READ_ONLY: one of them allows writes and the other does not.")
    endif()
    if(CONFIG_MCUBOOT_STORAGE_WITHOUT_ERASE AND NOT CONFIG_MCUBOOT_STORAGE_WITH_ERASE)
        message(FATAL_ERROR "CONFIG_CRUX_FLASH_DISK_REFUSE_ERASE needs "
            "CONFIG_MCUBOOT_STORAGE_WITH_ERASE=y: otherwise MCUboot overwrites a slot by writes "
            "instead of erasing it.")
    endif()
endif()

# Errors for the same reason: without one of these, erase would stay refused in a recovery session, or the
# option would have no meaning.
if(CONFIG_CRUX_FLASH_DISK_ERASE_IN_RECOVERY)
    foreach(needed CONFIG_CRUX_FLASH_DISK_REFUSE_ERASE CONFIG_MCUBOOT_SERIAL CONFIG_MCUBOOT_ACTION_HOOKS)
        if(NOT ${needed})
            message(FATAL_ERROR "CONFIG_CRUX_FLASH_DISK_ERASE_IN_RECOVERY needs ${needed}=y.")
        endif()
    endforeach()
    # MCUboot's upload writes pieces of this buffer's size, and refuses a write block that is larger than it
    # (boot_serial.c, bs_upload). So 0 and every size below 512 fail too.
    set(remainder 1)
    if(CONFIG_BOOT_SERIAL_UNALIGNED_BUFFER_SIZE)
        math(EXPR remainder "${CONFIG_BOOT_SERIAL_UNALIGNED_BUFFER_SIZE} % 512")
    endif()
    if(NOT remainder EQUAL 0)
        message(FATAL_ERROR "CONFIG_CRUX_FLASH_DISK_ERASE_IN_RECOVERY needs "
            "CONFIG_BOOT_SERIAL_UNALIGNED_BUFFER_SIZE to be a multiple of 512 and not 0.")
    endif()
endif()

# The guards of the layout that need the whole devicetree: one device for a disk, and no volume that takes
# the whole disk.
include("${CMAKE_CURRENT_LIST_DIR}/one_device_per_disk.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/fat_volume_check.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/ext2_volume_check.cmake")

zephyr_library_named(crux_flash_disk)
zephyr_library_sources(flash_disk.c)
