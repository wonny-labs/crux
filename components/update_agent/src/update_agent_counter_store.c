/* SPDX-License-Identifier: Apache-2.0 */
/* The two-copy security counter store. See update_agent_counter_store.h. */
#include "update_agent_counter_store.h"

#include "update_agent_record_codec.h"

#include <string.h>

#define CRC_OFFSET 16u
#define PAGES_MIN 4u

typedef enum { SLOT_VALID, SLOT_ERASED, SLOT_DAMAGED } slot_state_t;

typedef struct {
    slot_state_t state;
    uint32_t sequence;
    uint32_t counter;
} slot_info_t;

typedef struct {
    crux_update_port_counter_result_t result;
    uint32_t value;      /* the highest counter of the valid slots, with OK */
    int keep;            /* the valid slot that holds value (ties: the newer sequence), or -1 */
    uint32_t newest_seq; /* the newest sequence of the valid slots */
} copy_info_t;

static void put_u32(uint8_t *out, uint32_t value)
{
    out[0] = (uint8_t)value;
    out[1] = (uint8_t)(value >> 8);
    out[2] = (uint8_t)(value >> 16);
    out[3] = (uint8_t)(value >> 24);
}

static uint32_t get_u32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) | ((uint32_t)bytes[2] << 16) |
           ((uint32_t)bytes[3] << 24);
}

/* NOLINTNEXTLINE(bugprone-easily-swappable-parameters): fields in record order */
void update_counter_record_encode(uint32_t copy, uint32_t slot, uint32_t sequence, uint32_t counter,
                                  uint8_t out[UPDATE_COUNTER_RECORD_SIZE])
{
    put_u32(&out[0], UPDATE_COUNTER_RECORD_MAGIC);
    out[4] = UPDATE_COUNTER_RECORD_FORMAT;
    out[5] = (uint8_t)copy;
    out[6] = (uint8_t)slot;
    out[7] = 0;
    put_u32(&out[8], sequence);
    put_u32(&out[12], counter);
    put_u32(&out[CRC_OFFSET], update_record_crc32(out, CRC_OFFSET));
}

/* NOLINTBEGIN(bugprone-easily-swappable-parameters): fields in record order */
bool update_counter_record_decode(const uint8_t bytes[UPDATE_COUNTER_RECORD_SIZE], uint32_t copy,
                                  uint32_t slot, uint32_t *sequence, uint32_t *counter)
/* NOLINTEND(bugprone-easily-swappable-parameters) */
{
    if (get_u32(&bytes[CRC_OFFSET]) != update_record_crc32(bytes, CRC_OFFSET) ||
        get_u32(&bytes[0]) != UPDATE_COUNTER_RECORD_MAGIC ||
        bytes[4] != UPDATE_COUNTER_RECORD_FORMAT || bytes[5] != copy || bytes[6] != slot ||
        bytes[7] != 0) {
        return false;
    }
    *sequence = get_u32(&bytes[8]);
    *counter = get_u32(&bytes[12]);
    return true;
}

/* The record padded to whole write blocks. Only called on a checked geometry. */
static uint32_t area_size(const update_counter_medium_t *medium)
{
    uint32_t blocks = (UPDATE_COUNTER_RECORD_SIZE + medium->write_block - 1u) / medium->write_block;
    return blocks * medium->write_block;
}

static bool geometry_ok(const update_counter_medium_t *medium)
{
    if (medium == NULL || medium->read == NULL || medium->write == NULL || medium->erase == NULL ||
        medium->write_block == 0 || medium->write_block > UPDATE_COUNTER_AREA_MAX ||
        medium->page_size == 0 || medium->page_size % medium->write_block != 0 ||
        medium->native_unit == 0 || medium->page_size % medium->native_unit != 0 ||
        medium->size % medium->page_size != 0 || medium->size / medium->page_size < PAGES_MIN) {
        return false;
    }
    return area_size(medium) <= medium->page_size;
}

/* NOLINTNEXTLINE(bugprone-easily-swappable-parameters): copy, then slot, as in the record */
bool update_counter_slot_offset(const update_counter_medium_t *medium, uint32_t copy, uint32_t slot,
                                uint32_t *offset)
{
    if (!geometry_ok(medium) || copy >= CRUX_UPDATE_PORT_COUNTER_COPIES ||
        slot >= UPDATE_COUNTER_SLOTS) {
        return false;
    }
    uint32_t pages = medium->size / medium->page_size;
    uint32_t page = copy == 0 ? slot : pages - UPDATE_COUNTER_SLOTS + slot;
    *offset = page * medium->page_size;
    return true;
}

/* NOLINTNEXTLINE(bugprone-easily-swappable-parameters): a range, then the byte it must hold */
static bool uniform(const uint8_t *bytes, uint32_t length, uint8_t value)
{
    for (uint32_t i = 0; i < length; i++) {
        if (bytes[i] != value) {
            return false;
        }
    }
    return true;
}

/* NOLINTNEXTLINE(bugprone-easily-swappable-parameters): copy, then slot, as in the record */
static bool read_slot(const update_counter_medium_t *medium, uint32_t copy, uint32_t slot,
                      slot_info_t *info)
{
    uint8_t area[UPDATE_COUNTER_AREA_MAX];
    uint32_t offset = 0;
    uint32_t length = area_size(medium);
    if (!update_counter_slot_offset(medium, copy, slot, &offset) ||
        !medium->read(medium->context, offset, area, length)) {
        return false;
    }
    /* The whole record area is checked: the record, then zero bytes to the end of the area. */
    if (update_counter_record_decode(area, copy, slot, &info->sequence, &info->counter) &&
        uniform(&area[UPDATE_COUNTER_RECORD_SIZE], length - UPDATE_COUNTER_RECORD_SIZE, 0x00)) {
        info->state = SLOT_VALID;
    } else if (uniform(area, length, 0x00) || uniform(area, length, 0xFF)) {
        info->state = SLOT_ERASED; /* either erased content of an eMMC, never assumed one */
    } else {
        info->state = SLOT_DAMAGED;
    }
    return true;
}

/* Serial number arithmetic: whether @p a is newer than @p b. */
/* NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the order is the comparison */
static bool newer(uint32_t a, uint32_t b)
{
    uint32_t distance = a - b;
    return distance != 0 && distance < 0x80000000u;
}

/* Reads both slots of a copy. False when a slot cannot be read: the copy is then IO. */
static bool read_copy(const update_counter_medium_t *medium, uint32_t copy, copy_info_t *out)
{
    slot_info_t slots[UPDATE_COUNTER_SLOTS];
    for (uint32_t s = 0; s < UPDATE_COUNTER_SLOTS; s++) {
        if (!read_slot(medium, copy, s, &slots[s])) {
            out->result = CRUX_UPDATE_PORT_COUNTER_IO;
            return false;
        }
    }
    out->keep = -1;
    out->newest_seq = 0;
    out->value = 0;
    bool damaged = false;
    for (uint32_t s = 0; s < UPDATE_COUNTER_SLOTS; s++) {
        if (slots[s].state == SLOT_DAMAGED) {
            damaged = true;
        }
        if (slots[s].state != SLOT_VALID) {
            continue;
        }
        if (out->keep < 0 || newer(slots[s].sequence, out->newest_seq)) {
            out->newest_seq = slots[s].sequence;
        }
        /* The slot that holds the copy's value is the one a store must not overwrite. */
        if (out->keep < 0 || slots[s].counter > out->value ||
            (slots[s].counter == out->value &&
             newer(slots[s].sequence, slots[out->keep].sequence))) {
            out->keep = (int)s;
            out->value = slots[s].counter;
        }
    }
    if (out->keep >= 0) {
        out->result = CRUX_UPDATE_PORT_COUNTER_OK;
    } else {
        out->result = damaged ? CRUX_UPDATE_PORT_COUNTER_CORRUPT : CRUX_UPDATE_PORT_COUNTER_EMPTY;
    }
    return true;
}

crux_update_port_counter_result_t update_counter_store_load(const update_counter_medium_t *medium,
                                                            uint32_t copy, uint32_t *value)
{
    copy_info_t info;
    if (!geometry_ok(medium) || copy >= CRUX_UPDATE_PORT_COUNTER_COPIES ||
        !read_copy(medium, copy, &info)) {
        return CRUX_UPDATE_PORT_COUNTER_IO;
    }
    if (info.result == CRUX_UPDATE_PORT_COUNTER_OK) {
        *value = info.value;
    }
    return info.result;
}

/* NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the port fixes copy, then value */
bool update_counter_store_store(const update_counter_medium_t *medium, uint32_t copy,
                                uint32_t value)
{
    copy_info_t info;
    if (!geometry_ok(medium) || copy >= CRUX_UPDATE_PORT_COUNTER_COPIES ||
        !read_copy(medium, copy, &info)) {
        return false;
    }
    if (info.result == CRUX_UPDATE_PORT_COUNTER_OK && value < info.value) {
        return false; /* never lower a valid copy */
    }
    /* Overwrite the slot that does not hold the copy's value, so a cut leaves that value. */
    uint32_t slot = info.keep < 0 ? 0u : 1u - (uint32_t)info.keep;
    uint32_t sequence = info.keep < 0 ? 1u : info.newest_seq + 1u;
    uint32_t offset = 0;
    if (!update_counter_slot_offset(medium, copy, slot, &offset)) {
        return false;
    }
    uint32_t length = area_size(medium);
    uint8_t area[UPDATE_COUNTER_AREA_MAX];
    uint8_t back[UPDATE_COUNTER_AREA_MAX];
    memset(area, 0, length);
    update_counter_record_encode(copy, slot, sequence, value, area);
    if (!medium->erase(medium->context, offset, medium->page_size) ||
        !medium->write(medium->context, offset, area, length) ||
        !medium->read(medium->context, offset, back, length)) {
        return false;
    }
    return memcmp(area, back, length) == 0;
}
