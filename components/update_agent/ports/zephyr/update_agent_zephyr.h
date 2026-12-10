/* SPDX-License-Identifier: Apache-2.0 */
/*
 * What a Zephyr composition of the update agent supplies, and the test controls of its providers.
 * Not a public header of the agent: a composition that links the Zephyr providers includes it.
 * Experimental, like crux/update_agent.h.
 *
 * A composition defines three functions, which the providers call:
 *
 * - crux_update_zephyr_public_key(): the active public key that the signature check uses (row W5:
 *   the check is required, and the key is a composition input). How a product obtains the key is
 *   open question Q3 of the update agent proposal; this hook leaves it to the composition.
 * - crux_update_zephyr_standby_public_key(): the standby public key, which the signature check
 *   also accepts, so that a product can move its signing to the standby key without a new
 *   bootloader. It returns false when the composition has no standby key.
 * - crux_update_port_progress() of src/update_agent_port.h: called between two sector operations,
 *   for example to feed a watchdog.
 *
 * Partitions, by node label: slot0_partition and slot1_partition (MCUboot's image 0 slots), and
 * crux_update_record_partition, the dedicated attempt record partition of row W3, at least two
 * erase sectors for NVS (CONFIG_CRUX_UPDATE_AGENT_RECORD). The ZMS provider needs a device that
 * reports explicit erase and at least three erase pages: two ZMS sectors and its clear marker.
 */
#ifndef CRUX_UPDATE_AGENT_ZEPHYR_H
#define CRUX_UPDATE_AGENT_ZEPHYR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** The size of an uncompressed P-256 public key point: 0x04, then X and Y of 32 bytes each. */
#define CRUX_UPDATE_ZEPHYR_PUBLIC_KEY_SIZE 65u

/**
 * Supplied by the composition: the active ECDSA P-256 public key that verifies an image's
 * signature, as an uncompressed point (the PSA Crypto import format of a SECP R1 public key).
 * Returns false when no key is available, and every image is then refused with
 * CRUX_UPDATE_ERR_SIGNATURE. A key that is returned without bytes, that is not
 * CRUX_UPDATE_ZEPHYR_PUBLIC_KEY_SIZE bytes long, or that PSA Crypto does not import (not a valid
 * point) also refuses every image.
 */
bool crux_update_zephyr_public_key(const uint8_t **key, size_t *length);

/**
 * Supplied by the composition: the standby ECDSA P-256 public key, in the same format. An image
 * verifies when the active key or this key accepts its signature. Returns false when the
 * composition has no standby key; the active key alone is then used. A key that is returned
 * without bytes, that is not CRUX_UPDATE_ZEPHYR_PUBLIC_KEY_SIZE bytes long, or that PSA Crypto does
 * not import refuses every image with CRUX_UPDATE_ERR_SIGNATURE, the active key's included (fail
 * closed); both keys are checked at every signature check, so such a key is found before a
 * rotation needs it. Both hooks are called on the agent caller's thread at every signature check,
 * and the bytes they return are read only during that check. Embed the same keys in the bootloader
 * (docs/update-agent-contract.md, "Trusted keys").
 */
bool crux_update_zephyr_standby_public_key(const uint8_t **key, size_t *length);

/**
 * Test control: forgets the record provider's mounted state and sequence number, as a reset does.
 * Called by a test composition between two simulated boots. A product never calls it.
 */
void crux_update_zephyr_record_reset(void);

#ifdef __cplusplus
}
#endif

#endif /* CRUX_UPDATE_AGENT_ZEPHYR_H */
