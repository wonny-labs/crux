/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Private ports of the update agent's core. Not a public header: it is not under include/, no
 * usage target exports it, and only a provider and the core include it. A composition links one
 * provider of each port. The Host fakes of the tests implement them over memory; the Zephyr
 * providers (flash areas, NVS, PSA Crypto) are in ports/zephyr.
 *
 * Every port function returns true on success, except crux_update_port_counter_load(), which
 * returns one of four results. A provider carries no Zephyr or bootloader type
 * across this seam.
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
 * ECDSA signature entry as the image carries it.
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
                                       const uint8_t *signature, size_t signature_length);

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
 * 0). The composition records a security event: crux_update_agent_security_events implements
 * this port over crux_security_event_emit(). It must not call any function of the agent.
 */
void crux_update_port_counter_corrupt(bool recovered, uint32_t value);

/*
 * Provisioning, for a composition built with CRUX_UPDATE_AGENT_COUNTER: writes the running image's
 * verified security counter as the first stored minimum. Manufacturing calls it once, after the
 * factory image is programmed and confirmed and after crux_update_start(), so that an image that
 * was never confirmed through the agent is covered before its first update. It is a private
 * function, not part of crux/update_agent.h.
 *
 * Results: CRUX_UPDATE_OK after the write, or without a write when both copies already hold a
 * value at or above the running image's counter (it never lowers; a damaged or lower copy is
 * repaired); CRUX_UPDATE_ERR_NOT_READY (not started, or UNAVAILABLE);
 * CRUX_UPDATE_ERR_NOT_CONFIRMED (the running image is on trial); CRUX_UPDATE_ERR_COUNTER (the
 * running image cannot be read, does not verify or carries no security counter entry);
 * CRUX_UPDATE_ERR_COUNTER_IO (a copy could not be read or written, or no copy is valid and one
 * fails its integrity check: provisioning writes nothing then, and the next crux_update_begin()
 * applies the damaged-store rule); CRUX_UPDATE_ERR_BUSY.
 *
 * With CRUX_UPDATE_AGENT_COUNTER_PROVISIONED, it also refuses an empty store with
 * CRUX_UPDATE_ERR_COUNTER_IO and writes nothing, unless the core is built with
 * CRUX_UPDATE_AGENT_COUNTER_MANUFACTURING, the option of a manufacturing image. Outside that build
 * only crux_update_counter_recovery_finish() writes an empty store.
 */
crux_update_result_t crux_update_counter_provision(void);

/*
 * Counter recovery, for a composition built with CRUX_UPDATE_AGENT_COUNTER: the device's two steps
 * of the service procedure for an unusable store (docs/update-agent-contract.md, "Recovery from an
 * unusable store"). Private functions, not part of crux/update_agent.h; the composition's service
 * session calls them. The service tool does the rest: it programs the release image into the
 * running slot with a confirmed trailer, erases both copies of the store and resets the unit.
 *
 * The request carries two separate facts. authenticated: the composition's service session has
 * authenticated the requester; the agent does not authenticate anyone. minimum_known and minimum:
 * a minimum M of the security counter, established from evidence outside the unit (for example
 * the manufacturer's record of the highest release confirmed on it). An authenticated session
 * without M does not supply M.
 *
 * crux_update_counter_recovery_check() runs before the service writes anything: it verifies the
 * release image from @p release in full, as G6 and G7 verify a candidate, and compares its
 * security counter with M. It writes nothing. crux_update_counter_recovery_finish() runs after the
 * reset: it verifies the running image, writes its counter into both copies (as provisioning
 * does), reads both copies back and compares the stored minimum with M; *stored is the stored
 * minimum read back. Results:
 *   OK                       check: the release image may be programmed; finish: stored >= M
 *   SERVICE_OR_QUARANTINE    no M: nothing read, written or reset; the unit needs service
 *                            recovery with a minimum from outside the unit, or quarantine
 *   NOT_AUTHENTICATED        M without an authenticated session; nothing written
 *   NOT_NEEDED               check: a copy of the store is valid; the route would only lower it
 *   IMAGE                    the image does not verify, carries no security counter entry, or
 *                            (check) the source holds more than the image
 *   BELOW_MINIMUM            the image's counter is below M; nothing written
 *   NOT_READY                not started, UNAVAILABLE, the running image on trial, or BUSY
 *   FAILED                   finish: a copy could not be read or written, a copy that was not
 *                            erased fails its integrity check, or the read-back is below M
 */
typedef enum {
    CRUX_UPDATE_RECOVERY_OK = 0,
    CRUX_UPDATE_RECOVERY_SERVICE_OR_QUARANTINE = 1,
    CRUX_UPDATE_RECOVERY_NOT_AUTHENTICATED = 2,
    CRUX_UPDATE_RECOVERY_NOT_NEEDED = 3,
    CRUX_UPDATE_RECOVERY_IMAGE = 4,
    CRUX_UPDATE_RECOVERY_BELOW_MINIMUM = 5,
    CRUX_UPDATE_RECOVERY_NOT_READY = 6,
    CRUX_UPDATE_RECOVERY_FAILED = 7
} crux_update_recovery_result_t;

typedef struct {
    bool authenticated;
    bool minimum_known;
    uint32_t minimum;
} crux_update_recovery_request_t;

crux_update_recovery_result_t
crux_update_counter_recovery_check(const crux_update_recovery_request_t *request,
                                   const crux_update_source_t *release);
crux_update_recovery_result_t
crux_update_counter_recovery_finish(const crux_update_recovery_request_t *request,
                                    uint32_t *stored);

/*
 * Progress port: called between two sector operations, so that a composition can feed a watchdog.
 * It may call crux_update_cancel(). It must not call any other function of the agent.
 */
void crux_update_port_progress(crux_update_state_t phase, uint32_t done, uint32_t total);

/*
 * Test control: forgets everything the agent holds in RAM, as a reset does. Called by a test
 * composition between two simulated boots. A product never calls it.
 */
void crux_update_core_reset(void);

#endif /* CRUX_UPDATE_AGENT_PORT_H */
