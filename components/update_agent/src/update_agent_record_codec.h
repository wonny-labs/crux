/*
 * The attempt record as a record provider stores it (row U2): a format version, the attempt, a
 * sequence number and a CRC-32 of its own, so that a store does not rely on the medium's own check
 * alone. Pure functions, private to the update agent and its providers.
 *
 * Layout, little-endian, 20 bytes:
 *   0  format (UPDATE_RECORD_FORMAT)    1  slot (0 or 1)       2  requested (0 or 1)
 *   3  major    4  minor    5-6  revision    7  reserved (0)    8-11  build
 *   12-15  sequence    16-19  CRC-32 over bytes 0 to 15
 * The CRC is CRC-32/ISO-HDLC (reflected polynomial 0xEDB88320, initial and final value
 * 0xFFFFFFFF), the CRC that Zephyr's crc32_ieee() computes.
 */
#ifndef CRUX_UPDATE_AGENT_RECORD_CODEC_H
#define CRUX_UPDATE_AGENT_RECORD_CODEC_H

#include <crux/image_state.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define UPDATE_RECORD_FORMAT 1u
#define UPDATE_RECORD_ENCODED_SIZE 20u

/** CRC-32/ISO-HDLC of @p length bytes. */
uint32_t update_record_crc32(const uint8_t *data, size_t length);

/** Encodes @p attempt and @p sequence into @p out. */
void update_record_encode(const crux_image_attempt_t *attempt, uint32_t sequence,
                          uint8_t out[UPDATE_RECORD_ENCODED_SIZE]);

/**
 * Decodes a record. Returns false, and changes nothing, when the length, the format, a field or the
 * CRC is wrong: a torn or damaged record is never data.
 */
bool update_record_decode(const uint8_t *bytes, size_t length, crux_image_attempt_t *attempt,
                          uint32_t *sequence);

#endif /* CRUX_UPDATE_AGENT_RECORD_CODEC_H */
