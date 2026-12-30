/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Test only: RAM load with revert and serial recovery, one image. The hardening level comes from
 * the command line. There is no signature, so MCUboot accepts an image by its SHA-256. It reads the
 * image in the same way for both checks.
 */
#pragma once

#define MCUBOOT_RAM_LOAD 1
#define MCUBOOT_RAM_LOAD_REVERT 1
#define MCUBOOT_SERIAL
#define MCUBOOT_IMAGE_NUMBER 1
#define MCUBOOT_BOOT_MAX_ALIGN 8
#define MCUBOOT_MAX_IMG_SECTORS 16
#define MCUBOOT_USE_TINYCRYPT 1
#define MCUBOOT_USE_FLASH_AREA_GET_SECTORS 1
#define MCUBOOT_WATCHDOG_FEED()                                                                    \
    do {                                                                                           \
    } while (0)
#define MCUBOOT_CPU_IDLE()                                                                         \
    do {                                                                                           \
    } while (0)
