/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The record port over Zephyr ZMS (zephyr/kvss/zms.h) on the dedicated partition
 * crux_update_record_partition (row W3), selected by CONFIG_CRUX_UPDATE_AGENT_RECORD_ZMS. One ZMS
 * id holds the record, encoded with its own format version, sequence number and CRC-32
 * (update_agent_record_codec.h), so a store does not rely on ZMS's own CRC-8 alone (row U2). ZMS
 * fits a medium with a write block above NVS's limit, such as an eMMC device through the
 * flash-disk driver (512 bytes); one sector of ZMS is one erase page of the partition.
 *
 * ZMS writes the data and then the entry that names it, and at mount it ignores data without a
 * valid entry (Zephyr's ZMS documentation). zms_write() returns after the flash driver's write
 * returned; store() then reads the record back through a new mount (see store()). A clear writes
 * ZMS's deletion entry and checks the same way that no record is read.
 *
 * load() returns false when the partition cannot be opened, ZMS cannot be mounted or read, or ZMS
 * returns a record that does not decode (row U2 rule 4); the agent then starts with record_lost
 * and uses no data. Only an id that ZMS does not hold is reported as no record.
 *
 * Fail closed, as decision D7 adopts (explicit erase with record_lost):
 * - The provider refuses a device that does not report explicit erase. Without explicit erase ZMS
 *   treats any invalid entry as free space, and the power-cut replay then found older records
 *   readable after a cut; with explicit erase it found none. Every port function then fails.
 * - A power cut can leave a write block that is neither old nor new where ZMS expects erased
 *   space, and zms_mount() then fails (-ESPIPE). load() mounts with zms_mount() and reports the
 *   record lost, so the agent starts with record_lost. A store or a clear mounts with
 *   zms_mount_force(), which wipes the partition and formats it when the mount fails, and then
 *   writes: the record that the start already reported lost is replaced, and the agent can make
 *   its next attempt.
 */
#include "update_agent_port.h"
#include "update_agent_record_codec.h"
#include "update_agent_zephyr.h"

#include <errno.h>
#include <string.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/kvss/zms.h>
#include <zephyr/storage/flash_map.h>

#define RECORD_ID 1u

static struct zms_fs fs;
static bool mounted;
static uint32_t sequence;

void crux_update_zephyr_record_reset(void)
{
    memset(&fs, 0, sizeof(fs));
    mounted = false;
    sequence = 0;
}

static bool explicit_erase(const struct device *dev)
{
    const struct flash_parameters *params = flash_get_parameters(dev);
    return params != NULL && (flash_params_get_erase_cap(params) & FLASH_ERASE_C_EXPLICIT) != 0;
}

/* format: a mount that fails wipes and formats the partition (a store or a clear). */
static bool mount(bool format)
{
    if (mounted) {
        return true;
    }
    const struct flash_area *fa = NULL;
    if (flash_area_open(PARTITION_ID(crux_update_record_partition), &fa) != 0) {
        return false;
    }
    const struct device *dev = flash_area_get_device(fa);
    struct flash_pages_info info;
    bool ok = dev != NULL && explicit_erase(dev) &&
              flash_get_page_info_by_offs(dev, fa->fa_off, &info) == 0 && info.size != 0 &&
              fa->fa_size % info.size == 0 && fa->fa_size / info.size >= 2u;
    if (ok) {
        memset(&fs, 0, sizeof(fs));
        fs.flash_device = dev;
        fs.offset = fa->fa_off;
        fs.sector_size = (uint32_t)info.size;
        fs.sector_count = (uint32_t)(fa->fa_size / info.size);
    }
    flash_area_close(fa);
    if (!ok || (format ? zms_mount_force(&fs) : zms_mount(&fs)) != 0) {
        return false;
    }
    mounted = true;
    return true;
}

bool crux_update_port_record_load(bool *present, crux_image_attempt_t *attempt)
{
    if (!mount(false)) {
        return false;
    }
    uint8_t bytes[UPDATE_RECORD_ENCODED_SIZE];
    ssize_t n = zms_read(&fs, RECORD_ID, bytes, sizeof(bytes));
    if (n == -ENOENT) {
        *present = false;
        return true;
    }
    if (n < 0 || (size_t)n != sizeof(bytes)) {
        return false; /* zms_read() returns the stored length, which may exceed the buffer */
    }
    uint32_t stored = 0;
    crux_image_attempt_t decoded;
    if (!update_record_decode(bytes, (size_t)n, &decoded, &stored)) {
        return false; /* damaged: unreadable, not absent */
    }
    *present = true;
    *attempt = decoded;
    sequence = stored;
    return true;
}

/* Mounts again from the medium, as the next start does, and reads the record back. */
static bool stored_as(const uint8_t *bytes, size_t length)
{
    mounted = false;
    if (!mount(false)) {
        return false;
    }
    uint8_t back[UPDATE_RECORD_ENCODED_SIZE];
    ssize_t n = zms_read(&fs, RECORD_ID, back, sizeof(back));
    return n >= 0 && (size_t)n == length && memcmp(back, bytes, length) == 0;
}

static bool write_and_verify(const uint8_t *bytes, size_t length)
{
    return zms_write(&fs, RECORD_ID, bytes, length) >= 0 && stored_as(bytes, length);
}

/*
 * A store reads its record back through a new mount, so that it returns true only when the next
 * start loads the record. A power cut between ZMS's sector close and the empty entry of the next
 * sector leaves that sector without its header; ZMS at Zephyr 41d10b59 (subsys/kvss/zms/zms.c,
 * zms_init()) then writes entries there with a cycle count that its own reads reject, and the
 * power-cut replay found stores that returned true and were not loaded. When the record does not
 * read back, the store clears the partition, which holds only this record, mounts it formatted
 * and writes the record again. A cut during that clear can leave older sectors readable (ZMS
 * erases the sectors in address order); this needs a second cut during the recovery from the
 * first, and is an open decision.
 */
bool crux_update_port_record_store(const crux_image_attempt_t *attempt)
{
    if (!mount(true)) {
        return false;
    }
    uint8_t bytes[UPDATE_RECORD_ENCODED_SIZE];
    update_record_encode(attempt, sequence + 1u, bytes);
    if (!write_and_verify(bytes, sizeof(bytes))) {
        mounted = false;
        bool cleared = mount(true) && zms_clear(&fs) == 0;
        mounted = false;
        if (!cleared || !mount(true) || !write_and_verify(bytes, sizeof(bytes))) {
            return false;
        }
    }
    sequence++;
    return true;
}

/* A clear checks through a new mount that no record is read, and clears the partition if one is. */
bool crux_update_port_record_clear(void)
{
    if (!mount(true)) {
        return false;
    }
    if (zms_delete(&fs, RECORD_ID) == 0) {
        mounted = false;
        if (mount(false) && zms_read(&fs, RECORD_ID, NULL, 0) == -ENOENT) {
            return true;
        }
    }
    mounted = false;
    bool cleared = mount(true) && zms_clear(&fs) == 0;
    mounted = false;
    return cleared && mount(true);
}
