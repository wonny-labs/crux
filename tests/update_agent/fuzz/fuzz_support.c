/* SPDX-License-Identifier: Apache-2.0 */
/* Shared parts of the update agent's fuzz targets. See fuzz_support.h. */
#include "fuzz_support.h"

#include "update_agent_der.h"

#include <stdlib.h>
#include <string.h>

#define HEX_LINE_BYTES 32u

const char *fuzz_context;

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the order of the assert() message
_Noreturn void fuzz_fail(const char *expression, const char *file, int line)
{
    printf("property failed: %s (%s:%d)\n", expression, file, line);
    if (fuzz_context != NULL) {
        printf("input: %s\n", fuzz_context);
    }
    (void)fflush(stdout);
    abort();
}

static int digit_value(int character)
{
    if (character >= '0' && character <= '9') {
        return character - '0';
    }
    if (character >= 'a' && character <= 'f') {
        return character - 'a' + 10;
    }
    if (character >= 'A' && character <= 'F') {
        return character - 'A' + 10;
    }
    return -1;
}

static bool is_space(int character)
{
    return character == ' ' || character == '\t' || character == '\n' || character == '\r';
}

bool fuzz_hex_read(FILE *file, uint8_t *buffer, size_t capacity, size_t *size)
{
    int high = -1;
    int character = 0;
    *size = 0;
    while ((character = fgetc(file)) != EOF) {
        if (is_space(character)) {
            continue;
        }
        const int value = digit_value(character);
        if (value < 0) {
            return false;
        }
        if (high < 0) {
            high = value;
            continue;
        }
        if (*size == capacity) {
            return false;
        }
        buffer[(*size)++] = (uint8_t)((high << 4) | value);
        high = -1;
    }
    return high < 0 && ferror(file) == 0;
}

void fuzz_hex_write(FILE *file, const uint8_t *data, size_t size)
{
    for (size_t at = 0; at < size; at++) {
        (void)fprintf(file, "%02x", data[at]);
        if ((at + 1u) % HEX_LINE_BYTES == 0 || at + 1u == size) {
            (void)fputc('\n', file);
        }
    }
}

size_t fuzz_der_encode(const uint8_t raw[64], uint8_t out[FUZZ_DER_SIGNATURE_MAX])
{
    size_t at = 2;
    for (size_t part = 0; part < 2u; part++) {
        const uint8_t *value = &raw[part * 32u];
        size_t skip = 0;
        while (skip < 31u && value[skip] == 0) {
            skip++;
        }
        const bool pad = (value[skip] & 0x80u) != 0;
        out[at++] = 0x02;
        out[at++] = (uint8_t)(32u - skip + (pad ? 1u : 0u));
        if (pad) {
            out[at++] = 0x00;
        }
        memcpy(&out[at], &value[skip], 32u - skip);
        at += 32u - skip;
    }
    out[0] = 0x30;
    out[1] = (uint8_t)(at - 2u);
    return at;
}

static bool all_zero(const uint8_t *bytes, size_t length)
{
    for (size_t at = 0; at < length; at++) {
        if (bytes[at] != 0) {
            return false;
        }
    }
    return true;
}

void fuzz_check_signature(const uint8_t *der, size_t length)
{
    uint8_t raw[UPDATE_ECDSA_P256_RAW_SIZE];
    if (!update_ecdsa_der_to_raw(der, length, raw)) {
        return;
    }
    FUZZ_REQUIRE(!all_zero(raw, UPDATE_ECDSA_P256_SCALAR_SIZE));
    FUZZ_REQUIRE(!all_zero(&raw[UPDATE_ECDSA_P256_SCALAR_SIZE], UPDATE_ECDSA_P256_SCALAR_SIZE));
    uint8_t again[FUZZ_DER_SIGNATURE_MAX];
    const size_t again_length = fuzz_der_encode(raw, again);
    FUZZ_REQUIRE(again_length == length);
    FUZZ_REQUIRE(memcmp(again, der, length) == 0);
}
