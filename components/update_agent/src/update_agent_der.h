/*
 * The image's ECDSA P-256 signature entry holds the DER encoding of Ecdsa-Sig-Value (RFC 3279,
 * section 2.2.3: a SEQUENCE of two INTEGERs r and s), which is the form MCUboot parses. PSA Crypto's
 * psa_verify_hash() takes the raw form: r then s, each 32 bytes big-endian. This converts one to
 * the other. Pure, private to the update agent and its verify provider.
 */
#ifndef CRUX_UPDATE_AGENT_DER_H
#define CRUX_UPDATE_AGENT_DER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define UPDATE_ECDSA_P256_SCALAR_SIZE 32u
#define UPDATE_ECDSA_P256_RAW_SIZE 64u

/**
 * Converts a DER Ecdsa-Sig-Value to raw r and s. Strict: short-form lengths only, the sequence and
 * the two integers fill @p der exactly, each integer is positive, minimally encoded, not zero and at
 * most 32 bytes after its sign byte. Returns false otherwise, and @p raw is then undefined.
 */
bool update_ecdsa_der_to_raw(const uint8_t *der, size_t der_length,
                             uint8_t raw[UPDATE_ECDSA_P256_RAW_SIZE]);

#endif /* CRUX_UPDATE_AGENT_DER_H */
