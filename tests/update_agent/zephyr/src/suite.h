/* SPDX-License-Identifier: Apache-2.0 */
/* Shared pieces of the update agent's native_sim suite. */
#ifndef CRUX_UPDATE_AGENT_NATIVE_SUITE_H
#define CRUX_UPDATE_AGENT_NATIVE_SUITE_H

#include <crux/update_agent.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <zephyr/devicetree.h>

/*
 * 1 when the slots lie on the eMMC model through the crux,flash-disk driver (emmc.overlay, write
 * block 512), 0 when they are native_sim's own partitions on the flash simulator (write block 1).
 * The attempt record stays on the flash simulator in both.
 */
#define SUITE_SLOTS_ON_EMMC                                                                        \
    DT_NODE_HAS_COMPAT(DT_GPARENT(DT_NODELABEL(slot0_partition)), crux_flash_disk)

#define SUITE_HEADER_SIZE 0x200u
#define SUITE_LOAD_ADDRESS 0x80000000u
#define SUITE_BODY_SIZE 6000u
#define SUITE_IMAGE_MAX (SUITE_HEADER_SIZE + SUITE_BODY_SIZE + 160u)

extern const crux_update_config_t suite_config;

/* image.c: signed test images in the MCUboot layout, with keys generated at run time. */
void image_keys_init(void);
/**
 * Builds an image of the version; @p foreign_key signs it with a key the agent does not trust.
 * With CONFIG_CRUX_UPDATE_AGENT_COUNTER the image carries a protected security counter entry of
 * 1, so the cases written for the default configuration keep their meaning.
 */
size_t image_build(uint8_t *out, size_t capacity, uint8_t major, uint8_t minor, uint16_t revision,
                   bool foreign_key);
/** As image_build(), with a protected security counter entry of @p counter, or none. */
size_t image_build_counter(uint8_t *out, size_t capacity, uint8_t major, uint8_t minor,
                           uint16_t revision, bool foreign_key, bool counter_entry,
                           uint32_t counter);
/** The key that signs a test image. */
typedef enum {
    IMAGE_SIGNER_ACTIVE = 0,  /**< the composition's active key */
    IMAGE_SIGNER_STANDBY = 1, /**< the composition's standby key */
    IMAGE_SIGNER_FOREIGN = 2  /**< a key the agent does not trust */
} image_signer_t;
/** As image_build_counter(), signed by @p signer. */
size_t image_build_signed(uint8_t *out, size_t capacity, uint8_t major, uint8_t minor,
                          uint16_t revision, image_signer_t signer, bool counter_entry,
                          uint32_t counter);

/* counter_store.c: the fake counter store, two copies, of the configuration with the check on. */
typedef enum {
    COUNTER_STORE_OK = 0,
    COUNTER_STORE_EMPTY = 1,
    COUNTER_STORE_CORRUPT = 2,
    COUNTER_STORE_MIXED = 3 /**< counter_store_get() only: the copies differ. */
} counter_store_state_t;
/** Sets both copies and clears the call counts. */
void counter_store_set(counter_store_state_t state, uint32_t value);
/** The state of both copies, and the value when it is OK; MIXED when the copies differ. */
counter_store_state_t counter_store_get(uint32_t *value);
/** Store calls, one per copy written. */
size_t counter_store_calls(void);
size_t counter_store_corrupt_calls(void);
/** The public key of the active signing key, as an uncompressed point. */
void image_public_key(const uint8_t **key, size_t *length);
/** The public key of the standby signing key, as an uncompressed point. */
void image_standby_public_key(const uint8_t **key, size_t *length);

/* composition.c: the boot data and the hooks that a composition supplies. */
void composition_set_running_slot(bool present, crux_image_slot_t slot);
/** What the composition's standby key hook returns. */
typedef enum {
    COMPOSITION_STANDBY_PRESENT = 0, /**< the standby public key */
    COMPOSITION_STANDBY_ABSENT = 1,  /**< false: the composition has no standby key */
    COMPOSITION_STANDBY_BROKEN = 2,  /**< true, with a length one byte short */
    COMPOSITION_STANDBY_INVALID = 3  /**< true, 65 bytes that are not a point on the curve */
} composition_standby_t;
void composition_set_standby(composition_standby_t mode);
size_t composition_progress_calls(void);

/* model.c: the bootloader's select and erase rules on the flash simulator, between two boots. */
void model_erase_all(void);
void model_install_confirmed(crux_image_slot_t slot, const uint8_t *image, size_t size);
void model_boot(void);
bool model_slot_blank(crux_image_slot_t slot);
/** The model's version rule, over bootutil's struct image_version: -1, 0 or 1 (case V2). */
int model_version_compare(const crux_image_version_t *a, const crux_image_version_t *b);

/* flash_cut.c: freezes the flash simulator after a number of byte writes and unit erases. */
void flash_cut_init(void);
void flash_cut_arm(uint32_t operations);
void flash_cut_disarm(void);
uint32_t flash_cut_operations(void);
bool flash_cut_fired(void);

#endif /* CRUX_UPDATE_AGENT_NATIVE_SUITE_H */
