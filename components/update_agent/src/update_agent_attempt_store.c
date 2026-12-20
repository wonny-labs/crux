/* SPDX-License-Identifier: Apache-2.0 */
/* The attempt record store over record slots. See update_agent_attempt_store.h. */
#include "update_agent_attempt_store.h"

#include "update_agent_record_codec.h"

#include <string.h>

#define KIND_CLEAR 0u
#define KIND_ATTEMPT 1u
#define INNER_OFFSET 8u
#define CRC_OFFSET (INNER_OFFSET + UPDATE_RECORD_ENCODED_SIZE)
#define COPIES CRUX_UPDATE_PORT_COUNTER_COPIES
#define SLOTS UPDATE_COUNTER_SLOTS

_Static_assert(CRC_OFFSET + 4u == UPDATE_ATTEMPT_SLOT_SIZE, "record layout");
_Static_assert(UPDATE_ATTEMPT_SLOT_SIZE <= UPDATE_COUNTER_AREA_MAX, "record area");

typedef enum { SLOT_VALID, SLOT_ERASED, SLOT_DAMAGED } slot_state_t;

typedef struct {
    slot_state_t state;
    uint32_t sequence;
    bool present;
    crux_image_attempt_t attempt;
} slot_info_t;

/* Every slot of the area, as read at the start of a load, a store or a clear. */
typedef struct {
    slot_info_t slots[COPIES][SLOTS];
    bool any_valid;
    bool any_damaged;
    uint32_t copy;   /* the copy of the newest valid record, with any_valid */
    uint32_t slot;   /* its slot */
    uint32_t newest; /* its sequence */
} area_info_t;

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
void update_attempt_slot_encode(uint32_t copy, uint32_t slot, uint32_t sequence,
                                const crux_image_attempt_t *attempt,
                                uint8_t out[UPDATE_ATTEMPT_SLOT_SIZE])
{
    static const crux_image_attempt_t cleared = {0};
    put_u32(&out[0], UPDATE_ATTEMPT_SLOT_MAGIC);
    out[4] = UPDATE_ATTEMPT_SLOT_FORMAT;
    out[5] = (uint8_t)copy;
    out[6] = (uint8_t)slot;
    out[7] = attempt != NULL ? KIND_ATTEMPT : KIND_CLEAR;
    update_record_encode(attempt != NULL ? attempt : &cleared, sequence, &out[INNER_OFFSET]);
    put_u32(&out[CRC_OFFSET], update_record_crc32(out, CRC_OFFSET));
}

/* NOLINTBEGIN(bugprone-easily-swappable-parameters): fields in record order */
bool update_attempt_slot_decode(const uint8_t bytes[UPDATE_ATTEMPT_SLOT_SIZE], uint32_t copy,
                                uint32_t slot, uint32_t *sequence, bool *present,
                                crux_image_attempt_t *attempt)
/* NOLINTEND(bugprone-easily-swappable-parameters) */
{
    crux_image_attempt_t decoded;
    uint32_t inner_sequence = 0;
    if (get_u32(&bytes[CRC_OFFSET]) != update_record_crc32(bytes, CRC_OFFSET) ||
        get_u32(&bytes[0]) != UPDATE_ATTEMPT_SLOT_MAGIC || bytes[4] != UPDATE_ATTEMPT_SLOT_FORMAT ||
        bytes[5] != copy || bytes[6] != slot ||
        (bytes[7] != KIND_CLEAR && bytes[7] != KIND_ATTEMPT) ||
        !update_record_decode(&bytes[INNER_OFFSET], UPDATE_RECORD_ENCODED_SIZE, &decoded,
                              &inner_sequence)) {
        return false;
    }
    *sequence = inner_sequence;
    *present = bytes[7] == KIND_ATTEMPT;
    if (*present) {
        *attempt = decoded;
    }
    return true;
}

/* The record padded to whole write blocks, or 0 when it does not fit a page of the layout. */
static uint32_t area_size(const update_counter_medium_t *medium)
{
    uint32_t offset = 0;
    if (!update_counter_slot_offset(medium, 0, 0, &offset)) {
        return 0; /* the counter store's geometry check refused the medium */
    }
    uint32_t blocks = (UPDATE_ATTEMPT_SLOT_SIZE + medium->write_block - 1u) / medium->write_block;
    uint32_t size = blocks * medium->write_block;
    return size <= medium->page_size ? size : 0u;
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
static bool read_slot(const update_counter_medium_t *medium, uint32_t length, uint32_t copy,
                      uint32_t slot, slot_info_t *info)
{
    uint8_t area[UPDATE_COUNTER_AREA_MAX];
    uint32_t offset = 0;
    if (!update_counter_slot_offset(medium, copy, slot, &offset) ||
        !medium->read(medium->context, offset, area, length)) {
        return false;
    }
    if (update_attempt_slot_decode(area, copy, slot, &info->sequence, &info->present,
                                   &info->attempt) &&
        uniform(&area[UPDATE_ATTEMPT_SLOT_SIZE], length - UPDATE_ATTEMPT_SLOT_SIZE, 0x00)) {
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

/* Reads every slot. False when the geometry is refused or a slot cannot be read. */
static bool read_area(const update_counter_medium_t *medium, area_info_t *out)
{
    uint32_t length = area_size(medium);
    if (length == 0) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    for (uint32_t c = 0; c < COPIES; c++) {
        for (uint32_t s = 0; s < SLOTS; s++) {
            slot_info_t *info = &out->slots[c][s];
            if (!read_slot(medium, length, c, s, info)) {
                return false;
            }
            if (info->state == SLOT_DAMAGED) {
                out->any_damaged = true;
            }
            if (info->state == SLOT_VALID &&
                (!out->any_valid || newer(info->sequence, out->newest))) {
                out->any_valid = true;
                out->copy = c;
                out->slot = s;
                out->newest = info->sequence;
            }
        }
    }
    return true;
}

bool update_attempt_store_load(const update_counter_medium_t *medium, bool *present,
                               crux_image_attempt_t *attempt)
{
    area_info_t area;
    if (!read_area(medium, &area)) {
        return false;
    }
    if (!area.any_valid) {
        if (area.any_damaged) {
            return false; /* a record that fails its own check: record_lost, never data */
        }
        *present = false;
        return true;
    }
    const slot_info_t *info = &area.slots[area.copy][area.slot];
    *present = info->present;
    if (info->present) {
        *attempt = info->attempt;
    }
    return true;
}

/* The slot of @p copy that a write may overwrite: the one without the copy's newest record. */
static uint32_t target_slot(const area_info_t *area, uint32_t copy)
{
    int keep = -1;
    for (uint32_t s = 0; s < SLOTS; s++) {
        const slot_info_t *info = &area->slots[copy][s];
        if (info->state == SLOT_VALID &&
            (keep < 0 || newer(info->sequence, area->slots[copy][keep].sequence))) {
            keep = (int)s;
        }
    }
    return keep < 0 ? 0u : 1u - (uint32_t)keep;
}

static bool write_record(const update_counter_medium_t *medium, const crux_image_attempt_t *attempt)
{
    area_info_t area;
    if (!read_area(medium, &area)) {
        return false;
    }
    uint32_t length = area_size(medium);
    uint32_t sequence = area.any_valid ? area.newest + 1u : 1u;
    for (uint32_t c = 0; c < COPIES; c++) {
        uint32_t slot = target_slot(&area, c);
        uint32_t offset = 0;
        uint8_t bytes[UPDATE_COUNTER_AREA_MAX];
        uint8_t back[UPDATE_COUNTER_AREA_MAX];
        memset(bytes, 0, length);
        update_attempt_slot_encode(c, slot, sequence, attempt, bytes);
        if (!update_counter_slot_offset(medium, c, slot, &offset) ||
            !medium->erase(medium->context, offset, medium->page_size) ||
            !medium->write(medium->context, offset, bytes, length) ||
            !medium->read(medium->context, offset, back, length) ||
            memcmp(bytes, back, length) != 0) {
            return false;
        }
    }
    return true;
}

bool update_attempt_store_store(const update_counter_medium_t *medium,
                                const crux_image_attempt_t *attempt)
{
    return attempt != NULL && write_record(medium, attempt);
}

bool update_attempt_store_clear(const update_counter_medium_t *medium)
{
    return write_record(medium, NULL);
}
