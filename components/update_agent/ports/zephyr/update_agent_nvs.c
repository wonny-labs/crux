/*
 * The record port over Zephyr NVS (zephyr/kvss/nvs.h) on the dedicated partition
 * crux_update_record_partition (row W3). One NVS id holds the record, encoded with its own format
 * version, sequence number and CRC-32 (update_agent_record_codec.h), so a store does not rely on
 * NVS's own CRC-8 alone (row U2).
 *
 * NVS writes the data and then the allocation table entry that names it, and at mount it ignores
 * data without a valid entry, so a store that is cut leaves the previous record readable (Zephyr's
 * NVS documentation; the cut cases of the native_sim suite test it on the flash simulator, not on a
 * board). store() returns after nvs_write() returned, which returns after the flash driver's write
 * returned. A clear writes NVS's deletion entry.
 *
 * load() returns false when the partition cannot be opened, NVS cannot be mounted or read, or NVS
 * returns a record that does not decode (row U2 rule 4); the agent then starts with record_lost
 * and uses no data. Only an id that NVS does not hold is reported as no record.
 */
#include "update_agent_layout.h"
#include "update_agent_port.h"
#include "update_agent_record_codec.h"
#include "update_agent_zephyr.h"

#include <errno.h>
#include <string.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/kvss/nvs.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/toolchain.h>

/* No other partition covers the partition. */
CRUX_UPDATE_LAYOUT_CHECK_PARTITION(crux_update_record_partition)

#define RECORD_ID 1u

static struct nvs_fs fs;
static bool mounted;
static uint32_t sequence;

void crux_update_zephyr_record_reset(void)
{
    memset(&fs, 0, sizeof(fs));
    mounted = false;
    sequence = 0;
}

static bool mount(void)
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
    bool ok = dev != NULL && flash_get_page_info_by_offs(dev, fa->fa_off, &info) == 0 &&
              info.size != 0 && fa->fa_size / info.size >= 2u &&
              fa->fa_size / info.size <= UINT16_MAX;
    if (ok) {
        memset(&fs, 0, sizeof(fs));
        fs.flash_device = dev;
        fs.offset = fa->fa_off;
        fs.sector_size = (uint32_t)info.size;
        fs.sector_count = (uint16_t)(fa->fa_size / info.size);
    }
    flash_area_close(fa);
    if (!ok || nvs_mount(&fs) != 0) {
        return false;
    }
    mounted = true;
    return true;
}

bool crux_update_port_record_load(bool *present, crux_image_attempt_t *attempt)
{
    if (!mount()) {
        return false;
    }
    uint8_t bytes[UPDATE_RECORD_ENCODED_SIZE + 1u];
    ssize_t n = nvs_read(&fs, RECORD_ID, bytes, sizeof(bytes));
    if (n == -ENOENT) {
        *present = false;
        return true;
    }
    if (n < 0) {
        return false;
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

bool crux_update_port_record_store(const crux_image_attempt_t *attempt)
{
    if (!mount()) {
        return false;
    }
    uint8_t bytes[UPDATE_RECORD_ENCODED_SIZE];
    update_record_encode(attempt, sequence + 1u, bytes);
    if (nvs_write(&fs, RECORD_ID, bytes, sizeof(bytes)) < 0) {
        return false;
    }
    sequence++;
    return true;
}

bool crux_update_port_record_clear(void)
{
    if (!mount()) {
        return false;
    }
    return nvs_delete(&fs, RECORD_ID) >= 0;
}
