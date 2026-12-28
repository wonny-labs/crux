# SPDX-License-Identifier: Apache-2.0
# The hooks of MCUboot that Crux implements, for a bootloader image. The CMake file of the flash-disk
# driver checks what CONFIG_CRUX_FLASH_DISK_ERASE_IN_RECOVERY needs.
zephyr_library_named(crux_boot_hooks)
zephyr_library_sources(boot_status.c)
zephyr_library_include_directories("${CMAKE_CURRENT_LIST_DIR}/../../drivers/flash")
zephyr_library_link_libraries(MCUBOOT_BOOTUTIL)
