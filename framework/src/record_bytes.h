/* SPDX-License-Identifier: Apache-2.0 */
#ifndef RECORD_BYTES_H
#define RECORD_BYTES_H

/* What the records in RAM that a reset keeps have in common: little-endian words and the CRC-32 of
 * IEEE 802.3 (reflected, polynomial 0xEDB88320). ISO C, so that the host tests run them. */

#include <stddef.h>
#include <stdint.h>

#define CRC32_START 0xffffffffu

/* The checksum over more bytes. It starts with CRC32_START and ends with crc32_end(). */
static inline uint32_t crc32_add(uint32_t crc, const uint8_t *data, size_t length)
{
    for (size_t index = 0; index < length; index++) {
        crc ^= data[index];
        for (unsigned bit = 0; bit < 8u; bit++) {
            crc = (crc & 1u) != 0u ? (crc >> 1) ^ 0xedb88320u : crc >> 1;
        }
    }
    return crc;
}

static inline uint32_t crc32_end(uint32_t crc)
{
    return ~crc;
}

static inline void put32(uint8_t *at, uint32_t value)
{
    at[0] = (uint8_t)value;
    at[1] = (uint8_t)(value >> 8);
    at[2] = (uint8_t)(value >> 16);
    at[3] = (uint8_t)(value >> 24);
}

static inline uint32_t get32(const uint8_t *at)
{
    return (uint32_t)at[0] | ((uint32_t)at[1] << 8) | ((uint32_t)at[2] << 16) |
           ((uint32_t)at[3] << 24);
}

#endif
