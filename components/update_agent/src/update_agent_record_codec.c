/* The attempt record encoding. See update_agent_record_codec.h. */
#include "update_agent_record_codec.h"

#define CRC_OFFSET 16u
#define RESERVED_OFFSET 7u

uint32_t update_record_crc32(const uint8_t *data, size_t length)
{
    /* Bitwise CRC-32/ISO-HDLC: small, and the record is 16 bytes. */
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < length; i++) {
        crc ^= data[i];
        for (unsigned bit = 0; bit < 8u; bit++) {
            crc = (crc & 1u) != 0 ? (crc >> 1) ^ 0xEDB88320u : crc >> 1;
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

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

void update_record_encode(const crux_image_attempt_t *attempt, uint32_t sequence,
                          uint8_t out[UPDATE_RECORD_ENCODED_SIZE])
{
    out[0] = UPDATE_RECORD_FORMAT;
    out[1] = attempt->slot;
    out[2] = attempt->requested ? 1u : 0u;
    out[3] = attempt->version.major;
    out[4] = attempt->version.minor;
    out[5] = (uint8_t)attempt->version.revision;
    out[6] = (uint8_t)(attempt->version.revision >> 8);
    out[RESERVED_OFFSET] = 0;
    put_u32(&out[8], attempt->version.build);
    put_u32(&out[12], sequence);
    put_u32(&out[CRC_OFFSET], update_record_crc32(out, CRC_OFFSET));
}

bool update_record_decode(const uint8_t *bytes, size_t length, crux_image_attempt_t *attempt,
                          uint32_t *sequence)
{
    if (length != UPDATE_RECORD_ENCODED_SIZE ||
        get_u32(&bytes[CRC_OFFSET]) != update_record_crc32(bytes, CRC_OFFSET)) {
        return false;
    }
    if (bytes[0] != UPDATE_RECORD_FORMAT || bytes[1] >= CRUX_IMAGE_SLOT_COUNT || bytes[2] > 1u ||
        bytes[RESERVED_OFFSET] != 0) {
        return false;
    }
    attempt->slot = bytes[1];
    attempt->requested = bytes[2] == 1u;
    attempt->version.major = bytes[3];
    attempt->version.minor = bytes[4];
    attempt->version.revision = (uint16_t)((unsigned)bytes[5] | ((unsigned)bytes[6] << 8));
    attempt->version.build = get_u32(&bytes[8]);
    *sequence = get_u32(&bytes[12]);
    return true;
}
