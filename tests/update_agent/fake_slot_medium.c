/* SPDX-License-Identifier: Apache-2.0 */
#include "fake_slot_medium.h"

#include <string.h>

const char *const cut_names[CUT_MODES] = {"land", "tear", "garble", "page", "lost"};

fake_slot_medium_t fake;

static uint8_t garble_byte(void)
{
    fake.garble_seed = fake.garble_seed * 1103515245u + 12345u;
    uint8_t b = (uint8_t)(fake.garble_seed >> 16);
    return b == 0x00 || b == 0xFF ? 0x5A : b;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): geometry, then contents, in that order
void fake_setup(uint32_t pages, uint32_t page, uint32_t write_block, uint8_t fill,
                uint8_t erase_value)
{
    memset(&fake, 0, sizeof(fake));
    fake.size = pages * page;
    fake.page = page;
    fake.write_block = write_block;
    fake.native_unit = page;
    fake.erase_value = erase_value;
    fake.cut_at = -1;
    fake.tear_bytes = UINT32_MAX;
    fake.read_fail_page = -1;
    fake.garble_seed = 7u;
    memset(fake.bytes, fill, fake.size);
}

void fake_boot(void)
{
    fake.off = false;
    fake.cut_at = -1;
    fake.ops = 0;
    fake.read_fail_page = -1;
    fake.write_fail = false;
    fake.erase_fail = false;
    fake.write_wrong = false;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): offset then length, as the medium
static bool in_range(uint32_t offset, uint32_t length)
{
    return offset <= fake.size && length <= fake.size - offset;
}

static bool fake_read(void *context, uint32_t offset, void *data, uint32_t length)
{
    (void)context;
    if (fake.off || !in_range(offset, length) || offset % fake.write_block != 0 ||
        length % fake.write_block != 0) {
        return false;
    }
    if (fake.read_fail_page >= 0) {
        uint32_t first = offset / fake.page;
        uint32_t last = (offset + length - 1u) / fake.page;
        if ((uint32_t)fake.read_fail_page >= first && (uint32_t)fake.read_fail_page <= last) {
            return false;
        }
    }
    memcpy(data, &fake.bytes[offset], length);
    return true;
}

/* Applies one write (data) or erase (data NULL), with the cut if it hits this operation. */
static bool apply(uint32_t offset, const uint8_t *data, uint32_t length)
{
    if (fake.off) {
        return false;
    }
    unsigned index = fake.ops++;
    if (index < sizeof(fake.op_length) / sizeof(fake.op_length[0])) {
        fake.op_length[index] = length;
    }
    if (fake.cut_at < 0 || index != (unsigned)fake.cut_at) {
        for (uint32_t i = 0; i < length; i++) {
            fake.bytes[offset + i] = data != NULL ? data[i] : fake.erase_value;
        }
        return true;
    }
    fake.off = true;
    switch (fake.mode) {
    case CUT_LAND:
        for (uint32_t i = 0; i < length; i++) {
            fake.bytes[offset + i] = data != NULL ? data[i] : fake.erase_value;
        }
        break;
    case CUT_TEAR: {
        uint32_t written = fake.tear_bytes == UINT32_MAX ? length / 2u
                           : fake.tear_bytes < length    ? fake.tear_bytes
                                                         : length;
        for (uint32_t i = 0; i < written; i++) {
            fake.bytes[offset + i] = data != NULL ? data[i] : fake.erase_value;
        }
        break;
    }
    case CUT_GARBLE:
        for (uint32_t i = 0; i < length; i++) {
            fake.bytes[offset + i] = garble_byte();
        }
        break;
    case CUT_PAGE: {
        uint32_t start = offset - offset % fake.page;
        for (uint32_t i = 0; i < fake.page; i++) {
            fake.bytes[start + i] = garble_byte();
        }
        break;
    }
    default:
        break;
    }
    return false;
}

static bool fake_write(void *context, uint32_t offset, const void *data, uint32_t length)
{
    (void)context;
    fake.writes++;
    if (!in_range(offset, length) || offset % fake.write_block != 0 ||
        length % fake.write_block != 0 || length == 0) {
        return false;
    }
    if (fake.write_fail) {
        return false;
    }
    if (fake.write_wrong) {
        uint8_t other[UPDATE_COUNTER_AREA_MAX];
        if (length > sizeof(other)) {
            return false;
        }
        memcpy(other, data, length);
        other[length - 1u] ^= 0x01u;
        return apply(offset, other, length);
    }
    return apply(offset, data, length);
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): update_counter_medium_t fixes it
static bool fake_erase(void *context, uint32_t offset, uint32_t length)
{
    (void)context;
    fake.erases++;
    if (!in_range(offset, length) || offset % fake.page != 0 || length % fake.page != 0 ||
        length == 0) {
        return false;
    }
    if (fake.erase_fail) {
        return false;
    }
    return apply(offset, NULL, length);
}

update_counter_medium_t medium(void)
{
    update_counter_medium_t m = {
        .context = NULL,
        .read = fake_read,
        .write = fake_write,
        .erase = fake_erase,
        .size = fake.size,
        .page_size = fake.page,
        .write_block = fake.write_block,
        .native_unit = fake.native_unit,
    };
    return m;
}
