/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The attempt record store over record slots: the record port (update_agent_port.h) on a medium
 * whose write block may be as large as one 512-byte eMMC sector, where Zephyr NVS cannot run (NVS
 * refuses a write block above 32 bytes). Portable C, private to the update agent and its providers.
 * A provider maps its storage onto update_counter_medium_t (update_agent_counter_store.h) and
 * implements crux_update_port_record_load(), _store() and _clear() with the three functions below.
 *
 * Layout: the counter store's layout (update_counter_slot_offset()): an area of at least four
 * erase pages, two copies, each copy two record slots at the start of their own pages, copy 0 in
 * the first two pages and copy 1 in the last two. A slot holds one record, padded with zero bytes
 * to a whole number of write blocks.
 *
 * Record, little-endian, 32 bytes:
 *   0-3   magic UPDATE_ATTEMPT_SLOT_MAGIC        4  format (UPDATE_ATTEMPT_SLOT_FORMAT)
 *   5     copy (0 or 1)                          6  slot (0 or 1)
 *   7     kind: 1 holds an attempt, 0 records a clear
 *   8-27  the attempt record (update_agent_record_codec.h): format, attempt, sequence and its own
 *         CRC-32; an all-zero attempt for a clear. Its sequence orders the records.
 *   28-31 CRC-32/ISO-HDLC over bytes 0 to 27 (update_record_crc32())
 * The copy and slot bytes bind a record to the place it was written for. Each slot reads as valid,
 * erased (every byte 0x00, or every byte 0xFF: an eMMC reports either), damaged or unreadable.
 *
 * Load: any slot unreadable -> false. Otherwise the valid record with the newest sequence (serial
 * number arithmetic) across both copies decides: an attempt is returned, a clear reads as no
 * record. No valid record and every slot erased -> no record. No valid record and a slot damaged
 * -> false: the agent starts with record_lost (TR5). That is also what a cut during the very first
 * store can leave, as a torn store must be detected and never accepted.
 *
 * Store and clear write the newest sequence plus 1 into copy 0, then copy 1: in each copy, the slot
 * that does not hold that copy's newest valid record (slot 0 when it has none). Each write erases
 * the slot's page, writes the record and reads it back. A cut at any point leaves every other slot
 * as it was, so load returns the new record or the previous one; true only when both copies hold
 * the new record. Store and clear refuse when a slot cannot be read.
 *
 * Security limit: the CRCs detect damage, not tampering. The attempt record carries no security
 * decision: the security counter has its own store.
 *
 * Not reentrant: the update agent's lock serialises every port call.
 */
#ifndef CRUX_UPDATE_AGENT_ATTEMPT_STORE_H
#define CRUX_UPDATE_AGENT_ATTEMPT_STORE_H

#include "update_agent_counter_store.h"

#include <crux/image_state.h>
#include <stdbool.h>
#include <stdint.h>

#define UPDATE_ATTEMPT_SLOT_MAGIC 0x43525441u /* "ATRC" in little-endian byte order */
#define UPDATE_ATTEMPT_SLOT_FORMAT 1u
#define UPDATE_ATTEMPT_SLOT_SIZE 32u

/**
 * Encodes a slot record. @p attempt NULL encodes a clear. @p copy and @p slot are below 2.
 */
void update_attempt_slot_encode(uint32_t copy, uint32_t slot, uint32_t sequence,
                                const crux_image_attempt_t *attempt,
                                uint8_t out[UPDATE_ATTEMPT_SLOT_SIZE]);

/**
 * Decodes a slot record written for @p copy and @p slot. Returns false, and changes nothing, when
 * a field or either CRC is wrong. *present is false for a clear, and *attempt is then unchanged.
 */
bool update_attempt_slot_decode(const uint8_t bytes[UPDATE_ATTEMPT_SLOT_SIZE], uint32_t copy,
                                uint32_t slot, uint32_t *sequence, bool *present,
                                crux_image_attempt_t *attempt);

/** crux_update_port_record_load() over @p medium. */
bool update_attempt_store_load(const update_counter_medium_t *medium, bool *present,
                               crux_image_attempt_t *attempt);

/** crux_update_port_record_store() over @p medium. */
bool update_attempt_store_store(const update_counter_medium_t *medium,
                                const crux_image_attempt_t *attempt);

/** crux_update_port_record_clear() over @p medium. */
bool update_attempt_store_clear(const update_counter_medium_t *medium);

#endif /* CRUX_UPDATE_AGENT_ATTEMPT_STORE_H */
