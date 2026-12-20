/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The security counter store over a small medium: the two copies of the stored minimum that the
 * counter store port asks for (update_agent_port.h), kept on a dedicated storage area such as a
 * partition in the eMMC user area. Portable C, private to the update agent and its providers: a
 * provider maps its storage (a Zephyr flash area, a Host fake) onto update_counter_medium_t and
 * implements crux_update_port_counter_load() and crux_update_port_counter_store() with the two
 * functions below. The core combines the copies; this module keeps each copy on its own.
 *
 * Layout. The area is a whole number of erase pages, at least four. Each copy has two record slots,
 * each slot at the start of its own page: copy 0 in pages 0 and 1, copy 1 in the last two pages, so
 * that the copies lie as far apart as the area allows. A slot holds one record, padded with zero
 * bytes to a whole number of write blocks (the record area).
 *
 * Record, little-endian, 20 bytes:
 *   0-3   magic UPDATE_COUNTER_RECORD_MAGIC     4  format (UPDATE_COUNTER_RECORD_FORMAT)
 *   5     copy (0 or 1)                         6  slot (0 or 1)       7  reserved (0)
 *   8-11  sequence                              12-15  counter (the stored minimum)
 *   16-19 CRC-32/ISO-HDLC over bytes 0 to 15 (update_record_crc32())
 * The copy and slot bytes bind a record to the place it was written for, so a record found at
 * another slot is damage, not data.
 *
 * Each slot reads as one of: valid (the record decodes for that copy and slot, and the rest of the
 * record area is zero bytes), erased (every byte of the record area is 0x00, or every byte is
 * 0xFF), damaged (anything else) or unreadable. Both
 * erased patterns count, because an eMMC reports its erased content per device (0x00 or 0xFF) and
 * a discarded block may read either; the module never assumes one.
 *
 * Copy result (load):
 *   - a slot unreadable                       -> CRUX_UPDATE_PORT_COUNTER_IO
 *   - at least one slot valid                 -> OK, the highest counter of the valid slots
 *   - no slot valid, both erased              -> EMPTY
 *   - no slot valid, at least one damaged     -> CORRUPT
 *
 * Store writes one slot of the copy and leaves the copy's other slot and the other copy alone: the
 * slot that does not hold the copy's value (the valid slot with the highest counter; between equal
 * counters, the newer sequence in serial number arithmetic), or slot 0 when the copy has no valid
 * record. It erases that slot's page, writes the record with the newest valid sequence plus 1, and
 * reads it back. A cut at any point leaves the record that holds the copy's value in place, and
 * each slot lies in native units of its own (page_size is a multiple of native_unit), so the copy
 * then reads as its previous value or the new one; a copy that had no valid record reads as EMPTY,
 * CORRUPT or the new value. The store refuses a value below the copy's value and refuses when a
 * slot of the copy cannot be read.
 *
 * Security limit: the CRC detects damage, not tampering. Whoever can write the medium can forge a
 * record, erase both copies or restore an older image of the area. Only a medium that admits
 * trusted writers alone, such as eMMC RPMB, closes that.
 *
 * Not reentrant: the update agent's lock serialises every port call.
 */
#ifndef CRUX_UPDATE_AGENT_COUNTER_STORE_H
#define CRUX_UPDATE_AGENT_COUNTER_STORE_H

#include "update_agent_port.h"

#include <stdbool.h>
#include <stdint.h>

#define UPDATE_COUNTER_RECORD_MAGIC 0x52544E43u /* "CNTR" in little-endian byte order */
#define UPDATE_COUNTER_RECORD_FORMAT 1u
#define UPDATE_COUNTER_RECORD_SIZE 20u
/* The largest record area: one 512-byte eMMC sector. A larger write block is refused. */
#define UPDATE_COUNTER_AREA_MAX 512u
#define UPDATE_COUNTER_SLOTS 2u

/*
 * The storage area, as offsets from its start. Each function returns true on success. erase()
 * erases whole pages, or on a medium without erase fills them with any value; read() and write()
 * take offsets and lengths that are whole write blocks. A write returns only when it is durable.
 */
typedef struct {
    void *context;
    bool (*read)(void *context, uint32_t offset, void *data, uint32_t length);
    bool (*write)(void *context, uint32_t offset, const void *data, uint32_t length);
    bool (*erase)(void *context, uint32_t offset, uint32_t length);
    uint32_t size;        /**< The whole area, a multiple of page_size. */
    uint32_t page_size;   /**< The erase unit; a multiple of write_block and of native_unit. */
    uint32_t write_block; /**< 1 to UPDATE_COUNTER_AREA_MAX bytes. */
    /** The largest unit that a torn write may damage as a whole (for an eMMC, its native sector
     * or larger); not 0. A page that is a multiple of it keeps each slot in units of its own. */
    uint32_t native_unit;
} update_counter_medium_t;

/** Encodes a record. @p copy and @p slot are below 2. */
void update_counter_record_encode(uint32_t copy, uint32_t slot, uint32_t sequence, uint32_t counter,
                                  uint8_t out[UPDATE_COUNTER_RECORD_SIZE]);

/**
 * Decodes a record written for @p copy and @p slot. Returns false, and changes nothing, when the
 * magic, the format, the copy, the slot, the reserved byte or the CRC is wrong.
 */
bool update_counter_record_decode(const uint8_t bytes[UPDATE_COUNTER_RECORD_SIZE], uint32_t copy,
                                  uint32_t slot, uint32_t *sequence, uint32_t *counter);

/** The offset of a slot in the area, or false for a geometry outside the layout above. */
bool update_counter_slot_offset(const update_counter_medium_t *medium, uint32_t copy, uint32_t slot,
                                uint32_t *offset);

/** One copy's result, as crux_update_port_counter_load() reports it. */
crux_update_port_counter_result_t update_counter_store_load(const update_counter_medium_t *medium,
                                                            uint32_t copy, uint32_t *value);

/** Stores @p value in one copy, as crux_update_port_counter_store() requires. */
bool update_counter_store_store(const update_counter_medium_t *medium, uint32_t copy,
                                uint32_t value);

#endif /* CRUX_UPDATE_AGENT_COUNTER_STORE_H */
