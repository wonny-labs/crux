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
 */
#define SUITE_SLOTS_ON_EMMC                                                                        \
    DT_NODE_HAS_COMPAT(DT_GPARENT(DT_NODELABEL(slot0_partition)), crux_flash_disk)
/* 1 when the attempt record lies on the eMMC model too (emmc_counter_store.overlay). */
#define SUITE_RECORD_ON_EMMC                                                                       \
    DT_NODE_HAS_COMPAT(DT_GPARENT(DT_NODELABEL(crux_update_record_partition)), crux_flash_disk)

#define SUITE_HEADER_SIZE 0x200u
#define SUITE_LOAD_ADDRESS 0x80000000u
#define SUITE_BODY_SIZE 6000u
#define SUITE_IMAGE_MAX (SUITE_HEADER_SIZE + SUITE_BODY_SIZE + 200u)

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

/*
 * The counter store, two copies, of the configurations with the check on: the RAM fake
 * (counter_store.c), or the flash-area provider on crux_update_counter_partition
 * (counter_store_flash.c).
 */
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
/**
 * Copies written since counter_store_set(): the fake counts store calls; over the partition, the
 * copies whose pages changed, because every store writes a new sequence number.
 */
size_t counter_store_calls(void);
size_t counter_store_corrupt_calls(void);
/** The recovered flag of the last corrupt-store report since counter_store_set(). */
bool counter_store_corrupt_recovered(void);

#if defined(CONFIG_UPDATE_AGENT_NATIVE_IMGTOOL_IMAGE)
/*
 * imgtool_image.c: the image that imgtool signed at build time (imgtool_image.py), version 1.2.0
 * with the protected security counter IMGTOOL_IMAGE_COUNTER (CMakeLists.txt), and its public key.
 */
void imgtool_image(const uint8_t **image, size_t *size);
/** The public key of the image's throwaway signing key, as an uncompressed point. */
void imgtool_public_key(const uint8_t **key, size_t *length);
#endif

#if defined(CONFIG_CRUX_UPDATE_AGENT_COUNTER_STORE_FLASH)
#define COUNTER_PARTITION_SIZE DT_REG_SIZE(DT_NODELABEL(crux_update_counter_partition))
/** The counter partition as the eMMC model would keep it through a power cut. */
void counter_partition_read_persistent(uint8_t out[COUNTER_PARTITION_SIZE]);
/** Erases the whole counter partition, as a tool that wipes it would. */
void counter_partition_erase(void);

/*
 * data_partition.c: the product's data partition on the eMMC model, beside the counter store, with
 * LittleFS and the Settings File backend on it.
 */
/** Mounts the file system, and formats the partition first when it holds none. */
void data_partition_prepare(void);
/** Unmounts the file system when it is mounted. */
void data_partition_unmount(void);
/** Formats the partition with LittleFS; the file system must be unmounted. */
int data_partition_format(void);
/** Erases the whole partition through its flash area; the file system must be unmounted. */
void data_partition_erase(void);
/** FNV-1a over every byte of the partition. */
uint32_t data_partition_digest(void);
/** Saves two settings through the settings subsystem; the file system must be mounted. */
void data_settings_save(void);
/** Whether the settings file exists. */
bool data_settings_present(void);
/** The factory reset's settings erase: the temporary file, then the settings file. */
void data_settings_erase(void);
#endif
/** The public key of the active signing key, as an uncompressed point. */
void image_public_key(const uint8_t **key, size_t *length);
/** The public key of the standby signing key, as an uncompressed point. */
void image_standby_public_key(const uint8_t **key, size_t *length);

/* composition.c: the boot data and the key functions that a composition supplies. */
/** Registers the function that counts the agent's progress. Once, before the first case. */
void composition_init(void);
void composition_set_running_slot(bool present, crux_image_slot_t slot);
/** What the composition's standby key hook returns. */
typedef enum {
    COMPOSITION_STANDBY_PRESENT = 0, /**< the standby public key */
    COMPOSITION_STANDBY_ABSENT = 1,  /**< false: the composition has no standby key */
    COMPOSITION_STANDBY_BROKEN = 2,  /**< true, with a length one byte short */
    COMPOSITION_STANDBY_INVALID = 3, /**< true, 65 bytes that are not a point on the curve */
    COMPOSITION_STANDBY_IMGTOOL = 4  /**< the key of the imgtool-signed image, where it is built */
} composition_standby_t;
void composition_set_standby(composition_standby_t mode);
/**
 * With @p present, the image in @p slot is a release after the change of the signing key: while it
 * runs, the active key hook returns the standby key and the standby key hook returns false
 * (docs/update-agent-contract.md, "Moving to the standby key"). While the other slot runs, the
 * hooks return both keys as before, because the hooks are code of the running image.
 * The hooks follow the slot, not the image: a release after the change that runs from the other
 * slot would get both keys, unless the test calls this again for that slot.
 */
void composition_set_key_change(bool present, crux_image_slot_t slot);
/** The agent's progress reports (CRUX_SERVICE_THREAD_UPDATE) since the start. */
size_t composition_progress_calls(void);

/* model.c: the bootloader's select and erase rules on the flash simulator, between two boots. */
void model_erase_all(void);
void model_install_confirmed(crux_image_slot_t slot, const uint8_t *image, size_t size);
void model_boot(void);
bool model_slot_blank(crux_image_slot_t slot);
/** FNV-1a over every byte of the slot, its trailer included. */
uint32_t model_slot_digest(crux_image_slot_t slot);
/** The model's version rule, over bootutil's struct image_version: -1, 0 or 1 (case V2). */
int model_version_compare(const crux_image_version_t *a, const crux_image_version_t *b);

/* flash_cut.c: freezes the flash simulator after a number of byte writes and unit erases. */
void flash_cut_init(void);
void flash_cut_arm(uint32_t operations);
void flash_cut_disarm(void);
uint32_t flash_cut_operations(void);
bool flash_cut_fired(void);

#endif /* CRUX_UPDATE_AGENT_NATIVE_SUITE_H */
