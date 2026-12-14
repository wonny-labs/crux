/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The trusted key rule of the verify provider: an image's signature verifies when the active key
 * or the standby key accepts it, and every image is refused when the key set is not usable. Pure,
 * private to the update agent and its verify provider; the provider supplies the check for one key
 * (ports/zephyr/update_agent_psa.c does it with PSA Crypto).
 */
#ifndef CRUX_UPDATE_AGENT_KEYS_H
#define CRUX_UPDATE_AGENT_KEYS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** The size of a trusted key: an uncompressed P-256 point, 0x04 then X and Y of 32 bytes each. */
#define UPDATE_TRUSTED_KEY_SIZE 65u

/** The number of trusted keys: index 0 is the active key, index 1 the standby key. */
#define UPDATE_TRUSTED_KEYS 2u

/** One trusted key as the composition supplied it. */
typedef struct {
    bool present;       /**< The composition's hook returned true. */
    const uint8_t *key; /**< The key bytes; only read when present. */
    size_t length;      /**< The key length; only read when present. */
} update_trusted_key_t;

/** The result of the signature check with one key. */
typedef enum {
    UPDATE_KEY_NO_MATCH = 0, /**< The key is usable and does not verify the signature. */
    UPDATE_KEY_MATCH = 1,    /**< The key verifies the signature. */
    UPDATE_KEY_UNUSABLE = 2  /**< The key cannot be used, for example it is not a valid point. */
} update_key_result_t;

/** Checks the signature with one key. @p context is the caller's, passed through unchanged. */
typedef update_key_result_t (*update_key_verify_t)(const uint8_t *key, size_t length,
                                                   void *context);

/**
 * Verifies with the trusted keys: the active key, then the standby key when it is present. Every
 * present key is checked, so that a key that cannot be used is found at the first check. Returns
 * true when one key matches and no key is unusable.
 *
 * Fails closed: returns false without calling @p verify when @p keys or @p verify is NULL, when the
 * active key is absent, or when a present key has no bytes or is not UPDATE_TRUSTED_KEY_SIZE bytes
 * long; returns false when @p verify reports a key as unusable. An absent standby key is not an
 * error: the active key alone is then checked.
 */
bool update_trusted_keys_verify(const update_trusted_key_t keys[UPDATE_TRUSTED_KEYS],
                                update_key_verify_t verify, void *context);

#endif /* CRUX_UPDATE_AGENT_KEYS_H */
