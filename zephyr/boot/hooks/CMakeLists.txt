# SPDX-License-Identifier: Apache-2.0
# The hooks of MCUboot that Crux implements, for a bootloader image. The CMake file of the flash-disk
# driver checks what CONFIG_CRUX_FLASH_DISK_ERASE_IN_RECOVERY needs.

# Errors here and not Kconfig dependencies: an unmet dependency only warns, and the build would go on
# with a bootloader that stops, or waits without a limit, when it finds no image.
if(CONFIG_CRUX_BOOT_RESTART_WITHOUT_IMAGE)
    set(needs CONFIG_IS_BOOTLOADER CONFIG_BOOT_RAM_LOAD CONFIG_BOOT_GO_HOOKS CONFIG_REBOOT)
    if(CONFIG_MCUBOOT_SERIAL)
        list(APPEND needs CONFIG_HWINFO CONFIG_BOOT_SERIAL_BOOT_MODE CONFIG_BOOT_SERIAL_NO_APPLICATION)
        if(NOT CONFIG_BOOT_SERIAL_INACTIVITY_TIMEOUT GREATER 0)
            message(FATAL_ERROR "CONFIG_CRUX_BOOT_RESTART_WITHOUT_IMAGE needs "
                "CONFIG_BOOT_SERIAL_INACTIVITY_TIMEOUT above 0.")
        endif()
    endif()
    foreach(needed IN LISTS needs)
        if(NOT ${needed})
            message(FATAL_ERROR "CONFIG_CRUX_BOOT_RESTART_WITHOUT_IMAGE needs ${needed}=y.")
        endif()
    endforeach()
endif()

if(CONFIG_CRUX_BOOT_WATCHDOG)
    foreach(needed IN ITEMS CONFIG_IS_BOOTLOADER CONFIG_WATCHDOG
            CONFIG_BOOT_WATCHDOG_INSTALL_TIMEOUT_AT_BOOT)
        if(NOT ${needed})
            message(FATAL_ERROR "CONFIG_CRUX_BOOT_WATCHDOG needs ${needed}=y.")
        endif()
    endforeach()
    # The counter of the i.MX WDOG block has 8 bits and counts half seconds. The lower limit is ten times
    # the second that boot_go.c sleeps between two feeds.
    set(timeout "${CONFIG_BOOT_WATCHDOG_TIMEOUT_MS}")
    math(EXPR part "${timeout} % 500")
    if(timeout LESS 10000 OR timeout GREATER 128000 OR NOT part EQUAL 0)
        message(FATAL_ERROR "CONFIG_BOOT_WATCHDOG_TIMEOUT_MS must be 10000 to 128000 in steps of 500, "
            "not ${timeout}, with CONFIG_CRUX_BOOT_WATCHDOG=y.")
    endif()
endif()

zephyr_library_named(crux_boot_hooks)
if(CONFIG_CRUX_FLASH_DISK_ERASE_IN_RECOVERY)
    zephyr_library_sources(boot_status.c)
    zephyr_library_include_directories("${CMAKE_CURRENT_LIST_DIR}/../../drivers/flash")
endif()
if(CONFIG_CRUX_BOOT_RESTART_WITHOUT_IMAGE)
    zephyr_library_sources(boot_go.c)
endif()
if(CONFIG_CRUX_BOOT_WATCHDOG)
    zephyr_library_sources(boot_watchdog.c)
endif()
zephyr_library_link_libraries(MCUBOOT_BOOTUTIL)
