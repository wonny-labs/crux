/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file
 * @brief Device service observations, reset diagnostics and watchdog access.
 *
 * Thread context after startup only. No application health or recovery policy
 * is implied by these operations.
 */
#ifndef CRUX_SYSTEM_H
#define CRUX_SYSTEM_H

#include <crux/status.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Zero-invalid, boot-local watchdog feed token.
 * Copies delegate feed access; this is not a security boundary.
 * No stop or rearm operation is provided.
 */
typedef struct {
    uint32_t reserved;
} crux_watchdog_t;

typedef enum {
    CRUX_WATCHDOG_UNAVAILABLE,
    CRUX_WATCHDOG_IDLE,
    CRUX_WATCHDOG_ACTIVE,
    CRUX_WATCHDOG_FAULTED,
    CRUX_WATCHDOG_EXPIRED
} crux_watchdog_state_t;

/**
 * Per-service status; a successful snapshot is not application readiness.
 * CRUX_WATCHDOG_IDLE can mean a watchdog that already runs, when a provider option allows
 * crux_watchdog_start() to take it over.
 */
typedef struct {
    crux_status_t watchdog_status;
    crux_watchdog_state_t watchdog_state;
    bool watchdog_emulated;
    /** Last successful timeout request (ms); zero before start, stale if faulted. */
    uint32_t watchdog_timeout_ms;
    crux_status_t reset_status;
    crux_status_t reset_cause_status;
} crux_system_status_t;

/** Latched reset flags; supported identifies the flags the provider can report. */
typedef struct {
    uint32_t supported;
    uint32_t causes;
} crux_reset_cause_t;

enum {
    CRUX_RESET_CAUSE_POR = 1u << 0,
    CRUX_RESET_CAUSE_PIN = 1u << 1,
    CRUX_RESET_CAUSE_SOFTWARE = 1u << 2,
    CRUX_RESET_CAUSE_WATCHDOG = 1u << 3,
    CRUX_RESET_CAUSE_DEBUG = 1u << 4,
    CRUX_RESET_CAUSE_CPU_LOCKUP = 1u << 5,
    CRUX_RESET_CAUSE_HARDWARE = 1u << 6,
    CRUX_RESET_CAUSE_SECURITY = 1u << 7,
    CRUX_RESET_CAUSE_USER = 1u << 8,
    CRUX_RESET_CAUSE_TEMPERATURE = 1u << 9,
    CRUX_RESET_CAUSE_OTHER = 1u << 10
};

/**
 * Observe supported services and their individual status.
 * May update observed watchdog state; never arms, feeds, clears or resets.
 * @param[out] out Snapshot set only on success; includes per-service errors.
 * @return CRUX_OK for a coherent snapshot, or a crux_status_t error.
 */
crux_status_t crux_system_status_get(crux_system_status_t *out);

/**
 * Read latched, possibly accumulated reset causes.
 * @param[out] out Supported and observed cause masks on success; unchanged on error.
 * @return CRUX_OK or a crux_status_t error. Zero or multiple cause bits are valid.
 */
crux_status_t crux_system_reset_cause_get(crux_reset_cause_t *out);

/**
 * Clear reset evidence after a successful public cause read.
 * @return CRUX_OK if the provider reports cleared flags, or a crux_status_t error.
 * Preserve needed diagnostics before calling; each admitted attempt consumes
 * permission to clear, even on error.
 */
crux_status_t crux_system_reset_cause_clear(void);

/**
 * Request a system reset; a successful target dispatch does not return.
 * @return Never CRUX_OK. Normal Host returns CRUX_ERR_NOT_SUPPORTED; native failure may hang.
 * On Zephyr with logging enabled (not in minimal mode), it first puts logging into panic mode,
 * which writes out the records that wait for the deferred logging thread. It does not flush
 * storage or perform application safe-state actions.
 */
crux_status_t crux_system_reset(void);

/**
 * Start the boot's single watchdog activation.
 * The application composition is the only caller and owns the one supervision policy. A reusable
 * component does not start the watchdog: it receives the token or reports progress to the owner.
 * A start after a successful activation, a failed native activation attempt or a faulted watchdog
 * returns CRUX_ERR_INVALID_STATE, so this error alone does not show that another owner started it.
 * A second caller is found only at run time. crux_system_status_get() shows the watchdog state but
 * not its owner, and reserves nothing.
 *
 * A watchdog that runs before this call, for example because the bootloader started it, is
 * refused by default with CRUX_ERR_IO, or CRUX_ERR_INVALID_STATE when a status call has already
 * seen it. A provider option can allow the start to take it over
 * (Zephyr: CONFIG_CRUX_SYSTEM_WATCHDOG_HAND_OVER). The start then sets timeout_ms and feeds at
 * once, and never stops the watchdog. It returns CRUX_ERR_IO, and no start is possible until the
 * next reset, when the running watchdog has settings that differ from the provider's and cannot be
 * changed, or when it does not take timeout_ms. The watchdog then runs on and resets the device,
 * unless the bootloader set it to pause in a low-power mode.
 * One such difference is accepted: a watchdog that the bootloader did not set to pause for a
 * debugger. It is taken over and keeps that mode until the next reset, so a debugger that stops
 * the processor for longer than timeout_ms after a feed causes a reset. A watchdog that this call
 * starts itself on Zephyr pauses while a debugger stops the processor.
 * The time that the bootloader set runs until this call: call it before any wait that can be
 * longer.
 * @param timeout_ms Requested interval; the supported range and step are provider-specific.
 * @param[out] out Caller-owned writable storage; assigned only on success and unchanged
 * on every returned error. Its previous value is not read; NULL is INVALID_ARGUMENT.
 * @return CRUX_OK or a crux_status_t error. Uncertain native activation cannot be retried.
 * Check the result before using newly supplied output storage. A preserved token
 * does not override a faulted/expired lifecycle or prove that feeding is safe.
 */
crux_status_t crux_watchdog_start(uint32_t timeout_ms, crux_watchdog_t *out);

/**
 * Feed the watchdog using the issued authority.
 * @param watchdog Token from successful crux_watchdog_start().
 * @return CRUX_OK means native acceptance, not proof of hardware health or timing.
 */
crux_status_t crux_watchdog_feed(crux_watchdog_t watchdog);

#ifdef __cplusplus
}
#endif

#endif
