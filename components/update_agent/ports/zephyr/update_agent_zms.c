/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The record port over Zephyr ZMS (zephyr/kvss/zms.h) on the dedicated partition
 * crux_update_record_partition (row W3), selected by CONFIG_CRUX_UPDATE_AGENT_RECORD_ZMS. One ZMS
 * id holds the record, encoded with its own format version, sequence number and CRC-32
 * (update_agent_record_codec.h), so a store does not rely on ZMS's own CRC-8 alone (row U2). ZMS
 * fits a medium with a write block above NVS's limit, such as an eMMC device through the
 * flash-disk driver (512 bytes). One sector of ZMS is one erase page; ZMS uses every page of the
 * partition but the last, which holds the clear marker (below).
 *
 * ZMS writes the data and then the entry that names it, and at mount it ignores data without a
 * valid entry (Zephyr's ZMS documentation). zms_write() returns after the flash driver's write
 * returned; store() then reads the record back through a new mount, and clear() checks the same
 * way that no record is read.
 *
 * load() returns false when the partition cannot be opened, the clear marker is set, ZMS cannot be
 * mounted or read, the stored length is not the record's, or the record does not decode (row U2
 * rule 4); the agent then starts with record_lost and uses no data. An id that ZMS does not hold is
 * reported as no record. ZMS skips an entry that fails its CRC-8 or cycle count check and reads the
 * entry before it (zms_find_ate_with_id() at Zephyr 41d10b59), so damage at rest to the newest
 * entry can load an older record or none; that case is not tested.
 *
 * The provider keeps its state in static variables and is not reentrant: it relies on the agent's
 * core, which calls the record port only while it holds its one lock (update_agent.c). The marker
 * check is in the mount, so a
 * load in the same boot after a store that failed with the marker set reads ZMS as it is; the
 * agent loads only at start. layout_open() checks the size of the partition's first erase page
 * only, and assumes that every page of the partition has that size.
 *
 * Fail closed, as the owner decided on 2026-12-08 (explicit erase with record_lost):
 * - The provider refuses a device that does not report explicit erase. Without explicit erase ZMS
 *   treats any invalid entry as free space, and the power-cut replay then found older records
 *   readable after a cut; with explicit erase it found none. Every port function then fails.
 * - A power cut can leave a write block that is neither old nor new where ZMS expects erased
 *   space, and zms_mount() then fails (-ESPIPE): load() reports the record lost. A cut can also
 *   leave a sector without its ZMS header, and ZMS at Zephyr 41d10b59 (subsys/kvss/zms/zms.c,
 *   zms_init()) then writes entries there with a cycle count that its own reads reject, so a store
 *   would return true and not be loaded. In both cases the next store or clear clears the
 *   partition, which holds only the record, and writes again.
 * - The clear marker makes that clear safe against a cut. Erasing the ZMS sectors one by one (as
 *   zms_wipe_partition() does, in address order) can leave older closed sectors readable after a
 *   cut, which would load an older record. So a clear first writes the marker, a block of the last
 *   page that is not erased, and only then erases the ZMS sectors; it erases the marker after the
 *   new state reads back. While any byte of the marker block is not erased, load() reports the
 *   record lost, and the next store or clear starts the clear again.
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
#define MARKER_MAX 512u /* the largest write block that the marker supports */

static struct zms_fs fs;
static bool mounted;
static bool clearing; /* this boot set the marker and has not erased it */
static uint32_t sequence;

struct layout {
    const struct flash_area *fa;
    size_t page;        /* erase page: one ZMS sector */
    off_t marker;       /* offset of the last page, which holds the marker */
    size_t marker_size; /* one write block */
};

void crux_update_zephyr_record_reset(void)
{
    memset(&fs, 0, sizeof(fs));
    mounted = false;
    clearing = false;
    sequence = 0;
}

static bool explicit_erase(const struct device *dev)
{
    const struct flash_parameters *params = flash_get_parameters(dev);
    return params != NULL && (flash_params_get_erase_cap(params) & FLASH_ERASE_C_EXPLICIT) != 0;
}

/* Opens the partition: explicit erase, whole erase pages, two ZMS sectors and the marker page. */
static bool layout_open(struct layout *l)
{
    if (flash_area_open(PARTITION_ID(crux_update_record_partition), &l->fa) != 0) {
        return false;
    }
    const struct device *dev = flash_area_get_device(l->fa);
    struct flash_pages_info info;
    uint32_t align = flash_area_align(l->fa);
    bool ok = dev != NULL && explicit_erase(dev) &&
              flash_get_page_info_by_offs(dev, l->fa->fa_off, &info) == 0 && info.size != 0 &&
              l->fa->fa_size % info.size == 0 && l->fa->fa_size / info.size >= 3u && align != 0 &&
              align <= MARKER_MAX;
    if (!ok) {
        flash_area_close(l->fa);
        return false;
    }
    l->page = info.size;
    l->marker = (off_t)(l->fa->fa_size - info.size);
    l->marker_size = align;
    return true;
}

static uint8_t marker_block[MARKER_MAX]; /* one write block, for the two functions below */

/* A marker block that cannot be read counts as set. */
static bool marker_set(const struct layout *l)
{
    if (flash_area_read(l->fa, l->marker, marker_block, l->marker_size) != 0) {
        return true;
    }
    const uint8_t erased = flash_area_erased_val(l->fa);
    for (size_t i = 0; i < l->marker_size; i++) {
        if (marker_block[i] != erased) {
            return true;
        }
    }
    return false;
}

/* Sets the marker: a block in which no byte is the erased value, whatever that value is. */
static bool marker_write(const struct layout *l)
{
    memset(marker_block, (uint8_t)~flash_area_erased_val(l->fa), l->marker_size);
    return flash_area_write(l->fa, l->marker, marker_block, l->marker_size) == 0;
}

static bool zms_open(const struct layout *l)
{
    memset(&fs, 0, sizeof(fs));
    fs.flash_device = flash_area_get_device(l->fa);
    fs.offset = l->fa->fa_off;
    fs.sector_size = (uint32_t)l->page;
    fs.sector_count = (uint32_t)(l->fa->fa_size / l->page) - 1u;
    return zms_mount(&fs) == 0;
}

/* Sets the marker unless it is set, erases the ZMS sectors and mounts them formatted. */
static bool clear_partition(const struct layout *l)
{
    if (!marker_set(l) && !marker_write(l)) {
        return false;
    }
    clearing = true;
    return flash_area_erase(l->fa, 0, (size_t)l->marker) == 0 && zms_open(l);
}

/* for_write: a store or a clear, which clears the partition when the marker is set or ZMS does
 * not mount. A load fails in both cases. */
static bool mount(bool for_write)
{
    if (mounted) {
        return true;
    }
    struct layout l;
    if (!layout_open(&l)) {
        return false;
    }
    bool ok;
    if (marker_set(&l)) {
        ok = for_write && clear_partition(&l);
    } else {
        ok = zms_open(&l) || (for_write && clear_partition(&l));
    }
    flash_area_close(l.fa);
    mounted = ok;
    return ok;
}

/* Mounts ZMS again from the medium, as the next start does, leaving the marker as it is. */
static bool remount(void)
{
    mounted = false;
    struct layout l;
    if (!layout_open(&l)) {
        return false;
    }
    mounted = zms_open(&l);
    flash_area_close(l.fa);
    return mounted;
}

static bool recover(void)
{
    mounted = false;
    struct layout l;
    if (!layout_open(&l)) {
        return false;
    }
    mounted = clear_partition(&l);
    flash_area_close(l.fa);
    return mounted;
}

/* Erases the marker that this boot set; the new state has read back. */
static bool finish(void)
{
    if (!clearing) {
        return true;
    }
    struct layout l;
    if (!layout_open(&l)) {
        return false;
    }
    bool ok = flash_area_erase(l.fa, l.marker, l.page) == 0;
    flash_area_close(l.fa);
    clearing = !ok;
    return ok;
}

/* The stored record's bytes: false unless ZMS holds exactly one encoded record's length.
 * zms_read() returns at most the buffer's length (zms.c at Zephyr 41d10b59), so the length is
 * checked first. *present is false when ZMS holds no record. */
static bool read_record(bool *present, uint8_t bytes[UPDATE_RECORD_ENCODED_SIZE])
{
    ssize_t length = zms_get_data_length(&fs, RECORD_ID);
    if (length == -ENOENT) {
        *present = false;
        return true;
    }
    if (length != (ssize_t)UPDATE_RECORD_ENCODED_SIZE ||
        zms_read(&fs, RECORD_ID, bytes, UPDATE_RECORD_ENCODED_SIZE) !=
            (ssize_t)UPDATE_RECORD_ENCODED_SIZE) {
        return false;
    }
    *present = true;
    return true;
}

bool crux_update_port_record_load(bool *present, crux_image_attempt_t *attempt)
{
    if (!mount(false)) {
        return false;
    }
    uint8_t bytes[UPDATE_RECORD_ENCODED_SIZE];
    bool found = false;
    if (!read_record(&found, bytes)) {
        return false;
    }
    if (!found) {
        *present = false;
        return true;
    }
    uint32_t stored = 0;
    crux_image_attempt_t decoded;
    if (!update_record_decode(bytes, sizeof(bytes), &decoded, &stored)) {
        return false; /* damaged: unreadable, not absent */
    }
    *present = true;
    *attempt = decoded;
    sequence = stored;
    return true;
}

static bool write_and_verify(const uint8_t bytes[UPDATE_RECORD_ENCODED_SIZE])
{
    if (zms_write(&fs, RECORD_ID, bytes, UPDATE_RECORD_ENCODED_SIZE) < 0 || !remount()) {
        return false;
    }
    uint8_t back[UPDATE_RECORD_ENCODED_SIZE];
    bool found = false;
    return read_record(&found, back) && found && memcmp(back, bytes, sizeof(back)) == 0;
}

/* Returns true only when the next start loads the record: it read back through a new mount. */
bool crux_update_port_record_store(const crux_image_attempt_t *attempt)
{
    if (!mount(true)) {
        return false;
    }
    uint8_t bytes[UPDATE_RECORD_ENCODED_SIZE];
    update_record_encode(attempt, sequence + 1u, bytes);
    if (!write_and_verify(bytes) && !(recover() && write_and_verify(bytes))) {
        return false;
    }
    if (!finish()) {
        return false;
    }
    sequence++;
    return true;
}

static bool no_record(void)
{
    return zms_get_data_length(&fs, RECORD_ID) == -ENOENT;
}

/* Returns true only when the next start reads no record: the delete or the cleared partition
 * reads back without it. Otherwise the marker stays set and the next load fails. */
bool crux_update_port_record_clear(void)
{
    if (!mount(true)) {
        return false;
    }
    bool cleared = zms_delete(&fs, RECORD_ID) == 0 && remount() && no_record();
    if (!cleared && !(recover() && no_record())) {
        return false;
    }
    return finish();
}
