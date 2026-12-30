/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Stand-ins for the parts of Zephyr that zephyr/drivers/flash/flash_disk.c and
 * zephyr/boot/hooks/boot_status.c use: two crux,flash-disk devices without partitions, on the disks
 * "MMC" and "SECOND". The test program supplies the disks.
 */
#ifndef STAND_IN_H
#define STAND_IN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

/* sys/util.h and toolchain.h */
#define ARG_UNUSED(x) (void)(x)
#define ARRAY_SIZE(array) (sizeof(array) / sizeof((array)[0]))
#undef MIN
#undef MAX
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define DIV_ROUND_UP(n, d) (((n) + (d) - 1) / (d))
#define IS_ALIGNED(value, align) (((value) % (align)) == 0)
#undef __aligned
#define __aligned(n) __attribute__((aligned(n)))
#define BUILD_ASSERT(expr, msg) _Static_assert(expr, msg)
/* 1 for an option that is defined as 1, else 0, as Zephyr's macro of this name. */
#define IS_ENABLED(option) STAND_IN_ENABLED_1(option)
#define STAND_IN_ENABLED_1(value) STAND_IN_ENABLED_2(STAND_IN_IS_##value)
#define STAND_IN_ENABLED_2(value) STAND_IN_ENABLED_3(value)
#define STAND_IN_IS_1 0, 1
#define STAND_IN_ENABLED_3(...) STAND_IN_ENABLED_4(__VA_ARGS__, 0, 0)
#define STAND_IN_ENABLED_4(first, second, ...) (second)
/* No node exists that a condition of the driver asks for. */
#define COND_CODE_1(flag, if_1, otherwise) STAND_IN_DEBRACKET otherwise
#define STAND_IN_DEBRACKET(...) __VA_ARGS__

/* logging/log.h */
#define LOG_MODULE_REGISTER(name, level) _Static_assert(1, "")
#define LOG_ERR(...) stand_in_log(__VA_ARGS__)
#define LOG_WRN(...) stand_in_log(__VA_ARGS__)
#define LOG_INF(...) stand_in_log(__VA_ARGS__)
__attribute__((format(printf, 1, 2))) static inline void stand_in_log(const char *format, ...)
{
    (void)format;
}

/* kernel.h: one thread, so a lock has nothing to do. */
struct k_mutex {
    int unused;
};
#define K_FOREVER 0
#define k_mutex_init(mutex) (void)(mutex)
#define k_mutex_lock(mutex, timeout) (void)(mutex)
#define k_mutex_unlock(mutex) (void)(mutex)

/* device.h and devicetree.h */
struct device {
    const void *config;
    void *data;
    const void *api;
    int (*init)(const struct device *dev);
};
extern const struct device stand_in_flash_disk_0;
extern const struct device stand_in_flash_disk_1;
#define DEVICE_API(type, name) const struct type##_driver_api name
#define DEVICE_DT_GET(node_id) (&stand_in_flash_disk_##node_id)
#define DEVICE_DT_INST_DEFINE(n, init_, pm, data_, config_, level, priority, api_)                 \
    const struct device stand_in_flash_disk_##n = {                                                \
        .config = (config_), .data = (data_), .api = (api_), .init = (init_)}
#define DT_INST_FOREACH_STATUS_OKAY(fn) fn(0) fn(1)
#define DT_FOREACH_STATUS_OKAY(compat, fn) STAND_IN_NODES_##compat(fn)
#define STAND_IN_NODES_crux_flash_disk(fn) fn(0) fn(1)
#define DT_INST_PROP(n, property) STAND_IN_##property##_##n
#define STAND_IN_disk_name_0 "MMC"
#define STAND_IN_disk_name_1 "SECOND"
#define STAND_IN_write_block_size_0 512
#define STAND_IN_write_block_size_1 512
#define STAND_IN_erase_block_size_0 4096
#define STAND_IN_erase_block_size_1 4096

/* drivers/flash.h */
struct flash_parameters {
    size_t write_block_size;
    uint8_t erase_value;
};
struct flash_driver_api {
    int (*read)(const struct device *dev, off_t offset, void *data, size_t len);
    int (*write)(const struct device *dev, off_t offset, const void *data, size_t len);
    int (*erase)(const struct device *dev, off_t offset, size_t size);
    const struct flash_parameters *(*get_parameters)(const struct device *dev);
    int (*get_size)(const struct device *dev, uint64_t *size);
};

/* drivers/disk.h and storage/disk_access.h */
#define DISK_IOCTL_GET_SECTOR_COUNT 1
#define DISK_IOCTL_GET_SECTOR_SIZE 2
#define DISK_IOCTL_CTRL_SYNC 5
int disk_access_init(const char *disk);
int disk_access_read(const char *disk, uint8_t *data, uint32_t sector, uint32_t count);
int disk_access_write(const char *disk, const uint8_t *data, uint32_t sector, uint32_t count);
int disk_access_ioctl(const char *disk, uint8_t command, void *value);

#endif
