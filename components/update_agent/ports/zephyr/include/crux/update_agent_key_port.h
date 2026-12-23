/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file
 * @brief The key port of the update agent: two functions that the product implements, which return
 *        the public keys that verify an image.
 *
 * Status: Experimental. A change is listed in the release notes. See
 * docs/update-agent-contract.md#trusted-keys.
 *
 * Crux declares the two functions and the product defines both, in a source that links
 * crux::update_agent_key_port. An image with CONFIG_CRUX_UPDATE_AGENT that lacks one of them does
 * not link. The header names no native type and does not give the update agent's own interface.
 *
 * Return the keys that the bootloader holds: the agent then refuses an image that the bootloader
 * would refuse, before it erases the staging slot. The two functions choose the keys of the agent
 * only, and do not change what the bootloader accepts.
 *
 * Both are called on the thread of the agent's caller, at every signature check: of a new image
 * and, with the security counter check, of the running image. The bytes are read during that check
 * only. Neither function may call the update agent.
 */
#ifndef CRUX_UPDATE_AGENT_KEY_PORT_H
#define CRUX_UPDATE_AGENT_KEY_PORT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** The size of an uncompressed P-256 public key point: 0x04, then X and Y of 32 bytes each. */
#define CRUX_UPDATE_ZEPHYR_PUBLIC_KEY_SIZE 65u

/**
 * The active ECDSA P-256 public key, as an uncompressed point (the PSA Crypto import format of a
 * SECP R1 public key).
 *
 * Every image is refused with CRUX_UPDATE_ERR_SIGNATURE when this returns false, or when it returns
 * a key without bytes, a key that is not CRUX_UPDATE_ZEPHYR_PUBLIC_KEY_SIZE bytes long, or a key
 * that PSA Crypto does not import (not a valid point).
 *
 * @param[out] key    The first byte of the key.
 * @param[out] length The length of the key in bytes.
 * @return false when no key is available. The outputs are then ignored.
 */
bool crux_update_zephyr_public_key(const uint8_t **key, size_t *length);

/**
 * The standby ECDSA P-256 public key, in the same format. An image verifies when the active key or
 * this key accepts its signature, so a product can move its signing to the standby key without a
 * new bootloader.
 *
 * A standby key that is not usable, as above, refuses every image, also one that the active key
 * signed (fail closed): both keys are checked at every signature check, so such a key is found
 * before a rotation needs it.
 *
 * @param[out] key    The first byte of the key.
 * @param[out] length The length of the key in bytes.
 * @return false when the product has no standby key. The active key alone is then used.
 */
bool crux_update_zephyr_standby_public_key(const uint8_t **key, size_t *length);

#ifdef __cplusplus
}
#endif

#endif /* CRUX_UPDATE_AGENT_KEY_PORT_H */
