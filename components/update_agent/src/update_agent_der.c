/* DER Ecdsa-Sig-Value to raw r and s. See update_agent_der.h. */
#include "update_agent_der.h"

#include <string.h>

#define DER_SEQUENCE 0x30u
#define DER_INTEGER 0x02u
#define DER_SHORT_LENGTH_MAX 0x7Fu

/*
 * Reads one INTEGER at der[*at] into a 32-byte big-endian scalar. Strict DER: a short-form length,
 * a positive value, no redundant leading zero, not zero, and at most 32 bytes of magnitude.
 */
static bool read_integer(const uint8_t *der, size_t end, size_t *at,
                         uint8_t out[UPDATE_ECDSA_P256_SCALAR_SIZE])
{
    if (end - *at < 2u || der[*at] != DER_INTEGER || der[*at + 1u] > DER_SHORT_LENGTH_MAX) {
        return false;
    }
    size_t length = der[*at + 1u];
    size_t start = *at + 2u;
    if (length == 0 || end - start < length) {
        return false;
    }
    const uint8_t *value = &der[start];
    if ((value[0] & 0x80u) != 0) {
        return false; /* negative */
    }
    if (length > 1u && value[0] == 0 && (value[1] & 0x80u) == 0) {
        return false; /* a leading zero that is not needed for the sign */
    }
    size_t skip = value[0] == 0 ? 1u : 0u;
    size_t magnitude = length - skip;
    if (magnitude > UPDATE_ECDSA_P256_SCALAR_SIZE || magnitude == 0) {
        return false; /* too large for P-256, or zero */
    }
    memset(out, 0, UPDATE_ECDSA_P256_SCALAR_SIZE);
    memcpy(&out[UPDATE_ECDSA_P256_SCALAR_SIZE - magnitude], &value[skip], magnitude);
    *at = start + length;
    return true;
}

bool update_ecdsa_der_to_raw(const uint8_t *der, size_t der_length,
                             uint8_t raw[UPDATE_ECDSA_P256_RAW_SIZE])
{
    if (der == NULL || der_length < 2u || der[0] != DER_SEQUENCE ||
        der[1] > DER_SHORT_LENGTH_MAX || (size_t)der[1] + 2u != der_length) {
        return false;
    }
    size_t at = 2;
    if (!read_integer(der, der_length, &at, raw) ||
        !read_integer(der, der_length, &at, &raw[UPDATE_ECDSA_P256_SCALAR_SIZE])) {
        return false;
    }
    return at == der_length;
}
