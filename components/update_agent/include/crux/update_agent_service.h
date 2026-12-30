/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file
 * @brief The update agent's service functions: provisioning of the security counter store, and the
 *        device's two steps of the recovery of an unusable store.
 *
 * Status: Experimental. A change is listed in the release notes. See
 * docs/update-agent-contract.md, "Service functions" and "Recovery from an unusable store".
 *
 * For a manufacturing image or a service image, not for an image that ships to the field. The
 * functions exist only in an agent built with the security counter check and the service option:
 * CRUX_UPDATE_AGENT_COUNTER and CRUX_UPDATE_AGENT_SERVICE on the Host,
 * CONFIG_CRUX_UPDATE_AGENT_COUNTER and CONFIG_CRUX_UPDATE_AGENT_SERVICE on Zephyr. Both are off by
 * default. A consumer links the usage target crux::update_agent_service, which exists only with the
 * service option; crux::update_agent alone does not give access to this header.
 *
 * The functions check no permission and authenticate no one. The caller is the product's
 * manufacturing step or its authenticated service session. A product never calls them for a remote
 * command that it has not authorised itself.
 *
 * Thread context only, never from an interrupt or from a port or hook of the agent. They run on the
 * caller's thread after crux_update_start() and take the agent's internal lock without waiting: a
 * caller that finds it taken gets CRUX_UPDATE_ERR_BUSY or CRUX_UPDATE_COUNTER_RECOVERY_NOT_READY.
 * They block while they read and verify a whole image and write the store. They report progress
 * while they read the image, as crux_update_begin() does, and not while they write the store.
 */
#ifndef CRUX_UPDATE_AGENT_SERVICE_H
#define CRUX_UPDATE_AGENT_SERVICE_H

/* The usage target defines it. Without the target the functions are not in the agent's library. */
#if !defined(CRUX_UPDATE_AGENT_SERVICE)
#error "crux/update_agent_service.h: link crux::update_agent_service (CRUX_UPDATE_AGENT_SERVICE)"
#endif

#include <crux/update_agent.h>

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Writes the running image's verified security counter as the first stored minimum. Manufacturing
 * calls it once, after the factory image is programmed and confirmed and after crux_update_start(),
 * so that an image that was never confirmed through the agent is covered before its first update.
 *
 * It never lowers a copy of the store. When both copies hold the same value, at or above the
 * running image's counter, it writes nothing. Otherwise it brings every copy to the higher of the
 * valid copies and the running image's counter, so an empty, damaged or lower copy beside a valid
 * one is repaired. It does not compare the counter with a minimum from outside the unit.
 *
 * With CRUX_UPDATE_AGENT_COUNTER_PROVISIONED it refuses an empty store, unless the agent is also
 * built with CRUX_UPDATE_AGENT_COUNTER_MANUFACTURING, the option of a manufacturing image. Outside
 * that build only crux_update_counter_recovery_finish() writes an empty store.
 *
 * @retval CRUX_UPDATE_OK The store holds the running image's counter or a higher value.
 * @retval CRUX_UPDATE_ERR_NOT_READY Not started, or the agent is UNAVAILABLE.
 * @retval CRUX_UPDATE_ERR_NOT_CONFIRMED The running image is on trial or unconfirmed.
 * @retval CRUX_UPDATE_ERR_COUNTER The running image cannot be read, does not verify or carries no
 *         security counter entry.
 * @retval CRUX_UPDATE_ERR_COUNTER_IO A copy could not be read or written; or no copy is valid and
 *         one fails its integrity check, and nothing is written; or the store is empty and refused
 * as above. After a failed write, a copy written before it keeps its new value.
 * @retval CRUX_UPDATE_ERR_BUSY Another call is inside the agent.
 */
CRUX_UPDATE_NODISCARD crux_update_result_t crux_update_counter_provision(void);

/**
 * Results of the two recovery functions. Zero is success. Any other value is a failure, also one
 * that this list does not name.
 */
typedef enum {
    /** Check: the release image may be programmed. Finish: each copy read back holds at least the
        value that the store should now hold, itself at or above the minimum of the request. */
    CRUX_UPDATE_COUNTER_RECOVERY_OK = 0,
    /** No minimum: nothing is read, written or reset. The unit needs service recovery with a
        minimum from outside the unit, or quarantine. */
    CRUX_UPDATE_COUNTER_RECOVERY_SERVICE_OR_QUARANTINE = 1,
    /** A minimum without an authenticated session. Nothing is written. */
    CRUX_UPDATE_COUNTER_RECOVERY_NOT_AUTHENTICATED = 2,
    /** Check: every copy can be read and at least one is valid; the route could only lower it. With
        an unreadable copy the check does not use the other copy, so the minimum of the request must
        cover a value that either copy may still hold. */
    CRUX_UPDATE_COUNTER_RECOVERY_NOT_NEEDED = 3,
    /** The image cannot be read, does not verify or carries no valid security counter entry, or
        (check) the source holds more than the image. A source that is NULL, has a NULL @c read or
        holds 4 GiB or more also gives this result. Nothing is written. */
    CRUX_UPDATE_COUNTER_RECOVERY_IMAGE = 4,
    /** The image's security counter is below the minimum. Nothing is written. */
    CRUX_UPDATE_COUNTER_RECOVERY_BELOW_MINIMUM = 5,
    /** Nothing is written. One of four causes: the agent is not started or is UNAVAILABLE; another
        call is inside the agent; (finish) the running image is on trial or unconfirmed; (finish)
        @c stored is NULL. Only the second cause passes by itself and is worth a retry. */
    CRUX_UPDATE_COUNTER_RECOVERY_NOT_READY = 6,
    /** Finish: a copy could not be read or written, no copy is valid and one that was not erased
        fails its integrity check, or a copy read back is not valid or is below the value that the
        store should now hold. */
    CRUX_UPDATE_COUNTER_RECOVERY_FAILED = 7
} crux_update_counter_recovery_result_t;

/** The two separate facts that the product's service session brings. The agent takes both as given.
 */
typedef struct {
    /** The service session has authenticated the requester. This does not supply a minimum. */
    bool authenticated;
    /** @c minimum is established from evidence outside the unit, for example the manufacturer's
        record of the highest release confirmed on it. */
    bool minimum_known;
    /** The lowest security counter that the unit may accept. The recovery discards what the store
        holds, so this value must cover an unreadable copy too (NOT_NEEDED above). */
    uint32_t minimum;
} crux_update_counter_recovery_request_t;

/**
 * First step of the counter recovery, before the service writes anything: verifies the digest and
 * the signature of the whole release image, as crux_update_begin() does for a candidate, and
 * compares its security counter with the minimum of the request. It writes nothing.
 *
 * It does not check that the image is built for this unit. The service must ensure that: the header
 * size, the load address, an image that fits the slot and a key-hash entry that MCUboot accepts
 * (imgtool sign writes it by default).
 *
 * After CRUX_UPDATE_COUNTER_RECOVERY_OK the service tool programs exactly this image into the
 * running slot with a confirmed trailer, erases both copies of the store and resets the unit. The
 * agent does none of these steps.
 *
 * @param request The facts of the service session. NULL counts as a request without a minimum.
 * @param release The release image. It must stay valid during the call. NULL gives IMAGE.
 * @return CRUX_UPDATE_COUNTER_RECOVERY_OK, SERVICE_OR_QUARANTINE, NOT_AUTHENTICATED, NOT_NEEDED,
 *         IMAGE, BELOW_MINIMUM or NOT_READY.
 */
CRUX_UPDATE_NODISCARD crux_update_counter_recovery_result_t crux_update_counter_recovery_check(
    const crux_update_counter_recovery_request_t *request, const crux_update_source_t *release);

/**
 * Second step of the counter recovery, after the reset: verifies the running image, compares its
 * security counter with the minimum of the request, writes the store as
 * crux_update_counter_provision() does, and reads both copies back. Each must hold at least the
 * value that the store should now hold: the higher of the valid copies found and the running
 * image's counter. A store that reports a write as done but returns less gives FAILED.
 *
 * @param request The facts of the service session. NULL counts as a request without a minimum.
 * @param[out] stored Receives the stored minimum read back, only with
 *        CRUX_UPDATE_COUNTER_RECOVERY_OK. Must not be NULL.
 * @return CRUX_UPDATE_COUNTER_RECOVERY_OK, SERVICE_OR_QUARANTINE, NOT_AUTHENTICATED, IMAGE,
 *         BELOW_MINIMUM, NOT_READY or FAILED. After FAILED, a copy written before the failure keeps
 *         its new value.
 */
CRUX_UPDATE_NODISCARD crux_update_counter_recovery_result_t crux_update_counter_recovery_finish(
    const crux_update_counter_recovery_request_t *request, uint32_t *stored);

#ifdef __cplusplus
}
#endif

#endif /* CRUX_UPDATE_AGENT_SERVICE_H */
