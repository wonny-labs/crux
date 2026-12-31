/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The suite's counter store helpers over the flash-area provider (update_agent_counter_flash.c) on
 * crux_update_counter_partition, for the configuration that keeps the store on the eMMC model, and
 * the corrupt-store report, in place of Crux's own (CONFIG_CRUX_UPDATE_AGENT_COUNTER_REPORT is
 * off), so that the suite counts the calls. The suite sets and reads the store only through the
 * provider's own port, except a damaged record, which it writes raw.
 */
#include "emmc_sim.h"
#include "suite.h"
#include "update_agent_counter_store.h"
#include "update_agent_port.h"

#include <string.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/util.h>
#include <zephyr/ztest.h>

#define SECTOR_SIZE 512u
#define COUNTER_ID PARTITION_ID(crux_update_counter_partition)

BUILD_ASSERT(PARTITION_OFFSET(crux_update_counter_partition) % SECTOR_SIZE == 0,
             "the counter partition starts on a sector of the eMMC model");
BUILD_ASSERT(COUNTER_PARTITION_SIZE % SECTOR_SIZE == 0,
             "the counter partition is whole sectors of the eMMC model");

/* The partition right after counter_store_set(), to tell which copies were written since. */
static uint8_t snapshot[COUNTER_PARTITION_SIZE];
static uint8_t current[COUNTER_PARTITION_SIZE];
static size_t corrupt_calls;
static bool corrupt_recovered;

static const struct flash_area *open_counter(void)
{
    const struct flash_area *fa = NULL;
    zassert_ok(flash_area_open(COUNTER_ID, &fa), "no counter partition");
    return fa;
}

static void read_all(uint8_t out[COUNTER_PARTITION_SIZE])
{
    const struct flash_area *fa = open_counter();
    zassert_ok(flash_area_read(fa, 0, out, COUNTER_PARTITION_SIZE), "counter read failed");
    flash_area_close(fa);
}

static uint32_t page_size(const struct flash_area *fa)
{
    struct flash_pages_info info;
    zassert_ok(flash_get_page_info_by_offs(flash_area_get_device(fa), fa->fa_off, &info),
               "no page layout");
    return (uint32_t)info.size;
}

void counter_partition_erase(void)
{
    const struct flash_area *fa = open_counter();
    zassert_ok(flash_area_flatten(fa, 0, fa->fa_size), "counter partition erase failed");
    flash_area_close(fa);
}

void counter_partition_read_persistent(uint8_t out[COUNTER_PARTITION_SIZE])
{
    const uint32_t first = PARTITION_OFFSET(crux_update_counter_partition) / SECTOR_SIZE;
    zassert_ok(emmc_sim_read_persistent(first, out, COUNTER_PARTITION_SIZE / SECTOR_SIZE),
               "persistent read failed");
}

/*
 * A record that fails its CRC in slot 0 of each copy, beside an erased slot 1: the provider then
 * reads each copy as CORRUPT. Padded with zero bytes to the write block, as a record area is.
 */
static void write_damaged_records(uint32_t value)
{
    const struct flash_area *fa = open_counter();
    const uint32_t page = page_size(fa);
    const uint32_t pages = (uint32_t)fa->fa_size / page;
    const uint32_t first_page[CRUX_UPDATE_PORT_COUNTER_COPIES] = {0, pages - UPDATE_COUNTER_SLOTS};
    static uint8_t area[UPDATE_COUNTER_AREA_MAX];
    const size_t align = flash_area_align(fa);
    zassert_true(align > 0 && align <= sizeof(area), "write block %zu", align);
    const size_t length = ROUND_UP(UPDATE_COUNTER_RECORD_SIZE, align);

    for (uint32_t copy = 0; copy < CRUX_UPDATE_PORT_COUNTER_COPIES; copy++) {
        memset(area, 0, sizeof(area));
        update_counter_record_encode(copy, 0, 1u, value, area);
        area[UPDATE_COUNTER_RECORD_SIZE - 1u] ^= 0x01u;
        const off_t offset = (off_t)first_page[copy] * page;
        zassert_ok(flash_area_write(fa, offset, area, length), "damaged record write failed");
    }
    flash_area_close(fa);
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): declared in suite.h
void counter_store_set(counter_store_state_t new_state, uint32_t new_value)
{
    counter_partition_erase();
    switch (new_state) {
    case COUNTER_STORE_OK:
        for (uint32_t copy = 0; copy < CRUX_UPDATE_PORT_COUNTER_COPIES; copy++) {
            zassert_true(crux_update_port_counter_store(copy, new_value), "copy %u not stored",
                         copy);
        }
        break;
    case COUNTER_STORE_CORRUPT:
        write_damaged_records(new_value);
        break;
    default: /* EMPTY: both copies erased */
        break;
    }
    read_all(snapshot);
    corrupt_calls = 0;
    corrupt_recovered = false;
}

static counter_store_state_t state_of(crux_update_port_counter_result_t result)
{
    zassert_not_equal(result, CRUX_UPDATE_PORT_COUNTER_IO, "a copy could not be read");
    switch (result) {
    case CRUX_UPDATE_PORT_COUNTER_OK:
        return COUNTER_STORE_OK;
    case CRUX_UPDATE_PORT_COUNTER_EMPTY:
        return COUNTER_STORE_EMPTY;
    default:
        return COUNTER_STORE_CORRUPT;
    }
}

counter_store_state_t counter_store_get(uint32_t *out)
{
    uint32_t value[CRUX_UPDATE_PORT_COUNTER_COPIES] = {0};
    counter_store_state_t state[CRUX_UPDATE_PORT_COUNTER_COPIES] = {0};
    for (uint32_t copy = 0; copy < CRUX_UPDATE_PORT_COUNTER_COPIES; copy++) {
        state[copy] = state_of(crux_update_port_counter_load(copy, &value[copy]));
    }
    for (uint32_t copy = 1; copy < CRUX_UPDATE_PORT_COUNTER_COPIES; copy++) {
        if (state[copy] != state[0] || (state[0] == COUNTER_STORE_OK && value[copy] != value[0])) {
            return COUNTER_STORE_MIXED;
        }
    }
    *out = value[0];
    return state[0];
}

size_t counter_store_calls(void)
{
    read_all(current);
    const struct flash_area *fa = open_counter();
    const uint32_t half = (uint32_t)fa->fa_size / 2u;
    flash_area_close(fa);
    /* Copy 0 lies in the first half of the partition and copy 1 in the second (the store's
     * layout puts each copy's two pages at one end). */
    size_t copies = 0;
    copies += memcmp(current, snapshot, half) != 0 ? 1u : 0u;
    copies += memcmp(&current[half], &snapshot[half], half) != 0 ? 1u : 0u;
    return copies;
}

size_t counter_store_corrupt_calls(void)
{
    return corrupt_calls;
}

bool counter_store_corrupt_recovered(void)
{
    return corrupt_recovered;
}

void crux_update_port_counter_corrupt(bool recovered, uint32_t fallback)
{
    (void)fallback;
    corrupt_calls++;
    corrupt_recovered = recovered;
}

void crux_update_port_counter_unreadable(void)
{
    zassert_unreachable("no case of this suite has a copy that cannot be read");
}
