/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Test only: the part of Zephyr that MCUboot's main.c, io.c and boot_serial.c and the hook of Crux
 * use. The test makes one file for each Zephyr header that they include, and it only includes this
 * one. test_boot_go.c holds the functions and the time.
 */
#pragma once

#include <errno.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* Zephyr: sys/util.h, toolchain.h */
#define IS_ENABLED(option) 0
#define MIN(a, b) (((a) < (b)) ? (a) : (b))
#define __ASSERT(test, ...)
#define __ASSERT_NO_MSG(test)
#define BUILD_ASSERT(test, message) _Static_assert(test, message)

/* Zephyr: devicetree.h. No log backend shares the port of the recovery. */
#define DT_HAS_CHOSEN(name) 1
#define DT_CHOSEN(name) name
#define DT_SAME_NODE(a, b) 0
#define PARTITION_EXISTS(label) 1
#define FLASH_ALIGN 8

/* The node of the retained boot mode. A test sets a size to 0 for a node without the property. */
#ifndef BOOT_MODE_PREFIX_SIZE
#define BOOT_MODE_PREFIX_SIZE 2
#endif
#ifndef BOOT_MODE_CHECKSUM_SIZE
#define BOOT_MODE_CHECKSUM_SIZE 1
#endif
#define DT_PROP_LEN_OR(node, property, otherwise) STAND_IN_PROPERTY(node, property##_length)
#define DT_PROP_OR(node, property, otherwise) STAND_IN_PROPERTY(node, property)
#define STAND_IN_PROPERTY(node, property) STAND_IN_PROPERTY_OF(node, property)
#define STAND_IN_PROPERTY_OF(node, property) STAND_IN_##node##_##property
#define STAND_IN_zephyr_boot_mode_prefix_length BOOT_MODE_PREFIX_SIZE
#define STAND_IN_zephyr_boot_mode_checksum BOOT_MODE_CHECKSUM_SIZE

/* Zephyr: kernel.h */
typedef struct {
    int64_t ms;
} k_timeout_t;
#define K_MSEC(time) ((k_timeout_t){.ms = (time)})
#define K_SECONDS(time) K_MSEC((time) * 1000)
int32_t k_sleep(k_timeout_t timeout);
void k_busy_wait(uint32_t us);
void k_cpu_idle(void);
uint32_t k_uptime_get_32(void);

/* Zephyr: sys/byteorder.h, on a little-endian host */
#define sys_be16_to_cpu(value) __builtin_bswap16(value)
#define sys_cpu_to_be16(value) __builtin_bswap16(value)

/* Zephyr: sys/crc.h, sys/base64.h. The raw protocol of the test does not call them. */
uint16_t crc16_itu_t(uint16_t seed, const uint8_t *data, size_t size);
int base64_encode(uint8_t *to, size_t to_size, size_t *used, const uint8_t *from, size_t size);
int base64_decode(uint8_t *to, size_t to_size, size_t *used, const uint8_t *from, size_t size);

/* Zephyr: sys/reboot.h */
#define SYS_REBOOT_COLD 1
void sys_reboot(int type) __attribute__((noreturn));

/* Zephyr: drivers/hwinfo.h, with its values */
#define RESET_SOFTWARE (1u << 1)
#define RESET_POR (1u << 3)
#define RESET_WATCHDOG (1u << 4)
int hwinfo_get_reset_cause(uint32_t *cause);
int hwinfo_get_supported_reset_cause(uint32_t *supported);

/* Zephyr: retention/bootmode.h, with its values */
enum BOOT_MODE_TYPES {
    BOOT_MODE_TYPE_NORMAL = 0x00,
    BOOT_MODE_TYPE_BOOTLOADER,
};
int bootmode_check(uint8_t boot_mode);
int bootmode_set(uint8_t boot_mode);
int bootmode_clear(void);
