/* SPDX-License-Identifier: Apache-2.0 */
/*
 * A flash-API device over a disk_access disk. Prototype: it lets a Zephyr flash map, and so
 * MCUboot's port, read and write image slots in the user area of an eMMC. See
 * docs/boot-emmc-backend-prototype.md for what it is for and what is decided and what is not.
 *
 * What the trailer replay of docs/evidence/boot-emmc/trailer-replay shows in its models, and this
 * driver does about it:
 *  - Erase is emulated by writing 0xFF over whole pages, and the device reports an erase value of
 *    0xFF. A medium that reads 0x00 when erased would otherwise make MCUboot's trailer read as bad.
 *  - Every write and erase call is flushed before it returns, one flush for the call. A multi-page
 *    erase goes upwards and is flushed once after its first chunk as well, so that the page with
 *    an image header is erased on the medium before the pages that hold the trailer. A write or
 *    erase that is not flushed may be lost or reordered by the device cache, and MCUboot orders
 *    its trailer writes by assuming that a returned write is durable.
 *  - A failed command, or a failed flush, fails the call with -EIO, and a failed command is not
 *    followed by a flush, so a call is acknowledged only when its data is on the medium. A call
 *    that fails part way leaves its range undefined: the chunks before the failure may be on the
 *    medium, or held in the cache until a later flush. A caller treats the range as unwritten.
 *  - A write block is one 512-byte sector, and offsets and lengths that are not whole write
 *    blocks, or leave the device, are refused before any command is issued.
 *  - Partitions must start and end on a page of the layout, must not overlap and have no
 *    subpartitions, and a disk has one device only, checked at build time.
 *  - CONFIG_CRUX_FLASH_DISK_REFUSE_ERASE, for a bootloader image only, refuses every erase with
 *    -ENOTSUP and one warning, issues no command for it, and still writes. It keeps the images in
 *    place: MCUboot skips a slot that it cannot start, and only the update agent erases a slot.
 *    The device still reports explicit erase, because bootutil overwrites a slot by writes on a
 *    device that does not.
 *  - CONFIG_CRUX_FLASH_DISK_ERASE_IN_RECOVERY adds one exception to that: after
 *    crux_flash_disk_allow_erase() the device erases until the next restart. MCUboot's status hook
 *    calls it when a serial recovery session starts (zephyr/boot/hooks/boot_status.c).
 *  - CONFIG_CRUX_FLASH_DISK_BOOT_PROTECTION reads the write protection of the eMMC boot partitions
 *    once at init, with one read command, and keeps it. A failed read is kept as unreadable
 *    and does not fail init.
 *
 * Nothing here is evidence about an eMMC device: the tests run it on native_sim against a model.
 */
#define DT_DRV_COMPAT crux_flash_disk

#include "flash_disk_layout.h"
#include "flash_disk_recovery.h"

#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <zephyr/device.h>
#include <zephyr/drivers/disk.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/storage/disk_access.h>
#include <zephyr/sys/util.h>

#if defined(CONFIG_CRUX_FLASH_DISK_BOOT_PROTECTION)
#include "flash_disk_boot_protection.h"

#include <zephyr/drivers/sdhc.h>
#include <zephyr/sd/sd_spec.h>
#include <zephyr/sys/byteorder.h>
#endif

#if defined(CONFIG_CRUX_FLASH_DISK_REFUSE_ERASE) &&                                                \
    (defined(CONFIG_BOOT_RAM_LOAD_REVERT) || defined(CONFIG_BOOT_DIRECT_XIP_REVERT))
/* The compiler checks this, because no Kconfig symbol says whether NDEBUG is defined: a HAL module
 * or the image defines it for every source of the image. It sees this file's flags only. */
#ifndef NDEBUG
#error "CONFIG_CRUX_FLASH_DISK_REFUSE_ERASE needs NDEBUG: bootutil asserts the erase result"
#endif
#endif

LOG_MODULE_REGISTER(crux_flash_disk, CONFIG_FLASH_LOG_LEVEL);

#define SECTOR_SIZE 512U
#define ERASE_VALUE 0xFFU
#define BUFFER_BYTES ((size_t)CONFIG_CRUX_FLASH_DISK_BUFFER_SECTORS * SECTOR_SIZE)

#ifdef CONFIG_SDHC_BUFFER_ALIGNMENT
#define BUFFER_ALIGN MAX(CONFIG_SDHC_BUFFER_ALIGNMENT, 32)
#else
#define BUFFER_ALIGN 32
#endif

struct flash_disk_config {
    const char *disk_name;
    uint32_t page_size;
    const uint64_t *partition_ends; /* byte offset of the end of each partition, from devicetree */
    size_t partition_count;
};

struct flash_disk_data {
    struct k_mutex lock;
    uint32_t sector_count;
#if defined(CONFIG_CRUX_FLASH_DISK_ERASE_IN_RECOVERY)
    bool erase_allowed; /* false at every start; only crux_flash_disk_allow_erase() sets it */
#endif
#if defined(CONFIG_CRUX_FLASH_DISK_BOOT_PROTECTION)
    enum crux_flash_disk_boot_protection boot_protection;
#endif
#if defined(CONFIG_FLASH_PAGE_LAYOUT)
    struct flash_pages_layout layout;
#endif
    uint8_t buffer[BUFFER_BYTES] __aligned(BUFFER_ALIGN);
};

static const struct flash_parameters flash_disk_parameters = {
    .write_block_size = SECTOR_SIZE,
    .erase_value = ERASE_VALUE,
};

static uint64_t device_size(const struct flash_disk_data *data)
{
    return (uint64_t)data->sector_count * SECTOR_SIZE;
}

/* Overflow-safe: offset + len is never computed. */
static bool in_range(const struct flash_disk_data *data, off_t offset, size_t len)
{
    uint64_t size = device_size(data);

    return offset >= 0 && (uint64_t)offset <= size && (uint64_t)len <= size - (uint64_t)offset;
}

static int flush(const struct flash_disk_config *config)
{
    if (IS_ENABLED(CONFIG_CRUX_FLASH_DISK_FLUSH_CONTROL)) {
        return 0;
    }
    int rc = disk_access_ioctl(config->disk_name, DISK_IOCTL_CTRL_SYNC, NULL);

    if (rc != 0) {
        LOG_ERR("cache flush failed disk=%s err=%d", config->disk_name, rc);
        return -EIO;
    }
    return 0;
}

static int flash_disk_read(const struct device *dev, off_t offset, void *out, size_t len)
{
    const struct flash_disk_config *config = dev->config;
    struct flash_disk_data *data = dev->data;
    uint8_t *dest = out;
    uint64_t pos = (uint64_t)offset; /* off_t may be 32 bits on a target: never advance it */
    int rc = 0;

    if (!in_range(data, offset, len)) {
        return -EINVAL;
    }
    if (len == 0U) {
        return 0;
    }

    k_mutex_lock(&data->lock, K_FOREVER);
    while (len > 0U) {
        uint32_t sector = (uint32_t)(pos / SECTOR_SIZE);
        size_t head = (size_t)(pos % SECTOR_SIZE);
        size_t chunk;

        if (head == 0U && len >= SECTOR_SIZE && IS_ALIGNED((uintptr_t)dest, BUFFER_ALIGN)) {
            size_t sectors = MIN(len / SECTOR_SIZE, CONFIG_CRUX_FLASH_DISK_DIRECT_SECTORS);

            int read_rc = disk_access_read(config->disk_name, dest, sector, sectors);

            if (read_rc != 0) {
                LOG_ERR("read command failed disk=%s sector=%u err=%d", config->disk_name,
                        (unsigned int)sector, read_rc);
                rc = -EIO;
                break;
            }
            chunk = sectors * SECTOR_SIZE;
        } else {
            size_t sectors = MIN(DIV_ROUND_UP(head + len, SECTOR_SIZE),
                                 (size_t)CONFIG_CRUX_FLASH_DISK_BUFFER_SECTORS);

            int read_rc = disk_access_read(config->disk_name, data->buffer, sector, sectors);

            if (read_rc != 0) {
                LOG_ERR("read command failed disk=%s sector=%u err=%d", config->disk_name,
                        (unsigned int)sector, read_rc);
                rc = -EIO;
                break;
            }
            chunk = MIN(len, sectors * SECTOR_SIZE - head);
            memcpy(dest, &data->buffer[head], chunk);
        }
        dest += chunk;
        pos += chunk;
        len -= chunk;
    }
    k_mutex_unlock(&data->lock);
    return rc;
}

/* Writes `len` bytes at a sector offset, from `source`, or the erase value if it is NULL. The
 * caller holds the lock and has checked the range and the alignment. With `flush_first`, the cache
 * is flushed after the first chunk when more follow: an erase goes upwards from the start, so that
 * the first page, which holds an image header, is erased on the medium before the pages that hold
 * its trailer. */
static int write_sectors(const struct flash_disk_config *config, struct flash_disk_data *data,
                         uint64_t offset, const uint8_t *source, size_t len, bool flush_first)
{
    bool first = true;

    while (len > 0U) {
        size_t chunk = MIN(len, BUFFER_BYTES);

        if (source != NULL) {
            memcpy(data->buffer, source, chunk);
            source += chunk;
        } else {
            memset(data->buffer, ERASE_VALUE, chunk);
        }
        int write_rc =
            disk_access_write(config->disk_name, data->buffer, (uint32_t)(offset / SECTOR_SIZE),
                              (uint32_t)(chunk / SECTOR_SIZE));

        if (write_rc != 0) {
            LOG_ERR("write command failed disk=%s offset_bytes=%lld err=%d", config->disk_name,
                    (long long)offset, write_rc);
            return -EIO;
        }
        offset += chunk;
        len -= chunk;
        if (first && flush_first && len > 0U && flush(config) != 0) {
            return -EIO;
        }
        first = false;
    }
    return 0;
}

static int flash_disk_write(const struct device *dev, off_t offset, const void *source, size_t len)
{
    const struct flash_disk_config *config = dev->config;
    struct flash_disk_data *data = dev->data;
    int rc;

    if (IS_ENABLED(CONFIG_CRUX_FLASH_DISK_READ_ONLY)) {
        return -ENOTSUP;
    }
    if (source == NULL || len == 0U || !in_range(data, offset, len) ||
        ((uint64_t)offset % SECTOR_SIZE) != 0U || (len % SECTOR_SIZE) != 0U) {
        return -EINVAL;
    }

    k_mutex_lock(&data->lock, K_FOREVER);
    rc = write_sectors(config, data, (uint64_t)offset, source, len, false);
    if (rc == 0) {
        rc = flush(config);
    }
    k_mutex_unlock(&data->lock);
    return rc;
}

#if defined(CONFIG_CRUX_FLASH_DISK_ERASE_IN_RECOVERY)
void crux_flash_disk_allow_erase(const struct device *dev)
{
    const struct flash_disk_config *config = dev->config;
    struct flash_disk_data *data = dev->data;

    data->erase_allowed = true;
    LOG_INF("erase allowed until restart disk=%s", config->disk_name);
}
#endif

#if defined(CONFIG_CRUX_FLASH_DISK_BOOT_PROTECTION)
/* Bytes of the extended CSD register, and the first revision that has BOOT_WP_STATUS. */
#define EXT_CSD_BOOT_WP_STATUS 174U /* bits 1:0 boot partition 1, bits 3:2 boot partition 2 */
#define EXT_CSD_REVISION 192U
#define EXT_CSD_SECTOR_COUNT 212U
#define REVISION_WITH_BOOT_WP_STATUS 5U
/* The values of one partition's field. 1 is protected until the next power cycle or reset, 2 for
 * good. */
#define BOOT_WP_FIELD 0x03U
#define BOOT_WP_NONE 0U
#define BOOT_WP_RESERVED 3U

BUILD_ASSERT(BUFFER_BYTES >= MMC_EXT_CSD_BYTES, "the buffer holds the register");

struct mmc_host {
    const char *disk_name;
    const struct device *sdhc;
};

#define MMC_HOST(node_id)                                                                          \
    {.disk_name = DT_PROP(node_id, disk_name), .sdhc = DEVICE_DT_GET(DT_PARENT(node_id))},

/* The last entry ends the table, which would otherwise be empty without an MMC disk. */
static const struct mmc_host mmc_hosts[] = {DT_FOREACH_STATUS_OKAY(zephyr_mmc_disk, MMC_HOST){0}};

static const struct device *mmc_host_of(const char *disk_name)
{
    for (const struct mmc_host *host = mmc_hosts; host->disk_name != NULL; host++) {
        if (strcmp(host->disk_name, disk_name) == 0) {
            return host->sdhc;
        }
    }
    return NULL;
}

/* Reads the register into the buffer. The request is the one of mmc_read_ext_csd() in Zephyr's
 * subsys/sd/mmc.c, which is static. It goes to the host controller past the lock of the card, so
 * only init may call this, where neither main() nor a static thread has started. A thread that
 * another driver starts during init must not use the disk. After a failed read, the driver of the
 * host controller may recover the bus, which writes nothing to the card. */
static int read_ext_csd(const struct device *sdhc, uint8_t *buffer)
{
    struct sdhc_command cmd = {
        .opcode = MMC_SEND_EXT_CSD,
        .response_type = SD_RSP_TYPE_R1,
        .timeout_ms = CONFIG_SD_CMD_TIMEOUT,
    };
    struct sdhc_data transfer = {
        .block_size = MMC_EXT_CSD_BYTES,
        .blocks = 1,
        .data = buffer,
        .timeout_ms = CONFIG_SD_DATA_TIMEOUT,
    };

    memset(buffer, 0, MMC_EXT_CSD_BYTES); /* a read that moves no data must not leave old bytes */
    return sdhc_request(sdhc, &cmd, &transfer);
}

static enum crux_flash_disk_boot_protection read_protection(const char *disk_name, uint8_t *buffer,
                                                            uint32_t sector_count)
{
    const struct device *sdhc = mmc_host_of(disk_name);

    if (sdhc == NULL) {
        LOG_ERR("boot protection not read: no MMC disk disk=%s", disk_name);
        return CRUX_FLASH_DISK_BOOT_PROTECTION_UNREADABLE;
    }

    int rc = read_ext_csd(sdhc, buffer);

    if (rc != 0) {
        LOG_ERR("boot protection read failed disk=%s err=%d", disk_name, rc);
        return CRUX_FLASH_DISK_BOOT_PROTECTION_UNREADABLE;
    }

    uint8_t status = buffer[EXT_CSD_BOOT_WP_STATUS];
    uint8_t area_1 = status & BOOT_WP_FIELD;
    uint8_t area_2 = (status >> 2) & BOOT_WP_FIELD;

    if (sys_get_le32(&buffer[EXT_CSD_SECTOR_COUNT]) != sector_count ||
        buffer[EXT_CSD_REVISION] < REVISION_WITH_BOOT_WP_STATUS || area_1 == BOOT_WP_RESERVED ||
        area_2 == BOOT_WP_RESERVED) {
        LOG_ERR("boot protection not understood disk=%s revision=%u status=0x%02x", disk_name,
                buffer[EXT_CSD_REVISION], status);
        return CRUX_FLASH_DISK_BOOT_PROTECTION_UNREADABLE;
    }
    return area_1 != BOOT_WP_NONE && area_2 != BOOT_WP_NONE ? CRUX_FLASH_DISK_BOOT_PROTECTION_ON
                                                            : CRUX_FLASH_DISK_BOOT_PROTECTION_OFF;
}

enum crux_flash_disk_boot_protection crux_flash_disk_boot_protection(const struct device *dev)
{
    const struct flash_disk_data *data = dev->data;

    return data->boot_protection;
}
#endif

static bool erase_refused(const struct flash_disk_data *data)
{
#if defined(CONFIG_CRUX_FLASH_DISK_ERASE_IN_RECOVERY)
    return !data->erase_allowed;
#else
    ARG_UNUSED(data);
    return IS_ENABLED(CONFIG_CRUX_FLASH_DISK_REFUSE_ERASE);
#endif
}

static int flash_disk_erase(const struct device *dev, off_t offset, size_t size)
{
    const struct flash_disk_config *config = dev->config;
    struct flash_disk_data *data = dev->data;
    int rc;

    if (IS_ENABLED(CONFIG_CRUX_FLASH_DISK_READ_ONLY)) {
        return -ENOTSUP;
    }
    if (erase_refused(data)) {
        LOG_WRN("erase refused disk=%s offset_bytes=%lld", config->disk_name, (long long)offset);
        return -ENOTSUP;
    }
    if (size == 0U || !in_range(data, offset, size) ||
        ((uint64_t)offset % config->page_size) != 0U || (size % config->page_size) != 0U) {
        return -EINVAL;
    }

    k_mutex_lock(&data->lock, K_FOREVER);
    rc = write_sectors(config, data, (uint64_t)offset, NULL, size, true);
    if (rc == 0) {
        rc = flush(config);
    }
    k_mutex_unlock(&data->lock);
    return rc;
}

static const struct flash_parameters *flash_disk_get_parameters(const struct device *dev)
{
    ARG_UNUSED(dev);
    return &flash_disk_parameters;
}

static int flash_disk_get_size(const struct device *dev, uint64_t *size)
{
    *size = device_size(dev->data);
    return 0;
}

#if defined(CONFIG_FLASH_PAGE_LAYOUT)
static void flash_disk_page_layout(const struct device *dev,
                                   const struct flash_pages_layout **layout, size_t *layout_size)
{
    struct flash_disk_data *data = dev->data;

    *layout = &data->layout;
    *layout_size = 1;
}
#endif

static int flash_disk_init(const struct device *dev)
{
    const struct flash_disk_config *config = dev->config;
    struct flash_disk_data *data = dev->data;
    uint32_t sector_size = 0;
    uint32_t sector_count = 0;
    int rc;

    k_mutex_init(&data->lock);
    data->sector_count = 0; /* every failure below leaves a device that refuses all access */
#if defined(CONFIG_CRUX_FLASH_DISK_BOOT_PROTECTION)
    data->boot_protection = CRUX_FLASH_DISK_BOOT_PROTECTION_UNREADABLE;
#endif

    rc = disk_access_init(config->disk_name);
    if (rc != 0) {
        LOG_ERR("disk init failed disk=%s err=%d", config->disk_name, rc);
        return rc;
    }
    if (disk_access_ioctl(config->disk_name, DISK_IOCTL_GET_SECTOR_COUNT, &sector_count) != 0 ||
        disk_access_ioctl(config->disk_name, DISK_IOCTL_GET_SECTOR_SIZE, &sector_size) != 0) {
        LOG_ERR("disk geometry read failed disk=%s", config->disk_name);
        return -EIO;
    }
    if (sector_size != SECTOR_SIZE || sector_count == 0U) {
        LOG_ERR("disk geometry refused disk=%s sector_size_bytes=%u sector_count=%u",
                config->disk_name, (unsigned int)sector_size, (unsigned int)sector_count);
        return -ENOTSUP;
    }
    for (size_t i = 0; i < config->partition_count; i++) {
        if (config->partition_ends[i] > (uint64_t)sector_count * SECTOR_SIZE) {
            LOG_ERR("partition past disk end refused disk=%s", config->disk_name);
            return -EINVAL;
        }
    }
    data->sector_count = sector_count;
#if defined(CONFIG_FLASH_PAGE_LAYOUT)
    data->layout.pages_size = config->page_size;
    data->layout.pages_count = (size_t)(device_size(data) / config->page_size);
#endif
#if defined(CONFIG_CRUX_FLASH_DISK_BOOT_PROTECTION)
    data->boot_protection = read_protection(config->disk_name, data->buffer, sector_count);
#endif
    return 0;
}

static DEVICE_API(flash, flash_disk_api) = {
    .read = flash_disk_read,
    .write = flash_disk_write,
    .erase = flash_disk_erase,
    .get_parameters = flash_disk_get_parameters,
    .get_size = flash_disk_get_size,
#if defined(CONFIG_FLASH_PAGE_LAYOUT)
    .page_layout = flash_disk_page_layout,
#endif
};

/* A partition starts and ends on a page, so that no erase of one slot reaches the next. It has no
 * subpartitions, which the checks below would not see. */
#define PARTITION_ON_PAGES(node_id, page)                                                          \
    BUILD_ASSERT(DT_REG_ADDR(node_id) % (page) == 0 && DT_REG_SIZE(node_id) % (page) == 0,         \
                 "partition " DT_NODE_PATH(node_id) " is not on pages of erase-block-size");       \
    BUILD_ASSERT(                                                                                  \
        DT_CHILD_NUM_STATUS_OKAY(node_id) == 0,                                                    \
        "partition " DT_NODE_PATH(node_id) " has subpartitions, which are not supported");

#define FLASH_DISK_PARTITIONS(n)                                                                   \
    COND_CODE_1(                                                                                   \
        DT_NODE_EXISTS(DT_INST_CHILD(n, partitions)),                                              \
        (DT_FOREACH_CHILD_STATUS_OKAY_VARGS(DT_INST_CHILD(n, partitions), PARTITION_ON_PAGES,      \
                                            DT_INST_PROP(n, erase_block_size))),                   \
        ())

/* No two partitions share a byte. The two loops visit a pair in both orders, and the devicetree's
 * own order of the nodes picks one of them. The macros of the loops differ, because a macro cannot
 * expand inside itself. */
#define PARTITION_PAIR_APART(node_b, node_a)                                                       \
    FLASH_DISK_PARTITIONS_APART(DT_DEP_ORD(node_a) >= DT_DEP_ORD(node_b), DT_NODE_PATH(node_a),    \
                                DT_REG_ADDR(node_a), DT_REG_SIZE(node_a), DT_NODE_PATH(node_b),    \
                                DT_REG_ADDR(node_b), DT_REG_SIZE(node_b))

#define PARTITION_APART(node_id, partitions)                                                       \
    DT_FOREACH_CHILD_STATUS_OKAY_SEP_VARGS(partitions, PARTITION_PAIR_APART, (), node_id)

#define FLASH_DISK_PARTITION_PAIRS(n)                                                              \
    COND_CODE_1(DT_NODE_EXISTS(DT_INST_CHILD(n, partitions)),                                      \
                (DT_FOREACH_CHILD_STATUS_OKAY_VARGS(DT_INST_CHILD(n, partitions), PARTITION_APART, \
                                                    DT_INST_CHILD(n, partitions))),                \
                ())

#define PARTITION_END(node_id) ((uint64_t)DT_REG_ADDR(node_id) + DT_REG_SIZE(node_id))

#define FLASH_DISK_PARTITION_ENDS(n)                                                               \
    COND_CODE_1(                                                                                   \
        DT_NODE_EXISTS(DT_INST_CHILD(n, partitions)),                                              \
        (DT_FOREACH_CHILD_STATUS_OKAY_SEP(DT_INST_CHILD(n, partitions), PARTITION_END, (, ))),     \
        (0))

#define FLASH_DISK_INIT(n)                                                                         \
    BUILD_ASSERT(DT_INST_PROP(n, erase_block_size) > 0, "erase-block-size must not be zero");      \
    BUILD_ASSERT(DT_INST_PROP(n, write_block_size) == SECTOR_SIZE,                                 \
                 "only a write block of one sector is supported");                                 \
    BUILD_ASSERT(DT_INST_PROP(n, erase_block_size) % SECTOR_SIZE == 0,                             \
                 "erase-block-size must be a multiple of the sector");                             \
    FLASH_DISK_PARTITIONS(n)                                                                       \
    FLASH_DISK_PARTITION_PAIRS(n)                                                                  \
    static const uint64_t flash_disk_partition_ends_##n[] = {FLASH_DISK_PARTITION_ENDS(n)};        \
    static const struct flash_disk_config flash_disk_config_##n = {                                \
        .disk_name = DT_INST_PROP(n, disk_name),                                                   \
        .page_size = DT_INST_PROP(n, erase_block_size),                                            \
        .partition_ends = flash_disk_partition_ends_##n,                                           \
        .partition_count = ARRAY_SIZE(flash_disk_partition_ends_##n),                              \
    };                                                                                             \
    static struct flash_disk_data flash_disk_data_##n;                                             \
    DEVICE_DT_INST_DEFINE(n, flash_disk_init, NULL, &flash_disk_data_##n, &flash_disk_config_##n,  \
                          POST_KERNEL, CONFIG_CRUX_FLASH_DISK_INIT_PRIORITY, &flash_disk_api);

DT_INST_FOREACH_STATUS_OKAY(FLASH_DISK_INIT)
