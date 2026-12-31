/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Private ports of the update agent's core. Not a public header: it is not under include/, no
 * usage target exports it, and only a provider and the core include it. A composition links one
 * provider of each port. The Host fakes of the tests implement them over memory; the Zephyr
 * providers (flash areas, NVS, PSA Crypto) are in ports/zephyr.
 *
 * Every port function returns true on success, except crux_update_port_counter_load() and
 * crux_update_port_boot_protection_read(), which return one of several results. A provider carries
 * no Zephyr or bootloader type across this seam.
 */
#ifndef CRUX_UPDATE_AGENT_PORT_H
#define CRUX_UPDATE_AGENT_PORT_H

#include <crux/update_agent.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Slot port: the staging slot. Sectors are uniform; sector 0 holds the image header. The trailer
 * area is the last trailer_size bytes of the slot, and the capacity for an image is size minus
 * trailer_size. A provider refuses a slot that is not the staging slot of this boot.
 *
 * The core refuses a geometry outside these limits before any write (CRUX_UPDATE_ERR_WRITE): size
 * a non-zero multiple of sector_size, trailer_size below size, and write_block non-zero, at most
 * 512 bytes (the core's chunk, one eMMC sector), dividing 512 and dividing sector_size. A medium
 * with a larger write block needs the core's chunk widened first.
 */
typedef struct {
    uint32_t size;         /**< The whole slot, trailer included. A multiple of sector_size. */
    uint32_t sector_size;  /**< The erase unit. */
    uint32_t trailer_size; /**< The bootloader's trailer area at the end of the slot. */
    uint32_t write_block;  /**< Writes are whole multiples of this, at offsets aligned to it. */
    uint8_t erased_value;  /**< What an erased byte reads as. */
} crux_update_port_slot_geometry_t;

bool crux_update_port_slot_geometry(crux_image_slot_t slot, crux_update_port_slot_geometry_t *geo);
bool crux_update_port_slot_erase(crux_image_slot_t slot, uint32_t sector);
/** Whether every byte of the sector reads as the erased value. */
bool crux_update_port_slot_sector_blank(crux_image_slot_t slot, uint32_t sector, bool *blank);
bool crux_update_port_slot_write(crux_image_slot_t slot, uint32_t offset, const void *data,
                                 uint32_t length);
bool crux_update_port_slot_read(crux_image_slot_t slot, uint32_t offset, void *data,
                                uint32_t length);

/*
 * Record port: the attempt record. store() returns true only when the record is durable. After a
 * power cut at any point of a store, load() returns the new record or the previous one, never a
 * mixture, and a torn store is detected, not accepted (row U2). load() returns false when the
 * store cannot be read, or when it holds a record that fails its own check; *present is then
 * meaningless.
 */
bool crux_update_port_record_load(bool *present, crux_image_attempt_t *attempt);
bool crux_update_port_record_store(const crux_image_attempt_t *attempt);
bool crux_update_port_record_clear(void);

/*
 * Verify port: SHA-256 in two independent contexts and the signature check over a digest. The
 * public key is the provider's composition input. The signature is the value of the image's
 * ECDSA signature entry as the image carries it. @p key_hash is NULL, and then any trusted key may
 * have made the signature, or it is the value of the image's key-hash entry: then the key that made
 * the signature must also have this SHA-256, taken over its DER SubjectPublicKeyInfo as MCUboot
 * does (bootutil_find_key()).
 */
#define CRUX_UPDATE_DIGEST_SIZE 32u

typedef enum {
    CRUX_UPDATE_HASH_IMAGE = 0, /**< The range the image's SHA-256 entry covers. */
    CRUX_UPDATE_HASH_COPY = 1   /**< Every byte of the image, for the read-back compare. */
} crux_update_hash_context_t;

bool crux_update_port_hash_begin(crux_update_hash_context_t context);
bool crux_update_port_hash_update(crux_update_hash_context_t context, const void *data,
                                  size_t length);
bool crux_update_port_hash_finish(crux_update_hash_context_t context,
                                  uint8_t digest[CRUX_UPDATE_DIGEST_SIZE]);
bool crux_update_port_signature_verify(const uint8_t digest[CRUX_UPDATE_DIGEST_SIZE],
                                       const uint8_t *signature, size_t signature_length,
                                       const uint8_t *key_hash);

/*
 * Security counter ports, used only when the core is built with CRUX_UPDATE_AGENT_COUNTER
 * (CONFIG_CRUX_UPDATE_AGENT_COUNTER on Zephyr). A composition without that option links none of
 * them. The core parses, verifies and compares; a provider only reads and writes.
 *
 * The store holds the stored minimum, the value that a candidate's security counter must not fall
 * below, in CRUX_UPDATE_PORT_COUNTER_COPIES independent copies. The core combines them: it uses the
 * higher valid copy, repairs a copy that is damaged, empty or lower at its next write, and applies
 * its rules for a damaged store only when no copy is valid. For each copy, load() reports one of
 * four exclusive results with its own integrity check. store() returns true only when the value is
 * durable in that copy, never changes the other copy, and refuses a value lower than a valid one
 * in that copy. After a power cut during a store, that copy holds the previous value, the new
 * value, or fails its integrity check; it never holds another value that passes the check.
 *
 * The store must survive a product reset and any erase of product data: no factory reset, settings
 * erase or file system format may clear it, and it must not share storage with the attempt record.
 * The core has no port that clears it.
 */
#define CRUX_UPDATE_PORT_COUNTER_COPIES 2u

typedef enum {
    CRUX_UPDATE_PORT_COUNTER_OK = 0,      /**< *value holds the copy's stored minimum. */
    CRUX_UPDATE_PORT_COUNTER_EMPTY = 1,   /**< Never written. */
    CRUX_UPDATE_PORT_COUNTER_CORRUPT = 2, /**< The copy fails its integrity check. */
    CRUX_UPDATE_PORT_COUNTER_IO = 3       /**< The copy could not be read. */
} crux_update_port_counter_result_t;

/* @p copy is below CRUX_UPDATE_PORT_COUNTER_COPIES. */
crux_update_port_counter_result_t crux_update_port_counter_load(uint32_t copy, uint32_t *value);
bool crux_update_port_counter_store(uint32_t copy, uint32_t value);

/*
 * Read-only bytes of the running image, from the start of its slot, so that the core can verify it
 * (SHA-256 and signature, through the verify port) and read its security counter. The slot port
 * keeps refusing the running slot; this read is the only access to it.
 */
bool crux_update_port_running_read(uint32_t offset, void *data, uint32_t length);

/*
 * Called at most once per boot, when no copy is valid and at least one failed its integrity check
 * during an update or after a confirm. @p recovered is true
 * when the stored minimum fell back to the running image's verified security counter @p value,
 * and false when no verified running counter exists and the update was refused (@p value is then
 * 0). It must not call any function of the agent. On Zephyr Crux supplies it: as a security event
 * (update_agent_security_events.c), or as a log line (ports/zephyr/update_agent_counter_log.c) in
 * an image without the security events.
 */
void crux_update_port_counter_corrupt(bool recovered, uint32_t value);

/*
 * Called at most once per boot, when a copy of the store cannot be read
 * (CRUX_UPDATE_PORT_COUNTER_IO) during an update or after a confirm. The update was refused, or the
 * raise after the confirm did not happen; what the store holds is not known. The rules and the
 * providers are those of crux_update_port_counter_corrupt().
 */
void crux_update_port_counter_unreadable(void);

/*
 * Boot protection ports, used only when the core is built with CRUX_UPDATE_AGENT_BOOT_PROTECTION
 * (CONFIG_CRUX_UPDATE_AGENT_BOOT_PROTECTION on Zephyr). They tell whether the medium that holds the
 * image slots protects its boot partitions, where the bootloader is, against writes. The first
 * crux_update_start() of a boot that takes the agent's lock reads the state once, before anything
 * else, and goes on whatever the state is.
 *
 * The read must not change the medium or its settings. UNREADABLE is every state that the provider
 * could not establish: a failed or implausible read, a reserved value, an unknown medium. It is the
 * zero value, so that a provider that forgets to answer does not report a protection.
 */
typedef enum {
    CRUX_UPDATE_PORT_BOOT_PROTECTION_UNREADABLE = 0,
    CRUX_UPDATE_PORT_BOOT_PROTECTION_OFF = 1, /**< Read; not every boot partition is protected. */
    CRUX_UPDATE_PORT_BOOT_PROTECTION_ON = 2   /**< Read; every boot partition is protected. */
} crux_update_port_boot_protection_t;

crux_update_port_boot_protection_t crux_update_port_boot_protection_read(void);

/*
 * The report of a state other than ON, at most once per boot: @p readable is true for OFF, and
 * false for UNREADABLE or a value outside the enumeration. It must not call any function of the
 * agent.
 */
void crux_update_port_boot_protection_missing(bool readable);

/*
 * Progress port: shows that the call that holds the agent's lock goes on, so that a supervisor can
 * feed a watchdog. A refused call does not report. The agent calls it
 *
 * - once when a begin, a confirm, an acknowledge or a check of the previous image starts its work;
 * - between two sector operations, with the bytes of the phase;
 * - at every step of a read of a whole image, for the security counter check or of the previous
 *   image.
 *
 * In the first and the last case @p total is 0, there is no byte count, and @p phase is the state
 * before the call. It may call crux_update_cancel(). It must not call any other function of the
 * agent. On Zephyr Crux supplies it, over the progress reports of the service threads.
 */
void crux_update_port_progress(crux_update_state_t phase, uint32_t done, uint32_t total);

/*
 * Test control: forgets everything the agent holds in RAM, as a reset does. Called by a test
 * composition between two simulated boots. A product never calls it.
 */
void crux_update_core_reset(void);

#endif /* CRUX_UPDATE_AGENT_PORT_H */
